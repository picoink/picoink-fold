#include "pinyin_dictionary.h"
#include <algorithm>
#include <cstring>
#include <string>

namespace fold::pinyin {
extern "C" const unsigned char fold_rime[];
uint32_t read32(const uint8_t* p) {
  uint32_t value;
  std::memcpy(&value, p, sizeof(value));
  return value;
}
namespace {
unsigned u24(const uint8_t* p) { return p[0] | (unsigned(p[1]) << 8) | (unsigned(p[2]) << 16); }
unsigned u16(const uint8_t* p) { return p[0] | (unsigned(p[1]) << 8); }

struct Dictionary {
  unsigned aliasCount = read32(fold_rime + 12);
  const uint8_t* offsets = fold_rime + 24 + read32(fold_rime + 20);
  const uint8_t* aliases = offsets + 3 * (aliasCount + 1);
  const uint8_t* nodes = aliases + read32(fold_rime + 16);
  const uint8_t* words = nodes + 8 * (read32(fold_rime + 8) + 1);

  const uint8_t* pages = words + u24(words - 3); // last node is the end sentinel

  const uint8_t* alias(unsigned i) const { return aliases + u24(offsets + 3 * i); }
};
const Dictionary& dictionary() {
  static const Dictionary data;
  return data;
}
// Both the children and the alternative syllable IDs are sorted.
template<typename Id>
unsigned lowerId(unsigned first, unsigned last, unsigned target, Id id) {
  while (first < last) {
    unsigned mid = first + (last - first) / 2;
    if (id(mid) < target) first = mid + 1;
    else last = mid;
  }
  return first;
}
}

const uint8_t* firstPage(std::string_view spelling) {
  auto pages = dictionary().pages;
  unsigned count = read32(pages);
  auto data = pages + 4 + 3 * (count + 1);
  auto row = [&](unsigned i) { return reinterpret_cast<const char*>(data + u24(pages + 4 + 3 * i)); };
  unsigned lo = 0, hi = count;
  while (lo < hi) {
    unsigned mid = lo + (hi - lo) / 2;
    if (std::string_view(row(mid)) < spelling) lo = mid + 1;
    else hi = mid;
  }
  if (lo == count || std::string_view(row(lo)) != spelling) return nullptr;
  return reinterpret_cast<const uint8_t*>(row(lo) + spelling.size() + 1);
}

Query::Query(std::string_view spelling) {
  const auto& d = dictionary();
  std::string flat;
  uint64_t boundaries = 0;
  for (char c : spelling) {
    if (c == '\'') boundaries |= uint64_t(1) << flat.size();
    else flat += c;
  }
  edges_.resize(flat.size());
  for (size_t pos = 0; pos < flat.size(); ++pos) {
    unsigned low = 0;
    for (size_t end = pos + 1; end <= flat.size(); ++end) {
      auto key = std::string_view(flat).substr(pos, end - pos);
      unsigned high = d.aliasCount;
      while (low < high) {
        unsigned mid = low + (high - low) / 2;
        if (reinterpret_cast<const char*>(d.alias(mid)) < key) low = mid + 1;
        else high = mid;
      }
      if (low == d.aliasCount) break;
      const uint8_t* row = d.alias(low);
      if (std::strncmp(reinterpret_cast<const char*>(row), key.data(), key.size()) != 0) break;
      if (!row[key.size()]) {
        auto ids = row + key.size() + 1;
        unsigned count = unsigned(d.alias(low + 1) - ids) / 2;
        // -1 means no literal target, -2 means multiple literal aliases.
        int exact = -1;
        for (unsigned i = 0; i < count; ++i) {
          if (u16(ids + 2 * i) >> 12 == Exact) {
            exact = exact == -1 ? int(i) : -2;
          }
        }
        edges_[pos].push_back({ids, count, unsigned(end), exact});
      }
      if (boundaries & (uint64_t(1) << end)) break;
    }
  }
}

void Query::walk(unsigned node, size_t pos, Reading reading, bool whole, bool literal, const Visitor& visit) const {
  const auto& d = dictionary();
  auto entry = d.nodes + 8 * node;
  if (!whole || pos == size()) {
    auto begin = u24(entry + 5), end = u24(entry + 13);
    if (end > begin) visit(pos, reading, {d.words + begin, d.words + end});
  }
  if (pos == size()) return;
  unsigned first = u24(entry + 2), last = u24(entry + 10);
  if (first == last) return;

  for (const auto& edge : edges_[pos]) {
    auto packed = [&](unsigned i) { return u16(edge.ids + i * 2); };
    auto aliasId = [&](unsigned i) { return packed(i) & 4095; };
    auto childId = [&](unsigned i) { return u16(d.nodes + i * 8); };
    auto follow = [&](unsigned child, unsigned alias) {
      auto kind = Kind(packed(alias) >> 12);
      if ((literal && kind != Exact) || (reading.kind == Neighbor && kind == Neighbor)) return;
      // Costs are in log2-frequency units. Full syllables win ties over
      // abbreviations, and keyboard guesses carry the largest discount.
      constexpr unsigned penalty[] = {0, 1, 2, 3, 5};
      walk(child, edge.end, {std::max(kind, reading.kind), reading.penalty + penalty[kind],
                             reading.hasFull || kind == Exact}, whole, literal, visit);
    };
    if (literal && edge.exact != -2) {
      if (edge.exact < 0) continue;
      unsigned id = aliasId(edge.exact);
      unsigned child = node ? lowerId(first, last, id, childId) : first + id;
      if (child < last && childId(child) == id) follow(child, edge.exact);
    } else if (!node) {
      // Root children are the full contiguous canonical syllabary.
      for (unsigned i = 0; i < edge.count; ++i) follow(first + aliasId(i), i);
    } else if (last - first < edge.count) {
      for (unsigned child = first; child < last; ++child) {
        unsigned id = childId(child), a = lowerId(0, edge.count, id, aliasId);
        if (a < edge.count && aliasId(a) == id) follow(child, a);
      }
    } else {
      for (unsigned a = 0; a < edge.count; ++a) {
        unsigned id = aliasId(a), child = lowerId(first, last, id, childId);
        if (child < last && childId(child) == id) follow(child, a);
      }
    }
  }
}

void Query::wordsFrom(size_t start, bool whole, bool literal, const Visitor& visit) const {
  walk(0, start, {}, whole, literal, visit);
}
}

#include "pinyin.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <set>
#include <sstream>

#include "fold_utf8.h"
#include "pm_fold.h"
#include "wifi.h"

namespace fold {
namespace {
extern "C" const unsigned char fold_rime[];
uint32_t number(const unsigned char* p) {
  uint32_t v;
  std::memcpy(&v, p, 4);
  return v;
}
constexpr unsigned InitialBlock = 32;
size_t entryCount() { return number(fold_rime + 4); }
const char* indexedRecord(size_t slot) {
  const auto* index = fold_rime + 8;
  auto n = entryCount();
  auto* offset = index + 3 * slot;
  size_t value = offset[0] | (unsigned(offset[1]) << 8) | (unsigned(offset[2]) << 16);
  return reinterpret_cast<const char*>(index + 3 * (n + (n + InitialBlock - 1) / InitialBlock) + value);
}
int compare(const char* reading, std::string_view key) {
  for (char c : key) {
    if (*reading == '\'')
      ++reading;
    if (*reading != c)
      return int(*reading) - int(c);
    ++reading;
  }
  return *reading;
}
struct Match {
  std::string_view word;
  uint32_t weight;
};
// The index is sorted by unseparated spelling. A typed apostrophe must land
// on an actual syllable boundary in the matched entry (or between entries).
template <class Fn> void lookup(std::string_view key, uint64_t breaks, Fn accept) {
  size_t lo = 0, hi = entryCount();
  while (lo < hi) {
    size_t mid = (lo + hi) / 2;
    if (compare(indexedRecord(mid), key) < 0)
      lo = mid + 1;
    else
      hi = mid;
  }
  for (size_t i = lo; i < entryCount(); ++i) {
    const char* reading = indexedRecord(i);
    if (compare(reading, key) != 0)
      break;
    uint64_t boundaries = 1;
    unsigned letters = 0;
    while (*reading) {
      if (*reading++ == '\'')
        boundaries |= uint64_t(1) << letters;
      else
        ++letters;
    }
    if (breaks & ~(boundaries | (uint64_t(1) << letters)))
      continue;
    std::string_view word(reading + 1);
    accept(
        Match{word, number(reinterpret_cast<const unsigned char*>(word.data() + word.size() + 1))});
  }
}
int compareInitials(const char* reading, std::string_view key) {
  for (char initial : key) {
    if (*reading != initial) return int(*reading) - int(initial);
    while (*reading && *reading != '\'') ++reading;
    if (*reading) ++reading;
  }
  return *reading;
}

// Each directory slot samples 32 contiguous records in initials order. Start
// before the first equal sample so matches spanning block boundaries survive.
template <class Fn> void lookupInitials(std::string_view key, Fn accept) {
  size_t n = entryCount(), lo = 0, hi = (n + InitialBlock - 1) / InitialBlock;
  while (lo < hi) {
    size_t mid = lo + (hi - lo) / 2;
    if (compareInitials(indexedRecord(n + mid), key) < 0) lo = mid + 1;
    else hi = mid;
  }
  size_t block = lo ? lo - 1 : 0;
  const char* reading = indexedRecord(n + block);
  for (size_t i = block * InitialBlock; i < n; ++i) {
    int order = compareInitials(reading, key);
    if (order > 0) break;
    const char* word = reading + strlen(reading) + 1;
    auto weight = reinterpret_cast<const uint8_t*>(word + strlen(word) + 1);
    if (!order) accept(Match{word, number(weight)});
    reading = reinterpret_cast<const char*>(weight + 4);
  }
}
constexpr char memoryPath[] = "/sys/ime-frequency.tsv";
}
Pinyin::Pinyin(Store& store) : store_(store) {
  std::string text;
  if (!store_.read(memoryPath, text, 65536))
    return;
  std::istringstream in(text);
  std::string code, word;
  unsigned count;
  while (learned_.size() < 256 && in >> code >> word >> count) {
    if (code.size() <= 48 && word.size() <= 192 && utf8::valid(word))
      learned_[{code, word}] = std::min(count, 65535u);
  }
}
void Pinyin::reset() {
  if (!spelling_.empty())
    ++revision_;
  spelling_.clear();
  candidatesDirty_ = false;
  candidates_.clear();
  first_ = 0;
}
void Pinyin::learn(const std::string& word) {
  auto key = std::make_pair(spelling_, word);
  if (!learned_.count(key) && learned_.size() == 256) {
    auto least = std::min_element(learned_.begin(), learned_.end(),
                                  [](const auto& a, const auto& b) { return a.second < b.second; });
    learned_.erase(least);
  }
  auto& count = learned_[key];
  count = std::min(65535u, count + 1);
  lastChange_ = radioMillis();
  if (generation_ == saved_ || generation_ == writing_)
    oldest_ = lastChange_;
  ++generation_;
}

std::string Pinyin::serialize() const {
  std::string file;
  for (const auto& [entry, n] : learned_)
    file += entry.first + "\t" + entry.second + "\t" + std::to_string(n) + "\n";
  return file;
}

void* Pinyin::writeSnapshot(void* instance) {
  auto& ime = *static_cast<Pinyin*>(instance);
  ime.success_ = ime.store_.write(memoryPath, ime.snapshot_);
  ime.complete_.store(true, std::memory_order_release);
  return nullptr;
}

void Pinyin::serviceLearning(uint64_t now, bool inputIdle) {
  if (writing_) {
    if (!complete_.load(std::memory_order_acquire))
      return;
    pthread_join(writer_, nullptr);
    if (success_) {
      saved_ = writing_;
      backoffMs_ = 500;
    } else {
      retryAt_ = now + backoffMs_;
      backoffMs_ = std::min(30000u, backoffMs_ * 2);
    }
    writing_ = 0;
    snapshot_.clear();
  }
  if (saved_ == generation_ || now < retryAt_ ||
      ((!inputIdle || now - lastChange_ < 750) && now - oldest_ < 5000))
    return;
  snapshot_ = serialize();
  complete_.store(false, std::memory_order_relaxed);
  if (pthread_create(&writer_, nullptr, writeSnapshot, this) == 0) {
    writing_ = generation_;
  } else {
    retryAt_ = now + backoffMs_;
    backoffMs_ = std::min(30000u, backoffMs_ * 2);
  }
}

Pinyin::~Pinyin() {
  if (writing_) {
    pthread_join(writer_, nullptr);
    if (success_)
      saved_ = writing_;
  }
  if (saved_ != generation_)
    store_.write(memoryPath, serialize());
}
void Pinyin::spellingChanged() {
  ++revision_;
  first_ = 0;
  candidatesDirty_ = true;
}

void Pinyin::ensureCandidates() const {
  if (!candidatesDirty_)
    return;
  candidatesDirty_ = false;
  candidates_.clear();
  std::string flat;
  uint64_t breaks = 0;
  for (char c : spelling_) {
    if (c == '\'')
      breaks |= uint64_t(1) << flat.size();
    else
      flat += c;
  }
  if (flat.empty())
    return;
  // Viterbi beam over byte positions in the ASCII spelling. The pinned tables
  // contain 6.88 billion frequency units, hence roughly 33 bits per token.
  using Scored = std::pair<double, std::string>;
  constexpr size_t beam = 5;
  std::vector<std::vector<Scored>> paths(flat.size() + 1);
  paths[0].emplace_back(0, "");
  std::vector<Scored> ranked;
  auto better = [](const Scored& a, const Scored& b) {
    return a.first == b.first ? a.second < b.second : a.first > b.first;
  };
  for (size_t start = 0; start < flat.size(); ++start) {
    if (paths[start].empty())
      continue;
    for (size_t end = start + 1; end <= flat.size(); ++end) {
      auto part = std::string_view(flat).substr(start, end - start);
      uint64_t required = (breaks >> start) & ((uint64_t(1) << part.size()) - 1);
      size_t alternatives = 0;
      lookup(part, required, [&](Match m) {
        bool exact = start == 0 && end == flat.size();
        if (alternatives++ >= beam && !exact)
          return;
        double score = std::log2(1.0 + m.weight) - 33.0;
        if (exact)
          ranked.emplace_back(score, m.word);
        if (alternatives > beam)
          return;
        auto& result = paths[end];
        for (const auto& prefix : paths[start]) {
          double combined = prefix.first + score;
          if (result.size() == beam && combined < result.back().first)
            continue;
          Scored candidate{combined, prefix.second + std::string(m.word)};
          auto duplicate = std::find_if(result.begin(), result.end(), [&](const Scored& old) {
            return old.second == candidate.second;
          });
          if (duplicate != result.end()) {
            if (duplicate->first >= combined)
              continue;
            result.erase(duplicate);
          }
          result.insert(std::lower_bound(result.begin(), result.end(), candidate, better),
                        std::move(candidate));
          if (result.size() > beam)
            result.pop_back();
        }
      });
    }
  }
  ranked.insert(ranked.end(), paths.back().begin(), paths.back().end());
  auto preferenceFor = [&](const std::string& word) {
    auto hit = learned_.find({spelling_, word});
    return hit == learned_.end() ? 0.0 : 32 + std::log2(1.0 + hit->second);
  };
  for (auto& item : ranked) item.first += preferenceFor(item.second);
  std::sort(ranked.begin(), ranked.end(), better);
  std::set<std::string_view> seen;
  for (const auto& item : ranked)
    if (seen.insert(item.second).second)
      candidates_.push_back(item.second);

  // Full spellings (including explicit boundaries) retain their ordering.
  // The flash group is already in weight order; only learned abbreviations
  // need sorting. No per-keystroke full dictionary scan.
  std::vector<Scored> promoted;
  const auto memory = learned_.lower_bound({spelling_, ""});
  const bool hasMemory = memory != learned_.end() && memory->first.first == spelling_;
  size_t firstInitial = candidates_.size();
  lookupInitials(flat, [&](Match m) {
    if (!seen.insert(m.word).second) return;
    std::string word(m.word);
    double bonus = hasMemory ? preferenceFor(word) : 0;
    if (bonus) promoted.emplace_back(std::log2(1.0 + m.weight) + bonus, std::move(word));
    else candidates_.push_back(std::move(word));
  });
  std::sort(promoted.begin(), promoted.end(), better);
  for (auto& item : promoted) candidates_.push_back(std::move(item.second));
  std::rotate(candidates_.begin() + firstInitial, candidates_.end() - promoted.size(), candidates_.end());
}
bool Pinyin::key(int k, std::string& commit) {
  if ((k >= 'a' && k <= 'z') || (k == '\'' && !spelling_.empty())) {
    if (spelling_.size() < 48 && !(k == '\'' && spelling_.back() == '\'')) {
      spelling_ += char(k);
      spellingChanged();
    }
    return true;
  }
  if (spelling_.empty())
    return false;
  if (k == PM_BACKSPACE) {
    spelling_.pop_back();
    spellingChanged();
    return true;
  }
  if (k == PM_ESCAPE) {
    reset();
    return true;
  }
  if (k == PM_ENTER) {
    commit = spelling_;
    reset();
    return true;
  }
  if (k == '-' || k == '=') {
    ensureCandidates();
    auto oldPage = first_;
    if (k == '-' && first_ >= PageSize)
      first_ -= PageSize;
    if (k == '=' && first_ + PageSize < candidates_.size())
      first_ += PageSize;
    if (oldPage != first_)
      ++revision_;
    return true;
  }
  if (k == ' ' || (k >= '1' && k <= '5')) {
    ensureCandidates();
    size_t index = first_ + (k == ' ' ? 0 : k - '1');
    if (index < candidates_.size()) {
      commit = candidates_[index];
      learn(commit);
      reset();
    }
    return true;
  }
  return false;
}
}

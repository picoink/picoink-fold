#include "pinyin.h"
#include "pinyin_dictionary.h"
#include <array>

#include <algorithm>
#include <functional>
#include <iterator>
#include <sstream>

#include "fold_utf8.h"
#include "pm_fold.h"
#include "wifi.h"

namespace fold {
namespace {
using pinyin::Kind;
constexpr size_t Beam = 5;
struct Token {
  const char* word;
  int score;
  Kind kind;
  bool hasFull;
};
struct Sentence {
  std::string word;
  int score = 0;
  Kind kind = pinyin::Exact;
  bool hasFull = false;
};
// Fixed-point log frequency keeps scoring cheap on the S3. Raw weight breaks
// quantisation ties when ranking dictionary words.
int frequencyScore(uint32_t weight) {
  if (!weight) return 0;
  int exponent = 31 - __builtin_clz(weight);
  return 256 * exponent + int(((weight << (31 - exponent)) >> 23) & 255);
}
template<class T> void keepBest(std::vector<T>& beam, T value) {
  if (beam.size() == Beam && value.score <= beam.back().score) return;
  for (auto it = beam.begin(); it != beam.end(); ++it) {
    if (std::string_view(it->word) != value.word) continue;
    if (it->score >= value.score) return;
    beam.erase(it);
    break;
  }
  auto slot = std::find_if(beam.begin(), beam.end(), [&](const T& old) {
    return value.score > old.score ||
           (value.score == old.score && std::string_view(value.word) < old.word);
  });
  beam.insert(slot, std::move(value));
  if (beam.size() > Beam) beam.pop_back();
}
struct Choice {
  std::string_view word;
  int score;
  uint32_t weight;
  Kind kind;
  bool preferred = false;
};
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
  total_ = 0;
  candidates_.clear();
  sentences_.clear();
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

bool Pinyin::loadFirstPage() const {
  const uint8_t* row = pinyin::firstPage(spelling_);
  if (!row) return false;
  unsigned total = row[0] | (unsigned(row[1]) << 8);
  row += 2;
  auto learned = learned_.lower_bound({spelling_, ""});
  bool personal = learned != learned_.end() && learned->first.first == spelling_;
  if (personal) {
    auto next = std::next(learned);
    if (next != learned_.end() && next->first.first == spelling_) return false;
  }
  size_t chosen = PageSize;
  for (unsigned i = 0; i < std::min<size_t>(total, PageSize); ++i) {
    direct_[i] = *row++;
    std::string_view word(reinterpret_cast<const char*>(row));
    candidates_.push_back(word);
    row += word.size() + 1;
    if (personal && word == learned->first.second) chosen = i;
  }
  // A single learned short literal/initial goes first. Resolve unusual or
  // competing preferences against all readings, including deep-page choices.
  if (personal && chosen != 0) {
    if (chosen == PageSize || spelling_.size() > 3 || !direct_[chosen]) {
      candidates_.clear();
      return false;
    }
    std::rotate(candidates_.begin(), candidates_.begin() + chosen, candidates_.begin() + chosen + 1);
  }
  total_ = total;
  return true;
}

std::string_view Pinyin::candidate(size_t index) const {
  ensureCandidates(false);
  if (index >= total_) return {};
  if (index >= candidates_.size()) ensureCandidates(true);
  return candidates_[index];
}

void Pinyin::ensureCandidates(bool all) const {
  if (!candidatesDirty_ && (!all || candidates_.size() == total_))
    return;
  candidatesDirty_ = false;
  total_ = 0;
  candidates_.clear();
  sentences_.clear();
  if (spelling_.empty() || (!all && loadFirstPage())) return;
  pinyin::Query query(spelling_);
  if (!query.size()) return;
  std::vector<Choice> ranked;
  query.wordsFrom(0, true, false, [&](size_t, pinyin::Reading reading, pinyin::WordGroup group) {
    for (auto record = group.begin; record != group.end;) {
      uint32_t weight = pinyin::read32(record);
      std::string_view word(reinterpret_cast<const char*>(record + 4));
      ranked.push_back({word, frequencyScore(weight) - 256 * int(reading.penalty), weight, reading.kind});
      record += 5 + word.size();
    }
  });
  using Tokens = std::array<std::vector<Token>, 2>;
  using Paths = std::array<std::vector<Sentence>, 2>;
  std::vector<Paths> paths(query.size() + 1);
  auto compose = [&](bool literal) {
    paths[0][0] = {Sentence{}};
    for (size_t start = 0; start < query.size(); ++start) {
      if (paths[start][0].empty() && paths[start][1].empty()) continue;
      std::vector<Tokens> tokens(query.size() + 1);
      query.wordsFrom(start, false, literal, [&](size_t end, pinyin::Reading reading, pinyin::WordGroup group) {
        if (start == 0 && end == query.size()) return;
        unsigned used = 0;
        for (auto record = group.begin; record != group.end && used < Beam; ++used) {
          uint32_t weight = pinyin::read32(record);
          const char* word = reinterpret_cast<const char*>(record + 4);
          std::string_view text(word);
          int score = frequencyScore(weight) - 256 * int(reading.penalty);
          keepBest(tokens[end][reading.kind != pinyin::Exact], Token{word, score, reading.kind, reading.hasFull});
          record += 5 + text.size();
        }
      });
      for (size_t end = start + 1; end <= query.size(); ++end) {
        for (const auto& group : tokens[end]) {
          for (const auto& token : group) {
            for (const auto& alternatives : paths[start]) {
              for (const auto& prefix : alternatives) {
                auto kind = std::max(token.kind, prefix.kind);
                int score = prefix.score + token.score - (start ? 33 * 256 : 0);
                auto& target = paths[end][kind != pinyin::Exact];
                if (target.size() == Beam && score <= target.back().score) continue;
                keepBest(target, Sentence{prefix.word + token.word, score, kind,
                                          token.hasFull || prefix.hasFull});
              }
            }
          }
        }
      }
    }
  };
  compose(true);
  // Mixed cross-word decoding is a fallback. Preserve genuine word readings
  // and literal sentence alternatives whenever they already cover the input.
  if (ranked.empty() && paths.back()[0].empty()) {
    paths.assign(query.size() + 1, {});
    compose(false);
  }
  sentences_.reserve(2 * Beam);
  for (auto& alternatives : paths.back()) {
    for (auto& item : alternatives) {
      if (!item.hasFull) continue;
      sentences_.push_back(std::move(item.word));
      ranked.push_back({sentences_.back(), item.score, 0, item.kind});
    }
  }

  // Look up only the small saved group for this literal spelling. Dictionary and
  // owned sentence views live through sorting and subsequent page queries.
  std::map<std::string_view, unsigned> preference;
  for (auto it = learned_.lower_bound({spelling_, ""});
       it != learned_.end() && it->first.first == spelling_; ++it)
    preference.emplace(it->first.second, it->second);
  for (auto& item : ranked) {
    auto it = preference.find(item.word);
    if (it == preference.end()) continue;
    // A single deliberate initial/full selection retains the old behaviour.
    // A completion or correction needs repeated choices to displace an exact reading.
    item.preferred = it->second >= (item.kind <= pinyin::Initial ? 1u : 2u);
    if (item.preferred) item.score += frequencyScore(it->second);
  }
  const bool shortCode = query.size() <= 3;
  auto tier = [shortCode](const Choice& choice) {
    if (shortCode && choice.kind >= pinyin::Typo) return 4;
    if (choice.preferred) return 0;
    if (shortCode && choice.kind == pinyin::Exact) return 1;
    return 2;
  };
  auto better = [&](const Choice& a, const Choice& b) {
    if (tier(a) != tier(b)) return tier(a) < tier(b);
    if (a.score != b.score) return a.score > b.score;
    if (a.weight != b.weight) return a.weight > b.weight;
    return a.word < b.word;
  };
  std::sort(ranked.begin(), ranked.end(), better);
  if (!shortCode && !ranked.empty() && !ranked.front().preferred) {
    // Keep the best complete literal reading as the space-key default. Let
    // frequent completions compete for the remaining places on the first page.
    auto direct = std::find_if(ranked.begin(), ranked.end(),
                               [](const Choice& c) { return c.kind == pinyin::Exact; });
    if (direct != ranked.end()) std::rotate(ranked.begin(), direct, direct + 1);
  }
  // Flat open addressing avoids one allocation per homophone on short codes.
  size_t slots = 1;
  while (slots < 2 * ranked.size()) slots *= 2;
  std::vector<std::string_view> seen(slots);
  candidates_.reserve(ranked.size());
  for (const auto& item : ranked) {
    auto slot = std::hash<std::string_view>{}(item.word) & (slots - 1);
    while (!seen[slot].empty() && seen[slot] != item.word)
      slot = (slot + 1) & (slots - 1);
    if (!seen[slot].empty()) continue;
    seen[slot] = item.word;
    if (candidates_.size() < PageSize) direct_[candidates_.size()] = item.kind <= pinyin::Initial;
    candidates_.push_back(item.word);
  }
  total_ = candidates_.size();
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
    auto count = candidateCount();
    auto oldPage = first_;
    if (k == '-' && first_ >= PageSize)
      first_ -= PageSize;
    if (k == '=' && first_ + PageSize < count)
      first_ += PageSize;
    if (oldPage != first_)
      ++revision_;
    return true;
  }
  if (k == ' ' || (k >= '1' && k <= '5')) {
    size_t index = first_ + (k == ' ' ? 0 : k - '1');
    auto word = candidate(index);
    if (!word.empty()) {
      commit = word;
      learn(commit);
      reset();
    }
    return true;
  }
  return false;
}
}

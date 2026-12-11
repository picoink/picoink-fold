#pragma once
#include <pthread.h>

#include <atomic>
#include <cstdint>
#include <map>
#include <string>
#include <vector>

#include "fold_store.h"

namespace fold {
class Pinyin {
 public:
  static constexpr size_t PageSize = 5;
  explicit Pinyin(Store& store);
  ~Pinyin();
  void serviceLearning(uint64_t now, bool inputIdle);
  // Returns true if the key belongs to the composition. Text may be empty.
  bool key(int key, std::string& commit);
  void reset();
  const std::string& spelling() const {
    return spelling_;
  }
  const std::vector<std::string>& candidates() const {
    ensureCandidates();
    return candidates_;
  }
  unsigned revision() const {
    return revision_;
  }
  size_t first() const {
    return first_;
  }

 private:
  void spellingChanged();
  void ensureCandidates() const;
  void learn(const std::string& word);
  std::string serialize() const;
  static void* writeSnapshot(void* instance);
  Store& store_;
  uint64_t generation_ = 0, saved_ = 0, writing_ = 0;
  uint64_t oldest_ = 0, lastChange_ = 0, retryAt_ = 0;
  unsigned backoffMs_ = 500;
  pthread_t writer_{};
  std::atomic<bool> complete_{false};
  bool success_ = false;
  std::string snapshot_;
  std::string spelling_;
  mutable bool candidatesDirty_ = false;
  mutable std::vector<std::string> candidates_;
  std::map<std::pair<std::string, std::string>, unsigned> learned_;
  size_t first_ = 0;
  unsigned revision_ = 0;
};
}

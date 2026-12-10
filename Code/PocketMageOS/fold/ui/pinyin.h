#pragma once
#include <map>
#include <string>
#include <vector>

#include "fold_store.h"

namespace fold {
class Pinyin {
 public:
  explicit Pinyin(Store& store);
  // Returns true if the key belongs to the composition. Text may be empty.
  bool key(int key, std::string& commit);
  void reset();
  const std::string& spelling() const {
    return spelling_;
  }
  const std::vector<std::string>& candidates() const {
    return candidates_;
  }
  unsigned revision() const {
    return revision_;
  }
  size_t first() const {
    return first_;
  }

 private:
  void search();
  void learn(const std::string& word);
  Store& store_;
  std::string spelling_;
  std::vector<std::string> candidates_;
  std::map<std::pair<std::string, std::string>, unsigned> learned_;
  size_t first_ = 0;
  unsigned revision_ = 0;
};
}

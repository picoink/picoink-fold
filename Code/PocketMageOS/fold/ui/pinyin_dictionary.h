#pragma once
#include <cstdint>
#include <functional>
#include <string_view>
#include <vector>

namespace fold::pinyin {
enum Kind : uint8_t { Exact, Initial, Prefix, Typo, Neighbor };
struct Reading {
  Kind kind = Exact;
  unsigned penalty = 0;
  bool hasFull = false;
};
struct WordGroup {
  const uint8_t* begin;
  const uint8_t* end;
};
// Packed first page produced by the same decoder with an empty user history.
const uint8_t* firstPage(std::string_view spelling);
uint32_t read32(const uint8_t* address);

// A query holds only the spelling edges for these keystrokes. Dictionary
// nodes, explicit readings, homophones and their frequencies stay in flash.
class Query {
 public:
  explicit Query(std::string_view spelling);
  size_t size() const { return edges_.size(); }
  using Visitor = std::function<void(size_t, Reading, WordGroup)>;
  // Whole-word search can skip intermediate homophones. A literal sentence
  // pass follows only full syllables, including explicit upstream aliases.
  void wordsFrom(size_t start, bool whole, bool literal, const Visitor& visit) const;

 private:
  struct Edge {
    const uint8_t* ids;
    unsigned count;
    unsigned end;
    int exact;
  };
  std::vector<std::vector<Edge>> edges_;
  void walk(unsigned node, size_t pos, Reading reading, bool whole, bool literal, const Visitor& visit) const;
};
}

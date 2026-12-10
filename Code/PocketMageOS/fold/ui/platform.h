#pragma once
#include <string>

#include "pm_fold.h"
namespace fold {
// Implemented by the selected runtime. Preferences are distinct from user files.
std::string preference(const char* key);
bool setPreference(const char* key, const std::string& value);
std::string newSalt();
std::string sha256(const std::string& value);
class Module {
 public:
  virtual ~Module() = default;
  virtual bool open(const std::string& image, std::string& error) = 0;
  virtual int call(pm_fold_call& call) = 0;
  virtual void close() = 0;
};
}

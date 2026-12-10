#pragma once
#include <cstdint>
#include <string>
#include <vector>
namespace fold {
struct AccessPoint {
  std::string name;
  bool locked;
};
enum class RadioEvent { None, Scan, ScanError, Connected, Lost, BadPassword };
struct RadioUpdate {
  RadioEvent type = RadioEvent::None;
  std::string name, ip;
  std::vector<AccessPoint> networks;
};
bool radioScan();
bool radioConnect(const std::string& name, const std::string& password);
void radioDisconnect();
RadioUpdate radioPoll();
uint64_t radioMillis();

class Wifi {
 public:
  Wifi();
  void scan();
  void connect(std::string name, std::string password);
  bool known(const std::string& name) const;
  void reconnect(const std::string& name);
  void forget(const std::string& name);
  void cancel();
  void tick();
  std::vector<AccessPoint> choices() const;
  std::string status = "Offline", target, ip;
  bool scanning = false, connecting = false;
  unsigned revision = 0;

 private:
  struct Profile {
    std::string name, password;
  };
  std::vector<Profile> saved_;
  std::vector<AccessPoint> nearby_;
  std::string password_;
  uint64_t deadline_ = 0, retryAt_ = 0, scanDeadline_ = 0;
  bool automatic_ = false;
  bool persist(const std::vector<Profile>& profiles);
  void failed(const char* reason);
};
}

#include <chrono>
#include <cstdlib>
#include <deque>

#include "wifi.h"
namespace fold {
namespace {
std::deque<RadioUpdate> pending;
uint64_t offset;
std::string associated;
}
uint64_t radioMillis() {
  return offset + std::chrono::duration_cast<std::chrono::milliseconds>(
                      std::chrono::steady_clock::now().time_since_epoch())
                      .count();
}
void advanceRadio(uint64_t ms) {
  offset += ms;
}
void simulateDrop() {
  pending.push_back({RadioEvent::Lost, associated, {}, {}});
  associated.clear();
}
bool radioScan() {
  RadioUpdate r;
  r.type = RadioEvent::Scan;
  if (!std::getenv("FOLD_SIM_EMPTY_SCAN"))
    r.networks = {{"Fold Lab", true}, {"访客网络", false}, {"DHCP timeout", false}};
  pending.push_back(r);
  return true;
}
bool radioConnect(const std::string& name, const std::string& password) {
  if (name == "DHCP timeout")
    return true;
  if (name == "访客网络" || (name == "Fold Lab" && password == "Fold-Test-2468")) {
    associated = name;
    pending.push_back({RadioEvent::Connected, name, "192.0.2.12", {}});
  } else
    pending.push_back({RadioEvent::BadPassword, name, {}, {}});
  return true;
}
void radioDisconnect() {
  pending.clear();
  associated.clear();
}
RadioUpdate radioPoll() {
  if (pending.empty())
    return {};
  auto e = std::move(pending.front());
  pending.pop_front();
  return e;
}
}

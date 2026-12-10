#include "wifi.h"

#include <algorithm>

#include "platform.h"
namespace fold {
// Length prefixes permit delimiters and non-ASCII names; one NVS update commits the whole set.
static std::string lengthField(const std::string& s) {
  return std::to_string(s.size()) + ":" + s;
}
static bool takeField(const std::string& encoded, size_t& pos, size_t limit, std::string& out) {
  size_t n = 0, begin = pos;
  while (pos < encoded.size() && encoded[pos] >= '0' && encoded[pos] <= '9') {
    n = n * 10 + (encoded[pos++] - '0');
    if (n > limit)
      return false;
  }
  if (pos == begin || pos >= encoded.size() || encoded[pos++] != ':' || n > encoded.size() - pos)
    return false;
  out = encoded.substr(pos, n);
  pos += n;
  return true;
}
Wifi::Wifi() {
  auto data = preference("wifiProfiles");
  for (size_t pos = 0; pos < data.size();) {
    Profile p;
    if (!takeField(data, pos, 32, p.name) || p.name.empty() ||
        !takeField(data, pos, 64, p.password)) {
      saved_.clear();
      return;
    }
    saved_.push_back(std::move(p));
  }
  if (!saved_.empty())
    reconnect(saved_.front().name);
}
bool Wifi::persist(const std::vector<Profile>& profiles) {
  std::string data;
  for (const auto& p : profiles)
    data += lengthField(p.name) + lengthField(p.password);
  return data.size() < 1024 && setPreference("wifiProfiles", data);
}
bool Wifi::known(const std::string& name) const {
  return std::any_of(saved_.begin(), saved_.end(),
                     [&](const Profile& p) { return p.name == name; });
}
std::vector<AccessPoint> Wifi::choices() const {
  auto result = nearby_;
  for (const auto& p : saved_)
    if (std::none_of(result.begin(), result.end(), [&](const auto& a) { return a.name == p.name; }))
      result.push_back({p.name, !p.password.empty()});
  return result;
}
void Wifi::scan() {
  if (scanning || connecting)
    return;
  scanning = radioScan();
  if (!scanning)
    status = "Scan failed";
  scanDeadline_ = radioMillis() + 15000;
  ++revision;
}
void Wifi::connect(std::string name, std::string password) {
  cancel();
  target = std::move(name);
  password_ = std::move(password);
  connecting = radioConnect(target, password_);
  status = connecting ? "Connecting" : "Connection failed";
  deadline_ = radioMillis() + 20000;
  ++revision;
}
void Wifi::reconnect(const std::string& name) {
  for (const auto& p : saved_)
    if (p.name == name) {
      connect(p.name, p.password);
      automatic_ = true;
      if (!connecting)
        retryAt_ = radioMillis() + 10000;
      return;
    }
}
void Wifi::cancel() {
  radioDisconnect();
  connecting = scanning = automatic_ = false;
  retryAt_ = 0;
  target.clear();
  ip.clear();
  password_.clear();
  status = "Offline";
  ++revision;
}
void Wifi::forget(const std::string& name) {
  auto profiles = saved_;
  profiles.erase(std::remove_if(profiles.begin(), profiles.end(),
                                [&](const auto& p) { return p.name == name; }),
                 profiles.end());
  if (!persist(profiles)) {
    status = "Could not save network";
    ++revision;
    return;
  }
  saved_ = std::move(profiles);
  if (target == name)
    cancel();
  ++revision;
}
void Wifi::failed(const char* reason) {
  radioDisconnect();
  ip.clear();
  connecting = false;
  status = reason;
  ++revision;
  if (automatic_)
    retryAt_ = radioMillis() + 10000;
}
void Wifi::tick() {
  auto e = radioPoll();
  uint64_t now = radioMillis();
  if (scanning &&
      (e.type == RadioEvent::Scan || e.type == RadioEvent::ScanError || now >= scanDeadline_)) {
    scanning = false;
    if (e.type == RadioEvent::Scan)
      nearby_ = std::move(e.networks);
    else
      status = "Scan failed";
    ++revision;
  }
  if (!target.empty() && e.name == target) {
    if (connecting && e.type == RadioEvent::Connected) {
      ip = e.ip;
      connecting = false;
      status = "Connected";
      ++revision;
      auto updated = saved_;
      updated.erase(std::remove_if(updated.begin(), updated.end(),
                                   [&](const auto& p) { return p.name == target; }),
                    updated.end());
      updated.insert(updated.begin(), {target, password_});
      if (!saved_.empty() && saved_.front().name == target && saved_.front().password == password_)
        automatic_ = true;
      else if (persist(updated)) {
        saved_ = std::move(updated);
        automatic_ = true;
      } else
        status = "Could not save network";
    } else if ((connecting || !ip.empty()) &&
               (e.type == RadioEvent::Lost || e.type == RadioEvent::BadPassword))
      failed(e.type == RadioEvent::Lost ? "Disconnected" : "Incorrect password");
  }
  if (connecting && now >= deadline_)
    failed("Connection timed out");
  if (retryAt_ && now >= retryAt_ && !scanning)
    reconnect(target);
}
}

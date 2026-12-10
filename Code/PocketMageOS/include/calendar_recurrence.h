#pragma once
#include <algorithm>
#include <cctype>
#include <string>

// Date strings use the sortable YYYYMMDD representation stored by Calendar.
inline bool calendarOccursOn(const std::string& start, std::string rule, const std::string& date,
                             int month, int day, int weekday) {
  if (date == start)
    return true;
  if (date < start || month < 1 || month > 12 || weekday < 0 || weekday > 6)
    return false;
  static const char* const weekdays[] = {"SU", "MO", "TU", "WE", "TH", "FR", "SA"};
  static const char* const months[] = {"JAN", "FEB", "MAR", "APR", "MAY", "JUN",
                                       "JUL", "AUG", "SEP", "OCT", "NOV", "DEC"};
  std::transform(rule.begin(), rule.end(), rule.begin(),
                 [](unsigned char c) { return std::toupper(c); });
  if (rule == "DAILY")
    return true;
  const std::string wd = weekdays[weekday];
  if (rule.compare(0, 7, "WEEKLY ") == 0) {
    const size_t first = rule.find_first_not_of(' ', 7);
    if (first == rule.npos)
      return false;
    for (size_t i = first; i + 1 < rule.size(); i += 2)
      if (rule.compare(i, 2, wd) == 0)
        return true;
  }
  const std::string ordinal = std::to_string(1 + (day - 1) / 7) + wd;
  if (rule.compare(0, 8, "MONTHLY ") == 0)
    return rule.substr(8) == std::to_string(day) || rule.substr(8) == ordinal;
  if (rule.compare(0, 7, "YEARLY ") == 0) {
    std::string name = months[month - 1];
    return rule.substr(7) == name + date.substr(6, 2) || rule.substr(7) == ordinal + " " + name;
  }
  return false;
}

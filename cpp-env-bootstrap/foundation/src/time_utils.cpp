#include <foundation/time_utils.h>

#include <chrono>
#include <cstdio>
#include <ctime>
#include <string>

namespace appfw {

std::int64_t nowMillis() {
  using namespace std::chrono;
  return duration_cast<milliseconds>(system_clock::now().time_since_epoch()).count();
}

std::string formatIso8601Utc(std::int64_t millis) {
  std::int64_t secs = millis / 1000;
  int ms = static_cast<int>(millis % 1000);
  if (ms < 0) { // 让毫秒非负，向 1970 之前正确取整
    ms += 1000;
    secs -= 1;
  }
  const std::time_t t = static_cast<std::time_t>(secs);
  std::tm tm{};
#ifdef _WIN32
  gmtime_s(&tm, &t);
#else
  gmtime_r(&t, &tm);
#endif
  char buf[32];
  std::snprintf(buf, sizeof(buf), "%04d-%02d-%02dT%02d:%02d:%02d.%03dZ",
                tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday, tm.tm_hour, tm.tm_min,
                tm.tm_sec, ms);
  return std::string(buf);
}

bool parseIso8601(std::string_view text, std::int64_t& millisOut) {
  const std::string s(text);
  // 最短合法形式 "YYYY-MM-DDTHH:MM:SSZ" 长度 20。
  if (s.size() < 20) return false;

  int year = 0, mon = 0, day = 0, hour = 0, min = 0, sec = 0;
  if (std::sscanf(s.c_str(), "%4d-%2d-%2dT%2d:%2d:%2d", &year, &mon, &day, &hour,
                  &min, &sec) != 6) {
    return false;
  }

  std::size_t pos = 19; // "YYYY-MM-DDTHH:MM:SS" 之后
  int ms = 0;
  if (pos < s.size() && s[pos] == '.') {
    ++pos;
    int digits = 0, val = 0;
    while (pos < s.size() && s[pos] >= '0' && s[pos] <= '9') {
      if (digits < 3) val = val * 10 + (s[pos] - '0');
      ++digits;
      ++pos;
    }
    if (digits == 0) return false;
    while (digits < 3) { // ".5" => 500ms
      val *= 10;
      ++digits;
    }
    ms = val;
  }
  if (pos >= s.size() || s[pos] != 'Z') return false;
  ++pos;
  if (pos != s.size()) return false; // 仅接受 Z 结尾，不接纳其他时区

  if (mon < 1 || mon > 12 || day < 1 || day > 31 || hour < 0 || hour > 23 ||
      min < 0 || min > 59 || sec < 0 || sec > 60) {
    return false;
  }

  std::tm tm{};
  tm.tm_year = year - 1900;
  tm.tm_mon = mon - 1;
  tm.tm_mday = day;
  tm.tm_hour = hour;
  tm.tm_min = min;
  tm.tm_sec = sec;
#ifdef _WIN32
  const std::time_t t = _mkgmtime(&tm);
#else
  const std::time_t t = timegm(&tm);
#endif
  if (t == static_cast<std::time_t>(-1)) return false;

  millisOut = static_cast<std::int64_t>(t) * 1000 + ms;
  return true;
}

} // namespace appfw

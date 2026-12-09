#pragma once
// IST (UTC+05:30, no DST) helpers. All functions are pure: time is always injected
// as unix seconds, never read from the system clock.
#include <cstdio>
#include <string>

#include "trendline/types.hpp"

namespace trendline::ist {

inline constexpr Seconds kOffset = 5 * 3600 + 30 * 60;
inline constexpr Seconds kDay = 86400;

inline Seconds floor_div(Seconds a, Seconds b) { return a / b - ((a % b != 0) && ((a < 0) != (b < 0))); }

// Unix seconds of 00:00 IST of the day containing t.
inline Seconds day_start(Seconds t) { return floor_div(t + kOffset, kDay) * kDay - kOffset; }
inline Seconds next_day_start(Seconds t) { return day_start(t) + kDay; }
inline bool same_day(Seconds a, Seconds b) { return day_start(a) == day_start(b); }

// Minutes since 00:00 IST, 0..1439.
inline int minute_of_day(Seconds t) { return static_cast<int>((t - day_start(t)) / 60); }

// 0 = Sunday .. 6 = Saturday (IST calendar).
inline int weekday(Seconds t) {
  const Seconds days = floor_div(t + kOffset, kDay);  // days since 1970-01-01 (a Thursday)
  return static_cast<int>(((days % 7) + 7 + 4) % 7);
}

inline int hhmm(int hour, int minute) { return hour * 60 + minute; }

// "HH:MM" for a minute-of-day value.
inline std::string format_minute(int m) {
  char buf[16];
  std::snprintf(buf, sizeof buf, "%02d:%02d", m / 60, m % 60);
  return buf;
}

// "YYYY-MM-DD" of the IST date containing t.
inline std::string date_string(Seconds t) {
  Seconds z = floor_div(t + kOffset, kDay) + 719468;  // civil-from-days (H. Hinnant)
  const Seconds era = floor_div(z, 146097);
  const Seconds doe = z - era * 146097;
  const Seconds yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
  Seconds y = yoe + era * 400;
  const Seconds doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
  const Seconds mp = (5 * doy + 2) / 153;
  const Seconds d = doy - (153 * mp + 2) / 5 + 1;
  const Seconds m = mp < 10 ? mp + 3 : mp - 9;
  if (m <= 2) ++y;
  char buf[96];
  std::snprintf(buf, sizeof buf, "%04ld-%02ld-%02ld", static_cast<long>(y), static_cast<long>(m),
                static_cast<long>(d));
  return buf;
}

// True when start <= minute_of_day(t) < end (a window that wraps midnight is not supported).
inline bool in_window(Seconds t, int start_minute, int end_minute) {
  const int m = minute_of_day(t);
  return m >= start_minute && m < end_minute;
}

}  // namespace trendline::ist

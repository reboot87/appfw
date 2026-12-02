#pragma once

#include <charconv>
#include <iomanip>
#include <sstream>
#include <string>
#include <string_view>

// C++17 无 std::format，这里用 ostringstream 实现一个调用点兼容的子集：
//   {}        默认输出
//   {:.Nf}    定点小数，N 位精度（如 {:.2f}）
//   {:0Nx}    十六进制，宽度 N，前导 0（如 {:04x}；也接受 {:Nx} 空格填充）
// 横切设施，调用点尽早统一到此 API。预留 APPFW_USE_FMT 开关，未来可换 fmt 后端
// 而调用点不变（默认 OFF，不引入第三方）。
namespace appfw {
namespace detail {

inline int parseInt(std::string_view s, int fallback) {
  if (s.empty()) return fallback;
  int v = 0;
  const auto r = std::from_chars(s.data(), s.data() + s.size(), v);
  return r.ec == std::errc() ? v : fallback;
}

// 按 spec（':' 之后、不含括号的内容）输出单个值。
template <typename T>
void writeValue(std::ostringstream& os, std::string_view spec, const T& value) {
  if (spec.empty()) {
    os << value;
    return;
  }
  const char kind = spec.back();
  if (kind == 'f') {
    const auto dot = spec.find('.');
    const int prec = (dot == std::string_view::npos)
                         ? 6
                         : parseInt(spec.substr(dot + 1, spec.size() - dot - 2), 6);
    os << std::fixed << std::setprecision(prec) << value;
  } else if (kind == 'x') {
    std::string_view num = spec.substr(0, spec.size() - 1); // 去掉 'x'
    char fill = ' ';
    if (!num.empty() && num.front() == '0') {
      fill = '0';
      num.remove_prefix(1);
    }
    const int width = parseInt(num, 0);
    os << std::hex << std::setfill(fill) << std::setw(width) << value;
  } else {
    os << value;
  }
  // 复位流状态，避免 fixed/hex/setfill 泄漏到后续输出。
  os.unsetf(std::ios::floatfield | std::ios::basefield);
  os.precision(6);
  os.fill(' ');
  os.width(0);
}

inline void formatInto(std::ostringstream& os, std::string_view fmt) {
  os << fmt; // 无剩余参数：原样输出
}

template <typename T, typename... Rest>
void formatInto(std::ostringstream& os, std::string_view fmt, const T& value,
                const Rest&... rest) {
  const auto open = fmt.find('{');
  if (open == std::string_view::npos) {
    os << fmt;
    return;
  }
  os << fmt.substr(0, open);
  const auto close = fmt.find('}', open);
  if (close == std::string_view::npos) {
    os << fmt.substr(open);
    return;
  }
  const std::string_view inner = fmt.substr(open + 1, close - open - 1);
  std::string_view spec;
  if (!inner.empty() && inner.front() == ':') spec = inner.substr(1);
  writeValue(os, spec, value);
  formatInto(os, fmt.substr(close + 1), rest...);
}

} // namespace detail

template <typename... Args>
std::string format(std::string_view fmt, const Args&... args) {
  std::ostringstream os;
  detail::formatInto(os, fmt, args...);
  return os.str();
}

} // namespace appfw

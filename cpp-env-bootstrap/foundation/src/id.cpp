#include <foundation/id.h>

#include <array>
#include <cstdio>
#include <random>

namespace appfw {

std::string newUuid() {
  static thread_local std::mt19937_64 rng{std::random_device{}()};

  std::array<unsigned int, 16> b{};
  for (auto& byte : b) byte = static_cast<unsigned int>(rng() & 0xFFu);

  b[6] = (b[6] & 0x0Fu) | 0x40u; // version 4
  b[8] = (b[8] & 0x3Fu) | 0x80u; // variant 1 (RFC 4122)

  char buf[37];
  std::snprintf(buf, sizeof(buf),
                "%02x%02x%02x%02x-%02x%02x-%02x%02x-%02x%02x-%02x%02x%02x%02x%02x%02x",
                b[0], b[1], b[2], b[3], b[4], b[5], b[6], b[7], b[8], b[9], b[10],
                b[11], b[12], b[13], b[14], b[15]);
  return std::string(buf);
}

} // namespace appfw

#pragma once

#include <foundation/foundation_api.h>
#include <foundation/result.h>

#include <cstddef>
#include <string>
#include <string_view>

namespace appfw {

// 加密原语：AES-256-GCM / SHA-256 / HMAC-SHA256 / CSPRNG。
// 第三方（mbedTLS）只出现在 foundation/src/crypto.cpp 内部，公开头零依赖。
// 关闭 APPFW_USE_MBEDTLS 时所有函数退化为空/错误（桩）。

inline constexpr std::size_t kAes256KeySize = 32;   // AES-256 密钥长度
inline constexpr std::size_t kGcmNonceSize = 12;    // GCM 推荐 nonce 长度
inline constexpr std::size_t kGcmTagSize = 16;      // GCM 认证标签长度
inline constexpr std::size_t kSha256Size = 32;

// SHA-256，返回 32 字节原始摘要。
APPFW_API std::string sha256(std::string_view data);
APPFW_API std::string sha256Hex(std::string_view data);

// HMAC-SHA256，返回 32 字节原始 MAC。
APPFW_API std::string hmacSha256(std::string_view key, std::string_view data);
APPFW_API std::string hmacSha256Hex(std::string_view key, std::string_view data);

// 密码学安全随机字节。失败返回空串。
APPFW_API std::string randomBytes(std::size_t count);

// AES-256-GCM 加解密。
// 密钥必须恰好 32 字节；加密返回 blob = nonce(12) || ciphertext || tag(16)。
// aad 为附加认证数据（不加密但参与认证），解密时必须与加密时一致。
APPFW_API Result<std::string> aesGcmEncrypt(std::string_view key,
                                            std::string_view plaintext,
                                            std::string_view aad = {});
APPFW_API Result<std::string> aesGcmDecrypt(std::string_view key,
                                            std::string_view blob,
                                            std::string_view aad = {});

// 安全擦除：尽量不被编译器优化掉，用于清内存中的密钥/明文。
APPFW_API void secureErase(void* data, std::size_t size);
APPFW_API void secureClear(std::string& value);

} // namespace appfw

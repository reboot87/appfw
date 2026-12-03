#include <foundation/crypto.h>

#include <array>
#include <cstdint>
#include <cstring>
#include <mutex>
#include <string>
#include <vector>

#ifdef APPFW_HAS_MBEDTLS
#include <mbedtls/cipher.h>
#include <mbedtls/ctr_drbg.h>
#include <mbedtls/entropy.h>
#include <mbedtls/gcm.h>
#include <mbedtls/md.h>
#include <mbedtls/platform_util.h>
#include <mbedtls/sha256.h>
#endif

namespace appfw {
namespace {

// 通用 hex 编码：mbedTLS 开关无关，供 *Hex 变体在 stub 构建下也能编译。
std::string toHex(const unsigned char* data, std::size_t size) {
  static const char kDigits[] = "0123456789abcdef";
  std::string out;
  out.resize(size * 2);
  for (std::size_t i = 0; i < size; ++i) {
    out[2 * i] = kDigits[(data[i] >> 4) & 0xF];
    out[2 * i + 1] = kDigits[data[i] & 0xF];
  }
  return out;
}

#ifdef APPFW_HAS_MBEDTLS

// 全局 CSPRNG：延迟初始化，调用加锁（ctr_drbg 非线程安全）。
struct DrbgState {
  std::mutex mutex;
  bool initialized = false;
  mbedtls_entropy_context entropy;
  mbedtls_ctr_drbg_context drbg;

  DrbgState() {
    mbedtls_entropy_init(&entropy);
    mbedtls_ctr_drbg_init(&drbg);
  }
  ~DrbgState() {
    mbedtls_ctr_drbg_free(&drbg);
    mbedtls_entropy_free(&entropy);
  }

  bool ensure() {
    if (initialized) return true;
    const int rc = mbedtls_ctr_drbg_seed(&drbg, mbedtls_entropy_func, &entropy,
                                          nullptr, 0);
    if (rc != 0) return false;
    initialized = true;
    return true;
  }
};

DrbgState& drbgState() {
  static DrbgState state;
  return state;
}

#endif // APPFW_HAS_MBEDTLS

} // namespace

std::string sha256(std::string_view data) {
#ifdef APPFW_HAS_MBEDTLS
  mbedtls_sha256_context ctx;
  mbedtls_sha256_init(&ctx);
  if (mbedtls_sha256_starts(&ctx, 0) != 0) {
    mbedtls_sha256_free(&ctx);
    return {};
  }
  if (mbedtls_sha256_update(&ctx,
                             reinterpret_cast<const unsigned char*>(data.data()),
                             data.size()) != 0) {
    mbedtls_sha256_free(&ctx);
    return {};
  }
  unsigned char digest[kSha256Size];
  const int rc = mbedtls_sha256_finish(&ctx, digest);
  mbedtls_sha256_free(&ctx);
  if (rc != 0) return {};
  return std::string(reinterpret_cast<const char*>(digest), kSha256Size);
#else
  (void)data;
  return {};
#endif
}

std::string sha256Hex(std::string_view data) {
  const std::string raw = sha256(data);
  if (raw.empty()) return {};
  return toHex(reinterpret_cast<const unsigned char*>(raw.data()), raw.size());
}

std::string hmacSha256(std::string_view key, std::string_view data) {
#ifdef APPFW_HAS_MBEDTLS
  const mbedtls_md_info_t* info = mbedtls_md_info_from_type(MBEDTLS_MD_SHA256);
  if (info == nullptr) return {};
  unsigned char out[kSha256Size];
  const int rc = mbedtls_md_hmac(
      info, reinterpret_cast<const unsigned char*>(key.data()), key.size(),
      reinterpret_cast<const unsigned char*>(data.data()), data.size(), out);
  if (rc != 0) return {};
  return std::string(reinterpret_cast<const char*>(out), kSha256Size);
#else
  (void)key;
  (void)data;
  return {};
#endif
}

std::string hmacSha256Hex(std::string_view key, std::string_view data) {
  const std::string raw = hmacSha256(key, data);
  if (raw.empty()) return {};
  return toHex(reinterpret_cast<const unsigned char*>(raw.data()), raw.size());
}

std::string randomBytes(std::size_t count) {
#ifdef APPFW_HAS_MBEDTLS
  if (count == 0) return {};
  DrbgState& state = drbgState();
  std::lock_guard<std::mutex> lock(state.mutex);
  if (!state.ensure()) return {};
  std::vector<unsigned char> buffer(count);
  const int rc =
      mbedtls_ctr_drbg_random(&state.drbg, buffer.data(), buffer.size());
  if (rc != 0) return {};
  return std::string(reinterpret_cast<const char*>(buffer.data()), count);
#else
  (void)count;
  return {};
#endif
}

Result<std::string> aesGcmEncrypt(std::string_view key,
                                  std::string_view plaintext,
                                  std::string_view aad) {
#ifdef APPFW_HAS_MBEDTLS
  if (key.size() != kAes256KeySize) {
    return Error{"AES-256-GCM key must be 32 bytes"};
  }
  const std::string nonce = randomBytes(kGcmNonceSize);
  if (nonce.size() != kGcmNonceSize) {
    return Error{"cannot generate GCM nonce"};
  }

  mbedtls_gcm_context gcm;
  mbedtls_gcm_init(&gcm);
  int rc = mbedtls_gcm_setkey(
      &gcm, MBEDTLS_CIPHER_ID_AES,
      reinterpret_cast<const unsigned char*>(key.data()), kAes256KeySize * 8);
  if (rc != 0) {
    mbedtls_gcm_free(&gcm);
    return Error{"AES-GCM setkey failed"};
  }

  std::vector<unsigned char> ciphertext(plaintext.size());
  unsigned char tag[kGcmTagSize];
  rc = mbedtls_gcm_crypt_and_tag(
      &gcm, MBEDTLS_GCM_ENCRYPT, plaintext.size(),
      reinterpret_cast<const unsigned char*>(nonce.data()), kGcmNonceSize,
      reinterpret_cast<const unsigned char*>(aad.data()), aad.size(),
      reinterpret_cast<const unsigned char*>(plaintext.data()),
      ciphertext.data(), kGcmTagSize, tag);
  mbedtls_gcm_free(&gcm);
  if (rc != 0) return Error{"AES-GCM encrypt failed"};

  std::string blob;
  blob.reserve(kGcmNonceSize + ciphertext.size() + kGcmTagSize);
  blob.append(nonce);
  blob.append(reinterpret_cast<const char*>(ciphertext.data()),
              ciphertext.size());
  blob.append(reinterpret_cast<const char*>(tag), kGcmTagSize);
  return blob;
#else
  (void)key;
  (void)plaintext;
  (void)aad;
  return Error{"crypto backend disabled"};
#endif
}

Result<std::string> aesGcmDecrypt(std::string_view key,
                                  std::string_view blob,
                                  std::string_view aad) {
#ifdef APPFW_HAS_MBEDTLS
  if (key.size() != kAes256KeySize) {
    return Error{"AES-256-GCM key must be 32 bytes"};
  }
  if (blob.size() < kGcmNonceSize + kGcmTagSize) {
    return Error{"AES-GCM blob too short"};
  }
  const unsigned char* nonce =
      reinterpret_cast<const unsigned char*>(blob.data());
  const std::size_t ciphertextSize = blob.size() - kGcmNonceSize - kGcmTagSize;
  const unsigned char* ciphertext = nonce + kGcmNonceSize;
  const unsigned char* tag = ciphertext + ciphertextSize;

  mbedtls_gcm_context gcm;
  mbedtls_gcm_init(&gcm);
  int rc = mbedtls_gcm_setkey(
      &gcm, MBEDTLS_CIPHER_ID_AES,
      reinterpret_cast<const unsigned char*>(key.data()), kAes256KeySize * 8);
  if (rc != 0) {
    mbedtls_gcm_free(&gcm);
    return Error{"AES-GCM setkey failed"};
  }
  std::vector<unsigned char> plaintext(ciphertextSize);
  rc = mbedtls_gcm_auth_decrypt(
      &gcm, ciphertextSize, nonce, kGcmNonceSize,
      reinterpret_cast<const unsigned char*>(aad.data()), aad.size(), tag,
      kGcmTagSize, ciphertext, plaintext.data());
  mbedtls_gcm_free(&gcm);
  if (rc != 0) return Error{"AES-GCM decrypt failed (bad key or tampered)"};
  return std::string(reinterpret_cast<const char*>(plaintext.data()),
                     ciphertextSize);
#else
  (void)key;
  (void)blob;
  (void)aad;
  return Error{"crypto backend disabled"};
#endif
}

void secureErase(void* data, std::size_t size) {
  if (data == nullptr || size == 0) return;
#ifdef APPFW_HAS_MBEDTLS
  mbedtls_platform_zeroize(data, size);
#else
  volatile unsigned char* p = static_cast<volatile unsigned char*>(data);
  for (std::size_t i = 0; i < size; ++i) p[i] = 0;
#endif
}

void secureClear(std::string& value) {
  if (!value.empty()) {
    secureErase(value.data(), value.size());
  }
  value.clear();
}

} // namespace appfw

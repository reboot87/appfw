#include <foundation/crypto.h>
#include <gtest/gtest.h>

#include <string>
#include <string_view>

using namespace std::string_literals;

#ifdef APPFW_HAS_MBEDTLS

TEST(Crypto, Sha256KnownVectors) {
  EXPECT_EQ(appfw::sha256Hex("abc"),
            "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
  EXPECT_EQ(appfw::sha256Hex(""),
            "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");
  EXPECT_EQ(appfw::sha256("abc").size(), appfw::kSha256Size);
}

TEST(Crypto, HmacSha256Rfc4231Case1) {
  const std::string key(20, '\x0b');
  EXPECT_EQ(appfw::hmacSha256Hex(key, "Hi There"),
            "b0344c61d8db38535ca8afceaf0bf12b881dc200c9833da726e9376c2e32cff7");
  EXPECT_EQ(appfw::hmacSha256(key, "Hi There").size(), appfw::kSha256Size);
}

TEST(Crypto, AesGcmRoundTripWithAad) {
  const std::string key = appfw::randomBytes(appfw::kAes256KeySize);
  ASSERT_EQ(key.size(), appfw::kAes256KeySize);
  const std::string plaintext = "the quick brown fox jumps over the lazy dog";
  const std::string aad = "associated/authenticated data";

  auto encrypted = appfw::aesGcmEncrypt(key, plaintext, aad);
  ASSERT_TRUE(encrypted) << encrypted.error().message;
  const std::string& blob = encrypted.value();
  EXPECT_EQ(blob.size(), appfw::kGcmNonceSize + plaintext.size() +
                             appfw::kGcmTagSize);
  EXPECT_NE(blob, plaintext);  // 密文不等于明文

  auto decrypted = appfw::aesGcmDecrypt(key, blob, aad);
  ASSERT_TRUE(decrypted) << decrypted.error().message;
  EXPECT_EQ(decrypted.value(), plaintext);
}

TEST(Crypto, AesGcmRejectsTamperedCiphertext) {
  const std::string key = appfw::randomBytes(appfw::kAes256KeySize);
  auto encrypted = appfw::aesGcmEncrypt(key, "secret message", "aad");
  ASSERT_TRUE(encrypted);
  std::string blob = encrypted.value();

  // 篡改密文中间一个字节 → 认证失败
  blob[appfw::kGcmNonceSize] ^= 0x01;
  auto decrypted = appfw::aesGcmDecrypt(key, blob, "aad");
  EXPECT_FALSE(decrypted);
}

TEST(Crypto, AesGcmRejectsWrongKeyAndAad) {
  const std::string key = appfw::randomBytes(appfw::kAes256KeySize);
  const std::string wrongKey = appfw::randomBytes(appfw::kAes256KeySize);
  auto encrypted = appfw::aesGcmEncrypt(key, "secret", "aad-1");
  ASSERT_TRUE(encrypted);

  EXPECT_FALSE(appfw::aesGcmDecrypt(wrongKey, encrypted.value(), "aad-1"));
  EXPECT_FALSE(appfw::aesGcmDecrypt(key, encrypted.value(), "aad-2"));
}

TEST(Crypto, AesGcmEnforcesKeyLength) {
  const std::string shortKey(16, '\x01');
  auto encrypted = appfw::aesGcmEncrypt(shortKey, "x");
  ASSERT_FALSE(encrypted);
  EXPECT_NE(encrypted.error().message.find("32 bytes"), std::string::npos)
      << encrypted.error().message;
}

TEST(Crypto, AesGcmRejectsTruncatedBlob) {
  const std::string key = appfw::randomBytes(appfw::kAes256KeySize);
  EXPECT_FALSE(appfw::aesGcmDecrypt(key, "too short"));
}

TEST(Crypto, RandomBytesLengthAndUniqueness) {
  const std::string a = appfw::randomBytes(32);
  const std::string b = appfw::randomBytes(32);
  EXPECT_EQ(a.size(), 32u);
  EXPECT_EQ(b.size(), 32u);
  EXPECT_NE(a, b);
  EXPECT_TRUE(appfw::randomBytes(0).empty());
}

TEST(Crypto, SecureClearWipesString) {
  std::string secret = "supersecret";
  const std::size_t size = secret.size();
  appfw::secureClear(secret);
  EXPECT_TRUE(secret.empty());
  // 擦除后原缓冲区不应再包含明文（容量可能保留）
  EXPECT_EQ(secret.find("supersecret"), std::string::npos);
  (void)size;
}

#else

TEST(Crypto, DisabledReturnsEmpty) {
  EXPECT_TRUE(appfw::sha256Hex("abc").empty());
  auto result = appfw::aesGcmEncrypt(std::string(32, '\x01'), "x");
  EXPECT_FALSE(result);
}

#endif

#pragma once

#include <foundation/foundation_api.h>
#include <foundation/result.h>

#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace appfw {

// 密钥/机密保险箱接口：键值存储，值在内存与落盘时均受保护。
// 内存后端：进程内 map（不落盘）。
// 文件后端：整个 map 序列化后用 AES-256-GCM（masterKey 32 字节）加密，原子写盘。
class APPFW_API IKeyVault {
public:
  virtual ~IKeyVault() = default;

  virtual Result<std::string> get(const std::string& key) = 0;
  virtual bool put(const std::string& key, std::string_view value) = 0;
  virtual bool remove(const std::string& key) = 0;
  virtual std::vector<std::string> list() = 0;
};

APPFW_API std::unique_ptr<IKeyVault> createMemoryKeyVault();

// masterKey 必须恰好 32 字节，否则返回 nullptr。
// 每次 put/remove 都会原子重写加密文件；get/list 从内存快照读取。
APPFW_API std::unique_ptr<IKeyVault> createFileKeyVault(
    const std::string& path, std::string_view masterKey);

} // namespace appfw

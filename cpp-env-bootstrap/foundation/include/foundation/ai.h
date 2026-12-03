#pragma once

#include <foundation/cancellation_token.h>
#include <foundation/foundation_api.h>
#include <foundation/result.h>

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace appfw {

// 传输无关的 AI 客户端抽象：请求/响应只使用标准库类型，
// 具体后端（OpenAI 兼容 REST、本地模型、Mock）由工厂注入。

struct AiMessage {
  std::string role;    // system / user / assistant
  std::string content;
};

struct AiChatRequest {
  std::string model;                 // 空则使用客户端默认模型
  std::vector<AiMessage> messages;
  double temperature = -1.0;         // < 0 不发送
  int maxTokens = 0;                 // <= 0 不发送
  bool stream = false;
};

struct AiUsage {
  int promptTokens = 0;
  int completionTokens = 0;
  int totalTokens = 0;
};

struct AiChatResponse {
  std::string id;
  std::string model;
  std::string content;               // 非流式：完整回复；流式：拼接后的回复
  std::string finishReason;
  AiUsage usage;
  std::string rawJson;               // 非流式的原始响应体（便于读取扩展字段）
};

struct AiStreamChunk {
  std::string delta;                 // 本次增量文本（可能为空）
  std::string finishReason;          // 仅在最后一个有效块出现
  bool done = false;                 // 收到 [DONE] 时为 true
};

// 返回 false 表示调用方主动终止接收；此时 chatStream 返回已拼接的部分结果。
using AiStreamCallback = std::function<bool(const AiStreamChunk& chunk)>;

struct AiClientOptions {
  std::string baseUrl = "https://api.openai.com/v1";
  std::string apiKey;
  std::string organization;
  std::string defaultModel;
  std::uint32_t timeoutMs = 60000;
};

class APPFW_API IAiClient {
public:
  virtual ~IAiClient() = default;

  virtual Result<AiChatResponse> chat(
      const AiChatRequest& request,
      CancellationToken cancellationToken = {}) = 0;

  virtual Result<AiChatResponse> chatStream(
      const AiChatRequest& request, AiStreamCallback onChunk,
      CancellationToken cancellationToken = {}) = 0;
};

// OpenAI 兼容的 Chat Completions 客户端：
//   POST {baseUrl}/chat/completions
// 底层复用 foundation 的 IHttpClient；无第三方符号泄漏到公开头。
APPFW_API std::unique_ptr<IAiClient> createOpenAiCompatibleClient(
    AiClientOptions options);

} // namespace appfw

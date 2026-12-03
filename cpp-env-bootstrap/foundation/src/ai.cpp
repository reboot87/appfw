#include <foundation/ai.h>

#include <foundation/http.h>

#include <algorithm>
#include <exception>
#include <string>
#include <utility>
#include <vector>

#ifdef APPFW_HAS_NLOHMANN
#include <foundation/json.h>
#endif

namespace appfw {
namespace {

std::string trimTrailingSlash(std::string value) {
  while (!value.empty() && value.back() == '/') value.pop_back();
  return value;
}

// IHttpClient 的 baseUrl 必须是 scheme://host:port；把用户传入的路径前缀
// （如 https://api.openai.com/v1）拆出来，拼到 endpoint 上。
struct BaseUrlParts {
  std::string origin;
  std::string path;
};

BaseUrlParts splitBaseUrl(const std::string& url) {
  BaseUrlParts parts;
  const std::size_t scheme = url.find("://");
  const std::size_t pathStart =
      scheme == std::string::npos ? std::string::npos
                                  : url.find('/', scheme + 3);
  if (pathStart == std::string::npos) {
    parts.origin = url;
    return parts;
  }
  parts.origin = url.substr(0, pathStart);
  parts.path = url.substr(pathStart);
  while (!parts.path.empty() && parts.path.back() == '/') parts.path.pop_back();
  return parts;
}

#ifdef APPFW_HAS_NLOHMANN

std::string briefBody(const std::string& body, std::size_t limit = 512) {
  if (body.size() <= limit) return body;
  return body.substr(0, limit) + "...";
}

Result<AiChatResponse> parseChatResponse(const HttpResponse& http) {
  if (http.status < 200 || http.status >= 300) {
    return Error{"AI endpoint returned HTTP " + std::to_string(http.status) +
                 ": " + briefBody(http.body)};
  }
  json document;
  try {
    document = json::parse(http.body);
  } catch (const std::exception&) {
    return Error{"AI response is not valid JSON"};
  }

  AiChatResponse response;
  response.rawJson = http.body;
  if (document.contains("id") && document["id"].is_string()) {
    response.id = document["id"].get<std::string>();
  }
  if (document.contains("model") && document["model"].is_string()) {
    response.model = document["model"].get<std::string>();
  }
  if (document.contains("usage") && document["usage"].is_object()) {
    const auto& usage = document["usage"];
    if (usage.contains("prompt_tokens") && usage["prompt_tokens"].is_number_integer()) {
      response.usage.promptTokens = usage["prompt_tokens"].get<int>();
    }
    if (usage.contains("completion_tokens") &&
        usage["completion_tokens"].is_number_integer()) {
      response.usage.completionTokens = usage["completion_tokens"].get<int>();
    }
    if (usage.contains("total_tokens") && usage["total_tokens"].is_number_integer()) {
      response.usage.totalTokens = usage["total_tokens"].get<int>();
    }
  }
  if (!document.contains("choices") || !document["choices"].is_array() ||
      document["choices"].empty()) {
    return Error{"AI response has no choices"};
  }
  const auto& choice = document["choices"][0];
  if (choice.contains("message") && choice["message"].is_object() &&
      choice["message"].contains("content") &&
      choice["message"]["content"].is_string()) {
    response.content = choice["message"]["content"].get<std::string>();
  }
  if (choice.contains("finish_reason") && choice["finish_reason"].is_string()) {
    response.finishReason = choice["finish_reason"].get<std::string>();
  }
  return response;
}

#endif // APPFW_HAS_NLOHMANN

class OpenAiClient final : public IAiClient {
public:
  explicit OpenAiClient(AiClientOptions options) : options_(std::move(options)) {
    const BaseUrlParts parts = splitBaseUrl(trimTrailingSlash(options_.baseUrl));
    endpoint_ = parts.path.empty() ? "/chat/completions"
                                   : parts.path + "/chat/completions";
    HttpClientOptions httpOptions;
    httpOptions.baseUrl = parts.origin;
    httpOptions.connectionTimeoutMs =
        std::min<std::uint32_t>(options_.timeoutMs, 10000);
    httpOptions.readTimeoutMs = options_.timeoutMs;
    httpOptions.writeTimeoutMs = options_.timeoutMs;
    http_ = createHttpClient(httpOptions);
  }

  Result<AiChatResponse> chat(const AiChatRequest& request,
                              CancellationToken cancellationToken) override {
    (void)request;
    (void)cancellationToken;
#ifdef APPFW_HAS_NLOHMANN
    if (cancellationToken.isCanceled()) return Error{"AI request canceled"};
    if (request.messages.empty()) {
      return Error{"AI request requires at least one message"};
    }

    HttpRequest httpRequest;
    httpRequest.method = "POST";
    httpRequest.target = endpoint_;
    httpRequest.headers = buildHeaders(false);
    httpRequest.body = buildBody(request, false);

    auto result = http_->request(httpRequest, {}, cancellationToken);
    if (!result) {
      return Error{"AI request failed: " + result.error().message};
    }
    return parseChatResponse(result.value());
#else
    return Error{"AI adapter requires the JSON backend"};
#endif
  }

  Result<AiChatResponse> chatStream(const AiChatRequest& request,
                                    AiStreamCallback onChunk,
                                    CancellationToken cancellationToken) override {
    (void)request;
    (void)onChunk;
    (void)cancellationToken;
#ifdef APPFW_HAS_NLOHMANN
    if (cancellationToken.isCanceled()) return Error{"AI request canceled"};
    if (request.messages.empty()) {
      return Error{"AI request requires at least one message"};
    }

    HttpRequest httpRequest;
    httpRequest.method = "POST";
    httpRequest.target = endpoint_;
    httpRequest.headers = buildHeaders(true);
    httpRequest.body = buildBody(request, true);

    AiChatResponse response;
    std::string buffer;
    bool consumerStopped = false;
    bool parseFailed = false;
    std::string parseError;

    HttpChunkReceiver receiver = [&](const char* data, std::size_t size) {
      buffer.append(data, size);
      std::size_t newline = std::string::npos;
      while ((newline = buffer.find('\n')) != std::string::npos) {
        std::string line = buffer.substr(0, newline);
        buffer.erase(0, newline + 1);
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.empty() || line.front() == ':') continue;
        if (line.rfind("data:", 0) != 0) continue;

        std::string payload = line.substr(5);
        while (!payload.empty() && payload.front() == ' ') {
          payload.erase(payload.begin());
        }
        if (payload.empty()) continue;

        if (payload == "[DONE]") {
          if (onChunk) {
            AiStreamChunk chunk;
            chunk.done = true;
            if (!onChunk(chunk)) {
              consumerStopped = true;
              return false;
            }
          }
          continue;
        }

        json document;
        try {
          document = json::parse(payload);
        } catch (const std::exception&) {
          parseFailed = true;
          parseError = "AI stream chunk is not valid JSON";
          return false;
        }

        AiStreamChunk chunk;
        if (document.contains("choices") && document["choices"].is_array() &&
            !document["choices"].empty()) {
          const auto& choice = document["choices"][0];
          if (choice.contains("delta") && choice["delta"].is_object() &&
              choice["delta"].contains("content") &&
              choice["delta"]["content"].is_string()) {
            chunk.delta = choice["delta"]["content"].get<std::string>();
          }
          if (choice.contains("finish_reason") &&
              choice["finish_reason"].is_string()) {
            chunk.finishReason = choice["finish_reason"].get<std::string>();
            response.finishReason = chunk.finishReason;
          }
        }
        response.content += chunk.delta;
        if (onChunk && !onChunk(chunk)) {
          consumerStopped = true;
          return false;
        }
      }
      return true;
    };

    auto result = http_->request(httpRequest, receiver, cancellationToken);
    if (!result) {
      if (consumerStopped) return response;
      if (parseFailed) return Error{parseError};
      return Error{"AI stream request failed: " + result.error().message};
    }
    if (result.value().status < 200 || result.value().status >= 300) {
      return Error{"AI endpoint returned HTTP " +
                   std::to_string(result.value().status)};
    }
    return response;
#else
    return Error{"AI adapter requires the JSON backend"};
#endif
  }

private:
  HttpHeaders buildHeaders(bool stream) const {
    HttpHeaders headers;
    headers["Content-Type"] = "application/json";
    headers["Accept"] = stream ? "text/event-stream" : "application/json";
    if (!options_.apiKey.empty()) {
      headers["Authorization"] = "Bearer " + options_.apiKey;
    }
    if (!options_.organization.empty()) {
      headers["OpenAI-Organization"] = options_.organization;
    }
    return headers;
  }

#ifdef APPFW_HAS_NLOHMANN
  std::string buildBody(const AiChatRequest& request, bool stream) const {
    json document;
    document["model"] =
        request.model.empty() ? options_.defaultModel : request.model;
    json messages = json::array();
    for (const auto& message : request.messages) {
      json item;
      item["role"] = message.role;
      item["content"] = message.content;
      messages.push_back(std::move(item));
    }
    document["messages"] = std::move(messages);
    if (request.temperature >= 0.0) {
      document["temperature"] = request.temperature;
    }
    if (request.maxTokens > 0) {
      document["max_tokens"] = request.maxTokens;
    }
    document["stream"] = stream;
    return document.dump();
  }
#endif

  AiClientOptions options_;
  std::string endpoint_ = "/chat/completions";
  std::unique_ptr<IHttpClient> http_;
};

} // namespace

std::unique_ptr<IAiClient> createOpenAiCompatibleClient(
    AiClientOptions options) {
  return std::make_unique<OpenAiClient>(std::move(options));
}

} // namespace appfw

#include <foundation/ai.h>
#include <foundation/http.h>
#ifdef APPFW_HAS_NLOHMANN
#include <foundation/json.h>
#endif
#include <gtest/gtest.h>

#include <chrono>
#include <cstdint>
#include <mutex>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

using namespace std::chrono_literals;

#if defined(APPFW_HAS_HTTP) && defined(APPFW_HAS_NLOHMANN)

namespace {

std::uint16_t startServer(appfw::IHttpServer& server) {
  appfw::HttpServerOptions options;
  options.host = "127.0.0.1";
  options.port = 0;
  options.workerThreads = 4;
  auto result = server.listen(options);
  if (!result) throw std::runtime_error(result.error().message);
  return result.value();
}

appfw::AiClientOptions aiOptions(std::uint16_t port) {
  appfw::AiClientOptions options;
  options.baseUrl = "http://127.0.0.1:" + std::to_string(port) + "/v1";
  options.apiKey = "test-key";
  options.organization = "org-1";
  options.defaultModel = "mock-model";
  options.timeoutMs = 5000;
  return options;
}

appfw::HttpChunkSource sourceFromChunks(std::vector<std::string> chunks) {
  return [chunks = std::move(chunks), index = std::size_t{0}](
             std::size_t) mutable -> appfw::Result<std::string> {
    if (index == chunks.size()) return std::string{};
    return std::move(chunks[index++]);
  };
}

appfw::HttpResponse streamResponse(std::vector<std::string> chunks,
                                   const std::string& contentType =
                                       "text/event-stream") {
  appfw::HttpResponse response;
  response.headers["Content-Type"] = contentType;
  response.bodySource = sourceFromChunks(std::move(chunks));
  return response;
}

std::string drainBody(appfw::IHttpRequestBody& body) {
  std::string payload;
  appfw::Error error;
  body.forEach(
      [&](const char* data, std::size_t size) {
        payload.append(data, size);
        return true;
      },
      error);
  return payload;
}

appfw::HttpResponse jsonResponse(const std::string& body, int status = 200) {
  appfw::HttpResponse response;
  response.status = status;
  response.headers["Content-Type"] = "application/json";
  response.body = body;
  return response;
}

appfw::AiChatRequest simpleRequest() {
  appfw::AiChatRequest request;
  request.messages.push_back({"system", "be concise"});
  request.messages.push_back({"user", "hello"});
  return request;
}

}  // namespace

TEST(AiClient, NonStreamSendsRequestAndParsesResponse) {
  auto server = appfw::createHttpServer();
  std::mutex mutex;
  std::string capturedBody;
  appfw::HttpHeaders capturedHeaders;
  bool captured = false;

  server->route("POST", "/v1/chat/completions",
                [&](const appfw::HttpRequest& request) {
                  {
                    std::lock_guard<std::mutex> lock(mutex);
                    capturedBody = request.body;
                    capturedHeaders = request.headers;
                    captured = true;
                  }
                  return jsonResponse(
                      R"({"id":"chatcmpl-1","model":"mock-model",)"
                      R"("choices":[{"message":{"role":"assistant","content":"Hello!"},)"
                      R"("finish_reason":"stop"}],)"
                      R"("usage":{"prompt_tokens":3,"completion_tokens":2,"total_tokens":5}})");
                });
  const auto port = startServer(*server);
  auto client = appfw::createOpenAiCompatibleClient(aiOptions(port));

  auto request = simpleRequest();
  request.temperature = 0.2;
  request.maxTokens = 64;
  auto result = client->chat(request);
  ASSERT_TRUE(result) << result.error().message;
  EXPECT_EQ(result.value().id, "chatcmpl-1");
  EXPECT_EQ(result.value().model, "mock-model");
  EXPECT_EQ(result.value().content, "Hello!");
  EXPECT_EQ(result.value().finishReason, "stop");
  EXPECT_EQ(result.value().usage.promptTokens, 3);
  EXPECT_EQ(result.value().usage.completionTokens, 2);
  EXPECT_EQ(result.value().usage.totalTokens, 5);
  EXPECT_FALSE(result.value().rawJson.empty());

  std::lock_guard<std::mutex> lock(mutex);
  ASSERT_TRUE(captured);
  EXPECT_EQ(capturedHeaders["Authorization"], "Bearer test-key");
  EXPECT_EQ(capturedHeaders["OpenAI-Organization"], "org-1");
  const auto body = appfw::json::parse(capturedBody);
  EXPECT_EQ(body["model"].get<std::string>(), "mock-model");
  EXPECT_EQ(body["stream"].get<bool>(), false);
  EXPECT_DOUBLE_EQ(body["temperature"].get<double>(), 0.2);
  EXPECT_EQ(body["max_tokens"].get<int>(), 64);
  ASSERT_EQ(body["messages"].size(), 2u);
  EXPECT_EQ(body["messages"][1]["role"].get<std::string>(), "user");
  EXPECT_EQ(body["messages"][1]["content"].get<std::string>(), "hello");
  server->stop();
}

TEST(AiClient, MissingChoicesIsAnError) {
  auto server = appfw::createHttpServer();
  server->route("POST", "/v1/chat/completions",
                [&](const appfw::HttpRequest&) {
                  return jsonResponse(R"({"id":"x","model":"m"})");
                });
  const auto port = startServer(*server);
  auto client = appfw::createOpenAiCompatibleClient(aiOptions(port));

  auto result = client->chat(simpleRequest());
  ASSERT_FALSE(result);
  EXPECT_NE(result.error().message.find("no choices"), std::string::npos)
      << result.error().message;
  server->stop();
}

TEST(AiClient, Non2xxStatusIncludesStatusAndBody) {
  auto server = appfw::createHttpServer();
  server->route("POST", "/v1/chat/completions",
                [&](const appfw::HttpRequest&) {
                  return jsonResponse(
                      R"({"error":{"message":"bad key"}})", 401);
                });
  const auto port = startServer(*server);
  auto client = appfw::createOpenAiCompatibleClient(aiOptions(port));

  auto result = client->chat(simpleRequest());
  ASSERT_FALSE(result);
  EXPECT_NE(result.error().message.find("401"), std::string::npos)
      << result.error().message;
  EXPECT_NE(result.error().message.find("bad key"), std::string::npos)
      << result.error().message;
  server->stop();
}

TEST(AiClient, MalformedResponseIsAnError) {
  auto server = appfw::createHttpServer();
  server->route("POST", "/v1/chat/completions",
                [&](const appfw::HttpRequest&) {
                  return jsonResponse("not json");
                });
  const auto port = startServer(*server);
  auto client = appfw::createOpenAiCompatibleClient(aiOptions(port));

  auto result = client->chat(simpleRequest());
  ASSERT_FALSE(result);
  EXPECT_NE(result.error().message.find("not valid JSON"), std::string::npos)
      << result.error().message;
  server->stop();
}

TEST(AiClient, EmptyMessagesRejectedBeforeRequest) {
  auto client = appfw::createOpenAiCompatibleClient(aiOptions(1));
  auto result = client->chat(appfw::AiChatRequest{});
  ASSERT_FALSE(result);
  EXPECT_NE(result.error().message.find("at least one message"),
            std::string::npos)
      << result.error().message;
}

TEST(AiClient, StreamAssemblesDeltasAcrossChunkBoundaries) {
  const std::string sse =
      "data: {\"choices\":[{\"delta\":{\"role\":\"assistant\"}}]}\n\n"
      "data: {\"choices\":[{\"delta\":{\"content\":\"Hel\"}}]}\n\n"
      "data: {\"choices\":[{\"delta\":{\"content\":\"lo\"}}]}\n\n"
      "data: {\"choices\":[{\"delta\":{},\"finish_reason\":\"stop\"}]}\n\n"
      "data: [DONE]\n\n";

  std::vector<std::string> chunks;
  std::size_t offset = 0;
  const std::size_t sizes[] = {9, 41, 17, 60};
  for (const std::size_t size : sizes) {
    if (offset >= sse.size()) break;
    chunks.push_back(sse.substr(offset, size));
    offset += size;
  }
  if (offset < sse.size()) chunks.push_back(sse.substr(offset));

  auto server = appfw::createHttpServer();
  std::mutex mutex;
  std::string capturedBody;
  appfw::HttpHeaders capturedHeaders;
  server->routeStream(
      "POST", "/v1/chat/completions",
      [&](const appfw::HttpRequest& request, appfw::IHttpRequestBody& body) {
        const std::string payload = drainBody(body);
        {
          std::lock_guard<std::mutex> lock(mutex);
          capturedBody = payload;
          capturedHeaders = request.headers;
        }
        return streamResponse(chunks);
      });
  const auto port = startServer(*server);
  auto client = appfw::createOpenAiCompatibleClient(aiOptions(port));

  std::vector<std::string> deltas;
  bool sawDone = false;
  std::vector<std::string> finishReasons;
  auto result = client->chatStream(
      simpleRequest(), [&](const appfw::AiStreamChunk& chunk) {
        if (chunk.done) sawDone = true;
        if (!chunk.delta.empty()) deltas.push_back(chunk.delta);
        if (!chunk.finishReason.empty()) {
          finishReasons.push_back(chunk.finishReason);
        }
        return true;
      });
  ASSERT_TRUE(result) << result.error().message;
  EXPECT_EQ(result.value().content, "Hello");
  EXPECT_EQ(result.value().finishReason, "stop");
  EXPECT_TRUE(sawDone);
  ASSERT_EQ(deltas.size(), 2u);
  EXPECT_EQ(deltas[0], "Hel");
  EXPECT_EQ(deltas[1], "lo");
  ASSERT_EQ(finishReasons.size(), 1u);
  EXPECT_EQ(finishReasons[0], "stop");

  std::lock_guard<std::mutex> lock(mutex);
  EXPECT_EQ(capturedHeaders["Accept"], "text/event-stream");
  const auto body = appfw::json::parse(capturedBody);
  EXPECT_EQ(body["stream"].get<bool>(), true);
  server->stop();
}

TEST(AiClient, StreamInvalidChunkIsAnError) {
  auto server = appfw::createHttpServer();
  server->routeStream(
      "POST", "/v1/chat/completions",
      [&](const appfw::HttpRequest&, appfw::IHttpRequestBody& body) {
        drainBody(body);
        return streamResponse({"data: {oops}\n\n"});
      });
  const auto port = startServer(*server);
  auto client = appfw::createOpenAiCompatibleClient(aiOptions(port));

  auto result = client->chatStream(simpleRequest(),
                                   [](const appfw::AiStreamChunk&) {
                                     return true;
                                   });
  ASSERT_FALSE(result);
  EXPECT_NE(result.error().message.find("not valid JSON"), std::string::npos)
      << result.error().message;
  server->stop();
}

TEST(AiClient, ConsumerCanStopStreamEarly) {
  auto server = appfw::createHttpServer();
  server->routeStream(
      "POST", "/v1/chat/completions",
      [&](const appfw::HttpRequest&, appfw::IHttpRequestBody& body) {
        drainBody(body);
        return streamResponse(
            {"data: {\"choices\":[{\"delta\":{\"content\":\"A\"}}]}\n\n",
             "data: {\"choices\":[{\"delta\":{\"content\":\"B\"}}]}\n\n",
             "data: [DONE]\n\n"});
      });
  const auto port = startServer(*server);
  auto client = appfw::createOpenAiCompatibleClient(aiOptions(port));

  std::string seen;
  auto result = client->chatStream(
      simpleRequest(), [&](const appfw::AiStreamChunk& chunk) {
        if (!chunk.delta.empty()) {
          seen += chunk.delta;
          return false;  // 收到第一段就停止
        }
        return true;
      });
  ASSERT_TRUE(result) << result.error().message;
  EXPECT_EQ(seen, "A");
  EXPECT_EQ(result.value().content, "A");
  server->stop();
}

#endif  // APPFW_HAS_HTTP && APPFW_HAS_NLOHMANN

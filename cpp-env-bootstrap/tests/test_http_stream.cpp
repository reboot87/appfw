#include <foundation/http.h>
#include <gtest/gtest.h>

#include <chrono>
#include <cstdint>
#include <stdexcept>
#include <string>
#include <thread>
#include <utility>
#include <vector>

using namespace std::chrono_literals;

namespace {

#ifdef APPFW_HAS_HTTP

constexpr std::size_t maxChunkBytes = 64 * 1024;

std::uint16_t startServer(appfw::IHttpServer& server) {
  appfw::HttpServerOptions options;
  options.host = "127.0.0.1";
  options.port = 0;
  options.workerThreads = 4;
  auto result = server.listen(options);
  if (!result) throw std::runtime_error(result.error().message);
  return result.value();
}

appfw::HttpClientOptions clientOptions(std::uint16_t port) {
  appfw::HttpClientOptions options;
  options.baseUrl = "http://127.0.0.1:" + std::to_string(port);
  options.connectionTimeoutMs = 500;
  options.readTimeoutMs = 1000;
  options.writeTimeoutMs = 1000;
  return options;
}

appfw::HttpResponse textResponse(const std::string& body, int status = 200) {
  appfw::HttpResponse response;
  response.status = status;
  response.headers["Content-Type"] = "text/plain";
  response.body = body;
  return response;
}

appfw::HttpChunkSource sourceFromChunks(std::vector<std::string> chunks) {
  return [chunks = std::move(chunks), index = std::size_t{0}](
             std::size_t) mutable -> appfw::Result<std::string> {
    if (index == chunks.size()) return std::string{};
    return std::move(chunks[index++]);
  };
}

appfw::HttpResponse streamResponse(std::vector<std::string> chunks,
                                   const std::string& contentType = "text/plain") {
  appfw::HttpResponse response;
  response.headers["Content-Type"] = contentType;
  response.bodySource = sourceFromChunks(std::move(chunks));
  return response;
}

#endif

} // namespace

#ifdef APPFW_HAS_HTTP

TEST(HttpStream, ChunkedSseResponsePreservesBinaryDataAndEmptyEof) {
  const std::string expected =
      std::string("data: A\0", 8) + std::string("\xE9\x9B\xAA", 3) + "\n\n";
  auto server = appfw::createHttpServer();
  server->route("GET", "/events", [&](const appfw::HttpRequest&) {
    return streamResponse(
        {std::string("data: A\0", 8), std::string("\xE9", 1),
         std::string("\x9B\xAA\n\n", 4)},
        "text/event-stream");
  });
  const auto port = startServer(*server);
  auto client = appfw::createHttpClient(clientOptions(port));

  appfw::HttpRequest request;
  request.target = "/events";
  std::string received;
  std::size_t receiverCalls = 0;
  auto result = client->request(
      request,
      [&](const char* data, std::size_t size) {
        EXPECT_GT(size, 0);
        received.append(data, size);
        ++receiverCalls;
        return true;
      });
  ASSERT_TRUE(result) << result.error().message;
  EXPECT_EQ(result.value().status, 200);
  EXPECT_EQ(result.value().headers.at("Content-Type"), "text/event-stream");
  EXPECT_EQ(result.value().headers.at("Transfer-Encoding"), "chunked");
  EXPECT_TRUE(result.value().body.empty());
  EXPECT_EQ(received, expected);
  EXPECT_GE(receiverCalls, 1);
  server->stop();
}

TEST(HttpStream, BidirectionalStreamingRoundTrip) {
  const std::string upload =
      "alpha" + std::string("\0\xE9", 2) + std::string("\x9B\xAA", 3) + "omega";
  std::string serverReceived;
  auto server = appfw::createHttpServer();
  server->routeStream(
      "POST", "/round-trip",
      [&](const appfw::HttpRequest& request, appfw::IHttpRequestBody& body) {
        EXPECT_TRUE(request.body.empty());
        appfw::Error error;
        if (!body.forEach(
                [&](const char* data, std::size_t size) {
                  serverReceived.append(data, size);
                  return true;
                },
                error)) {
          return textResponse(error.message, 400);
        }
        return streamResponse({serverReceived.substr(0, 3),
                               serverReceived.substr(3)},
                              "application/octet-stream");
      });
  const auto port = startServer(*server);
  auto client = appfw::createHttpClient(clientOptions(port));

  appfw::HttpRequest request;
  request.method = "POST";
  request.target = "/round-trip";
  request.bodySource = sourceFromChunks(
      {"alpha", std::string("\0\xE9", 2), std::string("\x9B\xAA", 3), "omega"});
  std::string clientReceived;
  auto result = client->request(
      request,
      [&](const char* data, std::size_t size) {
        clientReceived.append(data, size);
        return true;
      });
  ASSERT_TRUE(result) << result.error().message;
  EXPECT_TRUE(result.value().body.empty());
  EXPECT_EQ(serverReceived, upload);
  EXPECT_EQ(clientReceived, upload);
  server->stop();
}

TEST(HttpStream, LargeUploadUsesBoundedSourceCallsAndForEachBackpressure) {
  const std::string first(maxChunkBytes, 'a');
  const std::string second(maxChunkBytes / 2, 'b');
  const std::string expected = first + second;
  std::string received;
  bool sawEmptyChunk = false;
  auto server = appfw::createHttpServer();
  server->routeStream(
      "PUT", "/upload",
      [&](const appfw::HttpRequest&, appfw::IHttpRequestBody& body) {
        appfw::Error error;
        if (!body.forEach(
                [&](const char* data, std::size_t size) {
                  sawEmptyChunk = sawEmptyChunk || size == 0;
                  received.append(data, size);
                  return true;
                },
                error)) {
          return textResponse(error.message, 400);
        }
        return textResponse(received == expected ? "ok" : "mismatch");
      });
  const auto port = startServer(*server);
  auto client = appfw::createHttpClient(clientOptions(port));

  std::size_t sourceCalls = 0;
  appfw::HttpRequest request;
  request.method = "PUT";
  request.target = "/upload";
  request.bodySource = [&, index = 0](std::size_t maxBytes) mutable
      -> appfw::Result<std::string> {
    ++sourceCalls;
    if (maxBytes != maxChunkBytes) return appfw::Error{"unexpected maxBytes"};
    if (index++ == 0) return first;
    if (index == 2) return second;
    return std::string{};
  };
  auto result = client->request(request);
  ASSERT_TRUE(result) << result.error().message;
  EXPECT_EQ(result.value().body, "ok");
  EXPECT_EQ(received, expected);
  EXPECT_EQ(sourceCalls, 3);
  EXPECT_FALSE(sawEmptyChunk);
  server->stop();
}

TEST(HttpStream, ResponseReceiverStopReturnsError) {
  auto server = appfw::createHttpServer();
  server->route("GET", "/stop", [](const appfw::HttpRequest&) {
    return streamResponse({"first", "second"});
  });
  const auto port = startServer(*server);
  auto client = appfw::createHttpClient(clientOptions(port));

  appfw::HttpRequest request;
  request.target = "/stop";
  auto result = client->request(request, [](const char*, std::size_t) {
    return false;
  });
  ASSERT_FALSE(result);
  EXPECT_NE(result.error().message.find("receiver stopped"), std::string::npos);
  server->stop();
}

TEST(HttpStream, ResponseReceiverExceptionReturnsError) {
  auto server = appfw::createHttpServer();
  server->route("GET", "/throw", [](const appfw::HttpRequest&) {
    return streamResponse({"first", "second"});
  });
  const auto port = startServer(*server);
  auto client = appfw::createHttpClient(clientOptions(port));

  appfw::HttpRequest request;
  request.target = "/throw";
  auto result = client->request(
      request,
      [](const char*, std::size_t) -> bool {
        throw std::runtime_error("receiver failure");
      });
  ASSERT_FALSE(result);
  EXPECT_NE(result.error().message.find("receiver threw"), std::string::npos);
  server->stop();
}

TEST(HttpStream, UploadSourceErrorAndExceptionPropagate) {
  auto server = appfw::createHttpServer();
  server->routeStream(
      "POST", "/upload",
      [](const appfw::HttpRequest&, appfw::IHttpRequestBody& body) {
        appfw::Error error;
        const auto receiver = [](const char*, std::size_t) { return true; };
        if (!body.forEach(receiver, error)) return textResponse(error.message, 400);
        return textResponse("unexpected");
      });
  const auto port = startServer(*server);
  auto client = appfw::createHttpClient(clientOptions(port));

  appfw::HttpRequest request;
  request.method = "POST";
  request.target = "/upload";
  request.bodySource = [](std::size_t) -> appfw::Result<std::string> {
    return appfw::Error{"upload source failure"};
  };
  auto errorResult = client->request(request);
  ASSERT_FALSE(errorResult);
  EXPECT_EQ(errorResult.error().message, "upload source failure");

  request.bodySource = [](std::size_t) -> appfw::Result<std::string> {
    throw std::runtime_error("upload exception");
  };
  auto exceptionResult = client->request(request);
  ASSERT_FALSE(exceptionResult);
  EXPECT_NE(exceptionResult.error().message.find("source threw"),
            std::string::npos);
  server->stop();
}

TEST(HttpStream, UploadSourceChunkOverMaxBytesIsRejected) {
  auto server = appfw::createHttpServer();
  server->routeStream(
      "POST", "/upload",
      [](const appfw::HttpRequest&, appfw::IHttpRequestBody& body) {
        appfw::Error error;
        const auto receiver = [](const char*, std::size_t) { return true; };
        if (!body.forEach(receiver, error)) return textResponse(error.message, 400);
        return textResponse("unexpected");
      });
  const auto port = startServer(*server);
  auto client = appfw::createHttpClient(clientOptions(port));

  appfw::HttpRequest request;
  request.method = "POST";
  request.target = "/upload";
  request.bodySource = [](std::size_t maxBytes) -> appfw::Result<std::string> {
    return std::string(maxBytes + 1, 'x');
  };
  auto result = client->request(request);
  ASSERT_FALSE(result);
  EXPECT_NE(result.error().message.find("exceeds maxBytes"), std::string::npos);
  server->stop();
}

TEST(HttpStream, UploadCancellationStopsSourceWithoutAnotherChunk) {
  auto server = appfw::createHttpServer();
  server->routeStream(
      "POST", "/upload",
      [](const appfw::HttpRequest&, appfw::IHttpRequestBody& body) {
        appfw::Error error;
        const auto receiver = [](const char*, std::size_t) { return true; };
        if (!body.forEach(receiver, error)) return textResponse(error.message, 400);
        return textResponse("unexpected");
      });
  const auto port = startServer(*server);
  auto client = appfw::createHttpClient(clientOptions(port));
  appfw::CancellationTokenSource cancellation;

  std::size_t calls = 0;
  appfw::HttpRequest request;
  request.method = "POST";
  request.target = "/upload";
  request.bodySource = [&](std::size_t) -> appfw::Result<std::string> {
    ++calls;
    cancellation.cancel();
    return std::string("not sent");
  };
  auto result = client->request(request, {}, cancellation.token());
  ASSERT_FALSE(result);
  EXPECT_NE(result.error().message.find("canceled"), std::string::npos);
  EXPECT_EQ(calls, 1);
  server->stop();
}

TEST(HttpStream, ForEachReceiverStopAndSecondConsumptionReturnErrors) {
  auto server = appfw::createHttpServer();
  server->routeStream(
      "POST", "/stop-upload",
      [](const appfw::HttpRequest&, appfw::IHttpRequestBody& body) {
        appfw::Error firstError;
        const auto stopped = body.forEach(
            [](const char*, std::size_t) { return false; }, firstError);
        appfw::Error secondError;
        const auto consumedAgain = body.forEach(
            [](const char*, std::size_t) { return true; }, secondError);
        return textResponse(
            std::string(stopped ? "unexpected" : firstError.message) + "|" +
            (consumedAgain ? "unexpected" : secondError.message),
            409);
      });
  const auto port = startServer(*server);
  auto client = appfw::createHttpClient(clientOptions(port));

  appfw::HttpRequest request;
  request.method = "POST";
  request.target = "/stop-upload";
  request.body = "payload";
  auto result = client->request(request);
  ASSERT_TRUE(result) << result.error().message;
  EXPECT_EQ(result.value().status, 409);
  EXPECT_NE(result.value().body.find("receiver stopped"), std::string::npos);
  EXPECT_NE(result.value().body.find("only be consumed once"), std::string::npos);
  server->stop();
}

TEST(HttpStream, ForEachReceiverExceptionReturnsError) {
  auto server = appfw::createHttpServer();
  server->routeStream(
      "POST", "/throw-upload",
      [](const appfw::HttpRequest&, appfw::IHttpRequestBody& body) {
        appfw::Error error;
        const auto ok = body.forEach(
            [](const char*, std::size_t) -> bool {
              throw std::runtime_error("request receiver failure");
            },
            error);
        return textResponse(ok ? "unexpected" : error.message, 400);
      });
  const auto port = startServer(*server);
  auto client = appfw::createHttpClient(clientOptions(port));

  appfw::HttpRequest request;
  request.method = "POST";
  request.target = "/throw-upload";
  request.body = "payload";
  auto result = client->request(request);
  ASSERT_TRUE(result) << result.error().message;
  EXPECT_EQ(result.value().status, 400);
  EXPECT_NE(result.value().body.find("receiver threw"), std::string::npos);
  server->stop();
}

TEST(HttpStream, ServerResponseSourceFailuresTerminateConnections) {
  auto server = appfw::createHttpServer();
  server->route("GET", "/source-error", [](const appfw::HttpRequest&) {
    appfw::HttpResponse response;
    response.bodySource = [calls = 0](std::size_t) mutable
        -> appfw::Result<std::string> {
      if (calls++ == 0) return std::string("prefix");
      return appfw::Error{"response source failure"};
    };
    return response;
  });
  server->route("GET", "/source-oversize", [](const appfw::HttpRequest&) {
    appfw::HttpResponse response;
    response.bodySource = [](std::size_t maxBytes) -> appfw::Result<std::string> {
      return std::string(maxBytes + 1, 'x');
    };
    return response;
  });
  server->route("GET", "/source-throw", [](const appfw::HttpRequest&) {
    appfw::HttpResponse response;
    response.bodySource = [](std::size_t) -> appfw::Result<std::string> {
      throw std::runtime_error("response source exception");
    };
    return response;
  });
  const auto port = startServer(*server);
  auto client = appfw::createHttpClient(clientOptions(port));

  for (const auto* path : {"/source-error", "/source-oversize", "/source-throw"}) {
    appfw::HttpRequest request;
    request.target = path;
    EXPECT_FALSE(client->request(request)) << path;
  }
  server->stop();
}

TEST(HttpStream, BodyAndBodySourceAreMutuallyExclusive) {
  appfw::HttpClientOptions options;
  options.baseUrl = "http://127.0.0.1";
  auto invalidClient = appfw::createHttpClient(options);
  appfw::HttpRequest invalidRequest;
  invalidRequest.method = "POST";
  invalidRequest.body = "buffered";
  invalidRequest.bodySource = sourceFromChunks({"streamed"});
  auto invalidResult = invalidClient->request(invalidRequest);
  ASSERT_FALSE(invalidResult);
  EXPECT_NE(invalidResult.error().message.find("mutually exclusive"),
            std::string::npos);

  auto server = appfw::createHttpServer();
  const auto invalidResponse = [] {
    appfw::HttpResponse response;
    response.body = "buffered";
    response.bodySource = sourceFromChunks({"streamed"});
    return response;
  };
  server->route("GET", "/invalid",
                [invalidResponse](const appfw::HttpRequest&) {
                  return invalidResponse();
                });
  server->routeStream(
      "GET", "/invalid-stream",
      [invalidResponse](const appfw::HttpRequest&, appfw::IHttpRequestBody&) {
        return invalidResponse();
      });
  const auto port = startServer(*server);
  auto client = appfw::createHttpClient(clientOptions(port));
  for (const auto* path : {"/invalid", "/invalid-stream"}) {
    appfw::HttpRequest request;
    request.target = path;
    auto result = client->request(request);
    ASSERT_TRUE(result) << result.error().message;
    EXPECT_EQ(result.value().status, 500) << path;
    EXPECT_EQ(result.value().body, "Internal Server Error") << path;
  }
  server->stop();
}

TEST(HttpStream, StreamRouteParticipatesInMethodNotAllowed) {
  auto server = appfw::createHttpServer();
  server->routeStream(
      "POST", "/stream-only",
      [](const appfw::HttpRequest&, appfw::IHttpRequestBody&) {
        return textResponse("ok");
      });
  const auto port = startServer(*server);
  auto client = appfw::createHttpClient(clientOptions(port));

  appfw::HttpRequest request;
  request.target = "/stream-only";
  auto result = client->request(request);
  ASSERT_TRUE(result) << result.error().message;
  EXPECT_EQ(result.value().status, 405);
  server->stop();
}

#else

TEST(HttpStream, DisabledRouteStreamIsNoOp) {
  auto server = appfw::createHttpServer();
  EXPECT_NO_THROW(server->routeStream(
      "POST", "/disabled",
      [](const appfw::HttpRequest&, appfw::IHttpRequestBody&) {
        return appfw::HttpResponse{};
      }));
}

#endif

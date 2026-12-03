#include <foundation/http.h>
#include <foundation/json.h>
#include <gtest/gtest.h>

#include <chrono>
#include <cstdint>
#include <future>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

using namespace std::chrono_literals;

namespace {

#ifdef APPFW_HAS_HTTP

std::uint16_t startServer(appfw::IHttpServer& server,
                          std::size_t maxBufferedBodyBytes = 16 * 1024 * 1024) {
  appfw::HttpServerOptions options;
  options.host = "127.0.0.1";
  options.port = 0;
  options.workerThreads = 4;
  options.maxBufferedBodyBytes = maxBufferedBodyBytes;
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

#endif

} // namespace

#ifdef APPFW_HAS_HTTP

TEST(HttpCore, PortZeroRunsInBackgroundAndStopIsIdempotent) {
  auto server = appfw::createHttpServer();
  ASSERT_NE(server, nullptr);
  EXPECT_FALSE(server->running());
  const auto port = startServer(*server);
  EXPECT_NE(port, 0);
  EXPECT_TRUE(server->running());
  server->stop();
  EXPECT_FALSE(server->running());
  EXPECT_NO_THROW(server->stop());
}

TEST(HttpCore, GetPassesHeadersQueryAndResponseHeaders) {
  auto server = appfw::createHttpServer();
  server->route("GET", "/echo", [](const appfw::HttpRequest& request) {
    return textResponse(request.method + "|" + request.path + "|" +
                        request.headers.at("X-Test") + "|" +
                        request.query.at("q"));
  });
  const auto port = startServer(*server);
  auto client = appfw::createHttpClient(clientOptions(port));

  appfw::HttpRequest request;
  request.target = "/echo?q=value";
  request.headers["X-Test"] = "header";
  auto result = client->request(request);
  ASSERT_TRUE(result) << result.error().message;
  EXPECT_EQ(result.value().status, 200);
  EXPECT_EQ(result.value().body, "GET|/echo|header|value");
  EXPECT_EQ(result.value().headers.at("Content-Type"), "text/plain");
  server->stop();
}

#ifdef APPFW_HAS_NLOHMANN
TEST(HttpCore, PostJsonRoundTrip) {
  auto server = appfw::createHttpServer();
  server->route("POST", "/json", [](const appfw::HttpRequest& request) {
    const auto input = appfw::json::parse(request.body);
    appfw::HttpResponse response;
    response.status = 201;
    response.headers["Content-Type"] = "application/json";
    response.body = appfw::json{{"sum", input["a"].get<int>() +
                                               input["b"].get<int>()}}
                        .dump();
    return response;
  });
  const auto port = startServer(*server);
  auto client = appfw::createHttpClient(clientOptions(port));

  appfw::HttpRequest request;
  request.method = "POST";
  request.target = "/json";
  request.headers["Content-Type"] = "application/json";
  request.body = appfw::json{{"a", 2}, {"b", 5}}.dump();
  auto result = client->request(request);
  ASSERT_TRUE(result) << result.error().message;
  EXPECT_EQ(result.value().status, 201);
  EXPECT_EQ(result.value().headers.at("Content-Type"), "application/json");
  EXPECT_EQ(appfw::json::parse(result.value().body)["sum"], 7);
  server->stop();
}
#endif

TEST(HttpCore, NotFoundAndMethodNotAllowedAreHttpResponses) {
  auto server = appfw::createHttpServer();
  server->route("GET", "/only-get", [](const appfw::HttpRequest&) {
    return textResponse("ok");
  });
  const auto port = startServer(*server);
  auto client = appfw::createHttpClient(clientOptions(port));

  appfw::HttpRequest missing;
  missing.target = "/missing";
  auto missingResult = client->request(missing);
  ASSERT_TRUE(missingResult) << missingResult.error().message;
  EXPECT_EQ(missingResult.value().status, 404);

  appfw::HttpRequest wrongMethod;
  wrongMethod.method = "POST";
  wrongMethod.target = "/only-get";
  auto wrongMethodResult = client->request(wrongMethod);
  ASSERT_TRUE(wrongMethodResult) << wrongMethodResult.error().message;
  EXPECT_EQ(wrongMethodResult.value().status, 405);
  server->stop();
}

TEST(HttpCore, NonSuccessStatusIsNotTransportError) {
  auto server = appfw::createHttpServer();
  server->route("GET", "/unavailable", [](const appfw::HttpRequest&) {
    return textResponse("later", 503);
  });
  const auto port = startServer(*server);
  auto client = appfw::createHttpClient(clientOptions(port));

  appfw::HttpRequest request;
  request.target = "/unavailable";
  auto result = client->request(request);
  ASSERT_TRUE(result) << result.error().message;
  EXPECT_EQ(result.value().status, 503);
  EXPECT_EQ(result.value().body, "later");
  server->stop();
}

TEST(HttpCore, InvalidBaseUrlAndTargetReturnErrors) {
  appfw::HttpClientOptions invalidBase;
  invalidBase.baseUrl = "not-a-url";
  auto invalidClient = appfw::createHttpClient(invalidBase);
  auto invalidResult = invalidClient->request(appfw::HttpRequest{});
  EXPECT_FALSE(invalidResult);

  appfw::HttpClientOptions options;
  options.baseUrl = "http://127.0.0.1";
  auto client = appfw::createHttpClient(options);
  appfw::HttpRequest request;
  request.target = "relative";
  auto targetResult = client->request(request);
  EXPECT_FALSE(targetResult);
}

TEST(HttpCore, ConnectionFailureReturnsError) {
  auto server = appfw::createHttpServer();
  const auto port = startServer(*server);
  server->stop();
  auto options = clientOptions(port);
  options.connectionTimeoutMs = 200;
  auto client = appfw::createHttpClient(options);

  auto result = client->request(appfw::HttpRequest{});
  EXPECT_FALSE(result);
}

TEST(HttpCore, ReadTimeoutReturnsError) {
  auto server = appfw::createHttpServer();
  server->route("GET", "/slow", [](const appfw::HttpRequest&) {
    std::this_thread::sleep_for(200ms);
    return textResponse("slow");
  });
  const auto port = startServer(*server);
  auto options = clientOptions(port);
  options.readTimeoutMs = 30;
  auto client = appfw::createHttpClient(options);

  appfw::HttpRequest request;
  request.target = "/slow";
  auto result = client->request(request);
  EXPECT_FALSE(result);
  server->stop();
}

TEST(HttpCore, SynchronousRequestHonorsPreCancellation) {
  appfw::HttpClientOptions options;
  options.baseUrl = "http://127.0.0.1";
  auto client = appfw::createHttpClient(options);
  appfw::CancellationTokenSource source;
  source.cancel();
  auto result = client->request(appfw::HttpRequest{}, {}, source.token());
  ASSERT_FALSE(result);
  EXPECT_NE(result.error().message.find("canceled"), std::string::npos);
}

TEST(HttpCore, SynchronousRequestHonorsCancellationDuringTransfer) {
  auto server = appfw::createHttpServer();
  server->route("GET", "/cancel", [](const appfw::HttpRequest&) {
    std::this_thread::sleep_for(150ms);
    return textResponse("finished");
  });
  const auto port = startServer(*server);
  auto client = appfw::createHttpClient(clientOptions(port));
  appfw::CancellationTokenSource source;
  std::thread canceller([&] {
    std::this_thread::sleep_for(20ms);
    source.cancel();
  });

  appfw::HttpRequest request;
  request.target = "/cancel";
  auto result = client->request(request, {}, source.token());
  canceller.join();
  ASSERT_FALSE(result);
  EXPECT_NE(result.error().message.find("canceled"), std::string::npos);
  server->stop();
}

TEST(HttpCore, AsyncRequestsReturnResultsConcurrently) {
  auto server = appfw::createHttpServer();
  server->route("GET", "/work", [](const appfw::HttpRequest& request) {
    return textResponse(request.query.at("id"));
  });
  const auto port = startServer(*server);
  auto client = appfw::createHttpClient(clientOptions(port));

  std::vector<std::future<appfw::Result<appfw::HttpResponse>>> futures;
  for (int i = 0; i < 8; ++i) {
    appfw::HttpRequest request;
    request.target = "/work?id=" + std::to_string(i);
    futures.push_back(client->requestAsync(std::move(request)));
  }
  for (int i = 0; i < 8; ++i) {
    auto result = futures[static_cast<std::size_t>(i)].get();
    ASSERT_TRUE(result) << result.error().message;
    EXPECT_EQ(result.value().body, std::to_string(i));
  }
  server->stop();
}

TEST(HttpCore, ClientDestructorWaitsForAsyncRequest) {
  auto server = appfw::createHttpServer();
  server->route("GET", "/destructor", [](const appfw::HttpRequest&) {
    std::this_thread::sleep_for(50ms);
    return textResponse("done");
  });
  const auto port = startServer(*server);

  std::future<appfw::Result<appfw::HttpResponse>> future;
  {
    auto client = appfw::createHttpClient(clientOptions(port));
    appfw::HttpRequest request;
    request.target = "/destructor";
    future = client->requestAsync(std::move(request));
  }
  auto result = future.get();
  ASSERT_TRUE(result) << result.error().message;
  EXPECT_EQ(result.value().body, "done");
  server->stop();
}

TEST(HttpCore, ClientRejectsBufferedRequestAndResponseOverLimit) {
  auto server = appfw::createHttpServer();
  server->route("POST", "/body", [](const appfw::HttpRequest& request) {
    return textResponse(request.body);
  });
  const auto port = startServer(*server);
  auto options = clientOptions(port);
  options.maxBufferedBodyBytes = 8;
  auto client = appfw::createHttpClient(options);

  appfw::HttpRequest request;
  request.method = "POST";
  request.target = "/body";
  request.body = "123456789";
  EXPECT_FALSE(client->request(request));

  request.body = "12345678";
  auto result = client->request(request);
  ASSERT_TRUE(result) << result.error().message;
  EXPECT_EQ(result.value().body, "12345678");

  server->stop();
  auto secondServer = appfw::createHttpServer();
  secondServer->route("POST", "/body", [](const appfw::HttpRequest& request) {
    return textResponse(request.body + "x");
  });
  const auto secondPort = startServer(*secondServer);
  auto secondClient = appfw::createHttpClient([&] {
    auto limited = clientOptions(secondPort);
    limited.maxBufferedBodyBytes = 8;
    return limited;
  }());
  EXPECT_FALSE(secondClient->request(request));
  secondServer->stop();
}

TEST(HttpCore, ServerRejectsBufferedRequestOverLimit) {
  auto server = appfw::createHttpServer();
  server->route("POST", "/limited", [](const appfw::HttpRequest&) {
    return textResponse("should not run");
  });
  const auto port = startServer(*server, 8);
  auto client = appfw::createHttpClient(clientOptions(port));

  appfw::HttpRequest request;
  request.method = "POST";
  request.target = "/limited";
  request.body = "123456789";
  auto result = client->request(request);
  ASSERT_TRUE(result) << result.error().message;
  EXPECT_EQ(result.value().status, 413);
  server->stop();
}

TEST(HttpCore, HandlerExceptionBecomesInternalServerError) {
  auto server = appfw::createHttpServer();
  server->route("GET", "/throw", [](const appfw::HttpRequest&) -> appfw::HttpResponse {
    throw std::runtime_error("failure");
  });
  const auto port = startServer(*server);
  auto client = appfw::createHttpClient(clientOptions(port));

  appfw::HttpRequest request;
  request.target = "/throw";
  auto result = client->request(request);
  ASSERT_TRUE(result) << result.error().message;
  EXPECT_EQ(result.value().status, 500);
  EXPECT_EQ(result.value().body, "Internal Server Error");
  server->stop();
}

TEST(HttpCore, BindConflictReturnsError) {
  auto first = appfw::createHttpServer();
  const auto port = startServer(*first);
  auto second = appfw::createHttpServer();
  appfw::HttpServerOptions options;
  options.host = "127.0.0.1";
  options.port = port;
  auto result = second->listen(options);
  EXPECT_FALSE(result);
  EXPECT_FALSE(second->running());
  first->stop();
}

#ifdef APPFW_HAS_TLS
TEST(HttpCore, HttpsBaseUrlAcceptedWhenTlsEnabled) {
  appfw::HttpClientOptions options;
  options.baseUrl = "https://127.0.0.1:1";  // 必定拒绝连接，但不应在 URL 校验阶段失败
  options.connectionTimeoutMs = 200;
  options.readTimeoutMs = 200;
  options.writeTimeoutMs = 200;
  auto client = appfw::createHttpClient(options);
  appfw::HttpRequest request;
  request.method = "GET";
  request.target = "/";
  auto result = client->request(request);
  ASSERT_FALSE(result);
  EXPECT_EQ(result.error().message.find("must use http"), std::string::npos)
      << result.error().message;
}
#endif

#else

TEST(HttpCore, DisabledFactoriesReturnErrors) {
  auto client = appfw::createHttpClient();
  auto syncResult = client->request(appfw::HttpRequest{});
  EXPECT_FALSE(syncResult);
  auto asyncResult = client->requestAsync(appfw::HttpRequest{}).get();
  EXPECT_FALSE(asyncResult);

  auto server = appfw::createHttpServer();
  ASSERT_NE(server, nullptr);
  auto listenResult = server->listen();
  EXPECT_FALSE(listenResult);
  EXPECT_FALSE(server->running());
  EXPECT_NO_THROW(server->stop());
  EXPECT_NO_THROW(server->stop());
}

#endif

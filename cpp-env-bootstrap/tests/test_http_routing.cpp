#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

#include <foundation/http.h>
#include <foundation/http_file.h>
#include <gtest/gtest.h>

#include <chrono>
#include <cstdint>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

using namespace std::chrono_literals;

namespace {

#ifdef APPFW_HAS_HTTP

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
  options.readTimeoutMs = 2000;
  options.writeTimeoutMs = 2000;
  return options;
}

appfw::HttpResponse textResponse(const std::string& body, int status = 200) {
  appfw::HttpResponse response;
  response.status = status;
  response.headers["Content-Type"] = "text/plain";
  response.body = body;
  return response;
}

std::string renderParams(const appfw::HttpParams& params) {
  std::string transcript;
  for (const auto& entry : params) {
    transcript += entry.first + "=" + entry.second + "&";
  }
  return transcript;
}

struct RawResponse {
  int status = 0;
  std::string body;
};

#ifdef _WIN32
using RawSocket = SOCKET;
void closeRawSocket(RawSocket socket) { ::closesocket(socket); }
bool rawSocketInvalid(RawSocket socket) { return socket == INVALID_SOCKET; }
#else
using RawSocket = int;
void closeRawSocket(RawSocket socket) { ::close(socket); }
bool rawSocketInvalid(RawSocket socket) { return socket < 0; }
#endif

// 用原始回环连接发送请求，仅用于验证高层客户端会转义的字面 '+'。
RawResponse sendRawRequest(std::uint16_t port, const std::string& request) {
#ifdef _WIN32
  static std::once_flag startupOnce;
  std::call_once(startupOnce, [] {
    WSADATA data;
    (void)::WSAStartup(MAKEWORD(2, 2), &data);
  });
#endif
  RawResponse response;
  const RawSocket socket = ::socket(AF_INET, SOCK_STREAM, 0);
  if (rawSocketInvalid(socket)) return response;

  sockaddr_in address{};
  address.sin_family = AF_INET;
  address.sin_port = htons(port);
  address.sin_addr.s_addr = ::inet_addr("127.0.0.1");
  if (::connect(socket, reinterpret_cast<sockaddr*>(&address),
                static_cast<int>(sizeof(address))) != 0) {
    closeRawSocket(socket);
    return response;
  }

  std::size_t sent = 0;
  while (sent < request.size()) {
    const auto written =
        ::send(socket, request.data() + sent,
               static_cast<int>(request.size() - sent), 0);
    if (written <= 0) {
      closeRawSocket(socket);
      return response;
    }
    sent += static_cast<std::size_t>(written);
  }

  std::string data;
  char buffer[4096];
  while (true) {
    const auto read = ::recv(socket, buffer, static_cast<int>(sizeof(buffer)), 0);
    if (read <= 0) break;
    data.append(buffer, static_cast<std::size_t>(read));
  }
  closeRawSocket(socket);

  const auto firstLineEnd = data.find("\r\n");
  if (firstLineEnd != std::string::npos && firstLineEnd > 12u) {
    response.status = std::stoi(data.substr(9, 3));
  }
  const auto headerEnd = data.find("\r\n\r\n");
  if (headerEnd != std::string::npos) {
    response.body = data.substr(headerEnd + 4);
  }
  return response;
}

#endif

} // namespace

#ifdef APPFW_HAS_HTTP

TEST(HttpRouting, StaticBeatsParamBeatsWildcard) {
  auto server = appfw::createHttpServer();
  server->route("GET", "/p/static", [](const appfw::HttpRequest&) {
    return textResponse("static");
  });
  server->route("GET", "/p/{id}", [](const appfw::HttpRequest& request) {
    return textResponse("param:" + request.pathParams.at("id"));
  });
  server->route("GET", "/p/*", [](const appfw::HttpRequest& request) {
    return textResponse("wildcard:" + request.pathParams.at("*"));
  });
  const auto port = startServer(*server);
  auto client = appfw::createHttpClient(clientOptions(port));

  const std::pair<const char*, const char*> cases[] = {
      {"/p/static", "static"},
      {"/p/other", "param:other"},
      {"/p/other/more", "wildcard:other/more"},
  };
  for (const auto& testCase : cases) {
    SCOPED_TRACE(testCase.first);
    appfw::HttpRequest request;
    request.target = testCase.first;
    auto result = client->request(request);
    ASSERT_TRUE(result) << result.error().message;
    EXPECT_EQ(result.value().body, testCase.second);
  }
  server->stop();
}

TEST(HttpRouting, ParamAndWildcardCaptureSegments) {
  auto server = appfw::createHttpServer();
  server->route("GET", "/users/{id}", [](const appfw::HttpRequest& request) {
    return textResponse("id=" + request.pathParams.at("id"));
  });
  server->route("GET", "/files/*", [](const appfw::HttpRequest& request) {
    return textResponse("rest=" + request.pathParams.at("*"));
  });
  const auto port = startServer(*server);
  auto client = appfw::createHttpClient(clientOptions(port));

  const std::pair<const char*, const char*> cases[] = {
      {"/users/42", "id=42"},
      {"/files/a/b/c", "rest=a/b/c"},
      {"/files/", "rest="},
  };
  for (const auto& testCase : cases) {
    SCOPED_TRACE(testCase.first);
    appfw::HttpRequest request;
    request.target = testCase.first;
    auto result = client->request(request);
    ASSERT_TRUE(result) << result.error().message;
    EXPECT_EQ(result.value().body, testCase.second);
  }
  server->stop();
}

TEST(HttpRouting, NotFoundAndMethodNotAllowedSkipMiddleware) {
  std::size_t middlewareCalls = 0;
  auto server = appfw::createHttpServer();
  server->use([&](appfw::HttpRequest&, const appfw::HttpNext& next) {
    ++middlewareCalls;
    return next();
  });
  server->route("GET", "/only", [](const appfw::HttpRequest&) {
    return textResponse("ok");
  });
  const auto port = startServer(*server);
  auto client = appfw::createHttpClient(clientOptions(port));

  appfw::HttpRequest missing;
  missing.target = "/missing";
  auto missingResult = client->request(missing);
  ASSERT_TRUE(missingResult) << missingResult.error().message;
  EXPECT_EQ(missingResult.value().status, 404);
  EXPECT_EQ(missingResult.value().body, "Not Found");

  appfw::HttpRequest wrongMethod;
  wrongMethod.method = "POST";
  wrongMethod.target = "/only";
  auto wrongMethodResult = client->request(wrongMethod);
  ASSERT_TRUE(wrongMethodResult) << wrongMethodResult.error().message;
  EXPECT_EQ(wrongMethodResult.value().status, 405);
  EXPECT_EQ(wrongMethodResult.value().body, "Method Not Allowed");
  EXPECT_EQ(middlewareCalls, 0u);
  server->stop();
}

TEST(HttpRouting, QueryDecodingHandlesPercentDuplicatesAndMultipleParams) {
  auto server = appfw::createHttpServer();
  server->route("GET", "/q", [](const appfw::HttpRequest& request) {
    return textResponse(renderParams(request.query));
  });
  const auto port = startServer(*server);
  auto client = appfw::createHttpClient(clientOptions(port));

  appfw::HttpRequest request;
  request.target = "/q?name=hello%20world&tag=a&tag=b&pair=x%2By";
  auto result = client->request(request);
  ASSERT_TRUE(result) << result.error().message;
  EXPECT_EQ(result.value().body, "name=hello world&pair=x+y&tag=b&");
  server->stop();
}

TEST(HttpRouting, QueryPlusDecodesToSpace) {
  auto server = appfw::createHttpServer();
  server->route("GET", "/q", [](const appfw::HttpRequest& request) {
    return textResponse(request.query.at("name"));
  });
  const auto port = startServer(*server);

  const auto response = sendRawRequest(
      port,
      "GET /q?name=hello+world HTTP/1.1\r\nHost: 127.0.0.1\r\n"
      "Connection: close\r\n\r\n");
  EXPECT_EQ(response.status, 200);
  EXPECT_EQ(response.body, "hello world");
  server->stop();
}

TEST(HttpRouting, FormUrlEncodedBodyIsParsed) {
  auto server = appfw::createHttpServer();
  server->route("POST", "/form", [](const appfw::HttpRequest& request) {
    return textResponse(renderParams(request.form));
  });
  const auto port = startServer(*server);
  auto client = appfw::createHttpClient(clientOptions(port));

  appfw::HttpRequest request;
  request.method = "POST";
  request.target = "/form";
  request.headers["Content-Type"] = "application/x-www-form-urlencoded";
  request.body = "a=1&b=two+words&b=last&c=%2F";
  auto result = client->request(request);
  ASSERT_TRUE(result) << result.error().message;
  EXPECT_EQ(result.value().body, "a=1&b=last&c=/&");
  server->stop();
}

TEST(HttpRouting, InvalidPercentEncodingReturnsBadRequest) {
  auto server = appfw::createHttpServer();
  server->route("GET", "/ok", [](const appfw::HttpRequest&) {
    return textResponse("ok");
  });
  server->route("POST", "/form", [](const appfw::HttpRequest&) {
    return textResponse("ok");
  });
  const auto port = startServer(*server);
  auto client = appfw::createHttpClient(clientOptions(port));

  appfw::HttpRequest badPath;
  badPath.target = "/bad%zz";
  auto badPathResult = client->request(badPath);
  ASSERT_TRUE(badPathResult) << badPathResult.error().message;
  EXPECT_EQ(badPathResult.value().status, 400);
  EXPECT_EQ(badPathResult.value().body, "Bad Request");

  appfw::HttpRequest badQuery;
  badQuery.target = "/ok?x=%zz";
  auto badQueryResult = client->request(badQuery);
  ASSERT_TRUE(badQueryResult) << badQueryResult.error().message;
  EXPECT_EQ(badQueryResult.value().status, 400);
  EXPECT_EQ(badQueryResult.value().body, "Bad Request");

  appfw::HttpRequest badForm;
  badForm.method = "POST";
  badForm.target = "/form";
  badForm.headers["Content-Type"] = "application/x-www-form-urlencoded";
  badForm.body = "%zz=1";
  auto badFormResult = client->request(badForm);
  ASSERT_TRUE(badFormResult) << badFormResult.error().message;
  EXPECT_EQ(badFormResult.value().status, 400);
  EXPECT_EQ(badFormResult.value().body, "Bad Request");
  server->stop();
}

TEST(HttpRouting, MiddlewareEntersInOrderAndReturnsReversed) {
  std::mutex orderMutex;
  std::vector<std::string> order;
  auto record = [&](const std::string& entry) {
    std::lock_guard<std::mutex> lock(orderMutex);
    order.push_back(entry);
  };

  auto server = appfw::createHttpServer();
  server->use([&](appfw::HttpRequest&, const appfw::HttpNext& next) {
    record("in-1");
    auto response = next();
    record("out-1");
    return response;
  });
  server->use([&](appfw::HttpRequest&, const appfw::HttpNext& next) {
    record("in-2");
    auto response = next();
    record("out-2");
    return response;
  });
  server->route("GET", "/mw-order", [&](const appfw::HttpRequest&) {
    record("handler");
    return textResponse("ok");
  });
  const auto port = startServer(*server);
  auto client = appfw::createHttpClient(clientOptions(port));

  appfw::HttpRequest request;
  request.target = "/mw-order";
  auto result = client->request(request);
  ASSERT_TRUE(result) << result.error().message;
  EXPECT_EQ(result.value().body, "ok");

  std::lock_guard<std::mutex> lock(orderMutex);
  const std::vector<std::string> expected{"in-1", "in-2", "handler", "out-2",
                                          "out-1"};
  EXPECT_EQ(order, expected);
  server->stop();
}

TEST(HttpRouting, MiddlewareCanShortCircuitHandler) {
  bool handlerCalled = false;
  auto server = appfw::createHttpServer();
  server->use([](appfw::HttpRequest&, const appfw::HttpNext&) {
    return textResponse("blocked", 403);
  });
  server->route("GET", "/mw-short", [&](const appfw::HttpRequest&) {
    handlerCalled = true;
    return textResponse("handler");
  });
  const auto port = startServer(*server);
  auto client = appfw::createHttpClient(clientOptions(port));

  appfw::HttpRequest request;
  request.target = "/mw-short";
  auto result = client->request(request);
  ASSERT_TRUE(result) << result.error().message;
  EXPECT_EQ(result.value().status, 403);
  EXPECT_EQ(result.value().body, "blocked");
  EXPECT_FALSE(handlerCalled);
  server->stop();
}

TEST(HttpRouting, MiddlewareCanModifyResponse) {
  auto server = appfw::createHttpServer();
  server->use([](appfw::HttpRequest&, const appfw::HttpNext& next) {
    auto response = next();
    response.status = 202;
    response.headers["X-Middleware"] = "yes";
    response.body += "!";
    return response;
  });
  server->route("GET", "/mw-modify", [](const appfw::HttpRequest&) {
    return textResponse("base");
  });
  const auto port = startServer(*server);
  auto client = appfw::createHttpClient(clientOptions(port));

  appfw::HttpRequest request;
  request.target = "/mw-modify";
  auto result = client->request(request);
  ASSERT_TRUE(result) << result.error().message;
  EXPECT_EQ(result.value().status, 202);
  EXPECT_EQ(result.value().headers.at("X-Middleware"), "yes");
  EXPECT_EQ(result.value().body, "base!");
  server->stop();
}

TEST(HttpRouting, MiddlewareExceptionBecomesInternalServerError) {
  auto server = appfw::createHttpServer();
  server->use([](appfw::HttpRequest&, const appfw::HttpNext&) -> appfw::HttpResponse {
    throw std::runtime_error("middleware failure");
  });
  server->route("GET", "/mw-throw", [](const appfw::HttpRequest&) {
    return textResponse("unexpected");
  });
  const auto port = startServer(*server);
  auto client = appfw::createHttpClient(clientOptions(port));

  appfw::HttpRequest request;
  request.target = "/mw-throw";
  auto result = client->request(request);
  ASSERT_TRUE(result) << result.error().message;
  EXPECT_EQ(result.value().status, 500);
  EXPECT_EQ(result.value().body, "Internal Server Error");
  server->stop();
}

TEST(HttpRouting, MiddlewareWrapsStreamAndMultipartRoutes) {
  auto server = appfw::createHttpServer();
  server->use([](appfw::HttpRequest&, const appfw::HttpNext& next) {
    auto response = next();
    response.headers["X-MW"] = "1";
    return response;
  });
  server->routeStream(
      "POST", "/mw-stream",
      [](const appfw::HttpRequest&, appfw::IHttpRequestBody& body) {
        std::string received;
        appfw::Error error;
        if (!body.forEach(
                [&](const char* data, std::size_t size) {
                  received.append(data, size);
                  return true;
                },
                error)) {
          return textResponse(error.message, 400);
        }
        return textResponse("stream:" + received);
      });
  server->routeMultipart(
      "POST", "/mw-multipart",
      [](const appfw::HttpRequest&, appfw::IHttpMultipartReader& reader) {
        std::string received;
        appfw::Error error;
        const bool ok = reader.forEachPart(
            [](const appfw::HttpMultipartPartInfo&) { return true; },
            [&](const char* data, std::size_t size) {
              received.append(data, size);
              return true;
            },
            error);
        if (!ok) return textResponse(error.message, 400);
        return textResponse("multipart:" + received);
      });
  const auto port = startServer(*server);
  auto client = appfw::createHttpClient(clientOptions(port));

  appfw::HttpRequest streamRequest;
  streamRequest.method = "POST";
  streamRequest.target = "/mw-stream";
  streamRequest.body = "payload";
  auto streamResult = client->request(streamRequest);
  ASSERT_TRUE(streamResult) << streamResult.error().message;
  EXPECT_EQ(streamResult.value().body, "stream:payload");
  EXPECT_EQ(streamResult.value().headers.at("X-MW"), "1");

  std::vector<appfw::HttpMultipartPart> parts(1);
  parts[0].name = "field";
  parts[0].body = "mp";
  appfw::HttpRequest multipartRequest;
  multipartRequest.method = "POST";
  multipartRequest.target = "/mw-multipart";
  appfw::Error error;
  ASSERT_TRUE(appfw::setMultipartBody(multipartRequest, std::move(parts), error))
      << error.message;
  auto multipartResult = client->request(multipartRequest);
  ASSERT_TRUE(multipartResult) << multipartResult.error().message;
  EXPECT_EQ(multipartResult.value().body, "multipart:mp");
  EXPECT_EQ(multipartResult.value().headers.at("X-MW"), "1");
  server->stop();
}

TEST(HttpRouting, EncodedSlashStaysInsideSegment) {
  auto server = appfw::createHttpServer();
  server->route("GET", "/seg/{name}", [](const appfw::HttpRequest& request) {
    return textResponse(request.pathParams.at("name") + "|" + request.path +
                        "|" + request.target);
  });
  const auto port = startServer(*server);
  auto client = appfw::createHttpClient(clientOptions(port));

  appfw::HttpRequest request;
  request.target = "/seg/a%2Fb";
  auto result = client->request(request);
  ASSERT_TRUE(result) << result.error().message;
  EXPECT_EQ(result.value().body, "a/b|/seg/a/b|/seg/a%2Fb");
  server->stop();
}

#else

TEST(HttpRouting, DisabledUseIsNoOp) {
  auto server = appfw::createHttpServer();
  EXPECT_NO_THROW(server->use(
      [](appfw::HttpRequest&, const appfw::HttpNext&) {
        return appfw::HttpResponse{};
      }));
}

#endif

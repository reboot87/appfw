#pragma once

#include <foundation/cancellation_token.h>
#include <foundation/foundation_api.h>
#include <foundation/result.h>

#include <cstddef>
#include <cstdint>
#include <functional>
#include <future>
#include <map>
#include <memory>
#include <string>

namespace appfw {

using HttpHeaders = std::map<std::string, std::string>;
using HttpParams = std::map<std::string, std::string>;
using HttpChunkReceiver = std::function<bool(const char* data, std::size_t size)>;
using HttpChunkSource = std::function<Result<std::string>(std::size_t maxBytes)>;

struct HttpRequest {
  std::string method = "GET";
  std::string target = "/";
  std::string path;
  HttpHeaders headers;
  std::string body;
  HttpChunkSource bodySource;
  HttpParams query;
  HttpParams form;
  HttpParams pathParams;
};

struct HttpResponse {
  int status = 200;
  HttpHeaders headers;
  std::string body;
  HttpChunkSource bodySource;
};

using HttpNext = std::function<HttpResponse()>;
using HttpMiddleware =
    std::function<HttpResponse(HttpRequest& request, const HttpNext& next)>;

struct HttpClientOptions {
  std::string baseUrl;
  std::uint32_t connectionTimeoutMs = 5000;
  std::uint32_t readTimeoutMs = 5000;
  std::uint32_t writeTimeoutMs = 5000;
  std::size_t maxBufferedBodyBytes = 16 * 1024 * 1024;
};

class APPFW_API IHttpClient {
public:
  virtual ~IHttpClient() = default;

  virtual Result<HttpResponse> request(
      const HttpRequest& request,
      HttpChunkReceiver onResponseChunk = {},
      CancellationToken cancellationToken = {}) = 0;

  virtual std::future<Result<HttpResponse>> requestAsync(
      HttpRequest request,
      HttpChunkReceiver onResponseChunk = {},
      CancellationToken cancellationToken = {}) = 0;
};

APPFW_API std::unique_ptr<IHttpClient> createHttpClient(HttpClientOptions options = {});

using HttpHandler = std::function<HttpResponse(const HttpRequest& request)>;

class APPFW_API IHttpRequestBody {
public:
  virtual ~IHttpRequestBody() = default;

  virtual bool forEach(HttpChunkReceiver receiver, Error& error) = 0;
};

using HttpStreamHandler = std::function<HttpResponse(
    const HttpRequest& request, IHttpRequestBody& body)>;

struct HttpMultipartPartInfo {
  std::string name;
  std::string filename;
  std::string contentType;
  HttpHeaders headers;
};

using HttpMultipartPartCallback =
    std::function<bool(const HttpMultipartPartInfo& part)>;

class APPFW_API IHttpMultipartReader {
public:
  virtual ~IHttpMultipartReader() = default;

  // 按到达顺序单次遍历；partCallback 返回 false 停止且丢弃剩余，
  // contentCallback 返回 false 表示接收方终止，未消费完的 part 内容自动丢弃。
  virtual bool forEachPart(HttpMultipartPartCallback partCallback,
                           HttpChunkReceiver contentCallback,
                           Error& error) = 0;
};

using HttpMultipartHandler = std::function<HttpResponse(
    const HttpRequest& request, IHttpMultipartReader& reader)>;

struct HttpServerOptions {
  std::string host = "127.0.0.1";
  std::uint16_t port = 0;
  std::size_t workerThreads = 4;
  std::size_t maxBufferedBodyBytes = 16 * 1024 * 1024;
};

class APPFW_API IHttpServer {
public:
  virtual ~IHttpServer() = default;

  virtual void route(std::string method, std::string pattern, HttpHandler handler) = 0;
  virtual void routeStream(std::string method, std::string pattern,
                           HttpStreamHandler handler) = 0;
  virtual void routeMultipart(std::string method, std::string pattern,
                              HttpMultipartHandler handler) = 0;
  virtual void use(HttpMiddleware middleware) = 0;
  virtual Result<std::uint16_t> listen(const HttpServerOptions& options = {}) = 0;
  virtual void stop() = 0;
  virtual bool running() const = 0;
};

APPFW_API std::unique_ptr<IHttpServer> createHttpServer();

} // namespace appfw

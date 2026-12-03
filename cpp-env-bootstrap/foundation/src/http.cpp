#include <foundation/http.h>
#include <foundation/thread_pool.h>

#ifdef APPFW_HAS_HTTP
#include <httplib.h>
#endif

#include <chrono>
#include <utility>

namespace appfw {
namespace {

#ifdef APPFW_HAS_HTTP

Error transportError(httplib::Error error) {
  return Error{"HTTP transport error (" +
               std::to_string(static_cast<int>(error)) + ")"};
}

class HttpClient final : public IHttpClient {
public:
  explicit HttpClient(HttpClientOptions options) : options_(std::move(options)) {}

  Result<HttpResponse> request(
      const HttpRequest& request,
      HttpChunkReceiver onResponseChunk,
      CancellationToken cancellationToken) override {
    if (cancellationToken.isCanceled()) return Error{"HTTP request canceled"};
    if (request.method.empty()) return Error{"HTTP method is empty"};
    if (request.bodySource && !request.body.empty()) {
      return Error{"HTTP request body and bodySource are mutually exclusive"};
    }
    if (request.body.size() > options_.maxBufferedBodyBytes) {
      return Error{"HTTP request body exceeds the configured buffer limit"};
    }
#ifdef APPFW_HAS_TLS
    if (options_.baseUrl.rfind("http://", 0) != 0 &&
        options_.baseUrl.rfind("https://", 0) != 0) {
      return Error{"HTTP base URL must use http:// or https://"};
    }
#else
    if (options_.baseUrl.rfind("http://", 0) != 0) {
      return Error{"HTTP base URL must use http://"};
    }
#endif

    const std::string target = request.target.empty() ? "/" : request.target;
    if (target.front() != '/') {
      return Error{"HTTP request target must be an absolute path"};
    }

    httplib::Client client(options_.baseUrl);
    if (!client.is_valid()) return Error{"invalid HTTP base URL"};
    client.set_connection_timeout(
        std::chrono::milliseconds(options_.connectionTimeoutMs));
    client.set_read_timeout(std::chrono::milliseconds(options_.readTimeoutMs));
    client.set_write_timeout(std::chrono::milliseconds(options_.writeTimeoutMs));

    httplib::Request nativeRequest;
    nativeRequest.method = request.method;
    nativeRequest.path = target;
    nativeRequest.body = request.body;
    for (const auto& header : request.headers) {
      nativeRequest.headers.emplace(header.first, header.second);
    }

    const auto cancelProgress = [&cancellationToken](std::size_t, std::size_t) {
      return !cancellationToken.isCanceled();
    };
    nativeRequest.download_progress = cancelProgress;
    nativeRequest.upload_progress = cancelProgress;

    constexpr std::size_t chunkBytes = 64 * 1024;
    Error streamError;
    bool streamFailed = false;
    if (request.bodySource) {
      nativeRequest.headers.erase("Content-Length");
      nativeRequest.set_header("Transfer-Encoding", "chunked");
      nativeRequest.content_provider_ =
          [&](std::size_t, std::size_t, httplib::DataSink& sink) {
            if (cancellationToken.isCanceled()) return false;
            try {
              auto chunk = request.bodySource(chunkBytes);
              if (!chunk) {
                streamError = chunk.error();
                streamFailed = true;
                return false;
              }
              if (cancellationToken.isCanceled()) return false;
              if (chunk.value().size() > chunkBytes) {
                streamError = Error{"HTTP request source chunk exceeds maxBytes"};
                streamFailed = true;
                return false;
              }
              if (chunk.value().empty()) {
                sink.done();
                return true;
              }
              return sink.write(chunk.value().data(), chunk.value().size());
            } catch (...) {
              streamError = Error{"HTTP request source threw an exception"};
              streamFailed = true;
              return false;
            }
          };
      nativeRequest.is_chunked_content_provider_ = true;
    }

    std::string responseBody;
    bool bodyLimitExceeded = false;
    nativeRequest.content_receiver =
        [&](const char* data, std::size_t size, std::uint64_t, std::uint64_t) {
          if (cancellationToken.isCanceled()) return false;
          if (onResponseChunk) {
            try {
              if (onResponseChunk(data, size)) return true;
              streamError = Error{"HTTP response receiver stopped"};
            } catch (...) {
              streamError = Error{"HTTP response receiver threw an exception"};
            }
            streamFailed = true;
            return false;
          }
          if (responseBody.size() > options_.maxBufferedBodyBytes ||
              size > options_.maxBufferedBodyBytes - responseBody.size()) {
            bodyLimitExceeded = true;
            return false;
          }
          responseBody.append(data, size);
          return true;
        };

    auto nativeResult = client.send(nativeRequest);
    if (streamFailed) return streamError;
    if (!nativeResult) {
      if (cancellationToken.isCanceled()) return Error{"HTTP request canceled"};
      if (bodyLimitExceeded) {
        return Error{"HTTP response body exceeds the configured buffer limit"};
      }
      return transportError(nativeResult.error());
    }
    if (cancellationToken.isCanceled()) return Error{"HTTP request canceled"};

    HttpResponse response;
    response.status = nativeResult->status;
    for (const auto& header : nativeResult->headers) {
      response.headers[header.first] = header.second;
    }
    response.body = std::move(responseBody);
    return response;
  }

  std::future<Result<HttpResponse>> requestAsync(
      HttpRequest request,
      HttpChunkReceiver onResponseChunk,
      CancellationToken cancellationToken) override {
    return pool_.submit([this, request = std::move(request),
                         onResponseChunk = std::move(onResponseChunk),
                         cancellationToken]() mutable {
      return this->request(request, std::move(onResponseChunk), cancellationToken);
    });
  }

private:
  HttpClientOptions options_;
  ThreadPool pool_{4};
};

#else

class StubHttpClient final : public IHttpClient {
public:
  Result<HttpResponse> request(const HttpRequest&, HttpChunkReceiver,
                               CancellationToken) override {
    return Error{"HTTP support is disabled"};
  }

  std::future<Result<HttpResponse>> requestAsync(
      HttpRequest, HttpChunkReceiver, CancellationToken) override {
    std::promise<Result<HttpResponse>> promise;
    promise.set_value(Result<HttpResponse>(Error{"HTTP support is disabled"}));
    return promise.get_future();
  }
};

#endif

} // namespace

std::unique_ptr<IHttpClient> createHttpClient(HttpClientOptions options) {
#ifdef APPFW_HAS_HTTP
  return std::make_unique<HttpClient>(std::move(options));
#else
  (void)options;
  return std::make_unique<StubHttpClient>();
#endif
}

} // namespace appfw

#include <foundation/http.h>

#ifdef APPFW_HAS_HTTP
#include <httplib.h>
#endif

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cstdint>
#include <limits>
#include <mutex>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace appfw {
namespace {

#ifdef APPFW_HAS_HTTP

bool equalsIgnoringCase(const std::string& left, const std::string& right) {
  if (left.size() != right.size()) return false;
  for (std::size_t i = 0; i < left.size(); ++i) {
    const auto l = static_cast<unsigned char>(left[i]);
    const auto r = static_cast<unsigned char>(right[i]);
    if (std::tolower(l) != std::tolower(r)) return false;
  }
  return true;
}

constexpr std::size_t httpChunkBytes = 64 * 1024;

const std::string* findHeaderValue(const HttpHeaders& headers,
                                   const std::string& name) {
  for (const auto& header : headers) {
    if (equalsIgnoringCase(header.first, name)) return &header.second;
  }
  return nullptr;
}

bool parseContentLength(const std::string& value, std::size_t& length) {
  if (value.empty()) return false;
  std::size_t parsed = 0;
  for (const char c : value) {
    if (std::isdigit(static_cast<unsigned char>(c)) == 0) return false;
    const auto digit = static_cast<std::size_t>(c - '0');
    if (parsed > (static_cast<std::size_t>(-1) - digit) / 10) return false;
    parsed = parsed * 10 + digit;
  }
  length = parsed;
  return true;
}

void drainContent(httplib::ContentReader& reader) {
  try {
    (void)reader([](const char*, std::size_t) { return true; });
  } catch (...) {
  }
}

std::string trimCopy(const std::string& value) {
  std::size_t begin = 0;
  std::size_t end = value.size();
  while (begin < end &&
         std::isspace(static_cast<unsigned char>(value[begin])) != 0) {
    ++begin;
  }
  while (end > begin &&
         std::isspace(static_cast<unsigned char>(value[end - 1])) != 0) {
    --end;
  }
  return value.substr(begin, end - begin);
}

bool isFormUrlEncoded(const HttpHeaders& headers) {
  const auto* value = findHeaderValue(headers, "Content-Type");
  if (value == nullptr) return false;
  std::string mediaType = *value;
  const auto semicolon = mediaType.find(';');
  if (semicolon != std::string::npos) mediaType.erase(semicolon);
  return equalsIgnoringCase(trimCopy(mediaType),
                            "application/x-www-form-urlencoded");
}

bool isHexDigit(char c) {
  return std::isxdigit(static_cast<unsigned char>(c)) != 0;
}

int hexDigitValue(char c) {
  if (c >= '0' && c <= '9') return c - '0';
  if (c >= 'a' && c <= 'f') return c - 'a' + 10;
  return c - 'A' + 10;
}

// 百分号解码：'%' 后必须是两位十六进制，否则返回 false。
bool percentDecode(const std::string& input, bool plusToSpace,
                   std::string& output) {
  output.clear();
  output.reserve(input.size());
  for (std::size_t i = 0; i < input.size(); ++i) {
    const char c = input[i];
    if (c == '%') {
      if (i + 2 >= input.size() || !isHexDigit(input[i + 1]) ||
          !isHexDigit(input[i + 2])) {
        return false;
      }
      const int value = hexDigitValue(input[i + 1]) * 16 +
                        hexDigitValue(input[i + 2]);
      output.push_back(static_cast<char>(value));
      i += 2;
    } else if (plusToSpace && c == '+') {
      output.push_back(' ');
    } else {
      output.push_back(c);
    }
  }
  return true;
}

// 去掉前导 '/' 后按 '/' 切段；根路径得到空段列表。
std::vector<std::string> splitPathSegments(const std::string& path) {
  std::vector<std::string> segments;
  std::size_t start = 0;
  if (!path.empty() && path.front() == '/') start = 1;
  if (start >= path.size()) return segments;
  while (true) {
    const auto slash = path.find('/', start);
    if (slash == std::string::npos) {
      segments.push_back(path.substr(start));
      break;
    }
    segments.push_back(path.substr(start, slash - start));
    start = slash + 1;
  }
  return segments;
}

enum class SegmentKind { Static, Param, Wildcard };

struct PatternSegment {
  SegmentKind kind = SegmentKind::Static;
  std::string value;
};

struct CompiledPattern {
  std::vector<PatternSegment> segments;
};

// 仅 `{name}`（name 非空）和末段 `*` 是特殊语法；其余原样静态匹配。
CompiledPattern compilePattern(const std::string& pattern) {
  CompiledPattern compiled;
  const auto raw = splitPathSegments(pattern);
  for (std::size_t i = 0; i < raw.size(); ++i) {
    const std::string& segment = raw[i];
    const bool isLast = (i + 1 == raw.size());
    PatternSegment out;
    if (segment.size() > 2 && segment.front() == '{' &&
        segment.back() == '}') {
      out.kind = SegmentKind::Param;
      out.value = segment.substr(1, segment.size() - 2);
    } else if (isLast && segment == "*") {
      out.kind = SegmentKind::Wildcard;
      out.value = "*";
    } else {
      out.kind = SegmentKind::Static;
      out.value = segment;
    }
    compiled.segments.push_back(std::move(out));
  }
  return compiled;
}

struct PatternMatch {
  bool matched = false;
  HttpParams params;
  std::vector<int> specificity;
};

PatternMatch matchPattern(const CompiledPattern& pattern,
                          const std::vector<std::string>& segments) {
  PatternMatch result;
  std::size_t index = 0;
  for (const auto& segment : pattern.segments) {
    if (segment.kind == SegmentKind::Wildcard) {
      std::string rest;
      for (std::size_t i = index; i < segments.size(); ++i) {
        if (i != index) rest.push_back('/');
        rest += segments[i];
      }
      result.params["*"] = std::move(rest);
      result.specificity.push_back(0);
      index = segments.size();
      continue;
    }
    if (index >= segments.size()) return PatternMatch{};
    if (segment.kind == SegmentKind::Static) {
      if (segments[index] != segment.value) return PatternMatch{};
      result.specificity.push_back(2);
    } else {
      if (segments[index].empty()) return PatternMatch{};
      result.params[segment.value] = segments[index];
      result.specificity.push_back(1);
    }
    ++index;
  }
  if (index != segments.size()) return PatternMatch{};
  result.matched = true;
  return result;
}

// 静态(2) > 参数(1) > 通配(0)；更短的精确保留为更具体。
int compareSpecificity(const std::vector<int>& left,
                       const std::vector<int>& right) {
  const std::size_t count = std::max(left.size(), right.size());
  for (std::size_t i = 0; i < count; ++i) {
    const int l = i < left.size() ? left[i] : 3;
    const int r = i < right.size() ? right[i] : 3;
    if (l != r) return l < r ? -1 : 1;
  }
  return 0;
}

// '&' 分隔、'=' 分隔；'+' 解码为空格；重复 key 后者覆盖。
bool parseUrlEncodedParams(const std::string& text, HttpParams& params) {
  std::size_t start = 0;
  while (start <= text.size()) {
    const auto ampersand = text.find('&', start);
    const std::string pair = text.substr(
        start, ampersand == std::string::npos ? std::string::npos
                                             : ampersand - start);
    if (!pair.empty()) {
      const auto equals = pair.find('=');
      const std::string rawKey =
          equals == std::string::npos ? pair : pair.substr(0, equals);
      const std::string rawValue =
          equals == std::string::npos ? std::string() : pair.substr(equals + 1);
      std::string key;
      std::string value;
      if (!percentDecode(rawKey, true, key) ||
          !percentDecode(rawValue, true, value)) {
        return false;
      }
      params[key] = std::move(value);
    }
    if (ampersand == std::string::npos) break;
    start = ampersand + 1;
  }
  return true;
}

struct DecodedTarget {
  std::vector<std::string> segments;
  std::string path;
  HttpParams query;
};

// 从原始 target 取路径（去掉 ?query），先按 '/' 切段再逐段解码；
// 解码后不再重新切段，因此 %2F 留在段内。
bool decodeTarget(const std::string& target, DecodedTarget& decoded) {
  std::string raw = target;
  const auto fragment = raw.find('#');
  if (fragment != std::string::npos) raw.erase(fragment);

  std::string rawPath = raw;
  std::string rawQuery;
  const auto question = raw.find('?');
  if (question != std::string::npos) {
    rawPath = raw.substr(0, question);
    rawQuery = raw.substr(question + 1);
  }

  decoded.segments = splitPathSegments(rawPath);
  decoded.path = "/";
  for (std::size_t i = 0; i < decoded.segments.size(); ++i) {
    std::string segment;
    if (!percentDecode(decoded.segments[i], false, segment)) return false;
    decoded.segments[i] = segment;
    if (i != 0) decoded.path.push_back('/');
    decoded.path += segment;
  }
  if (!rawQuery.empty() &&
      !parseUrlEncodedParams(rawQuery, decoded.query)) {
    return false;
  }
  return true;
}

class HttpRequestBody final : public IHttpRequestBody {
public:
  HttpRequestBody() = default;
  explicit HttpRequestBody(httplib::ContentReader reader)
      : reader_(std::move(reader.reader_)) {}

  bool forEach(HttpChunkReceiver receiver, Error& error) override {
    if (!receiver) {
      error = Error{"HTTP request body receiver is empty"};
      return false;
    }
    if (consumed_) {
      error = Error{"HTTP request body can only be consumed once"};
      return false;
    }
    consumed_ = true;
    if (!reader_) return true;

    bool receiverStopped = false;
    bool receiverThrew = false;
    const bool ok = reader_([&](const char* data, std::size_t size) {
      try {
        if (receiver(data, size)) return true;
        receiverStopped = true;
      } catch (...) {
        receiverThrew = true;
      }
      return false;
    });
    if (ok) return true;
    if (receiverThrew) {
      error = Error{"HTTP request body receiver threw an exception"};
    } else if (receiverStopped) {
      error = Error{"HTTP request body receiver stopped"};
    } else {
      error = Error{"HTTP request body read failed"};
    }
    return false;
  }

private:
  httplib::ContentReader::Reader reader_;
  bool consumed_ = false;
};

// 单次推送式 multipart 遍历：partCallback 收到边界信号，contentCallback
// 收到当前 part 的数据；partCallback 返回 false 后继续吞掉剩余内容但不
// 再回调用户，保证解析器能走到结尾。
class HttpMultipartReader final : public IHttpMultipartReader {
public:
  explicit HttpMultipartReader(httplib::ContentReader reader)
      : reader_(std::move(reader)) {}

  bool forEachPart(HttpMultipartPartCallback partCallback,
                   HttpChunkReceiver contentCallback,
                   Error& error) override {
    if (consumed_) {
      error = Error{"HTTP multipart body can only be consumed once"};
      return false;
    }
    consumed_ = true;
    if (!partCallback) {
      error = Error{"HTTP multipart part callback is empty"};
      return false;
    }

    bool stopping = false;
    bool receiverStopped = false;
    bool receiverThrew = false;
    bool partThrew = false;
    bool parseOk = false;
    try {
      parseOk = reader_(
          [&](const httplib::MultipartFormData& file) {
            if (stopping) return true;
            HttpMultipartPartInfo info;
            info.name = file.name;
            info.filename = file.filename;
            info.contentType = file.content_type;
            if (!file.content_type.empty()) {
              info.headers["Content-Type"] = file.content_type;
            }
            bool proceed = false;
            try {
              proceed = partCallback(info);
            } catch (...) {
              partThrew = true;
            }
            if (!proceed) stopping = true;
            return true;
          },
          [&](const char* data, std::size_t size) {
            if (stopping) return true;
            if (!contentCallback) return true;
            bool accepted = false;
            try {
              accepted = contentCallback(data, size);
            } catch (...) {
              receiverThrew = true;
            }
            if (!accepted) {
              receiverStopped = true;
              return false;
            }
            return true;
          });
    } catch (...) {
      receiverThrew = true;
    }

    if (partThrew) {
      error = Error{"HTTP multipart part callback threw an exception"};
      return false;
    }
    if (receiverThrew) {
      error = Error{"HTTP multipart receiver threw an exception"};
      return false;
    }
    if (receiverStopped) {
      error = Error{"HTTP multipart receiver stopped"};
      return false;
    }
    if (!parseOk) {
      error = Error{"HTTP multipart body read failed"};
      return false;
    }
    return true;
  }

private:
  httplib::ContentReader reader_;
  bool consumed_ = false;
};

class HttpServer final : public IHttpServer {
public:
  ~HttpServer() override { stop(); }

  void route(std::string method, std::string pattern,
             HttpHandler handler) override {
    Route route;
    route.method = std::move(method);
    route.pattern = std::move(pattern);
    route.compiled = compilePattern(route.pattern);
    route.handler = std::move(handler);
    std::lock_guard<std::mutex> lock(routesMutex_);
    route.sequence = nextRouteSequence_++;
    routes_.push_back(std::move(route));
  }

  void routeStream(std::string method, std::string pattern,
                   HttpStreamHandler handler) override {
    StreamRoute route;
    route.method = std::move(method);
    route.pattern = std::move(pattern);
    route.compiled = compilePattern(route.pattern);
    route.handler = std::move(handler);
    std::lock_guard<std::mutex> lock(routesMutex_);
    route.sequence = nextRouteSequence_++;
    streamRoutes_.push_back(std::move(route));
  }

  void routeMultipart(std::string method, std::string pattern,
                      HttpMultipartHandler handler) override {
    MultipartRoute route;
    route.method = std::move(method);
    route.pattern = std::move(pattern);
    route.compiled = compilePattern(route.pattern);
    route.handler = std::move(handler);
    std::lock_guard<std::mutex> lock(routesMutex_);
    route.sequence = nextRouteSequence_++;
    multipartRoutes_.push_back(std::move(route));
  }

  void use(HttpMiddleware middleware) override {
    std::lock_guard<std::mutex> lock(routesMutex_);
    middlewares_.push_back(std::move(middleware));
  }

  Result<std::uint16_t> listen(const HttpServerOptions& options) override {
    std::lock_guard<std::mutex> lock(lifecycleMutex_);
    if (server_) return Error{"HTTP server is already listening"};

    auto server = std::make_unique<httplib::Server>();
    const std::size_t workerThreads =
        options.workerThreads == 0 ? 1 : options.workerThreads;
    server->new_task_queue = [workerThreads] {
      return new httplib::ThreadPool(workerThreads);
    };
    // 请求体由流式/分片或缓冲路径自行限制，这里放开底层全局上限。
    server->set_payload_max_length(
        (std::numeric_limits<std::size_t>::max)());
#ifdef _WIN32
    server->set_socket_options([](::socket_t socket) {
      const int yes = 1;
      setsockopt(socket, SOL_SOCKET, SO_EXCLUSIVEADDRUSE,
                 reinterpret_cast<const char*>(&yes), sizeof(yes));
    });
#endif
    maxBufferedBodyBytes_ = options.maxBufferedBodyBytes;
    // Range 由 makeFileResponse 统一处理，关闭 httplib 的自动 Range 语义，
    // 避免 206 响应被二次切片或非法 Range 提前返回 416。
    server->set_pre_routing_handler(
        [](const httplib::Request& request,
           httplib::Response&) -> httplib::Server::HandlerResponse {
          // 实际对象是 process_request 内的非 const Request，这里只是借
          // const 引用清除 httplib 已解析的 Range，交由 makeFileResponse 处理。
          const_cast<httplib::Request&>(request).ranges.clear();
          return httplib::Server::HandlerResponse::Unhandled;
        });

    // 所有路由都在自己的注册表里做匹配与优先级判定，这里只注册通配入口。
    const auto plainHandler = [this](const httplib::Request& request,
                                     httplib::Response& response) {
      dispatch(request, response, nullptr);
    };
    const auto contentHandler = [this](const httplib::Request& request,
                                       httplib::Response& response,
                                       httplib::ContentReader contentReader) {
      dispatch(request, response, &contentReader);
    };
    server->Get(".*", plainHandler);
    server->Options(".*", plainHandler);
    server->Post(".*", plainHandler);
    server->Put(".*", plainHandler);
    server->Patch(".*", plainHandler);
    server->Delete(".*", plainHandler);
    server->Post(".*", contentHandler);
    server->Put(".*", contentHandler);
    server->Patch(".*", contentHandler);
    server->Delete(".*", contentHandler);

    const int port = options.port == 0
                         ? server->bind_to_any_port(options.host)
                         : (server->bind_to_port(options.host, options.port)
                                ? static_cast<int>(options.port)
                                : -1);
    if (port < 0) return Error{"failed to bind HTTP server"};

    server_ = std::move(server);
    running_.store(true, std::memory_order_release);
    try {
      listener_ = std::thread([this, nativeServer = server_.get()] {
        (void)nativeServer->listen_after_bind();
        running_.store(false, std::memory_order_release);
      });
    } catch (...) {
      running_.store(false, std::memory_order_release);
      server_->stop();
      server_.reset();
      return Error{"failed to start HTTP server thread"};
    }
    server_->wait_until_ready();
    if (!running_.load(std::memory_order_acquire)) {
      if (listener_.joinable()) listener_.join();
      server_.reset();
      return Error{"failed to start HTTP server listener"};
    }

    return static_cast<std::uint16_t>(port);
  }

  void stop() override {
    std::unique_ptr<httplib::Server> server;
    std::thread listener;
    {
      std::lock_guard<std::mutex> lock(lifecycleMutex_);
      running_.store(false, std::memory_order_release);
      if (!server_) return;
      server = std::move(server_);
      listener = std::move(listener_);
    }

    server->stop();
    if (listener.joinable()) listener.join();
    server.reset();
  }

  bool running() const override {
    return running_.load(std::memory_order_acquire);
  }

private:
  struct Route {
    std::string method;
    std::string pattern;
    CompiledPattern compiled;
    std::uint64_t sequence = 0;
    HttpHandler handler;
  };

  struct StreamRoute {
    std::string method;
    std::string pattern;
    CompiledPattern compiled;
    std::uint64_t sequence = 0;
    HttpStreamHandler handler;
  };

  struct MultipartRoute {
    std::string method;
    std::string pattern;
    CompiledPattern compiled;
    std::uint64_t sequence = 0;
    HttpMultipartHandler handler;
  };

  enum class RouteKind { Buffered, Stream, Multipart };

  struct SelectedRoute {
    bool valid = false;
    RouteKind kind = RouteKind::Buffered;
    std::uint64_t sequence = 0;
    std::vector<int> specificity;
    HttpParams pathParams;
    HttpHandler buffered;
    HttpStreamHandler stream;
    HttpMultipartHandler multipart;
  };

  template <typename RouteT, typename Assign>
  static void considerRoute(const RouteT& route, const std::string& method,
                            const std::vector<std::string>& segments,
                            bool eligible, RouteKind kind,
                            SelectedRoute& selected, bool& pathMatched,
                            const Assign& assign) {
    const auto match = matchPattern(route.compiled, segments);
    if (!match.matched) return;
    pathMatched = true;
    if (!eligible || route.method != method) return;
    if (selected.valid) {
      const int comparison =
          compareSpecificity(match.specificity, selected.specificity);
      if (comparison < 0) return;
      if (comparison == 0 && route.sequence >= selected.sequence) return;
    }
    selected.valid = true;
    selected.kind = kind;
    selected.sequence = route.sequence;
    selected.specificity = match.specificity;
    selected.pathParams = match.params;
    assign(route);
  }

  // 递归包裹：注册顺序进入，返回时自然逆序。
  static HttpResponse runChain(const std::vector<HttpMiddleware>& middlewares,
                               std::size_t index, HttpRequest& request,
                               const HttpNext& terminal) {
    if (index >= middlewares.size()) return terminal();
    const HttpMiddleware& middleware = middlewares[index];
    return middleware(request, [&middlewares, &request, &terminal, index]() {
      return runChain(middlewares, index + 1, request, terminal);
    });
  }

  static void setText(httplib::Response& response, int status,
                      const char* text) {
    response.status = status;
    response.set_content(text, "text/plain");
  }

  static void applyResponse(HttpResponse response,
                            httplib::Response& nativeResponse) {
    if (response.bodySource && !response.body.empty()) {
      nativeResponse.status = 500;
      nativeResponse.set_content("Internal Server Error", "text/plain");
      return;
    }

    nativeResponse.status = response.status;
    for (const auto& header : response.headers) {
      nativeResponse.headers.emplace(header.first, header.second);
    }
    const auto responseContentType = contentType(response);
    if (!response.bodySource) {
      nativeResponse.set_content(std::move(response.body), responseContentType);
      return;
    }

    std::size_t fixedLength = 0;
    const auto* lengthHeader = findHeaderValue(response.headers, "Content-Length");
    if (lengthHeader != nullptr &&
        parseContentLength(*lengthHeader, fixedLength)) {
      nativeResponse.set_content_provider(
          fixedLength, responseContentType,
          [source = std::move(response.bodySource)](
              std::size_t, std::size_t length,
              httplib::DataSink& sink) mutable {
            if (length == 0) return true;
            const auto request = std::min(length, httpChunkBytes);
            try {
              auto chunk = source(request);
              if (!chunk || chunk.value().empty() ||
                  chunk.value().size() > request) {
                return false;
              }
              return sink.write(chunk.value().data(), chunk.value().size());
            } catch (...) {
              return false;
            }
          });
      return;
    }

    nativeResponse.headers.erase("Content-Length");
    nativeResponse.set_chunked_content_provider(
        responseContentType,
        [source = std::move(response.bodySource)](std::size_t,
                                                  httplib::DataSink& sink) mutable {
          try {
            auto chunk = source(httpChunkBytes);
            if (!chunk || chunk.value().size() > httpChunkBytes) return false;
            if (chunk.value().empty()) {
              sink.done();
              return true;
            }
            return sink.write(chunk.value().data(), chunk.value().size());
          } catch (...) {
            return false;
          }
        });
  }

  static std::string contentType(const HttpResponse& response) {
    for (const auto& header : response.headers) {
      if (equalsIgnoringCase(header.first, "Content-Type")) {
        return header.second;
      }
    }
    return "text/plain";
  }

  void dispatch(const httplib::Request& nativeRequest,
                httplib::Response& nativeResponse,
                httplib::ContentReader* contentReader) {
    DecodedTarget target;
    if (!decodeTarget(nativeRequest.target, target)) {
      if (contentReader != nullptr) drainContent(*contentReader);
      setText(nativeResponse, 400, "Bad Request");
      return;
    }

    const bool hasContent = contentReader != nullptr;
    SelectedRoute selected;
    bool pathMatched = false;
    std::vector<HttpMiddleware> middlewares;
    {
      std::lock_guard<std::mutex> lock(routesMutex_);
      for (const auto& route : routes_) {
        considerRoute(
            route, nativeRequest.method, target.segments, true,
            RouteKind::Buffered, selected, pathMatched,
            [&selected](const Route& matched) {
              selected.buffered = matched.handler;
            });
      }
      for (const auto& route : streamRoutes_) {
        considerRoute(
            route, nativeRequest.method, target.segments, true,
            RouteKind::Stream, selected, pathMatched,
            [&selected](const StreamRoute& matched) {
              selected.stream = matched.handler;
            });
      }
      for (const auto& route : multipartRoutes_) {
        considerRoute(
            route, nativeRequest.method, target.segments, hasContent,
            RouteKind::Multipart, selected, pathMatched,
            [&selected](const MultipartRoute& matched) {
              selected.multipart = matched.handler;
            });
      }
      middlewares = middlewares_;
    }

    if (!selected.valid) {
      if (contentReader != nullptr) drainContent(*contentReader);
      setText(nativeResponse, pathMatched ? 405 : 404,
              pathMatched ? "Method Not Allowed" : "Not Found");
      return;
    }

    HttpRequest request;
    request.method = nativeRequest.method;
    request.target = nativeRequest.target;
    request.path = target.path;
    request.query = target.query;
    request.pathParams = selected.pathParams;
    for (const auto& header : nativeRequest.headers) {
      request.headers[header.first] = header.second;
    }

    try {
      HttpResponse response;
      if (selected.kind == RouteKind::Multipart) {
        if (!hasContent || !nativeRequest.is_multipart_form_data()) {
          if (contentReader != nullptr) drainContent(*contentReader);
          setText(nativeResponse, 400, "Bad Request");
          return;
        }
        HttpMultipartReader reader(std::move(*contentReader));
        response = runChain(middlewares, 0, request, [&]() {
          return selected.multipart(request, reader);
        });
      } else if (selected.kind == RouteKind::Stream) {
        HttpRequestBody body;
        if (contentReader != nullptr) {
          body = HttpRequestBody(std::move(*contentReader));
        }
        response = runChain(middlewares, 0, request, [&]() {
          return selected.stream(request, body);
        });
      } else {
        if (contentReader != nullptr) {
          std::string body;
          bool tooLarge = false;
          bool readFailed = false;
          bool ok = false;
          try {
            ok = (*contentReader)([&](const char* data, std::size_t size) {
              if (body.size() > maxBufferedBodyBytes_ ||
                  size > maxBufferedBodyBytes_ - body.size()) {
                tooLarge = true;
                return false;
              }
              body.append(data, size);
              return true;
            });
          } catch (...) {
            readFailed = true;
          }
          if (tooLarge) {
            nativeResponse.status = 413;
            nativeResponse.headers.emplace("Connection", "close");
            nativeResponse.set_content("Payload Too Large", "text/plain");
            return;
          }
          if (readFailed || !ok) {
            nativeResponse.status = 400;
            nativeResponse.headers.emplace("Connection", "close");
            nativeResponse.set_content("Bad Request", "text/plain");
            return;
          }
          request.body = std::move(body);
        } else {
          request.body = nativeRequest.body;
        }
        if (isFormUrlEncoded(request.headers) &&
            !parseUrlEncodedParams(request.body, request.form)) {
          setText(nativeResponse, 400, "Bad Request");
          return;
        }
        response = runChain(middlewares, 0, request, [&]() {
          return selected.buffered(request);
        });
      }
      applyResponse(std::move(response), nativeResponse);
    } catch (...) {
      nativeResponse.status = 500;
      nativeResponse.set_content("Internal Server Error", "text/plain");
    }
  }

  std::mutex lifecycleMutex_;
  std::unique_ptr<httplib::Server> server_;
  std::thread listener_;
  std::atomic<bool> running_{false};

  std::mutex routesMutex_;
  std::vector<Route> routes_;
  std::vector<StreamRoute> streamRoutes_;
  std::vector<MultipartRoute> multipartRoutes_;
  std::vector<HttpMiddleware> middlewares_;
  std::uint64_t nextRouteSequence_ = 0;
  std::size_t maxBufferedBodyBytes_ = 16 * 1024 * 1024;
};

#else

class StubHttpServer final : public IHttpServer {
public:
  void route(std::string, std::string, HttpHandler) override {}
  void routeStream(std::string, std::string, HttpStreamHandler) override {}
  void routeMultipart(std::string, std::string, HttpMultipartHandler) override {}
  void use(HttpMiddleware) override {}
  Result<std::uint16_t> listen(const HttpServerOptions&) override {
    return Error{"HTTP support is disabled"};
  }
  void stop() override {}
  bool running() const override { return false; }
};

#endif

} // namespace

std::unique_ptr<IHttpServer> createHttpServer() {
#ifdef APPFW_HAS_HTTP
  return std::make_unique<HttpServer>();
#else
  return std::make_unique<StubHttpServer>();
#endif
}

} // namespace appfw

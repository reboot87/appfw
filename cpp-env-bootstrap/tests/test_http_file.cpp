#include <foundation/http.h>
#include <foundation/http_file.h>
#include <gtest/gtest.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <stdexcept>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

using namespace std::chrono_literals;

namespace {

#ifdef APPFW_HAS_HTTP

constexpr std::size_t chunkBytes = 64 * 1024;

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
  options.connectionTimeoutMs = 5000;
  options.readTimeoutMs = 60000;
  options.writeTimeoutMs = 60000;
  return options;
}

appfw::HttpResponse textResponse(const std::string& body, int status = 200) {
  appfw::HttpResponse response;
  response.status = status;
  response.headers["Content-Type"] = "text/plain";
  response.body = body;
  return response;
}

class TempDir {
public:
  TempDir() {
    static std::atomic<std::uint64_t> counter{0};
    const auto stamp = static_cast<std::uint64_t>(
        std::chrono::steady_clock::now().time_since_epoch().count());
    path_ = std::filesystem::temp_directory_path() /
            ("appfw-http-file-" + std::to_string(stamp) + "-" +
             std::to_string(counter.fetch_add(1)));
    std::filesystem::create_directories(path_);
  }

  ~TempDir() {
    std::error_code ignored;
    std::filesystem::remove_all(path_, ignored);
  }

  TempDir(const TempDir&) = delete;
  TempDir& operator=(const TempDir&) = delete;

  const std::filesystem::path& path() const { return path_; }

private:
  std::filesystem::path path_;
};

std::string readFile(const std::filesystem::path& path) {
  std::ifstream input(path, std::ios::binary);
  return std::string(std::istreambuf_iterator<char>(input),
                     std::istreambuf_iterator<char>());
}

void writeFile(const std::filesystem::path& path, const std::string& content) {
  std::ofstream output(path, std::ios::binary | std::ios::trunc);
  output.write(content.data(), static_cast<std::streamsize>(content.size()));
}

std::size_t countFiles(const std::filesystem::path& directory) {
  std::size_t count = 0;
  for (const auto& entry : std::filesystem::directory_iterator(directory)) {
    if (entry.is_regular_file()) ++count;
  }
  return count;
}

constexpr std::uint64_t fnvOffset = 1469598103934665603ull;
constexpr std::uint64_t fnvPrime = 1099511628211ull;

std::uint64_t fnv1a(const char* data, std::size_t size,
                    std::uint64_t hash = fnvOffset) {
  for (std::size_t i = 0; i < size; ++i) {
    hash ^= static_cast<unsigned char>(data[i]);
    hash *= fnvPrime;
  }
  return hash;
}

std::uint64_t makePatternFile(const std::filesystem::path& path,
                              std::size_t totalBytes) {
  std::ofstream output(path, std::ios::binary | std::ios::trunc);
  std::string block(chunkBytes, '\0');
  std::uint64_t hash = fnvOffset;
  std::size_t written = 0;
  while (written < totalBytes) {
    const auto size = std::min(block.size(), totalBytes - written);
    for (std::size_t i = 0; i < size; ++i) {
      const auto index = written + i;
      block[i] = static_cast<char>((index * 31u + 7u) & 0xFFu);
    }
    output.write(block.data(), static_cast<std::streamsize>(size));
    hash = fnv1a(block.data(), size, hash);
    written += size;
  }
  return hash;
}

std::uint64_t hashFile(const std::filesystem::path& path) {
  std::ifstream input(path, std::ios::binary);
  std::uint64_t hash = fnvOffset;
  std::string block(chunkBytes, '\0');
  while (input) {
    input.read(&block[0], static_cast<std::streamsize>(block.size()));
    const auto read = input.gcount();
    if (read <= 0) break;
    hash = fnv1a(block.data(), static_cast<std::size_t>(read), hash);
  }
  return hash;
}

std::string collectSource(appfw::HttpChunkSource source, appfw::Error& error) {
  std::string body;
  while (source) {
    auto chunk = source(chunkBytes);
    if (!chunk) {
      error = chunk.error();
      return {};
    }
    if (chunk.value().empty()) break;
    body += chunk.value();
  }
  return body;
}

std::vector<std::string> split(const std::string& text, char separator) {
  std::vector<std::string> fields;
  std::string current;
  for (const char c : text) {
    if (c == separator) {
      fields.push_back(current);
      current.clear();
    } else {
      current.push_back(c);
    }
  }
  fields.push_back(current);
  return fields;
}

#endif

} // namespace

#ifdef APPFW_HAS_HTTP

TEST(HttpFile, MultipartMixedFieldsAndFileRoundTrip) {
  TempDir temp;
  const std::string fileContent = std::string("A\0B", 3) + "CD";
  const auto source = temp.path() / "source.bin";
  writeFile(source, fileContent);

  auto server = appfw::createHttpServer();
  server->routeMultipart(
      "POST", "/multipart",
      [](const appfw::HttpRequest& request,
         appfw::IHttpMultipartReader& reader) {
        EXPECT_TRUE(request.body.empty());
        std::vector<std::string> names;
        std::vector<std::string> filenames;
        std::vector<std::string> types;
        std::vector<std::string> bodies;
        std::size_t current = 0;

        appfw::Error error;
        const bool ok = reader.forEachPart(
            [&](const appfw::HttpMultipartPartInfo& info) {
              names.push_back(info.name);
              filenames.push_back(info.filename);
              types.push_back(info.contentType);
              bodies.emplace_back();
              current = bodies.size() - 1;
              return true;
            },
            [&](const char* data, std::size_t size) {
              if (current < bodies.size()) bodies[current].append(data, size);
              return true;
            },
            error);
        if (!ok) return textResponse("error:" + error.message, 500);

        std::string transcript;
        for (std::size_t i = 0; i < names.size(); ++i) {
          transcript += std::to_string(i) + ":" + names[i] + "|" + filenames[i] +
                        "|" + types[i] + "|" + bodies[i] + ";";
        }
        return textResponse(transcript);
      });
  const auto port = startServer(*server);
  auto client = appfw::createHttpClient(clientOptions(port));

  std::vector<appfw::HttpMultipartPart> parts(2);
  parts[0].name = "title";
  parts[0].body = "hello";
  parts[1].name = "upload";
  parts[1].filename = "data.bin";
  parts[1].contentType = "application/octet-stream";
  parts[1].filePath = source.string();

  appfw::HttpRequest request;
  request.method = "POST";
  request.target = "/multipart";
  appfw::Error error;
  ASSERT_TRUE(appfw::setMultipartBody(request, std::move(parts), error))
      << error.message;
  EXPECT_TRUE(request.body.empty());
  EXPECT_TRUE(static_cast<bool>(request.bodySource));
  const auto contentType = request.headers.find("Content-Type");
  ASSERT_NE(contentType, request.headers.end());
  EXPECT_EQ(contentType->second.rfind("multipart/form-data; boundary=", 0), 0);

  auto result = client->request(request);
  ASSERT_TRUE(result) << result.error().message;
  EXPECT_EQ(result.value().status, 200);
  const std::string expected =
      "0:title|||hello;"
      "1:upload|data.bin|application/octet-stream|" +
      fileContent + ";";
  EXPECT_EQ(result.value().body, expected);
  server->stop();
}

TEST(HttpFile, MultipartPartCallbackStopsAndDiscardsRemaining) {
  std::size_t partCalls = 0;
  std::size_t contentCalls = 0;
  auto server = appfw::createHttpServer();
  server->routeMultipart(
      "POST", "/stop",
      [&](const appfw::HttpRequest&, appfw::IHttpMultipartReader& reader) {
        appfw::Error error;
        const bool ok = reader.forEachPart(
            [&](const appfw::HttpMultipartPartInfo&) {
              ++partCalls;
              return false;
            },
            [&](const char*, std::size_t) {
              ++contentCalls;
              return true;
            },
            error);
        if (!ok) return textResponse("error:" + error.message, 500);
        return textResponse("stopped");
      });
  const auto port = startServer(*server);
  auto client = appfw::createHttpClient(clientOptions(port));

  std::vector<appfw::HttpMultipartPart> parts(2);
  parts[0].name = "first";
  parts[0].body = std::string(1024, 'a');
  parts[1].name = "second";
  parts[1].body = std::string(1024, 'b');

  appfw::HttpRequest request;
  request.method = "POST";
  request.target = "/stop";
  appfw::Error error;
  ASSERT_TRUE(appfw::setMultipartBody(request, std::move(parts), error))
      << error.message;

  auto result = client->request(request);
  ASSERT_TRUE(result) << result.error().message;
  EXPECT_EQ(result.value().status, 200);
  EXPECT_EQ(result.value().body, "stopped");
  EXPECT_EQ(partCalls, 1u);
  EXPECT_EQ(contentCalls, 0u);
  server->stop();
}

TEST(HttpFile, MultipartRouteRejectsNonMultipartContentType) {
  bool called = false;
  auto server = appfw::createHttpServer();
  server->routeMultipart(
      "POST", "/multipart-only",
      [&](const appfw::HttpRequest&, appfw::IHttpMultipartReader&) {
        called = true;
        return textResponse("called");
      });
  const auto port = startServer(*server);
  auto client = appfw::createHttpClient(clientOptions(port));

  appfw::HttpRequest request;
  request.method = "POST";
  request.target = "/multipart-only";
  request.headers["Content-Type"] = "text/plain";
  request.body = "plain-body";
  auto result = client->request(request);
  ASSERT_TRUE(result) << result.error().message;
  EXPECT_EQ(result.value().status, 400);
  EXPECT_FALSE(called);
  server->stop();
}

TEST(HttpFile, DownloadReplacesExistingTarget) {
  TempDir temp;
  const auto destination = temp.path() / "target.bin";
  writeFile(destination, "old-content");

  auto server = appfw::createHttpServer();
  server->route("GET", "/ok", [](const appfw::HttpRequest&) {
    return textResponse("new-content");
  });
  const auto port = startServer(*server);
  auto client = appfw::createHttpClient(clientOptions(port));

  appfw::HttpRequest request;
  request.target = "/ok";
  appfw::Error error;
  std::size_t progressBytes = 0;
  ASSERT_TRUE(appfw::downloadToFile(
      *client, request, destination.string(), error, {},
      [&](const char*, std::size_t size) {
        progressBytes += size;
        return true;
      }))
      << error.message;
  EXPECT_EQ(readFile(destination), "new-content");
  EXPECT_EQ(progressBytes, std::string("new-content").size());
  EXPECT_EQ(countFiles(temp.path()), 1u);
  server->stop();
}

TEST(HttpFile, DownloadKeepsExistingTargetOnHttpError) {
  TempDir temp;
  const auto destination = temp.path() / "target.bin";
  writeFile(destination, "old-content");

  auto server = appfw::createHttpServer();
  server->route("GET", "/error", [](const appfw::HttpRequest&) {
    return textResponse("boom", 500);
  });
  const auto port = startServer(*server);
  auto client = appfw::createHttpClient(clientOptions(port));

  appfw::HttpRequest request;
  request.target = "/error";
  appfw::Error error;
  EXPECT_FALSE(appfw::downloadToFile(*client, request, destination.string(),
                                     error));
  EXPECT_FALSE(error.message.empty());
  EXPECT_EQ(readFile(destination), "old-content");
  EXPECT_EQ(countFiles(temp.path()), 1u);
  server->stop();
}

TEST(HttpFile, DownloadKeepsExistingTargetWhenCanceled) {
  TempDir temp;
  const auto destination = temp.path() / "target.bin";
  writeFile(destination, "old-content");

  auto server = appfw::createHttpServer();
  server->route("GET", "/ok", [](const appfw::HttpRequest&) {
    return textResponse("new-content");
  });
  const auto port = startServer(*server);
  auto client = appfw::createHttpClient(clientOptions(port));

  appfw::CancellationTokenSource cancellation;
  cancellation.cancel();
  appfw::HttpRequest request;
  request.target = "/ok";
  appfw::Error error;
  EXPECT_FALSE(appfw::downloadToFile(*client, request, destination.string(),
                                     error, cancellation.token()));
  EXPECT_FALSE(error.message.empty());
  EXPECT_EQ(readFile(destination), "old-content");
  EXPECT_EQ(countFiles(temp.path()), 1u);
  server->stop();
}

TEST(HttpFile, FileResponseWithoutRangeReturnsFullFile) {
  TempDir temp;
  const auto file = temp.path() / "payload.txt";
  const std::string content = "0123456789";
  writeFile(file, content);

  appfw::HttpRequest request;
  appfw::Error error;
  auto response = appfw::makeFileResponse(file.string(), request, error);
  EXPECT_TRUE(error.message.empty());
  EXPECT_EQ(response.status, 200);
  EXPECT_EQ(response.headers.at("Content-Length"), "10");
  EXPECT_EQ(response.headers.at("Content-Type"), "text/plain");
  EXPECT_EQ(response.headers.at("Accept-Ranges"), "bytes");
  EXPECT_EQ(response.headers.count("Content-Range"), 0u);

  appfw::Error sourceError;
  EXPECT_EQ(collectSource(response.bodySource, sourceError), content);
  EXPECT_TRUE(sourceError.message.empty());
}

TEST(HttpFile, FileResponseSupportsSingleRangeForms) {
  TempDir temp;
  const auto file = temp.path() / "payload.txt";
  const std::string content = "0123456789";
  writeFile(file, content);

  struct RangeCase {
    const char* range;
    const char* contentRange;
    const char* body;
  };
  const RangeCase cases[] = {
      {"bytes=0-3", "bytes 0-3/10", "0123"},
      {"bytes=5-", "bytes 5-9/10", "56789"},
      {"bytes=-4", "bytes 6-9/10", "6789"},
  };

  for (const auto& testCase : cases) {
    SCOPED_TRACE(testCase.range);
    appfw::HttpRequest request;
    request.headers["Range"] = testCase.range;
    appfw::Error error;
    auto response = appfw::makeFileResponse(file.string(), request, error);
    EXPECT_TRUE(error.message.empty());
    EXPECT_EQ(response.status, 206);
    EXPECT_EQ(response.headers.at("Content-Range"), testCase.contentRange);
    EXPECT_EQ(response.headers.at("Accept-Ranges"), "bytes");
    appfw::Error sourceError;
    EXPECT_EQ(collectSource(response.bodySource, sourceError), testCase.body);
    EXPECT_TRUE(sourceError.message.empty());
  }
}

TEST(HttpFile, FileResponseRejectsUnsatisfiableRanges) {
  TempDir temp;
  const auto file = temp.path() / "payload.txt";
  writeFile(file, "0123456789");

  for (const char* range : {"bytes=20-30", "bytes=-0"}) {
    SCOPED_TRACE(range);
    appfw::HttpRequest request;
    request.headers["Range"] = range;
    appfw::Error error;
    auto response = appfw::makeFileResponse(file.string(), request, error);
    EXPECT_TRUE(error.message.empty());
    EXPECT_EQ(response.status, 416);
    EXPECT_EQ(response.headers.at("Content-Range"), "bytes */10");
    EXPECT_TRUE(response.body.empty());
    EXPECT_FALSE(static_cast<bool>(response.bodySource));
  }
}

TEST(HttpFile, FileResponseIgnoresInvalidOrMultiRange) {
  TempDir temp;
  const auto file = temp.path() / "payload.txt";
  const std::string content = "0123456789";
  writeFile(file, content);

  for (const char* range : {"bytes=0-1,4-5", "bytes=abc"}) {
    SCOPED_TRACE(range);
    appfw::HttpRequest request;
    request.headers["Range"] = range;
    appfw::Error error;
    auto response = appfw::makeFileResponse(file.string(), request, error);
    EXPECT_TRUE(error.message.empty());
    EXPECT_EQ(response.status, 200);
    EXPECT_EQ(response.headers.at("Content-Length"), "10");
    EXPECT_EQ(response.headers.count("Content-Range"), 0u);
    appfw::Error sourceError;
    EXPECT_EQ(collectSource(response.bodySource, sourceError), content);
  }
}

TEST(HttpFile, LargeMultipartUploadAndFileDownloadStreamInChunks) {
  constexpr std::size_t totalBytes = 33 * 1024 * 1024;
  TempDir temp;
  const auto source = temp.path() / "big-source.bin";
  const auto received = temp.path() / "big-received.bin";
  const auto downloaded = temp.path() / "big-downloaded.bin";
  const auto expectedHash = makePatternFile(source, totalBytes);

  auto server = appfw::createHttpServer();
  server->routeMultipart(
      "POST", "/big-upload",
      [&](const appfw::HttpRequest& request,
          appfw::IHttpMultipartReader& reader) {
        EXPECT_TRUE(request.body.empty());
        std::ofstream output(received, std::ios::binary | std::ios::trunc);
        if (!output) return textResponse("open-failed", 500);

        std::size_t bytes = 0;
        std::size_t maxChunk = 0;
        std::uint64_t hash = fnvOffset;
        appfw::Error error;
        const bool ok = reader.forEachPart(
            [](const appfw::HttpMultipartPartInfo& info) {
              return info.name == "file" && info.filename == "big.bin";
            },
            [&](const char* data, std::size_t size) {
              output.write(data, static_cast<std::streamsize>(size));
              if (!output) return false;
              bytes += size;
              maxChunk = std::max(maxChunk, size);
              hash = fnv1a(data, size, hash);
              return true;
            },
            error);
        output.flush();
        const bool wrote = static_cast<bool>(output);
        output.close();
        if (!ok) return textResponse("read:" + error.message, 500);
        if (!wrote) return textResponse("write-failed", 500);
        return textResponse(std::to_string(bytes) + "|" +
                            std::to_string(hash) + "|" +
                            std::to_string(maxChunk));
      });
  const auto port = startServer(*server, 64 * 1024 * 1024);
  auto client = appfw::createHttpClient(clientOptions(port));

  std::vector<appfw::HttpMultipartPart> parts(1);
  parts[0].name = "file";
  parts[0].filename = "big.bin";
  parts[0].contentType = "application/octet-stream";
  parts[0].filePath = source.string();

  appfw::HttpRequest upload;
  upload.method = "POST";
  upload.target = "/big-upload";
  appfw::Error error;
  ASSERT_TRUE(appfw::setMultipartBody(upload, std::move(parts), error))
      << error.message;
  auto result = client->request(upload);
  ASSERT_TRUE(result) << result.error().message;
  ASSERT_EQ(result.value().status, 200) << result.value().body;
  const auto fields = split(result.value().body, '|');
  ASSERT_EQ(fields.size(), 3u);
  EXPECT_EQ(fields[0], std::to_string(totalBytes));
  EXPECT_EQ(std::stoull(fields[1]), expectedHash);
  EXPECT_LE(std::stoull(fields[2]), static_cast<unsigned long long>(chunkBytes));
  EXPECT_EQ(std::filesystem::file_size(received), totalBytes);
  EXPECT_EQ(hashFile(received), expectedHash);

  server->stop();

  auto downloadServer = appfw::createHttpServer();
  downloadServer->route("GET", "/big-file",
                        [&](const appfw::HttpRequest& request) {
                          appfw::Error fileError;
                          auto response = appfw::makeFileResponse(
                              received.string(), request, fileError);
                          if (!fileError.message.empty()) {
                            return textResponse(fileError.message, 500);
                          }
                          return response;
                        });
  const auto downloadPort = startServer(*downloadServer, 64 * 1024 * 1024);
  auto downloadClient =
      appfw::createHttpClient(clientOptions(downloadPort));

  appfw::HttpRequest request;
  request.target = "/big-file";
  appfw::Error downloadError;
  ASSERT_TRUE(appfw::downloadToFile(*downloadClient, request,
                                    downloaded.string(), downloadError))
      << downloadError.message;
  EXPECT_EQ(std::filesystem::file_size(downloaded), totalBytes);
  EXPECT_EQ(hashFile(downloaded), expectedHash);
  downloadServer->stop();
}

TEST(HttpFile, FileResponseReturns404ForMissingFile) {
  TempDir temp;
  appfw::HttpRequest request;
  appfw::Error error;
  auto response =
      appfw::makeFileResponse((temp.path() / "missing.bin").string(), request,
                              error);
  EXPECT_EQ(response.status, 404);
  EXPECT_FALSE(error.message.empty());
}

#else

TEST(HttpFile, DisabledApisReturnErrorsAndNoOp) {
  appfw::HttpRequest request;
  appfw::Error error;
  EXPECT_FALSE(appfw::setMultipartBody(request, {}, error));
  EXPECT_FALSE(error.message.empty());

  auto client = appfw::createHttpClient();
  EXPECT_FALSE(appfw::downloadToFile(*client, request, "disabled.bin", error));
  EXPECT_FALSE(error.message.empty());

  auto response = appfw::makeFileResponse("disabled.bin", request, error);
  EXPECT_EQ(response.status, 501);
  EXPECT_FALSE(error.message.empty());

  auto server = appfw::createHttpServer();
  EXPECT_NO_THROW(server->routeMultipart(
      "POST", "/disabled",
      [](const appfw::HttpRequest&, appfw::IHttpMultipartReader&) {
        return appfw::HttpResponse{};
      }));
}

#endif

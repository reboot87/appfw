#include <foundation/http_file.h>

#include <foundation/id.h>

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <limits>
#include <memory>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

#ifdef APPFW_HAS_HTTP

namespace appfw {
namespace {

constexpr std::size_t httpFileChunkBytes = 64 * 1024;

bool equalsIgnoringCase(const std::string& left, const std::string& right) {
  if (left.size() != right.size()) return false;
  for (std::size_t i = 0; i < left.size(); ++i) {
    const auto l = static_cast<unsigned char>(left[i]);
    const auto r = static_cast<unsigned char>(right[i]);
    if (std::tolower(l) != std::tolower(r)) return false;
  }
  return true;
}

const std::string* findHeader(const HttpHeaders& headers,
                              const std::string& name) {
  for (const auto& header : headers) {
    if (equalsIgnoringCase(header.first, name)) return &header.second;
  }
  return nullptr;
}

void setHeader(HttpHeaders& headers, const std::string& name,
               std::string value) {
  for (auto it = headers.begin(); it != headers.end();) {
    if (equalsIgnoringCase(it->first, name)) {
      it = headers.erase(it);
    } else {
      ++it;
    }
  }
  headers[name] = std::move(value);
}

void eraseHeader(HttpHeaders& headers, const std::string& name) {
  for (auto it = headers.begin(); it != headers.end();) {
    if (equalsIgnoringCase(it->first, name)) {
      it = headers.erase(it);
    } else {
      ++it;
    }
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

std::string withoutLineBreaks(const std::string& value) {
  std::string result;
  result.reserve(value.size());
  for (const char c : value) {
    if (c == '\r' || c == '\n') continue;
    result.push_back(c);
  }
  return result;
}

std::string quoteValue(const std::string& value) {
  std::string result;
  result.reserve(value.size());
  for (const char c : withoutLineBreaks(value)) {
    if (c == '"' || c == '\\') result.push_back('\\');
    result.push_back(c);
  }
  return result;
}

std::string makeBoundary() {
  return "----appfw-" + newUuid();
}

std::string partHeader(const HttpMultipartPart& part,
                       const std::string& boundary) {
  std::string header;
  header += "--" + boundary + "\r\n";
  header += "Content-Disposition: form-data; name=\"" + quoteValue(part.name) +
            "\"";
  if (!part.filename.empty()) {
    header += "; filename=\"" + quoteValue(part.filename) + "\"";
  }
  header += "\r\n";
  if (!part.contentType.empty()) {
    header += "Content-Type: " + withoutLineBreaks(part.contentType) + "\r\n";
  }
  for (const auto& extra : part.headers) {
    if (equalsIgnoringCase(extra.first, "Content-Disposition") ||
        equalsIgnoringCase(extra.first, "Content-Type") ||
        equalsIgnoringCase(extra.first, "Content-Length")) {
      continue;
    }
    header += withoutLineBreaks(extra.first) + ": " +
              withoutLineBreaks(extra.second) + "\r\n";
  }
  header += "\r\n";
  return header;
}

bool makePathSource(const std::string& path, HttpChunkSource& source) {
  auto stream = std::make_shared<std::ifstream>(path, std::ios::binary);
  if (!*stream) return false;
  source = [stream](std::size_t maxBytes) -> Result<std::string> {
    if (maxBytes == 0) {
      return Error{"HTTP multipart file chunk size must be positive"};
    }
    const auto want = std::min(maxBytes, httpFileChunkBytes);
    std::string buffer(want, '\0');
    stream->read(&buffer[0], static_cast<std::streamsize>(want));
    const auto read = stream->gcount();
    if (read <= 0) {
      if (stream->bad()) {
        return Error{"HTTP multipart file read failed"};
      }
      return std::string{};
    }
    buffer.resize(static_cast<std::size_t>(read));
    return buffer;
  };
  return true;
}

struct MultipartSegment {
  bool streaming = false;
  std::string literal;
  HttpChunkSource source;
};

struct MultipartStreamState {
  std::vector<MultipartSegment> segments;
  std::size_t index = 0;
  std::string pending;
  std::size_t pendingOffset = 0;
};

HttpChunkSource makeMultipartSource(
    std::shared_ptr<MultipartStreamState> state) {
  return [state](std::size_t maxBytes) -> Result<std::string> {
    if (maxBytes == 0) {
      return Error{"HTTP multipart chunk size must be positive"};
    }
    const auto limit = std::min(maxBytes, httpFileChunkBytes);
    while (true) {
      if (state->pendingOffset < state->pending.size()) {
        const auto available = state->pending.size() - state->pendingOffset;
        const auto take = std::min(available, limit);
        std::string chunk = state->pending.substr(state->pendingOffset, take);
        state->pendingOffset += take;
        if (state->pendingOffset >= state->pending.size()) {
          state->pending.clear();
          state->pendingOffset = 0;
        }
        return chunk;
      }
      if (state->index >= state->segments.size()) return std::string{};
      auto& segment = state->segments[state->index];
      if (!segment.streaming) {
        state->pending = std::move(segment.literal);
        segment.literal.clear();
        ++state->index;
        continue;
      }
      auto chunk = segment.source(limit);
      if (!chunk) return chunk;
      if (chunk.value().size() > limit) {
        return Error{"HTTP multipart source chunk exceeds maxBytes"};
      }
      if (chunk.value().empty()) {
        ++state->index;
        continue;
      }
      return chunk.value();
    }
  };
}

std::string inferContentType(const std::string& path) {
  std::string extension = std::filesystem::path(path).extension().string();
  std::transform(extension.begin(), extension.end(), extension.begin(),
                 [](unsigned char c) {
                   return static_cast<char>(std::tolower(c));
                 });
  if (extension == ".html" || extension == ".htm") return "text/html";
  if (extension == ".css") return "text/css";
  if (extension == ".js" || extension == ".mjs") return "text/javascript";
  if (extension == ".json") return "application/json";
  if (extension == ".txt" || extension == ".log") return "text/plain";
  if (extension == ".xml") return "application/xml";
  if (extension == ".csv") return "text/csv";
  if (extension == ".svg") return "image/svg+xml";
  if (extension == ".png") return "image/png";
  if (extension == ".jpg" || extension == ".jpeg") return "image/jpeg";
  if (extension == ".gif") return "image/gif";
  if (extension == ".webp") return "image/webp";
  if (extension == ".ico") return "image/x-icon";
  if (extension == ".pdf") return "application/pdf";
  if (extension == ".zip") return "application/zip";
  if (extension == ".gz") return "application/gzip";
  if (extension == ".tar") return "application/x-tar";
  if (extension == ".wasm") return "application/wasm";
  if (extension == ".mp3") return "audio/mpeg";
  if (extension == ".mp4") return "video/mp4";
  if (extension == ".wav") return "audio/wav";
  return "application/octet-stream";
}

bool isAllDigits(const std::string& value) {
  if (value.empty()) return false;
  for (const char c : value) {
    if (std::isdigit(static_cast<unsigned char>(c)) == 0) return false;
  }
  return true;
}

bool parseUnsigned(const std::string& value, std::uintmax_t& result) {
  if (!isAllDigits(value)) return false;
  const auto maximum = std::numeric_limits<std::uintmax_t>::max();
  std::uintmax_t parsed = 0;
  for (const char c : value) {
    const auto digit = static_cast<std::uintmax_t>(c - '0');
    if (parsed > (maximum - digit) / 10) return false;
    parsed = parsed * 10 + digit;
  }
  result = parsed;
  return true;
}

enum class RangeResult { Invalid, Unsatisfiable, Valid };

RangeResult parseSingleRange(const std::string& value, std::uintmax_t size,
                             std::uintmax_t& first, std::uintmax_t& last) {
  const std::string text = trimCopy(value);
  const std::string prefix = "bytes=";
  if (text.size() <= prefix.size()) return RangeResult::Invalid;
  for (std::size_t i = 0; i < prefix.size(); ++i) {
    const auto actual = static_cast<unsigned char>(text[i]);
    if (std::tolower(actual) != static_cast<unsigned char>(prefix[i])) {
      return RangeResult::Invalid;
    }
  }
  const std::string spec = trimCopy(text.substr(prefix.size()));
  if (spec.find(',') != std::string::npos) return RangeResult::Invalid;
  const auto dash = spec.find('-');
  if (dash == std::string::npos) return RangeResult::Invalid;
  if (spec.find('-', dash + 1) != std::string::npos) {
    return RangeResult::Invalid;
  }

  const std::string firstPart = trimCopy(spec.substr(0, dash));
  const std::string lastPart = trimCopy(spec.substr(dash + 1));

  if (firstPart.empty()) {
    std::uintmax_t suffix = 0;
    if (!parseUnsigned(lastPart, suffix)) return RangeResult::Invalid;
    if (suffix == 0 || size == 0) return RangeResult::Unsatisfiable;
    first = suffix >= size ? 0 : size - suffix;
    last = size - 1;
    return RangeResult::Valid;
  }

  std::uintmax_t start = 0;
  if (!parseUnsigned(firstPart, start)) return RangeResult::Invalid;
  if (lastPart.empty()) {
    if (size == 0 || start >= size) return RangeResult::Unsatisfiable;
    first = start;
    last = size - 1;
    return RangeResult::Valid;
  }

  std::uintmax_t end = 0;
  if (!parseUnsigned(lastPart, end)) return RangeResult::Invalid;
  if (start > end || size == 0 || start >= size) {
    return RangeResult::Unsatisfiable;
  }
  first = start;
  last = end >= size ? size - 1 : end;
  return RangeResult::Valid;
}

bool makeFileSource(const std::string& path, std::uintmax_t offset,
                    std::uintmax_t length, HttpChunkSource& source) {
  auto stream = std::make_shared<std::ifstream>(
      std::filesystem::path(path), std::ios::binary);
  if (!*stream) return false;
  if (offset > 0) {
    stream->seekg(static_cast<std::streamoff>(offset), std::ios::beg);
    if (!*stream) return false;
  }
  auto remaining = std::make_shared<std::uintmax_t>(length);
  source = [stream, remaining](std::size_t maxBytes) -> Result<std::string> {
    if (maxBytes == 0) {
      return Error{"HTTP file chunk size must be positive"};
    }
    if (*remaining == 0) return std::string{};
    const auto want = static_cast<std::size_t>(
        std::min<std::uintmax_t>(*remaining, maxBytes));
    std::string buffer(want, '\0');
    stream->read(&buffer[0], static_cast<std::streamsize>(want));
    const auto read = stream->gcount();
    if (read <= 0) {
      if (stream->bad()) return Error{"HTTP file read failed"};
      *remaining = 0;
      return std::string{};
    }
    *remaining -= static_cast<std::uintmax_t>(read);
    buffer.resize(static_cast<std::size_t>(read));
    return buffer;
  };
  return true;
}

void removeQuietly(const std::filesystem::path& path) {
  std::error_code ignored;
  std::filesystem::remove(path, ignored);
}

} // namespace

bool setMultipartBody(HttpRequest& request,
                      std::vector<HttpMultipartPart> parts, Error& error) {
  if (parts.empty()) {
    error = Error{"HTTP multipart parts are empty"};
    return false;
  }

  const std::string boundary = makeBoundary();
  auto state = std::make_shared<MultipartStreamState>();
  state->segments.reserve(parts.size() * 3 + 1);

  for (const auto& part : parts) {
    if (part.name.empty()) {
      error = Error{"HTTP multipart part name is empty"};
      return false;
    }
    const std::size_t configured =
        static_cast<std::size_t>(!part.body.empty()) +
        static_cast<std::size_t>(!part.filePath.empty()) +
        static_cast<std::size_t>(static_cast<bool>(part.bodySource));
    if (configured > 1) {
      error = Error{
          "HTTP multipart part body, filePath and bodySource are mutually "
          "exclusive"};
      return false;
    }

    MultipartSegment headerSegment;
    headerSegment.literal = partHeader(part, boundary);
    state->segments.push_back(std::move(headerSegment));

    if (!part.filePath.empty()) {
      MultipartSegment streamSegment;
      if (!makePathSource(part.filePath, streamSegment.source)) {
        error = Error{"failed to open HTTP multipart file: " + part.filePath};
        return false;
      }
      streamSegment.streaming = true;
      state->segments.push_back(std::move(streamSegment));
    } else if (part.bodySource) {
      MultipartSegment streamSegment;
      streamSegment.streaming = true;
      streamSegment.source = part.bodySource;
      state->segments.push_back(std::move(streamSegment));
    } else {
      MultipartSegment bodySegment;
      bodySegment.literal = part.body;
      state->segments.push_back(std::move(bodySegment));
    }

    MultipartSegment separator;
    separator.literal = "\r\n";
    state->segments.push_back(std::move(separator));
  }

  MultipartSegment closing;
  closing.literal = "--" + boundary + "--\r\n";
  state->segments.push_back(std::move(closing));

  request.body.clear();
  eraseHeader(request.headers, "Content-Length");
  eraseHeader(request.headers, "Transfer-Encoding");
  setHeader(request.headers, "Content-Type",
            "multipart/form-data; boundary=" + boundary);
  request.bodySource = makeMultipartSource(std::move(state));
  return true;
}

bool downloadToFile(IHttpClient& client, const HttpRequest& request,
                    const std::string& targetPath, Error& error,
                    CancellationToken cancellationToken,
                    HttpChunkReceiver onProgress) {
  const std::filesystem::path target(targetPath);
  if (target.filename().empty()) {
    error = Error{"HTTP download destination file name is empty"};
    return false;
  }
  if (cancellationToken.isCanceled()) {
    error = Error{"HTTP download canceled"};
    return false;
  }

  std::filesystem::path directory = target.parent_path();
  if (directory.empty()) directory = ".";
  std::error_code directoryError;
  if (!std::filesystem::is_directory(directory, directoryError) ||
      directoryError) {
    error = Error{"HTTP download destination directory does not exist"};
    return false;
  }

  const std::filesystem::path temporary =
      directory / (target.filename().string() + ".appfw-" + newUuid() +
                   ".part");

  std::ofstream output(temporary, std::ios::binary | std::ios::trunc);
  if (!output) {
    error = Error{"failed to create HTTP download temporary file"};
    return false;
  }

  bool writeFailed = false;
  bool progressStopped = false;
  auto result = client.request(
      request,
      [&](const char* data, std::size_t size) {
        output.write(data, static_cast<std::streamsize>(size));
        if (!output) {
          writeFailed = true;
          return false;
        }
        if (onProgress) {
          if (!onProgress(data, size)) {
            progressStopped = true;
            return false;
          }
        }
        return true;
      },
      cancellationToken);

  if (writeFailed) {
    output.close();
    removeQuietly(temporary);
    error = Error{"failed to write HTTP download temporary file"};
    return false;
  }
  if (progressStopped) {
    output.close();
    removeQuietly(temporary);
    error = Error{"HTTP download progress receiver stopped"};
    return false;
  }
  if (!result) {
    output.close();
    removeQuietly(temporary);
    error = result.error();
    return false;
  }
  if (result.value().status < 200 || result.value().status >= 300) {
    output.close();
    removeQuietly(temporary);
    error = Error{"HTTP download failed with status " +
                  std::to_string(result.value().status)};
    return false;
  }

  output.flush();
  const bool flushed = static_cast<bool>(output);
  output.close();
  if (!flushed) {
    removeQuietly(temporary);
    error = Error{"failed to flush HTTP download temporary file"};
    return false;
  }

  std::error_code renameError;
  std::filesystem::rename(temporary, target, renameError);
  if (renameError) {
    removeQuietly(temporary);
    error = Error{"failed to replace HTTP download destination: " +
                  renameError.message()};
    return false;
  }
  return true;
}

HttpResponse makeFileResponse(const std::string& path,
                              const HttpRequest& request, Error& error) {
  error = Error{};

  const std::filesystem::path file(path);
  std::error_code fileError;
  if (!std::filesystem::exists(file, fileError) || fileError ||
      !std::filesystem::is_regular_file(file, fileError) || fileError) {
    error = Error{"HTTP file does not exist: " + path};
    HttpResponse response;
    response.status = 404;
    response.headers["Content-Type"] = "text/plain";
    response.body = "Not Found";
    return response;
  }

  const std::uintmax_t size = std::filesystem::file_size(file, fileError);
  if (fileError) {
    error = Error{"failed to read HTTP file size: " + path};
    HttpResponse response;
    response.status = 404;
    response.headers["Content-Type"] = "text/plain";
    response.body = "Not Found";
    return response;
  }

  const std::string resolvedType = inferContentType(path);

  std::uintmax_t first = 0;
  std::uintmax_t last = 0;
  RangeResult range = RangeResult::Invalid;
  const std::string* rangeHeader = findHeader(request.headers, "Range");
  if (rangeHeader != nullptr) {
    range = parseSingleRange(*rangeHeader, size, first, last);
  }

  if (range == RangeResult::Unsatisfiable) {
    HttpResponse response;
    response.status = 416;
    response.headers["Content-Type"] = resolvedType;
    response.headers["Content-Length"] = "0";
    response.headers["Content-Range"] = "bytes */" + std::to_string(size);
    response.headers["Accept-Ranges"] = "bytes";
    return response;
  }

  const bool partial = range == RangeResult::Valid;
  const std::uintmax_t offset = partial ? first : 0;
  const std::uintmax_t length = partial ? last - first + 1 : size;

  HttpResponse response;
  response.status = partial ? 206 : 200;
  response.headers["Content-Type"] = resolvedType;
  response.headers["Content-Length"] = std::to_string(length);
  response.headers["Accept-Ranges"] = "bytes";
  if (partial) {
    response.headers["Content-Range"] = "bytes " + std::to_string(first) +
                                        "-" + std::to_string(last) + "/" +
                                        std::to_string(size);
  }

  if (length == 0) return response;

  HttpChunkSource source;
  if (!makeFileSource(path, offset, length, source)) {
    error = Error{"failed to open HTTP file: " + path};
    response.status = 404;
    response.headers["Content-Type"] = "text/plain";
    response.headers.erase("Content-Length");
    response.headers.erase("Content-Range");
    response.headers.erase("Accept-Ranges");
    response.body = "Not Found";
    return response;
  }
  response.bodySource = std::move(source);
  return response;
}

} // namespace appfw

#else

namespace appfw {

bool setMultipartBody(HttpRequest&, std::vector<HttpMultipartPart>, Error& error) {
  error = Error{"HTTP support is disabled"};
  return false;
}

bool downloadToFile(IHttpClient&, const HttpRequest&, const std::string&,
                    Error& error, CancellationToken, HttpChunkReceiver) {
  error = Error{"HTTP support is disabled"};
  return false;
}

HttpResponse makeFileResponse(const std::string&, const HttpRequest&,
                              Error& error) {
  error = Error{"HTTP support is disabled"};
  HttpResponse response;
  response.status = 501;
  response.headers["Content-Type"] = "text/plain";
  response.body = "HTTP support is disabled";
  return response;
}

} // namespace appfw

#endif

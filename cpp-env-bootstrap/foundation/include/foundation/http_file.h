#pragma once

#include <foundation/http.h>

#include <string>
#include <vector>

namespace appfw {

// 客户端 multipart 部件：body / filePath / bodySource 三者互斥，
// 空 filename 表示普通字段。
struct HttpMultipartPart {
  std::string name;
  std::string filename;
  std::string contentType;
  HttpHeaders headers;
  std::string body;
  std::string filePath;
  HttpChunkSource bodySource;
};

// 组装 multipart 请求：生成随机 boundary，设置 Content-Type 与 chunked
// bodySource；filePath 从磁盘分块读取，bodySource 每次最多返回 64KiB，
// 任何配置冲突返回 false 并写 error。
APPFW_API bool setMultipartBody(HttpRequest& request,
                                std::vector<HttpMultipartPart> parts,
                                Error& error);

// 流式下载：响应 2xx 时写入目标同目录临时文件，成功后原子替换目标；
// 非 2xx、取消、receiver 停止、写入失败都会清理临时文件且不破坏已有目标。
APPFW_API bool downloadToFile(IHttpClient& client, const HttpRequest& request,
                              const std::string& targetPath, Error& error,
                              CancellationToken cancellationToken = {},
                              HttpChunkReceiver onProgress = {});

// 生成文件响应：Content-Length、Content-Type（按扩展名）、Accept-Ranges:
// bytes，支持单区间 Range：有效返回 206 + Content-Range，不可满足返回 416 +
// Content-Range: bytes */size，Range 语法非法或多区间按完整文件 200 处理。
// 文件不存在/不可读：error 有值且返回 404 响应。
APPFW_API HttpResponse makeFileResponse(const std::string& path,
                                        const HttpRequest& request,
                                        Error& error);

} // namespace appfw

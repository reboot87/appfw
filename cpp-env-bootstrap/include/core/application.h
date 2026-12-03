#pragma once
#include <core/core_api.h>
#include <foundation/config.h>
#include <foundation/log.h>

namespace appfw {

// 应用入口：依赖由 Composition Root 显式注入。argc/argv 用于 CLI 子命令分发。
CORE_API int runApplication(int argc, char** argv, appfw::ILogger& logger, appfw::IConfig& config);

} // namespace appfw

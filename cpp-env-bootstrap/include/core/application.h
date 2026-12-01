#pragma once
#include <core/core_api.h>
#include <foundation/config.h>
#include <foundation/log.h>

namespace core {

// 应用入口：依赖由 Composition Root 显式注入。
CORE_API int runApplication(foundation::ILogger& logger, foundation::IConfig& config);

} // namespace core

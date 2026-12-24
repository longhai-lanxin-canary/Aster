#pragma once

#include <aster/base/export.hpp>

#include <string_view>

namespace aster::base {

enum class LogLevel : unsigned char { Debug, Info, Warning, Error };

using LogSink = void (*)(LogLevel level, std::string_view message, void* user_data);

/// 无网络、无全局锁的轻量日志接口；宿主应用可注入自己的 Sink
ASTER_API void set_log_sink(LogSink sink, void* user_data = nullptr) noexcept;
ASTER_API void log(LogLevel level, std::string_view message) noexcept;

} // namespace aster::base

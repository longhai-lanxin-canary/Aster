#include <aster/base/logging.hpp>

#include <cstdio>

namespace aster::base {
namespace {

LogSink g_sink = nullptr;
void* g_user_data = nullptr;

constexpr std::string_view level_name(LogLevel level) noexcept {
    switch (level) {
        case LogLevel::Debug:   return "DEBUG";
        case LogLevel::Info:    return "INFO";
        case LogLevel::Warning: return "WARN";
        case LogLevel::Error:   return "ERROR";
    }
    return "?";
}

} // namespace

void set_log_sink(LogSink sink, void* user_data) noexcept {
    g_sink = sink;
    g_user_data = user_data;
}

void log(LogLevel level, std::string_view message) noexcept {
    if (g_sink != nullptr) {
        g_sink(level, message, g_user_data);
        return;
    }
    std::fprintf(stderr, "[aster][%.*s] %.*s\n",
                 static_cast<int>(level_name(level).size()), level_name(level).data(),
                 static_cast<int>(message.size()), message.data());
}

} // namespace aster::base

#pragma once

#if defined(_WIN32) && defined(ASTER_BUILD_SHARED)
#  if defined(ASTER_EXPORTS)
#    define ASTER_API __declspec(dllexport)
#  else
#    define ASTER_API __declspec(dllimport)
#  endif
#elif defined(__GNUC__) && defined(ASTER_BUILD_SHARED)
#  define ASTER_API __attribute__((visibility("default")))
#else
#  define ASTER_API
#endif

#define ASTER_NODISCARD [[nodiscard]]

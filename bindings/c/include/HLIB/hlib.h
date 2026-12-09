/* HLIB core C ABI. Opaque handles, fixed-width error codes, no STL or exceptions. Usable from C11 and C++. */
#ifndef HLIB_HLIB_H
#define HLIB_HLIB_H

#include <stdint.h>
#include "HLIB/version.h"

#if defined(HLIB_STATIC)
#  define HLIB_API
#  if defined(_WIN32)
#    define HLIB_CALL __cdecl
#  else
#    define HLIB_CALL
#  endif
#elif defined(_WIN32)
#  if defined(HLIB_CORE_BUILD)
#    define HLIB_API __declspec(dllexport)
#  else
#    define HLIB_API __declspec(dllimport)
#  endif
#  define HLIB_CALL __cdecl
#else
#  define HLIB_API __attribute__((visibility("default")))
#  define HLIB_CALL
#endif

#ifdef __cplusplus
extern "C" {
#define HLIB_NOEXCEPT noexcept
#else
#define HLIB_NOEXCEPT
#endif

/* Fixed-width status code (enum size is compiler-dependent). */
typedef int32_t hlib_status;
#define HLIB_OK 0
#define HLIB_ERROR_INVALID_ARGUMENT 1
#define HLIB_ERROR_OUT_OF_MEMORY 2
#define HLIB_ERROR_ABI_MISMATCH 3
#define HLIB_ERROR_UNSUPPORTED 4
#define HLIB_ERROR_BACKEND 5
#define HLIB_ERROR_NOT_READY 6

/* Runtime ABI version encoded as (major << 16) | minor, matching HLIB_ABI_VERSION. */
HLIB_API uint32_t HLIB_CALL hlib_abi_version(void) HLIB_NOEXCEPT;

/* Static strings; never free them. */
HLIB_API const char* HLIB_CALL hlib_version_string(void) HLIB_NOEXCEPT;
HLIB_API const char* HLIB_CALL hlib_status_string(hlib_status status) HLIB_NOEXCEPT;

#ifdef __cplusplus
}
#endif
#endif

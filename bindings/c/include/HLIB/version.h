/* HLIB version and C ABI version constants. Usable from C11 and C++. */
#ifndef HLIB_VERSION_H
#define HLIB_VERSION_H

#define HLIB_VERSION_MAJOR 0u
#define HLIB_VERSION_MINOR 1u
#define HLIB_VERSION_PATCH 0u
#define HLIB_VERSION_STRING "0.1.0"

#define HLIB_ABI_VERSION_MAJOR 0u
#define HLIB_ABI_VERSION_MINOR 1u
#define HLIB_ABI_VERSION ((HLIB_ABI_VERSION_MAJOR << 16) | HLIB_ABI_VERSION_MINOR)

#endif

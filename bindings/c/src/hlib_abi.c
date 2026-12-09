#include "HLIB/hlib.h"

uint32_t HLIB_CALL hlib_abi_version(void)
{
    return HLIB_ABI_VERSION;
}

const char* HLIB_CALL hlib_version_string(void)
{
    return HLIB_VERSION_STRING;
}

const char* HLIB_CALL hlib_status_string(hlib_status status)
{
    switch (status)
    {
        case HLIB_OK: return "OK";
        case HLIB_ERROR_INVALID_ARGUMENT: return "INVALID_ARGUMENT";
        case HLIB_ERROR_OUT_OF_MEMORY: return "OUT_OF_MEMORY";
        case HLIB_ERROR_ABI_MISMATCH: return "ABI_MISMATCH";
        case HLIB_ERROR_UNSUPPORTED: return "UNSUPPORTED";
        case HLIB_ERROR_BACKEND: return "BACKEND";
        case HLIB_ERROR_NOT_READY: return "NOT_READY";
        default: return "UNKNOWN";
    }
}

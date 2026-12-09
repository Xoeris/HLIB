#include <stdio.h>
#include <string.h>
#include "HLIB/hlib.h"

int main(void)
{
    const uint32_t runtime_abi = hlib_abi_version();
    if (runtime_abi != HLIB_ABI_VERSION)
    {
        fprintf(stderr, "ABI mismatch: expected 0x%08x, got 0x%08x\n",
                (unsigned)HLIB_ABI_VERSION, (unsigned)runtime_abi);
        return 1;
    }

    const char* version = hlib_version_string();
    if (!version || strcmp(version, HLIB_VERSION_STRING) != 0)
    {
        fprintf(stderr, "Version string mismatch: got '%s'\n", version ? version : "(null)");
        return 1;
    }

    if (strcmp(hlib_status_string(HLIB_OK), "OK") != 0 ||
        strcmp(hlib_status_string(HLIB_ERROR_ABI_MISMATCH), "ABI_MISMATCH") != 0 ||
        strcmp(hlib_status_string(9999), "UNKNOWN") != 0)
    {
        fprintf(stderr, "Status string check failed\n");
        return 1;
    }

    printf("HLIB C ABI OK: version=%s abi=0x%08x\n", version, (unsigned)runtime_abi);
    return 0;
}

/* Public identity and lifecycle helpers. */
#include "jxl_internal.h"

#include <stdlib.h>
#include <string.h>

uint32_t qwjxl_abi_version(void)
{
    return QWJXL_ABI_VERSION;
}

const char *qwjxl_version_string(void)
{
#ifndef QUIREWISE_JXL_BUILD_VERSION
    return QUIREWISE_JXL_VERSION_STRING;
#else
    return QUIREWISE_JXL_BUILD_VERSION;
#endif
}

const char *qwjxl_status_string(QwJxlStatus status)
{
    switch (status) {
    case QWJXL_OK: return "ok";
    case QWJXL_ERR_INVALID_ARGUMENT: return "invalid argument";
    case QWJXL_ERR_OUT_OF_MEMORY: return "out of memory";
    case QWJXL_ERR_BUFFER_TOO_SMALL: return "buffer too small";
    case QWJXL_ERR_MALFORMED: return "malformed or truncated input";
    case QWJXL_ERR_UNSUPPORTED: return "unsupported JPEG XL feature";
    case QWJXL_ERR_RESOURCE_LIMIT: return "resource limit exceeded";
    case QWJXL_ERR_INTERNAL: return "internal error";
    default: return "unknown status";
    }
}

void qwjxl_image_free(QwJxlImage *image)
{
    if (!image) return;
    free(image->data);
    memset(image, 0, sizeof(*image));
}

void qwjxl_free(void *pointer)
{
    free(pointer);
}

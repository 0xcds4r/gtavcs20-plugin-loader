#include <windows.h>
#include "../include/vcsplugin.h"

static const VCSPLUGIN_Context *g_ctx;

__declspec(dllexport) int VCSPLUGIN_Init(const VCSPLUGIN_Context *ctx)
{
    if (!ctx || ctx->api_version < 3) return 0;
    g_ctx = ctx;
    /* Use g_ctx->base + 0x... to call/write game memory. */
    return 1;
}

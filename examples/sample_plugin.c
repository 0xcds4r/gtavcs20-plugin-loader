#include <windows.h>
#include "../include/vcsplugin.h"

static const VCSPLUGIN_Context *g_ctx;

__declspec(dllexport) void VCSPLUGIN_Init(const VCSPLUGIN_Context *ctx)
{
    g_ctx = ctx;
    /* Use g_ctx->base + 0x... to call/write game memory. */
}

#pragma once
#include "awx_common.h"

AWX_API void AWX_CALL AwxApplyGlassToWindow(HWND hwnd, int mode, uint32_t tintRgba);
AWX_API void AWX_CALL AwxApplyWindowMods(HWND hwnd, const AwxConfig* cfg);
AWX_API int  AWX_CALL AwxStartGlassEngine(void);
AWX_API void AWX_CALL AwxStopGlassEngine(void);
AWX_API void AWX_CALL AwxRefreshGlassEngine(void);

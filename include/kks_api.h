#pragma once
#include "awx_common.h"

AWX_API int  AWX_CALL AwxStartIsland(void);
AWX_API void AWX_CALL AwxStopIsland(void);
AWX_API void AWX_CALL AwxRefreshIsland(void);
AWX_API void AWX_CALL AwxSetIslandText(const wchar_t* title, const wchar_t* subtitle);

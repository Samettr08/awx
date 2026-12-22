#pragma once
#include "awx_common.h"

AWX_API int  AWX_CALL AwxLoadConfig(AwxConfig* outCfg);
AWX_API int  AWX_CALL AwxSaveConfig(const AwxConfig* inCfg);
AWX_API void AWX_CALL AwxLog(const wchar_t* tag, const wchar_t* msg);
AWX_API void AWX_CALL AwxSignalShutdown(void);
AWX_API int  AWX_CALL AwxIsShutdownRequested(void);
AWX_API void AWX_CALL AwxSignalRefresh(void);
AWX_API int  AWX_CALL AwxConsumeRefresh(void);
AWX_API void AWX_CALL AwxGetModuleBaseDir(wchar_t* outBuf, uint32_t maxChars);

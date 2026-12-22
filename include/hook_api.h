#pragma once
#include "awx_common.h"

enum AwxHookStatus : int {
    AWX_HOOK_OK             = 0,
    AWX_HOOK_ERR_NO_TARGET  = 1,
    AWX_HOOK_ERR_OPEN_PROC  = 2,
    AWX_HOOK_ERR_ALLOC      = 3,
    AWX_HOOK_ERR_WRITE      = 4,
    AWX_HOOK_ERR_THREAD     = 5,
    AWX_HOOK_ALREADY_LOADED = 6
};

AWX_API int  AWX_CALL AwxInjectProcess(uint32_t pid, const wchar_t* dllPath);
AWX_API int  AWX_CALL AwxInjectExplorer(const wchar_t* baseDir);
AWX_API int  AWX_CALL AwxIsExplorerInjected(void);
AWX_API void AWX_CALL AwxEjectAll(void);

#pragma once

#include <windows.h>
#include "CinTableStorage.h"

namespace KeyKeyTSF
{
    bool SupportsLocalCinUpdate(InputMethod method);
    HRESULT GetLocalCinUpdateAvailability(InputMethod method);
    HRESULT UpdateLocalCin(InputMethod method, const wchar_t* sourcePath,
        CinTableImportError* importError);

#if defined(KEYKEY_CIN_LOCAL_UPDATE_TEST)
    void SetLocalCinUpdateTestSettings(const std::wstring& key);
    void SetLocalCinUpdateTestBeforePublish(void (*callback)());
    void SetLocalCinUpdateTestBeforeCommit(void (*callback)());
#endif
}

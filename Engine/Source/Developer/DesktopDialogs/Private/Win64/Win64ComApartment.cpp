#include "Win64ComApartment.h"

#include "../DesktopDialogsLog.h"
#include "Win64FileDialogShared.h"

#include <Core/Diagnostics/Log.h>

namespace rocks::desktop_dialogs {

Result<void> ComApartment::Check(StringView dialog) const noexcept {
    const HRESULT result = apartment_.Status();
    if (result == RPC_E_CHANGED_MODE) {
        Log::Warning(LogDesktopDialogs,
                     "The {Dialog} dialog needs a single-threaded COM apartment but this thread "
                     "already joined the multithreaded one",
                     dialog);
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    if (FAILED(result)) {
        return Result<void>::Failure(FileDialogFailure(dialog, "CoInitializeEx", result));
    }

    return Result<void>::Success();
}

} // namespace rocks::desktop_dialogs

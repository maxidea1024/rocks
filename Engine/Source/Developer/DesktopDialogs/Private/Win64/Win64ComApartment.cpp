#include "Win64ComApartment.h"

#include "../DesktopDialogsLog.h"
#include "Win64FileDialogShared.h"

#include <Core/Diagnostics/Log.h>

namespace rocks::desktop_dialogs {

ComApartment::ComApartment() noexcept
    : result_(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE)) {
}

ComApartment::~ComApartment() noexcept {
    if (SUCCEEDED(result_)) {
        CoUninitialize();
    }
}

Result<void> ComApartment::Check(StringView dialog) const noexcept {
    if (result_ == RPC_E_CHANGED_MODE) {
        Log::Warning(LogDesktopDialogs,
                     "The {Dialog} dialog needs a single-threaded COM apartment but this thread "
                     "already joined the multithreaded one",
                     dialog);
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    if (FAILED(result_)) {
        return Result<void>::Failure(FileDialogFailure(dialog, "CoInitializeEx", result_));
    }

    return Result<void>::Success();
}

} // namespace rocks::desktop_dialogs

#include "../DesktopDialogsLog.h"

#include <Core/Diagnostics/Log.h>
#include <DesktopDialogs/OpenDirectoryDialog.h>

// 폴더 고르기 대화상자가 아직 없는 플랫폼이다(Docs/Design/RocksStrata 27장 STD97 — Mac
// NSOpenPanel canChooseDirectories·Linux portal은 후속).
namespace rocks::desktop_dialogs {

Result<bool> ShowOpenDirectoryDialog(Allocator&, const OpenDirectoryDialogArgs&,
                                     String& directory) noexcept {
    directory.Clear();
    Log::Warning(LogDesktopDialogs,
                 "The open directory dialog is not available on this platform yet");
    return Result<bool>::Failure(ErrorCode::Unsupported);
}

} // namespace rocks::desktop_dialogs

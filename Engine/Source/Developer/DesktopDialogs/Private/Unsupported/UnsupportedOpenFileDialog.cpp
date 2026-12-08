#include "../DesktopDialogsLog.h"

#include <Core/Diagnostics/Log.h>
#include <DesktopDialogs/OpenFileDialog.h>

// 대화상자가 아직 없는 플랫폼이다(Docs/Design/RocksStrata/23-AssetImport.ko.md 23장 STD55 — Mac
// NSOpenPanel·Linux portal은 23.7절 후속).
namespace rocks::desktop_dialogs {

Result<bool> ShowOpenFileDialog(Allocator& allocator, const OpenFileDialogArgs& args,
                                Array<String>& paths) noexcept {
    (void)allocator;
    (void)args;
    paths.Clear();
    Log::Warning(LogDesktopDialogs, "The open file dialog is not available on this platform yet");
    return Result<bool>::Failure(ErrorCode::Unsupported);
}

} // namespace rocks::desktop_dialogs

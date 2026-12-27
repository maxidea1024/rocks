#include "LevelScriptEditSender.h"

#include "../LevelEditorLog.h"

#include <Core/AtomicFileWrite.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Text/Path.h>
#include <EditorBackend/SourceCode/SourceCodeAccessSettings.h>
#include <EditorFramework/SourceCode/SourceCodeAccess.h>

namespace rocks::editor {

LevelScriptPosition FindLevelScriptPosition(StringView text, uint32 at) noexcept {
    constexpr uint8 ContinuationMask = 0xC0;
    constexpr uint8 ContinuationBits = 0x80;
    LevelScriptPosition position;
    for (uint32 index = 0; index < at; ++index) {
        const char value = text.Data()[index];
        if (value == '\n') {
            ++position.line;
            position.column = 1;
        } else if ((static_cast<uint8>(value) & ContinuationMask) != ContinuationBits) {
            ++position.column;
        }
    }

    return position;
}

Result<bool> SendLevelScriptEdit(SourceCodeAccess& access, platform::FileSystem& files,
                                 const LevelScriptEditFile& file,
                                 const sparks::tools::LevelScriptEditRequest& request,
                                 const sparks::tools::LevelScriptEdit& edit) noexcept {
    Allocator& allocator = edit.text.GetAllocator();
    if (access.Editor() == SourceCodeEditor::VisualStudioCode) {
        String uri(allocator);
        if (auto made = MakeLevelScriptEditUri(file, request, uri); !made) {
            return Result<bool>::Failure(made.Error());
        }

        return Result<bool>::Success(access.OpenVisualStudioCodeUrl(uri.View(), file.path).IsOk());
    }

    if (!edit.insertions.IsEmpty()) {
        const StringView text = edit.text.View();
        auto folder = Path::Directory(file.path);
        auto name = Path::FileName(file.path);
        if (!folder || !name) {
            return Result<bool>::Failure(folder ? name.Error() : folder.Error());
        }

        auto written = WriteFileAtomically(
            files, allocator, folder.Value(), name.Value(),
            Span<const uint8>(reinterpret_cast<const uint8*>(text.Data()), text.ByteCount()));
        if (!written) {
            return Result<bool>::Failure(written.Error());
        }

        if (written.Value().notDurable) {
            Log::Warning(LogLevelEditor, "{Path} was written, but the disk did not confirm it",
                         file.path);
        }
    }

    const LevelScriptPosition cursor = FindLevelScriptPosition(edit.text.View(), edit.cursor);
    (void)access.OpenFileAtLine(file.path, cursor.line, cursor.column);
    return Result<bool>::Success(true);
}

} // namespace rocks::editor

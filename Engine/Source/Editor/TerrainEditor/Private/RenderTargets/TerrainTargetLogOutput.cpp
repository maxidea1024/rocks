// 주고받기의 로그(Docs/Design/Terrain 17.6절).
#include "TerrainTargetLogOutput.h"

#include "../TerrainEditorLog.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Text/StringView.h>

namespace rocks {

namespace {

Result<void> WriteLogLine(void*, CommandletStream stream, StringView text) noexcept {
    // 명령줄의 줄바꿈이다. 로그는 줄마다 하나다.
    if (text.EndsWith("\n")) {
        text = text.SliceBytes(0, text.ByteCount() - 1);
    }

    if (stream == CommandletStream::Error) {
        Log::Warning(LogTerrainEditor, "{Text}", text);
    } else {
        Log::Info(LogTerrainEditor, "{Text}", text);
    }

    return Result<void>::Success();
}

} // namespace

CommandletOutput TerrainTargetLogOutput() noexcept {
    return {.write = &WriteLogLine, .context = nullptr};
}

} // namespace rocks

#pragma once

#include <Core/Diagnostics/Log.h>
#include <EditorBackend/Commands/CommandTypes.h>

#include "../LevelEditorLog.h"

// Outliner 본체 파일들(OutlinerView·OutlinerViewEdit·OutlinerViewDrag)이 같이 쓰는 경고다.
namespace rocks::editor {

// 실패한 결과를 원인과 함께 경고한다(버리지 않는다 — 조용한 실패 금지).
template <typename T>
inline void WarnOutlinerFailure(const Result<T>& result, StringView action) noexcept {
    if (!result) {
        Log::Warning(LogLevelEditor, "The Outliner could not {Action} ({Error})", action,
                     ErrorCodeName(result.Error()));
    }
}

// 실패한 명령을 상태·이유·오류와 함께 경고한다.
inline void WarnOutlinerCommand(const CommandResult& result, StringView action) noexcept {
    if (result.status != CommandStatus::Success) {
        Log::Warning(LogLevelEditor,
                     "The Outliner could not {Action} (status {Status}, issue {Issue}, {Error})",
                     action, static_cast<uint32>(result.status), static_cast<uint32>(result.issue),
                     ErrorCodeName(result.error));
    }
}

} // namespace rocks::editor

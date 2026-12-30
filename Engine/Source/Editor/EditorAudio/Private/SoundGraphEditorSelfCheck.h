#pragma once

#include "EditorAudioLog.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Text/StringView.h>

namespace rocks::editor {

// SoundGraph 창의 셸 self-test 판정 하나다. 거짓이면 까닭을 로그에 남긴다. 돌려주는 값은
// condition이다.
//
// 사용 예:
//   passed = ExpectSoundGraphCheck(added, "the node menu adds a node") && passed;
inline bool ExpectSoundGraphCheck(bool condition, StringView what) noexcept {
    if (!condition) {
        Log::Error(LogEditorAudio, "Sound graph editor self check failed: {Check}", what);
    }

    return condition;
}

} // namespace rocks::editor

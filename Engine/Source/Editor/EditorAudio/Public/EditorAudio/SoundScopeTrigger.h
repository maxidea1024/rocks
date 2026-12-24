#pragma once

#include <Meta/Annotations.h>

namespace rocks::editor {

// 오실로스코프가 화면 왼쪽 끝에 맞추는 순간이다(Docs/Design/AudioSystem 3.60c.6절 — UE
// EAudioOscilloscopeTriggerMode).
ROCKS_ENUM()
enum class SoundScopeTrigger : uint8 {
    // 맞추지 않는다. 늘 가장 최근 소리다.
    None ROCKS_ENUMERATOR(DisplayName = "None"),
    // 첫 채널이 기준값을 아래에서 위로 지난 곳이다.
    Rising ROCKS_ENUMERATOR(DisplayName = "Rising Edge"),
    // 첫 채널이 기준값을 위에서 아래로 지난 곳이다.
    Falling ROCKS_ENUMERATOR(DisplayName = "Falling Edge")
};

} // namespace rocks::editor

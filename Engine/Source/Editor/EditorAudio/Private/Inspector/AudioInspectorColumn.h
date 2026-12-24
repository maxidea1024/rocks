#pragma once

#include <Base/Types.h>

namespace rocks::editor {

// Playbacks 테이블의 열이다(Docs/Design/AudioSystem 3.61.5절). 헤더도 이 차례다.
enum class AudioInspectorColumn : uint8 {
    Mute,
    Solo,
    Name,
    PlayOrder,
    State,
    Category,
    Priority,
    Distance,
    DistanceAttenuation,
    Amplitude,
    Volume,
    LowPass,
    HighPass,
    Pitch,
    Actor,
    Component
};

inline constexpr usize AudioInspectorColumnCount = 16;

} // namespace rocks::editor

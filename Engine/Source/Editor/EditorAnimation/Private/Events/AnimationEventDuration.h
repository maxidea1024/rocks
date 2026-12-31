#pragma once

#include <Animation/AnimationClip.h>
#include <Core/Math/MathUtility.h>

namespace rocks::editor {

// 길이를 보이고 고칠 이벤트(구간)인지다. 비유한 길이도 구간으로 본다. 그래야 그 칸에서 고칠 수
// 있다.
inline bool HasAnimationEventDuration(const ClipEvent& event) noexcept {
    return !math::IsFinite(event.duration) || event.duration > 0.0f;
}

} // namespace rocks::editor

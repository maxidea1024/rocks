#pragma once

#include "../EditorAnimationLog.h"
#include "AnimationBlendCells.h"

#include <Core/Delegate.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Result.h>

// AnimationBlendCells의 구현 파일들이 함께 쓰는 것이다.
namespace rocks::editor::animation_blend_cells {

// 보이는 소수 자릿수의 상한과, 그 자릿수에서 같은 값이다.
inline constexpr int32 NumberDigits = 6;
inline constexpr double SameNumberTolerance = 1.0e-6;

// 값은 float로 저장한다. 저장하면 같아질 값도 같은 값이다.
inline bool IsSame(double left, double right) noexcept {
    return math::Abs(left - right) <= SameNumberTolerance ||
           static_cast<float>(left) == static_cast<float>(right);
}

inline bool IsEnabled(const Delegate<bool()>& enabled) noexcept {
    return !enabled.IsBound() || enabled.Execute();
}

inline void WarnNotShown(const Result<void>& shown) noexcept {
    if (!shown) {
        Log::Warning(LogEditorAnimation, "A property could not show its value: {Error}",
                     ErrorCodeName(shown.Error()));
    }
}

// 숫자 상자가 알리는 끌기를 칸의 단계로 바꾼다. 상자는 취소를 먼저 알리고, 처음 값을 쓴 뒤에 끝을
// 알린다.
struct DragSteps {
    bool isCanceled = false;

    void Begin(const Delegate<void(AnimationBlendDrag)>& drag) noexcept {
        isCanceled = false;
        drag.ExecuteIfBound(AnimationBlendDrag::Began);
    }

    void End(const Delegate<void(AnimationBlendDrag)>& drag) noexcept {
        drag.ExecuteIfBound(isCanceled ? AnimationBlendDrag::Canceled : AnimationBlendDrag::Ended);
        isCanceled = false;
    }
};

} // namespace rocks::editor::animation_blend_cells

#pragma once

#include "../EditorAnimationLog.h"
#include "AnimationCells.h"

#include <Core/Delegate.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Result.h>

// AnimationCells의 구현 파일들이 함께 쓰는 것이다.
namespace rocks::editor::animation_cells {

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

inline bool IsMixed(const Delegate<bool()>& mixed) noexcept {
    return mixed.IsBound() && mixed.Execute();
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

    void Begin(const Delegate<void(AnimationCellDrag)>& drag) noexcept {
        isCanceled = false;
        drag.ExecuteIfBound(AnimationCellDrag::Began);
    }

    void End(const Delegate<void(AnimationCellDrag)>& drag) noexcept {
        drag.ExecuteIfBound(isCanceled ? AnimationCellDrag::Canceled : AnimationCellDrag::Ended);
        isCanceled = false;
    }
};

} // namespace rocks::editor::animation_cells

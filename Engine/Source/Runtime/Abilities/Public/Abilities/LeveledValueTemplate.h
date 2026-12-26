#pragma once

#include <Abilities/CurveRowTemplate.h>
#include <Core/Memory/SharedPtr.h>

namespace rocks {

// LeveledValue의 실행 값이다(Docs/Design/Abilities 3.2절). 행을 이미 찾아 두었으므로 실패하지
// 않는다.
struct LeveledValueTemplate {
    float value = 0.0f;
    // 비면 레벨과 상관없이 value다.
    SharedPtr<const CurveRowTemplate> curve;

    float At(float level) const noexcept {
        return curve ? value * curve->Evaluate(level) : value;
    }

    // 레벨에 따라 달라지지 않는지다.
    bool IsConstant() const noexcept {
        return !curve;
    }

    // 어느 레벨에서도 0인지다.
    bool IsZero() const noexcept {
        return value == 0.0f;
    }
};

} // namespace rocks

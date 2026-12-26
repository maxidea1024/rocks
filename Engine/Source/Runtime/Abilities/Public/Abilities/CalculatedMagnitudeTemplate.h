#pragma once

#include <Abilities/CurveRowTemplate.h>
#include <Abilities/LeveledValueTemplate.h>
#include <Abilities/MagnitudeRuntimeCalculation.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/UniquePtr.h>

namespace rocks {

// CalculatedMagnitude의 실행 값이다(Docs/Design/Abilities 3.4절).
struct CalculatedMagnitudeTemplate {
    explicit CalculatedMagnitudeTemplate(Allocator& allocator) noexcept : captures(allocator) {
    }

    // null이 아니다.
    UniquePtr<MagnitudeRuntimeCalculation> calculation;
    // 계산이 읽겠다고 말한 수치다. AbilityEffectTemplate::captures 안의 번호다.
    Array<uint32> captures;
    LeveledValueTemplate coefficient{};
    LeveledValueTemplate preAdd{};
    LeveledValueTemplate postAdd{};
    // 비면 셈한 값을 그대로 쓴다.
    SharedPtr<const CurveRowTemplate> finalCurve;
};

} // namespace rocks

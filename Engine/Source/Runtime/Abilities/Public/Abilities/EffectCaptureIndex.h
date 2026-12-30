#pragma once

#include <Base/NumericLimits.h>
#include <Base/Types.h>

namespace rocks {

// 직접 짠 계산이 읽겠다고 말한 수치 하나다(Docs/Design/Abilities 5.5절). 실행 객체를 만들 때
// EffectDataReader::Capture가 채우고, 계산할 때 EffectCalculationContext::Read에 넘긴다.
struct EffectCaptureIndex {
    static constexpr uint32 None = NumericLimits<uint32>::Max();

    constexpr bool IsValid() const noexcept {
        return value != None;
    }

    // AbilityEffectTemplate::captures 안의 번호다.
    uint32 value = None;
};

} // namespace rocks

#pragma once

#include <Abilities/EffectCalculationContext.h>
#include <Abilities/EffectCaptureIndex.h>
#include <Base/Types.h>
#include <Core/Function.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Result.h>

namespace rocks {
class EffectDependency;
}

namespace rocks::abilities_fixture {

// TestMagnitudeCalculation이 할 일이고 받은 호출의 기록이다. 시험이 에셋에 걸어 둔다. 그것을 쓰는
// 효과가 모두 떨어질 때까지 살아 있어야 한다.
struct TestCalculationProbe {
    // 함수의 메모리다. 이 객체가 장면보다 오래 살아도 된다.
    SystemAllocator memory;
    // 크기를 정한다. 비면 잡은 수치를 그대로 돌려준다. 수치가 없으면 NotFound다.
    Function<Result<float>(const EffectCalculationContext&, EffectCaptureIndex)> calculate;
    // 크기가 기대는 것이다. null이면 없다.
    EffectDependency* dependency = nullptr;
    uint32 calls = 0;
    // DependsOn을 부른 횟수다.
    uint32 asked = 0;
};

} // namespace rocks::abilities_fixture

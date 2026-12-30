#pragma once

#include <Abilities/EffectCaptureIndex.h>
#include <Abilities/EffectExecutionContext.h>
#include <Abilities/EffectExecutionOutput.h>
#include <Base/Types.h>
#include <Core/Function.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Result.h>

namespace rocks::abilities_fixture {

// TestEffectExecution이 할 일이고 받은 호출의 기록이다. 시험이 에셋에 걸어 둔다. 그것을 쓰는 효과가
// 모두 떨어질 때까지 살아 있어야 한다.
struct TestExecutionProbe {
    // 함수의 메모리다. 이 객체가 장면보다 오래 살아도 된다.
    SystemAllocator memory;
    // 계산이다. 비면 아무것도 내지 않는다.
    Function<Result<void>(const EffectExecutionContext&, EffectExecutionOutput&)> execute;
    // 실행 객체를 만들 때 잡겠다고 말한 수치다.
    EffectCaptureIndex source{};
    EffectCaptureIndex target{};
    uint32 calls = 0;
};

} // namespace rocks::abilities_fixture

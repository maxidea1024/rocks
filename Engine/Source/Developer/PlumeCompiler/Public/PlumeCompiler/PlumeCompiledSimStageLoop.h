#pragma once

#include <Base/Types.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/String.h>

// 묶음 반복 실행 구간 하나의 컴파일 결과다(Docs/Design/Plume/08-Simulation/
// 08.32-Pu10aSimulationStages.ko.md 8.32.5·8.32.9.2절 — UE FNiagaraSimStageExecutionLoopData).
// 시스템 합성이 GPU 이미터마다 단계 0부터 마지막 단계까지 빈틈·겹침 없이 이은 구간을 만든다.
// - numLoops: 구간을 되풀이하는 수 기본값이다(0–32767). 단계 0을 담은 첫 구간은 1이다.
// - numLoopsBinding: 되풀이 수 int 매개변수의 풀린 이름이다("Emitter."는 이미터 고유 이름으로 —
//   빈 글이면 기본값).
// - start·end: 단계 번호(0 = 생성·갱신, 켜진 단계가 1부터)의 닫힌 범위다.
//
// 수명: 값 타입이다(옮길 수 있고 복사할 수 없다). numLoopsBinding은 allocator에서 빌린다.
namespace rocks {

struct PlumeCompiledSimStageLoop {
    explicit PlumeCompiledSimStageLoop(Allocator& allocator) noexcept
        : numLoopsBinding(allocator) {
    }

    int32 numLoops = 1;
    String numLoopsBinding;
    uint32 start = 0;
    uint32 end = 0;
};

} // namespace rocks

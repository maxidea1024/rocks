#pragma once

#include <Base/Types.h>
#include <Core/Text/String.h>

// 읽은 컴파일 결과의 묶음 반복 실행 구간 하나다(Docs/Design/Plume/08-Simulation/
// 08.32-Pu10aSimulationStages.ko.md 8.32.5·8.32.9절 — UE FNiagaraSimStageExecutionLoopData).
// 구간들은 단계 0(생성·갱신)부터 마지막 단계까지 빈틈·겹침 없이 잇는다.
// - numLoops: 구간을 되풀이하는 수 기본값이다(0–32767, 0 = 돌지 않음). 단계 0을 담은 첫 구간은
//   늘 1이다.
// - numLoopsBinding: 되풀이 수 int 매개변수의 풀린 이름이다(빈 글 = 기본값).
// - start·end: 단계 번호(0 = 생성·갱신, 켜진 단계가 1부터)의 닫힌 범위다.
//
// 사용 예:
//   for (const PlumeCompiledSimStageLoopData& loop : emitter.gpuKernel.loops) {
//       for (int32 pass = 0; pass < loop.numLoops; ++pass) { RunStages(loop.start, loop.end); }
//   }
//
// 수명: 값 타입이다(옮길 수 있고 복사할 수 없다).
namespace rocks {

struct ROCKS_PLUME_API PlumeCompiledSimStageLoopData {
    PlumeCompiledSimStageLoopData() noexcept;
    PlumeCompiledSimStageLoopData(PlumeCompiledSimStageLoopData&& other) noexcept = default;
    PlumeCompiledSimStageLoopData&
    operator=(PlumeCompiledSimStageLoopData&& other) noexcept = default;
    PlumeCompiledSimStageLoopData(const PlumeCompiledSimStageLoopData&) = delete;
    PlumeCompiledSimStageLoopData& operator=(const PlumeCompiledSimStageLoopData&) = delete;

    int32 numLoops = 1;
    String numLoopsBinding;
    uint32 start = 0;
    uint32 end = 0;
};

} // namespace rocks

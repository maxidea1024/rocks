#pragma once

#include <Base/Types.h>

// IR 최적화 통계다(Docs/Design/Plume/06-ScriptGraphAndCompile/06.12.9-OptimizeAndCode.ko.md
// PU4d1). 편집기 Stats 탭(PU19)과 시험이 읽는다.
//
// 사용 예:
//   PlumeIrOptimizeStats stats;
//   auto optimized = OptimizePlumeIr(script, stats);
//   const uint32 folded = stats.foldedValues;
namespace rocks {

struct PlumeIrOptimizeStats {
    // VM으로 접어 상수로 바꾼 경계 계산 값 수(내는 명령이 쓰는 상수 계산).
    uint32 foldedValues = 0;
    // 리터럴 한도(PlumeVmBuilderMaxLiterals) 때문에 접지 않고 계산으로 남긴 경계 값 수(PUD79).
    uint32 unfoldedValues = 0;
    // 상수 조건이라 고른 피연산자로 바꾼 select 수.
    uint32 aliasedSelects = 0;
    // 내지 않은 상수 계산 수(접은 사슬의 안쪽과 원래 쓰이지 않던 상수 계산).
    uint32 droppedValues = 0;
    // 원 명령 수 − 최적화 뒤 명령 수(접기·별칭·내지 않은 상수·다시 짓기 합치기를 모두 담는다).
    uint32 removedInstructions = 0;
    // 접기 값을 정하려고 VM을 실행한 수.
    uint32 foldRuns = 0;
};

} // namespace rocks

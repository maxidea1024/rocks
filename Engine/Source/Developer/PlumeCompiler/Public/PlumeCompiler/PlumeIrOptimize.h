#pragma once

#include <Core/Result.h>
#include <PlumeCompiler/PlumeIrOptimizeStats.h>
#include <PlumeCompiler/PlumeIrScript.h>

// IR 최적화다(Docs/Design/Plume/06-ScriptGraphAndCompile/06.12.9-OptimizeAndCode.ko.md PU4d1).
// 피연산자가 모두 상수인 순수 계산(random·randomi가 아닌 Compute)을 상수로 접고, 조건이 상수인
// select를 고른 피연산자로 바꾼다. 접을 값은 그 값만 출력하는 IR을 VM으로 한 행 실행해 정하므로
// (PUD68) 접은 bit는 접지 않은 실행 bit와 같다. 새 IR은 조립기로 다시 지어 공통식도 합친다. 바뀐
// 것이 없을 때까지 되풀이한다(select를 고르면 새로 접을 값이 생긴다). 선언(데이터셋·uniform·외부
// 함수·통계 scope)은 번호 그대로이고 효과 명령 순서도 그대로다. 죽은 값은 VM 백엔드가 버린다.
//
// 사용 예:
//   PlumeIrOptimizeStats stats;
//   auto optimized = OptimizePlumeIr(script, stats);
//   if (optimized) { auto vm = CompilePlumeIrToVm(optimized.Value()); }
//
// 오류(script는 바꾸지 않는다): 접기 IR·VM이 거부하면 그 오류(InvalidArgument·CapacityExceeded —
// 컴파일러 결함, Error 로그 함께), 할당 실패는 OutOfMemory. stats는 성공했을 때만 뜻이 있다.
namespace rocks {

ROCKS_PLUMECOMPILER_API Result<PlumeIrScript> OptimizePlumeIr(const PlumeIrScript& script,
                                                              PlumeIrOptimizeStats& stats) noexcept;

} // namespace rocks

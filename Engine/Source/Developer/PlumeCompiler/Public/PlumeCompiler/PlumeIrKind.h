#pragma once

#include <Base/Types.h>

// Plume IR 명령 종류다(Docs/Design/Plume/06-ScriptGraphAndCompile.ko.md 6.12.1절 표). 값을 내는
// 종류는 명령 번호가 곧 값 번호다. 효과 종류(ExternalCall·AcquireId·AcquireIndex·Output·UpdateId·
// EnterStat·ExitStat)는 IR 순서가 실행 순서다.
//
// 사용 예:
//   for (const PlumeIrInstruction& instruction : script.Instructions()) {
//       if (instruction.kind == PlumeIrKind::Output) { /* 쓰기 */ }
//   }
namespace rocks {

enum class PlumeIrKind : uint8 {
    // 상수(immediate = 32 bit).
    Constant,
    // 호출자 상수 slot(immediate = uniform 번호).
    Uniform,
    // 계산(op = PlumeVmOp 계산 꼴, 피연산자 1–3개).
    Compute,
    // 데이터셋 읽기(dataSet, componentKind, immediate = 성분 번호, noAdvance).
    Input,
    // 실행 안 행 번호(Int).
    ExecIndex,
    // 포트 함수 호출(immediate = 외부 번호, 피연산자 = 입력). 출력은 Project 값이다.
    ExternalCall,
    // 영속 ID 받기(dataSet). 출력 둘(ID index·tag)은 Project 값이다.
    AcquireId,
    // 여러 출력 명령의 출력 하나(피연산자 = 그 명령, immediate = 출력 번호).
    Project,
    // 남길 행 mask(dataSet, 피연산자 = Bool 값).
    AcquireIndex,
    // 데이터셋 쓰기(dataSet, componentKind, immediate = 성분 번호, 피연산자 = 값).
    Output,
    // ID 표 갱신(dataSet, 피연산자 = Int 값).
    UpdateId,
    // 통계 구간 시작(immediate = scope 번호).
    EnterStat,
    // 통계 구간 끝.
    ExitStat
};

} // namespace rocks

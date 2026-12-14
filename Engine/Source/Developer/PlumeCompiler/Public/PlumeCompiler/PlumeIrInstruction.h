#pragma once

#include <Base/Types.h>
#include <PlumeCompiler/PlumeIrKind.h>
#include <PlumeCompiler/PlumeIrType.h>
#include <PlumeVm/PlumeVmOpcode.h>

// Plume IR 명령 하나다(Docs/Design/Plume/06-ScriptGraphAndCompile.ko.md 6.12.1절). 피연산자 값
// 번호는 스크립트의 피연산자 배열 [firstOperand, firstOperand + operandCount) 자리에 있다
// (PlumeIrScript::Operands). 칸의 뜻은 종류마다 PlumeIrKind 주석과 같다. 쓰지 않는 칸은 기본값이다.
// 명령은 PlumeIrBuilder만 만든다.
//
// 사용 예:
//   const PlumeIrInstruction& instruction = script.Instructions()[index];
//   for (PlumeIrValue operand : script.Operands(instruction)) { /* ... */ }
namespace rocks {

struct PlumeIrInstruction {
    PlumeIrKind kind = PlumeIrKind::Constant;
    // 값을 내는 종류의 값 형. 값이 없는 종류는 Float(쓰지 않음).
    PlumeIrType type = PlumeIrType::Float;
    // Compute의 연산.
    PlumeVmOp op = PlumeVmOp::Done;
    // Input·Output의 성분 형.
    PlumeVmComponentKind componentKind = PlumeVmComponentKind::Float;
    // Input의 noAdvance 판(모든 행이 첫 행 값).
    bool noAdvance = false;
    // Input·Output·AcquireIndex·UpdateId·AcquireId의 데이터셋 번호.
    uint16 dataSet = 0;
    // Constant bit, Uniform 번호, Input·Output 성분 번호, ExternalCall 외부 번호, Project 출력
    // 번호, EnterStat scope 번호.
    uint32 immediate = 0;
    uint32 firstOperand = 0;
    uint32 operandCount = 0;
};

} // namespace rocks

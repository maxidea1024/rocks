#pragma once

#include <Base/Types.h>
#include <PlumeCompiler/PlumeIrType.h>
#include <PlumeVm/PlumeVmOpcode.h>

// 계산 연산의 형 표다(Docs/Design/Plume/06-ScriptGraphAndCompile.ko.md 6.12.1절). 연산 뜻은 VM 연산
// 의미 표(7.12절)이고, 이 표는 피연산자·결과 형만 정한다(PUD53).
//
// 사용 예:
//   PlumeIrSignature signature;
//   if (PlumeIrComputeSignature(PlumeVmOp::CmpLt, signature)) {
//       // signature.inputCount == 2, inputs Float·Float, result Bool
//   }
namespace rocks {

// 계산 연산 입력 수의 상한이다(VM 계산 꼴은 입력 3개까지, 7.10절).
inline constexpr uint32 PlumeIrMaxComputeInputs = 3;

struct PlumeIrSignature {
    uint8 inputCount = 0;
    PlumeIrType inputs[PlumeIrMaxComputeInputs] = {PlumeIrType::Float, PlumeIrType::Float,
                                                   PlumeIrType::Float};
    PlumeIrType result = PlumeIrType::Float;
    // select: 첫 입력은 Bool, 둘째·셋째 입력은 같은 아무 형이고 결과가 그 형이다(inputs[1·2]와
    // result는 쓰지 않는다).
    bool generic = false;
};

// op가 계산 꼴(PlumeVmOpForm::Compute)이면 out을 채우고 참, 아니면 거짓이다(out은 그대로).
ROCKS_PLUMECOMPILER_API bool PlumeIrComputeSignature(PlumeVmOp op, PlumeIrSignature& out) noexcept;

} // namespace rocks

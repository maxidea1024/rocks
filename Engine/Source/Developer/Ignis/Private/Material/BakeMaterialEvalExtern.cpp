#include "BakeMaterialEvalFunctions.h"

#include <MaterialCompiler/MaterialContextValueType.h>
#include <MaterialSchema/MaterialContextValue.h>

// 문맥 값과 계약 위반 연산이다(Docs/Design/Ignis 14.9.2절 "형 계약"·"계약 위반 넷").
namespace rocks::bake_material_extern {

namespace {

// 인자 칸 수의 상한이다(IrValue 피연산자 칸 수).
constexpr uint32 MaxArguments = material::MaxIrOperands;

} // namespace

} // namespace rocks::bake_material_extern

namespace rocks::bake_material {

Result<void> OpExtern(const BakeMaterialEvalContext& context, const material::IrValue& value,
                      BakeMaterialSlot out) noexcept {
    // 형 계약: Extern은 형을 호출자가 정하므로 문맥 값 테이블의 형과 같아야 한다(MaterialCompiler
    // MaterialContextValueIrType — lowering과 같은 규칙). 어기면 IGN033 detail 3이다.
    const Span<const material::MaterialContextValue> table = material::MaterialContextValues();
    const uint64 index = value.immediate[0];
    material::IrType expected;
    if (index >= table.Size() ||
        !material::MaterialContextValueIrType(table[static_cast<usize>(index)], expected) ||
        expected != value.type ||
        value.operandCount != table[static_cast<usize>(index)].argumentCount) {
        return Result<void>::Failure(ErrorCode::TypeMismatch);
    }

    BakeMaterialSlot arguments[bake_material_extern::MaxArguments];
    for (uint32 at = 0; at < value.operandCount; ++at) {
        arguments[at] = context.Operand(value, at);
    }

    return context.inputs->Extern(
        value, Span<const BakeMaterialSlot>(arguments, value.operandCount), *context.batch, out);
}

Result<void> OpContract(const BakeMaterialEvalContext&, const material::IrValue&,
                        BakeMaterialSlot) noexcept {
    // SurfaceRef·AttributesRef·AggregateRef(IR 정의 — 출력 노드·쓰는 곳이 접는다)와
    // WorldPositionTile(lowering이 만들지 않는 UE IR 전용 연산)은 모듈에 남지 않는다.
    return Result<void>::Failure(ErrorCode::InvalidArgument);
}

} // namespace rocks::bake_material

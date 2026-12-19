#pragma once

#include "BakeMaterialBatch.h"
#include "BakeMaterialInputs.h"
#include "BakeMaterialSlot.h"

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <MaterialCompiler/MaterialIrValue.h>

namespace rocks::material {

class IrModule;

} // namespace rocks::material

// 머티리얼 IR 해석기다(Docs/Design/Ignis 14.9.2절 — BakeMaterialEvaluator). 코드 생성·JIT 없이 IR
// 값을 묶음(표본점 64개) 단위로 평가한다. 뿌리 값(진입점 결과)에서 닿는 값만 평가하고, Branch는
// 묶음의 조건이 모두 같으면 그 쪽만 계산한다. 빈도 Vertex·Pixel 값(또는 그런 피연산자를 가진 값)은
// 칸 64개, 나머지는 묶음마다 한 칸이다.
//
// 사용 예:
//   BakeMaterialEvaluator evaluator(allocator);
//   const IrValueId roots[] = {baseColor, emissive};
//   // 평가 작업마다 한 번 준비한다.
//   if (auto prepared = evaluator.Prepare(module, roots); !prepared) { ... }
//   for (each batch) {
//       if (auto done = evaluator.Evaluate(batch, inputs); !done) {
//           /* IGN033 detail 3 등 — evaluator.FailedValue()가 그 값 */
//       }
//       BakeMaterialSlot color = evaluator.Slot(baseColor);   // 다음 Evaluate까지 유효
//   }
//
// 결정성: Evaluate는 계산을 RunWithDeterministicFloatingPoint 안에서 한다(14.9.2절 "결정성"). 같은
// 입력이면 기계·스레드에 관계없이 같은 bit다.
// 수명: module은 Prepare부터 마지막 Evaluate·Slot까지 살아 있어야 한다(값을 복사하지 않는다).
// 스레드: 한 객체는 한 스레드에서 쓴다(평가 작업마다 하나).
namespace rocks::bake_material {

class BakeMaterialEvaluator {
public:
    explicit BakeMaterialEvaluator(Allocator& allocator) noexcept;

    BakeMaterialEvaluator(const BakeMaterialEvaluator&) = delete;
    BakeMaterialEvaluator& operator=(const BakeMaterialEvaluator&) = delete;

    // module의 roots에서 닿는 값을 표시하고 칸을 잡는다(할당은 여기서만). 앞 준비를 지운다.
    // 오류: 할당 실패, 계약 위반(InvalidArgument — 범위 밖 뿌리, 값보다 뒤 번호인 피연산자·피연산자
    // 수 초과. FailedValue가 그 값, 뿌리면 NoIrValue).
    Result<void> Prepare(const material::IrModule& module,
                         Span<const material::IrValueId> roots) noexcept;

    // 묶음 하나를 평가한다. batch.laneCount는 1–64다.
    // 오류: 계약 위반(InvalidArgument), 형 계약 위반(TypeMismatch — Extern 형이 문맥 값 테이블과
    // 다름), 평가 함수가 아직 없는 연산(Unsupported), 공급 오류(그대로). 모두 FailedValue가 그
    // 값이다. Prepare 전이거나 칸 수가 범위 밖이면 InvalidArgument다(FailedValue는 NoIrValue).
    Result<void> Evaluate(const BakeMaterialBatch& batch, BakeMaterialInputs& inputs) noexcept;

    // id의 칸이다(Evaluate 뒤 다음 Evaluate·Prepare까지 유효). 닿지 않은 값·범위 밖이면 words가
    // null이다.
    BakeMaterialSlot Slot(material::IrValueId id) const noexcept;

    // 마지막 실패의 값 번호다(실패가 없거나 값이 없으면 NoIrValue).
    material::IrValueId FailedValue() const noexcept {
        return failedValue_;
    }

private:
    struct Frame {
        material::IrValueId id = material::NoIrValue;
        // 0: 피연산자를 쌓기 전, 1: 쌓은 뒤(Branch는 1이 조건만, 2가 고른 쪽까지).
        uint8 stage = 0;
    };

    void EvaluateAll() noexcept;
    Result<void> Visit(material::IrValueId root) noexcept;
    Result<void> Compute(material::IrValueId id) noexcept;
    // Branch 조건 칸이 묶음 전체에서 같은 값인가다. 같으면 value에 그 값을 둔다.
    bool UniformCondition(material::IrValueId condition, bool& value) const noexcept;

    Span<const material::IrValue> values_;
    Array<material::IrValueId> roots_;
    Array<uint8> reached_;
    Array<uint8> computed_;
    Array<BakeMaterialSlot> slots_;
    Array<uint32> words_;
    // 깊이 우선 평가의 쌓기 칸이다(Prepare가 최대 깊이만큼 잡는다 — Evaluate는 할당하지 않는다).
    Array<Frame> stack_;
    const BakeMaterialBatch* batch_ = nullptr;
    BakeMaterialInputs* inputs_ = nullptr;
    ErrorCode status_ = ErrorCode::None;
    material::IrValueId failedValue_ = material::NoIrValue;
    bool prepared_ = false;
};

} // namespace rocks::bake_material

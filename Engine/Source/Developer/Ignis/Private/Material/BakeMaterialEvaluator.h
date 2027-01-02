#pragma once

#include "BakeContextTable.h"
#include "BakeMaterialBatch.h"
#include "BakeFixedChoice.h"
#include "BakeMaterialEvaluatorOptions.h"
#include "BakeMaterialInputs.h"
#include "BakeMaterialSlot.h"
#include "BakeMaterialStageReach.h"
#include "BakeMaterialStageState.h"

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <MaterialCompiler/MaterialConstants.h>
#include <MaterialCompiler/MaterialIrValue.h>

namespace rocks::material {

class IrModule;

} // namespace rocks::material

// 머티리얼 IR 해석기다(Docs/Design/Ignis 14.9.2절 — BakeMaterialEvaluator). 코드 생성·JIT 없이 IR
// 값을 묶음(표본점 64개) 단위로 평가한다. 뿌리 값(저장할 진입점 결과)에서 닿는 값만 평가하고,
// Branch는 묶음의 조건이 모두 같으면 그 쪽만 계산한다. 빈도 Vertex·Pixel 값, 굽기 규칙이
// perLane인 문맥 값(14.9.3절 "넓은 칸"), 그런 피연산자를 가진 값은 칸 64개, 나머지는 묶음마다 한
// 칸이다.
//
// 단계(14.9.2절 IG4a2b): 평가는 정점 단계와 픽셀 단계다. 정점 루트(Interpolate 피연산자, 픽셀
// TexCoord가 읽는 CustomizedUv 결과)를 격자 묶음이면 삼각형 꼭짓점 0–2마다(공급은 batch.corner로
// 꼭짓점을 받는다), 정점 묶음이면 한 번 평가한다. 픽셀 단계는 무게중심으로 보간한 값을 쓴다.
// PixelNormal이나 ReflectionVector가 닿으면 Normal 결과를 먼저 평가해 대표 노멀로 둔다. Pending을
// 고른 담는 칸 (batch.resultLanes)이 있으면 계약 위반이다.
//
// 사용 예:
//   BakeMaterialEvaluator evaluator(allocator);
//   const IrValueId roots[] = {baseColor, emissive};
//   // 평가 작업마다 한 번 준비한다.
//   if (auto prepared = evaluator.Prepare(module, roots, table, options); !prepared) { ... }
//   for (each batch) {
//       if (auto done = evaluator.Evaluate(batch, inputs); !done) {
//           /* IGN033 detail 3 등 — evaluator.FailedValue()가 그 값 */
//       }
//       BakeMaterialSlot color = evaluator.Slot(baseColor);   // 다음 Evaluate까지 유효
//   }
//
// 상수 블록(14.9.3절, 결정 IGD56): 생성 원문이 상수 블록에서 읽는 값(BuildMaterialConstants의
// 멤버)은 평가기도 계산하지 않고 공급의 Constants()에서 읽는다. 그 피연산자(Parameter 등)는
// 평가하지 않는다.
//
// 결정성: Evaluate는 계산을 RunWithDeterministicFloatingPoint 안에서 한다(14.9.2절 "결정성"). 같은
// 입력이면 기계·스레드에 관계없이 같은 bit다.
// 수명: module은 Prepare부터 마지막 Evaluate·Slot까지 살아 있어야 한다(값을 복사하지 않는다).
// 스레드: 한 객체는 한 스레드에서 쓴다(평가 작업마다 하나).
namespace rocks::bake_material {

class ROCKS_IGNIS_API BakeMaterialEvaluator {
public:
    explicit BakeMaterialEvaluator(Allocator& allocator) noexcept;

    BakeMaterialEvaluator(const BakeMaterialEvaluator&) = delete;
    BakeMaterialEvaluator& operator=(const BakeMaterialEvaluator&) = delete;

    // module의 roots에서 단계마다 닿는 값을 표시하고 칸을 잡는다(할당은 여기서만). 앞 준비를
    // 지운다. table은 이 평가의 용도로 채운 규칙이고 부르는 동안만 읽는다. 공급도 같은 규칙을
    // 써야 한다.
    // 오류: table이 비었음(InvalidArgument), 할당 실패, 계약 위반(InvalidArgument — 범위 밖
    // 뿌리·결과, 값보다 뒤 번호인 피연산자·피연산자 수 초과(닿지 않은 값도 본다), 정점 닿음의 빈도
    // Pixel 값, CustomizedUv 결과 번호가 0..N−1 연속이 아니거나 형이 Float2가 아님, Normal 결과
    // 형이 Float3가 아님. FailedValue가 그 값, 뿌리·결과 목록이면 NoIrValue), 형 계약
    // 위반(TypeMismatch — Library 서명).
    Result<void> Prepare(const material::IrModule& module, Span<const material::IrValueId> roots,
                         const BakeContextTable& table,
                         const BakeMaterialEvaluatorOptions& options = {}) noexcept;

    // 묶음 하나를 평가한다. batch.laneCount는 1–64다. 정점 단계가 있는 격자 묶음은 barycentrics가
    // 있어야 한다.
    // 오류: 계약 위반(InvalidArgument — 담는 칸이 Pending을 고름이면 FailedValue는 그 Pending
    // 가운데 가장 작은 번호, 닿은 상수 블록 값이 있는데 Constants()의 수가 다름), 형 계약
    // 위반(TypeMismatch — Extern 형이 문맥 값 테이블과 다름), 평가 함수가 아직 없는
    // 연산(Unsupported), 공급 오류(그대로). 모두 FailedValue가 그 값이다. Prepare 전이거나 칸 수가
    // 범위 밖이거나 필요한 barycentrics가 없으면 InvalidArgument다(FailedValue는 NoIrValue).
    Result<void> Evaluate(const BakeMaterialBatch& batch, BakeMaterialInputs& inputs) noexcept;

    // id의 칸이다(Evaluate 뒤 다음 Evaluate·Prepare까지 유효 — 픽셀 단계 값). 닿지 않은 값·범위
    // 밖이면 words가 null이다.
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

    // 모든 값의 피연산자 수·순서를 보고 상수 블록 멤버(잎)를 찾는다.
    Result<void> FindConstantBlock(const material::IrModule& module) noexcept;
    Result<void> MarkStages(const material::IrModule& module, Span<const material::IrValueId> roots,
                            const BakeContextTable& table) noexcept;
    Result<void> AllocateSlots(const BakeContextTable& table) noexcept;
    Result<void> AllocateStageSlots() noexcept;
    void EvaluateAll() noexcept;
    Result<void> EvaluateVertexStage() noexcept;
    Result<void> EvaluatePixelNormal() noexcept;
    // 대표 노멀로 ReflectionVector를 만든다.
    Result<void> EvaluateReflection() noexcept;
    Result<void> CheckPending() noexcept;
    void ResetVertexComputed() noexcept;
    Result<void> Visit(material::IrValueId root) noexcept;
    Result<void> Compute(material::IrValueId id) noexcept;
    // 상수 블록 멤버인 값의 칸을 Constants()에서 채운다.
    Result<void> ReadConstants(material::IrValueId id) noexcept;
    // Pending 칸 mask를 갱신한다(14.9.2절 IG4a2b "Pending").
    void UpdatePendingMasks(material::IrValueId id) noexcept;
    // Branch 조건 칸이 묶음 전체에서 같은 값인가다. 같으면 value에 그 값을 둔다.
    bool UniformCondition(material::IrValueId condition, bool& value) const noexcept;

    Span<const material::IrValue> values_;
    Array<material::IrValueId> roots_;
    // 모듈의 상수 블록 layout과, 값마다의 멤버 여부(0·1)·첫 멤버 번호다(Double은 tile 다음 멤버가
    // offset이다).
    material::MaterialConstants constants_;
    Array<uint8> constantLeaves_;
    Array<uint32> constantMembers_;
    // 조건이 굽기 전체에서 정해지는 Select·Branch의 선택이다(HLOD 용도만 채운다).
    Array<BakeFixedChoice> choices_;
    // 단계별 닿음이다(값 번호마다 0·1).
    Array<uint8> pixelReach_;
    Array<uint8> vertexReach_;
    Array<uint8> computed_;
    Array<BakeMaterialSlot> slots_;
    Array<uint32> words_;
    // 정점 닿음 값(꼭짓점마다 계산 표시를 지운다)과 정점 루트다.
    Array<material::IrValueId> vertexValues_;
    Array<material::IrValueId> vertexRoots_;
    // 꼭짓점 c의 값 id 칸이 [c × 값 수 + id]다(정점 루트만 words가 있다).
    Array<BakeMaterialSlot> cornerSlots_;
    Array<uint32> cornerWords_;
    // 대표 노멀, TwoSidedSign, 카메라 벡터, 반사 벡터 칸의 word다(뒤의 둘은 하늘 용도만).
    Array<uint32> normalWords_;
    // 닿은 Pending(번호 오름차순)과 값마다의 Pending별 칸 mask([id × Pending 수 + p])다.
    Array<material::IrValueId> pendings_;
    Array<uint64> pendingMasks_;
    // 깊이 우선 평가의 쌓기 칸이다(Prepare가 최대 깊이만큼 잡는다 — Evaluate는 할당하지 않는다).
    Array<Frame> stack_;
    BakeMaterialEvaluatorOptions options_;
    // 평가기가 Normal 결과로 채우는 PixelNormal 문맥 값의 번호다. 규칙이 PixelNormal을 공급에
    // 맡기면(구름) NoContextIndex다.
    uint32 pixelNormalContext_ = NoContextIndex;
    // 대표 노멀과 CameraVector로 만드는 ReflectionVector의 번호다(하늘 용도만 — 14.14.4절).
    uint32 reflectionContext_ = NoContextIndex;
    BakeMaterialStageResults results_;
    BakeMaterialStageState stage_;
    // 대표 노멀 단계가 평가하는 Normal 결과다(evaluatorValue_가 없거나 결과가 없으면 NoIrValue).
    material::IrValueId normalRoot_ = material::NoIrValue;
    // 닿은 PixelNormal·ReflectionVector 가운데 가장 작은 번호다(대표 노멀 단계 실패의 값).
    material::IrValueId evaluatorValue_ = material::NoIrValue;
    // 대표 노멀 부호 공급 호출에 넘기는 IR 값이다(Extern TwoSidedSign — 모듈에 없는 값).
    material::IrValue twoSidedSign_;
    BakeMaterialSlot signSlot_;
    // 반사 벡터를 만들 때 공급에 넘기는 IR 값이다(Extern CameraVector — 모듈에 없는 값).
    material::IrValue cameraVector_;
    BakeMaterialSlot cameraSlot_;
    // 공급에 넘기는 묶음 복사본이다(corner만 평가기가 쓴다).
    BakeMaterialBatch batch_;
    BakeMaterialInputs* inputs_ = nullptr;
    ErrorCode status_ = ErrorCode::None;
    material::IrValueId failedValue_ = material::NoIrValue;
    bool prepared_ = false;
};

} // namespace rocks::bake_material

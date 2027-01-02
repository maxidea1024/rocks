#pragma once

#include "BakeFixedChoice.h"
#include "BakeMaterialStageState.h"

#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <MaterialCompiler/MaterialIrValue.h>

namespace rocks::material {

class IrModule;

} // namespace rocks::material

// 단계별 닿음이다(Docs/Design/Ignis 14.9.2절 IG4a2b "단계"). 평가기(BakeMaterialEvaluator)와 상태
// 검사 훑기(BakeMaterialScan)가 같은 경계를 쓴다.
//
// 픽셀 닿음은 저장 루트(와 PixelNormal이 닿으면 Normal 결과)에서 시작해 Interpolate에서 멈춘다.
// 정점 닿음은 정점 루트(닿은 Interpolate의 피연산자, 픽셀 닿음 안 TexCoord가 읽는 CustomizedUv
// 결과) 에서 시작한다. 번역기 단계 경계와 같다(Translator.cpp:1570–1578).
//
// 사용 예:
//   BakeMaterialStageResults results;
//   if (auto found = FindBakeMaterialStageResults(module, results); !found) { ... }
//   // pixel에 저장 루트를 표시한 뒤
//   if (PropagateBakeMaterialReach(values, pixel, true) != NoIrValue) { /* 계약 위반 */ }
//   MarkBakeMaterialVertexRoots(values, pixel, results, TexCoordContextIndex(),
//                               BakeMaterialTexCoordSource::Interpolated, vertex);
//   PropagateBakeMaterialReach(values, vertex, false);
namespace rocks::bake_material {

class BakeContextTable;

// 단계 경계가 쓰는 진입점 결과다.
struct BakeMaterialStageResults {
    // Normal 진입점 결과다(대표 노멀 — 없으면 NoIrValue).
    material::IrValueId normal = material::NoIrValue;
    // Vertex 결과 CustomizedUv k다(없으면 NoIrValue).
    material::IrValueId customizedUvs[BakeMaterialTexCoordChannels] = {
        material::NoIrValue, material::NoIrValue, material::NoIrValue, material::NoIrValue,
        material::NoIrValue, material::NoIrValue, material::NoIrValue, material::NoIrValue};
};

// module에서 Normal 결과와 CustomizedUv 결과를 찾는다.
// 오류: 계약 위반(InvalidArgument — 값 번호가 범위 밖, CustomizedUv 번호가 0–7 밖이거나 0..N−1
// 연속이 아님. 생성 원문은 결과 수로 쌍을 채운다 — MaterialSourceWriter.cpp:2503–2510).
Result<void> FindBakeMaterialStageResults(const material::IrModule& module,
                                          BakeMaterialStageResults& out) noexcept;

// marks의 표시(0이 아니면 닿음)를 피연산자로 퍼뜨린다. 피연산자는 값보다 앞 번호라(IrModule 6.6절)
// 뒤에서부터 한 번이다. stopAtInterpolate면 Interpolate의 피연산자로 넘지 않는다(픽셀 닿음 —
// 피연산자 검사는 한다). 반환은 계약 위반(피연산자 수 초과·값보다 앞 번호가 아닌
// 피연산자·피연산자가 하나가 아닌 Interpolate)인 첫 값 번호다(뒤 번호부터 — 없으면 NoIrValue). 위반
// 값의 피연산자는 퍼뜨리지 않고 나머지는 계속 퍼뜨린다. leaves(값마다 0·1, 비면 없음)가 1인 값도
// 피연산자로 넘지 않는다(상수 블록 멤버 — 평가기만 준다. 훑기는 멤버 아래까지 본다, 결정 IGD56).
// choices(값마다, 비면 없음)가 고르지 않은 쪽의 피연산자로도 넘지 않는다.
ROCKS_IGNIS_API material::IrValueId
PropagateBakeMaterialReach(Span<const material::IrValue> values, Span<uint8> marks,
                           bool stopAtInterpolate, Span<const uint8> leaves = {},
                           Span<const BakeFixedChoice> choices = {}) noexcept;

// 닿음 marks 안에서 평가기가 채우는 첫 문맥 값(출처 Evaluator — PixelNormal과 하늘 용도의
// ReflectionVector)의 번호다. 없으면 NoIrValue다. 있으면 Normal 결과를 더 읽는다.
material::IrValueId FindReachedEvaluatorContext(Span<const material::IrValue> values,
                                                Span<const uint8> marks,
                                                const BakeContextTable& table) noexcept;

// 픽셀 닿음 pixel에서 정점 루트를 vertex에 표시한다: 닿은 Interpolate의 피연산자와, TexCoord
// Extern(번호 texCoordContext)이 읽는 CustomizedUv 결과(채널이 상수 k면 그 결과, 상수가 아니면
// 모두). texCoordSource가 Supply면 픽셀 TexCoord가 결과를 읽지 않으므로 Interpolate 피연산자만이다.
void MarkBakeMaterialVertexRoots(Span<const material::IrValue> values, Span<const uint8> pixel,
                                 const BakeMaterialStageResults& results, uint32 texCoordContext,
                                 BakeMaterialTexCoordSource texCoordSource,
                                 Span<uint8> vertex) noexcept;

} // namespace rocks::bake_material

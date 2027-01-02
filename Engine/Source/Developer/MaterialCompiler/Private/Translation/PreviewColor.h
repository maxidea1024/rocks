#pragma once

#include <Core/Text/StringView.h>
#include <Core/Result.h>
#include <MaterialCompiler/MaterialIrValue.h>

// 노드 미리보기의 색이다(Docs/Design/MaterialEditor 12.5b절 MED42 — UE UMaterialExpression::
// CompilePreview, Substrate.ush PreviewColor).
namespace rocks::material::detail {

class LoweringContext;

// 미리보는 노드의 첫 출력 value를 출력 노드 Emissive Color에 넣을 Float3로 바꾼다. components에는
// 바꾸기 전의 채널 수(1–4)를 쓴다. 수는 앞 세 칸이고 모자란 칸은 0이다. 스칼라는 세 칸에
// 되풀이한다. bool은 0과 1이다. 텍스처 객체는 UV 0으로 표본한 색, 속성 집합은 attribute(비었으면
// Base Color), 표면은 대표 색이다. 색이 없는 값(행렬, 사용자 aggregate)이면 context 위치에
// TypeMismatch를 진단하고 NoIrValue다. 오류: 할당 실패.
Result<IrValueId> PreviewColorOf(LoweringContext& context, IrValueId value, StringView attribute,
                                 uint8& components) noexcept;

// 텍스처 객체 texture를 UV 0에서 표본한 색(Float4)이다(UE UMaterialExpressionTextureObject::
// CompilePreview). 샘플러 종류는 텍스처에 맞춘다. 진단한 오류면 NoIrValue다. 오류: 할당 실패.
Result<IrValueId> PreviewTextureSample(LoweringContext& context, IrValueId texture) noexcept;

} // namespace rocks::material::detail

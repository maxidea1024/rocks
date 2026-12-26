#pragma once

#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <MaterialCompiler/MaterialAttributeEntry.h>
#include <MaterialCompiler/MaterialIrValue.h>
#include <MaterialSchema/MaterialOutputPins.h>
#include <MaterialSchema/MaterialTraitEnums.h>

// 속성 집합에서 고전 preset 표면을 만든다(Docs/Design/MaterialSystem 6.12절 MS2e1 — 출력 노드
// useMaterialAttributes의 표면 변환, UE SubstrateConvertMaterialAttributes 숨은 변환). shading
// model 칸이 없으면 DefaultLit, 물 계수는 기본값이다. 위쪽 오류면 NoIrValue다.
namespace rocks::material::detail {

class LoweringContext;

// fallback은 ShadingModel 칸이 없을 때의 shading model이다(머티리얼 traits.shadingModel — 6.12절
// 개정 58, FromMaterialExpression이면 DefaultLit).
Result<IrValueId> ClassicSurfaceFromAttributes(LoweringContext& context,
                                               Span<const MaterialAttributeEntry> entries,
                                               ShadingModelPreset fallback) noexcept;

// 결과 노드 고전 핀에서 고전 preset 표면을 만든다(5.6.1절 MS11 — Surface 미연결 숨은 변환).
// context는 결과 노드 문맥이다. 연결이 없는 활성 핀은 핀 값, 비활성 핀은 UE 기본값이고, models는
// 정해진 shading model 집합(UE GetShadingModels — 활성 판정과 V5 경고가 쓴다)이다. 위쪽 오류면
// NoIrValue다.
Result<IrValueId> ClassicSurfaceFromOutputPins(LoweringContext& context,
                                               MaterialShadingModelSet& models) noexcept;

// shading model preset을 UInt 번호 상수로 만든다(Renderer 14.2절 번호). 번호표에 없는
// preset(PreintegratedSkin·FromMaterialExpression)은 InvalidProperty "Shading model is not
// supported: <이름>"을 노드 위치에 진단하고 NoIrValue다.
Result<IrValueId> ShadingModelPresetConstant(LoweringContext& context, int64 preset) noexcept;

} // namespace rocks::material::detail

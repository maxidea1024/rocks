#pragma once

#include <Core/Result.h>
#include <MaterialCompiler/MaterialIrValue.h>
#include <MaterialCompiler/MaterialTranslationTarget.h>
#include <MaterialSchema/MaterialSurfaceLayout.h>
#include <RenderData/MaterialEnums.h>

#include "SurfaceClosurePlan.h"

// 표면 예산 루프다(Docs/Design/MaterialSystem 6.11절 LS-G3 — UE SubstrateTranslatorCommon.cpp
// :624–1430 SubstrateGenerateDerivedMaterialOperatorData). 표면 기록 트리를 경로마다 펴서 화소당
// byte·closure 예산에 맞을 때까지 깊은 연산부터 parameter blending을 켜고, 그래도 넘으면 BSDF
// 기능을 끈다. 화소당 byte 배치는 UE 5.8과 같다(LayeredSurface LS0). 결과는 저장 배치
// (MaterialSurfaceLayout)와 closure 여럿 내보내기가 따르는 트리 모양(SurfaceClosurePlan)이다.
//
// 사용 예(번역기 — 한도 검사 뒤):
//   MaterialSurfaceLayout layout;
//   SurfaceClosurePlan plan;
//   auto status = AnalyzeSurfaceBudget(*this, surface, input_.target, domain, layout, plan);
//   if (status && status.Value() != SurfaceBudgetStatus::Fits) { /* V9 */ }
namespace rocks::material::detail {

class Translator;

// 예산 루프의 끝이다.
enum class SurfaceBudgetStatus : uint8 {
    Fits,
    // 완전 단순화와 기능 끄기 뒤에도 넘는다(UE "could not be simplified").
    CannotSimplify,
    // 단순화할 연산이 없는데 넘는다(UE "Unknown Substrate material simplification status").
    UnknownStatus
};

// 화소당 byte 하한·Blendable 고정값·상한과 closure 상한이다(UE RenderUtils.cpp:2254–2256,
// SUBSTRATE_MAX_CLOSURE_COUNT).
inline constexpr uint32 SurfaceMinBytesPerPixel = 20;
inline constexpr uint32 SurfaceMaxBytesPerPixel = 256;
inline constexpr uint32 SurfaceMaxClosuresPerPixel = 8;

// root(표면 기록 SurfaceRef — NoIrValue면 기능 없는 slab 하나, UE 기본 BSDF)의 예산 루프를 돌아
// out과 plan을 채운다. 한도 검사(연산 15·단계 48)를 지난 트리여야 한다. 오류: 편 노드가 한도를 넘음
// CorruptData(번역기 계약 위반).
Result<SurfaceBudgetStatus> AnalyzeSurfaceBudget(const Translator& translator, IrValueId root,
                                                 const MaterialTranslationTarget& target,
                                                 MaterialDomain domain, MaterialSurfaceLayout& out,
                                                 SurfaceClosurePlan& plan) noexcept;

} // namespace rocks::material::detail

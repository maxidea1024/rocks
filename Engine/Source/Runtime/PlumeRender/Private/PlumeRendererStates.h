#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Math/Vector4.h>
#include <Core/Result.h>
#include <PlumeRender/PlumeRendererState.h>
#include <RenderData/MaterialEnums.h>

// 장면 표현의 렌더러 상태 만들기·tick 직후 읽기다(Docs/Design/Plume/10-Renderers/
// 10.18-Pu6cRenderData.ko.md 10.18.4·10.18.5절).
namespace rocks {

class PlumeSystemInstance;
struct PlumeSystemRuntimeData;

// data의 Sprite 렌더러마다 상태를 만든다(Automatic 풀이 — NRS:111–119·179–188). 앞 내용을 지운다.
// defaultPixelCoverage는 프로젝트 기본값(참이면 Enabled — UE DefaultPixelCoverageMode)이다.
// 오류: OutOfMemory(그때 out은 비어 있다).
ROCKS_PLUMERENDER_API Result<void>
PlumeBuildRendererStates(const PlumeSystemRuntimeData& data, bool defaultPixelCoverage,
                         Array<PlumeRendererState>& out) noexcept;

// tick 직후 binding·enabled 값을 읽고 tick 간격과 nextBuild(이 tick 뒤 첫 장면 build 번호)를
// 적는다(UE PostSystemTick 렌더러 값 읽기). 인스턴스나 User 저장소 판이 바뀌었으면 User 번호를
// 다시 푼다. states는 data로 만든 것이어야 한다.
void PlumeReadRendererStates(const PlumeSystemRuntimeData& data,
                             const PlumeSystemInstance& instance, uint64 nextBuild,
                             Array<PlumeRendererState>& states) noexcept;

// 묶음의 pixel coverage를 푼다(NRS:597–637). materialBlend는 머티리얼의 실효 blend이고 null이면
// 머티리얼이 없다(Automatic이면 끈다). enabled·colorBlend에 결과를 둔다.
ROCKS_PLUMERENDER_API void PlumeResolveSpritePixelCoverage(PlumePixelCoverageMode mode, float blend,
                                                           const BlendMode* materialBlend,
                                                           bool& enabled,
                                                           Vec4& colorBlend) noexcept;

} // namespace rocks

#pragma once

#include <Base/Types.h>
#include <Graphics/AccelerationStructure.h>
#include <Renderer/RaySceneTypes.h>

namespace rocks::render {

struct RenderMaterial;

// 구획의 머티리얼과 인스턴스의 설정에서 광선 추적의 flag와 마스크를 정하는
// 규칙이다(Docs/Design/RayScene 1.4절). 메시와 지형이 함께 쓴다.
//
// 사용 예(구획마다):
//   const uint32 flags = RayGeometryFlagsOf(material, view.pathTraced);
//   AddRaySection(flags, rowFlags, first, firstFlags, traits);
//   ...
//   instance.SetHitGroup(record, RayInstanceFlagsOf(traits));

// 머티리얼의 구획 flag(RayGeometry*)다. null이거나 광선 추적 장면에 없는 머티리얼이면
// RayGeometryHidden이다. 물(SingleLayerWater)과 RayGeometrySubsurface는 pathTraced일 때만 있다
// (10.14.6·12.5절).
uint32 RayGeometryFlagsOf(const RenderMaterial* material, bool pathTraced) noexcept;

// 구획의 둘째 값이다: flags와 히트를 평가할 묶음의 번호(NoRayHitBin이면 없음 — 8.3.1절).
uint32 RayGeometryValueOf(uint32 flags, uint32 hitBin) noexcept;

// 구획 하나를 인스턴스의 마스크와 flag에 더한다. rowFlags는 RenderInstanceFlags의 조합이고,
// firstFlags는 첫 구획의 flag를 기억하는 자리다.
void AddRaySection(uint32 sectionFlags, uint32 rowFlags, bool first, uint32& firstFlags,
                   RayInstanceTraits& traits) noexcept;

graphics::RayInstanceFlags RayInstanceFlagsOf(const RayInstanceTraits& traits) noexcept;

} // namespace rocks::render

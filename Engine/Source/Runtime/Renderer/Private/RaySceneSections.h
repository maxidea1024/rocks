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
//   const uint32 flags = RaySectionFlagsOf(RayGeometryFlagsOf(material, view.pathTraced),
//                                          state.IsInRayScene(), state.CastsShadow());
//   AddRaySection(flags, rowFlags, first, firstFlags, traits);
//   ...
//   instance.SetHitGroup(record, RayInstanceFlagsOf(traits));

// 머티리얼의 구획 flag(RayGeometry*)다. null이거나 광선 추적 장면에 없는 머티리얼이면
// RayGeometryHidden이다. 물(SingleLayerWater)과 RayGeometrySubsurface는 pathTraced일 때만 있다
// (10.14.6·12.5절).
uint32 RayGeometryFlagsOf(const RenderMaterial* material, bool pathTraced) noexcept;

// 머티리얼의 flag에 메시 섹션의 설정을 더한다(4.11절). 광선 추적에서 뺀 섹션은
// RayGeometryHidden이고, 그림자를 끈 섹션은 RayGeometryCastShadow가 없다.
uint32 RaySectionFlagsOf(uint32 materialFlags, bool isVisible, bool castsShadow) noexcept;

// 구획이 읽는 삼각형 테이블이다.
enum class RayOpacityUse : uint8 {
    None,
    // 마스크의 불투명도다.
    Mask,
    // 반투명 구획의 투과다. 그림자 광선만 읽는다.
    Transmission
};

// 구획의 flag(RayGeometry*)와 머티리얼에서 정한다. 투과는 경로 추적 view가 있을 때만 필요하므로
// pathTraced가 거짓이면 구하지 않는다.
RayOpacityUse RayOpacityUseOf(uint32 sectionFlags, const RenderMaterial* material,
                              bool pathTraced) noexcept;

// 구획의 둘째 값이다: flags와 히트를 평가할 묶음의 번호(NoRayHitBin이면 없음 — 8.3.1절).
uint32 RayGeometryValueOf(uint32 flags, uint32 hitBin) noexcept;

// 구획 하나를 인스턴스의 마스크와 flag에 더한다. rowFlags는 RenderInstanceFlags의 조합이고,
// firstFlags는 첫 구획의 flag를 기억하는 자리다.
void AddRaySection(uint32 sectionFlags, uint32 rowFlags, bool first, uint32& firstFlags,
                   RayInstanceTraits& traits) noexcept;

graphics::RayInstanceFlags RayInstanceFlagsOf(const RayInstanceTraits& traits) noexcept;

} // namespace rocks::render

#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Renderer/PolyteCullView.h>

namespace rocks::render {

class VirtualShadowMapList;
struct RenderViewResult;
struct VirtualShadowMap;

// 맵 하나가 갖는 mip의 수다. 그 수만큼의 view가 이어진다.
ROCKS_RENDERER_API uint32 PolyteVirtualShadowMips(const VirtualShadowMap& map) noexcept;

// 광원 하나의 view 수다(맵 × mip). light는 VirtualShadowMapList::Add가 준 번호다.
ROCKS_RENDERER_API uint32 PolyteVirtualShadowViewCount(const VirtualShadowMapList& maps,
                                                       uint32 light) noexcept;

// 맵의 mip 하나를 Polyte culling이 받는 view로 바꾼다(Docs/Design/VirtualShadows 5.2절). number는
// VirtualShadowMapList::Maps()의 번호다. 카메라는 투영의 원점이고 화면의 한 변은 16384 >> mip이다.
// 직교 투영은 가까운 평면으로 자르지 않는다. cameras는 인스턴스의 그리기 거리를 재는 화면이다
// (ShadowInstanceDistanceViews의 결과 — 비었으면 거리로 빼지 않는다).
ROCKS_RENDERER_API PolyteCullView
PolyteVirtualShadowViewOf(const VirtualShadowMap& map, uint32 number, uint32 mip,
                          Span<const RenderViewResult> cameras) noexcept;

// 광원 하나의 view를 out 뒤에 붙인다. 차례는 맵마다, 그 안에서 또렷한 mip부터다. 그래서 짝의 번호는
// 첫 view + 맵의 순번 × mip의 수 + (mip − firstMip)이고, PolyteMapRun이 이 차례에 기댄다.
// 오류: 할당 실패.
//
// 사용 예:
//   const uint32 first = static_cast<uint32>(views.Size());
//   (void)AppendPolyteVirtualShadowViews(maps, light, cameras, views);
//   (void)runs.Add(firstRow, count, PolyteMapRun::Payload(first, flags), mapMask);
ROCKS_RENDERER_API Result<void> AppendPolyteVirtualShadowViews(const VirtualShadowMapList& maps,
                                                               uint32 light,
                                                               Span<const RenderViewResult> cameras,
                                                               Array<PolyteCullView>& out) noexcept;

} // namespace rocks::render

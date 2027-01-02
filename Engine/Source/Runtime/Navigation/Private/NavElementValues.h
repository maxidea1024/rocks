#pragma once

// 따라가는 색인에 넣는 요소 값을 만든다(Docs/Design/Navigation 4.10절 NV4a3a).
#include "NavCollectedRange.h"
#include "NavElementIndex.h"

#include <Core/Math/Shapes.h>
#include <Core/Math/Transform.h>
#include <Core/Result.h>
#include <Navigation/NavInstancedSurface.h>
#include <Navigation/NavRuntimeGeneration.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class NavAreaTable;
class NavCollectWarnings;
class PrimitiveComponent;
class World;
struct NavGeometry;

} // namespace rocks

namespace rocks::navigation {

// primitive가 navmesh에 무엇을 내는지다. volume과 link 컴포넌트는 충돌이 없어도 따라간다.
NavElementKind ClassifyElement(PrimitiveComponent& primitive) noexcept;

// 갱신 방식이 이 종류의 바뀜을 받는지다(DynamicModifiersOnly는 modifier와 link만 받는다).
bool AcceptsKind(NavRuntimeGeneration generation, NavElementKind kind) noexcept;

// PrimitiveComponent::SetNavigationTrackTag에 줄 값이다. 따라가지 않는 종류는 0이다. 활성 tile
// 모드(activeTiles)의 DynamicModifiersOnly는 tile을 다시 짓지 않는 형상도 색인에서
// 따라간다(14.5절).
uint8 TrackTagOf(NavRuntimeGeneration generation, NavElementKind kind, bool activeTiles) noexcept;

// 종류의 dirty 영역 표지다.
uint8 DirtyFlagOf(NavElementKind kind) noexcept;

// 수집과 같은 컴포넌트 월드 transform이다.
Transform ComponentToWorld(const PrimitiveComponent& primitive) noexcept;

// Primitive bounds의 월드 상자다. 형상을 모으지 않는다.
Box<double> ElementBox(const PrimitiveComponent& primitive) noexcept;

// 수집한 범위로 요소 값을 만든다. 낸 것이 없으면 primitive bounds를 쓴다.
NavIndexedElement MakeElement(const PrimitiveComponent& primitive, NavElementKind kind,
                              const NavGeometry& geometry, const NavCollectedRange& range) noexcept;

// nav 관여 컴포넌트의 요소 값이다. 낸 modifier가 없으면 종류가 None이다.
NavIndexedElement MakeModifierElement(const NavGeometry& geometry,
                                      const NavCollectedRange& range) noexcept;

// localBounds를 toWorld로 옮긴 월드 AABB다.
Box<double> MovedBounds(const Box<double>& localBounds, const Transform& toWorld) noexcept;

// 요소가 navmesh에 닿는 월드 상자마다 visit(const Box<double>&)다. 인스턴스 표면은 칸마다 하나라
// 흩어진 인스턴스 사이의 빈 곳이 들지 않는다(13.3절).
template <class Visit>
void ForEachArea(const NavIndexedElement& element, Visit&& visit) noexcept {
    if (!element.instanced) {
        visit(element.bounds);
        return;
    }

    for (const NavInstanceCell& cell : element.instanced->cells) {
        visit(cell.bounds);
    }
}

// 요소를 색인에 넣는다. 유효하지 않은 상자는 Warning 뒤 색인에서 뺀다(성공이다). 오류: 색인 오류.
Result<void> PlaceElement(NavElementIndex& index, ObjectHandle handle,
                          const NavIndexedElement& element) noexcept;

// 요소 하나를 다시 모아 값을 만든다. 오류: 수집 오류(OutOfMemory).
Result<NavIndexedElement> CollectElement(World& world, const NavAreaTable& areas,
                                         const PrimitiveComponent& primitive, NavElementKind kind,
                                         NavCollectWarnings& warnings) noexcept;

// nav 관여 컴포넌트 하나를 다시 모은다. 낸 것이 없으면 종류가 None이다. 오류: 수집 오류.
Result<NavIndexedElement> CollectRelevantElement(World& world, const NavAreaTable& areas,
                                                 ObjectHandle handle,
                                                 NavCollectWarnings& warnings) noexcept;

} // namespace rocks::navigation

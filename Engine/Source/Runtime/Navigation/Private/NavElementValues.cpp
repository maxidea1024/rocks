// 색인에 넣는 요소 값 만들기다(Docs/Design/Navigation 4.10절 NV4a3a).
#include "NavElementValues.h"

#include "NavDynamicState.h"

#include "NavBoxCorners.h"
#include "NavigationLog.h"

#include <Core/Diagnostics/Log.h>
#include <Navigation/NavGeometryExport.h>
#include <Navigation/NavLinkSourceComponent.generated.h>
#include <Navigation/NavLinkSourceComponent.h>
#include <Navigation/NavMeshBoundsVolume.generated.h>
#include <Navigation/NavMeshBoundsVolume.h>
#include <Navigation/NavModifierVolume.generated.h>
#include <Navigation/NavModifierVolume.h>
#include <Physics/PhysicsSettings.h>
#include <Physics/WorldPhysicsSettings.h>
#include <World/Primitives/PrimitiveComponent.h>
#include <World/World.h>

namespace rocks::navigation {

// primitive가 navmesh에 무엇을 내는지다. volume 상자는 충돌 없음이라 관여가 아니어도 따라간다.
NavElementKind ClassifyElement(PrimitiveComponent& primitive) noexcept {
    World& world = primitive.GetWorld();
    const ObjectHandle self = primitive.Handle();
    const ObjectHandle owner = primitive.GetOwner();
    // link 컴포넌트는 충돌이 없어도 관여면 link다(6.3.2절).
    bool link = false;
    (void)world.With<NavLinkSourceComponent>(
        self, [&](NavLinkSourceComponent&) noexcept { link = true; });
    if (link) {
        return primitive.CanEverAffectNavigation() ? NavElementKind::Link : NavElementKind::None;
    }

    NavElementKind kind = NavElementKind::None;
    (void)world.With<NavModifierVolume>(owner, [&](NavModifierVolume& volume) noexcept {
        if (volume.VolumeComponentHandle() == self) {
            kind = NavElementKind::ModifierVolume;
        }
    });
    (void)world.With<NavMeshBoundsVolume>(owner, [&](NavMeshBoundsVolume& volume) noexcept {
        if (volume.BoundsComponentHandle() == self) {
            kind = NavElementKind::Bounds;
        }
    });
    if (kind != NavElementKind::None || !primitive.IsNavigationRelevant()) {
        return kind;
    }

    return primitive.IsNavigationObstacle() ? NavElementKind::Obstacle : NavElementKind::Geometry;
}

// 갱신 방식이 이 종류의 바뀜을 받는지다(DynamicModifiersOnly는 장애물·modifier volume·link만).
bool AcceptsKind(NavRuntimeGeneration generation, NavElementKind kind) noexcept {
    switch (generation) {
    case NavRuntimeGeneration::Static:
        return false;
    case NavRuntimeGeneration::DynamicModifiersOnly:
        return kind == NavElementKind::Obstacle || kind == NavElementKind::ModifierVolume ||
               kind == NavElementKind::Link || kind == NavElementKind::ComponentModifier;
    case NavRuntimeGeneration::Dynamic:
        return kind != NavElementKind::None;
    }

    return false;
}

// 받는 종류만 표지(Moved를 받음)를 켠다 — 표지 값은 종류다.
uint8 TrackTagOf(NavRuntimeGeneration generation, NavElementKind kind, bool activeTiles) noexcept {
    const bool follows = AcceptsKind(generation, kind) ||
                         (activeTiles && generation == NavRuntimeGeneration::DynamicModifiersOnly &&
                          kind == NavElementKind::Geometry);
    return follows ? static_cast<uint8>(kind) : uint8{0};
}

// 종류의 dirty 영역 표지다(형상 Geometry, 장애물·modifier volume DynamicModifier, 경계
// NavigationBounds).
uint8 DirtyFlagOf(NavElementKind kind) noexcept {
    switch (kind) {
    case NavElementKind::Geometry:
        return NavDirtyGeometry;
    case NavElementKind::Obstacle:
    case NavElementKind::ModifierVolume:
    case NavElementKind::Link:
    case NavElementKind::ComponentModifier:
        return NavDirtyDynamicModifier;
    case NavElementKind::Bounds:
        return NavDirtyNavigationBounds;
    case NavElementKind::None:
        break;
    }

    return 0;
}

// Primitive bounds의 상자다(navigation 입력이 없는 요소 — 경계 volume·충돌 없음. UE nav octree도
// component bounds).
Box<double> ElementBox(const PrimitiveComponent& primitive) noexcept {
    const ComponentBounds& bounds = primitive.Bounds();
    return Box<double>(bounds.origin - bounds.boxExtent, bounds.origin + bounds.boxExtent);
}

// 수집과 같은 컴포넌트 월드 transform이다(NavGeometryExport).
Transform ComponentToWorld(const PrimitiveComponent& primitive) noexcept {
    return Transform(primitive.WorldQuaternion(), primitive.WorldLocation(),
                     primitive.WorldScale3D());
}

// 요소 값을 만든다(4.10절 NV4a3a 리뷰 M1). bounds는 navigation 입력(범위의 꼭짓점과
// heightfield·modifier·채우기 막기 상자)의 월드 AABB다 — 형상은 충돌 body에서 모으므로 render
// bounds(boundsScale 포함)와 다르다. localBounds는 같은 점들의 컴포넌트 공간 AABB다(Moved가 새
// transform으로 옮긴다). 입력이 없으면 primitive bounds다(localBounds 없음 — Moved가 다시 모은다).
NavIndexedElement MakeElement(const PrimitiveComponent& primitive, NavElementKind kind,
                              const NavGeometry& geometry,
                              const NavCollectedRange& range) noexcept {
    NavIndexedElement element;
    element.kind = kind;
    const Transform toWorld = ComponentToWorld(primitive);
    element.scale = toWorld.scale;
    // 인스턴스마다 놓은 형상은 표면을 쥔다. 옮기면 인스턴스마다 월드 상자가 바뀌므로 늘 다시
    // 모은다(localBounds 없음 — 13.2절).
    if (range.instancedEnd != range.firstInstanced) {
        element.instanced = geometry.instancedSurfaces[range.firstInstanced];
        element.bounds = element.instanced->bounds;
        element.hasContent = true;
        return element;
    }

    Box<double> world = Box<double>::Empty();
    Box<double> local = Box<double>::Empty();
    bool localValid = true;
    bool any = false;
    auto include = [&](const Vec3d& point) noexcept {
        any = true;
        world = world.ExpandedToInclude(point);
        Result<Vec3d> inverse = toWorld.TryInverseTransformPoint(point);
        if (!inverse) {
            localValid = false;
            return;
        }

        local = local.ExpandedToInclude(inverse.Value());
    };
    for (usize i = range.firstVertex; i < range.vertexEnd; ++i) {
        include(geometry.vertices[i]);
    }

    for (usize i = range.firstHeightfield; i < range.heightfieldEnd; ++i) {
        const NavHeightfield& field = geometry.heightfields[i];
        ForEachCorner(field.localBounds,
                      [&](const Vec3d& corner) noexcept { include(field.ToWorld(corner)); });
    }

    for (usize i = range.firstFillMask; i < range.fillMaskEnd; ++i) {
        ForEachCorner(geometry.fillMasks[i].bounds, include);
    }

    for (usize i = range.firstModifier; i < range.modifierEnd; ++i) {
        ForEachCorner(geometry.modifiers[i].bounds, include);
        element.usesAgentHeight =
            element.usesAgentHeight || geometry.modifiers[i].includeAgentHeight;
    }

    if (!any) {
        element.bounds = ElementBox(primitive);
        return element;
    }

    element.hasContent = true;
    element.bounds = world;
    element.localBounds = local;
    element.hasLocalBounds = localValid && local.IsValid();
    return element;
}

// localBounds를 toWorld로 옮긴 월드 AABB다(꼭짓점 8개).
Box<double> MovedBounds(const Box<double>& localBounds, const Transform& toWorld) noexcept {
    Box<double> moved = Box<double>::Empty();
    ForEachCorner(localBounds, [&](const Vec3d& corner) noexcept {
        moved = moved.ExpandedToInclude(toWorld.TransformPoint(corner));
    });
    return moved;
}

// nav 관여 컴포넌트 요소 값이다(2.7.1절 — 낸 modifier 상자 꼭짓점 AABB, localBounds 없음). range에
// modifier가 없으면 kind None이다(색인에 넣지 않는다).
NavIndexedElement MakeModifierElement(const NavGeometry& geometry,
                                      const NavCollectedRange& range) noexcept {
    NavIndexedElement element;
    if (range.modifierEnd == range.firstModifier) {
        return element;
    }

    element.kind = NavElementKind::ComponentModifier;
    element.scale = Vec3d::One();
    Box<double> bounds = Box<double>::Empty();
    for (usize i = range.firstModifier; i < range.modifierEnd; ++i) {
        ForEachCorner(geometry.modifiers[i].bounds, [&](const Vec3d& corner) noexcept {
            bounds = bounds.ExpandedToInclude(corner);
        });
        element.usesAgentHeight =
            element.usesAgentHeight || geometry.modifiers[i].includeAgentHeight;
    }

    element.bounds = bounds;
    return element;
}

// 요소를 색인에 넣는다. 유효하지 않은 상자는 Warning 뒤 색인에서 뺀다(성공 — 다음 바뀜이 다시
// 넣는다). 반환은 색인 오류(할당 등)다.
Result<void> PlaceElement(NavElementIndex& index, ObjectHandle handle,
                          const NavIndexedElement& element) noexcept {
    if (!element.bounds.IsValid()) {
        Log::Warning(LogNavigation,
                     "Navigation element #{Slot} has non-finite bounds; it is left out of the "
                     "nav element index",
                     handle.slot);
        (void)index.Remove(handle);
        return Result<void>::Success();
    }

    return index.Set(handle, element);
}

// 요소 하나를 다시 모아 값을 만든다(등록·값 바뀜, localBounds가 없거나 scale이 바뀐 이동). 오류:
// 수집 오류(OutOfMemory).
Result<NavIndexedElement> CollectElement(World& world, const NavAreaTable& areas,
                                         const PrimitiveComponent& primitive, NavElementKind kind,
                                         NavCollectWarnings& warnings) noexcept {
    const PhysicsSettings physics = WorldPhysicsSettings(world);
    const ObjectHandle handle = primitive.Handle();
    NavGeometry geometry;
    NavCollectedRange range = BeginRange(handle, geometry);
    if (Result<void> collected = CollectNavElements(
            world, physics, areas, Span<const ObjectHandle>(&handle, 1), geometry, &warnings);
        !collected) {
        return Result<NavIndexedElement>::Failure(collected.Error());
    }

    EndRange(range, geometry);
    return Result<NavIndexedElement>::Success(MakeElement(primitive, kind, geometry, range));
}

// nav 관여 컴포넌트 하나가 낸 modifier의 색인 값이다. 낸 것이 없으면 종류가 None이다(2.7.1절).
Result<NavIndexedElement> CollectRelevantElement(World& world, const NavAreaTable& areas,
                                                 ObjectHandle handle,
                                                 NavCollectWarnings& warnings) noexcept {
    const PhysicsSettings physics = WorldPhysicsSettings(world);
    NavGeometry geometry;
    NavCollectedRange range = BeginRange(handle, geometry);
    if (Result<void> collected = CollectNavElements(
            world, physics, areas, Span<const ObjectHandle>(&handle, 1), geometry, &warnings);
        !collected) {
        return Result<NavIndexedElement>::Failure(collected.Error());
    }

    EndRange(range, geometry);
    return Result<NavIndexedElement>::Success(MakeModifierElement(geometry, range));
}

} // namespace rocks::navigation

// 주인 둘레 area modifier 컴포넌트(UE UNavModifierComponent — Docs/Design/EngineRuntime 42.4.2절).
#include <Navigation/NavModifierComponent.generated.h>
#include <Navigation/NavModifierComponent.h>

#include <Core/Math/MathUtility.h>
#include <Navigation/NavGeometry.h>
#include <Navigation/NavModifierAreas.h>
#include <Navigation/NavModifierCollectContext.h>
#include <Navigation/NavRelevantComponent.generated.h>
#include <Navigation/NavigationAllocator.h>
#include <Physics/PhysicsElementSurface.h>
#include <World/Actor.generated.h>
#include <World/Actor.h>
#include <World/Component.generated.h>
#include <World/Physics/BodyGeometry.h>
#include <World/Primitives/PrimitiveComponent.generated.h>
#include <World/Primitives/PrimitiveComponent.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>

namespace rocks {

namespace {

// 돌린 상자 하나다(UE FRotatedBox — 월드 중심·회전·반 크기).
struct NavModifierRotatedBox {
    Vec3d center;
    Quatd rotation;
    Vec3d half;
};

bool NavModifierFinite(const Vec3d& value) noexcept {
    return math::IsFinite(value.x) && math::IsFinite(value.y) && math::IsFinite(value.z);
}

Vec3d NavModifierAbs(const Vec3d& value) noexcept {
    return Vec3d(math::Abs(value.x), math::Abs(value.y), math::Abs(value.z));
}

Vec3d NavModifierScaled(const Vec3d& a, const Vec3d& b) noexcept {
    return Vec3d(a.x * b.x, a.y * b.y, a.z * b.z);
}

// Convex 원소 점(원소 공간)의 AABB다. 점이 없는 쿠킹 convex는 물리 표면 정점이다(쿠킹 원소는
// center 0·rotation 단위라 그 공간이 원소 공간이다). 점이 없으면 거짓이다.
Result<bool> NavModifierConvexBounds(const BodyShapeElement& element,
                                     const PhysicsSettings& physics, Box<double>& bounds) noexcept {
    Array<Vec3d> extracted(NavigationAllocator());
    const Array<Vec3d>* points = nullptr;
    if (element.convex && !element.convex->points.IsEmpty()) {
        points = &element.convex->points;
    } else {
        Array<uint32> indices(NavigationAllocator());
        if (auto surface = ExtractBodyElementSurface(element, physics, extracted, indices);
            !surface) {
            return Result<bool>::Failure(surface.Error());
        }

        points = &extracted;
    }

    bounds = Box<double>::Empty();
    for (const Vec3d& point : *points) {
        bounds = bounds.ExpandedToInclude(point);
    }

    return Result<bool>::Success(!points->IsEmpty());
}

// body 원소 하나의 돌린 상자다(UE PopulateComponentBounds — 42.4.2절). 내지 않는 원소(TriangleMesh·
// TaperedCapsule·종류 없음·점 없는 convex)면 거짓이다. 오류: InvalidArgument(비유한 크기·center·
// rotation), 표면 꺼내기 오류.
Result<bool> NavModifierElementBox(const BodyShapeElement& element, const Quatd& componentRotation,
                                   const Vec3d& componentLocation, const Vec3d& componentScale,
                                   const PhysicsSettings& physics,
                                   NavModifierRotatedBox& box) noexcept {
    switch (element.kind) {
    case BodyGeometryKind::Box:
    case BodyGeometryKind::Sphere:
    case BodyGeometryKind::Capsule:
    case BodyGeometryKind::Cylinder:
    case BodyGeometryKind::Convex:
        break;
    default:
        return Result<bool>::Success(false);
    }

    auto rotation = element.rotation.TryNormalize();
    if (!rotation || !NavModifierFinite(element.center)) {
        return Result<bool>::Failure(ErrorCode::InvalidArgument);
    }

    const Vec3d scaleSize = NavModifierAbs(componentScale);
    Vec3d localCenter = element.center;
    const double radius = math::Abs(element.radius);
    const double halfHeight = math::Abs(element.halfHeight);
    switch (element.kind) {
    case BodyGeometryKind::Box:
        box.half = NavModifierScaled(NavModifierAbs(element.halfExtent), scaleSize);
        break;
    case BodyGeometryKind::Sphere:
        box.half = NavModifierScaled(Vec3d(radius, radius, radius), scaleSize);
        break;
    case BodyGeometryKind::Capsule:
        // UE (Radius, Radius, Length) — Length는 반구 뺀 원통 길이다(반높이 아님, UE 그대로).
        box.half = NavModifierScaled(
            Vec3d(radius, radius, math::Max(0.0, 2.0 * (halfHeight - radius))), scaleSize);
        break;
    case BodyGeometryKind::Cylinder:
        box.half = NavModifierScaled(Vec3d(radius, radius, halfHeight), scaleSize);
        break;
    case BodyGeometryKind::Convex: {
        Box<double> bounds;
        Result<bool> found = NavModifierConvexBounds(element, physics, bounds);
        if (!found || !found.Value()) {
            return found;
        }

        // 원소 공간 AABB 중심을 원소 center·rotation으로 옮긴다(UE는 원소 위치를 빼먹는다 — 42.7절
        // 차이 7).
        localCenter = element.center + rotation.Value().RotateVector(bounds.Center());
        box.half = NavModifierScaled(bounds.HalfExtents(), scaleSize);
        break;
    }
    default:
        return Result<bool>::Success(false);
    }

    box.center = componentLocation +
                 componentRotation.RotateVector(NavModifierScaled(componentScale, localCenter));
    box.rotation = componentRotation * rotation.Value();
    if (!NavModifierFinite(box.center) || !NavModifierFinite(box.half)) {
        return Result<bool>::Failure(ErrorCode::InvalidArgument);
    }

    return Result<bool>::Success(true);
}

// 돌린 상자 하나를 modifier로 더한다(UE FAreaNavModifier(Box, Quat) — AddBoxModifier 규칙).
Result<void> NavModifierAddBox(const NavModifierRotatedBox& box, const NavModifierAreas& areas,
                               bool includeAgentHeight, NavGeometry& out) noexcept {
    const usize before = out.modifiers.Size();
    if (Result<void> added = out.AddBoxModifier(Box<double>(-box.half, box.half),
                                                Transform(box.rotation, box.center, Vec3d::One()),
                                                areas.area, areas.replaceArea);
        !added) {
        return added;
    }

    for (usize i = before; i < out.modifiers.Size(); ++i) {
        out.modifiers[i].includeAgentHeight = includeAgentHeight;
    }

    return Result<void>::Success();
}

} // namespace

NavModifierComponent::NavModifierComponent(Allocator& allocator) noexcept
    : NavRelevantComponent(allocator) {
}

void NavModifierComponent::SetArea(Name value) noexcept {
    if (!(area == value)) {
        area = value;
        RefreshNavigationModifiers();
    }
}

void NavModifierComponent::SetAreaToReplace(Name value) noexcept {
    if (!(areaToReplace == value)) {
        areaToReplace = value;
        RefreshNavigationModifiers();
    }
}

ObjectHandle NavModifierComponent::TransformSource() const noexcept {
    if (!HasWorld()) {
        return ObjectHandle{};
    }

    auto root = GetWorld().With<Actor>(GetOwner(),
                                       [](Actor& owner) noexcept { return owner.RootComponent(); });
    return root ? root.Value() : ObjectHandle{};
}

Result<void>
NavModifierComponent::AppendNavigationModifiers(const NavModifierCollectContext& context,
                                                NavGeometry& out) const noexcept {
    World& world = context.world;
    const ObjectHandle owner = GetOwner();
    if (owner.IsNull()) {
        return Result<void>::Success();
    }

    Result<NavModifierAreas> resolved = ResolveNavModifierAreas(context.areas, area, areaToReplace);
    if (!resolved) {
        return Result<void>::Failure(resolved.Error());
    }

    if (!resolved.Value().emits) {
        return Result<void>::Success();
    }

    // 주인 component 차례로 충돌 켬·관여 가능 Primitive의 body 원소마다 상자 하나다(UE
    // CalculateBounds).
    auto count = world.GetComponents(owner, Span<ObjectHandle>());
    Array<ObjectHandle> components(NavigationAllocator());
    if (count && count.Value() > 0) {
        if (!components.TryResize(count.Value())) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        (void)world.GetComponents(owner, components.View());
    }

    BodyGeometry geometry(NavigationAllocator());
    usize boxes = 0;
    for (const ObjectHandle component : components) {
        Result<void> collected = Result<void>::Success();
        (void)world.With<PrimitiveComponent>(
            component, [&](PrimitiveComponent& primitive) noexcept {
                if (!primitive.IsRegistered() || !primitive.IsCollisionEnabled() ||
                    !primitive.CanEverAffectNavigation()) {
                    return;
                }

                geometry.Clear();
                if (auto built = primitive.BuildBodyGeometry(geometry); !built) {
                    collected = Result<void>::Failure(built.Error());
                    return;
                }

                const Quatd rotation = primitive.WorldQuaternion();
                const Vec3d location = primitive.WorldLocation();
                const Vec3d scale = primitive.WorldScale3D();
                for (const BodyShapeElement& element : geometry.View()) {
                    NavModifierRotatedBox box;
                    Result<bool> made = NavModifierElementBox(element, rotation, location, scale,
                                                              context.physics, box);
                    if (!made) {
                        collected = Result<void>::Failure(made.Error());
                        return;
                    }

                    if (!made.Value()) {
                        continue;
                    }

                    if (Result<void> added =
                            NavModifierAddBox(box, resolved.Value(), includeAgentHeight, out);
                        !added) {
                        collected = Result<void>::Failure(added.Error());
                        return;
                    }

                    ++boxes;
                }
            });
        if (!collected) {
            return collected;
        }
    }

    if (boxes > 0) {
        return Result<void>::Success();
    }

    // 원소가 없으면 주인 위치 ± failsafeExtent, 주인 root 회전이다(UE GetActorLocation·
    // GetActorQuat).
    if (!NavModifierFinite(failsafeExtent) || failsafeExtent.x < 0.0 || failsafeExtent.y < 0.0 ||
        failsafeExtent.z < 0.0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    NavModifierRotatedBox failsafe;
    failsafe.half = failsafeExtent;
    failsafe.rotation = Quatd::Identity();
    auto located = world.With<Actor>(owner, [&](Actor& actor) noexcept {
        failsafe.center = actor.ActorLocation();
        (void)world.With<SceneComponent>(actor.RootComponent(), [&](SceneComponent& root) noexcept {
            failsafe.rotation = root.WorldQuaternion();
        });
    });
    if (!located) {
        return Result<void>::Success();
    }

    return NavModifierAddBox(failsafe, resolved.Value(), includeAgentHeight, out);
}

} // namespace rocks

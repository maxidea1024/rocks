#include "SimpleCollisionElements.h"

#include <Core/Diagnostics/Log.h>
#include <Mesh/StaticMesh/StaticMeshCollisionSource.h>
#include <World/Physics/ConvexHullPoints.h>

// 단순 충돌 원소 읽기다(Docs/Design/PhysicsModule 7.1.26·7.1.30·9.3절).
namespace rocks {

namespace {

// convex 하나를 원소로 바꾼다. 점은 bulk에서 읽고 UE 쿠킹처럼 원소 transform을 구워 collision
// 좌표계로 둔다(UE GetCookInfoConvex — BodySetup.cpp:285-296, 쿠킹과 같은 BakeConvexPoints).
// transform이 유효하지 않으면 UE처럼 단위 transform이고 Warning이다. shape는 그 convex의 쿠킹
// 형상(없으면 빈다 — 7.1.30절 PH6e3b)이고 원천 점과 함께 원소에 붙는다(개발 구성 — 불일치 대체
// 원천). 실행 중 hull을 만드는 구성(RuntimeConvexHulls — Release 아님)에서만 부른다.
[[maybe_unused]] Result<void> ReadConvexElement(const CollisionConvex& convex, usize index,
                                                const Package& package,
                                                SharedPtr<CookedShape> shape,
                                                const LogCategory& category, const char* source,
                                                Array<BodyShapeElement>& out) noexcept {
    Allocator& allocator = out.GetAllocator();
    ConvexGeometry geometry(allocator);
    CollisionDiagnostic failure;
    if (auto loaded = LoadConvexGeometry(convex, package, geometry, &failure); !loaded) {
        // 손상 원인(issue·관련 번호)을 남긴다. 로드 실패 Warning은 통지가 따로 남긴다.
        Log::Warning(category,
                     "{Source} convex element {Index} bulk could not be read: {Error} "
                     "({Issue}, related {Related})",
                     source, static_cast<uint64>(index), ErrorCodeName(loaded.Error()),
                     CollisionIssueName(failure.issue), failure.related);
        return loaded;
    }

    auto points = SharedPtr<ConvexHullPoints>::TryMake(allocator, allocator);
    if (!points) {
        return Result<void>::Failure(points.Error());
    }

    bool identity = false;
    if (auto baked = BakeConvexPoints(convex, geometry, points.Value()->points, identity); !baked) {
        return baked;
    }

    if (identity) {
        Log::Warning(category, "{Source} convex element has an invalid transform; using identity",
                     source);
    }

    BodyShapeElement element = BodyShapeElement::Convex(Move(points.Value()));
    element.cooked = Move(shape);
    return out.TryPushBack(WithShapeFlags(element, convex));
}

} // namespace

Result<SharedPtr<CookedShape>>
ReadCookedShapeBulk(const CookedShapeFormat& format, const BulkDataRef& ref, const Package& package,
                    Allocator& allocator, const LogCategory& category, const char* source,
                    const char* what, usize index, Span<const uint16> materialSlots) noexcept {
    using ShapeResult = Result<SharedPtr<CookedShape>>;
    auto bytes = package.BulkBytes(ref);
    if (!bytes) {
        Log::Warning(category,
                     "{Source} cooked {What} shape {Index} bulk could not be read: {Error}", source,
                     what, static_cast<uint64>(index), ErrorCodeName(bytes.Error()));
        return ShapeResult::Failure(bytes.Error());
    }

    auto made = SharedPtr<CookedShape>::TryMake(allocator, allocator);
    if (!made) {
        return ShapeResult::Failure(made.Error());
    }

    if (auto copied = made.Value()->bytes.TryAppend(bytes.Value()); !copied) {
        return ShapeResult::Failure(copied.Error());
    }

    made.Value()->format = format;
    made.Value()->hash = ref.hash;
    if (auto copied = made.Value()->materialSlots.TryAppend(materialSlots); !copied) {
        return ShapeResult::Failure(copied.Error());
    }

    return ShapeResult::Success(Move(made.Value()));
}

Result<void> ReadCookedConvexShapes(const CookedShapeFormat& format, Span<const BulkDataRef> refs,
                                    const Package* package, Allocator& allocator,
                                    const LogCategory& category, const char* source,
                                    Array<SharedPtr<CookedShape>>& out) noexcept {
    out.Clear();
    if (auto resized = out.TryResize(refs.Size()); !resized) {
        return resized;
    }

    for (usize index = 0; index < refs.Size(); ++index) {
        if (refs[index].IsEmpty()) {
            continue;
        }

        if (package == nullptr) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        auto read = ReadCookedShapeBulk(format, refs[index], *package, allocator, category, source,
                                        "convex", index);
        if (!read) {
            return Result<void>::Failure(read.Error());
        }

        out[index] = Move(read.Value());
    }

    return Result<void>::Success();
}

Result<void> ReadSimpleCollisionElements(const SimpleCollision& collision,
                                         Span<const SharedPtr<CookedShape>> cookedConvexes,
                                         const Package* package, const LogCategory& category,
                                         const char* source, Array<BodyShapeElement>& out,
                                         usize& deferredConvexes) noexcept {
    (void)category;
    (void)source;
    const bool hasCooked = !cookedConvexes.IsEmpty();
    if (hasCooked && cookedConvexes.Size() != collision.convexes.Size()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    usize convexes = 0;
    for (usize index = 0; index < collision.convexes.Size(); ++index) {
        const bool cookedConvex = hasCooked && cookedConvexes[index];
        convexes += cookedConvex || RuntimeConvexHulls ? 1 : 0;
    }

    if (RuntimeConvexHulls && convexes != 0 && package == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const usize elements = collision.spheres.Size() + collision.boxes.Size() +
                           collision.capsules.Size() + collision.taperedCapsules.Size() +
                           collision.cylinders.Size() + convexes;
    if (auto reserved = out.TryReserve(out.Size() + elements); !reserved) {
        return reserved;
    }

    for (const CollisionSphere& sphere : collision.spheres) {
        BodyShapeElement element = BodyShapeElement::Sphere(static_cast<double>(sphere.radius));
        element.center = sphere.center;
        if (auto added = out.TryPushBack(WithShapeFlags(element, sphere)); !added) {
            return added;
        }
    }

    for (const CollisionBox& box : collision.boxes) {
        BodyShapeElement element = BodyShapeElement::Box(box.size * 0.5);
        element.center = box.center;
        element.rotation = box.rotation.ToQuaternion();
        if (auto added = out.TryPushBack(WithShapeFlags(element, box)); !added) {
            return added;
        }
    }

    // 캡슐 반높이는 반구 포함이다(UE FKSphylElem — Length/2 + Radius).
    for (const CollisionCapsule& capsule : collision.capsules) {
        const double radius = static_cast<double>(capsule.radius);
        BodyShapeElement element =
            BodyShapeElement::Capsule(radius, static_cast<double>(capsule.length) * 0.5 + radius);
        element.center = capsule.center;
        element.rotation = capsule.rotation.ToQuaternion();
        if (auto added = out.TryPushBack(WithShapeFlags(element, capsule)); !added) {
            return added;
        }
    }

    // 테이퍼드 캡슐 반높이는 (Length + Radius0 + Radius1)/2다(7.1.21절).
    for (const CollisionTaperedCapsule& tapered : collision.taperedCapsules) {
        const double radius0 = static_cast<double>(tapered.radius0);
        const double radius1 = static_cast<double>(tapered.radius1);
        BodyShapeElement element = BodyShapeElement::TaperedCapsule(
            radius0, radius1, (static_cast<double>(tapered.length) + radius0 + radius1) * 0.5);
        element.center = tapered.center;
        element.rotation = tapered.rotation.ToQuaternion();
        if (auto added = out.TryPushBack(WithShapeFlags(element, tapered)); !added) {
            return added;
        }
    }

    // 원기둥(Rocks 추가 — CylinderShape 4.5절 CY2): length는 끝면 사이 전체 길이다.
    for (const CollisionCylinder& cylinder : collision.cylinders) {
        BodyShapeElement element = BodyShapeElement::Cylinder(
            static_cast<double>(cylinder.radius), static_cast<double>(cylinder.length) * 0.5);
        element.center = cylinder.center;
        element.rotation = cylinder.rotation.ToQuaternion();
        if (auto added = out.TryPushBack(WithShapeFlags(element, cylinder)); !added) {
            return added;
        }
    }

    for (usize index = 0; index < collision.convexes.Size(); ++index) {
        const CollisionConvex& convex = collision.convexes[index];
        SharedPtr<CookedShape> shape;
        if (hasCooked) {
            shape = cookedConvexes[index];
        }

        if constexpr (RuntimeConvexHulls) {
            if (auto read =
                    ReadConvexElement(convex, index, *package, Move(shape), category, source, out);
                !read) {
                return read;
            }
        } else if (shape) {
            if (auto added = out.TryPushBack(
                    WithShapeFlags(BodyShapeElement::CookedConvex(Move(shape)), convex));
                !added) {
                return added;
            }
        }
    }

    deferredConvexes = collision.convexes.Size() - convexes;
    return Result<void>::Success();
}

} // namespace rocks

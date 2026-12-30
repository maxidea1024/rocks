#include <MeshTools/Collision/CollisionClip.h>

#include "../Import/StagedBulk.h"

#include <AssetDatabase/EditorPackageSet.h>
#include <AssetRuntime/MemoryBulkSource.h>
#include <AssetRuntime/Package.h>
#include <Base/InitializerList.h>
#include <Core/Move.h>

namespace rocks {

namespace collision_clip_file {

namespace {

// 종류마다 부르기다. use(kind, 배열의 멤버 포인터)는 성공이면 이어 간다.
template <typename Use>
Result<void> ForEachKind(const Use& use) noexcept {
    Result<void> used = use(SimpleCollisionShapeKind::Sphere, &SimpleCollision::spheres);
    if (used) {
        used = use(SimpleCollisionShapeKind::Box, &SimpleCollision::boxes);
    }

    if (used) {
        used = use(SimpleCollisionShapeKind::Capsule, &SimpleCollision::capsules);
    }

    if (used) {
        used = use(SimpleCollisionShapeKind::TaperedCapsule, &SimpleCollision::taperedCapsules);
    }

    if (used) {
        used = use(SimpleCollisionShapeKind::Cylinder, &SimpleCollision::cylinders);
    }

    return used ? use(SimpleCollisionShapeKind::Convex, &SimpleCollision::convexes) : Move(used);
}

Result<void> CopyConvex(const CollisionConvex& convex, const Package& package,
                        CollisionClip& out) noexcept {
    ConvexGeometry geometry(out.convexes.GetAllocator());
    if (auto loaded = LoadConvexGeometry(convex, package, geometry); !loaded) {
        return loaded;
    }

    if (auto pushed = out.convexes.TryPushBack(Move(geometry)); !pushed) {
        return pushed;
    }

    if (auto pushed = out.shapes.convexes.TryPushBack(convex); !pushed) {
        return pushed;
    }

    // 원래 패키지의 참조는 남기지 않는다.
    CollisionConvex& copied = out.shapes.convexes[out.shapes.convexes.Size() - 1];
    copied.vertices = {};
    copied.indices = {};
    return Result<void>::Success();
}

Result<void> CopyShape(const SimpleCollision& collision, const Package& package,
                       const CollisionShapeRef& shape, CollisionClip& out) noexcept {
    switch (shape.kind) {
    case SimpleCollisionShapeKind::Sphere:
        return out.shapes.spheres.TryPushBack(collision.spheres[shape.index]);
    case SimpleCollisionShapeKind::Box:
        return out.shapes.boxes.TryPushBack(collision.boxes[shape.index]);
    case SimpleCollisionShapeKind::Capsule:
        return out.shapes.capsules.TryPushBack(collision.capsules[shape.index]);
    case SimpleCollisionShapeKind::TaperedCapsule:
        return out.shapes.taperedCapsules.TryPushBack(collision.taperedCapsules[shape.index]);
    case SimpleCollisionShapeKind::Cylinder:
        return out.shapes.cylinders.TryPushBack(collision.cylinders[shape.index]);
    case SimpleCollisionShapeKind::Convex:
        return CopyConvex(collision.convexes[shape.index], package, out);
    case SimpleCollisionShapeKind::None:
        break;
    }

    return Result<void>::Failure(ErrorCode::InvalidArgument);
}

void Clear(CollisionClip& clip) noexcept {
    clip.shapes = SimpleCollision(clip.convexes.GetAllocator());
    clip.convexes.Clear();
}

} // namespace

} // namespace collision_clip_file

using namespace collision_clip_file;

Result<void> CopyCollisionShapes(const SimpleCollision& collision, const Package& package,
                                 Span<const CollisionShapeRef> shapes,
                                 CollisionClip& out) noexcept {
    CollisionClip clip(out.convexes.GetAllocator());
    Clear(out);
    for (const CollisionShapeRef& shape : shapes) {
        if (!HasCollisionShape(collision, shape)) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        if (auto copied = CopyShape(collision, package, shape, clip); !copied) {
            return copied;
        }
    }

    out = Move(clip);
    return Result<void>::Success();
}

Result<void> CopyCollision(const SimpleCollision& collision, const Package& package,
                           CollisionClip& out) noexcept {
    Array<CollisionShapeRef> shapes(out.convexes.GetAllocator());
    const Result<void> listed = ForEachKind(
        [&collision, &shapes](SimpleCollisionShapeKind kind, auto member) noexcept -> Result<void> {
            for (usize index = 0; index < (collision.*member).Size(); ++index) {
                if (auto pushed = shapes.TryPushBack({kind, static_cast<uint32>(index)}); !pushed) {
                    return pushed;
                }
            }

            return Result<void>::Success();
        });
    if (!listed) {
        Clear(out);
        return Result<void>::Failure(listed.Error());
    }

    return CopyCollisionShapes(collision, package, shapes.View(), out);
}

Result<void> StageCollisionClip(CollisionClip& clip, EditorPackageSet& packages,
                                AssetId id) noexcept {
    if (clip.shapes.convexes.Size() != clip.convexes.Size()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    Allocator& allocator = clip.convexes.GetAllocator();
    for (usize index = 0; index < clip.convexes.Size(); ++index) {
        // 참조 둘을 모두 옮긴 뒤에만 clip에 쓴다.
        MemoryBulkSource bulk(allocator);
        CollisionConvex staged = clip.shapes.convexes[index];
        Result<void> moved = StoreConvexGeometry(clip.convexes[index], bulk, staged);
        if (moved) {
            moved = StageBulkRef(packages, id, bulk, staged.vertices, allocator);
        }

        if (moved) {
            moved = StageBulkRef(packages, id, bulk, staged.indices, allocator);
            if (!moved) {
                (void)packages.UnstageBulk(id, staged.vertices);
            }
        }

        if (!moved) {
            UnstageCollisionClip(clip, packages, id);
            return moved;
        }

        clip.shapes.convexes[index] = staged;
    }

    return Result<void>::Success();
}

void UnstageCollisionClip(CollisionClip& clip, EditorPackageSet& packages, AssetId id) noexcept {
    for (CollisionConvex& convex : clip.shapes.convexes) {
        for (BulkDataRef* ref : {&convex.vertices, &convex.indices}) {
            if (!ref->IsEmpty()) {
                (void)packages.UnstageBulk(id, *ref);
                *ref = {};
            }
        }
    }
}

Result<void> AppendCollisionClip(SimpleCollision& collision, const CollisionClip& clip,
                                 Array<CollisionShapeRef>* added) noexcept {
    const SimpleCollision& shapes = clip.shapes;
    if (collision.ElementCount() + shapes.ElementCount() > CollisionMaxElements) {
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    // 자리를 모두 잡은 뒤에 더하므로 실패하면 그대로다.
    Result<void> reserved = added != nullptr
                                ? added->TryReserve(added->Size() + shapes.ElementCount())
                                : Result<void>::Success();
    if (reserved) {
        reserved = ForEachKind([&](SimpleCollisionShapeKind, auto member) noexcept {
            return (collision.*member)
                .TryReserve((collision.*member).Size() + (shapes.*member).Size());
        });
    }

    if (!reserved) {
        return reserved;
    }

    return ForEachKind([&](SimpleCollisionShapeKind kind, auto member) noexcept {
        for (const auto& shape : shapes.*member) {
            if (added != nullptr) {
                (void)added->TryPushBack({kind, static_cast<uint32>((collision.*member).Size())});
            }

            (void)(collision.*member).TryPushBack(shape);
        }

        return Result<void>::Success();
    });
}

} // namespace rocks

// 편집 메시의 단순 충돌 형상이다(Docs/Design/DynamicMesh 6.5절).
#include "DynamicMeshSimpleShapes.h"

#include <Core/Move.h>
#include <DynamicMeshFramework/DynamicMeshSimpleCollision.generated.h>
#include <ProceduralMesh/RuntimeCollisionConvex.h>
#include <WorldIntegration/Physics/SimpleShapeElements.h>

namespace rocks::detail {
namespace {

template <class Shape>
bool AreShapesValid(const Array<Shape>& shapes) noexcept {
    for (const Shape& shape : shapes) {
        if (!IsValidCollisionShape(shape)) {
            return false;
        }
    }

    return true;
}

template <class Shape>
bool HasValidShape(const Array<Shape>& shapes) noexcept {
    for (const Shape& shape : shapes) {
        if (IsValidCollisionShape(shape)) {
            return true;
        }
    }

    return false;
}

template <class Shape>
Result<void> AppendValidShapes(const Array<Shape>& shapes, Array<BodyShapeElement>& out,
                               usize& skipped) noexcept {
    for (const Shape& shape : shapes) {
        if (!IsValidCollisionShape(shape)) {
            ++skipped;
        } else if (auto added = out.TryPushBack(MakeBodyShapeElement(shape)); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> AppendUsableConvexes(const Array<ProceduralCollisionConvex>& convexes,
                                  Array<BodyShapeElement>& out, usize& skipped) noexcept {
    for (const ProceduralCollisionConvex& convex : convexes) {
        if (!IsUsableCollisionConvex(convex.points.View())) {
            ++skipped;
            continue;
        }

        auto hull = MakeCollisionConvexElement(convex.points.View(), out.GetAllocator());
        if (!hull) {
            return Result<void>::Failure(hull.Error());
        }

        if (auto added = out.TryPushBack(Move(hull.Value())); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

} // namespace

Result<void> CheckSimpleShapes(const DynamicMeshSimpleCollision& shapes) noexcept {
    if (shapes.ShapeCount() > DynamicMeshSimpleCollision::MaxShapes) {
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    if (!AreShapesValid(shapes.spheres) || !AreShapesValid(shapes.boxes) ||
        !AreShapesValid(shapes.capsules) || !AreShapesValid(shapes.taperedCapsules) ||
        !AreShapesValid(shapes.cylinders)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    for (const ProceduralCollisionConvex& convex : shapes.convexes) {
        if (!IsUsableCollisionConvex(convex.points.View())) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    return Result<void>::Success();
}

bool HasUsableShape(const DynamicMeshSimpleCollision& shapes) noexcept {
    if (HasValidShape(shapes.spheres) || HasValidShape(shapes.boxes) ||
        HasValidShape(shapes.capsules) || HasValidShape(shapes.taperedCapsules) ||
        HasValidShape(shapes.cylinders)) {
        return true;
    }

    for (const ProceduralCollisionConvex& convex : shapes.convexes) {
        if (IsUsableCollisionConvex(convex.points.View())) {
            return true;
        }
    }

    return false;
}

Result<void> CopySimpleShapes(const DynamicMeshSimpleCollision& from,
                              DynamicMeshSimpleCollision& to) noexcept {
    DynamicMeshSimpleCollision copy(to.spheres.GetAllocator());
    if (auto copied = copy.spheres.TryAppend(from.spheres.View()); !copied) {
        return copied;
    }

    if (auto copied = copy.boxes.TryAppend(from.boxes.View()); !copied) {
        return copied;
    }

    if (auto copied = copy.capsules.TryAppend(from.capsules.View()); !copied) {
        return copied;
    }

    if (auto copied = copy.taperedCapsules.TryAppend(from.taperedCapsules.View()); !copied) {
        return copied;
    }

    if (auto copied = copy.cylinders.TryAppend(from.cylinders.View()); !copied) {
        return copied;
    }

    for (const ProceduralCollisionConvex& convex : from.convexes) {
        ProceduralCollisionConvex points(copy.convexes.GetAllocator());
        if (auto copied = points.points.TryAppend(convex.points.View()); !copied) {
            return copied;
        }

        if (auto added = copy.convexes.TryPushBack(Move(points)); !added) {
            return added;
        }
    }

    to = Move(copy);
    return Result<void>::Success();
}

Result<usize> AppendSimpleShapes(const DynamicMeshSimpleCollision& shapes,
                                 Array<BodyShapeElement>& out) noexcept {
    usize skipped = 0;
    if (auto added = AppendValidShapes(shapes.spheres, out, skipped); !added) {
        return Result<usize>::Failure(added.Error());
    }

    if (auto added = AppendValidShapes(shapes.boxes, out, skipped); !added) {
        return Result<usize>::Failure(added.Error());
    }

    if (auto added = AppendValidShapes(shapes.capsules, out, skipped); !added) {
        return Result<usize>::Failure(added.Error());
    }

    if (auto added = AppendValidShapes(shapes.taperedCapsules, out, skipped); !added) {
        return Result<usize>::Failure(added.Error());
    }

    if (auto added = AppendValidShapes(shapes.cylinders, out, skipped); !added) {
        return Result<usize>::Failure(added.Error());
    }

    if (auto added = AppendUsableConvexes(shapes.convexes, out, skipped); !added) {
        return Result<usize>::Failure(added.Error());
    }

    return Result<usize>::Success(skipped);
}

} // namespace rocks::detail

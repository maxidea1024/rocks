#include <WorldIntegration/Physics/SimpleCollisionShapes.h>

#include <Core/Move.h>
#include <WorldIntegration/Physics/SimpleShapeElements.h>

#include "SimpleCollisionElements.h"

// 단순 충돌을 원소로 바꾼다(헤더 설명 참고).
namespace rocks {

namespace {

// 형상마다 원소를 붙인다. 부르는 쪽이 용량을 앞에서 잡으므로 추가는 실패하지 않는다.
template <class Shape>
void AppendShapes(const Array<Shape>& shapes, Array<BodyShapeElement>& out) noexcept {
    for (const Shape& shape : shapes) {
        (void)out.TryPushBack(MakeBodyShapeElement(shape));
    }
}

} // namespace

Result<void> AppendPrimitiveCollisionShapes(const SimpleCollision& collision,
                                            Array<BodyShapeElement>& out) noexcept {
    const usize count = collision.ElementCount() - collision.convexes.Size();
    if (auto reserved = out.TryEnsureCapacity(out.Size() + count); !reserved) {
        return reserved;
    }

    AppendShapes(collision.spheres, out);
    AppendShapes(collision.boxes, out);
    AppendShapes(collision.capsules, out);
    AppendShapes(collision.taperedCapsules, out);
    AppendShapes(collision.cylinders, out);
    return Result<void>::Success();
}

Result<void> AppendConvexCollisionShapes(const SimpleCollision& collision,
                                         Span<const SharedPtr<ConvexHullPoints>> points,
                                         Array<BodyShapeElement>& out) noexcept {
    if (points.Size() != collision.convexes.Size()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    for (const SharedPtr<ConvexHullPoints>& hull : points) {
        if (!hull) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    if (auto reserved = out.TryEnsureCapacity(out.Size() + points.Size()); !reserved) {
        return reserved;
    }

    for (usize index = 0; index < points.Size(); ++index) {
        // 용량을 앞에서 잡았으므로 실패하지 않는다.
        (void)out.TryPushBack(
            WithShapeFlags(BodyShapeElement::Convex(points[index]), collision.convexes[index]));
    }

    return Result<void>::Success();
}

} // namespace rocks

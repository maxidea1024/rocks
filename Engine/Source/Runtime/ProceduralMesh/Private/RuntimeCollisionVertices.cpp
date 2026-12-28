#include "RuntimeCollisionVertices.h"

#include <Core/Move.h>

namespace rocks::detail {

Result<SharedPtr<RuntimeCollisionShape>> WithVertices(const RuntimeCollisionShape& shape,
                                                      Span<const Vec3d> vertices,
                                                      Allocator& allocator) noexcept {
    using ShapeResult = Result<SharedPtr<RuntimeCollisionShape>>;
    const TriangleMeshData& before = *shape.Triangles();
    auto mesh = SharedPtr<TriangleMeshData>::TryMake(allocator, allocator);
    if (!mesh) {
        return ShapeResult::Failure(mesh.Error());
    }
    if (auto copied = mesh.Value()->vertices.TryAppend(vertices); !copied) {
        return ShapeResult::Failure(copied.Error());
    }
    if (auto copied = mesh.Value()->indices.TryAppend(before.indices.View()); !copied) {
        return ShapeResult::Failure(copied.Error());
    }
    if (auto copied = mesh.Value()->materialSlots.TryAppend(before.materialSlots.View()); !copied) {
        return ShapeResult::Failure(copied.Error());
    }

    auto made = SharedPtr<RuntimeCollisionShape>::TryMake(allocator, allocator);
    if (!made) {
        return made;
    }
    if (auto copied = made.Value()->elements.TryAppend(shape.elements.View()); !copied) {
        return ShapeResult::Failure(copied.Error());
    }

    if (auto copied = made.Value()->faceIds.TryAppend(shape.faceIds.View()); !copied) {
        return ShapeResult::Failure(copied.Error());
    }

    made.Value()->faceVersion = shape.faceVersion;
    made.Value()->slotCount = shape.slotCount;
    BodyShapeElement& element = made.Value()->elements.Last();
    element.triangles = Move(mesh.Value());
    // 앞 정점으로 만든 것이다.
    element.prepared.Reset();
    return made;
}

} // namespace rocks::detail

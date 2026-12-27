#include "ProceduralCollisionShape.h"

#include <Core/Move.h>

namespace rocks::detail {

Result<SharedPtr<ProceduralCollisionShape>> WithVertices(const ProceduralCollisionShape& shape,
                                                         Span<const Vec3d> vertices,
                                                         Allocator& allocator) noexcept {
    using ShapeResult = Result<SharedPtr<ProceduralCollisionShape>>;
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

    auto made = SharedPtr<ProceduralCollisionShape>::TryMake(allocator, allocator);
    if (!made) {
        return made;
    }
    if (auto copied = made.Value()->elements.TryAppend(shape.elements.View()); !copied) {
        return ShapeResult::Failure(copied.Error());
    }

    made.Value()->sectionCount = shape.sectionCount;
    BodyShapeElement& element = made.Value()->elements.Last();
    element.triangles = Move(mesh.Value());
    // 앞 정점으로 만든 것이다.
    element.prepared.Reset();
    return made;
}

} // namespace rocks::detail

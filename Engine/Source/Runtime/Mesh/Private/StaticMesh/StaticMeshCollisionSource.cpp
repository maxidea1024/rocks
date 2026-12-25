// 정적 메시 충돌 원천 함수(Docs/Design/PhysicsModule 7.1.30절 PH6e3b).
#include <Mesh/StaticMesh/StaticMeshCollisionSource.h>

#include <Base/NumericLimits.h>

#include "StaticMeshLodReader.h"

namespace rocks {

namespace {

// 삼각형 하나의 index 수다.
constexpr usize IndicesPerTriangle = 3;

} // namespace

bool StaticMeshUsesComplexTriangles(CollisionComplexity complexity,
                                    const SimpleCollision& collision) noexcept {
    const usize simpleShapes = collision.spheres.Size() + collision.boxes.Size() +
                               collision.capsules.Size() + collision.taperedCapsules.Size() +
                               collision.convexes.Size();
    return ResolveCollisionComplexity(complexity) != CollisionComplexity::SimpleAsComplex ||
           simpleShapes == 0;
}

bool ConvexBakeUsesIdentity(const Transform& transform) noexcept {
    return !transform.IsValid();
}

Result<void> BakeConvexPoints(const CollisionConvex& convex, const ConvexGeometry& geometry,
                              Array<Vec3d>& out, bool& identityUsed) noexcept {
    out.Clear();
    Transform transform = convex.transform;
    identityUsed = ConvexBakeUsesIdentity(transform);
    if (identityUsed) {
        transform = Transform::Identity();
    }

    if (auto reserved = out.TryReserve(geometry.vertices.Size()); !reserved) {
        return reserved;
    }

    for (const Vec3d& vertex : geometry.vertices) {
        // 용량을 앞에서 잡았으므로 실패하지 않는다.
        (void)out.TryPushBack(transform.TransformPoint(vertex));
    }

    return Result<void>::Success();
}

uint32 StaticMeshCollisionLod(int32 lodForCollision, usize lodCount) noexcept {
    const auto lastLod = static_cast<uint32>(lodCount - 1);
    if (lodForCollision <= 0) {
        return 0;
    }

    const auto requested = static_cast<uint32>(lodForCollision);
    return requested > lastLod ? lastLod : requested;
}

usize StaticMeshCollisionTriangleCount(const StaticMeshRenderLod& lod) noexcept {
    usize count = 0;
    for (const MeshRenderSection& section : lod.sections) {
        if (section.enableCollision) {
            count += section.triangleCount;
        }
    }

    return count;
}

Result<void> ExtractStaticMeshCollisionTriangles(const StaticMeshRenderLod& lod,
                                                 Span<const uint8> data, Array<Vec3d>& vertices,
                                                 Array<uint32>& indices,
                                                 Array<uint16>* slots) noexcept {
    vertices.Clear();
    indices.Clear();
    if (slots != nullptr) {
        slots->Clear();
        if (auto reserved = slots->TryReserve(StaticMeshCollisionTriangleCount(lod)); !reserved) {
            return reserved;
        }
    }

    if (auto reserved = vertices.TryReserve(lod.vertexCount); !reserved) {
        return reserved;
    }

    if (auto reserved =
            indices.TryReserve(StaticMeshCollisionTriangleCount(lod) * IndicesPerTriangle);
        !reserved) {
        return reserved;
    }

    const mesh_render_lod::LodReader reader(lod, data);
    for (uint32 vertex = 0; vertex < lod.vertexCount; ++vertex) {
        // 용량을 앞에서 잡았으므로 실패하지 않는다.
        (void)vertices.TryPushBack(Vec3d(reader.Position(vertex)));
    }

    for (const MeshRenderSection& section : lod.sections) {
        if (!section.enableCollision) {
            continue;
        }

        if (slots != nullptr && section.materialIndex > NumericLimits<uint16>::Max()) {
            return Result<void>::Failure(ErrorCode::CorruptData);
        }

        for (uint32 triangle = 0; triangle < section.triangleCount; ++triangle) {
            if (slots != nullptr) {
                // 용량을 앞에서 잡았으므로 실패하지 않는다.
                (void)slots->TryPushBack(static_cast<uint16>(section.materialIndex));
            }

            const usize first =
                section.firstIndex + static_cast<usize>(triangle) * IndicesPerTriangle;
            // 용량을 앞에서 잡았으므로 실패하지 않는다.
            (void)indices.TryPushBack(reader.Index(first + 1));
            (void)indices.TryPushBack(reader.Index(first));
            (void)indices.TryPushBack(reader.Index(first + 2));
        }
    }

    return Result<void>::Success();
}

} // namespace rocks

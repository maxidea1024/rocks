#include "DynamicMeshCollisionFaces.h"

#include "CornerUv.h"

#include <Base/NumericLimits.h>
#include <Core/Math/MathUtility.h>
#include <DynamicMesh/MeshAttributes.h>
#include <ProceduralMesh/RuntimeCollisionConvex.h>
#include <WorldIntegration/Components/MeshComponent.h>

namespace rocks::detail {
namespace {

// 메시가 쓰는 번호가 컴포넌트의 슬롯보다 많으면 마지막 슬롯이다.
constexpr uint32 LastSlot = static_cast<uint32>(MeshComponent::MaxMaterialSlots) - 1;
static_assert(LastSlot <= NumericLimits<uint16>::Max(), "a material slot must fit in a face");

// 충돌 면의 모서리마다 메시 삼각형의 어느 코너인지다. 물리는 렌더와 앞면 차례가 반대다
// (TriangleMeshData 설명).
constexpr uint32 CollisionCorners[TriangleMeshIndicesPerTriangle] = {0, 2, 1};

bool IsCollisionFace(const DynamicMesh& mesh, uint32 triangle) noexcept {
    const MeshIndexTriple corners = mesh.TriangleVertices(triangle);
    return HasCollisionArea(mesh.Position(corners[0]), mesh.Position(corners[1]),
                            mesh.Position(corners[2]));
}

uint16 SlotOf(const MeshTriangleLayer* materials, uint32 triangle) noexcept {
    const uint32 material = materials != nullptr ? materials->Get(triangle) : 0;
    return static_cast<uint16>(math::Min(material, LastSlot));
}

usize CountCollisionFaces(const DynamicMesh& mesh) noexcept {
    usize count = 0;
    for (const uint32 triangle : mesh.Triangles()) {
        count += IsCollisionFace(mesh, triangle) ? 1 : 0;
    }

    return count;
}

// 정점 번호마다 AppendCollisionPoints가 놓은 자리다. 빈 번호의 값은 뜻이 없다.
Result<void> MapVertices(const DynamicMesh& mesh, Array<uint32>& places) noexcept {
    if (auto resized = places.TryResize(mesh.VertexIdLimit()); !resized) {
        return resized;
    }

    uint32 place = 0;
    for (const uint32 vertex : mesh.Vertices()) {
        places[vertex] = place++;
    }

    return Result<void>::Success();
}

} // namespace

Result<void> AppendCollisionPoints(const DynamicMesh& mesh, Array<Vec3d>& vertices) noexcept {
    const usize count = vertices.Size() + mesh.VertexCount();
    if (count > NumericLimits<uint32>::Max()) {
        return Result<void>::Failure(ErrorCode::Overflow);
    }

    if (auto reserved = vertices.TryReserve(count); !reserved) {
        return reserved;
    }

    for (const uint32 vertex : mesh.Vertices()) {
        // 자리를 앞에서 잡았으므로 실패하지 않는다.
        (void)vertices.TryPushBack(mesh.Position(vertex));
    }

    return Result<void>::Success();
}

Result<void> BuildCollisionFaces(const DynamicMesh& mesh, TriangleMeshData& out,
                                 Array<uint32>& faceIds) noexcept {
    const usize count = CountCollisionFaces(mesh);
    if (count == 0) {
        return Result<void>::Success();
    }

    if (auto appended = AppendCollisionPoints(mesh, out.vertices); !appended) {
        return appended;
    }

    Array<uint32> places(faceIds.GetAllocator());
    if (auto mapped = MapVertices(mesh, places); !mapped) {
        return mapped;
    }

    if (auto reserved = out.indices.TryReserve(count * TriangleMeshIndicesPerTriangle); !reserved) {
        return reserved;
    }

    if (auto reserved = out.materialSlots.TryReserve(count); !reserved) {
        return reserved;
    }

    if (auto reserved = faceIds.TryReserve(count); !reserved) {
        return reserved;
    }

    const MeshTriangleLayer* const materials = mesh.Attributes().MaterialIds();
    for (const uint32 triangle : mesh.Triangles()) {
        if (!IsCollisionFace(mesh, triangle)) {
            continue;
        }

        const MeshIndexTriple corners = mesh.TriangleVertices(triangle);
        // 자리를 앞에서 잡았으므로 실패하지 않는다.
        for (const uint32 corner : CollisionCorners) {
            (void)out.indices.TryPushBack(places[corners[corner]]);
        }

        (void)out.materialSlots.TryPushBack(SlotOf(materials, triangle));
        (void)faceIds.TryPushBack(triangle);
    }

    return Result<void>::Success();
}

bool HasSameCollisionFaces(const DynamicMesh& mesh, const TriangleMeshData& faces,
                           Span<const uint32> faceIds) noexcept {
    const MeshTriangleLayer* const materials = mesh.Attributes().MaterialIds();
    usize face = 0;
    for (const uint32 triangle : mesh.Triangles()) {
        if (!IsCollisionFace(mesh, triangle)) {
            continue;
        }

        if (face == faceIds.Size() || faceIds[face] != triangle ||
            faces.materialSlots[face] != SlotOf(materials, triangle)) {
            return false;
        }

        ++face;
    }

    return face == faceIds.Size();
}

Result<void> BuildCollisionUvs(const DynamicMesh& mesh, Span<const uint32> faceIds,
                               TriangleUvData& out) noexcept {
    const MeshAttributes& attributes = mesh.Attributes();
    const uint32 layers = attributes.UvLayerCount();
    const usize count = faceIds.Size() * TriangleMeshIndicesPerTriangle * layers;
    if (auto reserved = out.uvs.TryReserve(count); !reserved) {
        return reserved;
    }

    out.channelCount = layers;
    out.triangleCount = static_cast<uint32>(faceIds.Size());
    for (uint32 layer = 0; layer < layers; ++layer) {
        for (const uint32 triangle : faceIds) {
            for (const uint32 corner : CollisionCorners) {
                // 자리를 앞에서 잡았으므로 실패하지 않는다.
                (void)out.uvs.TryPushBack(CornerUv(attributes.UvLayer(layer), triangle, corner));
            }
        }
    }

    return Result<void>::Success();
}

bool HasSameCollisionUvs(const DynamicMesh& mesh, Span<const uint32> faceIds,
                         const TriangleUvData& uvs) noexcept {
    const MeshAttributes& attributes = mesh.Attributes();
    if (uvs.channelCount != attributes.UvLayerCount() || uvs.triangleCount != faceIds.Size()) {
        return false;
    }

    // BuildCollisionUvs가 놓은 차례다.
    usize place = 0;
    for (uint32 layer = 0; layer < uvs.channelCount; ++layer) {
        for (const uint32 triangle : faceIds) {
            for (const uint32 corner : CollisionCorners) {
                if (uvs.uvs[place++] != CornerUv(attributes.UvLayer(layer), triangle, corner)) {
                    return false;
                }
            }
        }
    }

    return true;
}

bool IsFaceInPlace(const DynamicMesh& mesh, const RuntimeCollisionShape& shape,
                   usize face) noexcept {
    const TriangleMeshData* const faces = shape.Triangles();
    if (faces == nullptr) {
        return false;
    }

    const Span<const Vec3d> points =
        shape.movedVertices.IsEmpty() ? faces->vertices.View() : shape.movedVertices.View();
    const usize first = face * TriangleMeshIndicesPerTriangle;
    const MeshIndexTriple corners = mesh.TriangleVertices(shape.faceIds[face]);
    // BuildCollisionFaces가 놓은 차례다.
    for (usize place = 0; place < TriangleMeshIndicesPerTriangle; ++place) {
        if (points[faces->indices[first + place]] !=
            mesh.Position(corners[CollisionCorners[place]])) {
            return false;
        }
    }

    return true;
}

} // namespace rocks::detail

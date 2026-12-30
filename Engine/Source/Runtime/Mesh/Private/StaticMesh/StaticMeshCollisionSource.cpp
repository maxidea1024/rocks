// 정적 메시 충돌 원천 함수(Docs/Design/PhysicsModule 7.1.30절 PH6e3b).
#include <Mesh/StaticMesh/StaticMeshCollisionSource.h>

#include <Base/NumericLimits.h>
#include <Core/Encoding/ByteReader.h>
#include <Core/Encoding/ByteWriter.h>
#include <Mesh/StaticMesh/StaticMeshLightmapRestrictions.h>
#include <MeshSource/MeshSourceTypes.h>

#include "../Common/MeshLodReader.h"

namespace rocks {

namespace {

// 삼각형 하나의 index 수다.
constexpr usize IndicesPerTriangle = 3;
// 쿠킹 bulk에서 UV 하나의 byte 수다.
constexpr usize UvBytes = 2 * sizeof(float);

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
                                                 Array<uint32>& indices, Array<uint16>* slots,
                                                 Array<Vec2>* cornerUvs) noexcept {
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

    const uint32 channels =
        cornerUvs != nullptr ? StaticMeshRenderLodTexCoordCount(lod) : uint32{0};
    if (cornerUvs != nullptr) {
        cornerUvs->Clear();
        if (auto reserved = cornerUvs->TryReserve(StaticMeshCollisionTriangleCount(lod) *
                                                  IndicesPerTriangle * channels);
            !reserved) {
            return reserved;
        }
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

    for (uint32 channel = 0; channel < channels; ++channel) {
        for (const uint32 vertex : indices) {
            // 용량을 앞에서 잡았으므로 실패하지 않는다.
            (void)cornerUvs->TryPushBack(
                mesh_render_lod::ReadTexCoord(lod, data.Data(), channel, vertex));
        }
    }

    return Result<void>::Success();
}

Result<void> EncodeTriangleUvs(Span<const Vec2> uvs, Array<uint8>& out) noexcept {
    out.Clear();
    if (auto reserved = out.TryReserve(uvs.Size() * UvBytes); !reserved) {
        return reserved;
    }

    ByteWriter writer(out);
    for (const Vec2& uv : uvs) {
        writer.WriteF32LE(uv.x);
        writer.WriteF32LE(uv.y);
    }

    return writer.Status();
}

Result<void> DecodeTriangleUvs(Span<const uint8> bytes, uint32 channelCount,
                               Array<Vec2>& out) noexcept {
    out.Clear();
    if (channelCount == 0 || channelCount > MeshMaxTexCoords || bytes.IsEmpty() ||
        bytes.Size() % (UvBytes * IndicesPerTriangle * channelCount) != 0) {
        return Result<void>::Failure(ErrorCode::CorruptData);
    }

    const usize count = bytes.Size() / UvBytes;
    if (auto reserved = out.TryReserve(count); !reserved) {
        return reserved;
    }

    ByteReader reader(bytes);
    for (usize index = 0; index < count; ++index) {
        Vec2 uv;
        uv.x = reader.ReadF32LE();
        uv.y = reader.ReadF32LE();
        // 용량을 앞에서 잡았으므로 실패하지 않는다.
        (void)out.TryPushBack(uv);
    }

    return Result<void>::Success();
}

} // namespace rocks

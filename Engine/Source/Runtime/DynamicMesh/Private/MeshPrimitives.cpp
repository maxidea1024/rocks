// 기본 도형의 메시다(Docs/Design/DynamicMesh 6.6절).
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <DynamicMesh/MeshAttributes.h>
#include <DynamicMesh/MeshPrimitives.h>

namespace rocks {
namespace {

constexpr uint32 CubeCorners = 8;
constexpr uint32 CubeTriangles = 12;
constexpr uint32 FaceCorners = 4;

struct CubeFace {
    uint32 corners[FaceCorners];
    Vec3 normal;
};

// 면마다 바깥에서 본 네 꼭짓점이다(UE IndexUtil::BoxFaces·BoxFaceNormals).
constexpr CubeFace CubeFaces[] = {
    {{0, 1, 2, 3}, Vec3(0.0f, 0.0f, -1.0f)}, {{5, 4, 7, 6}, Vec3(0.0f, 0.0f, 1.0f)},
    {{4, 0, 3, 7}, Vec3(-1.0f, 0.0f, 0.0f)}, {{1, 5, 6, 2}, Vec3(1.0f, 0.0f, 0.0f)},
    {{4, 5, 1, 0}, Vec3(0.0f, -1.0f, 0.0f)}, {{3, 2, 6, 7}, Vec3(0.0f, 1.0f, 0.0f)}};

constexpr Vec2 FaceUvs[FaceCorners] = {Vec2(0.0f, 0.0f), Vec2(1.0f, 0.0f), Vec2(1.0f, 1.0f),
                                       Vec2(0.0f, 1.0f)};

// 꼭짓점 corner의 위치다(UE FOrientedBox3::GetCorner).
Vec3d CubeCorner(uint32 corner, double half) noexcept {
    const uint32 around = corner % FaceCorners;
    return Vec3d(around == 1 || around == 2 ? half : -half, around >= 2 ? half : -half,
                 corner >= FaceCorners ? half : -half);
}

Result<void> AddCubeFace(DynamicMesh& mesh, const CubeFace& face, uint32 group) noexcept {
    MeshAttributes& attributes = mesh.Attributes();
    uint32 uvs[FaceCorners];
    uint32 normals[FaceCorners];
    for (uint32 corner = 0; corner < FaceCorners; ++corner) {
        const auto uv = attributes.UvLayer(0)->AddElement(FaceUvs[corner]);
        const auto normal = attributes.Normals()->AddElement(face.normal);
        if (!uv || !normal) {
            return Result<void>::Failure(uv ? normal.Error() : uv.Error());
        }

        uvs[corner] = uv.Value();
        normals[corner] = normal.Value();
    }

    for (uint32 second = 1; second + 1 < FaceCorners; ++second) {
        uint32 triangle = InvalidMeshId;
        const MeshEditStatus added = mesh.AddTriangle(
            {face.corners[0], face.corners[second], face.corners[second + 1]}, triangle);
        if (added != MeshEditStatus::Ok) {
            return Result<void>::Failure(ToErrorCode(added));
        }

        // 자리는 메시와 함께 잡혔고 원소와 삼각형은 방금 만들었으므로 거부되지 않는다.
        (void)attributes.UvLayer(0)->SetTriangle(triangle, {uvs[0], uvs[second], uvs[second + 1]});
        (void)attributes.Normals()->SetTriangle(triangle,
                                                {normals[0], normals[second], normals[second + 1]});
        (void)attributes.GroupLayer(0)->Set(triangle, group);
    }

    return Result<void>::Success();
}

} // namespace

Result<void> EnableStandardLayers(DynamicMesh& mesh) noexcept {
    MeshAttributes& attributes = mesh.Attributes();
    if (attributes.UvLayerCount() == 0) {
        if (auto enabled = attributes.SetUvLayerCount(1); !enabled) {
            return enabled;
        }
    }

    if (attributes.GroupLayerCount() == 0) {
        if (auto enabled = attributes.SetGroupLayerCount(1); !enabled) {
            return enabled;
        }
    }

    if (auto enabled = attributes.EnableNormals(); !enabled) {
        return enabled;
    }

    return attributes.EnableMaterialIds();
}

Result<void> BuildCubeMesh(DynamicMesh& mesh, double size) noexcept {
    if (!math::IsFinite(size) || size <= 0.0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 다 만든 뒤에 바꿔 넣어, 실패하면 메시가 그대로다.
    DynamicMesh cube(mesh.GetAllocator());
    if (auto reserved = cube.Reserve(CubeCorners, CubeTriangles); !reserved) {
        return reserved;
    }

    if (auto enabled = EnableStandardLayers(cube); !enabled) {
        return enabled;
    }

    for (uint32 corner = 0; corner < CubeCorners; ++corner) {
        if (auto added = cube.AddVertex(CubeCorner(corner, size * 0.5)); !added) {
            return Result<void>::Failure(added.Error());
        }
    }

    uint32 group = 0;
    for (const CubeFace& face : CubeFaces) {
        if (auto added = AddCubeFace(cube, face, ++group); !added) {
            return added;
        }
    }

    mesh = Move(cube);
    return Result<void>::Success();
}

} // namespace rocks

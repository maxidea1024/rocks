// 접선 계산이다(Docs/Design/DynamicMesh 5.6절).
#include "MeshFaceMath.h"

#include <Core/Algorithms.h>
#include <Core/Containers/Array.h>
#include <Core/Math/VectorUtility.h>
#include <DynamicMesh/DynamicMesh.h>
#include <DynamicMesh/MeshTangents.h>

namespace rocks {

namespace {

// 쌍법선의 부호다. 눌린 UV에는 부호가 없고, 정렬하면 부호가 있는 것 뒤에 온다.
enum class Handedness : uint8 {
    Negative,
    Positive,
    None
};

// UV에서 구한 삼각형의 두 방향이다. 삼각형이나 UV가 눌려 정할 수 없으면 hasDirection이 false다.
struct FaceTangent {
    Vec3d tangent;
    Vec3d bitangent;
    bool hasDirection = false;
};

// 같은 원소를 쓸 코너를 정렬로 모은다.
struct TangentCorner {
    // UV 원소는 정점 하나에만 속하므로 정점을 따로 견주지 않는다.
    uint32 uv = InvalidMeshId;
    // 법선 원소다. 법선이 없는 삼각형은 원소의 끝 번호 뒤의 저마다 다른 값이다.
    uint64 normal = 0;
    // 삼각형 번호 * 3 + 코너다.
    uint64 corner = 0;
    Handedness side = Handedness::None;

    bool IsSameSurface(const TangentCorner& other) const noexcept {
        return uv == other.uv && normal == other.normal;
    }
};

FaceTangent MakeFaceTangent(const Vec3d (&positions)[3], const Vec2 (&uvs)[3]) noexcept {
    const double u1 = double{uvs[1].x} - uvs[0].x;
    const double v1 = double{uvs[1].y} - uvs[0].y;
    const double u2 = double{uvs[2].x} - uvs[0].x;
    const double v2 = double{uvs[2].y} - uvs[0].y;
    const double determinant = detail::UvDeterminant(uvs);
    FaceTangent face;
    if (determinant == 0.0 || !detail::FaceShape(positions).HasDirection()) {
        return face;
    }

    const double side = determinant > 0.0 ? 1.0 : -1.0;
    const Vec3d edge1 = positions[1] - positions[0];
    const Vec3d edge2 = positions[2] - positions[0];
    face.tangent = ((edge1 * v2 - edge2 * v1) * side).NormalizedOr(Vec3d());
    face.bitangent = ((edge2 * u1 - edge1 * u2) * side).NormalizedOr(Vec3d());
    face.hasDirection = face.tangent != Vec3d() && face.bitangent != Vec3d();
    return face;
}

// 접선 원소 하나의 값이다.
Vec4 MakeTangent(const Vec3d& normal, const detail::DirectionSum& sum, Handedness side) noexcept {
    Vec3d fallback;
    Vec3d unused;
    math::FindBestAxisVectors(normal, fallback, unused);
    return Vec4(Vec3(sum.Resolve(fallback)), side == Handedness::Negative ? -1.0f : 1.0f);
}

// 코너마다 어느 원소를 쓸지와 원소의 값을 정한다.
class TangentBuilder {
public:
    TangentBuilder(const DynamicMesh& mesh, const MeshUvOverlay& uvs,
                   const MeshNormalOverlay& normals, Allocator& allocator) noexcept
        : mesh_(mesh), uvs_(uvs), normals_(normals), corners_(allocator), groups_(allocator),
          values_(allocator) {
    }

    Result<void> Build() noexcept {
        if (auto reserved = corners_.TryReserve(usize{mesh_.TriangleCount()} * 3); !reserved) {
            return reserved;
        }

        if (auto resized = groups_.TryResize(usize{mesh_.TriangleIdLimit()} * 3); !resized) {
            return resized;
        }

        for (uint32& group : groups_) {
            group = InvalidMeshId;
        }

        for (const uint32 triangle : mesh_.Triangles()) {
            if (uvs_.IsTriangleSet(triangle)) {
                if (auto added = AddTriangle(triangle); !added) {
                    return added;
                }
            }
        }

        algo::Sort(corners_.View(), [](const TangentCorner& a, const TangentCorner& b) noexcept {
            if (a.uv != b.uv) {
                return a.uv < b.uv;
            }

            if (a.normal != b.normal) {
                return a.normal < b.normal;
            }

            // 끝까지 견주어 더하는 차례가 언제나 같게 한다.
            return a.side != b.side ? a.side < b.side : a.corner < b.corner;
        });
        return GroupCorners();
    }

    Span<const uint32> Groups() const noexcept {
        return groups_.View();
    }

    Span<const Vec4> Values() const noexcept {
        return values_.View();
    }

private:
    Vec3d CornerNormal(uint32 triangle, uint32 corner) const noexcept {
        if (!normals_.IsTriangleSet(triangle)) {
            return mesh_.TriangleNormal(triangle).NormalizedOr(Vec3d(0, 0, 1));
        }

        const uint32 element = normals_.TriangleElements(triangle)[corner];
        return Vec3d(normals_.GetValue(element)).NormalizedOr(Vec3d(0, 0, 1));
    }

    FaceTangent TangentOf(uint32 triangle, Vec3d (&positions)[3]) const noexcept {
        mesh_.TrianglePositions(triangle, positions);
        const MeshIndexTriple elements = uvs_.TriangleElements(triangle);
        const Vec2 uvs[3] = {uvs_.GetValue(elements[0]), uvs_.GetValue(elements[1]),
                             uvs_.GetValue(elements[2])};
        return MakeFaceTangent(positions, uvs);
    }

    Result<void> AddTriangle(uint32 triangle) noexcept {
        Vec3d positions[3];
        const FaceTangent face = TangentOf(triangle, positions);
        for (uint32 corner = 0; corner < 3; ++corner) {
            TangentCorner item;
            item.uv = uvs_.TriangleElements(triangle)[corner];
            item.normal = normals_.IsTriangleSet(triangle)
                              ? uint64{normals_.TriangleElements(triangle)[corner]}
                              : uint64{normals_.ElementIdLimit()} + triangle;
            item.corner = uint64{triangle} * 3 + corner;
            if (face.hasDirection) {
                const Vec3d bitangent = Cross(CornerNormal(triangle, corner), face.tangent);
                item.side = Dot(bitangent, face.bitangent) < 0.0 ? Handedness::Negative
                                                                 : Handedness::Positive;
            }

            if (auto added = corners_.TryPushBack(item); !added) {
                return Result<void>::Failure(added.Error());
            }
        }

        return Result<void>::Success();
    }

    Result<void> GroupCorners() noexcept {
        for (usize first = 0; first < corners_.Size();) {
            const TangentCorner& head = corners_[first];
            const uint32 group = static_cast<uint32>(values_.Size());
            const Vec3d normal = CornerNormal(static_cast<uint32>(head.corner / 3),
                                              static_cast<uint32>(head.corner % 3));
            detail::DirectionSum sum;
            usize end = first;
            // 눌린 삼각형은 부호가 없으므로 앞의 묶음에 그대로 이어진다.
            for (; end < corners_.Size() && corners_[end].IsSameSurface(head) &&
                   (corners_[end].side == head.side || corners_[end].side == Handedness::None);
                 ++end) {
                AddTo(sum, corners_[end], normal);
                groups_[corners_[end].corner] = group;
            }

            if (auto added = values_.TryPushBack(MakeTangent(normal, sum, head.side)); !added) {
                return Result<void>::Failure(added.Error());
            }

            first = end;
        }

        return Result<void>::Success();
    }

    // 면의 접선을 법선에 수직인 평면에 눕혀 벌어진 각만큼 더한다.
    void AddTo(detail::DirectionSum& sum, const TangentCorner& item,
               const Vec3d& normal) const noexcept {
        if (item.side == Handedness::None) {
            return;
        }

        Vec3d positions[3];
        const FaceTangent face = TangentOf(static_cast<uint32>(item.corner / 3), positions);
        const Vec3d flat = math::VectorPlaneProject(face.tangent, normal).NormalizedOr(Vec3d());
        if (flat != Vec3d()) {
            sum.Add(flat, detail::CornerAngle(positions, static_cast<uint32>(item.corner % 3)),
                    static_cast<uint32>(item.corner / 3));
        }
    }

    const DynamicMesh& mesh_;
    const MeshUvOverlay& uvs_;
    const MeshNormalOverlay& normals_;
    Array<TangentCorner> corners_;
    // 코너마다 원소의 번호다. UV가 없는 삼각형은 InvalidMeshId다.
    Array<uint32> groups_;
    Array<Vec4> values_;
};

} // namespace

Result<void> ComputeTangents(DynamicMesh& mesh, uint32 uvLayer) noexcept {
    MeshAttributes& attributes = mesh.Attributes();
    const MeshUvOverlay* const uvs = attributes.UvLayer(uvLayer);
    const MeshNormalOverlay* const normals = attributes.Normals();
    if (uvs == nullptr || normals == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    TangentBuilder builder(mesh, *uvs, *normals, mesh.GetAllocator());
    if (auto built = builder.Build(); !built) {
        return built;
    }

    const bool added = attributes.Tangents() == nullptr;
    if (auto enabled = attributes.EnableTangents(); !enabled) {
        return enabled;
    }

    MeshTangentOverlay& tangents = *attributes.Tangents();
    const uint32 count = static_cast<uint32>(builder.Values().Size());
    if (auto created = tangents.CreateFromCorners(builder.Groups(), count); !created) {
        if (added) {
            attributes.DisableTangents();
        }

        return created;
    }

    for (uint32 element = 0; element < count; ++element) {
        (void)tangents.SetValue(element, builder.Values()[element]);
    }

    return Result<void>::Success();
}

} // namespace rocks

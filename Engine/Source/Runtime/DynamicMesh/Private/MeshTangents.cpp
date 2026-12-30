// 접선 계산이다(Docs/Design/DynamicMesh 5.6절).
#include "MeshFaceMath.h"

#include <Core/Algorithms.h>
#include <Core/Containers/Array.h>
#include <Core/Math/VectorUtility.h>
#include <DynamicMesh/DynamicMesh.h>
#include <DynamicMesh/MeshCornerTangents.h>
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
    // 법선 원소다. 법선이 없는 코너는 원소의 끝 번호에 삼각형 번호를 더한 값이다.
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

// 코너마다 어느 원소를 쓸지와 원소의 값을 정해 out에 쓴다. 법선 층은 없어도 된다.
class TangentBuilder {
public:
    TangentBuilder(const DynamicMesh& mesh, const MeshUvOverlay& uvs,
                   const MeshNormalOverlay* normals, MeshCornerTangents& out) noexcept
        : mesh_(mesh), uvs_(uvs), normals_(normals), corners_(out.corners.GetAllocator()),
          groups_(out.corners), values_(out.values) {
    }

    Result<void> Build() noexcept {
        values_.Clear();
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

private:
    // 코너의 법선 원소다. 법선이 없거나 길이가 0이면(계산할 값) InvalidMeshId다.
    uint32 NormalElement(uint32 triangle, uint32 corner) const noexcept {
        if (normals_ == nullptr || !normals_->IsTriangleSet(triangle)) {
            return InvalidMeshId;
        }

        const uint32 element = normals_->TriangleElements(triangle)[corner];
        const Vec3 unit = normals_->GetValue(element).NormalizedOr(Vec3());
        return unit == Vec3() ? InvalidMeshId : element;
    }

    Vec3d CornerNormal(uint32 triangle, uint32 corner) const noexcept {
        const uint32 element = NormalElement(triangle, corner);
        return element == InvalidMeshId
                   ? mesh_.TriangleNormal(triangle).NormalizedOr(Vec3d(0, 0, 1))
                   : Vec3d(normals_->GetValue(element)).NormalizedOr(Vec3d(0, 0, 1));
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
        const uint64 normalLimit = normals_ == nullptr ? 0 : normals_->ElementIdLimit();
        for (uint32 corner = 0; corner < 3; ++corner) {
            TangentCorner item;
            item.uv = uvs_.TriangleElements(triangle)[corner];
            const uint32 normal = NormalElement(triangle, corner);
            item.normal = normal == InvalidMeshId ? normalLimit + triangle : uint64{normal};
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
    const MeshNormalOverlay* normals_;
    Array<TangentCorner> corners_;
    Array<uint32>& groups_;
    Array<Vec4>& values_;
};

} // namespace

Result<void> ComputeTangents(DynamicMesh& mesh, uint32 uvLayer) noexcept {
    MeshAttributes& attributes = mesh.Attributes();
    const MeshUvOverlay* const uvs = attributes.UvLayer(uvLayer);
    const MeshNormalOverlay* const normals = attributes.Normals();
    if (uvs == nullptr || normals == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    MeshCornerTangents computed(mesh.GetAllocator());
    if (auto built = TangentBuilder(mesh, *uvs, normals, computed).Build(); !built) {
        return built;
    }

    const bool added = attributes.Tangents() == nullptr;
    if (auto enabled = attributes.EnableTangents(); !enabled) {
        return enabled;
    }

    MeshTangentOverlay& tangents = *attributes.Tangents();
    const uint32 count = static_cast<uint32>(computed.values.Size());
    if (auto created = tangents.CreateFromCorners(computed.corners.View(), count); !created) {
        if (added) {
            attributes.DisableTangents();
        }

        return created;
    }

    for (uint32 element = 0; element < count; ++element) {
        (void)tangents.SetValue(element, computed.values[element]);
    }

    return Result<void>::Success();
}

Result<void> ComputeCornerTangents(const DynamicMesh& mesh, uint32 uvLayer,
                                   MeshCornerTangents& tangents) noexcept {
    const MeshUvOverlay* const uvs = mesh.Attributes().UvLayer(uvLayer);
    const auto built =
        uvs == nullptr ? Result<void>::Failure(ErrorCode::InvalidArgument)
                       : TangentBuilder(mesh, *uvs, mesh.Attributes().Normals(), tangents).Build();
    if (!built) {
        tangents.corners.Clear();
        tangents.values.Clear();
        return Result<void>::Failure(built.Error());
    }

    return Result<void>::Success();
}

} // namespace rocks

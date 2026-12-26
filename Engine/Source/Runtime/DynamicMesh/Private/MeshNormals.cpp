// 법선 계산이다(Docs/Design/DynamicMesh 5.6절).
#include "MeshFaceMath.h"

#include <Core/Containers/Array.h>
#include <DynamicMesh/DynamicMesh.h>
#include <DynamicMesh/MeshNormals.h>

namespace rocks {

namespace {

// 이 삼각형이 corner번 원소에 더하는 방향과 무게다.
class FaceNormal {
public:
    FaceNormal(const DynamicMesh& mesh, uint32 triangle, const MeshNormalWeights& weights) noexcept
        : weights_(weights) {
        mesh.TrianglePositions(triangle, positions_);
        const Vec3d scaled = Cross(positions_[2] - positions_[0], positions_[1] - positions_[0]);
        length_ = scaled.Length();
        normal_ = length_ > 0.0 ? scaled / length_ : Vec3d();
    }

    void AddTo(detail::DirectionSum& sum, uint32 corner) const noexcept {
        if (length_ > 0.0) {
            const double area = weights_.byArea ? length_ * 0.5 : 1.0;
            const double angle = weights_.byAngle ? detail::CornerAngle(positions_, corner) : 1.0;
            sum.Add(normal_, area * angle);
        }
    }

private:
    MeshNormalWeights weights_;
    Vec3d positions_[3];
    Vec3d normal_;
    double length_ = 0.0;
};

const Vec3d NormalFallback(0, 0, 1);

// sums는 원소 번호로 찾는다. 이미 원소의 끝 번호만큼 있고 비어 있다.
void WriteNormals(DynamicMesh& mesh, const MeshNormalWeights& weights,
                  Array<detail::DirectionSum>& sums) noexcept {
    MeshNormalOverlay& normals = *mesh.Attributes().Normals();
    for (const uint32 triangle : mesh.Triangles()) {
        if (!normals.IsTriangleSet(triangle)) {
            continue;
        }

        const FaceNormal face(mesh, triangle, weights);
        const MeshIndexTriple elements = normals.TriangleElements(triangle);
        for (uint32 corner = 0; corner < 3; ++corner) {
            face.AddTo(sums[elements[corner]], corner);
        }
    }

    for (const uint32 element : normals.Elements()) {
        if (normals.ElementUseCount(element) != 0) {
            // 유한한 값이라 거부되지 않는다.
            (void)normals.SetValue(element, Vec3(sums[element].Resolve(NormalFallback)));
        }
    }
}

// build(normals)로 원소를 다시 만들고 값을 채운다. 실패하면 층의 내용은 그대로다.
template <typename Build>
Result<void> BuildNormals(DynamicMesh& mesh, const MeshNormalWeights& weights,
                          const Build& build) noexcept {
    // 원소를 다시 만든 뒤에는 실패할 수 없으므로 가장 많을 때의 자리를 먼저 잡는다.
    Array<detail::DirectionSum> sums(mesh.GetAllocator());
    if (auto resized = sums.TryResize(usize{mesh.TriangleCount()} * 3); !resized) {
        return resized;
    }

    MeshAttributes& attributes = mesh.Attributes();
    const bool added = attributes.Normals() == nullptr;
    if (auto enabled = attributes.EnableNormals(); !enabled) {
        return enabled;
    }

    if (auto built = build(*attributes.Normals()); !built) {
        if (added) {
            attributes.DisableNormals();
        }

        return built;
    }

    WriteNormals(mesh, weights, sums);
    return Result<void>::Success();
}

} // namespace

Result<void> ComputeVertexNormals(DynamicMesh& mesh, const MeshNormalWeights& weights) noexcept {
    return BuildNormals(mesh, weights, [](MeshNormalOverlay& normals) noexcept {
        return normals.CreatePerVertex();
    });
}

Result<void> ComputeNormalsByAngle(DynamicMesh& mesh, double degrees,
                                   const MeshNormalWeights& weights) noexcept {
    // NaN도 여기서 걸린다.
    if (!(degrees >= 0.0 && degrees <= 180.0)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    Array<Vec3d> faces(mesh.GetAllocator());
    if (auto resized = faces.TryResize(mesh.TriangleIdLimit()); !resized) {
        return resized;
    }

    for (const uint32 triangle : mesh.Triangles()) {
        faces[triangle] = mesh.TriangleNormal(triangle);
    }

    const double limit = math::Cos(degrees * (math::Pi<double> / 180.0));
    return BuildNormals(mesh, weights, [&](MeshNormalOverlay& normals) noexcept {
        return normals.CreateFromPredicate([&](uint32, uint32 first, uint32 second) noexcept {
            // 같은 평면의 두 법선은 반올림 때문에 1을 조금 넘을 수 있다.
            const double cosine = Dot(faces[first], faces[second]);
            return (cosine < 1.0 ? cosine : 1.0) > limit;
        });
    });
}

Result<void> ComputeNormalsByGroup(DynamicMesh& mesh, uint32 groupLayer,
                                   const MeshNormalWeights& weights) noexcept {
    const MeshTriangleLayer* const groups = mesh.Attributes().GroupLayer(groupLayer);
    if (groups == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return BuildNormals(mesh, weights, [&](MeshNormalOverlay& normals) noexcept {
        return normals.CreateFromPredicate([&](uint32, uint32 first, uint32 second) noexcept {
            return groups->Get(first) == groups->Get(second);
        });
    });
}

Result<void> RecomputeNormals(DynamicMesh& mesh, const MeshNormalWeights& weights) noexcept {
    const MeshNormalOverlay* const normals = mesh.Attributes().Normals();
    if (normals == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    Array<detail::DirectionSum> sums(mesh.GetAllocator());
    if (auto resized = sums.TryResize(normals->ElementIdLimit()); !resized) {
        return resized;
    }

    WriteNormals(mesh, weights, sums);
    return Result<void>::Success();
}

Result<void> RecomputeNormalsOf(DynamicMesh& mesh, Span<const uint32> triangles,
                                const MeshNormalWeights& weights) noexcept {
    MeshNormalOverlay* const normals = mesh.Attributes().Normals();
    if (normals == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    for (const uint32 triangle : triangles) {
        if (!mesh.IsTriangle(triangle) || !normals->IsTriangleSet(triangle)) {
            continue;
        }

        for (const uint32 element : normals->TriangleElements(triangle).ids) {
            detail::DirectionSum sum;
            for (const uint32 user : mesh.VertexTriangles(normals->ElementVertex(element))) {
                const uint32 corner = normals->TriangleElements(user).IndexOf(element);
                if (corner != 3) {
                    FaceNormal(mesh, user, weights).AddTo(sum, corner);
                }
            }

            (void)normals->SetValue(element, Vec3(sum.Resolve(NormalFallback)));
        }
    }

    return Result<void>::Success();
}

} // namespace rocks

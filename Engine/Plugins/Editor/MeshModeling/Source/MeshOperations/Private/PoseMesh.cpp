#include <Core/Math/MathUtility.h>
#include <Core/Math/Matrix4.h>
#include <DynamicMesh/DynamicMesh.h>
#include <DynamicMesh/MeshAttributes.h>
#include <MeshOperations/PoseMesh.h>

namespace rocks {

namespace {

// 섞은 행렬의 부피가 이보다 작으면 뒤집지 않는다. 강체 본은 1이다.
constexpr double SmallestPoseDeterminant = 1.0e-6;

class PoseReader {
public:
    PoseReader(const DynamicMesh& mesh, const MeshPose& pose) noexcept
        : attributes_(mesh.Attributes()), pose_(pose) {
        const uint32 layer = attributes_.FindSkinLayer(StringView{});
        weights_ = layer != InvalidMeshId ? attributes_.SkinLayer(layer) : nullptr;
    }

    Vec3d MorphOffset(uint32 vertex) const noexcept {
        Vec3d offset;
        const usize count =
            math::Min(pose_.morphWeights.Size(), usize{attributes_.MorphLayerCount()});
        for (usize layer = 0; layer < count; ++layer) {
            const double weight = static_cast<double>(pose_.morphWeights[layer]);
            if (weight != 0.0) {
                const Vec3 delta = attributes_.MorphLayer(static_cast<uint32>(layer))->Get(vertex);
                offset += Vec3d(delta) * weight;
            }
        }

        return offset;
    }

    // vertex의 본들을 섞은 행렬이다. pose에 없는 본이 있으면 거짓이다.
    bool Blend(uint32 vertex, Mat4d& blended) const noexcept {
        blended = Mat4d{};
        if (pose_.bones.IsEmpty()) {
            return true;
        }

        for (double& value : blended.m) {
            value = 0.0;
        }

        const MeshBoneWeights weights =
            weights_ != nullptr ? weights_->Get(vertex) : MeshBoneWeights{};
        if (weights.IsEmpty()) {
            Add(pose_.bones[0], 1.0, blended);
        }

        for (const MeshBoneWeight& item : weights.Items()) {
            if (item.bone >= pose_.bones.Size()) {
                return false;
            }

            Add(pose_.bones[item.bone],
                static_cast<double>(item.weight) / static_cast<double>(MeshBoneWeights::Total),
                blended);
        }

        blended.m[15] = 1.0;
        return true;
    }

private:
    static void Add(const SkinningMatrix& bone, double weight, Mat4d& blended) noexcept {
        for (usize column = 0; column < 3; ++column) {
            for (usize row = 0; row < 4; ++row) {
                blended.m[row * 4 + column] +=
                    static_cast<double>(bone.columns[column][row]) * weight;
            }
        }
    }

    const MeshAttributes& attributes_;
    const MeshPose& pose_;
    const MeshSkinLayer* weights_ = nullptr;
};

// direction을 matrix로 돌린다. 길이가 0이 되면 그대로다.
Vec3 TurnDirection(const Mat4d& matrix, const Vec3& direction) noexcept {
    const Vec3d turned = matrix.TransformVector(Vec3d(direction));
    const double length = turned.Length();
    return length > 0.0 && math::IsFinite(length) ? Vec3(turned * (1.0 / length)) : direction;
}

Result<void> Unusable() noexcept {
    return Result<void>::Failure(ErrorCode::InvalidArgument);
}

} // namespace

Result<void> PoseMesh(const DynamicMesh& mesh, const MeshPose& pose, DynamicMesh& posed) noexcept {
    const MeshNormalOverlay* normals = mesh.Attributes().Normals();
    const MeshTangentOverlay* tangents = mesh.Attributes().Tangents();
    MeshNormalOverlay* posedNormals = posed.Attributes().Normals();
    MeshTangentOverlay* posedTangents = posed.Attributes().Tangents();
    if (mesh.VertexIdLimit() != posed.VertexIdLimit() ||
        (normals != nullptr) != (posedNormals != nullptr) ||
        (tangents != nullptr) != (posedTangents != nullptr)) {
        return Unusable();
    }

    const PoseReader reader(mesh, pose);
    Mat4d matrix;
    for (const uint32 vertex : mesh.Vertices()) {
        if (!reader.Blend(vertex, matrix)) {
            return Unusable();
        }

        const Vec3d moved =
            matrix.TransformPoint(mesh.Position(vertex) + reader.MorphOffset(vertex));
        if (posed.SetPosition(vertex, moved) != MeshEditStatus::Ok) {
            return Unusable();
        }
    }

    if (normals != nullptr) {
        for (const uint32 element : normals->Elements()) {
            if (!reader.Blend(normals->ElementVertex(element), matrix) ||
                posedNormals->SetValue(element,
                                       TurnDirection(matrix, normals->GetValue(element))) !=
                    MeshEditStatus::Ok) {
                return Unusable();
            }
        }
    }

    if (tangents != nullptr) {
        for (const uint32 element : tangents->Elements()) {
            const Vec4 tangent = tangents->GetValue(element);
            if (!reader.Blend(tangents->ElementVertex(element), matrix)) {
                return Unusable();
            }

            const Vec3 turned = TurnDirection(matrix, tangent.Xyz());
            if (posedTangents->SetValue(element, Vec4(turned.x, turned.y, turned.z, tangent.w)) !=
                MeshEditStatus::Ok) {
                return Unusable();
            }
        }
    }

    return Result<void>::Success();
}

Optional<Vec3d> UnposePosition(const DynamicMesh& mesh, const MeshPose& pose, uint32 vertex,
                               const Vec3d& position) noexcept {
    if (!mesh.IsVertex(vertex)) {
        return {};
    }

    const PoseReader reader(mesh, pose);
    Mat4d matrix;
    if (!reader.Blend(vertex, matrix) ||
        !(math::Abs(matrix.Determinant()) >= SmallestPoseDeterminant)) {
        return {};
    }

    auto inverse = matrix.TryInverse();
    if (!inverse) {
        return {};
    }

    const Vec3d rest = inverse.Value().TransformPoint(position) - reader.MorphOffset(vertex);
    return rest.IsFinite() ? Optional<Vec3d>(rest) : Optional<Vec3d>{};
}

} // namespace rocks

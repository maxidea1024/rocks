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

// 번호와 층이 같은가다.
bool HasSameShape(const DynamicMesh& mesh, const DynamicMesh& posed) noexcept {
    return mesh.VertexIdLimit() == posed.VertexIdLimit() &&
           (mesh.Attributes().Normals() != nullptr) == (posed.Attributes().Normals() != nullptr) &&
           (mesh.Attributes().Tangents() != nullptr) == (posed.Attributes().Tangents() != nullptr);
}

bool PoseVertex(const DynamicMesh& mesh, const PoseReader& reader, uint32 vertex,
                DynamicMesh& posed) noexcept {
    Mat4d matrix;
    if (!reader.Blend(vertex, matrix)) {
        return false;
    }

    const Vec3d moved = matrix.TransformPoint(mesh.Position(vertex) + reader.MorphOffset(vertex));
    return posed.SetPosition(vertex, moved) == MeshEditStatus::Ok;
}

bool PoseNormal(const DynamicMesh& mesh, const PoseReader& reader, uint32 element,
                DynamicMesh& posed) noexcept {
    const MeshNormalOverlay& normals = *mesh.Attributes().Normals();
    Mat4d matrix;
    return reader.Blend(normals.ElementVertex(element), matrix) &&
           posed.Attributes().Normals()->SetValue(
               element, TurnDirection(matrix, normals.GetValue(element))) == MeshEditStatus::Ok;
}

bool PoseTangent(const DynamicMesh& mesh, const PoseReader& reader, uint32 element,
                 DynamicMesh& posed) noexcept {
    const MeshTangentOverlay& tangents = *mesh.Attributes().Tangents();
    Mat4d matrix;
    if (!reader.Blend(tangents.ElementVertex(element), matrix)) {
        return false;
    }

    const Vec4 tangent = tangents.GetValue(element);
    const Vec3 turned = TurnDirection(matrix, tangent.Xyz());
    return posed.Attributes().Tangents()->SetValue(
               element, Vec4(turned.x, turned.y, turned.z, tangent.w)) == MeshEditStatus::Ok;
}

Result<void> Unusable() noexcept {
    return Result<void>::Failure(ErrorCode::InvalidArgument);
}

} // namespace

Result<void> PoseMesh(const DynamicMesh& mesh, const MeshPose& pose, DynamicMesh& posed) noexcept {
    if (!HasSameShape(mesh, posed)) {
        return Unusable();
    }

    const PoseReader reader(mesh, pose);
    for (const uint32 vertex : mesh.Vertices()) {
        if (!PoseVertex(mesh, reader, vertex, posed)) {
            return Unusable();
        }
    }

    if (const MeshNormalOverlay* normals = mesh.Attributes().Normals(); normals != nullptr) {
        for (const uint32 element : normals->Elements()) {
            if (!PoseNormal(mesh, reader, element, posed)) {
                return Unusable();
            }
        }
    }

    if (const MeshTangentOverlay* tangents = mesh.Attributes().Tangents(); tangents != nullptr) {
        for (const uint32 element : tangents->Elements()) {
            if (!PoseTangent(mesh, reader, element, posed)) {
                return Unusable();
            }
        }
    }

    return Result<void>::Success();
}

Result<void> PoseVertices(const DynamicMesh& mesh, const MeshPose& pose,
                          Span<const uint32> vertices, DynamicMesh& posed) noexcept {
    if (!HasSameShape(mesh, posed)) {
        return Unusable();
    }

    const PoseReader reader(mesh, pose);
    const MeshNormalOverlay* normals = mesh.Attributes().Normals();
    const MeshTangentOverlay* tangents = mesh.Attributes().Tangents();
    for (const uint32 vertex : vertices) {
        if (!mesh.IsVertex(vertex) || !PoseVertex(mesh, reader, vertex, posed)) {
            return Unusable();
        }

        // 여러 삼각형이 함께 쓰는 원소는 같은 값을 다시 쓴다.
        for (const uint32 triangle : mesh.VertexTriangles(vertex)) {
            const uint32 normal =
                normals != nullptr ? normals->ElementAt(triangle, vertex) : InvalidMeshId;
            const uint32 tangent =
                tangents != nullptr ? tangents->ElementAt(triangle, vertex) : InvalidMeshId;
            if ((normal != InvalidMeshId && !PoseNormal(mesh, reader, normal, posed)) ||
                (tangent != InvalidMeshId && !PoseTangent(mesh, reader, tangent, posed))) {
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

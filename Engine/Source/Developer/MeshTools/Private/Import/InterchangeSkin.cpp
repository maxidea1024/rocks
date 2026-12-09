#include <MeshTools/Import/InterchangeMesh.h>
#include <MeshSource/MeshSourceValidation.h>
#include <Core/Math/MathUtility.h>

namespace rocks::mesh_import {

Mat4d InterchangeBasis(bool zUp, double centimeters) noexcept {
    const double s = centimeters;
    if (zUp) {
        return Mat4d::FromRows({0, s, 0, 0}, {s, 0, 0, 0}, {0, 0, s, 0}, {0, 0, 0, 1});
    }

    return Mat4d::FromRows({0, s, 0, 0}, {0, 0, s, 0}, {-s, 0, 0, 0}, {0, 0, 0, 1});
}

Result<void> InterchangeMesh::AddBone(StringView name, int32 parent, const Mat4d& local) noexcept {
    auto pose = Transform::TryFromMatrix(local);
    if (!pose) {
        return Result<void>::Failure(pose.Error());
    }

    auto owned = boneNames.TryEmplaceBack(source.GetAllocator());
    if (!owned) {
        return Result<void>::Failure(owned.Error());
    }

    if (auto assigned = owned.Value()->TryAssign(name); !assigned) {
        return assigned;
    }

    return bones.TryPushBack({owned.Value()->View(), parent, pose.Value()});
}

Result<void> InterchangeMesh::SetWeights(uint32 vertex, Span<const uint32> joints,
                                         Span<const float> weights) noexcept {
    if (joints.Size() != weights.Size() || weights.Size() > MeshMaxSourceInfluences) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    BoneInfluence packed[MeshMaxSourceInfluences]{};
    usize count = 0;
    double sum = 0;
    for (float weight : weights) {
        if (!math::IsFinite(weight) || weight < 0) {
            return Result<void>::Failure(ErrorCode::CorruptData);
        }

        sum += weight;
    }

    if (sum <= 0) {
        return Result<void>::Failure(ErrorCode::CorruptData);
    }

    for (usize i = 0; i < joints.Size(); ++i) {
        if (joints[i] >= bones.Size() || joints[i] > NumericLimits<uint16>::Max()) {
            return Result<void>::Failure(ErrorCode::CorruptData);
        }

        auto weight = static_cast<uint16>(weights[i] / sum * BoneWeightTotal + 0.5);
        if (weight) {
            packed[count++] = {static_cast<uint16>(joints[i]), weight};
        }
    }

    Span<BoneInfluence> values(packed, count);
    NormalizeBoneWeights(values);
    auto key = source.FindAttribute(MeshElement::Vertex, MeshAttributeName::SkinWeights);
    if (key == MeshNoAttribute) {
        auto added = source.AddAttribute(MeshElement::Vertex, MeshAttributeName::SkinWeights,
                                         MeshValueType::BoneInfluences, 1);
        if (!added) {
            return Result<void>::Failure(added.Error());
        }

        key = added.Value();
    }

    return source.SetInfluences(key, vertex, values);
}

} // namespace rocks::mesh_import

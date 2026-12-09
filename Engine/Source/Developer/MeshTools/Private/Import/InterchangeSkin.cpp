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

Result<Mat4d> TryInverseBindTransform(const Mat4d& matrix) noexcept {
    if (matrix.At(0, 3) != 0.0 || matrix.At(1, 3) != 0.0 || matrix.At(2, 3) != 0.0 ||
        matrix.At(3, 3) != 1.0) {
        return Result<Mat4d>::Failure(ErrorCode::InvalidArgument);
    }

    auto inverse = matrix.TryInverse();
    if (inverse) {
        // 일반 4×4 역행렬은 det × (1 / det)를 반올림한다. 아핀 행렬에서는 이 성분이 정확히 1이다.
        inverse.Value().At(3, 3) = 1.0;
    }

    return inverse;
}

Result<void> InterchangeMesh::AddBone(StringView name, int32 parent, const Mat4d& local) noexcept {
    // 원본 도구의 바인드 축은 약간 어긋날 수 있다. 정규화한 축의 내적이 이 값을 넘으면
    // 엔진의 회전·배율로 표현할 수 없는 전단으로 처리한다(직각에서 약 0.006도).
    constexpr double bindAxisTolerance = 1.0e-4;
    auto pose = Transform::TryFromMatrix(local, bindAxisTolerance);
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

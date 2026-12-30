#include <AnimationRuntime/PoseSkeleton.h>
#include <AnimationRuntime/SkinningMatrices.h>
#include <Core/Assert.h>
#include <Core/Math/Matrix4.h>

// LOD가 바뀐 프레임의 이전 skinning 행렬이다(Docs/Design/EngineRuntime 30.9.7절 ML5c).
namespace rocks {

namespace {

constexpr usize NotMapped = ~usize(0);

// 오름차순인 본 목록에서 bone의 자리다. 없으면 NotMapped다.
usize FindMappedBone(Span<const uint16> boneMap, uint32 bone) noexcept {
    usize first = 0;
    usize last = boneMap.Size();
    while (first < last) {
        const usize middle = first + (last - first) / 2;
        if (boneMap[middle] < bone) {
            first = middle + 1;
        } else {
            last = middle;
        }
    }

    return first < boneMap.Size() && boneMap[first] == bone ? first : NotMapped;
}

Mat4 MatrixOf(const SkinningMatrix& source) noexcept {
    Mat4 matrix = Mat4::Identity();
    for (int column = 0; column < SkinningMatrixColumns; ++column) {
        for (int row = 0; row < SkinningMatrixColumnFloats; ++row) {
            matrix.At(row, column) = source.columns[column][row];
        }
    }

    return matrix;
}

SkinningMatrix SkinningMatrixOf(const Mat4& source) noexcept {
    SkinningMatrix matrix;
    for (int column = 0; column < SkinningMatrixColumns; ++column) {
        for (int row = 0; row < SkinningMatrixColumnFloats; ++row) {
            matrix.columns[column][row] = source.At(row, column);
        }
    }

    return matrix;
}

} // namespace

void RemapPreviousSkinningMatrices(const PoseSkeleton& skeleton, Span<const Transform3f> component,
                                   Span<const uint8> inverseBindMatrices,
                                   Span<const uint16> boneMap,
                                   Span<const BoneVisibility> visibility,
                                   Span<const SkinningMatrix> current,
                                   const FormerSkinningMatrices& former,
                                   Span<SkinningMatrix> out) noexcept {
    ROCKS_ASSERT(former.matrices.Size() == former.boneMap.Size());
    ROCKS_ASSERT(current.Size() == boneMap.Size() && out.Size() == boneMap.Size());
    // 마지막으로 구한 조상의 움직임(지금 M⁻¹ × 이전 M)이다. 형제들이 같은 조상을 이어서 쓴다.
    usize movedAncestor = NotMapped;
    bool isMotionValid = false;
    Mat4 motion = Mat4::Identity();
    for (usize index = 0; index < boneMap.Size(); ++index) {
        const uint32 bone = boneMap[index];
        usize mapped = FindMappedBone(former.boneMap, bone);
        if (mapped != NotMapped) {
            out[index] = former.matrices[mapped];
            continue;
        }

        out[index] = current[index];
        for (int32 parent = skeleton.ParentIndex(bone); parent >= 0 && mapped == NotMapped;
             parent = skeleton.ParentIndex(static_cast<uint32>(parent))) {
            mapped = FindMappedBone(former.boneMap, static_cast<uint32>(parent));
        }

        if (mapped == NotMapped) {
            continue;
        }

        if (mapped != movedAncestor) {
            // 새 배치에는 조상이 없을 수 있어 지금 행렬을 따로 구한다.
            const uint16 ancestor[] = {former.boneMap[mapped]};
            SkinningMatrix now[1];
            ComputeSkinningMatrices(skeleton, component, inverseBindMatrices, ancestor, visibility,
                                    now);
            // 숨긴 본이나 크기가 0인 본은 뒤집을 수 없다.
            const Result<Mat4> inverse = MatrixOf(now[0]).TryInverse();
            movedAncestor = mapped;
            isMotionValid = inverse.IsOk();
            motion = isMotionValid ? inverse.Value() * MatrixOf(former.matrices[mapped])
                                   : Mat4::Identity();
        }

        const Mat4 previous = MatrixOf(current[index]) * motion;
        if (isMotionValid && previous.IsFinite()) {
            out[index] = SkinningMatrixOf(previous);
        }
    }
}

} // namespace rocks

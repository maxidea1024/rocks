#include <AnimationRuntime/PoseSkeleton.h>
#include <AnimationRuntime/SkinningMatrices.h>
#include <Core/Assert.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Matrix4.h>
#include <Core/Math/Vector3.h>

// LOD가 바뀐 프레임의 이전 skinning 행렬이다(Docs/Design/EngineRuntime 30.9.7절 ML5c).
namespace rocks {

namespace {

constexpr usize NotMapped = ~usize(0);

// 행렬식이 세 행 길이의 곱에 견주어 이보다 작으면 납작한 행렬로 본다. float로 구한 행렬이라 한 축의
// 크기가 0이어도 행렬식은 0이 아닌 반올림 오차가 된다.
constexpr double FlatMatrixRatio = 1.0e-5;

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

// 뒤집어도 믿을 수 있는지다. 길이로 나누어 보므로 고르게 작은 본은 뒤집을 수 있다.
bool HasVolume(const Mat4& matrix) noexcept {
    const Vec3d x(matrix.Row(0).Xyz());
    const Vec3d y(matrix.Row(1).Xyz());
    const Vec3d z(matrix.Row(2).Xyz());
    return math::Abs(Dot(x, Cross(y, z))) > FlatMatrixRatio * x.Length() * y.Length() * z.Length();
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
            // 숨긴 본이나 한 축이라도 크기가 0인 본은 뒤집을 수 없다.
            const Mat4 drawn = MatrixOf(now[0]);
            const Result<Mat4> inverse = drawn.TryInverse();
            movedAncestor = mapped;
            isMotionValid = inverse.IsOk() && HasVolume(drawn);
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

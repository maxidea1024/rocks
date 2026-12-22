#include <Plume/PlumeEngineFrame.h>

namespace rocks {

namespace {

// UE SMALL_NUMBER다(FMatrix::Inverse의 축 길이 0 판정).
constexpr double OwnerSmallNumber = 1.0e-8;
constexpr int32 OwnerMatrixElements = 16;
constexpr int32 OwnerAxisCount = 3;

Mat4 OwnerToFloat(const Mat4d& matrix) noexcept {
    Mat4 result;
    for (int32 index = 0; index < OwnerMatrixElements; ++index) {
        result.m[index] = static_cast<float>(matrix.m[index]);
    }

    return result;
}

// UE FMatrix::Inverse: 세 축이 모두 거의 0이거나 역행렬을 만들 수 없으면 항등이다.
Mat4d OwnerInverse(const Mat4d& matrix) noexcept {
    bool allZero = true;
    for (int32 axis = 0; axis < OwnerAxisCount; ++axis) {
        allZero = allZero && matrix.GetScaledAxis(axis).IsNearlyZero(OwnerSmallNumber);
    }

    if (allZero) {
        return Mat4d::Identity();
    }

    Result<Mat4d> inverse = matrix.TryInverse();
    return inverse ? inverse.Value() : Mat4d::Identity();
}

} // namespace

void PlumeSetEngineOwnerTransform(PlumeEngineFrame& frame, const Transform& transform) noexcept {
    const Mat4d localToWorld = transform.ToMatrix();
    const Mat4d localToWorldNoScale =
        Transform(transform.rotation, transform.translation, Vec3d::One()).ToMatrix();
    frame.ownerLocalToWorld = OwnerToFloat(localToWorld);
    frame.ownerWorldToLocal = OwnerToFloat(OwnerInverse(localToWorld));
    frame.ownerLocalToWorldNoScale = OwnerToFloat(localToWorldNoScale);
    frame.ownerWorldToLocalNoScale = OwnerToFloat(OwnerInverse(localToWorldNoScale));
    frame.ownerPosition = Vec3(static_cast<float>(transform.translation.x),
                               static_cast<float>(transform.translation.y),
                               static_cast<float>(transform.translation.z));
    frame.ownerScale =
        Vec3(static_cast<float>(transform.scale.x), static_cast<float>(transform.scale.y),
             static_cast<float>(transform.scale.z));
    frame.ownerRotation =
        Quat(static_cast<float>(transform.rotation.x), static_cast<float>(transform.rotation.y),
             static_cast<float>(transform.rotation.z), static_cast<float>(transform.rotation.w));
}

} // namespace rocks

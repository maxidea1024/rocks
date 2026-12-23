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

// UE FMatrix::Inverse·FMatrix44f::Inverse: 세 축이 모두 거의 0이거나 역행렬을 만들 수 없으면
// 항등이다.
template <typename T>
Matrix4<T> OwnerInverse(const Matrix4<T>& matrix) noexcept {
    bool allZero = true;
    for (int32 axis = 0; axis < OwnerAxisCount; ++axis) {
        allZero =
            allZero && matrix.GetScaledAxis(axis).IsNearlyZero(static_cast<T>(OwnerSmallNumber));
    }

    if (allZero) {
        return Matrix4<T>::Identity();
    }

    Result<Matrix4<T>> inverse = matrix.TryInverse();
    return inverse ? inverse.Value() : Matrix4<T>::Identity();
}

// UE FMatrix44f::ConcatTranslation: 이동 행에 shift를 더한다(float).
void OwnerConcatTranslation(Mat4& matrix, const Vec3& shift) noexcept {
    constexpr int32 TranslationX = 12;
    constexpr int32 TranslationY = 13;
    constexpr int32 TranslationZ = 14;
    matrix.m[TranslationX] += shift.x;
    matrix.m[TranslationY] += shift.y;
    matrix.m[TranslationZ] += shift.z;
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

void PlumeRebaseEngineOwnerFrame(PlumeEngineFrame& frame, const Vec3& shift,
                                 const Vec3& newTile) noexcept {
    OwnerConcatTranslation(frame.ownerLocalToWorld, shift);
    frame.ownerWorldToLocal = OwnerInverse(frame.ownerLocalToWorld);
    OwnerConcatTranslation(frame.ownerLocalToWorldNoScale, shift);
    frame.ownerWorldToLocalNoScale = OwnerInverse(frame.ownerLocalToWorldNoScale);
    frame.ownerPosition = frame.ownerPosition + shift;
    frame.ownerLwcTile = Vec4(newTile.x, newTile.y, newTile.z, PlumeLwcTileSize);
}

} // namespace rocks

#include <Foliage/Cells/FoliageInstance.h>

#include <Core/Math/MathUtility.h>

namespace rocks {

namespace {

// 저장하는 회전의 길이 제곱이 1에서 벗어나도 되는 만큼이다. float 연산을 몇 번 거친 값은 받는다.
constexpr float FoliageRotationTolerance = 1.0e-3f;

bool IsFoliageUnit(const Quaternion<float>& value) noexcept {
    const float length = value.LengthSquared();
    return math::IsFinite(length) && math::Abs(length - 1.0f) <= FoliageRotationTolerance;
}

} // namespace

Result<void> FoliageInstance::Validate(usize baseCount, usize volumeCount) const noexcept {
    const bool finite = position.IsFinite() && scale.IsFinite() && math::IsFinite(zOffset);
    if (!finite || !IsFoliageUnit(rotation) || !IsFoliageUnit(preAlignRotation) ||
        (flags & ~KnownFlags) != 0 || (base != NoBase && base >= baseCount) ||
        (volume != NoVolume && volume >= volumeCount)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return Result<void>::Success();
}

} // namespace rocks

#pragma once

#include <Base/Types.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Quaternion.h>
#include <Core/Math/Vector3.h>

// step이 함께 쓰는 설정 값의 계산이다. 값은 pointer의 중괄호 목록으로 준다: ClampAlphas({&a, &b}).
namespace rocks::goal_settings {

// 값이 모두 유한하면 0–1로 맞추고 참을 준다.
template <usize Count>
bool ClampAlphas(float* const (&values)[Count]) noexcept {
    for (float* const value : values) {
        if (!math::IsFinite(*value)) {
            return false;
        }

        *value = math::Clamp(*value, 0.0f, 1.0f);
    }

    return true;
}

// 값이 모두 유한하면 minimum보다 작은 값을 올리고 참을 준다.
template <usize Count>
bool ClampToFloor(float* const (&values)[Count], float minimum) noexcept {
    for (float* const value : values) {
        if (!math::IsFinite(*value)) {
            return false;
        }

        *value = math::Max(*value, minimum);
    }

    return true;
}

// 길이의 제곱이 1에서 이만큼 안이면 이미 맞춘 것이다. 배정밀도로 한 번 맞추면 이 안에 든다.
inline constexpr double UnitLengthTolerance = 1.0e-14;

// 길이를 1로 맞춘다. 맞출 수 없으면 거짓이다. 맞춘 것을 다시 맞춰도 바뀌지 않는다.
inline bool Normalize(Quatd& rotation) noexcept {
    if (math::Abs(Dot(rotation, rotation) - 1.0) <= UnitLengthTolerance) {
        return true;
    }

    auto normalized = rotation.TryNormalize();
    if (!normalized) {
        return false;
    }

    rotation = normalized.Value();
    return true;
}

// 축마다 다른 정도로 섞는다.
inline Vec3d LerpAxes(const Vec3d& from, const Vec3d& to, const Vec3d& alpha) noexcept {
    return from + (to - from) * alpha;
}

} // namespace rocks::goal_settings

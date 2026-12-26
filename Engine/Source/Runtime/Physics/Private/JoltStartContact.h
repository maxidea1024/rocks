#pragma once

// clang-format off
#include <Jolt/Jolt.h>
#include <Jolt/Physics/Collision/CollideShape.h>
// clang-format on

namespace rocks::physics {

// 형상 질의가 시작한 자리(fraction 0)에서 대상과 어떤 사이인지다.
enum class StartContact : unsigned char {
    // 겹쳤고, Jolt가 돌려준 축과 깊이로 밀어낼 수 있다.
    Overlapping,
    // 겹쳤지만 축이 틀렸다. 밀어낼 방향을 모르는 겹침으로 다룬다.
    OverlappingWithoutPush,
    // Jolt의 허용 오차 안에서 떨어져 있다. 시작 겹침이 아니다.
    Separated,
};

// 이보다 멀리 떨어졌다는 답은 틀린 것이다(m). fraction 0은 Jolt의 허용 오차(1e-4 m) 안에서 닿았다는
// 뜻이므로 float 좌표의 오차를 더해도 이만큼 떨어질 수 없다.
inline constexpr float MaxStartSeparation = 1.0e-3f;

// 깊이 파묻힌 채 시작하면 Jolt의 EPA가 드물게 뒤집힌 축을 돌려준다. 점과 축만 보면 멀리 떨어진
// 것처럼 보이지만, fraction 0은 두 형상이 닿았음을 이미 말한다.
inline StartContact StartContactOf(const JPH::CollideShapeResult& result) noexcept {
    const float axisLength = result.mPenetrationAxis.Length();
    if (!(axisLength > 0.0f)) {
        return StartContact::Overlapping;
    }

    const JPH::Vec3 between = result.mContactPointOn1 - result.mContactPointOn2;
    const float depth = between.Dot(result.mPenetrationAxis) / axisLength;
    if (depth >= 0.0f) {
        return StartContact::Overlapping;
    }

    return -depth <= MaxStartSeparation ? StartContact::Separated
                                        : StartContact::OverlappingWithoutPush;
}

} // namespace rocks::physics

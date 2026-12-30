#pragma once

#include <Base/Types.h>
#include <ControlRig/RigNodeContext.h>
#include <ControlRig/RigValueSlot.h>
#include <ControlRig/RigValueView.h>
#include <Core/Math/Transform.h>

namespace rocks::rig_nodes {

// 이보다 작은 수는 0으로 본다(UE UE_SMALL_NUMBER).
inline constexpr double NearlyZeroNumber = 1.0e-8;

// 이보다 짧은 벡터는 방향이 없다고 본다(UE UE_KINDA_SMALL_NUMBER).
inline constexpr double NearlyZeroLength = 1.0e-4;

// 값 하나의 성분들이다. 성분마다 같은 일을 하는 노드가 타입마다 나누지 않고 계산하게 한다.
struct RigNumbers {
    static constexpr uint32 MaxCount = 4;

    double values[MaxCount] = {};
    uint32 count = 0;
};

// Float, Vec2, Vec3, Rotator(pitch, yaw, roll), Quaternion, Color를 성분으로 읽는다.
RigNumbers ReadNumbers(RigValueType type, const void* data) noexcept;

inline RigNumbers ReadNumbers(const RigValueView& value) noexcept {
    return ReadNumbers(value.Type(), value.Data());
}

// 성분을 target에 쓴다. target은 기본값인 Output이어야 한다. isInvalid면 기본값을 그대로 두고
// InvalidValue를 알린다. 유한하지 않은 성분은 0으로 하고(사원수는 전체가 항등) NotFinite를 알린다.
void WriteNumbers(RigNodeContext& context, const RigNumbers& numbers, bool isInvalid,
                  const RigValueSlot& target) noexcept;

// 수 하나를 쓴다. 규칙은 WriteNumbers와 같다.
void WriteNumber(RigNodeContext& context, double number, bool isInvalid,
                 const RigValueSlot& target) noexcept;

// 회전의 길이를 1로 맞춰 변환을 쓴다. 유한하지 않으면 기본값인 항등을 그대로 두고 NotFinite를,
// 회전의 길이가 0이면 InvalidValue를 알린다.
void WriteTransform(RigNodeContext& context, const Transform3d& value,
                    const RigValueSlot& target) noexcept;

// 유한한 수를 읽는다. 아니면 NotFinite를 알리고 거짓이다.
bool ReadFinite(RigNodeContext& context, const RigValueView& value, double& out) noexcept;

double DotNumbers(const RigNumbers& left, const RigNumbers& right) noexcept;

// 제곱이 넘치는 큰 벡터의 길이도 구한다.
double LengthOf(const RigNumbers& numbers) noexcept;

} // namespace rocks::rig_nodes

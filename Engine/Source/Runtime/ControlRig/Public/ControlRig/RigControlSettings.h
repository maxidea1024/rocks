#pragma once

#include <ControlRig/RigControlAxis.h>
#include <ControlRig/RigControlLimit.h>
#include <ControlRig/RigControlRole.h>
#include <ControlRig/RigControlShape.h>
#include <ControlRig/RigControlType.h>
#include <ControlRig/RigControlValue.h>
#include <ControlRig/RigRotationOrder.h>
#include <Core/Math/MathUtility.h>

namespace rocks {

// 컨트롤 하나의 설정이다(UE FRigControlSettings). 종류, 쓰임, 축, 회전 차례는 만들 때 정하고
// 나머지는 실행 중에도 바꾼다.
//
//   RigControlSettings settings;
//   settings.type = RigControlType::Float;
//   settings.primaryAxis = RigControlAxis::Z;
//   settings.limits[0] = {.minimum = 0.0, .maximum = 30.0, .hasMinimum = true, .hasMaximum = true};
struct RigControlSettings {
    RigControlType type = RigControlType::Transform;
    RigControlRole role = RigControlRole::Animated;
    RigControlAxis primaryAxis = RigControlAxis::X;
    // 각도 셋을 돌리는 차례다. Rotator와 Transform에만 쓴다.
    RigRotationOrder rotationOrder = RigRotationOrder::XYZ;
    // 값의 수마다 하나다. 쓰지 않는 칸은 보지 않는다.
    RigControlLimit limits[RigControlValue::MaxNumbers];

    RigControlShape shape;

    bool IsValid() const noexcept {
        const uint32 count = RigControlNumberCount(type);
        for (uint32 index = 0; index < count; ++index) {
            if (!limits[index].IsFinite()) {
                return false;
            }
        }

        return shape.transform.IsValid();
    }

    // Bool은 제한이 없다. Int는 제한 안의 정수로 자른다: 최대 2.5에 5를 넣으면 2다.
    RigControlValue ApplyLimits(RigControlValue value) const noexcept {
        if (type == RigControlType::Bool) {
            return value;
        }

        if (type == RigControlType::Int) {
            RigControlLimit whole = limits[0];
            whole.minimum = math::Ceil(whole.minimum);
            whole.maximum = math::Floor(whole.maximum);
            return RigControlValue::FromInt(
                RigControlValue::FromFloat(whole.Apply(static_cast<double>(value.AsInt())))
                    .AsInt());
        }

        const uint32 count = RigControlNumberCount(type);
        for (uint32 index = 0; index < count; ++index) {
            value.numbers[index] = limits[index].Apply(value.numbers[index]);
        }

        return value;
    }
};

} // namespace rocks

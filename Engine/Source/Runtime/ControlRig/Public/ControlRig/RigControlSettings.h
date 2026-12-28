#pragma once

#include <ControlRig/RigControlAxis.h>
#include <ControlRig/RigControlLimit.h>
#include <ControlRig/RigControlRole.h>
#include <ControlRig/RigControlType.h>
#include <ControlRig/RigControlValue.h>
#include <ControlRig/RigRotationOrder.h>
#include <Core/Math/Color.h>
#include <Core/Math/Transform.h>
#include <Core/Text/Name.h>

namespace rocks {

// 컨트롤 하나의 설정이다(UE FRigControlSettings). 종류, 축, 회전 차례는 만들 때 정하고 나머지는
// 실행 중에도 바꾼다.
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

    // 아래는 편집기가 그릴 때 쓴다. 노드가 읽고 바꿀 수 있다.
    bool isShapeVisible = true;
    Color shapeColor = Color::Red();
    Name shapeName;
    // 컨트롤 기준의 모양의 변환이다. 값에는 들지 않는다.
    Transform3d shapeTransform;

    bool IsValid() const noexcept {
        for (const RigControlLimit& limit : limits) {
            if (!limit.IsFinite()) {
                return false;
            }
        }

        return shapeTransform.IsValid();
    }

    RigControlValue ApplyLimits(RigControlValue value) const noexcept {
        const uint32 count = RigControlNumberCount(type);
        for (uint32 index = 0; index < count; ++index) {
            value.numbers[index] = limits[index].Apply(value.numbers[index]);
        }

        return value;
    }
};

} // namespace rocks

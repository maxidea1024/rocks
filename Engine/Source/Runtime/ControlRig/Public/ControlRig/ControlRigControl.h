#pragma once

#include <ControlRig/ControlRigLimit.h>
#include <ControlRig/RigControlAxis.h>
#include <ControlRig/RigControlRole.h>
#include <ControlRig/RigControlType.h>
#include <ControlRig/RigRotationOrder.h>
#include <Core/Containers/Array.h>
#include <Core/Math/Color.h>
#include <Core/Math/Transform.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/Name.h>
#include <Meta/Annotations.h>

namespace rocks {

// 에셋에 적은 컨트롤의 설정과 처음 값이다(Docs/Design/ControlRig 8.1절). 이름이 같은 컨트롤 요소가
// 쓴다. 뜻은 RigControlSettings와 같다.
ROCKS_STRUCT()
struct ControlRigControl {
    ROCKS_GENERATED_BODY()

    explicit ControlRigControl(Allocator& allocator) noexcept
        : limits(allocator), value(allocator) {
    }

    ROCKS_PROPERTY(Edit, Category = "Control") Name name;
    ROCKS_PROPERTY(Edit, Category = "Control") RigControlType type = RigControlType::Transform;
    ROCKS_PROPERTY(Edit, Category = "Control") RigControlRole role = RigControlRole::Animated;
    ROCKS_PROPERTY(Edit, Category = "Control") RigControlAxis primaryAxis = RigControlAxis::X;
    ROCKS_PROPERTY(Edit, Category = "Control")
    RigRotationOrder rotationOrder = RigRotationOrder::XYZ;
    // 비어 있으면 제한이 없다. 아니면 값의 수마다 하나다(RigControlNumberCount).
    ROCKS_PROPERTY(Edit, Category = "Control", MaxElements = 9) Array<ControlRigLimit> limits;
    // 처음 값의 수다. 비어 있으면 0이고 크기는 1이다.
    ROCKS_PROPERTY(Edit, Category = "Control", MaxElements = 9) Array<double> value;

    ROCKS_PROPERTY(Edit, Category = "Shape") bool isShapeVisible = true;
    ROCKS_PROPERTY(Edit, Category = "Shape") Color shapeColor = Color::Red();
    // 모양 에셋 안의 이름이다. 비어 있으면 기본 모양이다.
    ROCKS_PROPERTY(Edit, Category = "Shape") Name shapeName;
    ROCKS_PROPERTY(Edit, Category = "Shape") Transform3d shapeTransform;
};

} // namespace rocks

#pragma once

#include <Core/Memory/Allocator.h>
#include <Curves/TangentCurve.h>
#include <Meta/Annotations.h>

namespace rocks {

// Evaluate Curve 노드의 속성이다(Docs/Design/ControlRig 10.8절). 곡선을 노드에 담으므로 rig가 다른
// 에셋을 가리키지 않는다.
ROCKS_STRUCT()
struct ROCKS_CONTROLRIG_API RigCurveProperties {
    ROCKS_GENERATED_BODY()
public:
    // (0, 0)에서 (1, 1)까지의 직선이다. 새로 놓은 노드가 받은 값을 그대로 낸다. 메모리가 모자라면
    // 키가 없는 곡선이다.
    explicit RigCurveProperties(Allocator& allocator) noexcept;

    ROCKS_PROPERTY(Edit, Category = "Curve") TangentCurve curve;
};

} // namespace rocks

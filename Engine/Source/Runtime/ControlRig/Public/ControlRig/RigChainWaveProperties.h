#pragma once

#include <ControlRig/RigRotationOrder.h>
#include <Core/Memory/Allocator.h>
#include <Curves/TangentCurve.h>
#include <Meta/Annotations.h>

namespace rocks {

// Chain Wave 노드의 속성이다(Docs/Design/ControlRig 14.2절).
ROCKS_STRUCT()
struct ROCKS_CONTROLRIG_API RigChainWaveProperties {
    ROCKS_GENERATED_BODY()
public:
    // 곡선은 (0, 0)에서 (1, 1)까지의 직선이다. 물결이 끝으로 갈수록 커진다. 메모리가 모자라면 키가
    // 없는 곡선이다.
    explicit RigChainWaveProperties(Allocator& allocator) noexcept;

    // 축마다의 각을 돌리는 차례다.
    ROCKS_PROPERTY(Edit, Category = "Wave", DisplayName = "Rotation Order")
    RigRotationOrder rotationOrder = RigRotationOrder::ZYX;
    // 요소의 비율로 읽어 물결의 크기에 곱한다.
    ROCKS_PROPERTY(Edit, Category = "Wave") TangentCurve curve;
};

} // namespace rocks

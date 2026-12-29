#pragma once

#include <AnimationGraph/Nodes/AnimationCallParameter.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/Name.h>
#include <Meta/Annotations.h>
#include <Object/AssetId.h>

namespace rocks {

// 레이어 노드의 속성이다(Docs/Design/AnimationGraph 19.2절, UE FAnimNode_LinkedAnimLayer). 그래프
// 부르기와 같고, 게임이 실행 중에 그래프를 바꿀 수 있다.
ROCKS_STRUCT()
struct AnimationLayerProperties {
    ROCKS_GENERATED_BODY()

    explicit AnimationLayerProperties(Allocator& allocator) noexcept
        : inputs(allocator), parameters(allocator) {
    }

    // 그래프 안에서 하나뿐인 이름이다. 게임이 레이어를 바꿀 때 쓴다.
    ROCKS_PROPERTY(Edit, Category = "Layer") Name name;
    // 바꾸기 전에 도는 AnimationGraph의 id다.
    ROCKS_PROPERTY(Edit, Category = "Layer", AllowedTypes = "rocks::AnimationGraph")
    AssetId graph{};
    // 레이어에 주는 입력 pose의 이름이다. 여기에 없는 입력을 받는 그래프로는 바꿀 수 없다.
    ROCKS_PROPERTY(Edit, Category = "Layer", MaxElements = 64) Array<Name> inputs;
    // 핀으로 줄 파라미터다. 이것이 모두 있는 그래프로만 바꿀 수 있다.
    ROCKS_PROPERTY(Edit, Category = "Layer", MaxElements = 128)
    Array<AnimationCallParameter> parameters;
    // 바꿀 때 옛 자세에서 새 자세로 잇는 시간이다. 0이면 바로 바뀐다.
    ROCKS_PROPERTY(Edit, Category = "Blend", Min = 0, Units = "Seconds")
    float blendDuration = 0.2f;
    // 스켈레톤의 본별 블렌드 프로필이다. 비어 있으면 모든 본이 같이 바뀐다.
    ROCKS_PROPERTY(Edit, Category = "Blend") Name blendProfile;
};

} // namespace rocks

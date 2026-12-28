#pragma once

#include <AnimationGraph/Nodes/AnimationCallParameter.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/Name.h>
#include <Meta/Annotations.h>
#include <Object/AssetId.h>

namespace rocks {

// 그래프 부르기 노드의 속성이다(Docs/Design/AnimationGraph 19.2절, UE FAnimNode_LinkedAnimGraph).
// 입력 핀은 불린 그래프가 아니라 여기의 이름에서 나온다. 불린 그래프가 바뀌면 컴파일이 알린다.
ROCKS_STRUCT()
struct AnimationCallGraphProperties {
    ROCKS_GENERATED_BODY()

    explicit AnimationCallGraphProperties(Allocator& allocator) noexcept
        : inputs(allocator), parameters(allocator) {
    }

    // 그래프 안에서 하나뿐인 이름이다. 불린 그래프의 상태 기계를 찾는 경로에 쓴다.
    ROCKS_PROPERTY(Edit, Category = "Call Graph") Name name;
    // 부를 AnimationGraph의 id다.
    ROCKS_PROPERTY(Edit, Category = "Call Graph", AllowedTypes = "rocks::AnimationGraph")
    AssetId graph{};
    // 불린 그래프의 입력 pose 이름이다. 빠진 것이 있으면 컴파일이 실패한다.
    ROCKS_PROPERTY(Edit, Category = "Call Graph", MaxElements = 64) Array<Name> inputs;
    // 핀으로 줄 파라미터다. 여기에 없는 것은 불린 그래프의 기본값이다.
    ROCKS_PROPERTY(Edit, Category = "Call Graph", MaxElements = 128)
    Array<AnimationCallParameter> parameters;
};

} // namespace rocks

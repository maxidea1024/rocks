#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/Name.h>
#include <Meta/Annotations.h>

namespace rocks {

// 커브 지우기 노드의 속성이다(Docs/Design/AnimationGraph 17.8절, UE FAnimNode_RemoveCurve).
ROCKS_STRUCT()
struct AnimationRemoveCurvesProperties {
    ROCKS_GENERATED_BODY()

    explicit AnimationRemoveCurvesProperties(Allocator& allocator) noexcept : curves(allocator) {
    }

    // 참이면 curves만 남기고 나머지를 지운다.
    ROCKS_PROPERTY(Edit, Category = "Curves", DisplayName = "Keep Only Listed Curves")
    bool keepOnly = false;
    // 커브의 이름이다. 비었거나 겹친 이름이 있으면 컴파일이 실패한다.
    ROCKS_PROPERTY(Edit, Category = "Curves", MaxElements = 256) Array<Name> curves;
    // LOD 번호가 이보다 크면 입력을 그대로 넘긴다. -1이면 늘 한다.
    ROCKS_PROPERTY(Edit, Category = "Performance", DisplayName = "Max LOD", Min = -1)
    int32 maxLod = -1;
};

} // namespace rocks

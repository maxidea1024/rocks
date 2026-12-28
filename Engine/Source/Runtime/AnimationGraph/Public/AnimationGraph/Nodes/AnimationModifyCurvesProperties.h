#pragma once

#include <AnimationGraph/Nodes/AnimationCurveModifyMode.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/Name.h>
#include <Meta/Annotations.h>

namespace rocks {

// 커브 바꾸기 노드의 속성이다(Docs/Design/AnimationGraph 17.8절, UE FAnimNode_ModifyCurve).
ROCKS_STRUCT()
struct AnimationModifyCurvesProperties {
    ROCKS_GENERATED_BODY()

    explicit AnimationModifyCurvesProperties(Allocator& allocator) noexcept : curves(allocator) {
    }

    ROCKS_PROPERTY(Edit, Category = "Curves", DisplayName = "Apply Mode")
    AnimationCurveModifyMode mode = AnimationCurveModifyMode::Blend;
    // 바꿀 커브의 이름이다. 이름마다 값 핀이 생긴다. 비었거나 겹치면 컴파일이 실패한다.
    ROCKS_PROPERTY(Edit, Category = "Curves", FixedSize, MaxElements = 32) Array<Name> curves;
    // LOD 번호가 이보다 크면 입력을 그대로 넘긴다. -1이면 늘 한다.
    ROCKS_PROPERTY(Edit, Category = "Performance", DisplayName = "Max LOD", Min = -1)
    int32 maxLod = -1;
};

} // namespace rocks

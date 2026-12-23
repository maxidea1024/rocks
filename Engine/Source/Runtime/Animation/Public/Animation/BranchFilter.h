#pragma once

#include <Core/Text/Name.h>
#include <Meta/Annotations.h>

namespace rocks {

// 본 가지 하나를 고르는 필터다(Docs/Design/AnimationRuntime 7.9.1절, UE FBranchFilter). boneName과
// 그 아래 본에 가중을 준다. 필터 여러 개를 차례로 적용해 본 마스크를 만든다.
//
// 사용 예(척추부터 상체 전체):
//   BranchFilter upper;
//   upper.boneName = names.TryIntern("spine_01").Value();
ROCKS_STRUCT()
struct BranchFilter {
    ROCKS_GENERATED_BODY()

    // 가지가 시작하는 본이다.
    ROCKS_PROPERTY(
        Edit, Category = "Branch",
        Help = "Bone where the branch starts. The bone and everything below it are affected.")
    Name boneName;
    // 0이면 가지 전체의 가중이 1이다. 양수면 깊이마다 1 / blendDepth씩 늘어 그 깊이에서 1이 된다.
    // 음수면 앞 필터가 준 가중을 같은 방법으로 깎는다.
    ROCKS_PROPERTY(Edit, Category = "Branch",
                   Help =
                       "Number of bones over which the weight reaches 1. 0 applies the full weight "
                       "from the first bone. A negative value removes weight from earlier filters.")
    int32 blendDepth = 0;
};

} // namespace rocks

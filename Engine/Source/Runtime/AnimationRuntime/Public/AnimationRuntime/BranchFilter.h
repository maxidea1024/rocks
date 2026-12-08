#pragma once

#include <Core/Text/Name.h>

namespace rocks {

// 가지 필터 하나다(Docs/Design/AnimationRuntime 7.9.1절, UE FBranchFilter). boneName 가지의 본에
// 깊이마다 1 / blendDepth씩 가중을 더한다(0이면 가지 전체 1, 음수면 앞 필터 가중을 깎는다).
struct BranchFilter {
    Name boneName;
    int32 blendDepth = 0;
};

} // namespace rocks

#pragma once

#include <Core/Containers/Span.h>
#include <PoseRetarget/RetargetChainPair.h>
#include <PoseRetarget/RetargetSide.h>
#include <PoseRetargetTools/RetargetAlignSide.h>

namespace rocks {

// 리타깃 pose를 상대에 맞추는 데 쓰는 것이다(Docs/Design/PoseRetarget 7.4절). 모두 빌린다.
struct RetargetAlignInput {
    // 맞출 쪽과 상대다.
    RetargetAlignSide align;
    RetargetAlignSide match;
    // 연결의 사슬 짝이다(RetargetBinding::ChainPairs).
    Span<const RetargetChainPair> pairs{};
    // align이 어느 쪽인지다.
    RetargetSide side = RetargetSide::Target;
};

} // namespace rocks

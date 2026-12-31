#pragma once

#include <Base/Types.h>

namespace rocks::editor {

// 지켜보는 노드의 자세가 지금 어떤지다(Docs/Design/AnimationGraph 28.3절).
enum class AnimationGraphPoseWatchState : uint8 {
    // 볼 대상이 없다.
    NoTarget,
    // 대상에서 이 창의 그래프가 돌지 않거나, 이 창이 검사한 적이 없는 판이 돈다.
    OtherVersion,
    // 부탁했고 다음 평가를 기다린다.
    Waiting,
    // 마지막 평가에서 그 노드가 돌지 않았다. 도는 판에 그 노드가 없는 때도 이것이다.
    NotEvaluated,
    // 자세가 있다.
    Captured
};

} // namespace rocks::editor

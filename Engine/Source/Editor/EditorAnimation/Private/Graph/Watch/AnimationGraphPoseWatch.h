#pragma once

#include <Base/Guid.h>
#include <Base/Types.h>
#include <Core/Math/Color.h>

namespace rocks::editor {

// 자세를 지켜보는 노드 하나다(Docs/Design/AnimationGraph 28.3절).
struct AnimationGraphPoseWatch {
    Guid node{};
    // 뼈대와 노드의 눈의 색이다. 알파는 늘 1이다.
    LinearColor color{};
    // 켠 차례다. 1부터 커지고 다시 쓰지 않는다. 임시인 것이 남게 되거나 거꾸로 되면 새로 받는다.
    uint64 order = 0;
    bool isVisible = true;
    // 고른 동안만 본다(Watch Selected Nodes).
    bool isTemporary = false;
    // 노드가 문서에 있는지다. 지운 노드의 것은 보이지 않게 남아, 실행 취소로 돌아오면 이어진다.
    bool isPresent = true;
};

} // namespace rocks::editor

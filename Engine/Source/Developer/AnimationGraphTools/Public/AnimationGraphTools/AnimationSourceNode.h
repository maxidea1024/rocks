#pragma once

#include <Base/Guid.h>

namespace rocks {

// 문서의 노드 하나다. 접은 그래프 안의 노드면 graph는 그 접은 그래프다.
struct AnimationSourceNode {
    Guid graph;
    Guid node;

    friend bool operator==(const AnimationSourceNode&,
                           const AnimationSourceNode&) noexcept = default;
};

} // namespace rocks

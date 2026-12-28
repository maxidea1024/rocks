#pragma once

#include <Base/Guid.h>

namespace rocks {

// 문서의 노드 하나의 자리다. 접힌 그래프 안의 노드는 그 접힌 그래프로 적는다.
struct ControlRigSourceNode {
    Guid graph;
    Guid node;

    friend constexpr bool operator==(const ControlRigSourceNode&,
                                     const ControlRigSourceNode&) noexcept = default;
};

} // namespace rocks

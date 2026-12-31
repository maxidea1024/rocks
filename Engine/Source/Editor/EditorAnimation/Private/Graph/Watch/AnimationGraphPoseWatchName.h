#pragma once

#include <Base/Guid.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/String.h>

namespace rocks::editor {

// 지켜보는 노드의 이름이다(Docs/Design/AnimationGraph 28.5절).
struct AnimationGraphPoseWatchName {
    explicit AnimationGraphPoseWatchName(Allocator& allocator) noexcept
        : name(allocator), graphName(allocator) {
    }

    Guid node{};
    // 노드가 있는 그래프다.
    Guid graph{};
    // 노드의 표시 이름이다. 같은 이름이 앞에 있으면 뒤에 "(2)"처럼 번호가 붙는다.
    String name;
    // 하위 그래프의 이름이다. 주 그래프면 에셋의 이름이다.
    String graphName;
};

} // namespace rocks::editor

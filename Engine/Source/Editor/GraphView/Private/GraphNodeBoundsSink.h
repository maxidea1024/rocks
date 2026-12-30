#pragma once

#include <Base/Types.h>

namespace rocks::editor {

// 노드 요소가 자기 자리나 크기가 바뀐 것을 알리는 곳이다(Docs/Design/NodeGraph 11.4.16절 GD-V133).
// 노드 층이 구현한다. 노드 요소는 층에 들어 있는 동안만 부른다.
class GraphNodeBoundsSink {
public:
    // key는 층이 GraphNodeElement::SetBoundsSink로 준 값이다. 측정 안에서도 불린다.
    virtual void NoteNodeBounds(uint32 key) noexcept = 0;

protected:
    ~GraphNodeBoundsSink() noexcept = default;
};

} // namespace rocks::editor

#pragma once

#include <Base/Types.h>
#include <Core/Text/StringView.h>

// 노드에 붙이려는 이름을 검사한 결과다(Docs/Design/NodeGraph 11.4.21절 GD-V160).
namespace rocks::nodegraph {

// 이름을 쓸 수 없는 까닭이다.
enum class NodeNameIssue : uint8 {
    None,
    Empty,
    // 다른 노드가 쓰고 있다.
    Taken,
    InvalidCharacter,
    // 도메인이 다른 뜻으로 쓰는 이름이다.
    Reserved,
    TooLong
};

struct NodeNameCheck {
    // 이름을 쓸 수 있는지다.
    bool IsValid() const noexcept {
        return issue == NodeNameIssue::None;
    }

    NodeNameIssue issue = NodeNameIssue::None;
    // InvalidCharacter일 때 쓸 수 없는 글자다. 글은 schema 등록 동안 산다.
    StringView invalidCharacter{};
};

} // namespace rocks::nodegraph

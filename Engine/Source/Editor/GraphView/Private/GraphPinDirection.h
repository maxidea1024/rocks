#pragma once

#include <NodeGraph/GraphDocument.h>

namespace rocks::editor {

// 이어질 상대 핀의 방향이다.
constexpr nodegraph::PinDirection OppositePinDirection(nodegraph::PinDirection direction) noexcept {
    return direction == nodegraph::PinDirection::Input ? nodegraph::PinDirection::Output
                                                       : nodegraph::PinDirection::Input;
}

} // namespace rocks::editor

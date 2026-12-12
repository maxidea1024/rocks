#include "GraphPinPressRules.h"

namespace rocks::editor {

GraphPinPress PinPressFor(const GraphPointerModifiers& modifiers, bool linked,
                          bool readOnly) noexcept {
    if (readOnly) {
        return GraphPinPress::Ignore;
    }

    // Alt가 먼저다(UE 438행 — 다른 수식키와 함께여도 끊는다).
    if (modifiers.alt) {
        return linked ? GraphPinPress::BreakLinks : GraphPinPress::Ignore;
    }

    if ((modifiers.control || modifiers.shift) && linked) {
        return modifiers.control ? GraphPinPress::MoveLinks : GraphPinPress::CopyLinks;
    }

    // 간선 없는 Shift는 핀 표시(UE MarkedPin — NG6)라 drag하지 않는다(UE 119행).
    if (modifiers.shift) {
        return GraphPinPress::Ignore;
    }

    return GraphPinPress::Connect;
}

GraphWirePress WirePressFor(const GraphPointerModifiers& modifiers, bool readOnly) noexcept {
    if (readOnly) {
        return GraphWirePress::Marquee;
    }

    if (modifiers.alt) {
        return GraphWirePress::BreakLink;
    }

    return modifiers.control ? GraphWirePress::MoveLink : GraphWirePress::Marquee;
}

} // namespace rocks::editor

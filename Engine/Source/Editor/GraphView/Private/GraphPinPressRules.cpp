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

    if (modifiers.control && linked) {
        return GraphPinPress::MoveLinks;
    }

    return modifiers.shift ? GraphPinPress::Mark : GraphPinPress::Connect;
}

GraphWirePress WirePressFor(const GraphPointerModifiers& modifiers, bool readOnly) noexcept {
    if (readOnly) {
        return GraphWirePress::Marquee;
    }

    if (modifiers.alt) {
        return GraphWirePress::Slice;
    }

    return modifiers.control ? GraphWirePress::MoveLink : GraphWirePress::Marquee;
}

} // namespace rocks::editor

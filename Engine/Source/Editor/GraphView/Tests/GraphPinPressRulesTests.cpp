#include "../Private/GraphPinPressRules.h"

#include <TestSupport/Test.h>

// 핀·연결선 누름 수식키 규칙 시험이다(Docs/Design/NodeGraph 11.4절 NG5d2 GD-V38·GD-V39 — UE
// SGraphPin::OnPinMouseDown·SGraphPanel::OnMouseButtonDown 순서).

using namespace rocks;

namespace graph_pin_press_rules_tests_file {

using editor::GraphPinPress;
using editor::GraphPointerModifiers;
using editor::GraphWirePress;
using editor::PinPressFor;
using editor::WirePressFor;

namespace {

constexpr GraphPointerModifiers NoKeys{};
constexpr GraphPointerModifiers AltKey{.alt = true};
constexpr GraphPointerModifiers ControlKey{.control = true};
constexpr GraphPointerModifiers ShiftKey{.shift = true};
constexpr GraphPointerModifiers ControlShiftKeys{.control = true, .shift = true};
constexpr GraphPointerModifiers AltControlKeys{.control = true, .alt = true};

} // namespace

TEST(GraphView_PinPressRules) {
    // 간선 있는 핀.
    CHECK(PinPressFor(NoKeys, true, false) == GraphPinPress::Connect);
    CHECK(PinPressFor(AltKey, true, false) == GraphPinPress::BreakLinks);
    CHECK(PinPressFor(ControlKey, true, false) == GraphPinPress::MoveLinks);
    CHECK(PinPressFor(ShiftKey, true, false) == GraphPinPress::CopyLinks);
    CHECK(PinPressFor(ControlShiftKeys, true, false) == GraphPinPress::MoveLinks);
    // Alt가 먼저다.
    CHECK(PinPressFor(AltControlKeys, true, false) == GraphPinPress::BreakLinks);

    // 간선 없는 핀.
    CHECK(PinPressFor(NoKeys, false, false) == GraphPinPress::Connect);
    CHECK(PinPressFor(AltKey, false, false) == GraphPinPress::Ignore);
    CHECK(PinPressFor(ControlKey, false, false) == GraphPinPress::Connect);
    CHECK(PinPressFor(ShiftKey, false, false) == GraphPinPress::Ignore);
    CHECK(PinPressFor(ControlShiftKeys, false, false) == GraphPinPress::Ignore);
    CHECK(PinPressFor(AltControlKeys, false, false) == GraphPinPress::Ignore);

    // 읽기 전용은 늘 Ignore다.
    const GraphPointerModifiers all[] = {NoKeys,   AltKey,           ControlKey,
                                         ShiftKey, ControlShiftKeys, AltControlKeys};
    for (const GraphPointerModifiers& modifiers : all) {
        CHECK(PinPressFor(modifiers, true, true) == GraphPinPress::Ignore);
        CHECK(PinPressFor(modifiers, false, true) == GraphPinPress::Ignore);
        CHECK(WirePressFor(modifiers, true) == GraphWirePress::Marquee);
    }

    // 연결선 누름.
    CHECK(WirePressFor(NoKeys, false) == GraphWirePress::Marquee);
    CHECK(WirePressFor(AltKey, false) == GraphWirePress::BreakLink);
    CHECK(WirePressFor(ControlKey, false) == GraphWirePress::MoveLink);
    CHECK(WirePressFor(ShiftKey, false) == GraphWirePress::Marquee);
    CHECK(WirePressFor(ControlShiftKeys, false) == GraphWirePress::MoveLink);
    CHECK(WirePressFor(AltControlKeys, false) == GraphWirePress::BreakLink);
}

} // namespace graph_pin_press_rules_tests_file

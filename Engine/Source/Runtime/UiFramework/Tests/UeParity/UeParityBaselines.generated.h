// Generated file. Do not edit by hand: Rocks.ToolTests ue-ui-parity-tables --root . --write
// Generator version 1. Unreal Engine 5.8.4 changelist 58902052.
// Scenes: Extras/UeUiParityDump/Scenes. Baselines: Extras/UeUiParityDump/Baselines.
#pragma once

#include "UeParityTypes.h"

namespace rocks::ui::ue_parity {

// clang-format off
inline constexpr NodeDesc StackAutoFillMaxNodes[] = {
    {"stack", NodeType::VStack, NoIndex, 0.0f, 0.0f, false, 0, 0, 0, SlotRule::Auto, 1.0f, 0.0f, 0.0f},
    {"auto", NodeType::Probe, 0, 40.0f, 20.0f, false, 0, 0, 0, SlotRule::Auto, 1.0f, 0.0f, 0.0f},
    {"fill1", NodeType::Probe, 0, 30.0f, 10.0f, false, 0, 0, 0, SlotRule::Fill, 1.0f, 0.0f, 0.0f},
    {"fill2", NodeType::Probe, 0, 30.0f, 10.0f, false, 0, 0, 0, SlotRule::Fill, 2.0f, 0.0f, 50.0f},
};
inline constexpr LayoutLine StackAutoFillMaxLayout[] = {
    {0, 0.0f, 0.0f, 100.0f, 200.0f, 1.0f},
    {1, 0.0f, 0.0f, 100.0f, 20.0f, 1.0f},
    {2, 0.0f, 20.0f, 100.0f, 60.0f, 1.0f},
    {3, 0.0f, 80.0f, 100.0f, 50.0f, 1.0f},
};
inline constexpr SceneDesc StackAutoFillMaxScene = {"StackAutoFillMax", ParitySuite::Layout, 100.0f, 200.0f, 1.0f, 1, StackAutoFillMaxNodes, {}, StackAutoFillMaxLayout, {}, {}};

inline constexpr NodeDesc PointerDownUpNodes[] = {
    {"root", NodeType::Probe, NoIndex, 0.0f, 0.0f, false, 0, 0, 0, SlotRule::Auto, 1.0f, 0.0f, 0.0f},
    {"row", NodeType::HStack, 0, 0.0f, 0.0f, false, 0, 0, 0, SlotRule::Auto, 1.0f, 0.0f, 0.0f},
    {"a", NodeType::Probe, 1, 50.0f, 50.0f, false, EventBit(ParityEvent::PointerDown) | EventBit(ParityEvent::PointerUp), 0, 0, SlotRule::Auto, 1.0f, 0.0f, 0.0f},
    {"b", NodeType::Probe, 1, 50.0f, 50.0f, false, 0, 0, 0, SlotRule::Auto, 1.0f, 0.0f, 0.0f},
};
inline constexpr StepDesc PointerDownUpSteps[] = {
    {"moveB", StepKind::Move, 75.0f, 25.0f, ParityButton::Left, "", NoIndex, 0},
    {"downB", StepKind::Down, 75.0f, 25.0f, ParityButton::Left, "", NoIndex, 0},
    {"upB", StepKind::Up, 75.0f, 25.0f, ParityButton::Left, "", NoIndex, 0},
    {"moveA", StepKind::Move, 25.0f, 25.0f, ParityButton::Left, "", NoIndex, 0},
    {"downA", StepKind::Down, 25.0f, 25.0f, ParityButton::Left, "", NoIndex, 0},
    {"upA", StepKind::Up, 25.0f, 25.0f, ParityButton::Left, "", NoIndex, 0},
};
inline constexpr LayoutLine PointerDownUpLayout[] = {
    {0, 0.0f, 0.0f, 200.0f, 100.0f, 1.0f},
    {1, 0.0f, 0.0f, 200.0f, 100.0f, 1.0f},
    {2, 0.0f, 0.0f, 50.0f, 100.0f, 1.0f},
    {3, 50.0f, 0.0f, 50.0f, 100.0f, 1.0f},
};
inline constexpr RecordLine PointerDownUpRecords[] = {
    {0, 3, ParityEvent::PointerEnter, ParityPhase::Direct, ParityResult::None},
    {0, 0, ParityEvent::PointerEnter, ParityPhase::Direct, ParityResult::None},
    {0, 3, ParityEvent::PointerMove, ParityPhase::Bubble, ParityResult::Unhandled},
    {0, 0, ParityEvent::PointerMove, ParityPhase::Bubble, ParityResult::Unhandled},
    {1, 0, ParityEvent::PointerDown, ParityPhase::Preview, ParityResult::Unhandled},
    {1, 3, ParityEvent::PointerDown, ParityPhase::Preview, ParityResult::Unhandled},
    {1, 3, ParityEvent::PointerDown, ParityPhase::Bubble, ParityResult::Unhandled},
    {1, 0, ParityEvent::PointerDown, ParityPhase::Bubble, ParityResult::Unhandled},
    {2, 3, ParityEvent::PointerUp, ParityPhase::Bubble, ParityResult::Unhandled},
    {2, 0, ParityEvent::PointerUp, ParityPhase::Bubble, ParityResult::Unhandled},
    {3, 3, ParityEvent::PointerLeave, ParityPhase::Direct, ParityResult::None},
    {3, 2, ParityEvent::PointerEnter, ParityPhase::Direct, ParityResult::None},
    {3, 2, ParityEvent::PointerMove, ParityPhase::Bubble, ParityResult::Unhandled},
    {3, 0, ParityEvent::PointerMove, ParityPhase::Bubble, ParityResult::Unhandled},
    {4, 0, ParityEvent::PointerDown, ParityPhase::Preview, ParityResult::Unhandled},
    {4, 2, ParityEvent::PointerDown, ParityPhase::Preview, ParityResult::Unhandled},
    {4, 2, ParityEvent::PointerDown, ParityPhase::Bubble, ParityResult::Handled},
    {5, 2, ParityEvent::PointerUp, ParityPhase::Bubble, ParityResult::Handled},
};
inline constexpr UserLine PointerDownUpUsers[] = {
    {0, NoIndex, NoIndex, ParityFocusCause::None},
    {0, NoIndex, WindowIndex, ParityFocusCause::Pointer},
    {0, NoIndex, WindowIndex, ParityFocusCause::Pointer},
    {0, NoIndex, WindowIndex, ParityFocusCause::Pointer},
    {0, NoIndex, WindowIndex, ParityFocusCause::Pointer},
    {0, NoIndex, WindowIndex, ParityFocusCause::Pointer},
};
inline constexpr StateLine PointerDownUpStates[] = {
    {0, Span<const UserLine>(PointerDownUpUsers + 0, 1)},
    {1, Span<const UserLine>(PointerDownUpUsers + 1, 1)},
    {2, Span<const UserLine>(PointerDownUpUsers + 2, 1)},
    {3, Span<const UserLine>(PointerDownUpUsers + 3, 1)},
    {4, Span<const UserLine>(PointerDownUpUsers + 4, 1)},
    {5, Span<const UserLine>(PointerDownUpUsers + 5, 1)},
};
inline constexpr SceneDesc PointerDownUpScene = {"PointerDownUp", ParitySuite::Routing, 200.0f, 100.0f, 1.0f, 1, PointerDownUpNodes, PointerDownUpSteps, PointerDownUpLayout, PointerDownUpRecords, PointerDownUpStates};

inline constexpr SceneDesc Scenes[] = {
    StackAutoFillMaxScene,
    PointerDownUpScene,
};
// clang-format on

} // namespace rocks::ui::ue_parity

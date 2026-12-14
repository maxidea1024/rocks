// Generated file. Do not edit by hand: Rocks.ToolTests ue-ui-parity-tables --root . --write
// Generator version 1. Unreal Engine 5.8.4 changelist 58902052.
// Scenes: Extras/UeUiParityDump/Scenes. Baselines: Extras/UeUiParityDump/Baselines.
#pragma once

#include "UeParityTypes.h"

namespace rocks::ui::ue_parity {

// clang-format off
inline constexpr NodeDesc StackAutoFillMaxNodes[] = {
    {.id = "stack", .type = NodeType::VStack, .parent = NoIndex, .visibility = ParityVisibility::Visible, .stack = {.flow = ParityFlow::Inherit}},
    {.id = "auto", .type = NodeType::Probe, .parent = 0, .visibility = ParityVisibility::Visible, .probe = {.size = {40.0f, 20.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.rule = SlotRule::Auto, .weight = 1.0f, .shrink = 1.0f, .minSize = 0.0f, .maxSize = 0.0f, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
    {.id = "fill1", .type = NodeType::Probe, .parent = 0, .visibility = ParityVisibility::Visible, .probe = {.size = {30.0f, 10.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.rule = SlotRule::Fill, .weight = 1.0f, .shrink = 1.0f, .minSize = 0.0f, .maxSize = 0.0f, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
    {.id = "fill2", .type = NodeType::Probe, .parent = 0, .visibility = ParityVisibility::Visible, .probe = {.size = {30.0f, 10.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.rule = SlotRule::Fill, .weight = 2.0f, .shrink = 2.0f, .minSize = 0.0f, .maxSize = 50.0f, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
};
inline constexpr LayoutLine StackAutoFillMaxLayout[] = {
    {0, 0.0f, 0.0f, 100.0f, 200.0f, 1.0f},
    {1, 0.0f, 0.0f, 100.0f, 20.0f, 1.0f},
    {2, 0.0f, 20.0f, 100.0f, 60.0f, 1.0f},
    {3, 0.0f, 80.0f, 100.0f, 50.0f, 1.0f},
};
inline constexpr SceneDesc StackAutoFillMaxScene = {"StackAutoFillMax", ParitySuite::Layout, 100.0f, 200.0f, 1.0f, 1.0f, 1, StackAutoFillMaxNodes, {}, StackAutoFillMaxLayout, {}, {}};

inline constexpr NodeDesc StackShortSpaceNodes[] = {
    {.id = "row", .type = NodeType::HStack, .parent = NoIndex, .visibility = ParityVisibility::Visible, .stack = {.flow = ParityFlow::Inherit}},
    {.id = "auto", .type = NodeType::Probe, .parent = 0, .visibility = ParityVisibility::Visible, .probe = {.size = {40.0f, 10.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.rule = SlotRule::Auto, .weight = 1.0f, .shrink = 1.0f, .minSize = 0.0f, .maxSize = 0.0f, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
    {.id = "content1", .type = NodeType::Probe, .parent = 0, .visibility = ParityVisibility::Visible, .probe = {.size = {50.0f, 10.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.rule = SlotRule::FillContent, .weight = 1.0f, .shrink = 1.0f, .minSize = 0.0f, .maxSize = 0.0f, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
    {.id = "content2", .type = NodeType::Probe, .parent = 0, .visibility = ParityVisibility::Visible, .probe = {.size = {50.0f, 10.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.rule = SlotRule::FillContent, .weight = 1.0f, .shrink = 3.0f, .minSize = 0.0f, .maxSize = 0.0f, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
};
inline constexpr LayoutLine StackShortSpaceLayout[] = {
    {0, 0.0f, 0.0f, 100.0f, 40.0f, 1.0f},
    {1, 0.0f, 0.0f, 40.0f, 40.0f, 1.0f},
    {2, 40.0f, 0.0f, 40.0f, 40.0f, 1.0f},
    {3, 80.0f, 0.0f, 20.0f, 40.0f, 1.0f},
};
inline constexpr SceneDesc StackShortSpaceScene = {"StackShortSpace", ParitySuite::Layout, 100.0f, 40.0f, 1.0f, 1.0f, 1, StackShortSpaceNodes, {}, StackShortSpaceLayout, {}, {}};

inline constexpr NodeDesc StackFillContentGrowNodes[] = {
    {.id = "row", .type = NodeType::HStack, .parent = NoIndex, .visibility = ParityVisibility::Visible, .stack = {.flow = ParityFlow::Inherit}},
    {.id = "content1", .type = NodeType::Probe, .parent = 0, .visibility = ParityVisibility::Visible, .probe = {.size = {30.0f, 10.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.rule = SlotRule::FillContent, .weight = 1.0f, .shrink = 1.0f, .minSize = 0.0f, .maxSize = 0.0f, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
    {.id = "content2", .type = NodeType::Probe, .parent = 0, .visibility = ParityVisibility::Visible, .probe = {.size = {50.0f, 10.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.rule = SlotRule::FillContent, .weight = 3.0f, .shrink = 3.0f, .minSize = 0.0f, .maxSize = 0.0f, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
    {.id = "fill", .type = NodeType::Probe, .parent = 0, .visibility = ParityVisibility::Visible, .probe = {.size = {10.0f, 10.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.rule = SlotRule::Fill, .weight = 1.0f, .shrink = 1.0f, .minSize = 0.0f, .maxSize = 0.0f, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
};
inline constexpr LayoutLine StackFillContentGrowLayout[] = {
    {0, 0.0f, 0.0f, 200.0f, 40.0f, 1.0f},
    {1, 0.0f, 0.0f, 50.0f, 40.0f, 1.0f},
    {2, 50.0f, 0.0f, 110.0f, 40.0f, 1.0f},
    {3, 160.0f, 0.0f, 40.0f, 40.0f, 1.0f},
};
inline constexpr SceneDesc StackFillContentGrowScene = {"StackFillContentGrow", ParitySuite::Layout, 200.0f, 40.0f, 1.0f, 1.0f, 1, StackFillContentGrowNodes, {}, StackFillContentGrowLayout, {}, {}};

inline constexpr NodeDesc StackMinMaxNodes[] = {
    {.id = "stack", .type = NodeType::VStack, .parent = NoIndex, .visibility = ParityVisibility::Visible, .stack = {.flow = ParityFlow::Inherit}},
    {.id = "autoMax", .type = NodeType::Probe, .parent = 0, .visibility = ParityVisibility::Visible, .probe = {.size = {20.0f, 60.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.rule = SlotRule::Auto, .weight = 1.0f, .shrink = 1.0f, .minSize = 0.0f, .maxSize = 40.0f, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
    {.id = "fillMin", .type = NodeType::Probe, .parent = 0, .visibility = ParityVisibility::Visible, .probe = {.size = {20.0f, 10.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.rule = SlotRule::Fill, .weight = 1.0f, .shrink = 1.0f, .minSize = 80.0f, .maxSize = 0.0f, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
    {.id = "fillMax", .type = NodeType::Probe, .parent = 0, .visibility = ParityVisibility::Visible, .probe = {.size = {20.0f, 10.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.rule = SlotRule::Fill, .weight = 1.0f, .shrink = 1.0f, .minSize = 0.0f, .maxSize = 30.0f, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
    {.id = "fill", .type = NodeType::Probe, .parent = 0, .visibility = ParityVisibility::Visible, .probe = {.size = {20.0f, 10.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.rule = SlotRule::Fill, .weight = 2.0f, .shrink = 2.0f, .minSize = 0.0f, .maxSize = 0.0f, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
};
inline constexpr LayoutLine StackMinMaxLayout[] = {
    {0, 0.0f, 0.0f, 100.0f, 200.0f, 1.0f},
    {1, 0.0f, 0.0f, 100.0f, 40.0f, 1.0f},
    {2, 0.0f, 40.0f, 100.0f, 80.0f, 1.0f},
    {3, 0.0f, 120.0f, 100.0f, 30.0f, 1.0f},
    {4, 0.0f, 150.0f, 100.0f, 80.0f, 1.0f},
};
inline constexpr SceneDesc StackMinMaxScene = {"StackMinMax", ParitySuite::Layout, 100.0f, 200.0f, 1.0f, 1.0f, 1, StackMinMaxNodes, {}, StackMinMaxLayout, {}, {}};

inline constexpr NodeDesc VStackPaddingAlignNodes[] = {
    {.id = "stack", .type = NodeType::VStack, .parent = NoIndex, .visibility = ParityVisibility::Visible, .stack = {.flow = ParityFlow::Inherit}},
    {.id = "center", .type = NodeType::Probe, .parent = 0, .visibility = ParityVisibility::Visible, .probe = {.size = {30.0f, 20.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.rule = SlotRule::Auto, .weight = 1.0f, .shrink = 1.0f, .minSize = 0.0f, .maxSize = 0.0f, .padding = {5.0f, 6.0f, 7.0f, 8.0f}, .hAlign = ParityAlign::Center, .vAlign = ParityAlign::Fill}},
    {.id = "end", .type = NodeType::Probe, .parent = 0, .visibility = ParityVisibility::Visible, .probe = {.size = {30.0f, 20.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.rule = SlotRule::Auto, .weight = 1.0f, .shrink = 1.0f, .minSize = 0.0f, .maxSize = 0.0f, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::End, .vAlign = ParityAlign::Start}},
    {.id = "fillCenter", .type = NodeType::Probe, .parent = 0, .visibility = ParityVisibility::Visible, .probe = {.size = {20.0f, 20.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.rule = SlotRule::Fill, .weight = 1.0f, .shrink = 1.0f, .minSize = 0.0f, .maxSize = 0.0f, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Start, .vAlign = ParityAlign::Center}},
    {.id = "fillEnd", .type = NodeType::Probe, .parent = 0, .visibility = ParityVisibility::Visible, .probe = {.size = {20.0f, 20.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.rule = SlotRule::Fill, .weight = 1.0f, .shrink = 1.0f, .minSize = 0.0f, .maxSize = 0.0f, .padding = {3.0f, 4.0f, 5.0f, 6.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::End}},
};
inline constexpr LayoutLine VStackPaddingAlignLayout[] = {
    {0, 0.0f, 0.0f, 120.0f, 200.0f, 1.0f},
    {1, 43.0f, 6.0f, 30.0f, 20.0f, 1.0f},
    {2, 90.0f, 34.0f, 30.0f, 20.0f, 1.0f},
    {3, 0.0f, 78.0f, 20.0f, 20.0f, 1.0f},
    {4, 3.0f, 174.0f, 112.0f, 20.0f, 1.0f},
};
inline constexpr SceneDesc VStackPaddingAlignScene = {"VStackPaddingAlign", ParitySuite::Layout, 120.0f, 200.0f, 1.0f, 1.0f, 1, VStackPaddingAlignNodes, {}, VStackPaddingAlignLayout, {}, {}};

inline constexpr NodeDesc HStackPaddingAlignNodes[] = {
    {.id = "row", .type = NodeType::HStack, .parent = NoIndex, .visibility = ParityVisibility::Visible, .stack = {.flow = ParityFlow::Inherit}},
    {.id = "top", .type = NodeType::Probe, .parent = 0, .visibility = ParityVisibility::Visible, .probe = {.size = {20.0f, 20.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.rule = SlotRule::Auto, .weight = 1.0f, .shrink = 1.0f, .minSize = 0.0f, .maxSize = 0.0f, .padding = {5.0f, 6.0f, 7.0f, 8.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Start}},
    {.id = "center", .type = NodeType::Probe, .parent = 0, .visibility = ParityVisibility::Visible, .probe = {.size = {20.0f, 20.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.rule = SlotRule::Auto, .weight = 1.0f, .shrink = 1.0f, .minSize = 0.0f, .maxSize = 0.0f, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Center}},
    {.id = "fillRight", .type = NodeType::Probe, .parent = 0, .visibility = ParityVisibility::Visible, .probe = {.size = {20.0f, 20.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.rule = SlotRule::Fill, .weight = 1.0f, .shrink = 1.0f, .minSize = 0.0f, .maxSize = 0.0f, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::End, .vAlign = ParityAlign::End}},
    {.id = "fillCenter", .type = NodeType::Probe, .parent = 0, .visibility = ParityVisibility::Visible, .probe = {.size = {20.0f, 20.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.rule = SlotRule::Fill, .weight = 1.0f, .shrink = 1.0f, .minSize = 0.0f, .maxSize = 0.0f, .padding = {2.0f, 0.0f, 8.0f, 0.0f}, .hAlign = ParityAlign::Center, .vAlign = ParityAlign::Fill}},
};
inline constexpr LayoutLine HStackPaddingAlignLayout[] = {
    {0, 0.0f, 0.0f, 200.0f, 60.0f, 1.0f},
    {1, 5.0f, 6.0f, 20.0f, 20.0f, 1.0f},
    {2, 32.0f, 20.0f, 20.0f, 20.0f, 1.0f},
    {3, 101.0f, 40.0f, 20.0f, 20.0f, 1.0f},
    {4, 144.5f, 0.0f, 20.0f, 60.0f, 1.0f},
};
inline constexpr SceneDesc HStackPaddingAlignScene = {"HStackPaddingAlign", ParitySuite::Layout, 200.0f, 60.0f, 1.0f, 1.0f, 1, HStackPaddingAlignNodes, {}, HStackPaddingAlignLayout, {}, {}};

inline constexpr NodeDesc StackRightToLeftNodes[] = {
    {.id = "row", .type = NodeType::HStack, .parent = NoIndex, .visibility = ParityVisibility::Visible, .stack = {.flow = ParityFlow::RightToLeft}},
    {.id = "first", .type = NodeType::Probe, .parent = 0, .visibility = ParityVisibility::Visible, .probe = {.size = {20.0f, 10.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.rule = SlotRule::Auto, .weight = 1.0f, .shrink = 1.0f, .minSize = 0.0f, .maxSize = 0.0f, .padding = {4.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
    {.id = "inner", .type = NodeType::HStack, .parent = 0, .visibility = ParityVisibility::Visible, .stack = {.flow = ParityFlow::Inherit}, .slot = {.rule = SlotRule::Auto, .weight = 1.0f, .shrink = 1.0f, .minSize = 0.0f, .maxSize = 0.0f, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
    {.id = "innerA", .type = NodeType::Probe, .parent = 2, .visibility = ParityVisibility::Visible, .probe = {.size = {10.0f, 10.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.rule = SlotRule::Auto, .weight = 1.0f, .shrink = 1.0f, .minSize = 0.0f, .maxSize = 0.0f, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
    {.id = "innerB", .type = NodeType::Probe, .parent = 2, .visibility = ParityVisibility::Visible, .probe = {.size = {15.0f, 10.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.rule = SlotRule::Auto, .weight = 1.0f, .shrink = 1.0f, .minSize = 0.0f, .maxSize = 0.0f, .padding = {3.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
    {.id = "layers", .type = NodeType::Overlay, .parent = 0, .visibility = ParityVisibility::Visible, .slot = {.rule = SlotRule::Fill, .weight = 1.0f, .shrink = 1.0f, .minSize = 0.0f, .maxSize = 0.0f, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
    {.id = "layerStart", .type = NodeType::Probe, .parent = 5, .visibility = ParityVisibility::Visible, .probe = {.size = {10.0f, 10.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.padding = {5.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Start, .vAlign = ParityAlign::Fill}},
    {.id = "layerEnd", .type = NodeType::Probe, .parent = 5, .visibility = ParityVisibility::Visible, .probe = {.size = {10.0f, 10.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.padding = {0.0f, 0.0f, 7.0f, 0.0f}, .hAlign = ParityAlign::End, .vAlign = ParityAlign::Fill}},
    {.id = "layerCenter", .type = NodeType::Probe, .parent = 5, .visibility = ParityVisibility::Visible, .probe = {.size = {10.0f, 10.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.padding = {2.0f, 0.0f, 8.0f, 0.0f}, .hAlign = ParityAlign::Center, .vAlign = ParityAlign::Fill}},
    {.id = "box", .type = NodeType::Box, .parent = 0, .visibility = ParityVisibility::Visible, .box = {.width = 40.0f, .height = NoSize, .minWidth = NoSize, .minHeight = NoSize, .maxWidth = NoSize, .maxHeight = NoSize, .minAspect = NoSize, .maxAspect = NoSize, .padding = {6.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Start, .vAlign = ParityAlign::Fill}, .slot = {.rule = SlotRule::Auto, .weight = 1.0f, .shrink = 1.0f, .minSize = 0.0f, .maxSize = 0.0f, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
    {.id = "boxed", .type = NodeType::Probe, .parent = 9, .visibility = ParityVisibility::Visible, .probe = {.size = {10.0f, 10.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}},
    {.id = "ltr", .type = NodeType::HStack, .parent = 0, .visibility = ParityVisibility::Visible, .stack = {.flow = ParityFlow::LeftToRight}, .slot = {.rule = SlotRule::Auto, .weight = 1.0f, .shrink = 1.0f, .minSize = 0.0f, .maxSize = 0.0f, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
    {.id = "ltrA", .type = NodeType::Probe, .parent = 11, .visibility = ParityVisibility::Visible, .probe = {.size = {10.0f, 10.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.rule = SlotRule::Auto, .weight = 1.0f, .shrink = 1.0f, .minSize = 0.0f, .maxSize = 0.0f, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
    {.id = "ltrB", .type = NodeType::Probe, .parent = 11, .visibility = ParityVisibility::Visible, .probe = {.size = {12.0f, 10.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.rule = SlotRule::Auto, .weight = 1.0f, .shrink = 1.0f, .minSize = 0.0f, .maxSize = 0.0f, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
};
inline constexpr LayoutLine StackRightToLeftLayout[] = {
    {0, 0.0f, 0.0f, 300.0f, 60.0f, 1.0f},
    {1, 276.0f, 0.0f, 20.0f, 60.0f, 1.0f},
    {2, 248.0f, 0.0f, 28.0f, 60.0f, 1.0f},
    {3, 266.0f, 0.0f, 10.0f, 60.0f, 1.0f},
    {4, 248.0f, 0.0f, 15.0f, 60.0f, 1.0f},
    {5, 62.0f, 0.0f, 186.0f, 60.0f, 1.0f},
    {6, 233.0f, 0.0f, 10.0f, 60.0f, 1.0f},
    {7, 69.0f, 0.0f, 10.0f, 60.0f, 1.0f},
    {8, 156.0f, 0.0f, 10.0f, 60.0f, 1.0f},
    {9, 22.0f, 0.0f, 40.0f, 60.0f, 1.0f},
    {10, 28.0f, 0.0f, 10.0f, 60.0f, 1.0f},
    {11, 0.0f, 0.0f, 22.0f, 60.0f, 1.0f},
    {12, 0.0f, 0.0f, 10.0f, 60.0f, 1.0f},
    {13, 10.0f, 0.0f, 12.0f, 60.0f, 1.0f},
};
inline constexpr SceneDesc StackRightToLeftScene = {"StackRightToLeft", ParitySuite::Layout, 300.0f, 60.0f, 1.0f, 1.0f, 1, StackRightToLeftNodes, {}, StackRightToLeftLayout, {}, {}};

inline constexpr NodeDesc VStackRightToLeftNodes[] = {
    {.id = "stack", .type = NodeType::VStack, .parent = NoIndex, .visibility = ParityVisibility::Visible, .stack = {.flow = ParityFlow::RightToLeft}},
    {.id = "start", .type = NodeType::Probe, .parent = 0, .visibility = ParityVisibility::Visible, .probe = {.size = {20.0f, 10.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.rule = SlotRule::Auto, .weight = 1.0f, .shrink = 1.0f, .minSize = 0.0f, .maxSize = 0.0f, .padding = {5.0f, 0.0f, 9.0f, 0.0f}, .hAlign = ParityAlign::Start, .vAlign = ParityAlign::Fill}},
    {.id = "end", .type = NodeType::Probe, .parent = 0, .visibility = ParityVisibility::Visible, .probe = {.size = {20.0f, 10.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.rule = SlotRule::Auto, .weight = 1.0f, .shrink = 1.0f, .minSize = 0.0f, .maxSize = 0.0f, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::End, .vAlign = ParityAlign::Fill}},
    {.id = "center", .type = NodeType::Probe, .parent = 0, .visibility = ParityVisibility::Visible, .probe = {.size = {20.0f, 10.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.rule = SlotRule::Auto, .weight = 1.0f, .shrink = 1.0f, .minSize = 0.0f, .maxSize = 0.0f, .padding = {5.0f, 0.0f, 9.0f, 0.0f}, .hAlign = ParityAlign::Center, .vAlign = ParityAlign::Fill}},
};
inline constexpr LayoutLine VStackRightToLeftLayout[] = {
    {0, 0.0f, 0.0f, 100.0f, 100.0f, 1.0f},
    {1, 75.0f, 0.0f, 20.0f, 10.0f, 1.0f},
    {2, 0.0f, 10.0f, 20.0f, 10.0f, 1.0f},
    {3, 44.0f, 20.0f, 20.0f, 10.0f, 1.0f},
};
inline constexpr SceneDesc VStackRightToLeftScene = {"VStackRightToLeft", ParitySuite::Layout, 100.0f, 100.0f, 1.0f, 1.0f, 1, VStackRightToLeftNodes, {}, VStackRightToLeftLayout, {}, {}};

inline constexpr NodeDesc StackCollapsedNodes[] = {
    {.id = "stack", .type = NodeType::VStack, .parent = NoIndex, .visibility = ParityVisibility::Visible, .stack = {.flow = ParityFlow::Inherit}},
    {.id = "first", .type = NodeType::Probe, .parent = 0, .visibility = ParityVisibility::Visible, .probe = {.size = {20.0f, 10.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.rule = SlotRule::Auto, .weight = 1.0f, .shrink = 1.0f, .minSize = 0.0f, .maxSize = 0.0f, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
    {.id = "collapsed", .type = NodeType::Probe, .parent = 0, .visibility = ParityVisibility::Collapsed, .probe = {.size = {20.0f, 30.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.rule = SlotRule::Auto, .weight = 1.0f, .shrink = 1.0f, .minSize = 0.0f, .maxSize = 0.0f, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
    {.id = "hidden", .type = NodeType::Probe, .parent = 0, .visibility = ParityVisibility::Hidden, .probe = {.size = {20.0f, 30.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.rule = SlotRule::Auto, .weight = 1.0f, .shrink = 1.0f, .minSize = 0.0f, .maxSize = 0.0f, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
    {.id = "collapsedRow", .type = NodeType::HStack, .parent = 0, .visibility = ParityVisibility::Collapsed, .stack = {.flow = ParityFlow::Inherit}, .slot = {.rule = SlotRule::Fill, .weight = 1.0f, .shrink = 1.0f, .minSize = 0.0f, .maxSize = 0.0f, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
    {.id = "underCollapsed", .type = NodeType::Probe, .parent = 4, .visibility = ParityVisibility::Visible, .probe = {.size = {10.0f, 10.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.rule = SlotRule::Auto, .weight = 1.0f, .shrink = 1.0f, .minSize = 0.0f, .maxSize = 0.0f, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
    {.id = "fill", .type = NodeType::Probe, .parent = 0, .visibility = ParityVisibility::HitTestInvisible, .probe = {.size = {20.0f, 10.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.rule = SlotRule::Fill, .weight = 1.0f, .shrink = 1.0f, .minSize = 0.0f, .maxSize = 0.0f, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
    {.id = "wrapper", .type = NodeType::Probe, .parent = 0, .visibility = ParityVisibility::Visible, .probe = {.size = {5.0f, 5.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.rule = SlotRule::Auto, .weight = 1.0f, .shrink = 1.0f, .minSize = 0.0f, .maxSize = 0.0f, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
    {.id = "collapsedChild", .type = NodeType::Probe, .parent = 7, .visibility = ParityVisibility::Collapsed, .probe = {.size = {50.0f, 50.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}},
};
inline constexpr LayoutLine StackCollapsedLayout[] = {
    {0, 0.0f, 0.0f, 100.0f, 200.0f, 1.0f},
    {1, 0.0f, 0.0f, 100.0f, 10.0f, 1.0f},
    {3, 0.0f, 10.0f, 100.0f, 30.0f, 1.0f},
    {6, 0.0f, 40.0f, 100.0f, 155.0f, 1.0f},
    {7, 0.0f, 195.0f, 100.0f, 5.0f, 1.0f},
};
inline constexpr SceneDesc StackCollapsedScene = {"StackCollapsed", ParitySuite::Layout, 100.0f, 200.0f, 1.0f, 1.0f, 1, StackCollapsedNodes, {}, StackCollapsedLayout, {}, {}};

inline constexpr NodeDesc BoxSizesNodes[] = {
    {.id = "stack", .type = NodeType::VStack, .parent = NoIndex, .visibility = ParityVisibility::Visible, .stack = {.flow = ParityFlow::Inherit}},
    {.id = "fixed", .type = NodeType::Box, .parent = 0, .visibility = ParityVisibility::Visible, .box = {.width = 50.0f, .height = 30.0f, .minWidth = NoSize, .minHeight = NoSize, .maxWidth = NoSize, .maxHeight = NoSize, .minAspect = NoSize, .maxAspect = NoSize, .padding = {2.0f, 3.0f, 4.0f, 5.0f}, .hAlign = ParityAlign::Center, .vAlign = ParityAlign::Center}, .slot = {.rule = SlotRule::Auto, .weight = 1.0f, .shrink = 1.0f, .minSize = 0.0f, .maxSize = 0.0f, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Start, .vAlign = ParityAlign::Fill}},
    {.id = "fixedChild", .type = NodeType::Probe, .parent = 1, .visibility = ParityVisibility::Visible, .probe = {.size = {10.0f, 10.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}},
    {.id = "minMax", .type = NodeType::Box, .parent = 0, .visibility = ParityVisibility::Visible, .box = {.width = NoSize, .height = NoSize, .minWidth = 60.0f, .minHeight = NoSize, .maxWidth = NoSize, .maxHeight = 15.0f, .minAspect = NoSize, .maxAspect = NoSize, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::End, .vAlign = ParityAlign::Start}, .slot = {.rule = SlotRule::Auto, .weight = 1.0f, .shrink = 1.0f, .minSize = 0.0f, .maxSize = 0.0f, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Start, .vAlign = ParityAlign::Fill}},
    {.id = "minMaxChild", .type = NodeType::Probe, .parent = 3, .visibility = ParityVisibility::Visible, .probe = {.size = {20.0f, 40.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}},
    {.id = "maxWidth", .type = NodeType::Box, .parent = 0, .visibility = ParityVisibility::Visible, .box = {.width = NoSize, .height = NoSize, .minWidth = NoSize, .minHeight = 25.0f, .maxWidth = 30.0f, .maxHeight = NoSize, .minAspect = NoSize, .maxAspect = NoSize, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}, .slot = {.rule = SlotRule::Auto, .weight = 1.0f, .shrink = 1.0f, .minSize = 0.0f, .maxSize = 0.0f, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Start, .vAlign = ParityAlign::Fill}},
    {.id = "maxWidthChild", .type = NodeType::Probe, .parent = 5, .visibility = ParityVisibility::Visible, .probe = {.size = {80.0f, 10.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}},
    {.id = "empty", .type = NodeType::Box, .parent = 0, .visibility = ParityVisibility::Visible, .box = {.width = 15.0f, .height = 12.0f, .minWidth = NoSize, .minHeight = NoSize, .maxWidth = NoSize, .maxHeight = NoSize, .minAspect = NoSize, .maxAspect = NoSize, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}, .slot = {.rule = SlotRule::Auto, .weight = 1.0f, .shrink = 1.0f, .minSize = 0.0f, .maxSize = 0.0f, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Start, .vAlign = ParityAlign::Fill}},
    {.id = "fill", .type = NodeType::Box, .parent = 0, .visibility = ParityVisibility::Visible, .box = {.width = NoSize, .height = NoSize, .minWidth = NoSize, .minHeight = NoSize, .maxWidth = NoSize, .maxHeight = NoSize, .minAspect = NoSize, .maxAspect = NoSize, .padding = {10.0f, 10.0f, 10.0f, 10.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}, .slot = {.rule = SlotRule::Fill, .weight = 1.0f, .shrink = 1.0f, .minSize = 0.0f, .maxSize = 0.0f, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
    {.id = "fillChild", .type = NodeType::Probe, .parent = 8, .visibility = ParityVisibility::Visible, .probe = {.size = {10.0f, 10.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}},
};
inline constexpr LayoutLine BoxSizesLayout[] = {
    {0, 0.0f, 0.0f, 200.0f, 300.0f, 1.0f},
    {1, 0.0f, 0.0f, 50.0f, 30.0f, 1.0f},
    {2, 18.0f, 8.0f, 10.0f, 10.0f, 1.0f},
    {3, 0.0f, 30.0f, 60.0f, 15.0f, 1.0f},
    {4, 40.0f, 30.0f, 20.0f, 15.0f, 1.0f},
    {5, 0.0f, 45.0f, 30.0f, 25.0f, 1.0f},
    {6, 0.0f, 45.0f, 30.0f, 25.0f, 1.0f},
    {7, 0.0f, 70.0f, 15.0f, 12.0f, 1.0f},
    {8, 0.0f, 82.0f, 200.0f, 218.0f, 1.0f},
    {9, 10.0f, 92.0f, 180.0f, 198.0f, 1.0f},
};
inline constexpr SceneDesc BoxSizesScene = {"BoxSizes", ParitySuite::Layout, 200.0f, 300.0f, 1.0f, 1.0f, 1, BoxSizesNodes, {}, BoxSizesLayout, {}, {}};

inline constexpr NodeDesc BoxAspectNodes[] = {
    {.id = "stack", .type = NodeType::VStack, .parent = NoIndex, .visibility = ParityVisibility::Visible, .stack = {.flow = ParityFlow::Inherit}},
    {.id = "wide", .type = NodeType::Box, .parent = 0, .visibility = ParityVisibility::Visible, .box = {.width = NoSize, .height = NoSize, .minWidth = NoSize, .minHeight = NoSize, .maxWidth = NoSize, .maxHeight = NoSize, .minAspect = 2.0f, .maxAspect = 2.0f, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}, .slot = {.rule = SlotRule::Fill, .weight = 1.0f, .shrink = 1.0f, .minSize = 0.0f, .maxSize = 0.0f, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
    {.id = "wideChild", .type = NodeType::Probe, .parent = 1, .visibility = ParityVisibility::Visible, .probe = {.size = {10.0f, 10.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}},
    {.id = "tall", .type = NodeType::Box, .parent = 0, .visibility = ParityVisibility::Visible, .box = {.width = NoSize, .height = NoSize, .minWidth = NoSize, .minHeight = NoSize, .maxWidth = NoSize, .maxHeight = NoSize, .minAspect = NoSize, .maxAspect = 0.5f, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}, .slot = {.rule = SlotRule::Fill, .weight = 1.0f, .shrink = 1.0f, .minSize = 0.0f, .maxSize = 0.0f, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
    {.id = "tallChild", .type = NodeType::Probe, .parent = 3, .visibility = ParityVisibility::Visible, .probe = {.size = {10.0f, 10.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}},
};
inline constexpr LayoutLine BoxAspectLayout[] = {
    {0, 0.0f, 0.0f, 200.0f, 200.0f, 1.0f},
    {1, 0.0f, 0.0f, 200.0f, 100.0f, 1.0f},
    {2, 0.0f, 0.0f, 200.0f, 100.0f, 1.0f},
    {3, 0.0f, 100.0f, 200.0f, 100.0f, 1.0f},
    {4, 75.0f, 100.0f, 50.0f, 100.0f, 1.0f},
};
inline constexpr SceneDesc BoxAspectScene = {"BoxAspect", ParitySuite::Layout, 200.0f, 200.0f, 1.0f, 1.0f, 1, BoxAspectNodes, {}, BoxAspectLayout, {}, {}};

inline constexpr NodeDesc OverlayZOrderNodes[] = {
    {.id = "layers", .type = NodeType::Overlay, .parent = NoIndex, .visibility = ParityVisibility::Visible},
    {.id = "high", .type = NodeType::Probe, .parent = 0, .visibility = ParityVisibility::Visible, .probe = {.size = {40.0f, 40.0f}, .focusable = false, .handles = EventBit(ParityEvent::PointerDown) | EventBit(ParityEvent::PointerUp), .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.padding = {10.0f, 10.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Start, .vAlign = ParityAlign::Start, .hasZOrder = true, .zOrder = 5}},
    {.id = "next", .type = NodeType::Probe, .parent = 0, .visibility = ParityVisibility::Visible, .probe = {.size = {40.0f, 40.0f}, .focusable = false, .handles = EventBit(ParityEvent::PointerDown) | EventBit(ParityEvent::PointerUp), .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Start, .vAlign = ParityAlign::Start}},
    {.id = "low", .type = NodeType::Probe, .parent = 0, .visibility = ParityVisibility::Visible, .probe = {.size = {40.0f, 40.0f}, .focusable = false, .handles = EventBit(ParityEvent::PointerDown) | EventBit(ParityEvent::PointerUp), .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Start, .vAlign = ParityAlign::Start, .hasZOrder = true, .zOrder = -2}},
    {.id = "corner", .type = NodeType::Probe, .parent = 0, .visibility = ParityVisibility::Visible, .probe = {.size = {20.0f, 20.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.padding = {0.0f, 0.0f, 5.0f, 5.0f}, .hAlign = ParityAlign::End, .vAlign = ParityAlign::End}},
    {.id = "middle", .type = NodeType::Probe, .parent = 0, .visibility = ParityVisibility::Visible, .probe = {.size = {20.0f, 10.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Center, .vAlign = ParityAlign::Center}},
};
inline constexpr StepDesc OverlayZOrderSteps[] = {
    {"move", StepKind::Move, 20.0f, 20.0f, ParityButton::Left, "", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"down", StepKind::Down, 20.0f, 20.0f, ParityButton::Left, "", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"up", StepKind::Up, 20.0f, 20.0f, ParityButton::Left, "", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"moveLow", StepKind::Move, 5.0f, 5.0f, ParityButton::Left, "", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"downLow", StepKind::Down, 5.0f, 5.0f, ParityButton::Left, "", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"upLow", StepKind::Up, 5.0f, 5.0f, ParityButton::Left, "", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
};
inline constexpr LayoutLine OverlayZOrderLayout[] = {
    {0, 0.0f, 0.0f, 100.0f, 100.0f, 1.0f},
    {1, 10.0f, 10.0f, 40.0f, 40.0f, 1.0f},
    {2, 0.0f, 0.0f, 40.0f, 40.0f, 1.0f},
    {3, 0.0f, 0.0f, 40.0f, 40.0f, 1.0f},
    {4, 75.0f, 75.0f, 20.0f, 20.0f, 1.0f},
    {5, 40.0f, 45.0f, 20.0f, 10.0f, 1.0f},
};
inline constexpr RecordLine OverlayZOrderRecords[] = {
    {0, 2, ParityEvent::PointerEnter, ParityPhase::Direct, ParityResult::None},
    {0, 2, ParityEvent::PointerMove, ParityPhase::Bubble, ParityResult::Unhandled},
    {1, 2, ParityEvent::PointerDown, ParityPhase::Preview, ParityResult::Unhandled},
    {1, 2, ParityEvent::PointerDown, ParityPhase::Bubble, ParityResult::Handled},
    {2, 2, ParityEvent::PointerUp, ParityPhase::Bubble, ParityResult::Handled},
    {3, 2, ParityEvent::PointerMove, ParityPhase::Bubble, ParityResult::Unhandled},
    {4, 2, ParityEvent::PointerDown, ParityPhase::Preview, ParityResult::Unhandled},
    {4, 2, ParityEvent::PointerDown, ParityPhase::Bubble, ParityResult::Handled},
    {5, 2, ParityEvent::PointerUp, ParityPhase::Bubble, ParityResult::Handled},
};
inline constexpr UserLine OverlayZOrderUsers[] = {
    {0, NoIndex, NoIndex, ParityFocusCause::None},
    {0, NoIndex, WindowIndex, ParityFocusCause::Pointer},
    {0, NoIndex, WindowIndex, ParityFocusCause::Pointer},
    {0, NoIndex, WindowIndex, ParityFocusCause::Pointer},
    {0, NoIndex, WindowIndex, ParityFocusCause::Pointer},
    {0, NoIndex, WindowIndex, ParityFocusCause::Pointer},
};
inline constexpr StateLine OverlayZOrderStates[] = {
    {0, Span<const UserLine>(OverlayZOrderUsers + 0, 1), NoIndex},
    {1, Span<const UserLine>(OverlayZOrderUsers + 1, 1), NoIndex},
    {2, Span<const UserLine>(OverlayZOrderUsers + 2, 1), NoIndex},
    {3, Span<const UserLine>(OverlayZOrderUsers + 3, 1), NoIndex},
    {4, Span<const UserLine>(OverlayZOrderUsers + 4, 1), NoIndex},
    {5, Span<const UserLine>(OverlayZOrderUsers + 5, 1), NoIndex},
};
inline constexpr SceneDesc OverlayZOrderScene = {"OverlayZOrder", ParitySuite::Layout, 100.0f, 100.0f, 1.0f, 1.0f, 1, OverlayZOrderNodes, OverlayZOrderSteps, OverlayZOrderLayout, OverlayZOrderRecords, OverlayZOrderStates};

inline constexpr NodeDesc DpiOneHalfNodes[] = {
    {.id = "row", .type = NodeType::HStack, .parent = NoIndex, .visibility = ParityVisibility::Visible, .stack = {.flow = ParityFlow::Inherit}},
    {.id = "a", .type = NodeType::Probe, .parent = 0, .visibility = ParityVisibility::Visible, .probe = {.size = {30.0f, 20.0f}, .focusable = false, .handles = EventBit(ParityEvent::PointerDown) | EventBit(ParityEvent::PointerUp), .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.rule = SlotRule::Auto, .weight = 1.0f, .shrink = 1.0f, .minSize = 0.0f, .maxSize = 0.0f, .padding = {3.0f, 2.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
    {.id = "b", .type = NodeType::Probe, .parent = 0, .visibility = ParityVisibility::Visible, .probe = {.size = {10.0f, 10.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.rule = SlotRule::Fill, .weight = 1.0f, .shrink = 1.0f, .minSize = 0.0f, .maxSize = 0.0f, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Center}},
};
inline constexpr StepDesc DpiOneHalfSteps[] = {
    {"move", StepKind::Move, 20.0f, 10.0f, ParityButton::Left, "", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"down", StepKind::Down, 20.0f, 10.0f, ParityButton::Left, "", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"up", StepKind::Up, 20.0f, 10.0f, ParityButton::Left, "", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
};
inline constexpr LayoutLine DpiOneHalfLayout[] = {
    {0, 0.0f, 0.0f, 100.0f, 60.0f, 1.5f},
    {1, 4.5f, 3.0f, 30.0f, 58.0f, 1.5f},
    {2, 49.5f, 37.5f, 67.0f, 10.0f, 1.5f},
};
inline constexpr RecordLine DpiOneHalfRecords[] = {
    {0, 1, ParityEvent::PointerEnter, ParityPhase::Direct, ParityResult::None},
    {0, 1, ParityEvent::PointerMove, ParityPhase::Bubble, ParityResult::Unhandled},
    {1, 1, ParityEvent::PointerDown, ParityPhase::Preview, ParityResult::Unhandled},
    {1, 1, ParityEvent::PointerDown, ParityPhase::Bubble, ParityResult::Handled},
    {2, 1, ParityEvent::PointerUp, ParityPhase::Bubble, ParityResult::Handled},
};
inline constexpr UserLine DpiOneHalfUsers[] = {
    {0, NoIndex, NoIndex, ParityFocusCause::None},
    {0, NoIndex, WindowIndex, ParityFocusCause::Pointer},
    {0, NoIndex, WindowIndex, ParityFocusCause::Pointer},
};
inline constexpr StateLine DpiOneHalfStates[] = {
    {0, Span<const UserLine>(DpiOneHalfUsers + 0, 1), NoIndex},
    {1, Span<const UserLine>(DpiOneHalfUsers + 1, 1), NoIndex},
    {2, Span<const UserLine>(DpiOneHalfUsers + 2, 1), NoIndex},
};
inline constexpr SceneDesc DpiOneHalfScene = {"DpiOneHalf", ParitySuite::Layout, 100.0f, 60.0f, 1.5f, 1.0f, 1, DpiOneHalfNodes, DpiOneHalfSteps, DpiOneHalfLayout, DpiOneHalfRecords, DpiOneHalfStates};

inline constexpr NodeDesc DpiTwoNodes[] = {
    {.id = "stack", .type = NodeType::VStack, .parent = NoIndex, .visibility = ParityVisibility::Visible, .stack = {.flow = ParityFlow::Inherit}},
    {.id = "a", .type = NodeType::Probe, .parent = 0, .visibility = ParityVisibility::Visible, .probe = {.size = {30.0f, 15.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.rule = SlotRule::Auto, .weight = 1.0f, .shrink = 1.0f, .minSize = 0.0f, .maxSize = 0.0f, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Center, .vAlign = ParityAlign::Fill}},
    {.id = "b", .type = NodeType::Probe, .parent = 0, .visibility = ParityVisibility::Visible, .probe = {.size = {10.0f, 10.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.rule = SlotRule::Fill, .weight = 1.0f, .shrink = 1.0f, .minSize = 0.0f, .maxSize = 0.0f, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
};
inline constexpr LayoutLine DpiTwoLayout[] = {
    {0, 0.0f, 0.0f, 120.0f, 80.0f, 2.0f},
    {1, 90.0f, 0.0f, 30.0f, 15.0f, 2.0f},
    {2, 0.0f, 30.0f, 120.0f, 65.0f, 2.0f},
};
inline constexpr SceneDesc DpiTwoScene = {"DpiTwo", ParitySuite::Layout, 120.0f, 80.0f, 2.0f, 1.0f, 1, DpiTwoNodes, {}, DpiTwoLayout, {}, {}};

inline constexpr NodeDesc AppScaleNodes[] = {
    {.id = "row", .type = NodeType::HStack, .parent = NoIndex, .visibility = ParityVisibility::Visible, .stack = {.flow = ParityFlow::Inherit}},
    {.id = "a", .type = NodeType::Probe, .parent = 0, .visibility = ParityVisibility::Visible, .probe = {.size = {40.0f, 20.0f}, .focusable = false, .handles = EventBit(ParityEvent::PointerDown) | EventBit(ParityEvent::PointerUp), .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.rule = SlotRule::Auto, .weight = 1.0f, .shrink = 1.0f, .minSize = 0.0f, .maxSize = 0.0f, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
    {.id = "b", .type = NodeType::Probe, .parent = 0, .visibility = ParityVisibility::Visible, .probe = {.size = {10.0f, 10.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.rule = SlotRule::Fill, .weight = 1.0f, .shrink = 1.0f, .minSize = 0.0f, .maxSize = 0.0f, .padding = {4.0f, 4.0f, 4.0f, 4.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
};
inline constexpr StepDesc AppScaleSteps[] = {
    {"move", StepKind::Move, 45.0f, 20.0f, ParityButton::Left, "", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"down", StepKind::Down, 45.0f, 20.0f, ParityButton::Left, "", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"up", StepKind::Up, 45.0f, 20.0f, ParityButton::Left, "", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
};
inline constexpr LayoutLine AppScaleLayout[] = {
    {0, 0.0f, 0.0f, 160.0f, 80.0f, 1.25f},
    {1, 0.0f, 0.0f, 40.0f, 80.0f, 1.25f},
    {2, 55.0f, 5.0f, 112.0f, 72.0f, 1.25f},
};
inline constexpr RecordLine AppScaleRecords[] = {
    {0, 1, ParityEvent::PointerEnter, ParityPhase::Direct, ParityResult::None},
    {0, 1, ParityEvent::PointerMove, ParityPhase::Bubble, ParityResult::Unhandled},
    {1, 1, ParityEvent::PointerDown, ParityPhase::Preview, ParityResult::Unhandled},
    {1, 1, ParityEvent::PointerDown, ParityPhase::Bubble, ParityResult::Handled},
    {2, 1, ParityEvent::PointerUp, ParityPhase::Bubble, ParityResult::Handled},
};
inline constexpr UserLine AppScaleUsers[] = {
    {0, NoIndex, NoIndex, ParityFocusCause::None},
    {0, NoIndex, WindowIndex, ParityFocusCause::Pointer},
    {0, NoIndex, WindowIndex, ParityFocusCause::Pointer},
};
inline constexpr StateLine AppScaleStates[] = {
    {0, Span<const UserLine>(AppScaleUsers + 0, 1), NoIndex},
    {1, Span<const UserLine>(AppScaleUsers + 1, 1), NoIndex},
    {2, Span<const UserLine>(AppScaleUsers + 2, 1), NoIndex},
};
inline constexpr SceneDesc AppScaleScene = {"AppScale", ParitySuite::Layout, 200.0f, 100.0f, 1.0f, 1.25f, 1, AppScaleNodes, AppScaleSteps, AppScaleLayout, AppScaleRecords, AppScaleStates};

inline constexpr NodeDesc SetDpiStepNodes[] = {
    {.id = "row", .type = NodeType::HStack, .parent = NoIndex, .visibility = ParityVisibility::Visible, .stack = {.flow = ParityFlow::Inherit}},
    {.id = "a", .type = NodeType::Probe, .parent = 0, .visibility = ParityVisibility::Visible, .probe = {.size = {30.0f, 20.0f}, .focusable = false, .handles = EventBit(ParityEvent::PointerDown) | EventBit(ParityEvent::PointerUp), .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.rule = SlotRule::Auto, .weight = 1.0f, .shrink = 1.0f, .minSize = 0.0f, .maxSize = 0.0f, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
    {.id = "b", .type = NodeType::Probe, .parent = 0, .visibility = ParityVisibility::Visible, .probe = {.size = {10.0f, 10.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.rule = SlotRule::Fill, .weight = 1.0f, .shrink = 1.0f, .minSize = 0.0f, .maxSize = 0.0f, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
};
inline constexpr StepDesc SetDpiStepSteps[] = {
    {"grow", StepKind::SetDpi, 0.0f, 0.0f, ParityButton::Left, "", NoIndex, 0, 2.0f, 0, ParityVisibility::Visible, true, true},
    {"move", StepKind::Move, 25.0f, 10.0f, ParityButton::Left, "", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"down", StepKind::Down, 25.0f, 10.0f, ParityButton::Left, "", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"up", StepKind::Up, 25.0f, 10.0f, ParityButton::Left, "", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
};
inline constexpr LayoutLine SetDpiStepLayout[] = {
    {0, 0.0f, 0.0f, 100.0f, 60.0f, 2.0f},
    {1, 0.0f, 0.0f, 30.0f, 60.0f, 2.0f},
    {2, 60.0f, 0.0f, 70.0f, 60.0f, 2.0f},
};
inline constexpr RecordLine SetDpiStepRecords[] = {
    {1, 1, ParityEvent::PointerEnter, ParityPhase::Direct, ParityResult::None},
    {1, 1, ParityEvent::PointerMove, ParityPhase::Bubble, ParityResult::Unhandled},
    {2, 1, ParityEvent::PointerDown, ParityPhase::Preview, ParityResult::Unhandled},
    {2, 1, ParityEvent::PointerDown, ParityPhase::Bubble, ParityResult::Handled},
    {3, 1, ParityEvent::PointerUp, ParityPhase::Bubble, ParityResult::Handled},
};
inline constexpr UserLine SetDpiStepUsers[] = {
    {0, NoIndex, NoIndex, ParityFocusCause::None},
    {0, NoIndex, NoIndex, ParityFocusCause::None},
    {0, NoIndex, WindowIndex, ParityFocusCause::Pointer},
    {0, NoIndex, WindowIndex, ParityFocusCause::Pointer},
};
inline constexpr StateLine SetDpiStepStates[] = {
    {0, Span<const UserLine>(SetDpiStepUsers + 0, 1), NoIndex},
    {1, Span<const UserLine>(SetDpiStepUsers + 1, 1), NoIndex},
    {2, Span<const UserLine>(SetDpiStepUsers + 2, 1), NoIndex},
    {3, Span<const UserLine>(SetDpiStepUsers + 3, 1), NoIndex},
};
inline constexpr SceneDesc SetDpiStepScene = {"SetDpiStep", ParitySuite::Layout, 100.0f, 60.0f, 1.0f, 1.0f, 1, SetDpiStepNodes, SetDpiStepSteps, SetDpiStepLayout, SetDpiStepRecords, SetDpiStepStates};

inline constexpr NodeDesc CanvasPointNodes[] = {
    {.id = "canvas", .type = NodeType::Canvas, .parent = NoIndex, .visibility = ParityVisibility::Visible},
    {.id = "topLeft", .type = NodeType::Probe, .parent = 0, .visibility = ParityVisibility::Visible, .probe = {.size = {5.0f, 5.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.anchors = {0.0f, 0.0f, 0.0f, 0.0f}, .offset = {10.0f, 5.0f, 40.0f, 20.0f}, .alignment = {0.0f, 0.0f}, .autoSize = false, .canvasZOrder = 0.0f}},
    {.id = "center", .type = NodeType::Probe, .parent = 0, .visibility = ParityVisibility::Visible, .probe = {.size = {0.0f, 0.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.anchors = {0.5f, 0.5f, 0.5f, 0.5f}, .offset = {0.0f, 0.0f, 30.0f, 10.0f}, .alignment = {0.5f, 0.5f}, .autoSize = false, .canvasZOrder = 0.0f}},
    {.id = "bottomRight", .type = NodeType::Probe, .parent = 0, .visibility = ParityVisibility::Visible, .probe = {.size = {0.0f, 0.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.anchors = {1.0f, 1.0f, 1.0f, 1.0f}, .offset = {-5.0f, -5.0f, 20.0f, 10.0f}, .alignment = {1.0f, 1.0f}, .autoSize = false, .canvasZOrder = 0.0f}},
    {.id = "outside", .type = NodeType::Probe, .parent = 0, .visibility = ParityVisibility::Visible, .probe = {.size = {0.0f, 0.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.anchors = {0.25f, 0.75f, 0.25f, 0.75f}, .offset = {3.0f, 4.0f, 16.0f, 8.0f}, .alignment = {-0.5f, 1.5f}, .autoSize = false, .canvasZOrder = 0.0f}},
};
inline constexpr LayoutLine CanvasPointLayout[] = {
    {0, 0.0f, 0.0f, 200.0f, 100.0f, 1.0f},
    {1, 10.0f, 5.0f, 40.0f, 20.0f, 1.0f},
    {2, 85.0f, 45.0f, 30.0f, 10.0f, 1.0f},
    {3, 175.0f, 85.0f, 20.0f, 10.0f, 1.0f},
    {4, 61.0f, 67.0f, 16.0f, 8.0f, 1.0f},
};
inline constexpr SceneDesc CanvasPointScene = {"CanvasPoint", ParitySuite::Layout, 200.0f, 100.0f, 1.0f, 1.0f, 1, CanvasPointNodes, {}, CanvasPointLayout, {}, {}};

inline constexpr NodeDesc CanvasStretchNodes[] = {
    {.id = "canvas", .type = NodeType::Canvas, .parent = NoIndex, .visibility = ParityVisibility::Visible},
    {.id = "top", .type = NodeType::Probe, .parent = 0, .visibility = ParityVisibility::Visible, .probe = {.size = {0.0f, 0.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.anchors = {0.0f, 0.0f, 1.0f, 0.0f}, .offset = {10.0f, 5.0f, 20.0f, 15.0f}, .alignment = {0.5f, 0.0f}, .autoSize = false, .canvasZOrder = 0.0f}},
    {.id = "full", .type = NodeType::Probe, .parent = 0, .visibility = ParityVisibility::Visible, .probe = {.size = {0.0f, 0.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.anchors = {0.0f, 0.0f, 1.0f, 1.0f}, .offset = {5.0f, 30.0f, 5.0f, 5.0f}, .alignment = {0.5f, 0.5f}, .autoSize = false, .canvasZOrder = 0.0f}},
    {.id = "part", .type = NodeType::Probe, .parent = 0, .visibility = ParityVisibility::Visible, .probe = {.size = {0.0f, 0.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.anchors = {0.25f, 0.5f, 0.75f, 1.0f}, .offset = {2.0f, 3.0f, 4.0f, 6.0f}, .alignment = {1.0f, 1.0f}, .autoSize = false, .canvasZOrder = 0.0f}},
    {.id = "column", .type = NodeType::Probe, .parent = 0, .visibility = ParityVisibility::Visible, .probe = {.size = {0.0f, 0.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.anchors = {0.5f, 0.0f, 0.5f, 1.0f}, .offset = {0.0f, 10.0f, 12.0f, 10.0f}, .alignment = {0.25f, 0.0f}, .autoSize = false, .canvasZOrder = 0.0f}},
};
inline constexpr LayoutLine CanvasStretchLayout[] = {
    {0, 0.0f, 0.0f, 200.0f, 100.0f, 1.0f},
    {1, 10.0f, 5.0f, 170.0f, 15.0f, 1.0f},
    {2, 5.0f, 30.0f, 190.0f, 65.0f, 1.0f},
    {3, 52.0f, 53.0f, 94.0f, 41.0f, 1.0f},
    {4, 97.0f, 10.0f, 12.0f, 80.0f, 1.0f},
};
inline constexpr SceneDesc CanvasStretchScene = {"CanvasStretch", ParitySuite::Layout, 200.0f, 100.0f, 1.0f, 1.0f, 1, CanvasStretchNodes, {}, CanvasStretchLayout, {}, {}};

inline constexpr NodeDesc CanvasStretchShortNodes[] = {
    {.id = "canvas", .type = NodeType::Canvas, .parent = NoIndex, .visibility = ParityVisibility::Visible},
    {.id = "wide", .type = NodeType::Probe, .parent = 0, .visibility = ParityVisibility::Visible, .probe = {.size = {0.0f, 0.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.anchors = {0.0f, 0.0f, 1.0f, 0.0f}, .offset = {60.0f, 10.0f, 60.0f, 10.0f}, .alignment = {0.0f, 0.0f}, .autoSize = false, .canvasZOrder = 0.0f}},
    {.id = "tall", .type = NodeType::Probe, .parent = 0, .visibility = ParityVisibility::Visible, .probe = {.size = {0.0f, 0.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.anchors = {0.0f, 0.0f, 0.0f, 1.0f}, .offset = {10.0f, 30.0f, 10.0f, 30.0f}, .alignment = {0.0f, 0.0f}, .autoSize = false, .canvasZOrder = 0.0f}},
    {.id = "point", .type = NodeType::Probe, .parent = 0, .visibility = ParityVisibility::Visible, .probe = {.size = {0.0f, 0.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.anchors = {0.5f, 0.0f, 0.5f, 0.0f}, .offset = {20.0f, 5.0f, -10.0f, 8.0f}, .alignment = {0.5f, 0.0f}, .autoSize = false, .canvasZOrder = 0.0f}},
};
inline constexpr LayoutLine CanvasStretchShortLayout[] = {
    {0, 0.0f, 0.0f, 100.0f, 50.0f, 1.0f},
    {1, 60.0f, 10.0f, -20.0f, 10.0f, 1.0f},
    {2, 10.0f, 30.0f, 10.0f, -10.0f, 1.0f},
    {3, 75.0f, 5.0f, -10.0f, 8.0f, 1.0f},
};
inline constexpr SceneDesc CanvasStretchShortScene = {"CanvasStretchShort", ParitySuite::Layout, 100.0f, 50.0f, 1.0f, 1.0f, 1, CanvasStretchShortNodes, {}, CanvasStretchShortLayout, {}, {}};

inline constexpr NodeDesc CanvasZOrderNodes[] = {
    {.id = "canvas", .type = NodeType::Canvas, .parent = NoIndex, .visibility = ParityVisibility::Visible},
    {.id = "first", .type = NodeType::Probe, .parent = 0, .visibility = ParityVisibility::Visible, .probe = {.size = {0.0f, 0.0f}, .focusable = false, .handles = EventBit(ParityEvent::PointerDown) | EventBit(ParityEvent::PointerUp), .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.anchors = {0.0f, 0.0f, 0.0f, 0.0f}, .offset = {10.0f, 10.0f, 40.0f, 40.0f}, .alignment = {0.0f, 0.0f}, .autoSize = false, .canvasZOrder = 1.0f}},
    {.id = "second", .type = NodeType::Probe, .parent = 0, .visibility = ParityVisibility::Visible, .probe = {.size = {0.0f, 0.0f}, .focusable = false, .handles = EventBit(ParityEvent::PointerDown) | EventBit(ParityEvent::PointerUp), .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.anchors = {0.0f, 0.0f, 0.0f, 0.0f}, .offset = {10.0f, 10.0f, 20.0f, 40.0f}, .alignment = {0.0f, 0.0f}, .autoSize = false, .canvasZOrder = 1.0f}},
    {.id = "below", .type = NodeType::Probe, .parent = 0, .visibility = ParityVisibility::Visible, .probe = {.size = {0.0f, 0.0f}, .focusable = false, .handles = EventBit(ParityEvent::PointerDown) | EventBit(ParityEvent::PointerUp), .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.anchors = {0.0f, 0.0f, 0.0f, 0.0f}, .offset = {0.0f, 0.0f, 60.0f, 60.0f}, .alignment = {0.0f, 0.0f}, .autoSize = false, .canvasZOrder = -1.5f}},
};
inline constexpr StepDesc CanvasZOrderSteps[] = {
    {"moveSame", StepKind::Move, 15.0f, 20.0f, ParityButton::Left, "", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"downSame", StepKind::Down, 15.0f, 20.0f, ParityButton::Left, "", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"upSame", StepKind::Up, 15.0f, 20.0f, ParityButton::Left, "", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"moveFirst", StepKind::Move, 40.0f, 20.0f, ParityButton::Left, "", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"downFirst", StepKind::Down, 40.0f, 20.0f, ParityButton::Left, "", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"upFirst", StepKind::Up, 40.0f, 20.0f, ParityButton::Left, "", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"moveBelow", StepKind::Move, 55.0f, 20.0f, ParityButton::Left, "", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"downBelow", StepKind::Down, 55.0f, 20.0f, ParityButton::Left, "", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"upBelow", StepKind::Up, 55.0f, 20.0f, ParityButton::Left, "", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
};
inline constexpr LayoutLine CanvasZOrderLayout[] = {
    {0, 0.0f, 0.0f, 100.0f, 60.0f, 1.0f},
    {1, 10.0f, 10.0f, 40.0f, 40.0f, 1.0f},
    {2, 10.0f, 10.0f, 20.0f, 40.0f, 1.0f},
    {3, 0.0f, 0.0f, 60.0f, 60.0f, 1.0f},
};
inline constexpr RecordLine CanvasZOrderRecords[] = {
    {0, 2, ParityEvent::PointerEnter, ParityPhase::Direct, ParityResult::None},
    {0, 2, ParityEvent::PointerMove, ParityPhase::Bubble, ParityResult::Unhandled},
    {1, 2, ParityEvent::PointerDown, ParityPhase::Preview, ParityResult::Unhandled},
    {1, 2, ParityEvent::PointerDown, ParityPhase::Bubble, ParityResult::Handled},
    {2, 2, ParityEvent::PointerUp, ParityPhase::Bubble, ParityResult::Handled},
    {3, 2, ParityEvent::PointerLeave, ParityPhase::Direct, ParityResult::None},
    {3, 1, ParityEvent::PointerEnter, ParityPhase::Direct, ParityResult::None},
    {3, 1, ParityEvent::PointerMove, ParityPhase::Bubble, ParityResult::Unhandled},
    {4, 1, ParityEvent::PointerDown, ParityPhase::Preview, ParityResult::Unhandled},
    {4, 1, ParityEvent::PointerDown, ParityPhase::Bubble, ParityResult::Handled},
    {5, 1, ParityEvent::PointerUp, ParityPhase::Bubble, ParityResult::Handled},
    {6, 1, ParityEvent::PointerLeave, ParityPhase::Direct, ParityResult::None},
    {6, 3, ParityEvent::PointerEnter, ParityPhase::Direct, ParityResult::None},
    {6, 3, ParityEvent::PointerMove, ParityPhase::Bubble, ParityResult::Unhandled},
    {7, 3, ParityEvent::PointerDown, ParityPhase::Preview, ParityResult::Unhandled},
    {7, 3, ParityEvent::PointerDown, ParityPhase::Bubble, ParityResult::Handled},
    {8, 3, ParityEvent::PointerUp, ParityPhase::Bubble, ParityResult::Handled},
};
inline constexpr UserLine CanvasZOrderUsers[] = {
    {0, NoIndex, NoIndex, ParityFocusCause::None},
    {0, NoIndex, WindowIndex, ParityFocusCause::Pointer},
    {0, NoIndex, WindowIndex, ParityFocusCause::Pointer},
    {0, NoIndex, WindowIndex, ParityFocusCause::Pointer},
    {0, NoIndex, WindowIndex, ParityFocusCause::Pointer},
    {0, NoIndex, WindowIndex, ParityFocusCause::Pointer},
    {0, NoIndex, WindowIndex, ParityFocusCause::Pointer},
    {0, NoIndex, WindowIndex, ParityFocusCause::Pointer},
    {0, NoIndex, WindowIndex, ParityFocusCause::Pointer},
};
inline constexpr StateLine CanvasZOrderStates[] = {
    {0, Span<const UserLine>(CanvasZOrderUsers + 0, 1), NoIndex},
    {1, Span<const UserLine>(CanvasZOrderUsers + 1, 1), NoIndex},
    {2, Span<const UserLine>(CanvasZOrderUsers + 2, 1), NoIndex},
    {3, Span<const UserLine>(CanvasZOrderUsers + 3, 1), NoIndex},
    {4, Span<const UserLine>(CanvasZOrderUsers + 4, 1), NoIndex},
    {5, Span<const UserLine>(CanvasZOrderUsers + 5, 1), NoIndex},
    {6, Span<const UserLine>(CanvasZOrderUsers + 6, 1), NoIndex},
    {7, Span<const UserLine>(CanvasZOrderUsers + 7, 1), NoIndex},
    {8, Span<const UserLine>(CanvasZOrderUsers + 8, 1), NoIndex},
};
inline constexpr SceneDesc CanvasZOrderScene = {"CanvasZOrder", ParitySuite::Layout, 100.0f, 60.0f, 1.0f, 1.0f, 1, CanvasZOrderNodes, CanvasZOrderSteps, CanvasZOrderLayout, CanvasZOrderRecords, CanvasZOrderStates};

inline constexpr NodeDesc CanvasAutoSizeNodes[] = {
    {.id = "canvas", .type = NodeType::Canvas, .parent = NoIndex, .visibility = ParityVisibility::Visible},
    {.id = "auto", .type = NodeType::Probe, .parent = 0, .visibility = ParityVisibility::Visible, .probe = {.size = {36.0f, 14.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.anchors = {0.5f, 0.5f, 0.5f, 0.5f}, .offset = {0.0f, 0.0f, 1.0f, 1.0f}, .alignment = {0.5f, 0.5f}, .autoSize = true, .canvasZOrder = 2.0f}},
    {.id = "autoStretch", .type = NodeType::Probe, .parent = 0, .visibility = ParityVisibility::Visible, .probe = {.size = {36.0f, 14.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.anchors = {0.0f, 1.0f, 1.0f, 1.0f}, .offset = {8.0f, -4.0f, 8.0f, 1.0f}, .alignment = {0.0f, 1.0f}, .autoSize = true, .canvasZOrder = -1.5f}},
    {.id = "fixed", .type = NodeType::Probe, .parent = 0, .visibility = ParityVisibility::Visible, .probe = {.size = {36.0f, 14.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.anchors = {0.0f, 0.0f, 0.0f, 0.0f}, .offset = {4.0f, 4.0f, 20.0f, 10.0f}, .alignment = {0.0f, 0.0f}, .autoSize = false, .canvasZOrder = 2.0f}},
};
inline constexpr LayoutLine CanvasAutoSizeLayout[] = {
    {0, 0.0f, 0.0f, 200.0f, 100.0f, 1.0f},
    {1, 82.0f, 43.0f, 36.0f, 14.0f, 1.0f},
    {2, 8.0f, 82.0f, 184.0f, 14.0f, 1.0f},
    {3, 4.0f, 4.0f, 20.0f, 10.0f, 1.0f},
};
inline constexpr SceneDesc CanvasAutoSizeScene = {"CanvasAutoSize", ParitySuite::Layout, 200.0f, 100.0f, 1.0f, 1.0f, 1, CanvasAutoSizeNodes, {}, CanvasAutoSizeLayout, {}, {}};

inline constexpr NodeDesc CanvasDesiredNodes[] = {
    {.id = "row", .type = NodeType::HStack, .parent = NoIndex, .visibility = ParityVisibility::Visible, .stack = {.flow = ParityFlow::Inherit}},
    {.id = "canvas", .type = NodeType::Canvas, .parent = 0, .visibility = ParityVisibility::Visible, .slot = {.rule = SlotRule::Auto, .weight = 1.0f, .shrink = 1.0f, .minSize = 0.0f, .maxSize = 0.0f, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Start}},
    {.id = "docked", .type = NodeType::Probe, .parent = 1, .visibility = ParityVisibility::Visible, .probe = {.size = {0.0f, 0.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.anchors = {0.0f, 0.0f, 0.0f, 0.0f}, .offset = {-12.0f, 7.0f, 30.0f, 20.0f}, .alignment = {0.0f, 0.0f}, .autoSize = false, .canvasZOrder = 0.0f}},
    {.id = "middle", .type = NodeType::Probe, .parent = 1, .visibility = ParityVisibility::Visible, .probe = {.size = {0.0f, 0.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.anchors = {0.5f, 0.5f, 0.5f, 0.5f}, .offset = {40.0f, 50.0f, 25.0f, 15.0f}, .alignment = {0.5f, 0.5f}, .autoSize = false, .canvasZOrder = 0.0f}},
    {.id = "autoEnd", .type = NodeType::Probe, .parent = 1, .visibility = ParityVisibility::Visible, .probe = {.size = {44.0f, 9.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.anchors = {1.0f, 0.0f, 1.0f, 0.0f}, .offset = {-3.0f, 0.0f, 1.0f, 1.0f}, .alignment = {0.5f, 0.5f}, .autoSize = true, .canvasZOrder = 0.0f}},
    {.id = "hidden", .type = NodeType::Probe, .parent = 1, .visibility = ParityVisibility::Collapsed, .probe = {.size = {0.0f, 0.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.anchors = {0.0f, 0.0f, 0.0f, 0.0f}, .offset = {0.0f, 0.0f, 90.0f, 90.0f}, .alignment = {0.5f, 0.5f}, .autoSize = false, .canvasZOrder = 0.0f}},
    {.id = "after", .type = NodeType::Probe, .parent = 0, .visibility = ParityVisibility::Visible, .probe = {.size = {10.0f, 10.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.rule = SlotRule::Auto, .weight = 1.0f, .shrink = 1.0f, .minSize = 0.0f, .maxSize = 0.0f, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
};
inline constexpr LayoutLine CanvasDesiredLayout[] = {
    {0, 0.0f, 0.0f, 300.0f, 100.0f, 1.0f},
    {1, 0.0f, 0.0f, 47.0f, 27.0f, 1.0f},
    {2, -12.0f, 7.0f, 30.0f, 20.0f, 1.0f},
    {3, 51.0f, 56.0f, 25.0f, 15.0f, 1.0f},
    {4, 22.0f, -4.5f, 44.0f, 9.0f, 1.0f},
    {6, 47.0f, 0.0f, 10.0f, 100.0f, 1.0f},
};
inline constexpr SceneDesc CanvasDesiredScene = {"CanvasDesired", ParitySuite::Layout, 300.0f, 100.0f, 1.0f, 1.0f, 1, CanvasDesiredNodes, {}, CanvasDesiredLayout, {}, {}};

inline constexpr NodeDesc GridMeasureNodes[] = {
    {.id = "grid", .type = NodeType::Grid, .parent = NoIndex, .visibility = ParityVisibility::Visible, .grid = {.columnFill = {}, .rowFill = {}}},
    {.id = "a", .type = NodeType::Probe, .parent = 0, .visibility = ParityVisibility::Visible, .probe = {.size = {30.0f, 10.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.column = 0, .row = 0, .columnSpan = 1, .rowSpan = 1, .layer = 0, .nudge = {0.0f, 0.0f}, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
    {.id = "b", .type = NodeType::Probe, .parent = 0, .visibility = ParityVisibility::Visible, .probe = {.size = {20.0f, 25.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.column = 1, .row = 0, .columnSpan = 1, .rowSpan = 1, .layer = 0, .nudge = {0.0f, 0.0f}, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
    {.id = "c", .type = NodeType::Probe, .parent = 0, .visibility = ParityVisibility::Visible, .probe = {.size = {45.0f, 5.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.column = 0, .row = 1, .columnSpan = 1, .rowSpan = 1, .layer = 0, .nudge = {0.0f, 0.0f}, .padding = {2.0f, 3.0f, 4.0f, 5.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
    {.id = "d", .type = NodeType::Probe, .parent = 0, .visibility = ParityVisibility::Visible, .probe = {.size = {10.0f, 10.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.column = 2, .row = 2, .columnSpan = 1, .rowSpan = 1, .layer = 0, .nudge = {0.0f, 0.0f}, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
};
inline constexpr LayoutLine GridMeasureLayout[] = {
    {0, 0.0f, 0.0f, 200.0f, 100.0f, 1.0f},
    {1, 0.0f, 0.0f, 51.0f, 25.0f, 1.0f},
    {2, 51.0f, 0.0f, 20.0f, 25.0f, 1.0f},
    {3, 2.0f, 28.0f, 45.0f, 5.0f, 1.0f},
    {4, 71.0f, 38.0f, 10.0f, 10.0f, 1.0f},
};
inline constexpr SceneDesc GridMeasureScene = {"GridMeasure", ParitySuite::Layout, 200.0f, 100.0f, 1.0f, 1.0f, 1, GridMeasureNodes, {}, GridMeasureLayout, {}, {}};

inline constexpr NodeDesc GridSpanNodes[] = {
    {.id = "grid", .type = NodeType::Grid, .parent = NoIndex, .visibility = ParityVisibility::Visible, .grid = {.columnFill = {}, .rowFill = {}}},
    {.id = "wide", .type = NodeType::Probe, .parent = 0, .visibility = ParityVisibility::Visible, .probe = {.size = {90.0f, 10.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.column = 0, .row = 0, .columnSpan = 3, .rowSpan = 1, .layer = 0, .nudge = {0.0f, 0.0f}, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
    {.id = "narrow", .type = NodeType::Probe, .parent = 0, .visibility = ParityVisibility::Visible, .probe = {.size = {20.0f, 10.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.column = 1, .row = 1, .columnSpan = 1, .rowSpan = 1, .layer = 0, .nudge = {0.0f, 0.0f}, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
    {.id = "tall", .type = NodeType::Probe, .parent = 0, .visibility = ParityVisibility::Visible, .probe = {.size = {10.0f, 60.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.column = 3, .row = 0, .columnSpan = 1, .rowSpan = 2, .layer = 0, .nudge = {0.0f, 0.0f}, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
    {.id = "small", .type = NodeType::Probe, .parent = 0, .visibility = ParityVisibility::Visible, .probe = {.size = {10.0f, 5.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.column = 0, .row = 2, .columnSpan = 2, .rowSpan = 1, .layer = 0, .nudge = {0.0f, 0.0f}, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
};
inline constexpr LayoutLine GridSpanLayout[] = {
    {0, 0.0f, 0.0f, 200.0f, 120.0f, 1.0f},
    {1, 0.0f, 0.0f, 90.0f, 30.0f, 1.0f},
    {2, 30.0f, 30.0f, 30.0f, 30.0f, 1.0f},
    {3, 90.0f, 0.0f, 10.0f, 60.0f, 1.0f},
    {4, 0.0f, 60.0f, 60.0f, 5.0f, 1.0f},
};
inline constexpr SceneDesc GridSpanScene = {"GridSpan", ParitySuite::Layout, 200.0f, 120.0f, 1.0f, 1.0f, 1, GridSpanNodes, {}, GridSpanLayout, {}, {}};

inline constexpr NodeDesc GridFillNodes[] = {
    {.id = "grid", .type = NodeType::Grid, .parent = NoIndex, .visibility = ParityVisibility::Visible, .grid = {.columnFill = {0.0f, 1.0f, 3.0f, 0.0f, 0.0f, 0.0f, 2.0f}, .rowFill = {1.0f}}},
    {.id = "a", .type = NodeType::Probe, .parent = 0, .visibility = ParityVisibility::Visible, .probe = {.size = {30.0f, 10.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.column = 0, .row = 0, .columnSpan = 1, .rowSpan = 1, .layer = 0, .nudge = {0.0f, 0.0f}, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
    {.id = "b", .type = NodeType::Probe, .parent = 0, .visibility = ParityVisibility::Visible, .probe = {.size = {20.0f, 10.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.column = 1, .row = 0, .columnSpan = 1, .rowSpan = 1, .layer = 0, .nudge = {0.0f, 0.0f}, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
    {.id = "c", .type = NodeType::Probe, .parent = 0, .visibility = ParityVisibility::Visible, .probe = {.size = {10.0f, 10.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.column = 2, .row = 1, .columnSpan = 1, .rowSpan = 1, .layer = 0, .nudge = {0.0f, 0.0f}, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
    {.id = "span", .type = NodeType::Probe, .parent = 0, .visibility = ParityVisibility::Visible, .probe = {.size = {10.0f, 30.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.column = 0, .row = 2, .columnSpan = 2, .rowSpan = 1, .layer = 0, .nudge = {0.0f, 0.0f}, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
};
inline constexpr LayoutLine GridFillLayout[] = {
    {0, 0.0f, 0.0f, 200.0f, 100.0f, 1.0f},
    {1, 0.0f, 0.0f, 30.0f, 60.0f, 1.0f},
    {2, 30.0f, 0.0f, 42.5f, 60.0f, 1.0f},
    {3, 72.5f, 60.0f, 127.5f, 10.0f, 1.0f},
    {4, 0.0f, 70.0f, 72.5f, 30.0f, 1.0f},
};
inline constexpr SceneDesc GridFillScene = {"GridFill", ParitySuite::Layout, 200.0f, 100.0f, 1.0f, 1.0f, 1, GridFillNodes, {}, GridFillLayout, {}, {}};

inline constexpr NodeDesc GridFillShortNodes[] = {
    {.id = "grid", .type = NodeType::Grid, .parent = NoIndex, .visibility = ParityVisibility::Visible, .grid = {.columnFill = {0.0f, 1.0f}, .rowFill = {0.0f, 1.0f}}},
    {.id = "a", .type = NodeType::Probe, .parent = 0, .visibility = ParityVisibility::Visible, .probe = {.size = {120.0f, 50.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.column = 0, .row = 0, .columnSpan = 1, .rowSpan = 1, .layer = 0, .nudge = {0.0f, 0.0f}, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
    {.id = "b", .type = NodeType::Probe, .parent = 0, .visibility = ParityVisibility::Visible, .probe = {.size = {10.0f, 10.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.column = 1, .row = 1, .columnSpan = 1, .rowSpan = 1, .layer = 0, .nudge = {0.0f, 0.0f}, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
    {.id = "c", .type = NodeType::Probe, .parent = 0, .visibility = ParityVisibility::Visible, .probe = {.size = {10.0f, 10.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.column = 2, .row = 2, .columnSpan = 1, .rowSpan = 1, .layer = 0, .nudge = {0.0f, 0.0f}, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Center, .vAlign = ParityAlign::End}},
    {.id = "across", .type = NodeType::Probe, .parent = 0, .visibility = ParityVisibility::Visible, .probe = {.size = {5.0f, 5.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.column = 1, .row = 0, .columnSpan = 2, .rowSpan = 3, .layer = 0, .nudge = {0.0f, 0.0f}, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Center, .vAlign = ParityAlign::Fill}},
};
inline constexpr LayoutLine GridFillShortLayout[] = {
    {0, 0.0f, 0.0f, 100.0f, 40.0f, 1.0f},
    {1, 0.0f, 0.0f, 120.0f, 50.0f, 1.0f},
    {2, 120.0f, 50.0f, 0.0f, 0.0f, 1.0f},
    {3, 90.0f, 30.0f, 10.0f, 10.0f, 1.0f},
    {4, 110.0f, 0.0f, 0.0f, 40.0f, 1.0f},
};
inline constexpr SceneDesc GridFillShortScene = {"GridFillShort", ParitySuite::Layout, 100.0f, 40.0f, 1.0f, 1.0f, 1, GridFillShortNodes, {}, GridFillShortLayout, {}, {}};

inline constexpr NodeDesc GridFillEndNodes[] = {
    {.id = "grid", .type = NodeType::Grid, .parent = NoIndex, .visibility = ParityVisibility::Visible, .grid = {.columnFill = {0.0f, 1.0f, 0.0f, 1.0f}, .rowFill = {0.0f, 1.0f}}},
    {.id = "a", .type = NodeType::Probe, .parent = 0, .visibility = ParityVisibility::Visible, .probe = {.size = {30.0f, 10.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.column = 0, .row = 0, .columnSpan = 1, .rowSpan = 1, .layer = 0, .nudge = {0.0f, 0.0f}, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
    {.id = "b", .type = NodeType::Probe, .parent = 0, .visibility = ParityVisibility::Visible, .probe = {.size = {20.0f, 10.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.column = 1, .row = 0, .columnSpan = 1, .rowSpan = 1, .layer = 0, .nudge = {0.0f, 0.0f}, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
    {.id = "c", .type = NodeType::Probe, .parent = 0, .visibility = ParityVisibility::Visible, .probe = {.size = {10.0f, 10.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.column = 2, .row = 0, .columnSpan = 1, .rowSpan = 1, .layer = 0, .nudge = {0.0f, 0.0f}, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
};
inline constexpr LayoutLine GridFillEndLayout[] = {
    {0, 0.0f, 0.0f, 200.0f, 40.0f, 1.0f},
    {1, 0.0f, 0.0f, 30.0f, 10.0f, 1.0f},
    {2, 30.0f, 0.0f, 80.0f, 10.0f, 1.0f},
    {3, 110.0f, 0.0f, 10.0f, 10.0f, 1.0f},
};
inline constexpr SceneDesc GridFillEndScene = {"GridFillEnd", ParitySuite::Layout, 200.0f, 40.0f, 1.0f, 1.0f, 1, GridFillEndNodes, {}, GridFillEndLayout, {}, {}};

inline constexpr NodeDesc GridLayerNodes[] = {
    {.id = "grid", .type = NodeType::Grid, .parent = NoIndex, .visibility = ParityVisibility::Visible, .grid = {.columnFill = {1.0f}, .rowFill = {1.0f}}},
    {.id = "upper", .type = NodeType::Probe, .parent = 0, .visibility = ParityVisibility::Visible, .probe = {.size = {60.0f, 40.0f}, .focusable = false, .handles = EventBit(ParityEvent::PointerDown) | EventBit(ParityEvent::PointerUp), .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.column = 0, .row = 0, .columnSpan = 1, .rowSpan = 1, .layer = 1, .nudge = {0.0f, 0.0f}, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Start, .vAlign = ParityAlign::Start}},
    {.id = "base", .type = NodeType::Probe, .parent = 0, .visibility = ParityVisibility::Visible, .probe = {.size = {80.0f, 50.0f}, .focusable = false, .handles = EventBit(ParityEvent::PointerDown) | EventBit(ParityEvent::PointerUp), .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.column = 0, .row = 0, .columnSpan = 1, .rowSpan = 1, .layer = 0, .nudge = {0.0f, 0.0f}, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Start, .vAlign = ParityAlign::Start}},
    {.id = "lower", .type = NodeType::Probe, .parent = 0, .visibility = ParityVisibility::Visible, .probe = {.size = {0.0f, 0.0f}, .focusable = false, .handles = EventBit(ParityEvent::PointerDown) | EventBit(ParityEvent::PointerUp), .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.column = 0, .row = 0, .columnSpan = 1, .rowSpan = 1, .layer = -1, .nudge = {0.0f, 0.0f}, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
    {.id = "upperLater", .type = NodeType::Probe, .parent = 0, .visibility = ParityVisibility::Visible, .probe = {.size = {30.0f, 40.0f}, .focusable = false, .handles = EventBit(ParityEvent::PointerDown) | EventBit(ParityEvent::PointerUp), .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.column = 0, .row = 0, .columnSpan = 1, .rowSpan = 1, .layer = 1, .nudge = {0.0f, 0.0f}, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Start, .vAlign = ParityAlign::Start}},
};
inline constexpr StepDesc GridLayerSteps[] = {
    {"moveLater", StepKind::Move, 10.0f, 10.0f, ParityButton::Left, "", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"downLater", StepKind::Down, 10.0f, 10.0f, ParityButton::Left, "", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"upLater", StepKind::Up, 10.0f, 10.0f, ParityButton::Left, "", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"moveUpper", StepKind::Move, 45.0f, 10.0f, ParityButton::Left, "", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"downUpper", StepKind::Down, 45.0f, 10.0f, ParityButton::Left, "", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"upUpper", StepKind::Up, 45.0f, 10.0f, ParityButton::Left, "", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"moveBase", StepKind::Move, 70.0f, 45.0f, ParityButton::Left, "", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"downBase", StepKind::Down, 70.0f, 45.0f, ParityButton::Left, "", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"upBase", StepKind::Up, 70.0f, 45.0f, ParityButton::Left, "", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"moveLower", StepKind::Move, 90.0f, 55.0f, ParityButton::Left, "", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"downLower", StepKind::Down, 90.0f, 55.0f, ParityButton::Left, "", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"upLower", StepKind::Up, 90.0f, 55.0f, ParityButton::Left, "", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
};
inline constexpr LayoutLine GridLayerLayout[] = {
    {0, 0.0f, 0.0f, 100.0f, 60.0f, 1.0f},
    {1, 0.0f, 0.0f, 60.0f, 40.0f, 1.0f},
    {2, 0.0f, 0.0f, 80.0f, 50.0f, 1.0f},
    {3, 0.0f, 0.0f, 100.0f, 60.0f, 1.0f},
    {4, 0.0f, 0.0f, 30.0f, 40.0f, 1.0f},
};
inline constexpr RecordLine GridLayerRecords[] = {
    {0, 4, ParityEvent::PointerEnter, ParityPhase::Direct, ParityResult::None},
    {0, 4, ParityEvent::PointerMove, ParityPhase::Bubble, ParityResult::Unhandled},
    {1, 4, ParityEvent::PointerDown, ParityPhase::Preview, ParityResult::Unhandled},
    {1, 4, ParityEvent::PointerDown, ParityPhase::Bubble, ParityResult::Handled},
    {2, 4, ParityEvent::PointerUp, ParityPhase::Bubble, ParityResult::Handled},
    {3, 4, ParityEvent::PointerLeave, ParityPhase::Direct, ParityResult::None},
    {3, 1, ParityEvent::PointerEnter, ParityPhase::Direct, ParityResult::None},
    {3, 1, ParityEvent::PointerMove, ParityPhase::Bubble, ParityResult::Unhandled},
    {4, 1, ParityEvent::PointerDown, ParityPhase::Preview, ParityResult::Unhandled},
    {4, 1, ParityEvent::PointerDown, ParityPhase::Bubble, ParityResult::Handled},
    {5, 1, ParityEvent::PointerUp, ParityPhase::Bubble, ParityResult::Handled},
    {6, 1, ParityEvent::PointerLeave, ParityPhase::Direct, ParityResult::None},
    {6, 2, ParityEvent::PointerEnter, ParityPhase::Direct, ParityResult::None},
    {6, 2, ParityEvent::PointerMove, ParityPhase::Bubble, ParityResult::Unhandled},
    {7, 2, ParityEvent::PointerDown, ParityPhase::Preview, ParityResult::Unhandled},
    {7, 2, ParityEvent::PointerDown, ParityPhase::Bubble, ParityResult::Handled},
    {8, 2, ParityEvent::PointerUp, ParityPhase::Bubble, ParityResult::Handled},
    {9, 2, ParityEvent::PointerLeave, ParityPhase::Direct, ParityResult::None},
    {9, 3, ParityEvent::PointerEnter, ParityPhase::Direct, ParityResult::None},
    {9, 3, ParityEvent::PointerMove, ParityPhase::Bubble, ParityResult::Unhandled},
    {10, 3, ParityEvent::PointerDown, ParityPhase::Preview, ParityResult::Unhandled},
    {10, 3, ParityEvent::PointerDown, ParityPhase::Bubble, ParityResult::Handled},
    {11, 3, ParityEvent::PointerUp, ParityPhase::Bubble, ParityResult::Handled},
};
inline constexpr UserLine GridLayerUsers[] = {
    {0, NoIndex, NoIndex, ParityFocusCause::None},
    {0, NoIndex, WindowIndex, ParityFocusCause::Pointer},
    {0, NoIndex, WindowIndex, ParityFocusCause::Pointer},
    {0, NoIndex, WindowIndex, ParityFocusCause::Pointer},
    {0, NoIndex, WindowIndex, ParityFocusCause::Pointer},
    {0, NoIndex, WindowIndex, ParityFocusCause::Pointer},
    {0, NoIndex, WindowIndex, ParityFocusCause::Pointer},
    {0, NoIndex, WindowIndex, ParityFocusCause::Pointer},
    {0, NoIndex, WindowIndex, ParityFocusCause::Pointer},
    {0, NoIndex, WindowIndex, ParityFocusCause::Pointer},
    {0, NoIndex, WindowIndex, ParityFocusCause::Pointer},
    {0, NoIndex, WindowIndex, ParityFocusCause::Pointer},
};
inline constexpr StateLine GridLayerStates[] = {
    {0, Span<const UserLine>(GridLayerUsers + 0, 1), NoIndex},
    {1, Span<const UserLine>(GridLayerUsers + 1, 1), NoIndex},
    {2, Span<const UserLine>(GridLayerUsers + 2, 1), NoIndex},
    {3, Span<const UserLine>(GridLayerUsers + 3, 1), NoIndex},
    {4, Span<const UserLine>(GridLayerUsers + 4, 1), NoIndex},
    {5, Span<const UserLine>(GridLayerUsers + 5, 1), NoIndex},
    {6, Span<const UserLine>(GridLayerUsers + 6, 1), NoIndex},
    {7, Span<const UserLine>(GridLayerUsers + 7, 1), NoIndex},
    {8, Span<const UserLine>(GridLayerUsers + 8, 1), NoIndex},
    {9, Span<const UserLine>(GridLayerUsers + 9, 1), NoIndex},
    {10, Span<const UserLine>(GridLayerUsers + 10, 1), NoIndex},
    {11, Span<const UserLine>(GridLayerUsers + 11, 1), NoIndex},
};
inline constexpr SceneDesc GridLayerScene = {"GridLayer", ParitySuite::Layout, 100.0f, 60.0f, 1.0f, 1.0f, 1, GridLayerNodes, GridLayerSteps, GridLayerLayout, GridLayerRecords, GridLayerStates};

inline constexpr NodeDesc GridAlignNudgeNodes[] = {
    {.id = "grid", .type = NodeType::Grid, .parent = NoIndex, .visibility = ParityVisibility::Visible, .grid = {.columnFill = {1.0f, 1.0f}, .rowFill = {1.0f}}},
    {.id = "center", .type = NodeType::Probe, .parent = 0, .visibility = ParityVisibility::Visible, .probe = {.size = {20.0f, 10.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.column = 0, .row = 0, .columnSpan = 1, .rowSpan = 1, .layer = 2, .nudge = {0.0f, 0.0f}, .padding = {6.0f, 2.0f, 2.0f, 8.0f}, .hAlign = ParityAlign::Center, .vAlign = ParityAlign::Center}},
    {.id = "end", .type = NodeType::Probe, .parent = 0, .visibility = ParityVisibility::Visible, .probe = {.size = {20.0f, 10.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.column = 1, .row = 0, .columnSpan = 1, .rowSpan = 1, .layer = -1, .nudge = {-3.0f, 4.0f}, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::End, .vAlign = ParityAlign::End}},
    {.id = "start", .type = NodeType::Probe, .parent = 0, .visibility = ParityVisibility::Visible, .probe = {.size = {20.0f, 10.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.column = 1, .row = 0, .columnSpan = 1, .rowSpan = 1, .layer = 0, .nudge = {5.0f, 0.5f}, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Start, .vAlign = ParityAlign::Start}},
    {.id = "fill", .type = NodeType::Probe, .parent = 0, .visibility = ParityVisibility::Visible, .probe = {.size = {20.0f, 10.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.column = 0, .row = 1, .columnSpan = 2, .rowSpan = 1, .layer = 0, .nudge = {2.0f, 2.0f}, .padding = {1.0f, 2.0f, 3.0f, 4.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
};
inline constexpr LayoutLine GridAlignNudgeLayout[] = {
    {0, 0.0f, 0.0f, 200.0f, 100.0f, 1.0f},
    {1, 44.0f, 31.0f, 20.0f, 10.0f, 1.0f},
    {2, 177.0f, 78.0f, 20.0f, 10.0f, 1.0f},
    {3, 105.0f, 0.5f, 20.0f, 10.0f, 1.0f},
    {4, 3.0f, 88.0f, 196.0f, 10.0f, 1.0f},
};
inline constexpr SceneDesc GridAlignNudgeScene = {"GridAlignNudge", ParitySuite::Layout, 200.0f, 100.0f, 1.0f, 1.0f, 1, GridAlignNudgeNodes, {}, GridAlignNudgeLayout, {}, {}};

inline constexpr NodeDesc GridCollapsedColumnNodes[] = {
    {.id = "grid", .type = NodeType::Grid, .parent = NoIndex, .visibility = ParityVisibility::Visible, .grid = {.columnFill = {0.0f, 1.0f, 1.0f}, .rowFill = {}}},
    {.id = "a", .type = NodeType::Probe, .parent = 0, .visibility = ParityVisibility::Visible, .probe = {.size = {30.0f, 10.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.column = 0, .row = 0, .columnSpan = 1, .rowSpan = 1, .layer = 0, .nudge = {0.0f, 0.0f}, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
    {.id = "b", .type = NodeType::Probe, .parent = 0, .visibility = ParityVisibility::Visible, .probe = {.size = {20.0f, 10.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.column = 1, .row = 0, .columnSpan = 1, .rowSpan = 1, .layer = 0, .nudge = {0.0f, 0.0f}, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
    {.id = "gone", .type = NodeType::Probe, .parent = 0, .visibility = ParityVisibility::Collapsed, .probe = {.size = {40.0f, 40.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.column = 2, .row = 1, .columnSpan = 1, .rowSpan = 1, .layer = 0, .nudge = {0.0f, 0.0f}, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
};
inline constexpr LayoutLine GridCollapsedColumnLayout[] = {
    {0, 0.0f, 0.0f, 200.0f, 60.0f, 1.0f},
    {1, 0.0f, 0.0f, 30.0f, 10.0f, 1.0f},
    {2, 30.0f, 0.0f, 85.0f, 10.0f, 1.0f},
};
inline constexpr SceneDesc GridCollapsedColumnScene = {"GridCollapsedColumn", ParitySuite::Layout, 200.0f, 60.0f, 1.0f, 1.0f, 1, GridCollapsedColumnNodes, {}, GridCollapsedColumnLayout, {}, {}};

inline constexpr NodeDesc GridDesiredNodes[] = {
    {.id = "row", .type = NodeType::HStack, .parent = NoIndex, .visibility = ParityVisibility::Visible, .stack = {.flow = ParityFlow::Inherit}},
    {.id = "grid", .type = NodeType::Grid, .parent = 0, .visibility = ParityVisibility::Visible, .grid = {.columnFill = {1.0f}, .rowFill = {}}, .slot = {.rule = SlotRule::Auto, .weight = 1.0f, .shrink = 1.0f, .minSize = 0.0f, .maxSize = 0.0f, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Start}},
    {.id = "a", .type = NodeType::Probe, .parent = 1, .visibility = ParityVisibility::Visible, .probe = {.size = {30.0f, 10.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.column = 0, .row = 0, .columnSpan = 1, .rowSpan = 1, .layer = 0, .nudge = {0.0f, 0.0f}, .padding = {1.0f, 1.0f, 1.0f, 1.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
    {.id = "b", .type = NodeType::Probe, .parent = 1, .visibility = ParityVisibility::Visible, .probe = {.size = {25.0f, 20.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.column = 1, .row = 1, .columnSpan = 2, .rowSpan = 1, .layer = 0, .nudge = {0.0f, 0.0f}, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
    {.id = "after", .type = NodeType::Probe, .parent = 0, .visibility = ParityVisibility::Visible, .probe = {.size = {10.0f, 10.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.rule = SlotRule::Auto, .weight = 1.0f, .shrink = 1.0f, .minSize = 0.0f, .maxSize = 0.0f, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
};
inline constexpr LayoutLine GridDesiredLayout[] = {
    {0, 0.0f, 0.0f, 300.0f, 100.0f, 1.0f},
    {1, 0.0f, 0.0f, 57.0f, 32.0f, 1.0f},
    {2, 1.0f, 1.0f, 30.0f, 10.0f, 1.0f},
    {3, 32.0f, 12.0f, 25.0f, 20.0f, 1.0f},
    {4, 57.0f, 0.0f, 10.0f, 100.0f, 1.0f},
};
inline constexpr SceneDesc GridDesiredScene = {"GridDesired", ParitySuite::Layout, 300.0f, 100.0f, 1.0f, 1.0f, 1, GridDesiredNodes, {}, GridDesiredLayout, {}, {}};

inline constexpr NodeDesc WrapBasicNodes[] = {
    {.id = "wrap", .type = NodeType::Wrap, .parent = NoIndex, .visibility = ParityVisibility::Visible, .wrap = {.preferredSize = 100.0f, .innerPadding = {5.0f, 3.0f}, .useAllottedSize = false, .lineAlign = ParityAlign::Start}},
    {.id = "a", .type = NodeType::Probe, .parent = 0, .visibility = ParityVisibility::Visible, .probe = {.size = {40.0f, 10.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.forceNewLine = false, .fillEmptySpace = false, .fillLineWhenSizeLessThan = NoSize, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
    {.id = "b", .type = NodeType::Probe, .parent = 0, .visibility = ParityVisibility::Visible, .probe = {.size = {40.0f, 20.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.forceNewLine = false, .fillEmptySpace = false, .fillLineWhenSizeLessThan = NoSize, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
    {.id = "c", .type = NodeType::Probe, .parent = 0, .visibility = ParityVisibility::Visible, .probe = {.size = {30.0f, 10.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.forceNewLine = false, .fillEmptySpace = false, .fillLineWhenSizeLessThan = NoSize, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
    {.id = "d", .type = NodeType::Probe, .parent = 0, .visibility = ParityVisibility::Visible, .probe = {.size = {50.0f, 15.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.forceNewLine = false, .fillEmptySpace = false, .fillLineWhenSizeLessThan = NoSize, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
};
inline constexpr LayoutLine WrapBasicLayout[] = {
    {0, 0.0f, 0.0f, 200.0f, 100.0f, 1.0f},
    {1, 0.0f, 0.0f, 40.0f, 20.0f, 1.0f},
    {2, 45.0f, 0.0f, 40.0f, 20.0f, 1.0f},
    {3, 0.0f, 23.0f, 30.0f, 15.0f, 1.0f},
    {4, 35.0f, 23.0f, 50.0f, 15.0f, 1.0f},
};
inline constexpr SceneDesc WrapBasicScene = {"WrapBasic", ParitySuite::Layout, 200.0f, 100.0f, 1.0f, 1.0f, 1, WrapBasicNodes, {}, WrapBasicLayout, {}, {}};

inline constexpr NodeDesc WrapSlotRulesNodes[] = {
    {.id = "wrap", .type = NodeType::Wrap, .parent = NoIndex, .visibility = ParityVisibility::Visible, .wrap = {.preferredSize = 120.0f, .innerPadding = {0.0f, 0.0f}, .useAllottedSize = false, .lineAlign = ParityAlign::Start}},
    {.id = "first", .type = NodeType::Probe, .parent = 0, .visibility = ParityVisibility::Visible, .probe = {.size = {30.0f, 20.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.forceNewLine = false, .fillEmptySpace = false, .fillLineWhenSizeLessThan = NoSize, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
    {.id = "centered", .type = NodeType::Probe, .parent = 0, .visibility = ParityVisibility::Visible, .probe = {.size = {20.0f, 10.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.forceNewLine = false, .fillEmptySpace = false, .fillLineWhenSizeLessThan = NoSize, .padding = {2.0f, 0.0f, 3.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Center}},
    {.id = "forced", .type = NodeType::Probe, .parent = 0, .visibility = ParityVisibility::Visible, .probe = {.size = {25.0f, 10.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.forceNewLine = true, .fillEmptySpace = false, .fillLineWhenSizeLessThan = NoSize, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
    {.id = "filler", .type = NodeType::Probe, .parent = 0, .visibility = ParityVisibility::Visible, .probe = {.size = {20.0f, 10.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.forceNewLine = false, .fillEmptySpace = true, .fillLineWhenSizeLessThan = NoSize, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
    {.id = "wholeLine", .type = NodeType::Probe, .parent = 0, .visibility = ParityVisibility::Visible, .probe = {.size = {15.0f, 10.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.forceNewLine = false, .fillEmptySpace = false, .fillLineWhenSizeLessThan = 150.0f, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
    {.id = "notWhole", .type = NodeType::Probe, .parent = 0, .visibility = ParityVisibility::Visible, .probe = {.size = {15.0f, 10.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.forceNewLine = false, .fillEmptySpace = false, .fillLineWhenSizeLessThan = 90.0f, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::End}},
};
inline constexpr LayoutLine WrapSlotRulesLayout[] = {
    {0, 0.0f, 0.0f, 200.0f, 120.0f, 1.0f},
    {1, 0.0f, 0.0f, 30.0f, 20.0f, 1.0f},
    {2, 32.0f, 5.0f, 20.0f, 10.0f, 1.0f},
    {3, 0.0f, 20.0f, 25.0f, 10.0f, 1.0f},
    {4, 25.0f, 20.0f, 95.0f, 10.0f, 1.0f},
    {5, 0.0f, 30.0f, 120.0f, 10.0f, 1.0f},
    {6, 0.0f, 40.0f, 15.0f, 10.0f, 1.0f},
};
inline constexpr SceneDesc WrapSlotRulesScene = {"WrapSlotRules", ParitySuite::Layout, 200.0f, 120.0f, 1.0f, 1.0f, 1, WrapSlotRulesNodes, {}, WrapSlotRulesLayout, {}, {}};

inline constexpr NodeDesc WrapAllottedNodes[] = {
    {.id = "wrap", .type = NodeType::Wrap, .parent = NoIndex, .visibility = ParityVisibility::Visible, .wrap = {.preferredSize = 60.0f, .innerPadding = {4.0f, 2.0f}, .useAllottedSize = true, .lineAlign = ParityAlign::Start}},
    {.id = "a", .type = NodeType::Probe, .parent = 0, .visibility = ParityVisibility::Visible, .probe = {.size = {60.0f, 10.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.forceNewLine = false, .fillEmptySpace = false, .fillLineWhenSizeLessThan = NoSize, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
    {.id = "gone", .type = NodeType::Probe, .parent = 0, .visibility = ParityVisibility::Collapsed, .probe = {.size = {70.0f, 70.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.forceNewLine = false, .fillEmptySpace = false, .fillLineWhenSizeLessThan = NoSize, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
    {.id = "b", .type = NodeType::Probe, .parent = 0, .visibility = ParityVisibility::Visible, .probe = {.size = {60.0f, 12.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.forceNewLine = false, .fillEmptySpace = false, .fillLineWhenSizeLessThan = NoSize, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
    {.id = "c", .type = NodeType::Probe, .parent = 0, .visibility = ParityVisibility::Visible, .probe = {.size = {40.0f, 10.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.forceNewLine = false, .fillEmptySpace = false, .fillLineWhenSizeLessThan = NoSize, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
};
inline constexpr LayoutLine WrapAllottedLayout[] = {
    {0, 0.0f, 0.0f, 150.0f, 80.0f, 1.0f},
    {1, 0.0f, 0.0f, 60.0f, 12.0f, 1.0f},
    {3, 64.0f, 0.0f, 60.0f, 12.0f, 1.0f},
    {4, 0.0f, 14.0f, 40.0f, 10.0f, 1.0f},
};
inline constexpr SceneDesc WrapAllottedScene = {"WrapAllotted", ParitySuite::Layout, 150.0f, 80.0f, 1.0f, 1.0f, 1, WrapAllottedNodes, {}, WrapAllottedLayout, {}, {}};

inline constexpr NodeDesc VWrapBasicNodes[] = {
    {.id = "wrap", .type = NodeType::VWrap, .parent = NoIndex, .visibility = ParityVisibility::Visible, .wrap = {.preferredSize = 60.0f, .innerPadding = {6.0f, 2.0f}, .useAllottedSize = false, .lineAlign = ParityAlign::Start}},
    {.id = "a", .type = NodeType::Probe, .parent = 0, .visibility = ParityVisibility::Visible, .probe = {.size = {10.0f, 25.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.forceNewLine = false, .fillEmptySpace = false, .fillLineWhenSizeLessThan = NoSize, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
    {.id = "b", .type = NodeType::Probe, .parent = 0, .visibility = ParityVisibility::Visible, .probe = {.size = {20.0f, 25.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.forceNewLine = false, .fillEmptySpace = false, .fillLineWhenSizeLessThan = NoSize, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
    {.id = "c", .type = NodeType::Probe, .parent = 0, .visibility = ParityVisibility::Visible, .probe = {.size = {15.0f, 30.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.forceNewLine = false, .fillEmptySpace = false, .fillLineWhenSizeLessThan = NoSize, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Center, .vAlign = ParityAlign::Fill}},
    {.id = "d", .type = NodeType::Probe, .parent = 0, .visibility = ParityVisibility::Visible, .probe = {.size = {10.0f, 10.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.forceNewLine = false, .fillEmptySpace = false, .fillLineWhenSizeLessThan = NoSize, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
};
inline constexpr LayoutLine VWrapBasicLayout[] = {
    {0, 0.0f, 0.0f, 200.0f, 100.0f, 1.0f},
    {1, 0.0f, 0.0f, 20.0f, 25.0f, 1.0f},
    {2, 0.0f, 27.0f, 20.0f, 25.0f, 1.0f},
    {3, 26.0f, 0.0f, 15.0f, 30.0f, 1.0f},
    {4, 26.0f, 32.0f, 15.0f, 10.0f, 1.0f},
};
inline constexpr SceneDesc VWrapBasicScene = {"VWrapBasic", ParitySuite::Layout, 200.0f, 100.0f, 1.0f, 1.0f, 1, VWrapBasicNodes, {}, VWrapBasicLayout, {}, {}};

inline constexpr NodeDesc WrapDesiredNodes[] = {
    {.id = "stack", .type = NodeType::VStack, .parent = NoIndex, .visibility = ParityVisibility::Visible, .stack = {.flow = ParityFlow::Inherit}},
    {.id = "wrap", .type = NodeType::Wrap, .parent = 0, .visibility = ParityVisibility::Visible, .wrap = {.preferredSize = 80.0f, .innerPadding = {2.0f, 4.0f}, .useAllottedSize = false, .lineAlign = ParityAlign::Start}, .slot = {.rule = SlotRule::Auto, .weight = 1.0f, .shrink = 1.0f, .minSize = 0.0f, .maxSize = 0.0f, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Start, .vAlign = ParityAlign::Fill}},
    {.id = "a", .type = NodeType::Probe, .parent = 1, .visibility = ParityVisibility::Visible, .probe = {.size = {50.0f, 10.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.forceNewLine = false, .fillEmptySpace = false, .fillLineWhenSizeLessThan = NoSize, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
    {.id = "b", .type = NodeType::Probe, .parent = 1, .visibility = ParityVisibility::Visible, .probe = {.size = {40.0f, 12.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.forceNewLine = false, .fillEmptySpace = false, .fillLineWhenSizeLessThan = NoSize, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
    {.id = "c", .type = NodeType::Probe, .parent = 1, .visibility = ParityVisibility::Visible, .probe = {.size = {30.0f, 8.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.forceNewLine = false, .fillEmptySpace = false, .fillLineWhenSizeLessThan = NoSize, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
    {.id = "after", .type = NodeType::Probe, .parent = 0, .visibility = ParityVisibility::Visible, .probe = {.size = {10.0f, 10.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.rule = SlotRule::Auto, .weight = 1.0f, .shrink = 1.0f, .minSize = 0.0f, .maxSize = 0.0f, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
};
inline constexpr LayoutLine WrapDesiredLayout[] = {
    {0, 0.0f, 0.0f, 200.0f, 120.0f, 1.0f},
    {1, 0.0f, 0.0f, 72.0f, 26.0f, 1.0f},
    {2, 0.0f, 0.0f, 50.0f, 10.0f, 1.0f},
    {3, 0.0f, 14.0f, 40.0f, 12.0f, 1.0f},
    {4, 42.0f, 14.0f, 30.0f, 12.0f, 1.0f},
    {5, 0.0f, 26.0f, 200.0f, 10.0f, 1.0f},
};
inline constexpr SceneDesc WrapDesiredScene = {"WrapDesired", ParitySuite::Layout, 200.0f, 120.0f, 1.0f, 1.0f, 1, WrapDesiredNodes, {}, WrapDesiredLayout, {}, {}};

inline constexpr NodeDesc WrapLineAlignNodes[] = {
    {.id = "wrap", .type = NodeType::Wrap, .parent = NoIndex, .visibility = ParityVisibility::Visible, .wrap = {.preferredSize = 100.0f, .innerPadding = {0.0f, 0.0f}, .useAllottedSize = false, .lineAlign = ParityAlign::Center}},
    {.id = "a", .type = NodeType::Probe, .parent = 0, .visibility = ParityVisibility::Visible, .probe = {.size = {30.0f, 10.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.forceNewLine = false, .fillEmptySpace = false, .fillLineWhenSizeLessThan = NoSize, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
    {.id = "b", .type = NodeType::Probe, .parent = 0, .visibility = ParityVisibility::Visible, .probe = {.size = {30.0f, 10.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.forceNewLine = false, .fillEmptySpace = false, .fillLineWhenSizeLessThan = NoSize, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
    {.id = "c", .type = NodeType::Probe, .parent = 0, .visibility = ParityVisibility::Visible, .probe = {.size = {50.0f, 10.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.forceNewLine = false, .fillEmptySpace = false, .fillLineWhenSizeLessThan = NoSize, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
};
inline constexpr LayoutLine WrapLineAlignLayout[] = {
    {0, 0.0f, 0.0f, 200.0f, 60.0f, 1.0f},
    {1, 70.0f, 0.0f, 30.0f, 10.0f, 1.0f},
    {2, 100.0f, 0.0f, 30.0f, 10.0f, 1.0f},
    {3, 75.0f, 10.0f, 50.0f, 10.0f, 1.0f},
};
inline constexpr SceneDesc WrapLineAlignScene = {"WrapLineAlign", ParitySuite::Layout, 200.0f, 60.0f, 1.0f, 1.0f, 1, WrapLineAlignNodes, {}, WrapLineAlignLayout, {}, {}};

inline constexpr NodeDesc WrapLineEndNodes[] = {
    {.id = "wrap", .type = NodeType::Wrap, .parent = NoIndex, .visibility = ParityVisibility::Visible, .wrap = {.preferredSize = 100.0f, .innerPadding = {3.0f, 0.0f}, .useAllottedSize = false, .lineAlign = ParityAlign::End}},
    {.id = "a", .type = NodeType::Probe, .parent = 0, .visibility = ParityVisibility::Visible, .probe = {.size = {30.5f, 10.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.forceNewLine = false, .fillEmptySpace = false, .fillLineWhenSizeLessThan = NoSize, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
    {.id = "b", .type = NodeType::Probe, .parent = 0, .visibility = ParityVisibility::Visible, .probe = {.size = {30.0f, 10.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.forceNewLine = false, .fillEmptySpace = false, .fillLineWhenSizeLessThan = NoSize, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
    {.id = "c", .type = NodeType::Probe, .parent = 0, .visibility = ParityVisibility::Visible, .probe = {.size = {50.0f, 10.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.forceNewLine = false, .fillEmptySpace = false, .fillLineWhenSizeLessThan = NoSize, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
};
inline constexpr LayoutLine WrapLineEndLayout[] = {
    {0, 0.0f, 0.0f, 200.0f, 40.0f, 1.0f},
    {1, 136.0f, 0.0f, 30.5f, 10.0f, 1.0f},
    {2, 169.5f, 0.0f, 30.0f, 10.0f, 1.0f},
    {3, 150.0f, 10.0f, 50.0f, 10.0f, 1.0f},
};
inline constexpr SceneDesc WrapLineEndScene = {"WrapLineEnd", ParitySuite::Layout, 200.0f, 40.0f, 1.0f, 1.0f, 1, WrapLineEndNodes, {}, WrapLineEndLayout, {}, {}};

inline constexpr NodeDesc WrapLineFillNodes[] = {
    {.id = "wrap", .type = NodeType::Wrap, .parent = NoIndex, .visibility = ParityVisibility::Visible, .wrap = {.preferredSize = 100.0f, .innerPadding = {4.0f, 2.0f}, .useAllottedSize = false, .lineAlign = ParityAlign::Fill}},
    {.id = "a", .type = NodeType::Probe, .parent = 0, .visibility = ParityVisibility::Visible, .probe = {.size = {30.0f, 10.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.forceNewLine = false, .fillEmptySpace = false, .fillLineWhenSizeLessThan = NoSize, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
    {.id = "b", .type = NodeType::Probe, .parent = 0, .visibility = ParityVisibility::Visible, .probe = {.size = {30.0f, 10.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.forceNewLine = false, .fillEmptySpace = false, .fillLineWhenSizeLessThan = NoSize, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Center, .vAlign = ParityAlign::Fill}},
    {.id = "c", .type = NodeType::Probe, .parent = 0, .visibility = ParityVisibility::Visible, .probe = {.size = {50.0f, 10.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.forceNewLine = false, .fillEmptySpace = true, .fillLineWhenSizeLessThan = NoSize, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
};
inline constexpr LayoutLine WrapLineFillLayout[] = {
    {0, 0.0f, 0.0f, 200.0f, 40.0f, 1.0f},
    {1, 0.0f, 0.0f, 98.0f, 10.0f, 1.0f},
    {2, 136.0f, 0.0f, 30.0f, 10.0f, 1.0f},
    {3, 0.0f, 12.0f, 200.0f, 10.0f, 1.0f},
};
inline constexpr SceneDesc WrapLineFillScene = {"WrapLineFill", ParitySuite::Layout, 200.0f, 40.0f, 1.0f, 1.0f, 1, WrapLineFillNodes, {}, WrapLineFillLayout, {}, {}};

inline constexpr NodeDesc WrapRightToLeftNodes[] = {
    {.id = "stack", .type = NodeType::VStack, .parent = NoIndex, .visibility = ParityVisibility::Visible, .stack = {.flow = ParityFlow::RightToLeft}},
    {.id = "wrap", .type = NodeType::Wrap, .parent = 0, .visibility = ParityVisibility::Visible, .wrap = {.preferredSize = 100.0f, .innerPadding = {5.0f, 0.0f}, .useAllottedSize = false, .lineAlign = ParityAlign::Start}, .slot = {.rule = SlotRule::Fill, .weight = 1.0f, .shrink = 1.0f, .minSize = 0.0f, .maxSize = 0.0f, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
    {.id = "a", .type = NodeType::Probe, .parent = 1, .visibility = ParityVisibility::Visible, .probe = {.size = {30.0f, 10.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.forceNewLine = false, .fillEmptySpace = false, .fillLineWhenSizeLessThan = NoSize, .padding = {4.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
    {.id = "b", .type = NodeType::Probe, .parent = 1, .visibility = ParityVisibility::Visible, .probe = {.size = {20.0f, 20.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.forceNewLine = false, .fillEmptySpace = false, .fillLineWhenSizeLessThan = NoSize, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Start, .vAlign = ParityAlign::Center}},
    {.id = "c", .type = NodeType::Probe, .parent = 1, .visibility = ParityVisibility::Visible, .probe = {.size = {50.0f, 10.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.forceNewLine = false, .fillEmptySpace = false, .fillLineWhenSizeLessThan = NoSize, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
};
inline constexpr LayoutLine WrapRightToLeftLayout[] = {
    {0, 0.0f, 0.0f, 200.0f, 60.0f, 1.0f},
    {1, 0.0f, 0.0f, 200.0f, 60.0f, 1.0f},
    {2, 70.0f, 0.0f, 30.0f, 20.0f, 1.0f},
    {3, 41.0f, 0.0f, 20.0f, 20.0f, 1.0f},
    {4, 50.0f, 20.0f, 50.0f, 10.0f, 1.0f},
};
inline constexpr SceneDesc WrapRightToLeftScene = {"WrapRightToLeft", ParitySuite::Layout, 200.0f, 60.0f, 1.0f, 1.0f, 1, WrapRightToLeftNodes, {}, WrapRightToLeftLayout, {}, {}};

inline constexpr NodeDesc VWrapRightToLeftNodes[] = {
    {.id = "stack", .type = NodeType::VStack, .parent = NoIndex, .visibility = ParityVisibility::Visible, .stack = {.flow = ParityFlow::RightToLeft}},
    {.id = "wrap", .type = NodeType::VWrap, .parent = 0, .visibility = ParityVisibility::Visible, .wrap = {.preferredSize = 50.0f, .innerPadding = {0.0f, 0.0f}, .useAllottedSize = false, .lineAlign = ParityAlign::Start}, .slot = {.rule = SlotRule::Fill, .weight = 1.0f, .shrink = 1.0f, .minSize = 0.0f, .maxSize = 0.0f, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
    {.id = "a", .type = NodeType::Probe, .parent = 1, .visibility = ParityVisibility::Visible, .probe = {.size = {30.0f, 30.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.forceNewLine = false, .fillEmptySpace = false, .fillLineWhenSizeLessThan = NoSize, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
    {.id = "b", .type = NodeType::Probe, .parent = 1, .visibility = ParityVisibility::Visible, .probe = {.size = {20.0f, 30.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.forceNewLine = false, .fillEmptySpace = false, .fillLineWhenSizeLessThan = NoSize, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
};
inline constexpr LayoutLine VWrapRightToLeftLayout[] = {
    {0, 0.0f, 0.0f, 200.0f, 60.0f, 1.0f},
    {1, 0.0f, 0.0f, 200.0f, 60.0f, 1.0f},
    {2, 20.0f, 0.0f, 30.0f, 30.0f, 1.0f},
    {3, 0.0f, 0.0f, 20.0f, 30.0f, 1.0f},
};
inline constexpr SceneDesc VWrapRightToLeftScene = {"VWrapRightToLeft", ParitySuite::Layout, 200.0f, 60.0f, 1.0f, 1.0f, 1, VWrapRightToLeftNodes, {}, VWrapRightToLeftLayout, {}, {}};

inline constexpr NodeDesc WrapRightToLeftAlignNodes[] = {
    {.id = "stack", .type = NodeType::VStack, .parent = NoIndex, .visibility = ParityVisibility::Visible, .stack = {.flow = ParityFlow::RightToLeft}},
    {.id = "center", .type = NodeType::Wrap, .parent = 0, .visibility = ParityVisibility::Visible, .wrap = {.preferredSize = 100.0f, .innerPadding = {4.0f, 0.0f}, .useAllottedSize = false, .lineAlign = ParityAlign::Center}, .slot = {.rule = SlotRule::Auto, .weight = 1.0f, .shrink = 1.0f, .minSize = 0.0f, .maxSize = 0.0f, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
    {.id = "centerA", .type = NodeType::Probe, .parent = 1, .visibility = ParityVisibility::Visible, .probe = {.size = {30.0f, 10.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.forceNewLine = false, .fillEmptySpace = false, .fillLineWhenSizeLessThan = NoSize, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
    {.id = "centerB", .type = NodeType::Probe, .parent = 1, .visibility = ParityVisibility::Visible, .probe = {.size = {20.0f, 10.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.forceNewLine = false, .fillEmptySpace = false, .fillLineWhenSizeLessThan = NoSize, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
    {.id = "fill", .type = NodeType::Wrap, .parent = 0, .visibility = ParityVisibility::Visible, .wrap = {.preferredSize = 100.0f, .innerPadding = {4.0f, 0.0f}, .useAllottedSize = false, .lineAlign = ParityAlign::Fill}, .slot = {.rule = SlotRule::Auto, .weight = 1.0f, .shrink = 1.0f, .minSize = 0.0f, .maxSize = 0.0f, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
    {.id = "fillA", .type = NodeType::Probe, .parent = 4, .visibility = ParityVisibility::Visible, .probe = {.size = {30.0f, 10.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.forceNewLine = false, .fillEmptySpace = false, .fillLineWhenSizeLessThan = NoSize, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
    {.id = "fillB", .type = NodeType::Probe, .parent = 4, .visibility = ParityVisibility::Visible, .probe = {.size = {50.0f, 10.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.forceNewLine = false, .fillEmptySpace = false, .fillLineWhenSizeLessThan = NoSize, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
};
inline constexpr LayoutLine WrapRightToLeftAlignLayout[] = {
    {0, 0.0f, 0.0f, 200.0f, 60.0f, 1.0f},
    {1, 0.0f, 0.0f, 200.0f, 10.0f, 1.0f},
    {2, 143.0f, 0.0f, 30.0f, 10.0f, 1.0f},
    {3, 119.0f, 0.0f, 20.0f, 10.0f, 1.0f},
    {4, 0.0f, 10.0f, 200.0f, 10.0f, 1.0f},
    {5, 70.0f, 10.0f, 73.5f, 10.0f, 1.0f},
    {6, 59.5f, 10.0f, 122.5f, 10.0f, 1.0f},
};
inline constexpr SceneDesc WrapRightToLeftAlignScene = {"WrapRightToLeftAlign", ParitySuite::Layout, 200.0f, 60.0f, 1.0f, 1.0f, 1, WrapRightToLeftAlignNodes, {}, WrapRightToLeftAlignLayout, {}, {}};

inline constexpr NodeDesc WrapFillNotLastNodes[] = {
    {.id = "wrap", .type = NodeType::Wrap, .parent = NoIndex, .visibility = ParityVisibility::Visible, .wrap = {.preferredSize = 100.0f, .innerPadding = {2.0f, 2.0f}, .useAllottedSize = false, .lineAlign = ParityAlign::Start}},
    {.id = "filler", .type = NodeType::Probe, .parent = 0, .visibility = ParityVisibility::Visible, .probe = {.size = {30.0f, 10.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.forceNewLine = false, .fillEmptySpace = true, .fillLineWhenSizeLessThan = NoSize, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
    {.id = "next", .type = NodeType::Probe, .parent = 0, .visibility = ParityVisibility::Visible, .probe = {.size = {30.0f, 10.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.forceNewLine = false, .fillEmptySpace = false, .fillLineWhenSizeLessThan = NoSize, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
    {.id = "last", .type = NodeType::Probe, .parent = 0, .visibility = ParityVisibility::Visible, .probe = {.size = {20.0f, 10.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.forceNewLine = false, .fillEmptySpace = false, .fillLineWhenSizeLessThan = NoSize, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
};
inline constexpr LayoutLine WrapFillNotLastLayout[] = {
    {0, 0.0f, 0.0f, 200.0f, 60.0f, 1.0f},
    {1, 0.0f, 0.0f, 30.0f, 10.0f, 1.0f},
    {2, 32.0f, 0.0f, 30.0f, 10.0f, 1.0f},
    {3, 64.0f, 0.0f, 20.0f, 10.0f, 1.0f},
};
inline constexpr SceneDesc WrapFillNotLastScene = {"WrapFillNotLast", ParitySuite::Layout, 200.0f, 60.0f, 1.0f, 1.0f, 1, WrapFillNotLastNodes, {}, WrapFillNotLastLayout, {}, {}};

inline constexpr NodeDesc WrapCollapsedNodes[] = {
    {.id = "wrap", .type = NodeType::Wrap, .parent = NoIndex, .visibility = ParityVisibility::Visible, .wrap = {.preferredSize = 100.0f, .innerPadding = {3.0f, 2.0f}, .useAllottedSize = false, .lineAlign = ParityAlign::Start}},
    {.id = "goneFirst", .type = NodeType::Probe, .parent = 0, .visibility = ParityVisibility::Collapsed, .probe = {.size = {50.0f, 10.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.forceNewLine = false, .fillEmptySpace = false, .fillLineWhenSizeLessThan = NoSize, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
    {.id = "a", .type = NodeType::Probe, .parent = 0, .visibility = ParityVisibility::Visible, .probe = {.size = {30.0f, 10.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.forceNewLine = false, .fillEmptySpace = false, .fillLineWhenSizeLessThan = NoSize, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
    {.id = "filler", .type = NodeType::Probe, .parent = 0, .visibility = ParityVisibility::Visible, .probe = {.size = {20.0f, 10.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.forceNewLine = false, .fillEmptySpace = true, .fillLineWhenSizeLessThan = NoSize, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
    {.id = "goneAfterFill", .type = NodeType::Probe, .parent = 0, .visibility = ParityVisibility::Collapsed, .probe = {.size = {40.0f, 10.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.forceNewLine = false, .fillEmptySpace = false, .fillLineWhenSizeLessThan = NoSize, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
    {.id = "b", .type = NodeType::Probe, .parent = 0, .visibility = ParityVisibility::Visible, .probe = {.size = {30.0f, 10.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.forceNewLine = false, .fillEmptySpace = false, .fillLineWhenSizeLessThan = NoSize, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
};
inline constexpr LayoutLine WrapCollapsedLayout[] = {
    {0, 0.0f, 0.0f, 200.0f, 60.0f, 1.0f},
    {2, 0.0f, 0.0f, 30.0f, 10.0f, 1.0f},
    {3, 33.0f, 0.0f, 20.0f, 10.0f, 1.0f},
    {5, 56.0f, 0.0f, 30.0f, 10.0f, 1.0f},
};
inline constexpr SceneDesc WrapCollapsedScene = {"WrapCollapsed", ParitySuite::Layout, 200.0f, 60.0f, 1.0f, 1.0f, 1, WrapCollapsedNodes, {}, WrapCollapsedLayout, {}, {}};

inline constexpr NodeDesc VWrapCollapsedNodes[] = {
    {.id = "wrap", .type = NodeType::VWrap, .parent = NoIndex, .visibility = ParityVisibility::Visible, .wrap = {.preferredSize = 50.0f, .innerPadding = {3.0f, 2.0f}, .useAllottedSize = false, .lineAlign = ParityAlign::Start}},
    {.id = "goneFirst", .type = NodeType::Probe, .parent = 0, .visibility = ParityVisibility::Collapsed, .probe = {.size = {10.0f, 40.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.forceNewLine = false, .fillEmptySpace = false, .fillLineWhenSizeLessThan = NoSize, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
    {.id = "a", .type = NodeType::Probe, .parent = 0, .visibility = ParityVisibility::Visible, .probe = {.size = {10.0f, 20.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.forceNewLine = false, .fillEmptySpace = false, .fillLineWhenSizeLessThan = NoSize, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
    {.id = "goneMiddle", .type = NodeType::Probe, .parent = 0, .visibility = ParityVisibility::Collapsed, .probe = {.size = {10.0f, 30.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.forceNewLine = false, .fillEmptySpace = false, .fillLineWhenSizeLessThan = NoSize, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
    {.id = "b", .type = NodeType::Probe, .parent = 0, .visibility = ParityVisibility::Visible, .probe = {.size = {15.0f, 20.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.forceNewLine = false, .fillEmptySpace = false, .fillLineWhenSizeLessThan = NoSize, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
    {.id = "c", .type = NodeType::Probe, .parent = 0, .visibility = ParityVisibility::Visible, .probe = {.size = {10.0f, 20.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.forceNewLine = false, .fillEmptySpace = false, .fillLineWhenSizeLessThan = NoSize, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
};
inline constexpr LayoutLine VWrapCollapsedLayout[] = {
    {0, 0.0f, 0.0f, 200.0f, 80.0f, 1.0f},
    {2, 0.0f, 0.0f, 15.0f, 20.0f, 1.0f},
    {4, 0.0f, 22.0f, 15.0f, 20.0f, 1.0f},
    {5, 18.0f, 0.0f, 10.0f, 20.0f, 1.0f},
};
inline constexpr SceneDesc VWrapCollapsedScene = {"VWrapCollapsed", ParitySuite::Layout, 200.0f, 80.0f, 1.0f, 1.0f, 1, VWrapCollapsedNodes, {}, VWrapCollapsedLayout, {}, {}};

inline constexpr NodeDesc VWrapAllottedFillNodes[] = {
    {.id = "wrap", .type = NodeType::VWrap, .parent = NoIndex, .visibility = ParityVisibility::Visible, .wrap = {.preferredSize = 30.0f, .innerPadding = {4.0f, 2.0f}, .useAllottedSize = true, .lineAlign = ParityAlign::Start}},
    {.id = "a", .type = NodeType::Probe, .parent = 0, .visibility = ParityVisibility::Visible, .probe = {.size = {10.0f, 20.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.forceNewLine = false, .fillEmptySpace = false, .fillLineWhenSizeLessThan = NoSize, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
    {.id = "whole", .type = NodeType::Probe, .parent = 0, .visibility = ParityVisibility::Visible, .probe = {.size = {12.0f, 10.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.forceNewLine = false, .fillEmptySpace = false, .fillLineWhenSizeLessThan = 100.0f, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
    {.id = "b", .type = NodeType::Probe, .parent = 0, .visibility = ParityVisibility::Visible, .probe = {.size = {10.0f, 15.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.forceNewLine = false, .fillEmptySpace = false, .fillLineWhenSizeLessThan = NoSize, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
    {.id = "filler", .type = NodeType::Probe, .parent = 0, .visibility = ParityVisibility::Visible, .probe = {.size = {8.0f, 10.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.forceNewLine = false, .fillEmptySpace = true, .fillLineWhenSizeLessThan = NoSize, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
    {.id = "c", .type = NodeType::Probe, .parent = 0, .visibility = ParityVisibility::Visible, .probe = {.size = {10.0f, 10.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.forceNewLine = false, .fillEmptySpace = false, .fillLineWhenSizeLessThan = NoSize, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
};
inline constexpr LayoutLine VWrapAllottedFillLayout[] = {
    {0, 0.0f, 0.0f, 200.0f, 60.0f, 1.0f},
    {1, 0.0f, 0.0f, 10.0f, 20.0f, 1.0f},
    {2, 14.0f, 0.0f, 12.0f, 60.0f, 1.0f},
    {3, 30.0f, 0.0f, 10.0f, 15.0f, 1.0f},
    {4, 30.0f, 17.0f, 10.0f, 10.0f, 1.0f},
    {5, 30.0f, 29.0f, 10.0f, 10.0f, 1.0f},
};
inline constexpr SceneDesc VWrapAllottedFillScene = {"VWrapAllottedFill", ParitySuite::Layout, 200.0f, 60.0f, 1.0f, 1.0f, 1, VWrapAllottedFillNodes, {}, VWrapAllottedFillLayout, {}, {}};

inline constexpr NodeDesc FitModesNodes[] = {
    {.id = "row", .type = NodeType::HStack, .parent = NoIndex, .visibility = ParityVisibility::Visible, .stack = {.flow = ParityFlow::Inherit}},
    {.id = "plain", .type = NodeType::Fit, .parent = 0, .visibility = ParityVisibility::Visible, .fit = {.stretch = ParityStretch::None, .direction = ParityStretchDirection::Both, .userScale = 1.0f, .hAlign = ParityAlign::Center, .vAlign = ParityAlign::Center, .ignoreInheritedScale = false}, .slot = {.rule = SlotRule::Fill, .weight = 1.0f, .shrink = 1.0f, .minSize = 0.0f, .maxSize = 0.0f, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
    {.id = "plainChild", .type = NodeType::Probe, .parent = 1, .visibility = ParityVisibility::Visible, .probe = {.size = {40.0f, 20.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}},
    {.id = "fill", .type = NodeType::Fit, .parent = 0, .visibility = ParityVisibility::Visible, .fit = {.stretch = ParityStretch::Fill, .direction = ParityStretchDirection::Both, .userScale = 1.0f, .hAlign = ParityAlign::Center, .vAlign = ParityAlign::Center, .ignoreInheritedScale = false}, .slot = {.rule = SlotRule::Fill, .weight = 1.0f, .shrink = 1.0f, .minSize = 0.0f, .maxSize = 0.0f, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
    {.id = "fillChild", .type = NodeType::Probe, .parent = 3, .visibility = ParityVisibility::Visible, .probe = {.size = {40.0f, 20.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}},
    {.id = "fit", .type = NodeType::Fit, .parent = 0, .visibility = ParityVisibility::Visible, .fit = {.stretch = ParityStretch::ScaleToFit, .direction = ParityStretchDirection::Both, .userScale = 1.0f, .hAlign = ParityAlign::Center, .vAlign = ParityAlign::Center, .ignoreInheritedScale = false}, .slot = {.rule = SlotRule::Fill, .weight = 1.0f, .shrink = 1.0f, .minSize = 0.0f, .maxSize = 0.0f, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
    {.id = "fitChild", .type = NodeType::Probe, .parent = 5, .visibility = ParityVisibility::Visible, .probe = {.size = {40.0f, 20.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}},
    {.id = "fitX", .type = NodeType::Fit, .parent = 0, .visibility = ParityVisibility::Visible, .fit = {.stretch = ParityStretch::ScaleToFitX, .direction = ParityStretchDirection::Both, .userScale = 1.0f, .hAlign = ParityAlign::Center, .vAlign = ParityAlign::Center, .ignoreInheritedScale = false}, .slot = {.rule = SlotRule::Fill, .weight = 1.0f, .shrink = 1.0f, .minSize = 0.0f, .maxSize = 0.0f, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
    {.id = "fitXChild", .type = NodeType::Probe, .parent = 7, .visibility = ParityVisibility::Visible, .probe = {.size = {40.0f, 20.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}},
    {.id = "fitY", .type = NodeType::Fit, .parent = 0, .visibility = ParityVisibility::Visible, .fit = {.stretch = ParityStretch::ScaleToFitY, .direction = ParityStretchDirection::Both, .userScale = 1.0f, .hAlign = ParityAlign::Center, .vAlign = ParityAlign::Center, .ignoreInheritedScale = false}, .slot = {.rule = SlotRule::Fill, .weight = 1.0f, .shrink = 1.0f, .minSize = 0.0f, .maxSize = 0.0f, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
    {.id = "fitYChild", .type = NodeType::Probe, .parent = 9, .visibility = ParityVisibility::Visible, .probe = {.size = {40.0f, 20.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}},
    {.id = "cover", .type = NodeType::Fit, .parent = 0, .visibility = ParityVisibility::Visible, .fit = {.stretch = ParityStretch::ScaleToFill, .direction = ParityStretchDirection::Both, .userScale = 1.0f, .hAlign = ParityAlign::Center, .vAlign = ParityAlign::Center, .ignoreInheritedScale = false}, .slot = {.rule = SlotRule::Fill, .weight = 1.0f, .shrink = 1.0f, .minSize = 0.0f, .maxSize = 0.0f, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
    {.id = "coverChild", .type = NodeType::Probe, .parent = 11, .visibility = ParityVisibility::Visible, .probe = {.size = {40.0f, 20.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}},
};
inline constexpr LayoutLine FitModesLayout[] = {
    {0, 0.0f, 0.0f, 600.0f, 80.0f, 1.0f},
    {1, 0.0f, 0.0f, 100.0f, 80.0f, 1.0f},
    {2, 30.0f, 30.0f, 40.0f, 20.0f, 1.0f},
    {3, 100.0f, 0.0f, 100.0f, 80.0f, 1.0f},
    {4, 100.0f, 0.0f, 100.0f, 80.0f, 1.0f},
    {5, 200.0f, 0.0f, 100.0f, 80.0f, 1.0f},
    {6, 200.0f, 15.0f, 40.0f, 20.0f, 2.5f},
    {7, 300.0f, 0.0f, 100.0f, 80.0f, 1.0f},
    {8, 300.0f, 15.0f, 40.0f, 20.0f, 2.5f},
    {9, 400.0f, 0.0f, 100.0f, 80.0f, 1.0f},
    {10, 370.0f, 0.0f, 40.0f, 20.0f, 4.0f},
    {11, 500.0f, 0.0f, 100.0f, 80.0f, 1.0f},
    {12, 470.0f, 0.0f, 40.0f, 20.0f, 4.0f},
};
inline constexpr SceneDesc FitModesScene = {"FitModes", ParitySuite::Layout, 600.0f, 80.0f, 1.0f, 1.0f, 1, FitModesNodes, {}, FitModesLayout, {}, {}};

inline constexpr NodeDesc FitUserDirectionNodes[] = {
    {.id = "row", .type = NodeType::HStack, .parent = NoIndex, .visibility = ParityVisibility::Visible, .stack = {.flow = ParityFlow::Inherit}},
    {.id = "user", .type = NodeType::Fit, .parent = 0, .visibility = ParityVisibility::Visible, .fit = {.stretch = ParityStretch::UserSpecified, .direction = ParityStretchDirection::Both, .userScale = 1.5f, .hAlign = ParityAlign::Center, .vAlign = ParityAlign::Center, .ignoreInheritedScale = false}, .slot = {.rule = SlotRule::Fill, .weight = 1.0f, .shrink = 1.0f, .minSize = 0.0f, .maxSize = 0.0f, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
    {.id = "userChild", .type = NodeType::Probe, .parent = 1, .visibility = ParityVisibility::Visible, .probe = {.size = {40.0f, 20.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}},
    {.id = "userClip", .type = NodeType::Fit, .parent = 0, .visibility = ParityVisibility::Visible, .fit = {.stretch = ParityStretch::UserSpecifiedWithClipping, .direction = ParityStretchDirection::Both, .userScale = 0.5f, .hAlign = ParityAlign::Center, .vAlign = ParityAlign::Center, .ignoreInheritedScale = false}, .slot = {.rule = SlotRule::Fill, .weight = 1.0f, .shrink = 1.0f, .minSize = 0.0f, .maxSize = 0.0f, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
    {.id = "userClipChild", .type = NodeType::Probe, .parent = 3, .visibility = ParityVisibility::Visible, .probe = {.size = {40.0f, 20.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}},
    {.id = "down", .type = NodeType::Fit, .parent = 0, .visibility = ParityVisibility::Visible, .fit = {.stretch = ParityStretch::ScaleToFit, .direction = ParityStretchDirection::DownOnly, .userScale = 1.0f, .hAlign = ParityAlign::Center, .vAlign = ParityAlign::Center, .ignoreInheritedScale = false}, .slot = {.rule = SlotRule::Fill, .weight = 1.0f, .shrink = 1.0f, .minSize = 0.0f, .maxSize = 0.0f, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
    {.id = "downChild", .type = NodeType::Probe, .parent = 5, .visibility = ParityVisibility::Visible, .probe = {.size = {40.0f, 20.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}},
    {.id = "up", .type = NodeType::Fit, .parent = 0, .visibility = ParityVisibility::Visible, .fit = {.stretch = ParityStretch::ScaleToFit, .direction = ParityStretchDirection::UpOnly, .userScale = 1.0f, .hAlign = ParityAlign::Center, .vAlign = ParityAlign::Center, .ignoreInheritedScale = false}, .slot = {.rule = SlotRule::Fill, .weight = 1.0f, .shrink = 1.0f, .minSize = 0.0f, .maxSize = 0.0f, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
    {.id = "upChild", .type = NodeType::Probe, .parent = 7, .visibility = ParityVisibility::Visible, .probe = {.size = {150.0f, 100.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}},
};
inline constexpr LayoutLine FitUserDirectionLayout[] = {
    {0, 0.0f, 0.0f, 400.0f, 80.0f, 1.0f},
    {1, 0.0f, 0.0f, 100.0f, 80.0f, 1.0f},
    {2, 20.0f, 25.0f, 40.0f, 20.0f, 1.5f},
    {3, 100.0f, 0.0f, 100.0f, 80.0f, 1.0f},
    {4, 140.0f, 35.0f, 40.0f, 20.0f, 0.5f},
    {5, 200.0f, 0.0f, 100.0f, 80.0f, 1.0f},
    {6, 230.0f, 30.0f, 40.0f, 20.0f, 1.0f},
    {7, 300.0f, 0.0f, 100.0f, 80.0f, 1.0f},
    {8, 275.0f, -10.0f, 150.0f, 100.0f, 1.0f},
};
inline constexpr SceneDesc FitUserDirectionScene = {"FitUserDirection", ParitySuite::Layout, 400.0f, 80.0f, 1.0f, 1.0f, 1, FitUserDirectionNodes, {}, FitUserDirectionLayout, {}, {}};

inline constexpr NodeDesc FitUserIgnoresDirectionNodes[] = {
    {.id = "row", .type = NodeType::HStack, .parent = NoIndex, .visibility = ParityVisibility::Visible, .stack = {.flow = ParityFlow::Inherit}},
    {.id = "userDown", .type = NodeType::Fit, .parent = 0, .visibility = ParityVisibility::Visible, .fit = {.stretch = ParityStretch::UserSpecified, .direction = ParityStretchDirection::DownOnly, .userScale = 1.5f, .hAlign = ParityAlign::Center, .vAlign = ParityAlign::Center, .ignoreInheritedScale = false}, .slot = {.rule = SlotRule::Fill, .weight = 1.0f, .shrink = 1.0f, .minSize = 0.0f, .maxSize = 0.0f, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
    {.id = "userDownChild", .type = NodeType::Probe, .parent = 1, .visibility = ParityVisibility::Visible, .probe = {.size = {40.0f, 20.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}},
    {.id = "userUp", .type = NodeType::Fit, .parent = 0, .visibility = ParityVisibility::Visible, .fit = {.stretch = ParityStretch::UserSpecified, .direction = ParityStretchDirection::UpOnly, .userScale = 0.5f, .hAlign = ParityAlign::Center, .vAlign = ParityAlign::Center, .ignoreInheritedScale = false}, .slot = {.rule = SlotRule::Fill, .weight = 1.0f, .shrink = 1.0f, .minSize = 0.0f, .maxSize = 0.0f, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
    {.id = "userUpChild", .type = NodeType::Probe, .parent = 3, .visibility = ParityVisibility::Visible, .probe = {.size = {40.0f, 20.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}},
    {.id = "downPass", .type = NodeType::Fit, .parent = 0, .visibility = ParityVisibility::Visible, .fit = {.stretch = ParityStretch::ScaleToFit, .direction = ParityStretchDirection::DownOnly, .userScale = 1.0f, .hAlign = ParityAlign::Center, .vAlign = ParityAlign::Center, .ignoreInheritedScale = false}, .slot = {.rule = SlotRule::Fill, .weight = 1.0f, .shrink = 1.0f, .minSize = 0.0f, .maxSize = 0.0f, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
    {.id = "downPassChild", .type = NodeType::Probe, .parent = 5, .visibility = ParityVisibility::Visible, .probe = {.size = {150.0f, 100.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}},
    {.id = "upPass", .type = NodeType::Fit, .parent = 0, .visibility = ParityVisibility::Visible, .fit = {.stretch = ParityStretch::ScaleToFit, .direction = ParityStretchDirection::UpOnly, .userScale = 1.0f, .hAlign = ParityAlign::Center, .vAlign = ParityAlign::Center, .ignoreInheritedScale = false}, .slot = {.rule = SlotRule::Fill, .weight = 1.0f, .shrink = 1.0f, .minSize = 0.0f, .maxSize = 0.0f, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
    {.id = "upPassChild", .type = NodeType::Probe, .parent = 7, .visibility = ParityVisibility::Visible, .probe = {.size = {40.0f, 20.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}},
};
inline constexpr LayoutLine FitUserIgnoresDirectionLayout[] = {
    {0, 0.0f, 0.0f, 400.0f, 80.0f, 1.0f},
    {1, 0.0f, 0.0f, 100.0f, 80.0f, 1.0f},
    {2, 20.0f, 25.0f, 40.0f, 20.0f, 1.5f},
    {3, 100.0f, 0.0f, 100.0f, 80.0f, 1.0f},
    {4, 140.0f, 35.0f, 40.0f, 20.0f, 0.5f},
    {5, 200.0f, 0.0f, 100.0f, 80.0f, 1.0f},
    {6, 200.0f, 6.666664f, 150.0f, 100.0f, 0.6666667f},
    {7, 300.0f, 0.0f, 100.0f, 80.0f, 1.0f},
    {8, 300.0f, 15.0f, 40.0f, 20.0f, 2.5f},
};
inline constexpr SceneDesc FitUserIgnoresDirectionScene = {"FitUserIgnoresDirection", ParitySuite::Layout, 400.0f, 80.0f, 1.0f, 1.0f, 1, FitUserIgnoresDirectionNodes, {}, FitUserIgnoresDirectionLayout, {}, {}};

inline constexpr NodeDesc FitDirectionModesNodes[] = {
    {.id = "row", .type = NodeType::HStack, .parent = NoIndex, .visibility = ParityVisibility::Visible, .stack = {.flow = ParityFlow::Inherit}},
    {.id = "fitXDown", .type = NodeType::Fit, .parent = 0, .visibility = ParityVisibility::Visible, .fit = {.stretch = ParityStretch::ScaleToFitX, .direction = ParityStretchDirection::DownOnly, .userScale = 1.0f, .hAlign = ParityAlign::Center, .vAlign = ParityAlign::Center, .ignoreInheritedScale = false}, .slot = {.rule = SlotRule::Fill, .weight = 1.0f, .shrink = 1.0f, .minSize = 0.0f, .maxSize = 0.0f, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
    {.id = "fitXDownChild", .type = NodeType::Probe, .parent = 1, .visibility = ParityVisibility::Visible, .probe = {.size = {40.0f, 20.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}},
    {.id = "fitYUp", .type = NodeType::Fit, .parent = 0, .visibility = ParityVisibility::Visible, .fit = {.stretch = ParityStretch::ScaleToFitY, .direction = ParityStretchDirection::UpOnly, .userScale = 1.0f, .hAlign = ParityAlign::Center, .vAlign = ParityAlign::Center, .ignoreInheritedScale = false}, .slot = {.rule = SlotRule::Fill, .weight = 1.0f, .shrink = 1.0f, .minSize = 0.0f, .maxSize = 0.0f, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
    {.id = "fitYUpChild", .type = NodeType::Probe, .parent = 3, .visibility = ParityVisibility::Visible, .probe = {.size = {40.0f, 100.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}},
    {.id = "coverDown", .type = NodeType::Fit, .parent = 0, .visibility = ParityVisibility::Visible, .fit = {.stretch = ParityStretch::ScaleToFill, .direction = ParityStretchDirection::DownOnly, .userScale = 1.0f, .hAlign = ParityAlign::Center, .vAlign = ParityAlign::Center, .ignoreInheritedScale = false}, .slot = {.rule = SlotRule::Fill, .weight = 1.0f, .shrink = 1.0f, .minSize = 0.0f, .maxSize = 0.0f, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
    {.id = "coverDownChild", .type = NodeType::Probe, .parent = 5, .visibility = ParityVisibility::Visible, .probe = {.size = {300.0f, 200.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}},
    {.id = "coverUp", .type = NodeType::Fit, .parent = 0, .visibility = ParityVisibility::Visible, .fit = {.stretch = ParityStretch::ScaleToFill, .direction = ParityStretchDirection::UpOnly, .userScale = 1.0f, .hAlign = ParityAlign::Center, .vAlign = ParityAlign::Center, .ignoreInheritedScale = false}, .slot = {.rule = SlotRule::Fill, .weight = 1.0f, .shrink = 1.0f, .minSize = 0.0f, .maxSize = 0.0f, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
    {.id = "coverUpChild", .type = NodeType::Probe, .parent = 7, .visibility = ParityVisibility::Visible, .probe = {.size = {40.0f, 20.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}},
};
inline constexpr LayoutLine FitDirectionModesLayout[] = {
    {0, 0.0f, 0.0f, 400.0f, 80.0f, 1.0f},
    {1, 0.0f, 0.0f, 100.0f, 80.0f, 1.0f},
    {2, 30.0f, 30.0f, 40.0f, 20.0f, 1.0f},
    {3, 100.0f, 0.0f, 100.0f, 80.0f, 1.0f},
    {4, 130.0f, -10.0f, 40.0f, 100.0f, 1.0f},
    {5, 200.0f, 0.0f, 100.0f, 80.0f, 1.0f},
    {6, 190.0f, 0.0f, 300.0f, 200.0f, 0.4f},
    {7, 300.0f, 0.0f, 100.0f, 80.0f, 1.0f},
    {8, 270.0f, 0.0f, 40.0f, 20.0f, 4.0f},
};
inline constexpr SceneDesc FitDirectionModesScene = {"FitDirectionModes", ParitySuite::Layout, 400.0f, 80.0f, 1.0f, 1.0f, 1, FitDirectionModesNodes, {}, FitDirectionModesLayout, {}, {}};

inline constexpr NodeDesc FitAlignNodes[] = {
    {.id = "row", .type = NodeType::HStack, .parent = NoIndex, .visibility = ParityVisibility::Visible, .stack = {.flow = ParityFlow::Inherit}},
    {.id = "start", .type = NodeType::Fit, .parent = 0, .visibility = ParityVisibility::Visible, .fit = {.stretch = ParityStretch::ScaleToFit, .direction = ParityStretchDirection::Both, .userScale = 1.0f, .hAlign = ParityAlign::Start, .vAlign = ParityAlign::Start, .ignoreInheritedScale = false}, .slot = {.rule = SlotRule::Fill, .weight = 1.0f, .shrink = 1.0f, .minSize = 0.0f, .maxSize = 0.0f, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
    {.id = "startChild", .type = NodeType::Probe, .parent = 1, .visibility = ParityVisibility::Visible, .probe = {.size = {40.0f, 20.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}},
    {.id = "end", .type = NodeType::Fit, .parent = 0, .visibility = ParityVisibility::Visible, .fit = {.stretch = ParityStretch::ScaleToFitY, .direction = ParityStretchDirection::Both, .userScale = 1.0f, .hAlign = ParityAlign::End, .vAlign = ParityAlign::End, .ignoreInheritedScale = false}, .slot = {.rule = SlotRule::Fill, .weight = 1.0f, .shrink = 1.0f, .minSize = 0.0f, .maxSize = 0.0f, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
    {.id = "endChild", .type = NodeType::Probe, .parent = 3, .visibility = ParityVisibility::Visible, .probe = {.size = {20.0f, 20.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}},
    {.id = "fillX", .type = NodeType::Fit, .parent = 0, .visibility = ParityVisibility::Visible, .fit = {.stretch = ParityStretch::ScaleToFit, .direction = ParityStretchDirection::Both, .userScale = 1.0f, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Center, .ignoreInheritedScale = false}, .slot = {.rule = SlotRule::Fill, .weight = 1.0f, .shrink = 1.0f, .minSize = 0.0f, .maxSize = 0.0f, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
    {.id = "fillXChild", .type = NodeType::Probe, .parent = 5, .visibility = ParityVisibility::Visible, .probe = {.size = {20.0f, 20.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}},
    {.id = "fillY", .type = NodeType::Fit, .parent = 0, .visibility = ParityVisibility::Visible, .fit = {.stretch = ParityStretch::UserSpecified, .direction = ParityStretchDirection::Both, .userScale = 2.0f, .hAlign = ParityAlign::Center, .vAlign = ParityAlign::Fill, .ignoreInheritedScale = false}, .slot = {.rule = SlotRule::Fill, .weight = 1.0f, .shrink = 1.0f, .minSize = 0.0f, .maxSize = 0.0f, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
    {.id = "fillYChild", .type = NodeType::Probe, .parent = 7, .visibility = ParityVisibility::Visible, .probe = {.size = {20.0f, 20.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}},
};
inline constexpr LayoutLine FitAlignLayout[] = {
    {0, 0.0f, 0.0f, 400.0f, 80.0f, 1.0f},
    {1, 0.0f, 0.0f, 100.0f, 80.0f, 1.0f},
    {2, 0.0f, 0.0f, 40.0f, 20.0f, 2.5f},
    {3, 100.0f, 0.0f, 100.0f, 80.0f, 1.0f},
    {4, 120.0f, 0.0f, 20.0f, 20.0f, 4.0f},
    {5, 200.0f, 0.0f, 100.0f, 80.0f, 1.0f},
    {6, 200.0f, 0.0f, 25.0f, 20.0f, 4.0f},
    {7, 300.0f, 0.0f, 100.0f, 80.0f, 1.0f},
    {8, 330.0f, 0.0f, 20.0f, 40.0f, 2.0f},
};
inline constexpr SceneDesc FitAlignScene = {"FitAlign", ParitySuite::Layout, 400.0f, 80.0f, 1.0f, 1.0f, 1, FitAlignNodes, {}, FitAlignLayout, {}, {}};

inline constexpr NodeDesc FitDesiredNodes[] = {
    {.id = "stack", .type = NodeType::VStack, .parent = NoIndex, .visibility = ParityVisibility::Visible, .stack = {.flow = ParityFlow::Inherit}},
    {.id = "plain", .type = NodeType::Fit, .parent = 0, .visibility = ParityVisibility::Visible, .fit = {.stretch = ParityStretch::None, .direction = ParityStretchDirection::Both, .userScale = 1.0f, .hAlign = ParityAlign::Start, .vAlign = ParityAlign::Center, .ignoreInheritedScale = false}, .slot = {.rule = SlotRule::Auto, .weight = 1.0f, .shrink = 1.0f, .minSize = 0.0f, .maxSize = 0.0f, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Start, .vAlign = ParityAlign::Fill}},
    {.id = "plainChild", .type = NodeType::Probe, .parent = 1, .visibility = ParityVisibility::Visible, .probe = {.size = {40.0f, 20.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}},
    {.id = "user", .type = NodeType::Fit, .parent = 0, .visibility = ParityVisibility::Visible, .fit = {.stretch = ParityStretch::UserSpecified, .direction = ParityStretchDirection::Both, .userScale = 2.0f, .hAlign = ParityAlign::Center, .vAlign = ParityAlign::Center, .ignoreInheritedScale = false}, .slot = {.rule = SlotRule::Auto, .weight = 1.0f, .shrink = 1.0f, .minSize = 0.0f, .maxSize = 0.0f, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Start, .vAlign = ParityAlign::Fill}},
    {.id = "userChild", .type = NodeType::Probe, .parent = 3, .visibility = ParityVisibility::Visible, .probe = {.size = {40.0f, 20.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}},
    {.id = "fitX", .type = NodeType::Fit, .parent = 0, .visibility = ParityVisibility::Visible, .fit = {.stretch = ParityStretch::ScaleToFitX, .direction = ParityStretchDirection::Both, .userScale = 1.0f, .hAlign = ParityAlign::Center, .vAlign = ParityAlign::Center, .ignoreInheritedScale = false}, .slot = {.rule = SlotRule::Auto, .weight = 1.0f, .shrink = 1.0f, .minSize = 0.0f, .maxSize = 0.0f, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
    {.id = "fitXChild", .type = NodeType::Probe, .parent = 5, .visibility = ParityVisibility::Visible, .probe = {.size = {40.0f, 20.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}},
    {.id = "after", .type = NodeType::Probe, .parent = 0, .visibility = ParityVisibility::Visible, .probe = {.size = {10.0f, 10.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.rule = SlotRule::Auto, .weight = 1.0f, .shrink = 1.0f, .minSize = 0.0f, .maxSize = 0.0f, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
};
inline constexpr LayoutLine FitDesiredLayout[] = {
    {0, 0.0f, 0.0f, 200.0f, 240.0f, 1.0f},
    {1, 0.0f, 0.0f, 40.0f, 20.0f, 1.0f},
    {2, 0.0f, 0.0f, 40.0f, 20.0f, 1.0f},
    {3, 0.0f, 20.0f, 80.0f, 40.0f, 1.0f},
    {4, 0.0f, 20.0f, 40.0f, 20.0f, 2.0f},
    {5, 0.0f, 60.0f, 200.0f, 100.0f, 1.0f},
    {6, 0.0f, 60.0f, 40.0f, 20.0f, 5.0f},
    {7, 0.0f, 160.0f, 200.0f, 10.0f, 1.0f},
};
inline constexpr SceneDesc FitDesiredScene = {"FitDesired", ParitySuite::Layout, 200.0f, 240.0f, 1.0f, 1.0f, 1, FitDesiredNodes, {}, FitDesiredLayout, {}, {}};

inline constexpr NodeDesc FitIgnoreInheritedScaleNodes[] = {
    {.id = "fit", .type = NodeType::Fit, .parent = NoIndex, .visibility = ParityVisibility::Visible, .fit = {.stretch = ParityStretch::UserSpecified, .direction = ParityStretchDirection::Both, .userScale = 2.0f, .hAlign = ParityAlign::Center, .vAlign = ParityAlign::Center, .ignoreInheritedScale = true}},
    {.id = "child", .type = NodeType::Probe, .parent = 0, .visibility = ParityVisibility::Visible, .probe = {.size = {20.0f, 10.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}},
};
inline constexpr LayoutLine FitIgnoreInheritedScaleLayout[] = {
    {0, 0.0f, 0.0f, 100.0f, 60.0f, 2.0f},
    {1, 80.0f, 50.0f, 20.0f, 10.0f, 2.0f},
};
inline constexpr SceneDesc FitIgnoreInheritedScaleScene = {"FitIgnoreInheritedScale", ParitySuite::Layout, 100.0f, 60.0f, 2.0f, 1.0f, 1, FitIgnoreInheritedScaleNodes, {}, FitIgnoreInheritedScaleLayout, {}, {}};

inline constexpr NodeDesc FitIgnoreInheritedModesNodes[] = {
    {.id = "stack", .type = NodeType::VStack, .parent = NoIndex, .visibility = ParityVisibility::Visible, .stack = {.flow = ParityFlow::Inherit}},
    {.id = "plain", .type = NodeType::Fit, .parent = 0, .visibility = ParityVisibility::Visible, .fit = {.stretch = ParityStretch::None, .direction = ParityStretchDirection::Both, .userScale = 1.0f, .hAlign = ParityAlign::Center, .vAlign = ParityAlign::Center, .ignoreInheritedScale = true}, .slot = {.rule = SlotRule::Auto, .weight = 1.0f, .shrink = 1.0f, .minSize = 0.0f, .maxSize = 0.0f, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Start, .vAlign = ParityAlign::Fill}},
    {.id = "plainChild", .type = NodeType::Probe, .parent = 1, .visibility = ParityVisibility::Visible, .probe = {.size = {40.0f, 20.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}},
    {.id = "zero", .type = NodeType::Fit, .parent = 0, .visibility = ParityVisibility::Visible, .fit = {.stretch = ParityStretch::ScaleToFit, .direction = ParityStretchDirection::Both, .userScale = 1.0f, .hAlign = ParityAlign::Center, .vAlign = ParityAlign::Center, .ignoreInheritedScale = true}, .slot = {.rule = SlotRule::Auto, .weight = 1.0f, .shrink = 1.0f, .minSize = 0.0f, .maxSize = 0.0f, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Start, .vAlign = ParityAlign::Fill}},
    {.id = "zeroChild", .type = NodeType::Probe, .parent = 3, .visibility = ParityVisibility::Visible, .probe = {.size = {0.0f, 20.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}},
    {.id = "fill", .type = NodeType::Fit, .parent = 0, .visibility = ParityVisibility::Visible, .fit = {.stretch = ParityStretch::Fill, .direction = ParityStretchDirection::Both, .userScale = 1.0f, .hAlign = ParityAlign::Center, .vAlign = ParityAlign::Center, .ignoreInheritedScale = true}, .slot = {.rule = SlotRule::Fill, .weight = 1.0f, .shrink = 1.0f, .minSize = 0.0f, .maxSize = 0.0f, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
    {.id = "fillChild", .type = NodeType::Probe, .parent = 5, .visibility = ParityVisibility::Visible, .probe = {.size = {40.0f, 20.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}},
};
inline constexpr LayoutLine FitIgnoreInheritedModesLayout[] = {
    {0, 0.0f, 0.0f, 100.0f, 120.0f, 2.0f},
    {1, 0.0f, 0.0f, 20.0f, 10.0f, 2.0f},
    {2, 0.0f, 0.0f, 40.0f, 20.0f, 1.0f},
    {3, 0.0f, 20.0f, 0.0f, 20.0f, 2.0f},
    {4, 0.0f, 30.0f, 0.0f, 20.0f, 1.0f},
    {5, 0.0f, 60.0f, 100.0f, 90.0f, 2.0f},
    {6, 0.0f, 60.0f, 100.0f, 90.0f, 1.0f},
};
inline constexpr SceneDesc FitIgnoreInheritedModesScene = {"FitIgnoreInheritedModes", ParitySuite::Layout, 100.0f, 120.0f, 2.0f, 1.0f, 1, FitIgnoreInheritedModesNodes, {}, FitIgnoreInheritedModesLayout, {}, {}};

inline constexpr NodeDesc ScaleLayerNodes[] = {
    {.id = "row", .type = NodeType::HStack, .parent = NoIndex, .visibility = ParityVisibility::Visible, .stack = {.flow = ParityFlow::Inherit}},
    {.id = "double", .type = NodeType::Scale, .parent = 0, .visibility = ParityVisibility::Visible, .scale = {.scale = 2.0f}, .slot = {.rule = SlotRule::Auto, .weight = 1.0f, .shrink = 1.0f, .minSize = 0.0f, .maxSize = 0.0f, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Start}},
    {.id = "doubleChild", .type = NodeType::Probe, .parent = 1, .visibility = ParityVisibility::Visible, .probe = {.size = {30.0f, 20.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}},
    {.id = "half", .type = NodeType::Scale, .parent = 0, .visibility = ParityVisibility::Visible, .scale = {.scale = 0.5f}, .slot = {.rule = SlotRule::Fill, .weight = 1.0f, .shrink = 1.0f, .minSize = 0.0f, .maxSize = 0.0f, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
    {.id = "halfChild", .type = NodeType::Probe, .parent = 3, .visibility = ParityVisibility::Visible, .probe = {.size = {30.0f, 20.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}},
    {.id = "after", .type = NodeType::Probe, .parent = 0, .visibility = ParityVisibility::Visible, .probe = {.size = {10.0f, 10.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.rule = SlotRule::Auto, .weight = 1.0f, .shrink = 1.0f, .minSize = 0.0f, .maxSize = 0.0f, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
};
inline constexpr LayoutLine ScaleLayerLayout[] = {
    {0, 0.0f, 0.0f, 300.0f, 100.0f, 1.0f},
    {1, 0.0f, 0.0f, 60.0f, 40.0f, 1.0f},
    {2, 0.0f, 0.0f, 30.0f, 20.0f, 2.0f},
    {3, 60.0f, 0.0f, 230.0f, 100.0f, 1.0f},
    {4, 60.0f, 0.0f, 460.0f, 200.0f, 0.5f},
    {5, 290.0f, 0.0f, 10.0f, 100.0f, 1.0f},
};
inline constexpr SceneDesc ScaleLayerScene = {"ScaleLayer", ParitySuite::Layout, 300.0f, 100.0f, 1.0f, 1.0f, 1, ScaleLayerNodes, {}, ScaleLayerLayout, {}, {}};

inline constexpr NodeDesc PointerDownUpNodes[] = {
    {.id = "root", .type = NodeType::Probe, .parent = NoIndex, .visibility = ParityVisibility::Visible, .probe = {.size = {0.0f, 0.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}},
    {.id = "row", .type = NodeType::HStack, .parent = 0, .visibility = ParityVisibility::Visible, .stack = {.flow = ParityFlow::Inherit}},
    {.id = "a", .type = NodeType::Probe, .parent = 1, .visibility = ParityVisibility::Visible, .probe = {.size = {50.0f, 50.0f}, .focusable = false, .handles = EventBit(ParityEvent::PointerDown) | EventBit(ParityEvent::PointerUp), .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.rule = SlotRule::Auto, .weight = 1.0f, .shrink = 1.0f, .minSize = 0.0f, .maxSize = 0.0f, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
    {.id = "b", .type = NodeType::Probe, .parent = 1, .visibility = ParityVisibility::Visible, .probe = {.size = {50.0f, 50.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.rule = SlotRule::Auto, .weight = 1.0f, .shrink = 1.0f, .minSize = 0.0f, .maxSize = 0.0f, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
};
inline constexpr StepDesc PointerDownUpSteps[] = {
    {"moveB", StepKind::Move, 75.0f, 25.0f, ParityButton::Left, "", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"downB", StepKind::Down, 75.0f, 25.0f, ParityButton::Left, "", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"upB", StepKind::Up, 75.0f, 25.0f, ParityButton::Left, "", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"moveA", StepKind::Move, 25.0f, 25.0f, ParityButton::Left, "", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"downA", StepKind::Down, 25.0f, 25.0f, ParityButton::Left, "", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"upA", StepKind::Up, 25.0f, 25.0f, ParityButton::Left, "", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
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
    {0, Span<const UserLine>(PointerDownUpUsers + 0, 1), NoIndex},
    {1, Span<const UserLine>(PointerDownUpUsers + 1, 1), NoIndex},
    {2, Span<const UserLine>(PointerDownUpUsers + 2, 1), NoIndex},
    {3, Span<const UserLine>(PointerDownUpUsers + 3, 1), NoIndex},
    {4, Span<const UserLine>(PointerDownUpUsers + 4, 1), NoIndex},
    {5, Span<const UserLine>(PointerDownUpUsers + 5, 1), NoIndex},
};
inline constexpr SceneDesc PointerDownUpScene = {"PointerDownUp", ParitySuite::Routing, 200.0f, 100.0f, 1.0f, 1.0f, 1, PointerDownUpNodes, PointerDownUpSteps, PointerDownUpLayout, PointerDownUpRecords, PointerDownUpStates};

inline constexpr NodeDesc TunnelBubbleNodes[] = {
    {.id = "outer", .type = NodeType::Probe, .parent = NoIndex, .visibility = ParityVisibility::Visible, .probe = {.size = {0.0f, 0.0f}, .focusable = false, .handles = EventBit(ParityEvent::PointerUp) | EventBit(ParityEvent::KeyUp), .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}},
    {.id = "middle", .type = NodeType::Probe, .parent = 0, .visibility = ParityVisibility::Visible, .probe = {.size = {0.0f, 0.0f}, .focusable = false, .handles = EventBit(ParityEvent::PointerDown), .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}},
    {.id = "inner", .type = NodeType::Probe, .parent = 1, .visibility = ParityVisibility::Visible, .probe = {.size = {40.0f, 40.0f}, .focusable = true, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}},
};
inline constexpr StepDesc TunnelBubbleSteps[] = {
    {"move", StepKind::Move, 20.0f, 20.0f, ParityButton::Left, "", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"down", StepKind::Down, 20.0f, 20.0f, ParityButton::Left, "", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"up", StepKind::Up, 20.0f, 20.0f, ParityButton::Left, "", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"focus", StepKind::Focus, 0.0f, 0.0f, ParityButton::Left, "", 2, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"keyDown", StepKind::KeyDown, 0.0f, 0.0f, ParityButton::Left, "A", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"keyUp", StepKind::KeyUp, 0.0f, 0.0f, ParityButton::Left, "A", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
};
inline constexpr LayoutLine TunnelBubbleLayout[] = {
    {0, 0.0f, 0.0f, 100.0f, 100.0f, 1.0f},
    {1, 0.0f, 0.0f, 100.0f, 100.0f, 1.0f},
    {2, 0.0f, 0.0f, 100.0f, 100.0f, 1.0f},
};
inline constexpr RecordLine TunnelBubbleRecords[] = {
    {0, 2, ParityEvent::PointerEnter, ParityPhase::Direct, ParityResult::None},
    {0, 1, ParityEvent::PointerEnter, ParityPhase::Direct, ParityResult::None},
    {0, 0, ParityEvent::PointerEnter, ParityPhase::Direct, ParityResult::None},
    {0, 2, ParityEvent::PointerMove, ParityPhase::Bubble, ParityResult::Unhandled},
    {0, 1, ParityEvent::PointerMove, ParityPhase::Bubble, ParityResult::Unhandled},
    {0, 0, ParityEvent::PointerMove, ParityPhase::Bubble, ParityResult::Unhandled},
    {1, 0, ParityEvent::PointerDown, ParityPhase::Preview, ParityResult::Unhandled},
    {1, 1, ParityEvent::PointerDown, ParityPhase::Preview, ParityResult::Unhandled},
    {1, 2, ParityEvent::PointerDown, ParityPhase::Preview, ParityResult::Unhandled},
    {1, 2, ParityEvent::PointerDown, ParityPhase::Bubble, ParityResult::Unhandled},
    {1, 1, ParityEvent::PointerDown, ParityPhase::Bubble, ParityResult::Handled},
    {1, 2, ParityEvent::FocusReceived, ParityPhase::Direct, ParityResult::None},
    {2, 2, ParityEvent::PointerUp, ParityPhase::Bubble, ParityResult::Unhandled},
    {2, 1, ParityEvent::PointerUp, ParityPhase::Bubble, ParityResult::Unhandled},
    {2, 0, ParityEvent::PointerUp, ParityPhase::Bubble, ParityResult::Handled},
    {4, 0, ParityEvent::KeyDown, ParityPhase::Preview, ParityResult::Unhandled},
    {4, 1, ParityEvent::KeyDown, ParityPhase::Preview, ParityResult::Unhandled},
    {4, 2, ParityEvent::KeyDown, ParityPhase::Preview, ParityResult::Unhandled},
    {4, 2, ParityEvent::KeyDown, ParityPhase::Bubble, ParityResult::Unhandled},
    {4, 1, ParityEvent::KeyDown, ParityPhase::Bubble, ParityResult::Unhandled},
    {4, 0, ParityEvent::KeyDown, ParityPhase::Bubble, ParityResult::Unhandled},
    {5, 2, ParityEvent::KeyUp, ParityPhase::Bubble, ParityResult::Unhandled},
    {5, 1, ParityEvent::KeyUp, ParityPhase::Bubble, ParityResult::Unhandled},
    {5, 0, ParityEvent::KeyUp, ParityPhase::Bubble, ParityResult::Handled},
};
inline constexpr UserLine TunnelBubbleUsers[] = {
    {0, NoIndex, NoIndex, ParityFocusCause::None},
    {0, NoIndex, 2, ParityFocusCause::Pointer},
    {0, NoIndex, 2, ParityFocusCause::Pointer},
    {0, NoIndex, 2, ParityFocusCause::Pointer},
    {0, NoIndex, 2, ParityFocusCause::Pointer},
    {0, NoIndex, 2, ParityFocusCause::Pointer},
};
inline constexpr StateLine TunnelBubbleStates[] = {
    {0, Span<const UserLine>(TunnelBubbleUsers + 0, 1), NoIndex},
    {1, Span<const UserLine>(TunnelBubbleUsers + 1, 1), NoIndex},
    {2, Span<const UserLine>(TunnelBubbleUsers + 2, 1), NoIndex},
    {3, Span<const UserLine>(TunnelBubbleUsers + 3, 1), NoIndex},
    {4, Span<const UserLine>(TunnelBubbleUsers + 4, 1), NoIndex},
    {5, Span<const UserLine>(TunnelBubbleUsers + 5, 1), NoIndex},
};
inline constexpr SceneDesc TunnelBubbleScene = {"TunnelBubble", ParitySuite::Routing, 100.0f, 100.0f, 1.0f, 1.0f, 1, TunnelBubbleNodes, TunnelBubbleSteps, TunnelBubbleLayout, TunnelBubbleRecords, TunnelBubbleStates};

inline constexpr NodeDesc PreviewStopsNodes[] = {
    {.id = "outer", .type = NodeType::Probe, .parent = NoIndex, .visibility = ParityVisibility::Visible, .probe = {.size = {0.0f, 0.0f}, .focusable = false, .handles = 0, .previewHandles = EventBit(ParityEvent::PointerDown) | EventBit(ParityEvent::KeyDown), .captures = 0, .releases = 0, .keyNavigation = true}},
    {.id = "middle", .type = NodeType::Probe, .parent = 0, .visibility = ParityVisibility::Visible, .probe = {.size = {0.0f, 0.0f}, .focusable = false, .handles = EventBit(ParityEvent::PointerDown) | EventBit(ParityEvent::PointerUp), .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}},
    {.id = "inner", .type = NodeType::Probe, .parent = 1, .visibility = ParityVisibility::Visible, .probe = {.size = {40.0f, 40.0f}, .focusable = true, .handles = EventBit(ParityEvent::KeyDown), .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}},
};
inline constexpr StepDesc PreviewStopsSteps[] = {
    {"move", StepKind::Move, 20.0f, 20.0f, ParityButton::Left, "", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"down", StepKind::Down, 20.0f, 20.0f, ParityButton::Left, "", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"up", StepKind::Up, 20.0f, 20.0f, ParityButton::Left, "", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"focus", StepKind::Focus, 0.0f, 0.0f, ParityButton::Left, "", 2, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"keyDown", StepKind::KeyDown, 0.0f, 0.0f, ParityButton::Left, "A", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"keyUp", StepKind::KeyUp, 0.0f, 0.0f, ParityButton::Left, "A", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
};
inline constexpr LayoutLine PreviewStopsLayout[] = {
    {0, 0.0f, 0.0f, 100.0f, 100.0f, 1.0f},
    {1, 0.0f, 0.0f, 100.0f, 100.0f, 1.0f},
    {2, 0.0f, 0.0f, 100.0f, 100.0f, 1.0f},
};
inline constexpr RecordLine PreviewStopsRecords[] = {
    {0, 2, ParityEvent::PointerEnter, ParityPhase::Direct, ParityResult::None},
    {0, 1, ParityEvent::PointerEnter, ParityPhase::Direct, ParityResult::None},
    {0, 0, ParityEvent::PointerEnter, ParityPhase::Direct, ParityResult::None},
    {0, 2, ParityEvent::PointerMove, ParityPhase::Bubble, ParityResult::Unhandled},
    {0, 1, ParityEvent::PointerMove, ParityPhase::Bubble, ParityResult::Unhandled},
    {0, 0, ParityEvent::PointerMove, ParityPhase::Bubble, ParityResult::Unhandled},
    {1, 0, ParityEvent::PointerDown, ParityPhase::Preview, ParityResult::Handled},
    {1, 2, ParityEvent::FocusReceived, ParityPhase::Direct, ParityResult::None},
    {2, 2, ParityEvent::PointerUp, ParityPhase::Bubble, ParityResult::Unhandled},
    {2, 1, ParityEvent::PointerUp, ParityPhase::Bubble, ParityResult::Handled},
    {4, 0, ParityEvent::KeyDown, ParityPhase::Preview, ParityResult::Handled},
    {5, 2, ParityEvent::KeyUp, ParityPhase::Bubble, ParityResult::Unhandled},
    {5, 1, ParityEvent::KeyUp, ParityPhase::Bubble, ParityResult::Unhandled},
    {5, 0, ParityEvent::KeyUp, ParityPhase::Bubble, ParityResult::Unhandled},
};
inline constexpr UserLine PreviewStopsUsers[] = {
    {0, NoIndex, NoIndex, ParityFocusCause::None},
    {0, NoIndex, 2, ParityFocusCause::Pointer},
    {0, NoIndex, 2, ParityFocusCause::Pointer},
    {0, NoIndex, 2, ParityFocusCause::Pointer},
    {0, NoIndex, 2, ParityFocusCause::Pointer},
    {0, NoIndex, 2, ParityFocusCause::Pointer},
};
inline constexpr StateLine PreviewStopsStates[] = {
    {0, Span<const UserLine>(PreviewStopsUsers + 0, 1), NoIndex},
    {1, Span<const UserLine>(PreviewStopsUsers + 1, 1), NoIndex},
    {2, Span<const UserLine>(PreviewStopsUsers + 2, 1), NoIndex},
    {3, Span<const UserLine>(PreviewStopsUsers + 3, 1), NoIndex},
    {4, Span<const UserLine>(PreviewStopsUsers + 4, 1), NoIndex},
    {5, Span<const UserLine>(PreviewStopsUsers + 5, 1), NoIndex},
};
inline constexpr SceneDesc PreviewStopsScene = {"PreviewStops", ParitySuite::Routing, 100.0f, 100.0f, 1.0f, 1.0f, 1, PreviewStopsNodes, PreviewStopsSteps, PreviewStopsLayout, PreviewStopsRecords, PreviewStopsStates};

inline constexpr NodeDesc CaptureOutsideNodes[] = {
    {.id = "root", .type = NodeType::Probe, .parent = NoIndex, .visibility = ParityVisibility::Visible, .probe = {.size = {0.0f, 0.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}},
    {.id = "row", .type = NodeType::HStack, .parent = 0, .visibility = ParityVisibility::Visible, .stack = {.flow = ParityFlow::Inherit}},
    {.id = "a", .type = NodeType::Probe, .parent = 1, .visibility = ParityVisibility::Visible, .probe = {.size = {50.0f, 50.0f}, .focusable = false, .handles = EventBit(ParityEvent::PointerDown) | EventBit(ParityEvent::PointerUp) | EventBit(ParityEvent::PointerMove), .previewHandles = 0, .captures = EventBit(ParityEvent::PointerDown), .releases = 0, .keyNavigation = true}, .slot = {.rule = SlotRule::Auto, .weight = 1.0f, .shrink = 1.0f, .minSize = 0.0f, .maxSize = 0.0f, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
    {.id = "b", .type = NodeType::Probe, .parent = 1, .visibility = ParityVisibility::Visible, .probe = {.size = {50.0f, 50.0f}, .focusable = false, .handles = EventBit(ParityEvent::PointerDown) | EventBit(ParityEvent::PointerUp) | EventBit(ParityEvent::PointerMove), .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.rule = SlotRule::Auto, .weight = 1.0f, .shrink = 1.0f, .minSize = 0.0f, .maxSize = 0.0f, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
};
inline constexpr StepDesc CaptureOutsideSteps[] = {
    {"moveA", StepKind::Move, 25.0f, 25.0f, ParityButton::Left, "", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"downA", StepKind::Down, 25.0f, 25.0f, ParityButton::Left, "", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"moveB", StepKind::Move, 75.0f, 25.0f, ParityButton::Left, "", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"moveOut", StepKind::Move, 150.0f, 80.0f, ParityButton::Left, "", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"moveBack", StepKind::Move, 75.0f, 25.0f, ParityButton::Left, "", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"upB", StepKind::Up, 75.0f, 25.0f, ParityButton::Left, "", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"moveAfter", StepKind::Move, 70.0f, 25.0f, ParityButton::Left, "", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
};
inline constexpr LayoutLine CaptureOutsideLayout[] = {
    {0, 0.0f, 0.0f, 200.0f, 100.0f, 1.0f},
    {1, 0.0f, 0.0f, 200.0f, 100.0f, 1.0f},
    {2, 0.0f, 0.0f, 50.0f, 100.0f, 1.0f},
    {3, 50.0f, 0.0f, 50.0f, 100.0f, 1.0f},
};
inline constexpr RecordLine CaptureOutsideRecords[] = {
    {0, 2, ParityEvent::PointerEnter, ParityPhase::Direct, ParityResult::None},
    {0, 0, ParityEvent::PointerEnter, ParityPhase::Direct, ParityResult::None},
    {0, 2, ParityEvent::PointerMove, ParityPhase::Bubble, ParityResult::Handled},
    {1, 0, ParityEvent::PointerDown, ParityPhase::Preview, ParityResult::Unhandled},
    {1, 2, ParityEvent::PointerDown, ParityPhase::Preview, ParityResult::Unhandled},
    {1, 2, ParityEvent::PointerDown, ParityPhase::Bubble, ParityResult::Handled},
    {2, 2, ParityEvent::PointerLeave, ParityPhase::Direct, ParityResult::None},
    {2, 2, ParityEvent::PointerMove, ParityPhase::Bubble, ParityResult::Handled},
    {3, 2, ParityEvent::PointerMove, ParityPhase::Bubble, ParityResult::Handled},
    {4, 2, ParityEvent::PointerMove, ParityPhase::Bubble, ParityResult::Handled},
    {5, 2, ParityEvent::PointerUp, ParityPhase::Bubble, ParityResult::Handled},
    {6, 2, ParityEvent::PointerMove, ParityPhase::Bubble, ParityResult::Handled},
};
inline constexpr UserLine CaptureOutsideUsers[] = {
    {0, NoIndex, NoIndex, ParityFocusCause::None},
    {0, 2, WindowIndex, ParityFocusCause::Pointer},
    {0, 2, WindowIndex, ParityFocusCause::Pointer},
    {0, 2, WindowIndex, ParityFocusCause::Pointer},
    {0, 2, WindowIndex, ParityFocusCause::Pointer},
    {0, 2, WindowIndex, ParityFocusCause::Pointer},
    {0, 2, WindowIndex, ParityFocusCause::Pointer},
};
inline constexpr StateLine CaptureOutsideStates[] = {
    {0, Span<const UserLine>(CaptureOutsideUsers + 0, 1), NoIndex},
    {1, Span<const UserLine>(CaptureOutsideUsers + 1, 1), NoIndex},
    {2, Span<const UserLine>(CaptureOutsideUsers + 2, 1), NoIndex},
    {3, Span<const UserLine>(CaptureOutsideUsers + 3, 1), NoIndex},
    {4, Span<const UserLine>(CaptureOutsideUsers + 4, 1), NoIndex},
    {5, Span<const UserLine>(CaptureOutsideUsers + 5, 1), NoIndex},
    {6, Span<const UserLine>(CaptureOutsideUsers + 6, 1), NoIndex},
};
inline constexpr SceneDesc CaptureOutsideScene = {"CaptureOutside", ParitySuite::Routing, 200.0f, 100.0f, 1.0f, 1.0f, 1, CaptureOutsideNodes, CaptureOutsideSteps, CaptureOutsideLayout, CaptureOutsideRecords, CaptureOutsideStates};

inline constexpr NodeDesc CaptureRepressNodes[] = {
    {.id = "root", .type = NodeType::Probe, .parent = NoIndex, .visibility = ParityVisibility::Visible, .probe = {.size = {0.0f, 0.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}},
    {.id = "row", .type = NodeType::HStack, .parent = 0, .visibility = ParityVisibility::Visible, .stack = {.flow = ParityFlow::Inherit}},
    {.id = "a", .type = NodeType::Probe, .parent = 1, .visibility = ParityVisibility::Visible, .probe = {.size = {50.0f, 50.0f}, .focusable = false, .handles = EventBit(ParityEvent::PointerDown) | EventBit(ParityEvent::PointerUp), .previewHandles = 0, .captures = EventBit(ParityEvent::PointerDown), .releases = 0, .keyNavigation = true}, .slot = {.rule = SlotRule::Auto, .weight = 1.0f, .shrink = 1.0f, .minSize = 0.0f, .maxSize = 0.0f, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
    {.id = "b", .type = NodeType::Probe, .parent = 1, .visibility = ParityVisibility::Visible, .probe = {.size = {50.0f, 50.0f}, .focusable = false, .handles = EventBit(ParityEvent::PointerDown) | EventBit(ParityEvent::PointerUp), .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.rule = SlotRule::Auto, .weight = 1.0f, .shrink = 1.0f, .minSize = 0.0f, .maxSize = 0.0f, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
};
inline constexpr StepDesc CaptureRepressSteps[] = {
    {"moveA", StepKind::Move, 25.0f, 25.0f, ParityButton::Left, "", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"downLeft", StepKind::Down, 25.0f, 25.0f, ParityButton::Left, "", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"moveB", StepKind::Move, 75.0f, 25.0f, ParityButton::Left, "", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"downRight", StepKind::Down, 75.0f, 25.0f, ParityButton::Right, "", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"upRight", StepKind::Up, 75.0f, 25.0f, ParityButton::Right, "", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"upLeft", StepKind::Up, 75.0f, 25.0f, ParityButton::Left, "", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
};
inline constexpr LayoutLine CaptureRepressLayout[] = {
    {0, 0.0f, 0.0f, 200.0f, 100.0f, 1.0f},
    {1, 0.0f, 0.0f, 200.0f, 100.0f, 1.0f},
    {2, 0.0f, 0.0f, 50.0f, 100.0f, 1.0f},
    {3, 50.0f, 0.0f, 50.0f, 100.0f, 1.0f},
};
inline constexpr RecordLine CaptureRepressRecords[] = {
    {0, 2, ParityEvent::PointerEnter, ParityPhase::Direct, ParityResult::None},
    {0, 0, ParityEvent::PointerEnter, ParityPhase::Direct, ParityResult::None},
    {0, 2, ParityEvent::PointerMove, ParityPhase::Bubble, ParityResult::Unhandled},
    {0, 0, ParityEvent::PointerMove, ParityPhase::Bubble, ParityResult::Unhandled},
    {1, 0, ParityEvent::PointerDown, ParityPhase::Preview, ParityResult::Unhandled},
    {1, 2, ParityEvent::PointerDown, ParityPhase::Preview, ParityResult::Unhandled},
    {1, 2, ParityEvent::PointerDown, ParityPhase::Bubble, ParityResult::Handled},
    {2, 2, ParityEvent::PointerLeave, ParityPhase::Direct, ParityResult::None},
    {2, 2, ParityEvent::PointerMove, ParityPhase::Bubble, ParityResult::Unhandled},
    {3, 2, ParityEvent::PointerDown, ParityPhase::Preview, ParityResult::Unhandled},
    {3, 2, ParityEvent::PointerDown, ParityPhase::Bubble, ParityResult::Handled},
    {4, 2, ParityEvent::PointerUp, ParityPhase::Bubble, ParityResult::Handled},
    {5, 2, ParityEvent::PointerUp, ParityPhase::Bubble, ParityResult::Handled},
};
inline constexpr UserLine CaptureRepressUsers[] = {
    {0, NoIndex, NoIndex, ParityFocusCause::None},
    {0, 2, WindowIndex, ParityFocusCause::Pointer},
    {0, 2, WindowIndex, ParityFocusCause::Pointer},
    {0, 2, WindowIndex, ParityFocusCause::Pointer},
    {0, 2, WindowIndex, ParityFocusCause::Pointer},
    {0, 2, WindowIndex, ParityFocusCause::Pointer},
};
inline constexpr StateLine CaptureRepressStates[] = {
    {0, Span<const UserLine>(CaptureRepressUsers + 0, 1), NoIndex},
    {1, Span<const UserLine>(CaptureRepressUsers + 1, 1), NoIndex},
    {2, Span<const UserLine>(CaptureRepressUsers + 2, 1), NoIndex},
    {3, Span<const UserLine>(CaptureRepressUsers + 3, 1), NoIndex},
    {4, Span<const UserLine>(CaptureRepressUsers + 4, 1), NoIndex},
    {5, Span<const UserLine>(CaptureRepressUsers + 5, 1), NoIndex},
};
inline constexpr SceneDesc CaptureRepressScene = {"CaptureRepress", ParitySuite::Routing, 200.0f, 100.0f, 1.0f, 1.0f, 1, CaptureRepressNodes, CaptureRepressSteps, CaptureRepressLayout, CaptureRepressRecords, CaptureRepressStates};

inline constexpr NodeDesc CaptureChildNodes[] = {
    {.id = "root", .type = NodeType::Probe, .parent = NoIndex, .visibility = ParityVisibility::Visible, .probe = {.size = {0.0f, 0.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}},
    {.id = "row", .type = NodeType::HStack, .parent = 0, .visibility = ParityVisibility::Visible, .stack = {.flow = ParityFlow::Inherit}},
    {.id = "a", .type = NodeType::Probe, .parent = 1, .visibility = ParityVisibility::Visible, .probe = {.size = {50.0f, 50.0f}, .focusable = false, .handles = EventBit(ParityEvent::PointerDown) | EventBit(ParityEvent::PointerUp) | EventBit(ParityEvent::PointerMove), .previewHandles = 0, .captures = EventBit(ParityEvent::PointerDown), .releases = EventBit(ParityEvent::PointerUp), .keyNavigation = true}, .slot = {.rule = SlotRule::Auto, .weight = 1.0f, .shrink = 1.0f, .minSize = 0.0f, .maxSize = 0.0f, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
    {.id = "inner", .type = NodeType::Probe, .parent = 2, .visibility = ParityVisibility::Visible, .probe = {.size = {0.0f, 0.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}},
    {.id = "b", .type = NodeType::Probe, .parent = 1, .visibility = ParityVisibility::Visible, .probe = {.size = {50.0f, 50.0f}, .focusable = false, .handles = EventBit(ParityEvent::PointerMove), .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.rule = SlotRule::Auto, .weight = 1.0f, .shrink = 1.0f, .minSize = 0.0f, .maxSize = 0.0f, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
};
inline constexpr StepDesc CaptureChildSteps[] = {
    {"moveInner", StepKind::Move, 25.0f, 25.0f, ParityButton::Left, "", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"downInner", StepKind::Down, 25.0f, 25.0f, ParityButton::Left, "", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"moveWithin", StepKind::Move, 30.0f, 30.0f, ParityButton::Left, "", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"moveB", StepKind::Move, 75.0f, 25.0f, ParityButton::Left, "", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"moveBack", StepKind::Move, 25.0f, 25.0f, ParityButton::Left, "", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"upInner", StepKind::Up, 25.0f, 25.0f, ParityButton::Left, "", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"moveAfter", StepKind::Move, 20.0f, 20.0f, ParityButton::Left, "", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"moveAway", StepKind::Move, 75.0f, 25.0f, ParityButton::Left, "", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
};
inline constexpr LayoutLine CaptureChildLayout[] = {
    {0, 0.0f, 0.0f, 200.0f, 100.0f, 1.0f},
    {1, 0.0f, 0.0f, 200.0f, 100.0f, 1.0f},
    {2, 0.0f, 0.0f, 50.0f, 100.0f, 1.0f},
    {3, 0.0f, 0.0f, 50.0f, 100.0f, 1.0f},
    {4, 50.0f, 0.0f, 50.0f, 100.0f, 1.0f},
};
inline constexpr RecordLine CaptureChildRecords[] = {
    {0, 3, ParityEvent::PointerEnter, ParityPhase::Direct, ParityResult::None},
    {0, 2, ParityEvent::PointerEnter, ParityPhase::Direct, ParityResult::None},
    {0, 0, ParityEvent::PointerEnter, ParityPhase::Direct, ParityResult::None},
    {0, 3, ParityEvent::PointerMove, ParityPhase::Bubble, ParityResult::Unhandled},
    {0, 2, ParityEvent::PointerMove, ParityPhase::Bubble, ParityResult::Handled},
    {1, 0, ParityEvent::PointerDown, ParityPhase::Preview, ParityResult::Unhandled},
    {1, 2, ParityEvent::PointerDown, ParityPhase::Preview, ParityResult::Unhandled},
    {1, 3, ParityEvent::PointerDown, ParityPhase::Preview, ParityResult::Unhandled},
    {1, 3, ParityEvent::PointerDown, ParityPhase::Bubble, ParityResult::Unhandled},
    {1, 2, ParityEvent::PointerDown, ParityPhase::Bubble, ParityResult::Handled},
    {1, 3, ParityEvent::PointerLeave, ParityPhase::Direct, ParityResult::None},
    {2, 2, ParityEvent::PointerMove, ParityPhase::Bubble, ParityResult::Handled},
    {3, 2, ParityEvent::PointerLeave, ParityPhase::Direct, ParityResult::None},
    {3, 2, ParityEvent::PointerMove, ParityPhase::Bubble, ParityResult::Handled},
    {4, 2, ParityEvent::PointerEnter, ParityPhase::Direct, ParityResult::None},
    {4, 2, ParityEvent::PointerMove, ParityPhase::Bubble, ParityResult::Handled},
    {5, 2, ParityEvent::PointerUp, ParityPhase::Bubble, ParityResult::Handled},
    {6, 3, ParityEvent::PointerEnter, ParityPhase::Direct, ParityResult::None},
    {6, 3, ParityEvent::PointerMove, ParityPhase::Bubble, ParityResult::Unhandled},
    {6, 2, ParityEvent::PointerMove, ParityPhase::Bubble, ParityResult::Handled},
    {7, 3, ParityEvent::PointerLeave, ParityPhase::Direct, ParityResult::None},
    {7, 2, ParityEvent::PointerLeave, ParityPhase::Direct, ParityResult::None},
    {7, 4, ParityEvent::PointerEnter, ParityPhase::Direct, ParityResult::None},
    {7, 4, ParityEvent::PointerMove, ParityPhase::Bubble, ParityResult::Handled},
};
inline constexpr UserLine CaptureChildUsers[] = {
    {0, NoIndex, NoIndex, ParityFocusCause::None},
    {0, 2, WindowIndex, ParityFocusCause::Pointer},
    {0, 2, WindowIndex, ParityFocusCause::Pointer},
    {0, 2, WindowIndex, ParityFocusCause::Pointer},
    {0, 2, WindowIndex, ParityFocusCause::Pointer},
    {0, NoIndex, WindowIndex, ParityFocusCause::Pointer},
    {0, NoIndex, WindowIndex, ParityFocusCause::Pointer},
    {0, NoIndex, WindowIndex, ParityFocusCause::Pointer},
};
inline constexpr StateLine CaptureChildStates[] = {
    {0, Span<const UserLine>(CaptureChildUsers + 0, 1), NoIndex},
    {1, Span<const UserLine>(CaptureChildUsers + 1, 1), NoIndex},
    {2, Span<const UserLine>(CaptureChildUsers + 2, 1), NoIndex},
    {3, Span<const UserLine>(CaptureChildUsers + 3, 1), NoIndex},
    {4, Span<const UserLine>(CaptureChildUsers + 4, 1), NoIndex},
    {5, Span<const UserLine>(CaptureChildUsers + 5, 1), NoIndex},
    {6, Span<const UserLine>(CaptureChildUsers + 6, 1), NoIndex},
    {7, Span<const UserLine>(CaptureChildUsers + 7, 1), NoIndex},
};
inline constexpr SceneDesc CaptureChildScene = {"CaptureChild", ParitySuite::Routing, 200.0f, 100.0f, 1.0f, 1.0f, 1, CaptureChildNodes, CaptureChildSteps, CaptureChildLayout, CaptureChildRecords, CaptureChildStates};

inline constexpr NodeDesc CaptureReleaseOverNodes[] = {
    {.id = "root", .type = NodeType::Probe, .parent = NoIndex, .visibility = ParityVisibility::Visible, .probe = {.size = {0.0f, 0.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}},
    {.id = "row", .type = NodeType::HStack, .parent = 0, .visibility = ParityVisibility::Visible, .stack = {.flow = ParityFlow::Inherit}},
    {.id = "a", .type = NodeType::Probe, .parent = 1, .visibility = ParityVisibility::Visible, .probe = {.size = {50.0f, 50.0f}, .focusable = false, .handles = EventBit(ParityEvent::PointerDown) | EventBit(ParityEvent::PointerUp), .previewHandles = 0, .captures = EventBit(ParityEvent::PointerDown), .releases = EventBit(ParityEvent::PointerUp), .keyNavigation = true}, .slot = {.rule = SlotRule::Auto, .weight = 1.0f, .shrink = 1.0f, .minSize = 0.0f, .maxSize = 0.0f, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
    {.id = "b", .type = NodeType::Probe, .parent = 1, .visibility = ParityVisibility::Visible, .probe = {.size = {50.0f, 50.0f}, .focusable = false, .handles = EventBit(ParityEvent::PointerMove), .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.rule = SlotRule::Auto, .weight = 1.0f, .shrink = 1.0f, .minSize = 0.0f, .maxSize = 0.0f, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
};
inline constexpr StepDesc CaptureReleaseOverSteps[] = {
    {"moveA", StepKind::Move, 25.0f, 25.0f, ParityButton::Left, "", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"downA", StepKind::Down, 25.0f, 25.0f, ParityButton::Left, "", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"moveB", StepKind::Move, 75.0f, 25.0f, ParityButton::Left, "", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"upB", StepKind::Up, 75.0f, 25.0f, ParityButton::Left, "", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"moveAfter", StepKind::Move, 80.0f, 25.0f, ParityButton::Left, "", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"moveOut", StepKind::Move, 150.0f, 80.0f, ParityButton::Left, "", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
};
inline constexpr LayoutLine CaptureReleaseOverLayout[] = {
    {0, 0.0f, 0.0f, 200.0f, 100.0f, 1.0f},
    {1, 0.0f, 0.0f, 200.0f, 100.0f, 1.0f},
    {2, 0.0f, 0.0f, 50.0f, 100.0f, 1.0f},
    {3, 50.0f, 0.0f, 50.0f, 100.0f, 1.0f},
};
inline constexpr RecordLine CaptureReleaseOverRecords[] = {
    {0, 2, ParityEvent::PointerEnter, ParityPhase::Direct, ParityResult::None},
    {0, 0, ParityEvent::PointerEnter, ParityPhase::Direct, ParityResult::None},
    {0, 2, ParityEvent::PointerMove, ParityPhase::Bubble, ParityResult::Unhandled},
    {0, 0, ParityEvent::PointerMove, ParityPhase::Bubble, ParityResult::Unhandled},
    {1, 0, ParityEvent::PointerDown, ParityPhase::Preview, ParityResult::Unhandled},
    {1, 2, ParityEvent::PointerDown, ParityPhase::Preview, ParityResult::Unhandled},
    {1, 2, ParityEvent::PointerDown, ParityPhase::Bubble, ParityResult::Handled},
    {2, 2, ParityEvent::PointerLeave, ParityPhase::Direct, ParityResult::None},
    {2, 2, ParityEvent::PointerMove, ParityPhase::Bubble, ParityResult::Unhandled},
    {3, 2, ParityEvent::PointerUp, ParityPhase::Bubble, ParityResult::Handled},
    {4, 2, ParityEvent::PointerLeave, ParityPhase::Direct, ParityResult::None},
    {4, 3, ParityEvent::PointerEnter, ParityPhase::Direct, ParityResult::None},
    {4, 3, ParityEvent::PointerMove, ParityPhase::Bubble, ParityResult::Handled},
    {5, 3, ParityEvent::PointerLeave, ParityPhase::Direct, ParityResult::None},
    {5, 0, ParityEvent::PointerMove, ParityPhase::Bubble, ParityResult::Unhandled},
};
inline constexpr UserLine CaptureReleaseOverUsers[] = {
    {0, NoIndex, NoIndex, ParityFocusCause::None},
    {0, 2, WindowIndex, ParityFocusCause::Pointer},
    {0, 2, WindowIndex, ParityFocusCause::Pointer},
    {0, NoIndex, WindowIndex, ParityFocusCause::Pointer},
    {0, NoIndex, WindowIndex, ParityFocusCause::Pointer},
    {0, NoIndex, WindowIndex, ParityFocusCause::Pointer},
};
inline constexpr StateLine CaptureReleaseOverStates[] = {
    {0, Span<const UserLine>(CaptureReleaseOverUsers + 0, 1), NoIndex},
    {1, Span<const UserLine>(CaptureReleaseOverUsers + 1, 1), NoIndex},
    {2, Span<const UserLine>(CaptureReleaseOverUsers + 2, 1), NoIndex},
    {3, Span<const UserLine>(CaptureReleaseOverUsers + 3, 1), NoIndex},
    {4, Span<const UserLine>(CaptureReleaseOverUsers + 4, 1), NoIndex},
    {5, Span<const UserLine>(CaptureReleaseOverUsers + 5, 1), NoIndex},
};
inline constexpr SceneDesc CaptureReleaseOverScene = {"CaptureReleaseOver", ParitySuite::Routing, 200.0f, 100.0f, 1.0f, 1.0f, 1, CaptureReleaseOverNodes, CaptureReleaseOverSteps, CaptureReleaseOverLayout, CaptureReleaseOverRecords, CaptureReleaseOverStates};

inline constexpr NodeDesc CaptureKeepOnUpNodes[] = {
    {.id = "root", .type = NodeType::Probe, .parent = NoIndex, .visibility = ParityVisibility::Visible, .probe = {.size = {0.0f, 0.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}},
    {.id = "row", .type = NodeType::HStack, .parent = 0, .visibility = ParityVisibility::Visible, .stack = {.flow = ParityFlow::Inherit}},
    {.id = "a", .type = NodeType::Probe, .parent = 1, .visibility = ParityVisibility::Visible, .probe = {.size = {50.0f, 50.0f}, .focusable = false, .handles = EventBit(ParityEvent::PointerDown) | EventBit(ParityEvent::PointerUp) | EventBit(ParityEvent::PointerMove), .previewHandles = 0, .captures = EventBit(ParityEvent::PointerDown) | EventBit(ParityEvent::PointerUp), .releases = 0, .keyNavigation = true}, .slot = {.rule = SlotRule::Auto, .weight = 1.0f, .shrink = 1.0f, .minSize = 0.0f, .maxSize = 0.0f, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
    {.id = "b", .type = NodeType::Probe, .parent = 1, .visibility = ParityVisibility::Visible, .probe = {.size = {50.0f, 50.0f}, .focusable = false, .handles = EventBit(ParityEvent::PointerMove), .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.rule = SlotRule::Auto, .weight = 1.0f, .shrink = 1.0f, .minSize = 0.0f, .maxSize = 0.0f, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
};
inline constexpr StepDesc CaptureKeepOnUpSteps[] = {
    {"moveA", StepKind::Move, 25.0f, 25.0f, ParityButton::Left, "", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"downA", StepKind::Down, 25.0f, 25.0f, ParityButton::Left, "", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"upA", StepKind::Up, 25.0f, 25.0f, ParityButton::Left, "", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"moveB", StepKind::Move, 75.0f, 25.0f, ParityButton::Left, "", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
};
inline constexpr LayoutLine CaptureKeepOnUpLayout[] = {
    {0, 0.0f, 0.0f, 200.0f, 100.0f, 1.0f},
    {1, 0.0f, 0.0f, 200.0f, 100.0f, 1.0f},
    {2, 0.0f, 0.0f, 50.0f, 100.0f, 1.0f},
    {3, 50.0f, 0.0f, 50.0f, 100.0f, 1.0f},
};
inline constexpr RecordLine CaptureKeepOnUpRecords[] = {
    {0, 2, ParityEvent::PointerEnter, ParityPhase::Direct, ParityResult::None},
    {0, 0, ParityEvent::PointerEnter, ParityPhase::Direct, ParityResult::None},
    {0, 2, ParityEvent::PointerMove, ParityPhase::Bubble, ParityResult::Handled},
    {1, 0, ParityEvent::PointerDown, ParityPhase::Preview, ParityResult::Unhandled},
    {1, 2, ParityEvent::PointerDown, ParityPhase::Preview, ParityResult::Unhandled},
    {1, 2, ParityEvent::PointerDown, ParityPhase::Bubble, ParityResult::Handled},
    {2, 2, ParityEvent::PointerUp, ParityPhase::Bubble, ParityResult::Handled},
    {3, 2, ParityEvent::PointerLeave, ParityPhase::Direct, ParityResult::None},
    {3, 2, ParityEvent::PointerMove, ParityPhase::Bubble, ParityResult::Handled},
};
inline constexpr UserLine CaptureKeepOnUpUsers[] = {
    {0, NoIndex, NoIndex, ParityFocusCause::None},
    {0, 2, WindowIndex, ParityFocusCause::Pointer},
    {0, 2, WindowIndex, ParityFocusCause::Pointer},
    {0, 2, WindowIndex, ParityFocusCause::Pointer},
};
inline constexpr StateLine CaptureKeepOnUpStates[] = {
    {0, Span<const UserLine>(CaptureKeepOnUpUsers + 0, 1), NoIndex},
    {1, Span<const UserLine>(CaptureKeepOnUpUsers + 1, 1), NoIndex},
    {2, Span<const UserLine>(CaptureKeepOnUpUsers + 2, 1), NoIndex},
    {3, Span<const UserLine>(CaptureKeepOnUpUsers + 3, 1), NoIndex},
};
inline constexpr SceneDesc CaptureKeepOnUpScene = {"CaptureKeepOnUp", ParitySuite::Routing, 200.0f, 100.0f, 1.0f, 1.0f, 1, CaptureKeepOnUpNodes, CaptureKeepOnUpSteps, CaptureKeepOnUpLayout, CaptureKeepOnUpRecords, CaptureKeepOnUpStates};

inline constexpr NodeDesc VisibilityKindsNodes[] = {
    {.id = "root", .type = NodeType::Probe, .parent = NoIndex, .visibility = ParityVisibility::Visible, .probe = {.size = {0.0f, 0.0f}, .focusable = false, .handles = EventBit(ParityEvent::PointerDown), .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}},
    {.id = "row", .type = NodeType::HStack, .parent = 0, .visibility = ParityVisibility::Visible, .stack = {.flow = ParityFlow::Inherit}},
    {.id = "visible", .type = NodeType::Probe, .parent = 1, .visibility = ParityVisibility::Visible, .probe = {.size = {40.0f, 40.0f}, .focusable = false, .handles = EventBit(ParityEvent::PointerDown), .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.rule = SlotRule::Auto, .weight = 1.0f, .shrink = 1.0f, .minSize = 0.0f, .maxSize = 0.0f, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
    {.id = "visibleChild", .type = NodeType::Probe, .parent = 2, .visibility = ParityVisibility::Visible, .probe = {.size = {0.0f, 0.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}},
    {.id = "hidden", .type = NodeType::Probe, .parent = 1, .visibility = ParityVisibility::Hidden, .probe = {.size = {40.0f, 40.0f}, .focusable = false, .handles = EventBit(ParityEvent::PointerDown), .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.rule = SlotRule::Auto, .weight = 1.0f, .shrink = 1.0f, .minSize = 0.0f, .maxSize = 0.0f, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
    {.id = "hiddenChild", .type = NodeType::Probe, .parent = 4, .visibility = ParityVisibility::Visible, .probe = {.size = {0.0f, 0.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}},
    {.id = "noHit", .type = NodeType::Probe, .parent = 1, .visibility = ParityVisibility::HitTestInvisible, .probe = {.size = {40.0f, 40.0f}, .focusable = false, .handles = EventBit(ParityEvent::PointerDown), .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.rule = SlotRule::Auto, .weight = 1.0f, .shrink = 1.0f, .minSize = 0.0f, .maxSize = 0.0f, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
    {.id = "noHitChild", .type = NodeType::Probe, .parent = 6, .visibility = ParityVisibility::Visible, .probe = {.size = {0.0f, 0.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}},
    {.id = "selfNoHit", .type = NodeType::Probe, .parent = 1, .visibility = ParityVisibility::SelfHitTestInvisible, .probe = {.size = {40.0f, 40.0f}, .focusable = false, .handles = EventBit(ParityEvent::PointerDown), .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.rule = SlotRule::Auto, .weight = 1.0f, .shrink = 1.0f, .minSize = 0.0f, .maxSize = 0.0f, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
    {.id = "selfNoHitChild", .type = NodeType::Probe, .parent = 8, .visibility = ParityVisibility::Visible, .probe = {.size = {0.0f, 0.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}},
    {.id = "collapsed", .type = NodeType::Probe, .parent = 1, .visibility = ParityVisibility::Collapsed, .probe = {.size = {40.0f, 40.0f}, .focusable = false, .handles = EventBit(ParityEvent::PointerDown), .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.rule = SlotRule::Auto, .weight = 1.0f, .shrink = 1.0f, .minSize = 0.0f, .maxSize = 0.0f, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
    {.id = "last", .type = NodeType::Probe, .parent = 1, .visibility = ParityVisibility::Visible, .probe = {.size = {40.0f, 40.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.rule = SlotRule::Auto, .weight = 1.0f, .shrink = 1.0f, .minSize = 0.0f, .maxSize = 0.0f, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
};
inline constexpr StepDesc VisibilityKindsSteps[] = {
    {"moveVisible", StepKind::Move, 20.0f, 20.0f, ParityButton::Left, "", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"downVisible", StepKind::Down, 20.0f, 20.0f, ParityButton::Left, "", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"upVisible", StepKind::Up, 20.0f, 20.0f, ParityButton::Left, "", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"moveHidden", StepKind::Move, 60.0f, 20.0f, ParityButton::Left, "", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"downHidden", StepKind::Down, 60.0f, 20.0f, ParityButton::Left, "", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"upHidden", StepKind::Up, 60.0f, 20.0f, ParityButton::Left, "", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"moveNoHit", StepKind::Move, 100.0f, 20.0f, ParityButton::Left, "", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"downNoHit", StepKind::Down, 100.0f, 20.0f, ParityButton::Left, "", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"upNoHit", StepKind::Up, 100.0f, 20.0f, ParityButton::Left, "", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"moveSelfNoHit", StepKind::Move, 140.0f, 20.0f, ParityButton::Left, "", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"downSelfNoHit", StepKind::Down, 140.0f, 20.0f, ParityButton::Left, "", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"upSelfNoHit", StepKind::Up, 140.0f, 20.0f, ParityButton::Left, "", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"moveLast", StepKind::Move, 180.0f, 20.0f, ParityButton::Left, "", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"downLast", StepKind::Down, 180.0f, 20.0f, ParityButton::Left, "", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"upLast", StepKind::Up, 180.0f, 20.0f, ParityButton::Left, "", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
};
inline constexpr LayoutLine VisibilityKindsLayout[] = {
    {0, 0.0f, 0.0f, 240.0f, 60.0f, 1.0f},
    {1, 0.0f, 0.0f, 240.0f, 60.0f, 1.0f},
    {2, 0.0f, 0.0f, 40.0f, 60.0f, 1.0f},
    {3, 0.0f, 0.0f, 40.0f, 60.0f, 1.0f},
    {4, 40.0f, 0.0f, 40.0f, 60.0f, 1.0f},
    {5, 40.0f, 0.0f, 40.0f, 60.0f, 1.0f},
    {6, 80.0f, 0.0f, 40.0f, 60.0f, 1.0f},
    {7, 80.0f, 0.0f, 40.0f, 60.0f, 1.0f},
    {8, 120.0f, 0.0f, 40.0f, 60.0f, 1.0f},
    {9, 120.0f, 0.0f, 40.0f, 60.0f, 1.0f},
    {11, 160.0f, 0.0f, 40.0f, 60.0f, 1.0f},
};
inline constexpr RecordLine VisibilityKindsRecords[] = {
    {0, 3, ParityEvent::PointerEnter, ParityPhase::Direct, ParityResult::None},
    {0, 2, ParityEvent::PointerEnter, ParityPhase::Direct, ParityResult::None},
    {0, 0, ParityEvent::PointerEnter, ParityPhase::Direct, ParityResult::None},
    {0, 3, ParityEvent::PointerMove, ParityPhase::Bubble, ParityResult::Unhandled},
    {0, 2, ParityEvent::PointerMove, ParityPhase::Bubble, ParityResult::Unhandled},
    {0, 0, ParityEvent::PointerMove, ParityPhase::Bubble, ParityResult::Unhandled},
    {1, 0, ParityEvent::PointerDown, ParityPhase::Preview, ParityResult::Unhandled},
    {1, 2, ParityEvent::PointerDown, ParityPhase::Preview, ParityResult::Unhandled},
    {1, 3, ParityEvent::PointerDown, ParityPhase::Preview, ParityResult::Unhandled},
    {1, 3, ParityEvent::PointerDown, ParityPhase::Bubble, ParityResult::Unhandled},
    {1, 2, ParityEvent::PointerDown, ParityPhase::Bubble, ParityResult::Handled},
    {2, 3, ParityEvent::PointerUp, ParityPhase::Bubble, ParityResult::Unhandled},
    {2, 2, ParityEvent::PointerUp, ParityPhase::Bubble, ParityResult::Unhandled},
    {2, 0, ParityEvent::PointerUp, ParityPhase::Bubble, ParityResult::Unhandled},
    {3, 3, ParityEvent::PointerLeave, ParityPhase::Direct, ParityResult::None},
    {3, 2, ParityEvent::PointerLeave, ParityPhase::Direct, ParityResult::None},
    {3, 0, ParityEvent::PointerMove, ParityPhase::Bubble, ParityResult::Unhandled},
    {4, 0, ParityEvent::PointerDown, ParityPhase::Preview, ParityResult::Unhandled},
    {4, 0, ParityEvent::PointerDown, ParityPhase::Bubble, ParityResult::Handled},
    {5, 0, ParityEvent::PointerUp, ParityPhase::Bubble, ParityResult::Unhandled},
    {6, 0, ParityEvent::PointerMove, ParityPhase::Bubble, ParityResult::Unhandled},
    {7, 0, ParityEvent::PointerDown, ParityPhase::Preview, ParityResult::Unhandled},
    {7, 0, ParityEvent::PointerDown, ParityPhase::Bubble, ParityResult::Handled},
    {8, 0, ParityEvent::PointerUp, ParityPhase::Bubble, ParityResult::Unhandled},
    {9, 9, ParityEvent::PointerEnter, ParityPhase::Direct, ParityResult::None},
    {9, 8, ParityEvent::PointerEnter, ParityPhase::Direct, ParityResult::None},
    {9, 9, ParityEvent::PointerMove, ParityPhase::Bubble, ParityResult::Unhandled},
    {9, 8, ParityEvent::PointerMove, ParityPhase::Bubble, ParityResult::Unhandled},
    {9, 0, ParityEvent::PointerMove, ParityPhase::Bubble, ParityResult::Unhandled},
    {10, 0, ParityEvent::PointerDown, ParityPhase::Preview, ParityResult::Unhandled},
    {10, 8, ParityEvent::PointerDown, ParityPhase::Preview, ParityResult::Unhandled},
    {10, 9, ParityEvent::PointerDown, ParityPhase::Preview, ParityResult::Unhandled},
    {10, 9, ParityEvent::PointerDown, ParityPhase::Bubble, ParityResult::Unhandled},
    {10, 8, ParityEvent::PointerDown, ParityPhase::Bubble, ParityResult::Handled},
    {11, 9, ParityEvent::PointerUp, ParityPhase::Bubble, ParityResult::Unhandled},
    {11, 8, ParityEvent::PointerUp, ParityPhase::Bubble, ParityResult::Unhandled},
    {11, 0, ParityEvent::PointerUp, ParityPhase::Bubble, ParityResult::Unhandled},
    {12, 9, ParityEvent::PointerLeave, ParityPhase::Direct, ParityResult::None},
    {12, 8, ParityEvent::PointerLeave, ParityPhase::Direct, ParityResult::None},
    {12, 11, ParityEvent::PointerEnter, ParityPhase::Direct, ParityResult::None},
    {12, 11, ParityEvent::PointerMove, ParityPhase::Bubble, ParityResult::Unhandled},
    {12, 0, ParityEvent::PointerMove, ParityPhase::Bubble, ParityResult::Unhandled},
    {13, 0, ParityEvent::PointerDown, ParityPhase::Preview, ParityResult::Unhandled},
    {13, 11, ParityEvent::PointerDown, ParityPhase::Preview, ParityResult::Unhandled},
    {13, 11, ParityEvent::PointerDown, ParityPhase::Bubble, ParityResult::Unhandled},
    {13, 0, ParityEvent::PointerDown, ParityPhase::Bubble, ParityResult::Handled},
    {14, 11, ParityEvent::PointerUp, ParityPhase::Bubble, ParityResult::Unhandled},
    {14, 0, ParityEvent::PointerUp, ParityPhase::Bubble, ParityResult::Unhandled},
};
inline constexpr UserLine VisibilityKindsUsers[] = {
    {0, NoIndex, NoIndex, ParityFocusCause::None},
    {0, NoIndex, WindowIndex, ParityFocusCause::Pointer},
    {0, NoIndex, WindowIndex, ParityFocusCause::Pointer},
    {0, NoIndex, WindowIndex, ParityFocusCause::Pointer},
    {0, NoIndex, WindowIndex, ParityFocusCause::Pointer},
    {0, NoIndex, WindowIndex, ParityFocusCause::Pointer},
    {0, NoIndex, WindowIndex, ParityFocusCause::Pointer},
    {0, NoIndex, WindowIndex, ParityFocusCause::Pointer},
    {0, NoIndex, WindowIndex, ParityFocusCause::Pointer},
    {0, NoIndex, WindowIndex, ParityFocusCause::Pointer},
    {0, NoIndex, WindowIndex, ParityFocusCause::Pointer},
    {0, NoIndex, WindowIndex, ParityFocusCause::Pointer},
    {0, NoIndex, WindowIndex, ParityFocusCause::Pointer},
    {0, NoIndex, WindowIndex, ParityFocusCause::Pointer},
    {0, NoIndex, WindowIndex, ParityFocusCause::Pointer},
};
inline constexpr StateLine VisibilityKindsStates[] = {
    {0, Span<const UserLine>(VisibilityKindsUsers + 0, 1), NoIndex},
    {1, Span<const UserLine>(VisibilityKindsUsers + 1, 1), NoIndex},
    {2, Span<const UserLine>(VisibilityKindsUsers + 2, 1), NoIndex},
    {3, Span<const UserLine>(VisibilityKindsUsers + 3, 1), NoIndex},
    {4, Span<const UserLine>(VisibilityKindsUsers + 4, 1), NoIndex},
    {5, Span<const UserLine>(VisibilityKindsUsers + 5, 1), NoIndex},
    {6, Span<const UserLine>(VisibilityKindsUsers + 6, 1), NoIndex},
    {7, Span<const UserLine>(VisibilityKindsUsers + 7, 1), NoIndex},
    {8, Span<const UserLine>(VisibilityKindsUsers + 8, 1), NoIndex},
    {9, Span<const UserLine>(VisibilityKindsUsers + 9, 1), NoIndex},
    {10, Span<const UserLine>(VisibilityKindsUsers + 10, 1), NoIndex},
    {11, Span<const UserLine>(VisibilityKindsUsers + 11, 1), NoIndex},
    {12, Span<const UserLine>(VisibilityKindsUsers + 12, 1), NoIndex},
    {13, Span<const UserLine>(VisibilityKindsUsers + 13, 1), NoIndex},
    {14, Span<const UserLine>(VisibilityKindsUsers + 14, 1), NoIndex},
};
inline constexpr SceneDesc VisibilityKindsScene = {"VisibilityKinds", ParitySuite::Routing, 240.0f, 60.0f, 1.0f, 1.0f, 1, VisibilityKindsNodes, VisibilityKindsSteps, VisibilityKindsLayout, VisibilityKindsRecords, VisibilityKindsStates};

inline constexpr NodeDesc OverlayLayersNodes[] = {
    {.id = "root", .type = NodeType::Probe, .parent = NoIndex, .visibility = ParityVisibility::Visible, .probe = {.size = {0.0f, 0.0f}, .focusable = false, .handles = EventBit(ParityEvent::PointerDown), .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}},
    {.id = "layers", .type = NodeType::Overlay, .parent = 0, .visibility = ParityVisibility::Visible},
    {.id = "top", .type = NodeType::Probe, .parent = 1, .visibility = ParityVisibility::Visible, .probe = {.size = {20.0f, 20.0f}, .focusable = false, .handles = EventBit(ParityEvent::PointerDown), .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Start, .vAlign = ParityAlign::Start, .hasZOrder = true, .zOrder = 2}},
    {.id = "bottom", .type = NodeType::Probe, .parent = 1, .visibility = ParityVisibility::Visible, .probe = {.size = {60.0f, 60.0f}, .focusable = false, .handles = EventBit(ParityEvent::PointerDown), .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Start, .vAlign = ParityAlign::Start, .hasZOrder = true, .zOrder = 0}},
    {.id = "middle", .type = NodeType::Probe, .parent = 1, .visibility = ParityVisibility::Visible, .probe = {.size = {40.0f, 40.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Start, .vAlign = ParityAlign::Start, .hasZOrder = true, .zOrder = 1}},
};
inline constexpr StepDesc OverlayLayersSteps[] = {
    {"moveTop", StepKind::Move, 10.0f, 10.0f, ParityButton::Left, "", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"downTop", StepKind::Down, 10.0f, 10.0f, ParityButton::Left, "", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"upTop", StepKind::Up, 10.0f, 10.0f, ParityButton::Left, "", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"moveMiddle", StepKind::Move, 30.0f, 30.0f, ParityButton::Left, "", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"downMiddle", StepKind::Down, 30.0f, 30.0f, ParityButton::Left, "", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"upMiddle", StepKind::Up, 30.0f, 30.0f, ParityButton::Left, "", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"moveBottom", StepKind::Move, 50.0f, 50.0f, ParityButton::Left, "", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"downBottom", StepKind::Down, 50.0f, 50.0f, ParityButton::Left, "", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"upBottom", StepKind::Up, 50.0f, 50.0f, ParityButton::Left, "", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
};
inline constexpr LayoutLine OverlayLayersLayout[] = {
    {0, 0.0f, 0.0f, 100.0f, 100.0f, 1.0f},
    {1, 0.0f, 0.0f, 100.0f, 100.0f, 1.0f},
    {2, 0.0f, 0.0f, 20.0f, 20.0f, 1.0f},
    {3, 0.0f, 0.0f, 60.0f, 60.0f, 1.0f},
    {4, 0.0f, 0.0f, 40.0f, 40.0f, 1.0f},
};
inline constexpr RecordLine OverlayLayersRecords[] = {
    {0, 2, ParityEvent::PointerEnter, ParityPhase::Direct, ParityResult::None},
    {0, 0, ParityEvent::PointerEnter, ParityPhase::Direct, ParityResult::None},
    {0, 2, ParityEvent::PointerMove, ParityPhase::Bubble, ParityResult::Unhandled},
    {0, 0, ParityEvent::PointerMove, ParityPhase::Bubble, ParityResult::Unhandled},
    {1, 0, ParityEvent::PointerDown, ParityPhase::Preview, ParityResult::Unhandled},
    {1, 2, ParityEvent::PointerDown, ParityPhase::Preview, ParityResult::Unhandled},
    {1, 2, ParityEvent::PointerDown, ParityPhase::Bubble, ParityResult::Handled},
    {2, 2, ParityEvent::PointerUp, ParityPhase::Bubble, ParityResult::Unhandled},
    {2, 0, ParityEvent::PointerUp, ParityPhase::Bubble, ParityResult::Unhandled},
    {3, 2, ParityEvent::PointerLeave, ParityPhase::Direct, ParityResult::None},
    {3, 4, ParityEvent::PointerEnter, ParityPhase::Direct, ParityResult::None},
    {3, 4, ParityEvent::PointerMove, ParityPhase::Bubble, ParityResult::Unhandled},
    {3, 0, ParityEvent::PointerMove, ParityPhase::Bubble, ParityResult::Unhandled},
    {4, 0, ParityEvent::PointerDown, ParityPhase::Preview, ParityResult::Unhandled},
    {4, 4, ParityEvent::PointerDown, ParityPhase::Preview, ParityResult::Unhandled},
    {4, 4, ParityEvent::PointerDown, ParityPhase::Bubble, ParityResult::Unhandled},
    {4, 0, ParityEvent::PointerDown, ParityPhase::Bubble, ParityResult::Handled},
    {5, 4, ParityEvent::PointerUp, ParityPhase::Bubble, ParityResult::Unhandled},
    {5, 0, ParityEvent::PointerUp, ParityPhase::Bubble, ParityResult::Unhandled},
    {6, 4, ParityEvent::PointerLeave, ParityPhase::Direct, ParityResult::None},
    {6, 3, ParityEvent::PointerEnter, ParityPhase::Direct, ParityResult::None},
    {6, 3, ParityEvent::PointerMove, ParityPhase::Bubble, ParityResult::Unhandled},
    {6, 0, ParityEvent::PointerMove, ParityPhase::Bubble, ParityResult::Unhandled},
    {7, 0, ParityEvent::PointerDown, ParityPhase::Preview, ParityResult::Unhandled},
    {7, 3, ParityEvent::PointerDown, ParityPhase::Preview, ParityResult::Unhandled},
    {7, 3, ParityEvent::PointerDown, ParityPhase::Bubble, ParityResult::Handled},
    {8, 3, ParityEvent::PointerUp, ParityPhase::Bubble, ParityResult::Unhandled},
    {8, 0, ParityEvent::PointerUp, ParityPhase::Bubble, ParityResult::Unhandled},
};
inline constexpr UserLine OverlayLayersUsers[] = {
    {0, NoIndex, NoIndex, ParityFocusCause::None},
    {0, NoIndex, WindowIndex, ParityFocusCause::Pointer},
    {0, NoIndex, WindowIndex, ParityFocusCause::Pointer},
    {0, NoIndex, WindowIndex, ParityFocusCause::Pointer},
    {0, NoIndex, WindowIndex, ParityFocusCause::Pointer},
    {0, NoIndex, WindowIndex, ParityFocusCause::Pointer},
    {0, NoIndex, WindowIndex, ParityFocusCause::Pointer},
    {0, NoIndex, WindowIndex, ParityFocusCause::Pointer},
    {0, NoIndex, WindowIndex, ParityFocusCause::Pointer},
};
inline constexpr StateLine OverlayLayersStates[] = {
    {0, Span<const UserLine>(OverlayLayersUsers + 0, 1), NoIndex},
    {1, Span<const UserLine>(OverlayLayersUsers + 1, 1), NoIndex},
    {2, Span<const UserLine>(OverlayLayersUsers + 2, 1), NoIndex},
    {3, Span<const UserLine>(OverlayLayersUsers + 3, 1), NoIndex},
    {4, Span<const UserLine>(OverlayLayersUsers + 4, 1), NoIndex},
    {5, Span<const UserLine>(OverlayLayersUsers + 5, 1), NoIndex},
    {6, Span<const UserLine>(OverlayLayersUsers + 6, 1), NoIndex},
    {7, Span<const UserLine>(OverlayLayersUsers + 7, 1), NoIndex},
    {8, Span<const UserLine>(OverlayLayersUsers + 8, 1), NoIndex},
};
inline constexpr SceneDesc OverlayLayersScene = {"OverlayLayers", ParitySuite::Routing, 100.0f, 100.0f, 1.0f, 1.0f, 1, OverlayLayersNodes, OverlayLayersSteps, OverlayLayersLayout, OverlayLayersRecords, OverlayLayersStates};

inline constexpr NodeDesc DisabledPathNodes[] = {
    {.id = "root", .type = NodeType::Probe, .parent = NoIndex, .visibility = ParityVisibility::Visible, .probe = {.size = {0.0f, 0.0f}, .focusable = false, .handles = EventBit(ParityEvent::PointerDown) | EventBit(ParityEvent::PointerUp), .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}},
    {.id = "row", .type = NodeType::HStack, .parent = 0, .visibility = ParityVisibility::Visible, .stack = {.flow = ParityFlow::Inherit}},
    {.id = "off", .type = NodeType::Probe, .parent = 1, .visibility = ParityVisibility::Visible, .enabled = false, .probe = {.size = {0.0f, 0.0f}, .focusable = false, .handles = EventBit(ParityEvent::PointerDown) | EventBit(ParityEvent::PointerUp), .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.rule = SlotRule::Auto, .weight = 1.0f, .shrink = 1.0f, .minSize = 0.0f, .maxSize = 0.0f, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
    {.id = "offChild", .type = NodeType::Probe, .parent = 2, .visibility = ParityVisibility::Visible, .probe = {.size = {50.0f, 50.0f}, .focusable = true, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}},
    {.id = "offLeaf", .type = NodeType::Probe, .parent = 1, .visibility = ParityVisibility::Visible, .enabled = false, .probe = {.size = {50.0f, 50.0f}, .focusable = true, .handles = EventBit(ParityEvent::PointerDown) | EventBit(ParityEvent::PointerUp), .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.rule = SlotRule::Auto, .weight = 1.0f, .shrink = 1.0f, .minSize = 0.0f, .maxSize = 0.0f, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
};
inline constexpr StepDesc DisabledPathSteps[] = {
    {"moveChild", StepKind::Move, 25.0f, 25.0f, ParityButton::Left, "", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"downChild", StepKind::Down, 25.0f, 25.0f, ParityButton::Left, "", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"upChild", StepKind::Up, 25.0f, 25.0f, ParityButton::Left, "", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"moveLeaf", StepKind::Move, 75.0f, 25.0f, ParityButton::Left, "", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"downLeaf", StepKind::Down, 75.0f, 25.0f, ParityButton::Left, "", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"upLeaf", StepKind::Up, 75.0f, 25.0f, ParityButton::Left, "", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"focusChild", StepKind::Focus, 0.0f, 0.0f, ParityButton::Left, "", 3, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"keyDown", StepKind::KeyDown, 0.0f, 0.0f, ParityButton::Left, "A", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"keyUp", StepKind::KeyUp, 0.0f, 0.0f, ParityButton::Left, "A", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
};
inline constexpr LayoutLine DisabledPathLayout[] = {
    {0, 0.0f, 0.0f, 200.0f, 100.0f, 1.0f},
    {1, 0.0f, 0.0f, 200.0f, 100.0f, 1.0f},
    {2, 0.0f, 0.0f, 50.0f, 100.0f, 1.0f},
    {3, 0.0f, 0.0f, 50.0f, 100.0f, 1.0f},
    {4, 50.0f, 0.0f, 50.0f, 100.0f, 1.0f},
};
inline constexpr RecordLine DisabledPathRecords[] = {
    {0, 0, ParityEvent::PointerEnter, ParityPhase::Direct, ParityResult::None},
    {0, 0, ParityEvent::PointerMove, ParityPhase::Bubble, ParityResult::Unhandled},
    {1, 0, ParityEvent::PointerDown, ParityPhase::Preview, ParityResult::Unhandled},
    {1, 0, ParityEvent::PointerDown, ParityPhase::Bubble, ParityResult::Handled},
    {2, 0, ParityEvent::PointerUp, ParityPhase::Bubble, ParityResult::Handled},
    {3, 0, ParityEvent::PointerMove, ParityPhase::Bubble, ParityResult::Unhandled},
    {4, 0, ParityEvent::PointerDown, ParityPhase::Preview, ParityResult::Unhandled},
    {4, 0, ParityEvent::PointerDown, ParityPhase::Bubble, ParityResult::Handled},
    {5, 0, ParityEvent::PointerUp, ParityPhase::Bubble, ParityResult::Handled},
    {6, 3, ParityEvent::FocusReceived, ParityPhase::Direct, ParityResult::None},
    {7, 0, ParityEvent::KeyDown, ParityPhase::Preview, ParityResult::Unhandled},
    {7, 3, ParityEvent::KeyDown, ParityPhase::Preview, ParityResult::Unhandled},
    {7, 3, ParityEvent::KeyDown, ParityPhase::Bubble, ParityResult::Unhandled},
    {7, 0, ParityEvent::KeyDown, ParityPhase::Bubble, ParityResult::Unhandled},
    {8, 3, ParityEvent::KeyUp, ParityPhase::Bubble, ParityResult::Unhandled},
    {8, 0, ParityEvent::KeyUp, ParityPhase::Bubble, ParityResult::Unhandled},
};
inline constexpr UserLine DisabledPathUsers[] = {
    {0, NoIndex, NoIndex, ParityFocusCause::None},
    {0, NoIndex, WindowIndex, ParityFocusCause::Pointer},
    {0, NoIndex, WindowIndex, ParityFocusCause::Pointer},
    {0, NoIndex, WindowIndex, ParityFocusCause::Pointer},
    {0, NoIndex, WindowIndex, ParityFocusCause::Pointer},
    {0, NoIndex, WindowIndex, ParityFocusCause::Pointer},
    {0, NoIndex, 3, ParityFocusCause::Direct},
    {0, NoIndex, 3, ParityFocusCause::Direct},
    {0, NoIndex, 3, ParityFocusCause::Direct},
};
inline constexpr StateLine DisabledPathStates[] = {
    {0, Span<const UserLine>(DisabledPathUsers + 0, 1), NoIndex},
    {1, Span<const UserLine>(DisabledPathUsers + 1, 1), NoIndex},
    {2, Span<const UserLine>(DisabledPathUsers + 2, 1), NoIndex},
    {3, Span<const UserLine>(DisabledPathUsers + 3, 1), NoIndex},
    {4, Span<const UserLine>(DisabledPathUsers + 4, 1), NoIndex},
    {5, Span<const UserLine>(DisabledPathUsers + 5, 1), NoIndex},
    {6, Span<const UserLine>(DisabledPathUsers + 6, 1), NoIndex},
    {7, Span<const UserLine>(DisabledPathUsers + 7, 1), NoIndex},
    {8, Span<const UserLine>(DisabledPathUsers + 8, 1), NoIndex},
};
inline constexpr SceneDesc DisabledPathScene = {"DisabledPath", ParitySuite::Routing, 200.0f, 100.0f, 1.0f, 1.0f, 1, DisabledPathNodes, DisabledPathSteps, DisabledPathLayout, DisabledPathRecords, DisabledPathStates};

inline constexpr NodeDesc FocusNonFocusableNodes[] = {
    {.id = "root", .type = NodeType::Probe, .parent = NoIndex, .visibility = ParityVisibility::Visible, .probe = {.size = {0.0f, 0.0f}, .focusable = true, .handles = EventBit(ParityEvent::KeyDown) | EventBit(ParityEvent::KeyUp), .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}},
    {.id = "leaf", .type = NodeType::Probe, .parent = 0, .visibility = ParityVisibility::Visible, .probe = {.size = {50.0f, 50.0f}, .focusable = false, .handles = EventBit(ParityEvent::KeyDown) | EventBit(ParityEvent::KeyUp), .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}},
};
inline constexpr StepDesc FocusNonFocusableSteps[] = {
    {"focusLeaf", StepKind::Focus, 0.0f, 0.0f, ParityButton::Left, "", 1, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"keyDown", StepKind::KeyDown, 0.0f, 0.0f, ParityButton::Left, "A", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"keyUp", StepKind::KeyUp, 0.0f, 0.0f, ParityButton::Left, "A", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
};
inline constexpr LayoutLine FocusNonFocusableLayout[] = {
    {0, 0.0f, 0.0f, 100.0f, 100.0f, 1.0f},
    {1, 0.0f, 0.0f, 100.0f, 100.0f, 1.0f},
};
inline constexpr RecordLine FocusNonFocusableRecords[] = {
    {0, 0, ParityEvent::FocusReceived, ParityPhase::Direct, ParityResult::None},
    {1, 0, ParityEvent::KeyDown, ParityPhase::Preview, ParityResult::Unhandled},
    {1, 0, ParityEvent::KeyDown, ParityPhase::Bubble, ParityResult::Handled},
    {2, 0, ParityEvent::KeyUp, ParityPhase::Bubble, ParityResult::Handled},
};
inline constexpr UserLine FocusNonFocusableUsers[] = {
    {0, NoIndex, 0, ParityFocusCause::Direct},
    {0, NoIndex, 0, ParityFocusCause::Direct},
    {0, NoIndex, 0, ParityFocusCause::Direct},
};
inline constexpr StateLine FocusNonFocusableStates[] = {
    {0, Span<const UserLine>(FocusNonFocusableUsers + 0, 1), NoIndex},
    {1, Span<const UserLine>(FocusNonFocusableUsers + 1, 1), NoIndex},
    {2, Span<const UserLine>(FocusNonFocusableUsers + 2, 1), NoIndex},
};
inline constexpr SceneDesc FocusNonFocusableScene = {"FocusNonFocusable", ParitySuite::Routing, 100.0f, 100.0f, 1.0f, 1.0f, 1, FocusNonFocusableNodes, FocusNonFocusableSteps, FocusNonFocusableLayout, FocusNonFocusableRecords, FocusNonFocusableStates};

inline constexpr NodeDesc PreprocessorPointerKeyNodes[] = {
    {.id = "a", .type = NodeType::Probe, .parent = NoIndex, .visibility = ParityVisibility::Visible, .probe = {.size = {50.0f, 50.0f}, .focusable = true, .handles = EventBit(ParityEvent::PointerDown) | EventBit(ParityEvent::PointerUp) | EventBit(ParityEvent::KeyDown) | EventBit(ParityEvent::KeyUp), .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}},
};
inline constexpr StepDesc PreprocessorPointerKeySteps[] = {
    {"register", StepKind::Preprocessor, 0.0f, 0.0f, ParityButton::Left, "", NoIndex, 0, 0.0f, EventBit(ParityEvent::PointerDown) | EventBit(ParityEvent::KeyUp), ParityVisibility::Visible, true, true},
    {"move", StepKind::Move, 25.0f, 25.0f, ParityButton::Left, "", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"down", StepKind::Down, 25.0f, 25.0f, ParityButton::Left, "", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"up", StepKind::Up, 25.0f, 25.0f, ParityButton::Left, "", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"focus", StepKind::Focus, 0.0f, 0.0f, ParityButton::Left, "", 0, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"keyDown", StepKind::KeyDown, 0.0f, 0.0f, ParityButton::Left, "A", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"keyUp", StepKind::KeyUp, 0.0f, 0.0f, ParityButton::Left, "A", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
};
inline constexpr LayoutLine PreprocessorPointerKeyLayout[] = {
    {0, 0.0f, 0.0f, 100.0f, 100.0f, 1.0f},
};
inline constexpr RecordLine PreprocessorPointerKeyRecords[] = {
    {1, PreprocessorIndex, ParityEvent::PointerMove, ParityPhase::Preview, ParityResult::Unhandled},
    {1, 0, ParityEvent::PointerEnter, ParityPhase::Direct, ParityResult::None},
    {1, 0, ParityEvent::PointerMove, ParityPhase::Bubble, ParityResult::Unhandled},
    {2, PreprocessorIndex, ParityEvent::PointerDown, ParityPhase::Preview, ParityResult::Handled},
    {3, PreprocessorIndex, ParityEvent::PointerUp, ParityPhase::Preview, ParityResult::Unhandled},
    {3, 0, ParityEvent::PointerUp, ParityPhase::Bubble, ParityResult::Handled},
    {4, 0, ParityEvent::FocusReceived, ParityPhase::Direct, ParityResult::None},
    {5, PreprocessorIndex, ParityEvent::KeyDown, ParityPhase::Preview, ParityResult::Unhandled},
    {5, 0, ParityEvent::KeyDown, ParityPhase::Preview, ParityResult::Unhandled},
    {5, 0, ParityEvent::KeyDown, ParityPhase::Bubble, ParityResult::Handled},
    {6, PreprocessorIndex, ParityEvent::KeyUp, ParityPhase::Preview, ParityResult::Handled},
};
inline constexpr UserLine PreprocessorPointerKeyUsers[] = {
    {0, NoIndex, NoIndex, ParityFocusCause::None},
    {0, NoIndex, NoIndex, ParityFocusCause::None},
    {0, NoIndex, NoIndex, ParityFocusCause::None},
    {0, NoIndex, NoIndex, ParityFocusCause::None},
    {0, NoIndex, 0, ParityFocusCause::Direct},
    {0, NoIndex, 0, ParityFocusCause::Direct},
    {0, NoIndex, 0, ParityFocusCause::Direct},
};
inline constexpr StateLine PreprocessorPointerKeyStates[] = {
    {0, Span<const UserLine>(PreprocessorPointerKeyUsers + 0, 1), NoIndex},
    {1, Span<const UserLine>(PreprocessorPointerKeyUsers + 1, 1), NoIndex},
    {2, Span<const UserLine>(PreprocessorPointerKeyUsers + 2, 1), NoIndex},
    {3, Span<const UserLine>(PreprocessorPointerKeyUsers + 3, 1), NoIndex},
    {4, Span<const UserLine>(PreprocessorPointerKeyUsers + 4, 1), NoIndex},
    {5, Span<const UserLine>(PreprocessorPointerKeyUsers + 5, 1), NoIndex},
    {6, Span<const UserLine>(PreprocessorPointerKeyUsers + 6, 1), NoIndex},
};
inline constexpr SceneDesc PreprocessorPointerKeyScene = {"PreprocessorPointerKey", ParitySuite::Routing, 100.0f, 100.0f, 1.0f, 1.0f, 1, PreprocessorPointerKeyNodes, PreprocessorPointerKeySteps, PreprocessorPointerKeyLayout, PreprocessorPointerKeyRecords, PreprocessorPointerKeyStates};

inline constexpr NodeDesc PreprocessorMoveNodes[] = {
    {.id = "root", .type = NodeType::Probe, .parent = NoIndex, .visibility = ParityVisibility::Visible, .probe = {.size = {0.0f, 0.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}},
    {.id = "a", .type = NodeType::Probe, .parent = 0, .visibility = ParityVisibility::Visible, .probe = {.size = {50.0f, 50.0f}, .focusable = false, .handles = EventBit(ParityEvent::PointerDown) | EventBit(ParityEvent::PointerUp), .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}},
};
inline constexpr StepDesc PreprocessorMoveSteps[] = {
    {"register", StepKind::Preprocessor, 0.0f, 0.0f, ParityButton::Left, "", NoIndex, 0, 0.0f, EventBit(ParityEvent::PointerMove), ParityVisibility::Visible, true, true},
    {"move", StepKind::Move, 25.0f, 25.0f, ParityButton::Left, "", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"down", StepKind::Down, 25.0f, 25.0f, ParityButton::Left, "", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"up", StepKind::Up, 25.0f, 25.0f, ParityButton::Left, "", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
};
inline constexpr LayoutLine PreprocessorMoveLayout[] = {
    {0, 0.0f, 0.0f, 100.0f, 100.0f, 1.0f},
    {1, 0.0f, 0.0f, 100.0f, 100.0f, 1.0f},
};
inline constexpr RecordLine PreprocessorMoveRecords[] = {
    {1, PreprocessorIndex, ParityEvent::PointerMove, ParityPhase::Preview, ParityResult::Handled},
    {2, PreprocessorIndex, ParityEvent::PointerDown, ParityPhase::Preview, ParityResult::Unhandled},
    {2, 0, ParityEvent::PointerDown, ParityPhase::Preview, ParityResult::Unhandled},
    {2, 1, ParityEvent::PointerDown, ParityPhase::Preview, ParityResult::Unhandled},
    {2, 1, ParityEvent::PointerDown, ParityPhase::Bubble, ParityResult::Handled},
    {3, PreprocessorIndex, ParityEvent::PointerUp, ParityPhase::Preview, ParityResult::Unhandled},
    {3, 1, ParityEvent::PointerUp, ParityPhase::Bubble, ParityResult::Handled},
};
inline constexpr UserLine PreprocessorMoveUsers[] = {
    {0, NoIndex, NoIndex, ParityFocusCause::None},
    {0, NoIndex, NoIndex, ParityFocusCause::None},
    {0, NoIndex, WindowIndex, ParityFocusCause::Pointer},
    {0, NoIndex, WindowIndex, ParityFocusCause::Pointer},
};
inline constexpr StateLine PreprocessorMoveStates[] = {
    {0, Span<const UserLine>(PreprocessorMoveUsers + 0, 1), NoIndex},
    {1, Span<const UserLine>(PreprocessorMoveUsers + 1, 1), NoIndex},
    {2, Span<const UserLine>(PreprocessorMoveUsers + 2, 1), NoIndex},
    {3, Span<const UserLine>(PreprocessorMoveUsers + 3, 1), NoIndex},
};
inline constexpr SceneDesc PreprocessorMoveScene = {"PreprocessorMove", ParitySuite::Routing, 100.0f, 100.0f, 1.0f, 1.0f, 1, PreprocessorMoveNodes, PreprocessorMoveSteps, PreprocessorMoveLayout, PreprocessorMoveRecords, PreprocessorMoveStates};

inline constexpr NodeDesc PreprocessorMoveFrameNodes[] = {
    {.id = "root", .type = NodeType::Probe, .parent = NoIndex, .visibility = ParityVisibility::Visible, .probe = {.size = {0.0f, 0.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}},
    {.id = "a", .type = NodeType::Probe, .parent = 0, .visibility = ParityVisibility::Visible, .probe = {.size = {50.0f, 50.0f}, .focusable = false, .handles = EventBit(ParityEvent::PointerMove), .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}},
};
inline constexpr StepDesc PreprocessorMoveFrameSteps[] = {
    {"register", StepKind::Preprocessor, 0.0f, 0.0f, ParityButton::Left, "", NoIndex, 0, 0.0f, EventBit(ParityEvent::PointerMove), ParityVisibility::Visible, true, true},
    {"move", StepKind::Move, 25.0f, 25.0f, ParityButton::Left, "", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"frame", StepKind::Frame, 0.0f, 0.0f, ParityButton::Left, "", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
};
inline constexpr LayoutLine PreprocessorMoveFrameLayout[] = {
    {0, 0.0f, 0.0f, 100.0f, 100.0f, 1.0f},
    {1, 0.0f, 0.0f, 100.0f, 100.0f, 1.0f},
};
inline constexpr RecordLine PreprocessorMoveFrameRecords[] = {
    {1, PreprocessorIndex, ParityEvent::PointerMove, ParityPhase::Preview, ParityResult::Handled},
    {2, 1, ParityEvent::PointerEnter, ParityPhase::Direct, ParityResult::None},
    {2, 0, ParityEvent::PointerEnter, ParityPhase::Direct, ParityResult::None},
    {2, 1, ParityEvent::PointerMove, ParityPhase::Bubble, ParityResult::Handled},
};
inline constexpr UserLine PreprocessorMoveFrameUsers[] = {
    {0, NoIndex, NoIndex, ParityFocusCause::None},
    {0, NoIndex, NoIndex, ParityFocusCause::None},
    {0, NoIndex, NoIndex, ParityFocusCause::None},
};
inline constexpr StateLine PreprocessorMoveFrameStates[] = {
    {0, Span<const UserLine>(PreprocessorMoveFrameUsers + 0, 1), NoIndex},
    {1, Span<const UserLine>(PreprocessorMoveFrameUsers + 1, 1), NoIndex},
    {2, Span<const UserLine>(PreprocessorMoveFrameUsers + 2, 1), NoIndex},
};
inline constexpr SceneDesc PreprocessorMoveFrameScene = {"PreprocessorMoveFrame", ParitySuite::Routing, 100.0f, 100.0f, 1.0f, 1.0f, 1, PreprocessorMoveFrameNodes, PreprocessorMoveFrameSteps, PreprocessorMoveFrameLayout, PreprocessorMoveFrameRecords, PreprocessorMoveFrameStates};

inline constexpr NodeDesc FrameVisibilityNodes[] = {
    {.id = "root", .type = NodeType::Probe, .parent = NoIndex, .visibility = ParityVisibility::Visible, .probe = {.size = {0.0f, 0.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}},
    {.id = "layers", .type = NodeType::Overlay, .parent = 0, .visibility = ParityVisibility::Visible},
    {.id = "top", .type = NodeType::Probe, .parent = 1, .visibility = ParityVisibility::Visible, .probe = {.size = {50.0f, 50.0f}, .focusable = false, .handles = EventBit(ParityEvent::PointerMove), .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Start, .vAlign = ParityAlign::Start, .hasZOrder = true, .zOrder = 1}},
    {.id = "bottom", .type = NodeType::Probe, .parent = 1, .visibility = ParityVisibility::Visible, .probe = {.size = {50.0f, 50.0f}, .focusable = false, .handles = EventBit(ParityEvent::PointerMove), .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Start, .vAlign = ParityAlign::Start, .hasZOrder = true, .zOrder = 0}},
};
inline constexpr StepDesc FrameVisibilitySteps[] = {
    {"move", StepKind::Move, 25.0f, 25.0f, ParityButton::Left, "", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"hideTop", StepKind::SetVisibility, 0.0f, 0.0f, ParityButton::Left, "", 2, 0, 0.0f, 0, ParityVisibility::Collapsed, true, true},
    {"frameHidden", StepKind::Frame, 0.0f, 0.0f, ParityButton::Left, "", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"showTop", StepKind::SetVisibility, 0.0f, 0.0f, ParityButton::Left, "", 2, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"frameShown", StepKind::Frame, 0.0f, 0.0f, ParityButton::Left, "", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
};
inline constexpr LayoutLine FrameVisibilityLayout[] = {
    {0, 0.0f, 0.0f, 100.0f, 100.0f, 1.0f},
    {1, 0.0f, 0.0f, 100.0f, 100.0f, 1.0f},
    {2, 0.0f, 0.0f, 50.0f, 50.0f, 1.0f},
    {3, 0.0f, 0.0f, 50.0f, 50.0f, 1.0f},
};
inline constexpr RecordLine FrameVisibilityRecords[] = {
    {0, 2, ParityEvent::PointerEnter, ParityPhase::Direct, ParityResult::None},
    {0, 0, ParityEvent::PointerEnter, ParityPhase::Direct, ParityResult::None},
    {0, 2, ParityEvent::PointerMove, ParityPhase::Bubble, ParityResult::Handled},
    {2, 2, ParityEvent::PointerLeave, ParityPhase::Direct, ParityResult::None},
    {2, 3, ParityEvent::PointerEnter, ParityPhase::Direct, ParityResult::None},
    {2, 3, ParityEvent::PointerMove, ParityPhase::Bubble, ParityResult::Handled},
    {4, 3, ParityEvent::PointerLeave, ParityPhase::Direct, ParityResult::None},
    {4, 2, ParityEvent::PointerEnter, ParityPhase::Direct, ParityResult::None},
    {4, 2, ParityEvent::PointerMove, ParityPhase::Bubble, ParityResult::Handled},
};
inline constexpr UserLine FrameVisibilityUsers[] = {
    {0, NoIndex, NoIndex, ParityFocusCause::None},
    {0, NoIndex, NoIndex, ParityFocusCause::None},
    {0, NoIndex, NoIndex, ParityFocusCause::None},
    {0, NoIndex, NoIndex, ParityFocusCause::None},
    {0, NoIndex, NoIndex, ParityFocusCause::None},
};
inline constexpr StateLine FrameVisibilityStates[] = {
    {0, Span<const UserLine>(FrameVisibilityUsers + 0, 1), NoIndex},
    {1, Span<const UserLine>(FrameVisibilityUsers + 1, 1), NoIndex},
    {2, Span<const UserLine>(FrameVisibilityUsers + 2, 1), NoIndex},
    {3, Span<const UserLine>(FrameVisibilityUsers + 3, 1), NoIndex},
    {4, Span<const UserLine>(FrameVisibilityUsers + 4, 1), NoIndex},
};
inline constexpr SceneDesc FrameVisibilityScene = {"FrameVisibility", ParitySuite::Routing, 100.0f, 100.0f, 1.0f, 1.0f, 1, FrameVisibilityNodes, FrameVisibilitySteps, FrameVisibilityLayout, FrameVisibilityRecords, FrameVisibilityStates};

inline constexpr NodeDesc FrameUnchangedNodes[] = {
    {.id = "a", .type = NodeType::Probe, .parent = NoIndex, .visibility = ParityVisibility::Visible, .probe = {.size = {50.0f, 50.0f}, .focusable = false, .handles = EventBit(ParityEvent::PointerMove), .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}},
};
inline constexpr StepDesc FrameUnchangedSteps[] = {
    {"move", StepKind::Move, 25.0f, 25.0f, ParityButton::Left, "", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"frame", StepKind::Frame, 0.0f, 0.0f, ParityButton::Left, "", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
};
inline constexpr LayoutLine FrameUnchangedLayout[] = {
    {0, 0.0f, 0.0f, 100.0f, 100.0f, 1.0f},
};
inline constexpr RecordLine FrameUnchangedRecords[] = {
    {0, 0, ParityEvent::PointerEnter, ParityPhase::Direct, ParityResult::None},
    {0, 0, ParityEvent::PointerMove, ParityPhase::Bubble, ParityResult::Handled},
    {1, 0, ParityEvent::PointerMove, ParityPhase::Bubble, ParityResult::Handled},
};
inline constexpr UserLine FrameUnchangedUsers[] = {
    {0, NoIndex, NoIndex, ParityFocusCause::None},
    {0, NoIndex, NoIndex, ParityFocusCause::None},
};
inline constexpr StateLine FrameUnchangedStates[] = {
    {0, Span<const UserLine>(FrameUnchangedUsers + 0, 1), NoIndex},
    {1, Span<const UserLine>(FrameUnchangedUsers + 1, 1), NoIndex},
};
inline constexpr SceneDesc FrameUnchangedScene = {"FrameUnchanged", ParitySuite::Routing, 100.0f, 100.0f, 1.0f, 1.0f, 1, FrameUnchangedNodes, FrameUnchangedSteps, FrameUnchangedLayout, FrameUnchangedRecords, FrameUnchangedStates};

inline constexpr NodeDesc FrameEnabledNodes[] = {
    {.id = "root", .type = NodeType::Probe, .parent = NoIndex, .visibility = ParityVisibility::Visible, .probe = {.size = {0.0f, 0.0f}, .focusable = false, .handles = EventBit(ParityEvent::PointerMove), .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}},
    {.id = "a", .type = NodeType::Probe, .parent = 0, .visibility = ParityVisibility::Visible, .probe = {.size = {50.0f, 50.0f}, .focusable = false, .handles = EventBit(ParityEvent::PointerMove), .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}},
    {.id = "inner", .type = NodeType::Probe, .parent = 1, .visibility = ParityVisibility::Visible, .probe = {.size = {0.0f, 0.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}},
};
inline constexpr StepDesc FrameEnabledSteps[] = {
    {"move", StepKind::Move, 25.0f, 25.0f, ParityButton::Left, "", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"disable", StepKind::SetEnabled, 0.0f, 0.0f, ParityButton::Left, "", 1, 0, 0.0f, 0, ParityVisibility::Visible, false, true},
    {"frameDisabled", StepKind::Frame, 0.0f, 0.0f, ParityButton::Left, "", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"enable", StepKind::SetEnabled, 0.0f, 0.0f, ParityButton::Left, "", 1, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"frameEnabled", StepKind::Frame, 0.0f, 0.0f, ParityButton::Left, "", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
};
inline constexpr LayoutLine FrameEnabledLayout[] = {
    {0, 0.0f, 0.0f, 100.0f, 100.0f, 1.0f},
    {1, 0.0f, 0.0f, 100.0f, 100.0f, 1.0f},
    {2, 0.0f, 0.0f, 100.0f, 100.0f, 1.0f},
};
inline constexpr RecordLine FrameEnabledRecords[] = {
    {0, 2, ParityEvent::PointerEnter, ParityPhase::Direct, ParityResult::None},
    {0, 1, ParityEvent::PointerEnter, ParityPhase::Direct, ParityResult::None},
    {0, 0, ParityEvent::PointerEnter, ParityPhase::Direct, ParityResult::None},
    {0, 2, ParityEvent::PointerMove, ParityPhase::Bubble, ParityResult::Unhandled},
    {0, 1, ParityEvent::PointerMove, ParityPhase::Bubble, ParityResult::Handled},
    {2, 2, ParityEvent::PointerLeave, ParityPhase::Direct, ParityResult::None},
    {2, 1, ParityEvent::PointerLeave, ParityPhase::Direct, ParityResult::None},
    {2, 0, ParityEvent::PointerMove, ParityPhase::Bubble, ParityResult::Handled},
    {4, 2, ParityEvent::PointerEnter, ParityPhase::Direct, ParityResult::None},
    {4, 1, ParityEvent::PointerEnter, ParityPhase::Direct, ParityResult::None},
    {4, 2, ParityEvent::PointerMove, ParityPhase::Bubble, ParityResult::Unhandled},
    {4, 1, ParityEvent::PointerMove, ParityPhase::Bubble, ParityResult::Handled},
};
inline constexpr UserLine FrameEnabledUsers[] = {
    {0, NoIndex, NoIndex, ParityFocusCause::None},
    {0, NoIndex, NoIndex, ParityFocusCause::None},
    {0, NoIndex, NoIndex, ParityFocusCause::None},
    {0, NoIndex, NoIndex, ParityFocusCause::None},
    {0, NoIndex, NoIndex, ParityFocusCause::None},
};
inline constexpr StateLine FrameEnabledStates[] = {
    {0, Span<const UserLine>(FrameEnabledUsers + 0, 1), NoIndex},
    {1, Span<const UserLine>(FrameEnabledUsers + 1, 1), NoIndex},
    {2, Span<const UserLine>(FrameEnabledUsers + 2, 1), NoIndex},
    {3, Span<const UserLine>(FrameEnabledUsers + 3, 1), NoIndex},
    {4, Span<const UserLine>(FrameEnabledUsers + 4, 1), NoIndex},
};
inline constexpr SceneDesc FrameEnabledScene = {"FrameEnabled", ParitySuite::Routing, 100.0f, 100.0f, 1.0f, 1.0f, 1, FrameEnabledNodes, FrameEnabledSteps, FrameEnabledLayout, FrameEnabledRecords, FrameEnabledStates};

inline constexpr NodeDesc FrameDuringCaptureNodes[] = {
    {.id = "root", .type = NodeType::Probe, .parent = NoIndex, .visibility = ParityVisibility::Visible, .probe = {.size = {0.0f, 0.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}},
    {.id = "layers", .type = NodeType::Overlay, .parent = 0, .visibility = ParityVisibility::Visible},
    {.id = "cover", .type = NodeType::Probe, .parent = 1, .visibility = ParityVisibility::Collapsed, .probe = {.size = {50.0f, 50.0f}, .focusable = false, .handles = EventBit(ParityEvent::PointerMove), .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Start, .vAlign = ParityAlign::Start, .hasZOrder = true, .zOrder = 1}},
    {.id = "a", .type = NodeType::Probe, .parent = 1, .visibility = ParityVisibility::Visible, .probe = {.size = {50.0f, 50.0f}, .focusable = false, .handles = EventBit(ParityEvent::PointerDown) | EventBit(ParityEvent::PointerUp) | EventBit(ParityEvent::PointerMove), .previewHandles = 0, .captures = EventBit(ParityEvent::PointerDown), .releases = EventBit(ParityEvent::PointerUp), .keyNavigation = true}, .slot = {.padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Start, .vAlign = ParityAlign::Start, .hasZOrder = true, .zOrder = 0}},
};
inline constexpr StepDesc FrameDuringCaptureSteps[] = {
    {"move", StepKind::Move, 25.0f, 25.0f, ParityButton::Left, "", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"down", StepKind::Down, 25.0f, 25.0f, ParityButton::Left, "", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"showCover", StepKind::SetVisibility, 0.0f, 0.0f, ParityButton::Left, "", 2, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"frameCovered", StepKind::Frame, 0.0f, 0.0f, ParityButton::Left, "", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"up", StepKind::Up, 25.0f, 25.0f, ParityButton::Left, "", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"frameAfter", StepKind::Frame, 0.0f, 0.0f, ParityButton::Left, "", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
};
inline constexpr LayoutLine FrameDuringCaptureLayout[] = {
    {0, 0.0f, 0.0f, 100.0f, 100.0f, 1.0f},
    {1, 0.0f, 0.0f, 100.0f, 100.0f, 1.0f},
    {2, 0.0f, 0.0f, 50.0f, 50.0f, 1.0f},
    {3, 0.0f, 0.0f, 50.0f, 50.0f, 1.0f},
};
inline constexpr RecordLine FrameDuringCaptureRecords[] = {
    {0, 3, ParityEvent::PointerEnter, ParityPhase::Direct, ParityResult::None},
    {0, 0, ParityEvent::PointerEnter, ParityPhase::Direct, ParityResult::None},
    {0, 3, ParityEvent::PointerMove, ParityPhase::Bubble, ParityResult::Handled},
    {1, 0, ParityEvent::PointerDown, ParityPhase::Preview, ParityResult::Unhandled},
    {1, 3, ParityEvent::PointerDown, ParityPhase::Preview, ParityResult::Unhandled},
    {1, 3, ParityEvent::PointerDown, ParityPhase::Bubble, ParityResult::Handled},
    {3, 3, ParityEvent::PointerLeave, ParityPhase::Direct, ParityResult::None},
    {4, 3, ParityEvent::PointerUp, ParityPhase::Bubble, ParityResult::Handled},
    {5, 3, ParityEvent::PointerLeave, ParityPhase::Direct, ParityResult::None},
    {5, 2, ParityEvent::PointerEnter, ParityPhase::Direct, ParityResult::None},
    {5, 2, ParityEvent::PointerMove, ParityPhase::Bubble, ParityResult::Handled},
};
inline constexpr UserLine FrameDuringCaptureUsers[] = {
    {0, NoIndex, NoIndex, ParityFocusCause::None},
    {0, 3, WindowIndex, ParityFocusCause::Pointer},
    {0, 3, WindowIndex, ParityFocusCause::Pointer},
    {0, 3, WindowIndex, ParityFocusCause::Pointer},
    {0, NoIndex, WindowIndex, ParityFocusCause::Pointer},
    {0, NoIndex, WindowIndex, ParityFocusCause::Pointer},
};
inline constexpr StateLine FrameDuringCaptureStates[] = {
    {0, Span<const UserLine>(FrameDuringCaptureUsers + 0, 1), NoIndex},
    {1, Span<const UserLine>(FrameDuringCaptureUsers + 1, 1), NoIndex},
    {2, Span<const UserLine>(FrameDuringCaptureUsers + 2, 1), NoIndex},
    {3, Span<const UserLine>(FrameDuringCaptureUsers + 3, 1), NoIndex},
    {4, Span<const UserLine>(FrameDuringCaptureUsers + 4, 1), NoIndex},
    {5, Span<const UserLine>(FrameDuringCaptureUsers + 5, 1), NoIndex},
};
inline constexpr SceneDesc FrameDuringCaptureScene = {"FrameDuringCapture", ParitySuite::Routing, 100.0f, 100.0f, 1.0f, 1.0f, 1, FrameDuringCaptureNodes, FrameDuringCaptureSteps, FrameDuringCaptureLayout, FrameDuringCaptureRecords, FrameDuringCaptureStates};

inline constexpr NodeDesc DisableHolderNodes[] = {
    {.id = "root", .type = NodeType::Probe, .parent = NoIndex, .visibility = ParityVisibility::Visible, .probe = {.size = {0.0f, 0.0f}, .focusable = false, .handles = EventBit(ParityEvent::PointerMove) | EventBit(ParityEvent::KeyDown), .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}},
    {.id = "a", .type = NodeType::Probe, .parent = 0, .visibility = ParityVisibility::Visible, .probe = {.size = {50.0f, 50.0f}, .focusable = true, .handles = EventBit(ParityEvent::PointerDown) | EventBit(ParityEvent::PointerUp) | EventBit(ParityEvent::PointerMove) | EventBit(ParityEvent::KeyDown), .previewHandles = 0, .captures = EventBit(ParityEvent::PointerDown), .releases = EventBit(ParityEvent::PointerUp), .keyNavigation = true}},
};
inline constexpr StepDesc DisableHolderSteps[] = {
    {"move", StepKind::Move, 25.0f, 25.0f, ParityButton::Left, "", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"down", StepKind::Down, 25.0f, 25.0f, ParityButton::Left, "", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"disable", StepKind::SetEnabled, 0.0f, 0.0f, ParityButton::Left, "", 1, 0, 0.0f, 0, ParityVisibility::Visible, false, true},
    {"keyDown", StepKind::KeyDown, 0.0f, 0.0f, ParityButton::Left, "A", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"keyUp", StepKind::KeyUp, 0.0f, 0.0f, ParityButton::Left, "A", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"moveWhile", StepKind::Move, 30.0f, 30.0f, ParityButton::Left, "", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"up", StepKind::Up, 30.0f, 30.0f, ParityButton::Left, "", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"enable", StepKind::SetEnabled, 0.0f, 0.0f, ParityButton::Left, "", 1, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"frame", StepKind::Frame, 0.0f, 0.0f, ParityButton::Left, "", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
};
inline constexpr LayoutLine DisableHolderLayout[] = {
    {0, 0.0f, 0.0f, 100.0f, 100.0f, 1.0f},
    {1, 0.0f, 0.0f, 100.0f, 100.0f, 1.0f},
};
inline constexpr RecordLine DisableHolderRecords[] = {
    {0, 1, ParityEvent::PointerEnter, ParityPhase::Direct, ParityResult::None},
    {0, 0, ParityEvent::PointerEnter, ParityPhase::Direct, ParityResult::None},
    {0, 1, ParityEvent::PointerMove, ParityPhase::Bubble, ParityResult::Handled},
    {1, 0, ParityEvent::PointerDown, ParityPhase::Preview, ParityResult::Unhandled},
    {1, 1, ParityEvent::PointerDown, ParityPhase::Preview, ParityResult::Unhandled},
    {1, 1, ParityEvent::PointerDown, ParityPhase::Bubble, ParityResult::Handled},
    {1, 1, ParityEvent::FocusReceived, ParityPhase::Direct, ParityResult::None},
    {3, 0, ParityEvent::KeyDown, ParityPhase::Preview, ParityResult::Unhandled},
    {3, 0, ParityEvent::KeyDown, ParityPhase::Bubble, ParityResult::Handled},
    {4, 0, ParityEvent::KeyUp, ParityPhase::Bubble, ParityResult::Unhandled},
    {5, 1, ParityEvent::PointerLeave, ParityPhase::Direct, ParityResult::None},
    {5, 1, ParityEvent::PointerMove, ParityPhase::Bubble, ParityResult::Handled},
    {6, 1, ParityEvent::PointerUp, ParityPhase::Bubble, ParityResult::Handled},
    {8, 1, ParityEvent::PointerMove, ParityPhase::Bubble, ParityResult::Handled},
};
inline constexpr UserLine DisableHolderUsers[] = {
    {0, NoIndex, NoIndex, ParityFocusCause::None},
    {0, 1, 1, ParityFocusCause::Pointer},
    {0, 1, 1, ParityFocusCause::Pointer},
    {0, 1, 1, ParityFocusCause::Pointer},
    {0, 1, 1, ParityFocusCause::Pointer},
    {0, 1, 1, ParityFocusCause::Pointer},
    {0, NoIndex, 1, ParityFocusCause::Pointer},
    {0, NoIndex, 1, ParityFocusCause::Pointer},
    {0, NoIndex, 1, ParityFocusCause::Pointer},
};
inline constexpr StateLine DisableHolderStates[] = {
    {0, Span<const UserLine>(DisableHolderUsers + 0, 1), NoIndex},
    {1, Span<const UserLine>(DisableHolderUsers + 1, 1), NoIndex},
    {2, Span<const UserLine>(DisableHolderUsers + 2, 1), NoIndex},
    {3, Span<const UserLine>(DisableHolderUsers + 3, 1), NoIndex},
    {4, Span<const UserLine>(DisableHolderUsers + 4, 1), NoIndex},
    {5, Span<const UserLine>(DisableHolderUsers + 5, 1), NoIndex},
    {6, Span<const UserLine>(DisableHolderUsers + 6, 1), NoIndex},
    {7, Span<const UserLine>(DisableHolderUsers + 7, 1), NoIndex},
    {8, Span<const UserLine>(DisableHolderUsers + 8, 1), NoIndex},
};
inline constexpr SceneDesc DisableHolderScene = {"DisableHolder", ParitySuite::Routing, 100.0f, 100.0f, 1.0f, 1.0f, 1, DisableHolderNodes, DisableHolderSteps, DisableHolderLayout, DisableHolderRecords, DisableHolderStates};

inline constexpr NodeDesc MenuOutsidePressNodes[] = {
    {.id = "root", .type = NodeType::Probe, .parent = NoIndex, .visibility = ParityVisibility::Visible, .probe = {.size = {0.0f, 0.0f}, .focusable = false, .handles = EventBit(ParityEvent::PointerMove), .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}},
    {.id = "layers", .type = NodeType::Overlay, .parent = 0, .visibility = ParityVisibility::Visible},
    {.id = "menu", .type = NodeType::Menu, .parent = 1, .visibility = ParityVisibility::Visible, .slot = {.padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Start, .vAlign = ParityAlign::Start, .hasZOrder = true, .zOrder = 0}},
    {.id = "anchorContent", .type = NodeType::Probe, .parent = 2, .visibility = ParityVisibility::Visible, .probe = {.size = {40.0f, 20.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}},
    {.id = "menuContent", .type = NodeType::Probe, .parent = 2, .visibility = ParityVisibility::Visible, .probe = {.size = {60.0f, 40.0f}, .focusable = true, .handles = EventBit(ParityEvent::PointerDown) | EventBit(ParityEvent::PointerUp) | EventBit(ParityEvent::PointerMove), .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}},
    {.id = "other", .type = NodeType::Probe, .parent = 1, .visibility = ParityVisibility::Visible, .probe = {.size = {50.0f, 50.0f}, .focusable = true, .handles = EventBit(ParityEvent::PointerDown) | EventBit(ParityEvent::PointerUp) | EventBit(ParityEvent::PointerMove), .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::End, .vAlign = ParityAlign::End, .hasZOrder = true, .zOrder = 1}},
};
inline constexpr StepDesc MenuOutsidePressSteps[] = {
    {"enter", StepKind::Move, 100.0f, 100.0f, ParityButton::Left, "", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"open", StepKind::OpenMenu, 0.0f, 0.0f, ParityButton::Left, "", 2, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"moveOther", StepKind::Move, 175.0f, 175.0f, ParityButton::Left, "", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"down", StepKind::Down, 175.0f, 175.0f, ParityButton::Left, "", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"up", StepKind::Up, 175.0f, 175.0f, ParityButton::Left, "", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
};
inline constexpr LayoutLine MenuOutsidePressLayout[] = {
    {0, 0.0f, 0.0f, 200.0f, 200.0f, 1.0f},
    {1, 0.0f, 0.0f, 200.0f, 200.0f, 1.0f},
    {2, 0.0f, 0.0f, 40.0f, 20.0f, 1.0f},
    {3, 0.0f, 0.0f, 40.0f, 20.0f, 1.0f},
    {5, 150.0f, 150.0f, 50.0f, 50.0f, 1.0f},
};
inline constexpr RecordLine MenuOutsidePressRecords[] = {
    {0, 0, ParityEvent::PointerEnter, ParityPhase::Direct, ParityResult::None},
    {0, 0, ParityEvent::PointerMove, ParityPhase::Bubble, ParityResult::Handled},
    {1, 4, ParityEvent::FocusReceived, ParityPhase::Direct, ParityResult::None},
    {2, 5, ParityEvent::PointerEnter, ParityPhase::Direct, ParityResult::None},
    {2, 5, ParityEvent::PointerMove, ParityPhase::Bubble, ParityResult::Handled},
    {3, 0, ParityEvent::PointerDown, ParityPhase::Preview, ParityResult::Unhandled},
    {3, 5, ParityEvent::PointerDown, ParityPhase::Preview, ParityResult::Unhandled},
    {3, 5, ParityEvent::PointerDown, ParityPhase::Bubble, ParityResult::Handled},
    {3, 4, ParityEvent::FocusLost, ParityPhase::Direct, ParityResult::None},
    {3, 5, ParityEvent::FocusReceived, ParityPhase::Direct, ParityResult::None},
    {4, 5, ParityEvent::PointerUp, ParityPhase::Bubble, ParityResult::Handled},
};
inline constexpr UserLine MenuOutsidePressUsers[] = {
    {0, NoIndex, NoIndex, ParityFocusCause::None},
    {0, NoIndex, 4, ParityFocusCause::Direct},
    {0, NoIndex, 4, ParityFocusCause::Direct},
    {0, NoIndex, 5, ParityFocusCause::Pointer},
    {0, NoIndex, 5, ParityFocusCause::Pointer},
};
inline constexpr StateLine MenuOutsidePressStates[] = {
    {0, Span<const UserLine>(MenuOutsidePressUsers + 0, 1), NoIndex},
    {1, Span<const UserLine>(MenuOutsidePressUsers + 1, 1), 2},
    {2, Span<const UserLine>(MenuOutsidePressUsers + 2, 1), 2},
    {3, Span<const UserLine>(MenuOutsidePressUsers + 3, 1), NoIndex},
    {4, Span<const UserLine>(MenuOutsidePressUsers + 4, 1), NoIndex},
};
inline constexpr SceneDesc MenuOutsidePressScene = {"MenuOutsidePress", ParitySuite::Routing, 200.0f, 200.0f, 1.0f, 1.0f, 1, MenuOutsidePressNodes, MenuOutsidePressSteps, MenuOutsidePressLayout, MenuOutsidePressRecords, MenuOutsidePressStates};

inline constexpr NodeDesc MenuInsidePressNodes[] = {
    {.id = "root", .type = NodeType::Probe, .parent = NoIndex, .visibility = ParityVisibility::Visible, .probe = {.size = {0.0f, 0.0f}, .focusable = false, .handles = EventBit(ParityEvent::PointerMove), .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}},
    {.id = "layers", .type = NodeType::Overlay, .parent = 0, .visibility = ParityVisibility::Visible},
    {.id = "menu", .type = NodeType::Menu, .parent = 1, .visibility = ParityVisibility::Visible, .slot = {.padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Start, .vAlign = ParityAlign::Start, .hasZOrder = true, .zOrder = 0}},
    {.id = "anchorContent", .type = NodeType::Probe, .parent = 2, .visibility = ParityVisibility::Visible, .probe = {.size = {40.0f, 20.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}},
    {.id = "menuContent", .type = NodeType::Probe, .parent = 2, .visibility = ParityVisibility::Visible, .probe = {.size = {60.0f, 40.0f}, .focusable = true, .handles = EventBit(ParityEvent::PointerDown) | EventBit(ParityEvent::PointerUp) | EventBit(ParityEvent::PointerMove), .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}},
    {.id = "other", .type = NodeType::Probe, .parent = 1, .visibility = ParityVisibility::Visible, .probe = {.size = {50.0f, 50.0f}, .focusable = true, .handles = EventBit(ParityEvent::PointerDown) | EventBit(ParityEvent::PointerUp) | EventBit(ParityEvent::PointerMove), .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::End, .vAlign = ParityAlign::End, .hasZOrder = true, .zOrder = 1}},
};
inline constexpr StepDesc MenuInsidePressSteps[] = {
    {"enter", StepKind::Move, 100.0f, 100.0f, ParityButton::Left, "", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"open", StepKind::OpenMenu, 0.0f, 0.0f, ParityButton::Left, "", 2, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"moveInside", StepKind::Move, 30.0f, 40.0f, ParityButton::Left, "", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"down", StepKind::Down, 30.0f, 40.0f, ParityButton::Left, "", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"up", StepKind::Up, 30.0f, 40.0f, ParityButton::Left, "", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
};
inline constexpr LayoutLine MenuInsidePressLayout[] = {
    {0, 0.0f, 0.0f, 200.0f, 200.0f, 1.0f},
    {1, 0.0f, 0.0f, 200.0f, 200.0f, 1.0f},
    {2, 0.0f, 0.0f, 40.0f, 20.0f, 1.0f},
    {3, 0.0f, 0.0f, 40.0f, 20.0f, 1.0f},
    {5, 150.0f, 150.0f, 50.0f, 50.0f, 1.0f},
};
inline constexpr RecordLine MenuInsidePressRecords[] = {
    {0, 0, ParityEvent::PointerEnter, ParityPhase::Direct, ParityResult::None},
    {0, 0, ParityEvent::PointerMove, ParityPhase::Bubble, ParityResult::Handled},
    {1, 4, ParityEvent::FocusReceived, ParityPhase::Direct, ParityResult::None},
    {2, 4, ParityEvent::PointerEnter, ParityPhase::Direct, ParityResult::None},
    {2, 4, ParityEvent::PointerMove, ParityPhase::Bubble, ParityResult::Handled},
    {3, 0, ParityEvent::PointerDown, ParityPhase::Preview, ParityResult::Unhandled},
    {3, 4, ParityEvent::PointerDown, ParityPhase::Preview, ParityResult::Unhandled},
    {3, 4, ParityEvent::PointerDown, ParityPhase::Bubble, ParityResult::Handled},
    {4, 4, ParityEvent::PointerUp, ParityPhase::Bubble, ParityResult::Handled},
};
inline constexpr UserLine MenuInsidePressUsers[] = {
    {0, NoIndex, NoIndex, ParityFocusCause::None},
    {0, NoIndex, 4, ParityFocusCause::Direct},
    {0, NoIndex, 4, ParityFocusCause::Direct},
    {0, NoIndex, 4, ParityFocusCause::Direct},
    {0, NoIndex, 4, ParityFocusCause::Direct},
};
inline constexpr StateLine MenuInsidePressStates[] = {
    {0, Span<const UserLine>(MenuInsidePressUsers + 0, 1), NoIndex},
    {1, Span<const UserLine>(MenuInsidePressUsers + 1, 1), 2},
    {2, Span<const UserLine>(MenuInsidePressUsers + 2, 1), 2},
    {3, Span<const UserLine>(MenuInsidePressUsers + 3, 1), 2},
    {4, Span<const UserLine>(MenuInsidePressUsers + 4, 1), 2},
};
inline constexpr SceneDesc MenuInsidePressScene = {"MenuInsidePress", ParitySuite::Routing, 200.0f, 200.0f, 1.0f, 1.0f, 1, MenuInsidePressNodes, MenuInsidePressSteps, MenuInsidePressLayout, MenuInsidePressRecords, MenuInsidePressStates};

inline constexpr NodeDesc MenuOutsideEmptyNodes[] = {
    {.id = "root", .type = NodeType::Probe, .parent = NoIndex, .visibility = ParityVisibility::Visible, .probe = {.size = {0.0f, 0.0f}, .focusable = false, .handles = EventBit(ParityEvent::PointerMove) | EventBit(ParityEvent::PointerDown) | EventBit(ParityEvent::PointerUp), .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}},
    {.id = "layers", .type = NodeType::Overlay, .parent = 0, .visibility = ParityVisibility::Visible},
    {.id = "menu", .type = NodeType::Menu, .parent = 1, .visibility = ParityVisibility::Visible, .slot = {.padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Start, .vAlign = ParityAlign::Start, .hasZOrder = true, .zOrder = 0}},
    {.id = "anchorContent", .type = NodeType::Probe, .parent = 2, .visibility = ParityVisibility::Visible, .probe = {.size = {40.0f, 20.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}},
    {.id = "menuContent", .type = NodeType::Probe, .parent = 2, .visibility = ParityVisibility::Visible, .probe = {.size = {60.0f, 40.0f}, .focusable = true, .handles = EventBit(ParityEvent::PointerDown) | EventBit(ParityEvent::PointerUp) | EventBit(ParityEvent::PointerMove), .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}},
    {.id = "other", .type = NodeType::Probe, .parent = 1, .visibility = ParityVisibility::Visible, .probe = {.size = {50.0f, 50.0f}, .focusable = true, .handles = EventBit(ParityEvent::PointerDown) | EventBit(ParityEvent::PointerUp) | EventBit(ParityEvent::PointerMove), .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::End, .vAlign = ParityAlign::End, .hasZOrder = true, .zOrder = 1}},
};
inline constexpr StepDesc MenuOutsideEmptySteps[] = {
    {"enter", StepKind::Move, 100.0f, 100.0f, ParityButton::Left, "", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"open", StepKind::OpenMenu, 0.0f, 0.0f, ParityButton::Left, "", 2, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"moveEmpty", StepKind::Move, 150.0f, 50.0f, ParityButton::Left, "", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"down", StepKind::Down, 150.0f, 50.0f, ParityButton::Left, "", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"up", StepKind::Up, 150.0f, 50.0f, ParityButton::Left, "", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
};
inline constexpr LayoutLine MenuOutsideEmptyLayout[] = {
    {0, 0.0f, 0.0f, 200.0f, 200.0f, 1.0f},
    {1, 0.0f, 0.0f, 200.0f, 200.0f, 1.0f},
    {2, 0.0f, 0.0f, 40.0f, 20.0f, 1.0f},
    {3, 0.0f, 0.0f, 40.0f, 20.0f, 1.0f},
    {5, 150.0f, 150.0f, 50.0f, 50.0f, 1.0f},
};
inline constexpr RecordLine MenuOutsideEmptyRecords[] = {
    {0, 0, ParityEvent::PointerEnter, ParityPhase::Direct, ParityResult::None},
    {0, 0, ParityEvent::PointerMove, ParityPhase::Bubble, ParityResult::Handled},
    {1, 4, ParityEvent::FocusReceived, ParityPhase::Direct, ParityResult::None},
    {2, 0, ParityEvent::PointerMove, ParityPhase::Bubble, ParityResult::Handled},
    {3, 0, ParityEvent::PointerDown, ParityPhase::Preview, ParityResult::Unhandled},
    {3, 0, ParityEvent::PointerDown, ParityPhase::Bubble, ParityResult::Handled},
    {3, 4, ParityEvent::FocusLost, ParityPhase::Direct, ParityResult::None},
    {4, 0, ParityEvent::PointerUp, ParityPhase::Bubble, ParityResult::Handled},
};
inline constexpr UserLine MenuOutsideEmptyUsers[] = {
    {0, NoIndex, NoIndex, ParityFocusCause::None},
    {0, NoIndex, 4, ParityFocusCause::Direct},
    {0, NoIndex, 4, ParityFocusCause::Direct},
    {0, NoIndex, WindowIndex, ParityFocusCause::Pointer},
    {0, NoIndex, WindowIndex, ParityFocusCause::Pointer},
};
inline constexpr StateLine MenuOutsideEmptyStates[] = {
    {0, Span<const UserLine>(MenuOutsideEmptyUsers + 0, 1), NoIndex},
    {1, Span<const UserLine>(MenuOutsideEmptyUsers + 1, 1), 2},
    {2, Span<const UserLine>(MenuOutsideEmptyUsers + 2, 1), 2},
    {3, Span<const UserLine>(MenuOutsideEmptyUsers + 3, 1), NoIndex},
    {4, Span<const UserLine>(MenuOutsideEmptyUsers + 4, 1), NoIndex},
};
inline constexpr SceneDesc MenuOutsideEmptyScene = {"MenuOutsideEmpty", ParitySuite::Routing, 200.0f, 200.0f, 1.0f, 1.0f, 1, MenuOutsideEmptyNodes, MenuOutsideEmptySteps, MenuOutsideEmptyLayout, MenuOutsideEmptyRecords, MenuOutsideEmptyStates};

inline constexpr NodeDesc MenuOpenUnfocusedNodes[] = {
    {.id = "root", .type = NodeType::Probe, .parent = NoIndex, .visibility = ParityVisibility::Visible, .probe = {.size = {0.0f, 0.0f}, .focusable = false, .handles = EventBit(ParityEvent::PointerMove) | EventBit(ParityEvent::PointerDown) | EventBit(ParityEvent::PointerUp), .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}},
    {.id = "layers", .type = NodeType::Overlay, .parent = 0, .visibility = ParityVisibility::Visible},
    {.id = "menu", .type = NodeType::Menu, .parent = 1, .visibility = ParityVisibility::Visible, .slot = {.padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Start, .vAlign = ParityAlign::Start, .hasZOrder = true, .zOrder = 0}},
    {.id = "anchorContent", .type = NodeType::Probe, .parent = 2, .visibility = ParityVisibility::Visible, .probe = {.size = {40.0f, 20.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}},
    {.id = "menuContent", .type = NodeType::Probe, .parent = 2, .visibility = ParityVisibility::Visible, .probe = {.size = {60.0f, 40.0f}, .focusable = true, .handles = EventBit(ParityEvent::PointerDown) | EventBit(ParityEvent::PointerUp) | EventBit(ParityEvent::PointerMove), .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}},
    {.id = "other", .type = NodeType::Probe, .parent = 1, .visibility = ParityVisibility::Visible, .probe = {.size = {50.0f, 50.0f}, .focusable = true, .handles = EventBit(ParityEvent::PointerDown) | EventBit(ParityEvent::PointerUp) | EventBit(ParityEvent::PointerMove), .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::End, .vAlign = ParityAlign::End, .hasZOrder = true, .zOrder = 1}},
};
inline constexpr StepDesc MenuOpenUnfocusedSteps[] = {
    {"enter", StepKind::Move, 100.0f, 100.0f, ParityButton::Left, "", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"open", StepKind::OpenMenu, 0.0f, 0.0f, ParityButton::Left, "", 2, 0, 0.0f, 0, ParityVisibility::Visible, true, false},
    {"moveEmpty", StepKind::Move, 150.0f, 50.0f, ParityButton::Left, "", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"down", StepKind::Down, 150.0f, 50.0f, ParityButton::Left, "", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"up", StepKind::Up, 150.0f, 50.0f, ParityButton::Left, "", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
};
inline constexpr LayoutLine MenuOpenUnfocusedLayout[] = {
    {0, 0.0f, 0.0f, 200.0f, 200.0f, 1.0f},
    {1, 0.0f, 0.0f, 200.0f, 200.0f, 1.0f},
    {2, 0.0f, 0.0f, 40.0f, 20.0f, 1.0f},
    {3, 0.0f, 0.0f, 40.0f, 20.0f, 1.0f},
    {5, 150.0f, 150.0f, 50.0f, 50.0f, 1.0f},
};
inline constexpr RecordLine MenuOpenUnfocusedRecords[] = {
    {0, 0, ParityEvent::PointerEnter, ParityPhase::Direct, ParityResult::None},
    {0, 0, ParityEvent::PointerMove, ParityPhase::Bubble, ParityResult::Handled},
    {2, 0, ParityEvent::PointerMove, ParityPhase::Bubble, ParityResult::Handled},
    {3, 0, ParityEvent::PointerDown, ParityPhase::Preview, ParityResult::Unhandled},
    {3, 0, ParityEvent::PointerDown, ParityPhase::Bubble, ParityResult::Handled},
    {4, 0, ParityEvent::PointerUp, ParityPhase::Bubble, ParityResult::Handled},
};
inline constexpr UserLine MenuOpenUnfocusedUsers[] = {
    {0, NoIndex, NoIndex, ParityFocusCause::None},
    {0, NoIndex, NoIndex, ParityFocusCause::None},
    {0, NoIndex, NoIndex, ParityFocusCause::None},
    {0, NoIndex, WindowIndex, ParityFocusCause::Pointer},
    {0, NoIndex, WindowIndex, ParityFocusCause::Pointer},
};
inline constexpr StateLine MenuOpenUnfocusedStates[] = {
    {0, Span<const UserLine>(MenuOpenUnfocusedUsers + 0, 1), NoIndex},
    {1, Span<const UserLine>(MenuOpenUnfocusedUsers + 1, 1), 2},
    {2, Span<const UserLine>(MenuOpenUnfocusedUsers + 2, 1), 2},
    {3, Span<const UserLine>(MenuOpenUnfocusedUsers + 3, 1), 2},
    {4, Span<const UserLine>(MenuOpenUnfocusedUsers + 4, 1), 2},
};
inline constexpr SceneDesc MenuOpenUnfocusedScene = {"MenuOpenUnfocused", ParitySuite::Routing, 200.0f, 200.0f, 1.0f, 1.0f, 1, MenuOpenUnfocusedNodes, MenuOpenUnfocusedSteps, MenuOpenUnfocusedLayout, MenuOpenUnfocusedRecords, MenuOpenUnfocusedStates};

inline constexpr NodeDesc TabOrderNodes[] = {
    {.id = "root", .type = NodeType::Probe, .parent = NoIndex, .visibility = ParityVisibility::Visible, .probe = {.size = {0.0f, 0.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}},
    {.id = "row", .type = NodeType::HStack, .parent = 0, .visibility = ParityVisibility::Visible, .stack = {.flow = ParityFlow::Inherit}},
    {.id = "a", .type = NodeType::Probe, .parent = 1, .visibility = ParityVisibility::Visible, .probe = {.size = {30.0f, 20.0f}, .focusable = true, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.rule = SlotRule::Auto, .weight = 1.0f, .shrink = 1.0f, .minSize = 0.0f, .maxSize = 0.0f, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
    {.id = "b", .type = NodeType::Probe, .parent = 1, .visibility = ParityVisibility::Visible, .probe = {.size = {30.0f, 20.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.rule = SlotRule::Auto, .weight = 1.0f, .shrink = 1.0f, .minSize = 0.0f, .maxSize = 0.0f, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
    {.id = "c", .type = NodeType::Probe, .parent = 1, .visibility = ParityVisibility::Visible, .probe = {.size = {30.0f, 20.0f}, .focusable = true, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.rule = SlotRule::Auto, .weight = 1.0f, .shrink = 1.0f, .minSize = 0.0f, .maxSize = 0.0f, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
    {.id = "d", .type = NodeType::Probe, .parent = 1, .visibility = ParityVisibility::Visible, .probe = {.size = {30.0f, 20.0f}, .focusable = true, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.rule = SlotRule::Auto, .weight = 1.0f, .shrink = 1.0f, .minSize = 0.0f, .maxSize = 0.0f, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
};
inline constexpr StepDesc TabOrderSteps[] = {
    {"enter", StepKind::Move, 190.0f, 50.0f, ParityButton::Left, "", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"focus", StepKind::Focus, 0.0f, 0.0f, ParityButton::Left, "", 2, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"tab1", StepKind::KeyDown, 0.0f, 0.0f, ParityButton::Left, "Tab", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"tab1Up", StepKind::KeyUp, 0.0f, 0.0f, ParityButton::Left, "Tab", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"tab2", StepKind::KeyDown, 0.0f, 0.0f, ParityButton::Left, "Tab", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"tab2Up", StepKind::KeyUp, 0.0f, 0.0f, ParityButton::Left, "Tab", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"tab3", StepKind::KeyDown, 0.0f, 0.0f, ParityButton::Left, "Tab", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"tab3Up", StepKind::KeyUp, 0.0f, 0.0f, ParityButton::Left, "Tab", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"shift", StepKind::KeyDown, 0.0f, 0.0f, ParityButton::Left, "LeftShift", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"back1", StepKind::KeyDown, 0.0f, 0.0f, ParityButton::Left, "Tab", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"back1Up", StepKind::KeyUp, 0.0f, 0.0f, ParityButton::Left, "Tab", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"back2", StepKind::KeyDown, 0.0f, 0.0f, ParityButton::Left, "Tab", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"back2Up", StepKind::KeyUp, 0.0f, 0.0f, ParityButton::Left, "Tab", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"back3", StepKind::KeyDown, 0.0f, 0.0f, ParityButton::Left, "Tab", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"back3Up", StepKind::KeyUp, 0.0f, 0.0f, ParityButton::Left, "Tab", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"shiftUp", StepKind::KeyUp, 0.0f, 0.0f, ParityButton::Left, "LeftShift", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
};
inline constexpr LayoutLine TabOrderLayout[] = {
    {0, 0.0f, 0.0f, 200.0f, 60.0f, 1.0f},
    {1, 0.0f, 0.0f, 200.0f, 60.0f, 1.0f},
    {2, 0.0f, 0.0f, 30.0f, 60.0f, 1.0f},
    {3, 30.0f, 0.0f, 30.0f, 60.0f, 1.0f},
    {4, 60.0f, 0.0f, 30.0f, 60.0f, 1.0f},
    {5, 90.0f, 0.0f, 30.0f, 60.0f, 1.0f},
};
inline constexpr RecordLine TabOrderRecords[] = {
    {0, 0, ParityEvent::PointerEnter, ParityPhase::Direct, ParityResult::None},
    {0, 0, ParityEvent::PointerMove, ParityPhase::Bubble, ParityResult::Unhandled},
    {1, 2, ParityEvent::FocusReceived, ParityPhase::Direct, ParityResult::None},
    {2, 0, ParityEvent::KeyDown, ParityPhase::Preview, ParityResult::Unhandled},
    {2, 2, ParityEvent::KeyDown, ParityPhase::Preview, ParityResult::Unhandled},
    {2, 2, ParityEvent::KeyDown, ParityPhase::Bubble, ParityResult::Handled},
    {2, 2, ParityEvent::Navigation, ParityPhase::Bubble, ParityResult::Escape},
    {2, 0, ParityEvent::Navigation, ParityPhase::Bubble, ParityResult::Escape},
    {2, 2, ParityEvent::FocusLost, ParityPhase::Direct, ParityResult::None},
    {2, 4, ParityEvent::FocusReceived, ParityPhase::Direct, ParityResult::None},
    {3, 4, ParityEvent::KeyUp, ParityPhase::Bubble, ParityResult::Unhandled},
    {3, 0, ParityEvent::KeyUp, ParityPhase::Bubble, ParityResult::Unhandled},
    {4, 0, ParityEvent::KeyDown, ParityPhase::Preview, ParityResult::Unhandled},
    {4, 4, ParityEvent::KeyDown, ParityPhase::Preview, ParityResult::Unhandled},
    {4, 4, ParityEvent::KeyDown, ParityPhase::Bubble, ParityResult::Handled},
    {4, 4, ParityEvent::Navigation, ParityPhase::Bubble, ParityResult::Escape},
    {4, 0, ParityEvent::Navigation, ParityPhase::Bubble, ParityResult::Escape},
    {4, 4, ParityEvent::FocusLost, ParityPhase::Direct, ParityResult::None},
    {4, 5, ParityEvent::FocusReceived, ParityPhase::Direct, ParityResult::None},
    {5, 5, ParityEvent::KeyUp, ParityPhase::Bubble, ParityResult::Unhandled},
    {5, 0, ParityEvent::KeyUp, ParityPhase::Bubble, ParityResult::Unhandled},
    {6, 0, ParityEvent::KeyDown, ParityPhase::Preview, ParityResult::Unhandled},
    {6, 5, ParityEvent::KeyDown, ParityPhase::Preview, ParityResult::Unhandled},
    {6, 5, ParityEvent::KeyDown, ParityPhase::Bubble, ParityResult::Handled},
    {6, 5, ParityEvent::Navigation, ParityPhase::Bubble, ParityResult::Escape},
    {6, 0, ParityEvent::Navigation, ParityPhase::Bubble, ParityResult::Escape},
    {7, 5, ParityEvent::KeyUp, ParityPhase::Bubble, ParityResult::Unhandled},
    {7, 0, ParityEvent::KeyUp, ParityPhase::Bubble, ParityResult::Unhandled},
    {8, 0, ParityEvent::KeyDown, ParityPhase::Preview, ParityResult::Unhandled},
    {8, 5, ParityEvent::KeyDown, ParityPhase::Preview, ParityResult::Unhandled},
    {8, 5, ParityEvent::KeyDown, ParityPhase::Bubble, ParityResult::Unhandled},
    {8, 0, ParityEvent::KeyDown, ParityPhase::Bubble, ParityResult::Unhandled},
    {9, 0, ParityEvent::KeyDown, ParityPhase::Preview, ParityResult::Unhandled},
    {9, 5, ParityEvent::KeyDown, ParityPhase::Preview, ParityResult::Unhandled},
    {9, 5, ParityEvent::KeyDown, ParityPhase::Bubble, ParityResult::Handled},
    {9, 5, ParityEvent::Navigation, ParityPhase::Bubble, ParityResult::Escape},
    {9, 0, ParityEvent::Navigation, ParityPhase::Bubble, ParityResult::Escape},
    {9, 5, ParityEvent::FocusLost, ParityPhase::Direct, ParityResult::None},
    {9, 4, ParityEvent::FocusReceived, ParityPhase::Direct, ParityResult::None},
    {10, 4, ParityEvent::KeyUp, ParityPhase::Bubble, ParityResult::Unhandled},
    {10, 0, ParityEvent::KeyUp, ParityPhase::Bubble, ParityResult::Unhandled},
    {11, 0, ParityEvent::KeyDown, ParityPhase::Preview, ParityResult::Unhandled},
    {11, 4, ParityEvent::KeyDown, ParityPhase::Preview, ParityResult::Unhandled},
    {11, 4, ParityEvent::KeyDown, ParityPhase::Bubble, ParityResult::Handled},
    {11, 4, ParityEvent::Navigation, ParityPhase::Bubble, ParityResult::Escape},
    {11, 0, ParityEvent::Navigation, ParityPhase::Bubble, ParityResult::Escape},
    {11, 4, ParityEvent::FocusLost, ParityPhase::Direct, ParityResult::None},
    {11, 2, ParityEvent::FocusReceived, ParityPhase::Direct, ParityResult::None},
    {12, 2, ParityEvent::KeyUp, ParityPhase::Bubble, ParityResult::Unhandled},
    {12, 0, ParityEvent::KeyUp, ParityPhase::Bubble, ParityResult::Unhandled},
    {13, 0, ParityEvent::KeyDown, ParityPhase::Preview, ParityResult::Unhandled},
    {13, 2, ParityEvent::KeyDown, ParityPhase::Preview, ParityResult::Unhandled},
    {13, 2, ParityEvent::KeyDown, ParityPhase::Bubble, ParityResult::Handled},
    {13, 2, ParityEvent::Navigation, ParityPhase::Bubble, ParityResult::Escape},
    {13, 0, ParityEvent::Navigation, ParityPhase::Bubble, ParityResult::Escape},
    {14, 2, ParityEvent::KeyUp, ParityPhase::Bubble, ParityResult::Unhandled},
    {14, 0, ParityEvent::KeyUp, ParityPhase::Bubble, ParityResult::Unhandled},
    {15, 2, ParityEvent::KeyUp, ParityPhase::Bubble, ParityResult::Unhandled},
    {15, 0, ParityEvent::KeyUp, ParityPhase::Bubble, ParityResult::Unhandled},
};
inline constexpr UserLine TabOrderUsers[] = {
    {0, NoIndex, NoIndex, ParityFocusCause::None},
    {0, NoIndex, 2, ParityFocusCause::Direct},
    {0, NoIndex, 4, ParityFocusCause::Navigation},
    {0, NoIndex, 4, ParityFocusCause::Navigation},
    {0, NoIndex, 5, ParityFocusCause::Navigation},
    {0, NoIndex, 5, ParityFocusCause::Navigation},
    {0, NoIndex, 5, ParityFocusCause::Navigation},
    {0, NoIndex, 5, ParityFocusCause::Navigation},
    {0, NoIndex, 5, ParityFocusCause::Navigation},
    {0, NoIndex, 4, ParityFocusCause::Navigation},
    {0, NoIndex, 4, ParityFocusCause::Navigation},
    {0, NoIndex, 2, ParityFocusCause::Navigation},
    {0, NoIndex, 2, ParityFocusCause::Navigation},
    {0, NoIndex, 2, ParityFocusCause::Navigation},
    {0, NoIndex, 2, ParityFocusCause::Navigation},
    {0, NoIndex, 2, ParityFocusCause::Navigation},
};
inline constexpr StateLine TabOrderStates[] = {
    {0, Span<const UserLine>(TabOrderUsers + 0, 1), NoIndex},
    {1, Span<const UserLine>(TabOrderUsers + 1, 1), NoIndex},
    {2, Span<const UserLine>(TabOrderUsers + 2, 1), NoIndex},
    {3, Span<const UserLine>(TabOrderUsers + 3, 1), NoIndex},
    {4, Span<const UserLine>(TabOrderUsers + 4, 1), NoIndex},
    {5, Span<const UserLine>(TabOrderUsers + 5, 1), NoIndex},
    {6, Span<const UserLine>(TabOrderUsers + 6, 1), NoIndex},
    {7, Span<const UserLine>(TabOrderUsers + 7, 1), NoIndex},
    {8, Span<const UserLine>(TabOrderUsers + 8, 1), NoIndex},
    {9, Span<const UserLine>(TabOrderUsers + 9, 1), NoIndex},
    {10, Span<const UserLine>(TabOrderUsers + 10, 1), NoIndex},
    {11, Span<const UserLine>(TabOrderUsers + 11, 1), NoIndex},
    {12, Span<const UserLine>(TabOrderUsers + 12, 1), NoIndex},
    {13, Span<const UserLine>(TabOrderUsers + 13, 1), NoIndex},
    {14, Span<const UserLine>(TabOrderUsers + 14, 1), NoIndex},
    {15, Span<const UserLine>(TabOrderUsers + 15, 1), NoIndex},
};
inline constexpr SceneDesc TabOrderScene = {"TabOrder", ParitySuite::Focus, 200.0f, 60.0f, 1.0f, 1.0f, 1, TabOrderNodes, TabOrderSteps, TabOrderLayout, TabOrderRecords, TabOrderStates};

inline constexpr NodeDesc TabNestedNodes[] = {
    {.id = "root", .type = NodeType::Probe, .parent = NoIndex, .visibility = ParityVisibility::Visible, .probe = {.size = {0.0f, 0.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}},
    {.id = "row", .type = NodeType::HStack, .parent = 0, .visibility = ParityVisibility::Visible, .stack = {.flow = ParityFlow::Inherit}},
    {.id = "group", .type = NodeType::Probe, .parent = 1, .visibility = ParityVisibility::Visible, .probe = {.size = {0.0f, 0.0f}, .focusable = true, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.rule = SlotRule::Auto, .weight = 1.0f, .shrink = 1.0f, .minSize = 0.0f, .maxSize = 0.0f, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
    {.id = "inside", .type = NodeType::HStack, .parent = 2, .visibility = ParityVisibility::Visible, .stack = {.flow = ParityFlow::Inherit}},
    {.id = "x", .type = NodeType::Probe, .parent = 3, .visibility = ParityVisibility::Visible, .probe = {.size = {30.0f, 20.0f}, .focusable = true, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.rule = SlotRule::Auto, .weight = 1.0f, .shrink = 1.0f, .minSize = 0.0f, .maxSize = 0.0f, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
    {.id = "y", .type = NodeType::Probe, .parent = 3, .visibility = ParityVisibility::Visible, .probe = {.size = {30.0f, 20.0f}, .focusable = true, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.rule = SlotRule::Auto, .weight = 1.0f, .shrink = 1.0f, .minSize = 0.0f, .maxSize = 0.0f, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
    {.id = "z", .type = NodeType::Probe, .parent = 1, .visibility = ParityVisibility::Visible, .probe = {.size = {30.0f, 20.0f}, .focusable = true, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.rule = SlotRule::Auto, .weight = 1.0f, .shrink = 1.0f, .minSize = 0.0f, .maxSize = 0.0f, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
};
inline constexpr StepDesc TabNestedSteps[] = {
    {"enter", StepKind::Move, 190.0f, 50.0f, ParityButton::Left, "", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"focus", StepKind::Focus, 0.0f, 0.0f, ParityButton::Left, "", 2, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"tab1", StepKind::KeyDown, 0.0f, 0.0f, ParityButton::Left, "Tab", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"tab1Up", StepKind::KeyUp, 0.0f, 0.0f, ParityButton::Left, "Tab", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"tab2", StepKind::KeyDown, 0.0f, 0.0f, ParityButton::Left, "Tab", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"tab2Up", StepKind::KeyUp, 0.0f, 0.0f, ParityButton::Left, "Tab", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"tab3", StepKind::KeyDown, 0.0f, 0.0f, ParityButton::Left, "Tab", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"tab3Up", StepKind::KeyUp, 0.0f, 0.0f, ParityButton::Left, "Tab", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"shift", StepKind::KeyDown, 0.0f, 0.0f, ParityButton::Left, "LeftShift", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"back1", StepKind::KeyDown, 0.0f, 0.0f, ParityButton::Left, "Tab", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"back1Up", StepKind::KeyUp, 0.0f, 0.0f, ParityButton::Left, "Tab", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"back2", StepKind::KeyDown, 0.0f, 0.0f, ParityButton::Left, "Tab", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"back2Up", StepKind::KeyUp, 0.0f, 0.0f, ParityButton::Left, "Tab", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"back3", StepKind::KeyDown, 0.0f, 0.0f, ParityButton::Left, "Tab", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"back3Up", StepKind::KeyUp, 0.0f, 0.0f, ParityButton::Left, "Tab", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"shiftUp", StepKind::KeyUp, 0.0f, 0.0f, ParityButton::Left, "LeftShift", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
};
inline constexpr LayoutLine TabNestedLayout[] = {
    {0, 0.0f, 0.0f, 200.0f, 60.0f, 1.0f},
    {1, 0.0f, 0.0f, 200.0f, 60.0f, 1.0f},
    {2, 0.0f, 0.0f, 60.0f, 60.0f, 1.0f},
    {3, 0.0f, 0.0f, 60.0f, 60.0f, 1.0f},
    {4, 0.0f, 0.0f, 30.0f, 60.0f, 1.0f},
    {5, 30.0f, 0.0f, 30.0f, 60.0f, 1.0f},
    {6, 60.0f, 0.0f, 30.0f, 60.0f, 1.0f},
};
inline constexpr RecordLine TabNestedRecords[] = {
    {0, 0, ParityEvent::PointerEnter, ParityPhase::Direct, ParityResult::None},
    {0, 0, ParityEvent::PointerMove, ParityPhase::Bubble, ParityResult::Unhandled},
    {1, 2, ParityEvent::FocusReceived, ParityPhase::Direct, ParityResult::None},
    {2, 0, ParityEvent::KeyDown, ParityPhase::Preview, ParityResult::Unhandled},
    {2, 2, ParityEvent::KeyDown, ParityPhase::Preview, ParityResult::Unhandled},
    {2, 2, ParityEvent::KeyDown, ParityPhase::Bubble, ParityResult::Handled},
    {2, 2, ParityEvent::Navigation, ParityPhase::Bubble, ParityResult::Escape},
    {2, 0, ParityEvent::Navigation, ParityPhase::Bubble, ParityResult::Escape},
    {2, 2, ParityEvent::FocusLost, ParityPhase::Direct, ParityResult::None},
    {2, 4, ParityEvent::FocusReceived, ParityPhase::Direct, ParityResult::None},
    {3, 4, ParityEvent::KeyUp, ParityPhase::Bubble, ParityResult::Unhandled},
    {3, 2, ParityEvent::KeyUp, ParityPhase::Bubble, ParityResult::Unhandled},
    {3, 0, ParityEvent::KeyUp, ParityPhase::Bubble, ParityResult::Unhandled},
    {4, 0, ParityEvent::KeyDown, ParityPhase::Preview, ParityResult::Unhandled},
    {4, 2, ParityEvent::KeyDown, ParityPhase::Preview, ParityResult::Unhandled},
    {4, 4, ParityEvent::KeyDown, ParityPhase::Preview, ParityResult::Unhandled},
    {4, 4, ParityEvent::KeyDown, ParityPhase::Bubble, ParityResult::Handled},
    {4, 4, ParityEvent::Navigation, ParityPhase::Bubble, ParityResult::Escape},
    {4, 2, ParityEvent::Navigation, ParityPhase::Bubble, ParityResult::Escape},
    {4, 0, ParityEvent::Navigation, ParityPhase::Bubble, ParityResult::Escape},
    {4, 4, ParityEvent::FocusLost, ParityPhase::Direct, ParityResult::None},
    {4, 5, ParityEvent::FocusReceived, ParityPhase::Direct, ParityResult::None},
    {5, 5, ParityEvent::KeyUp, ParityPhase::Bubble, ParityResult::Unhandled},
    {5, 2, ParityEvent::KeyUp, ParityPhase::Bubble, ParityResult::Unhandled},
    {5, 0, ParityEvent::KeyUp, ParityPhase::Bubble, ParityResult::Unhandled},
    {6, 0, ParityEvent::KeyDown, ParityPhase::Preview, ParityResult::Unhandled},
    {6, 2, ParityEvent::KeyDown, ParityPhase::Preview, ParityResult::Unhandled},
    {6, 5, ParityEvent::KeyDown, ParityPhase::Preview, ParityResult::Unhandled},
    {6, 5, ParityEvent::KeyDown, ParityPhase::Bubble, ParityResult::Handled},
    {6, 5, ParityEvent::Navigation, ParityPhase::Bubble, ParityResult::Escape},
    {6, 2, ParityEvent::Navigation, ParityPhase::Bubble, ParityResult::Escape},
    {6, 0, ParityEvent::Navigation, ParityPhase::Bubble, ParityResult::Escape},
    {6, 5, ParityEvent::FocusLost, ParityPhase::Direct, ParityResult::None},
    {6, 6, ParityEvent::FocusReceived, ParityPhase::Direct, ParityResult::None},
    {7, 6, ParityEvent::KeyUp, ParityPhase::Bubble, ParityResult::Unhandled},
    {7, 0, ParityEvent::KeyUp, ParityPhase::Bubble, ParityResult::Unhandled},
    {8, 0, ParityEvent::KeyDown, ParityPhase::Preview, ParityResult::Unhandled},
    {8, 6, ParityEvent::KeyDown, ParityPhase::Preview, ParityResult::Unhandled},
    {8, 6, ParityEvent::KeyDown, ParityPhase::Bubble, ParityResult::Unhandled},
    {8, 0, ParityEvent::KeyDown, ParityPhase::Bubble, ParityResult::Unhandled},
    {9, 0, ParityEvent::KeyDown, ParityPhase::Preview, ParityResult::Unhandled},
    {9, 6, ParityEvent::KeyDown, ParityPhase::Preview, ParityResult::Unhandled},
    {9, 6, ParityEvent::KeyDown, ParityPhase::Bubble, ParityResult::Handled},
    {9, 6, ParityEvent::Navigation, ParityPhase::Bubble, ParityResult::Escape},
    {9, 0, ParityEvent::Navigation, ParityPhase::Bubble, ParityResult::Escape},
    {9, 6, ParityEvent::FocusLost, ParityPhase::Direct, ParityResult::None},
    {9, 5, ParityEvent::FocusReceived, ParityPhase::Direct, ParityResult::None},
    {10, 5, ParityEvent::KeyUp, ParityPhase::Bubble, ParityResult::Unhandled},
    {10, 2, ParityEvent::KeyUp, ParityPhase::Bubble, ParityResult::Unhandled},
    {10, 0, ParityEvent::KeyUp, ParityPhase::Bubble, ParityResult::Unhandled},
    {11, 0, ParityEvent::KeyDown, ParityPhase::Preview, ParityResult::Unhandled},
    {11, 2, ParityEvent::KeyDown, ParityPhase::Preview, ParityResult::Unhandled},
    {11, 5, ParityEvent::KeyDown, ParityPhase::Preview, ParityResult::Unhandled},
    {11, 5, ParityEvent::KeyDown, ParityPhase::Bubble, ParityResult::Handled},
    {11, 5, ParityEvent::Navigation, ParityPhase::Bubble, ParityResult::Escape},
    {11, 2, ParityEvent::Navigation, ParityPhase::Bubble, ParityResult::Escape},
    {11, 0, ParityEvent::Navigation, ParityPhase::Bubble, ParityResult::Escape},
    {11, 5, ParityEvent::FocusLost, ParityPhase::Direct, ParityResult::None},
    {11, 4, ParityEvent::FocusReceived, ParityPhase::Direct, ParityResult::None},
    {12, 4, ParityEvent::KeyUp, ParityPhase::Bubble, ParityResult::Unhandled},
    {12, 2, ParityEvent::KeyUp, ParityPhase::Bubble, ParityResult::Unhandled},
    {12, 0, ParityEvent::KeyUp, ParityPhase::Bubble, ParityResult::Unhandled},
    {13, 0, ParityEvent::KeyDown, ParityPhase::Preview, ParityResult::Unhandled},
    {13, 2, ParityEvent::KeyDown, ParityPhase::Preview, ParityResult::Unhandled},
    {13, 4, ParityEvent::KeyDown, ParityPhase::Preview, ParityResult::Unhandled},
    {13, 4, ParityEvent::KeyDown, ParityPhase::Bubble, ParityResult::Handled},
    {13, 4, ParityEvent::Navigation, ParityPhase::Bubble, ParityResult::Escape},
    {13, 2, ParityEvent::Navigation, ParityPhase::Bubble, ParityResult::Escape},
    {13, 0, ParityEvent::Navigation, ParityPhase::Bubble, ParityResult::Escape},
    {14, 4, ParityEvent::KeyUp, ParityPhase::Bubble, ParityResult::Unhandled},
    {14, 2, ParityEvent::KeyUp, ParityPhase::Bubble, ParityResult::Unhandled},
    {14, 0, ParityEvent::KeyUp, ParityPhase::Bubble, ParityResult::Unhandled},
    {15, 4, ParityEvent::KeyUp, ParityPhase::Bubble, ParityResult::Unhandled},
    {15, 2, ParityEvent::KeyUp, ParityPhase::Bubble, ParityResult::Unhandled},
    {15, 0, ParityEvent::KeyUp, ParityPhase::Bubble, ParityResult::Unhandled},
};
inline constexpr UserLine TabNestedUsers[] = {
    {0, NoIndex, NoIndex, ParityFocusCause::None},
    {0, NoIndex, 2, ParityFocusCause::Direct},
    {0, NoIndex, 4, ParityFocusCause::Navigation},
    {0, NoIndex, 4, ParityFocusCause::Navigation},
    {0, NoIndex, 5, ParityFocusCause::Navigation},
    {0, NoIndex, 5, ParityFocusCause::Navigation},
    {0, NoIndex, 6, ParityFocusCause::Navigation},
    {0, NoIndex, 6, ParityFocusCause::Navigation},
    {0, NoIndex, 6, ParityFocusCause::Navigation},
    {0, NoIndex, 5, ParityFocusCause::Navigation},
    {0, NoIndex, 5, ParityFocusCause::Navigation},
    {0, NoIndex, 4, ParityFocusCause::Navigation},
    {0, NoIndex, 4, ParityFocusCause::Navigation},
    {0, NoIndex, 4, ParityFocusCause::Navigation},
    {0, NoIndex, 4, ParityFocusCause::Navigation},
    {0, NoIndex, 4, ParityFocusCause::Navigation},
};
inline constexpr StateLine TabNestedStates[] = {
    {0, Span<const UserLine>(TabNestedUsers + 0, 1), NoIndex},
    {1, Span<const UserLine>(TabNestedUsers + 1, 1), NoIndex},
    {2, Span<const UserLine>(TabNestedUsers + 2, 1), NoIndex},
    {3, Span<const UserLine>(TabNestedUsers + 3, 1), NoIndex},
    {4, Span<const UserLine>(TabNestedUsers + 4, 1), NoIndex},
    {5, Span<const UserLine>(TabNestedUsers + 5, 1), NoIndex},
    {6, Span<const UserLine>(TabNestedUsers + 6, 1), NoIndex},
    {7, Span<const UserLine>(TabNestedUsers + 7, 1), NoIndex},
    {8, Span<const UserLine>(TabNestedUsers + 8, 1), NoIndex},
    {9, Span<const UserLine>(TabNestedUsers + 9, 1), NoIndex},
    {10, Span<const UserLine>(TabNestedUsers + 10, 1), NoIndex},
    {11, Span<const UserLine>(TabNestedUsers + 11, 1), NoIndex},
    {12, Span<const UserLine>(TabNestedUsers + 12, 1), NoIndex},
    {13, Span<const UserLine>(TabNestedUsers + 13, 1), NoIndex},
    {14, Span<const UserLine>(TabNestedUsers + 14, 1), NoIndex},
    {15, Span<const UserLine>(TabNestedUsers + 15, 1), NoIndex},
};
inline constexpr SceneDesc TabNestedScene = {"TabNested", ParitySuite::Focus, 200.0f, 60.0f, 1.0f, 1.0f, 1, TabNestedNodes, TabNestedSteps, TabNestedLayout, TabNestedRecords, TabNestedStates};

inline constexpr NodeDesc BubbleConvertNodes[] = {
    {.id = "root", .type = NodeType::Probe, .parent = NoIndex, .visibility = ParityVisibility::Visible, .probe = {.size = {0.0f, 0.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}},
    {.id = "outer", .type = NodeType::Probe, .parent = 0, .visibility = ParityVisibility::Visible, .probe = {.size = {0.0f, 0.0f}, .focusable = true, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}},
    {.id = "row", .type = NodeType::HStack, .parent = 1, .visibility = ParityVisibility::Visible, .stack = {.flow = ParityFlow::Inherit}},
    {.id = "inner", .type = NodeType::Probe, .parent = 2, .visibility = ParityVisibility::Visible, .probe = {.size = {30.0f, 20.0f}, .focusable = true, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = false}, .slot = {.rule = SlotRule::Auto, .weight = 1.0f, .shrink = 1.0f, .minSize = 0.0f, .maxSize = 0.0f, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
    {.id = "gap", .type = NodeType::Probe, .parent = 2, .visibility = ParityVisibility::Visible, .probe = {.size = {30.0f, 20.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.rule = SlotRule::Auto, .weight = 1.0f, .shrink = 1.0f, .minSize = 0.0f, .maxSize = 0.0f, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
    {.id = "right", .type = NodeType::Probe, .parent = 2, .visibility = ParityVisibility::Visible, .probe = {.size = {30.0f, 20.0f}, .focusable = true, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.rule = SlotRule::Auto, .weight = 1.0f, .shrink = 1.0f, .minSize = 0.0f, .maxSize = 0.0f, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
};
inline constexpr StepDesc BubbleConvertSteps[] = {
    {"enter", StepKind::Move, 190.0f, 50.0f, ParityButton::Left, "", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"focus", StepKind::Focus, 0.0f, 0.0f, ParityButton::Left, "", 3, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"arrow", StepKind::KeyDown, 0.0f, 0.0f, ParityButton::Left, "Right", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"arrowUp", StepKind::KeyUp, 0.0f, 0.0f, ParityButton::Left, "Right", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"refocus", StepKind::Focus, 0.0f, 0.0f, ParityButton::Left, "", 3, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"tab", StepKind::KeyDown, 0.0f, 0.0f, ParityButton::Left, "Tab", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"tabUp", StepKind::KeyUp, 0.0f, 0.0f, ParityButton::Left, "Tab", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
};
inline constexpr LayoutLine BubbleConvertLayout[] = {
    {0, 0.0f, 0.0f, 200.0f, 60.0f, 1.0f},
    {1, 0.0f, 0.0f, 200.0f, 60.0f, 1.0f},
    {2, 0.0f, 0.0f, 200.0f, 60.0f, 1.0f},
    {3, 0.0f, 0.0f, 30.0f, 60.0f, 1.0f},
    {4, 30.0f, 0.0f, 30.0f, 60.0f, 1.0f},
    {5, 60.0f, 0.0f, 30.0f, 60.0f, 1.0f},
};
inline constexpr RecordLine BubbleConvertRecords[] = {
    {0, 1, ParityEvent::PointerEnter, ParityPhase::Direct, ParityResult::None},
    {0, 0, ParityEvent::PointerEnter, ParityPhase::Direct, ParityResult::None},
    {0, 1, ParityEvent::PointerMove, ParityPhase::Bubble, ParityResult::Unhandled},
    {0, 0, ParityEvent::PointerMove, ParityPhase::Bubble, ParityResult::Unhandled},
    {1, 3, ParityEvent::FocusReceived, ParityPhase::Direct, ParityResult::None},
    {2, 0, ParityEvent::KeyDown, ParityPhase::Preview, ParityResult::Unhandled},
    {2, 1, ParityEvent::KeyDown, ParityPhase::Preview, ParityResult::Unhandled},
    {2, 3, ParityEvent::KeyDown, ParityPhase::Preview, ParityResult::Unhandled},
    {2, 3, ParityEvent::KeyDown, ParityPhase::Bubble, ParityResult::Unhandled},
    {2, 1, ParityEvent::KeyDown, ParityPhase::Bubble, ParityResult::Handled},
    {2, 3, ParityEvent::Navigation, ParityPhase::Bubble, ParityResult::Escape},
    {2, 1, ParityEvent::Navigation, ParityPhase::Bubble, ParityResult::Escape},
    {2, 0, ParityEvent::Navigation, ParityPhase::Bubble, ParityResult::Escape},
    {2, 3, ParityEvent::FocusLost, ParityPhase::Direct, ParityResult::None},
    {2, 5, ParityEvent::FocusReceived, ParityPhase::Direct, ParityResult::None},
    {3, 5, ParityEvent::KeyUp, ParityPhase::Bubble, ParityResult::Unhandled},
    {3, 1, ParityEvent::KeyUp, ParityPhase::Bubble, ParityResult::Unhandled},
    {3, 0, ParityEvent::KeyUp, ParityPhase::Bubble, ParityResult::Unhandled},
    {4, 5, ParityEvent::FocusLost, ParityPhase::Direct, ParityResult::None},
    {4, 3, ParityEvent::FocusReceived, ParityPhase::Direct, ParityResult::None},
    {5, 0, ParityEvent::KeyDown, ParityPhase::Preview, ParityResult::Unhandled},
    {5, 1, ParityEvent::KeyDown, ParityPhase::Preview, ParityResult::Unhandled},
    {5, 3, ParityEvent::KeyDown, ParityPhase::Preview, ParityResult::Unhandled},
    {5, 3, ParityEvent::KeyDown, ParityPhase::Bubble, ParityResult::Unhandled},
    {5, 1, ParityEvent::KeyDown, ParityPhase::Bubble, ParityResult::Handled},
    {5, 3, ParityEvent::Navigation, ParityPhase::Bubble, ParityResult::Escape},
    {5, 1, ParityEvent::Navigation, ParityPhase::Bubble, ParityResult::Escape},
    {5, 0, ParityEvent::Navigation, ParityPhase::Bubble, ParityResult::Escape},
    {5, 3, ParityEvent::FocusLost, ParityPhase::Direct, ParityResult::None},
    {5, 5, ParityEvent::FocusReceived, ParityPhase::Direct, ParityResult::None},
    {6, 5, ParityEvent::KeyUp, ParityPhase::Bubble, ParityResult::Unhandled},
    {6, 1, ParityEvent::KeyUp, ParityPhase::Bubble, ParityResult::Unhandled},
    {6, 0, ParityEvent::KeyUp, ParityPhase::Bubble, ParityResult::Unhandled},
};
inline constexpr UserLine BubbleConvertUsers[] = {
    {0, NoIndex, NoIndex, ParityFocusCause::None},
    {0, NoIndex, 3, ParityFocusCause::Direct},
    {0, NoIndex, 5, ParityFocusCause::Navigation},
    {0, NoIndex, 5, ParityFocusCause::Navigation},
    {0, NoIndex, 3, ParityFocusCause::Direct},
    {0, NoIndex, 5, ParityFocusCause::Navigation},
    {0, NoIndex, 5, ParityFocusCause::Navigation},
};
inline constexpr StateLine BubbleConvertStates[] = {
    {0, Span<const UserLine>(BubbleConvertUsers + 0, 1), NoIndex},
    {1, Span<const UserLine>(BubbleConvertUsers + 1, 1), NoIndex},
    {2, Span<const UserLine>(BubbleConvertUsers + 2, 1), NoIndex},
    {3, Span<const UserLine>(BubbleConvertUsers + 3, 1), NoIndex},
    {4, Span<const UserLine>(BubbleConvertUsers + 4, 1), NoIndex},
    {5, Span<const UserLine>(BubbleConvertUsers + 5, 1), NoIndex},
    {6, Span<const UserLine>(BubbleConvertUsers + 6, 1), NoIndex},
};
inline constexpr SceneDesc BubbleConvertScene = {"BubbleConvert", ParitySuite::Focus, 200.0f, 60.0f, 1.0f, 1.0f, 1, BubbleConvertNodes, BubbleConvertSteps, BubbleConvertLayout, BubbleConvertRecords, BubbleConvertStates};

inline constexpr NodeDesc GeometricStaggerNodes[] = {
    {.id = "canvas", .type = NodeType::Canvas, .parent = NoIndex, .visibility = ParityVisibility::Visible},
    {.id = "a", .type = NodeType::Probe, .parent = 0, .visibility = ParityVisibility::Visible, .probe = {.size = {0.0f, 0.0f}, .focusable = true, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.anchors = {0.0f, 0.0f, 0.0f, 0.0f}, .offset = {10.0f, 10.0f, 30.0f, 20.0f}, .alignment = {0.0f, 0.0f}, .autoSize = false, .canvasZOrder = 0.0f}},
    {.id = "b", .type = NodeType::Probe, .parent = 0, .visibility = ParityVisibility::Visible, .probe = {.size = {0.0f, 0.0f}, .focusable = true, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.anchors = {0.0f, 0.0f, 0.0f, 0.0f}, .offset = {60.0f, 25.0f, 30.0f, 20.0f}, .alignment = {0.0f, 0.0f}, .autoSize = false, .canvasZOrder = 0.0f}},
    {.id = "c", .type = NodeType::Probe, .parent = 0, .visibility = ParityVisibility::Visible, .probe = {.size = {0.0f, 0.0f}, .focusable = true, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.anchors = {0.0f, 0.0f, 0.0f, 0.0f}, .offset = {20.0f, 55.0f, 30.0f, 20.0f}, .alignment = {0.0f, 0.0f}, .autoSize = false, .canvasZOrder = 0.0f}},
    {.id = "d", .type = NodeType::Probe, .parent = 0, .visibility = ParityVisibility::Visible, .probe = {.size = {0.0f, 0.0f}, .focusable = true, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.anchors = {0.0f, 0.0f, 0.0f, 0.0f}, .offset = {110.0f, 65.0f, 30.0f, 20.0f}, .alignment = {0.0f, 0.0f}, .autoSize = false, .canvasZOrder = 0.0f}},
};
inline constexpr StepDesc GeometricStaggerSteps[] = {
    {"enter", StepKind::Move, 190.0f, 5.0f, ParityButton::Left, "", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"focus", StepKind::Focus, 0.0f, 0.0f, ParityButton::Left, "", 1, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"right", StepKind::KeyDown, 0.0f, 0.0f, ParityButton::Left, "Right", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"rightUp", StepKind::KeyUp, 0.0f, 0.0f, ParityButton::Left, "Right", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"down", StepKind::KeyDown, 0.0f, 0.0f, ParityButton::Left, "Down", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"downUp", StepKind::KeyUp, 0.0f, 0.0f, ParityButton::Left, "Down", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"left", StepKind::KeyDown, 0.0f, 0.0f, ParityButton::Left, "Left", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"leftUp", StepKind::KeyUp, 0.0f, 0.0f, ParityButton::Left, "Left", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"up", StepKind::KeyDown, 0.0f, 0.0f, ParityButton::Left, "Up", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"upUp", StepKind::KeyUp, 0.0f, 0.0f, ParityButton::Left, "Up", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"upAgain", StepKind::KeyDown, 0.0f, 0.0f, ParityButton::Left, "Up", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"upAgainUp", StepKind::KeyUp, 0.0f, 0.0f, ParityButton::Left, "Up", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"leftEdge", StepKind::KeyDown, 0.0f, 0.0f, ParityButton::Left, "Left", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"leftEdgeUp", StepKind::KeyUp, 0.0f, 0.0f, ParityButton::Left, "Left", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
};
inline constexpr LayoutLine GeometricStaggerLayout[] = {
    {0, 0.0f, 0.0f, 200.0f, 100.0f, 1.0f},
    {1, 10.0f, 10.0f, 30.0f, 20.0f, 1.0f},
    {2, 60.0f, 25.0f, 30.0f, 20.0f, 1.0f},
    {3, 20.0f, 55.0f, 30.0f, 20.0f, 1.0f},
    {4, 110.0f, 65.0f, 30.0f, 20.0f, 1.0f},
};
inline constexpr RecordLine GeometricStaggerRecords[] = {
    {1, 1, ParityEvent::FocusReceived, ParityPhase::Direct, ParityResult::None},
    {2, 1, ParityEvent::KeyDown, ParityPhase::Preview, ParityResult::Unhandled},
    {2, 1, ParityEvent::KeyDown, ParityPhase::Bubble, ParityResult::Handled},
    {2, 1, ParityEvent::Navigation, ParityPhase::Bubble, ParityResult::Escape},
    {2, 1, ParityEvent::FocusLost, ParityPhase::Direct, ParityResult::None},
    {2, 2, ParityEvent::FocusReceived, ParityPhase::Direct, ParityResult::None},
    {3, 2, ParityEvent::KeyUp, ParityPhase::Bubble, ParityResult::Unhandled},
    {4, 2, ParityEvent::KeyDown, ParityPhase::Preview, ParityResult::Unhandled},
    {4, 2, ParityEvent::KeyDown, ParityPhase::Bubble, ParityResult::Handled},
    {4, 2, ParityEvent::Navigation, ParityPhase::Bubble, ParityResult::Escape},
    {5, 2, ParityEvent::KeyUp, ParityPhase::Bubble, ParityResult::Unhandled},
    {6, 2, ParityEvent::KeyDown, ParityPhase::Preview, ParityResult::Unhandled},
    {6, 2, ParityEvent::KeyDown, ParityPhase::Bubble, ParityResult::Handled},
    {6, 2, ParityEvent::Navigation, ParityPhase::Bubble, ParityResult::Escape},
    {6, 2, ParityEvent::FocusLost, ParityPhase::Direct, ParityResult::None},
    {6, 1, ParityEvent::FocusReceived, ParityPhase::Direct, ParityResult::None},
    {7, 1, ParityEvent::KeyUp, ParityPhase::Bubble, ParityResult::Unhandled},
    {8, 1, ParityEvent::KeyDown, ParityPhase::Preview, ParityResult::Unhandled},
    {8, 1, ParityEvent::KeyDown, ParityPhase::Bubble, ParityResult::Handled},
    {8, 1, ParityEvent::Navigation, ParityPhase::Bubble, ParityResult::Escape},
    {9, 1, ParityEvent::KeyUp, ParityPhase::Bubble, ParityResult::Unhandled},
    {10, 1, ParityEvent::KeyDown, ParityPhase::Preview, ParityResult::Unhandled},
    {10, 1, ParityEvent::KeyDown, ParityPhase::Bubble, ParityResult::Handled},
    {10, 1, ParityEvent::Navigation, ParityPhase::Bubble, ParityResult::Escape},
    {11, 1, ParityEvent::KeyUp, ParityPhase::Bubble, ParityResult::Unhandled},
    {12, 1, ParityEvent::KeyDown, ParityPhase::Preview, ParityResult::Unhandled},
    {12, 1, ParityEvent::KeyDown, ParityPhase::Bubble, ParityResult::Handled},
    {12, 1, ParityEvent::Navigation, ParityPhase::Bubble, ParityResult::Escape},
    {13, 1, ParityEvent::KeyUp, ParityPhase::Bubble, ParityResult::Unhandled},
};
inline constexpr UserLine GeometricStaggerUsers[] = {
    {0, NoIndex, NoIndex, ParityFocusCause::None},
    {0, NoIndex, 1, ParityFocusCause::Direct},
    {0, NoIndex, 2, ParityFocusCause::Navigation},
    {0, NoIndex, 2, ParityFocusCause::Navigation},
    {0, NoIndex, 2, ParityFocusCause::Navigation},
    {0, NoIndex, 2, ParityFocusCause::Navigation},
    {0, NoIndex, 1, ParityFocusCause::Navigation},
    {0, NoIndex, 1, ParityFocusCause::Navigation},
    {0, NoIndex, 1, ParityFocusCause::Navigation},
    {0, NoIndex, 1, ParityFocusCause::Navigation},
    {0, NoIndex, 1, ParityFocusCause::Navigation},
    {0, NoIndex, 1, ParityFocusCause::Navigation},
    {0, NoIndex, 1, ParityFocusCause::Navigation},
    {0, NoIndex, 1, ParityFocusCause::Navigation},
};
inline constexpr StateLine GeometricStaggerStates[] = {
    {0, Span<const UserLine>(GeometricStaggerUsers + 0, 1), NoIndex},
    {1, Span<const UserLine>(GeometricStaggerUsers + 1, 1), NoIndex},
    {2, Span<const UserLine>(GeometricStaggerUsers + 2, 1), NoIndex},
    {3, Span<const UserLine>(GeometricStaggerUsers + 3, 1), NoIndex},
    {4, Span<const UserLine>(GeometricStaggerUsers + 4, 1), NoIndex},
    {5, Span<const UserLine>(GeometricStaggerUsers + 5, 1), NoIndex},
    {6, Span<const UserLine>(GeometricStaggerUsers + 6, 1), NoIndex},
    {7, Span<const UserLine>(GeometricStaggerUsers + 7, 1), NoIndex},
    {8, Span<const UserLine>(GeometricStaggerUsers + 8, 1), NoIndex},
    {9, Span<const UserLine>(GeometricStaggerUsers + 9, 1), NoIndex},
    {10, Span<const UserLine>(GeometricStaggerUsers + 10, 1), NoIndex},
    {11, Span<const UserLine>(GeometricStaggerUsers + 11, 1), NoIndex},
    {12, Span<const UserLine>(GeometricStaggerUsers + 12, 1), NoIndex},
    {13, Span<const UserLine>(GeometricStaggerUsers + 13, 1), NoIndex},
};
inline constexpr SceneDesc GeometricStaggerScene = {"GeometricStagger", ParitySuite::Focus, 200.0f, 100.0f, 1.0f, 1.0f, 1, GeometricStaggerNodes, GeometricStaggerSteps, GeometricStaggerLayout, GeometricStaggerRecords, GeometricStaggerStates};

inline constexpr NodeDesc RuleEscapeNodes[] = {
    {.id = "root", .type = NodeType::Probe, .parent = NoIndex, .visibility = ParityVisibility::Visible, .probe = {.size = {0.0f, 0.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}},
    {.id = "row", .type = NodeType::HStack, .parent = 0, .visibility = ParityVisibility::Visible, .stack = {.flow = ParityFlow::Inherit}},
    {.id = "group", .type = NodeType::Probe, .parent = 1, .visibility = ParityVisibility::Visible, .probe = {.size = {0.0f, 0.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.rule = SlotRule::Auto, .weight = 1.0f, .shrink = 1.0f, .minSize = 0.0f, .maxSize = 0.0f, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
    {.id = "inside", .type = NodeType::HStack, .parent = 2, .visibility = ParityVisibility::Visible, .stack = {.flow = ParityFlow::Inherit}},
    {.id = "g1", .type = NodeType::Probe, .parent = 3, .visibility = ParityVisibility::Visible, .probe = {.size = {30.0f, 20.0f}, .focusable = true, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.rule = SlotRule::Auto, .weight = 1.0f, .shrink = 1.0f, .minSize = 0.0f, .maxSize = 0.0f, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
    {.id = "g2", .type = NodeType::Probe, .parent = 3, .visibility = ParityVisibility::Visible, .probe = {.size = {30.0f, 20.0f}, .focusable = true, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.rule = SlotRule::Auto, .weight = 1.0f, .shrink = 1.0f, .minSize = 0.0f, .maxSize = 0.0f, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
    {.id = "out", .type = NodeType::Probe, .parent = 1, .visibility = ParityVisibility::Visible, .probe = {.size = {30.0f, 20.0f}, .focusable = true, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.rule = SlotRule::Auto, .weight = 1.0f, .shrink = 1.0f, .minSize = 0.0f, .maxSize = 0.0f, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
};
inline constexpr StepDesc RuleEscapeSteps[] = {
    {"enter", StepKind::Move, 190.0f, 50.0f, ParityButton::Left, "", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"focus", StepKind::Focus, 0.0f, 0.0f, ParityButton::Left, "", 5, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"right", StepKind::KeyDown, 0.0f, 0.0f, ParityButton::Left, "Right", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"rightUp", StepKind::KeyUp, 0.0f, 0.0f, ParityButton::Left, "Right", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"refocus", StepKind::Focus, 0.0f, 0.0f, ParityButton::Left, "", 5, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"tab", StepKind::KeyDown, 0.0f, 0.0f, ParityButton::Left, "Tab", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"tabUp", StepKind::KeyUp, 0.0f, 0.0f, ParityButton::Left, "Tab", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
};
inline constexpr LayoutLine RuleEscapeLayout[] = {
    {0, 0.0f, 0.0f, 200.0f, 60.0f, 1.0f},
    {1, 0.0f, 0.0f, 200.0f, 60.0f, 1.0f},
    {2, 0.0f, 0.0f, 60.0f, 60.0f, 1.0f},
    {3, 0.0f, 0.0f, 60.0f, 60.0f, 1.0f},
    {4, 0.0f, 0.0f, 30.0f, 60.0f, 1.0f},
    {5, 30.0f, 0.0f, 30.0f, 60.0f, 1.0f},
    {6, 60.0f, 0.0f, 30.0f, 60.0f, 1.0f},
};
inline constexpr RecordLine RuleEscapeRecords[] = {
    {0, 0, ParityEvent::PointerEnter, ParityPhase::Direct, ParityResult::None},
    {0, 0, ParityEvent::PointerMove, ParityPhase::Bubble, ParityResult::Unhandled},
    {1, 5, ParityEvent::FocusReceived, ParityPhase::Direct, ParityResult::None},
    {2, 0, ParityEvent::KeyDown, ParityPhase::Preview, ParityResult::Unhandled},
    {2, 2, ParityEvent::KeyDown, ParityPhase::Preview, ParityResult::Unhandled},
    {2, 5, ParityEvent::KeyDown, ParityPhase::Preview, ParityResult::Unhandled},
    {2, 5, ParityEvent::KeyDown, ParityPhase::Bubble, ParityResult::Handled},
    {2, 5, ParityEvent::Navigation, ParityPhase::Bubble, ParityResult::Escape},
    {2, 2, ParityEvent::Navigation, ParityPhase::Bubble, ParityResult::Escape},
    {2, 0, ParityEvent::Navigation, ParityPhase::Bubble, ParityResult::Escape},
    {2, 5, ParityEvent::FocusLost, ParityPhase::Direct, ParityResult::None},
    {2, 6, ParityEvent::FocusReceived, ParityPhase::Direct, ParityResult::None},
    {3, 6, ParityEvent::KeyUp, ParityPhase::Bubble, ParityResult::Unhandled},
    {3, 0, ParityEvent::KeyUp, ParityPhase::Bubble, ParityResult::Unhandled},
    {4, 6, ParityEvent::FocusLost, ParityPhase::Direct, ParityResult::None},
    {4, 5, ParityEvent::FocusReceived, ParityPhase::Direct, ParityResult::None},
    {5, 0, ParityEvent::KeyDown, ParityPhase::Preview, ParityResult::Unhandled},
    {5, 2, ParityEvent::KeyDown, ParityPhase::Preview, ParityResult::Unhandled},
    {5, 5, ParityEvent::KeyDown, ParityPhase::Preview, ParityResult::Unhandled},
    {5, 5, ParityEvent::KeyDown, ParityPhase::Bubble, ParityResult::Handled},
    {5, 5, ParityEvent::Navigation, ParityPhase::Bubble, ParityResult::Escape},
    {5, 2, ParityEvent::Navigation, ParityPhase::Bubble, ParityResult::Escape},
    {5, 0, ParityEvent::Navigation, ParityPhase::Bubble, ParityResult::Escape},
    {5, 5, ParityEvent::FocusLost, ParityPhase::Direct, ParityResult::None},
    {5, 6, ParityEvent::FocusReceived, ParityPhase::Direct, ParityResult::None},
    {6, 6, ParityEvent::KeyUp, ParityPhase::Bubble, ParityResult::Unhandled},
    {6, 0, ParityEvent::KeyUp, ParityPhase::Bubble, ParityResult::Unhandled},
};
inline constexpr UserLine RuleEscapeUsers[] = {
    {0, NoIndex, NoIndex, ParityFocusCause::None},
    {0, NoIndex, 5, ParityFocusCause::Direct},
    {0, NoIndex, 6, ParityFocusCause::Navigation},
    {0, NoIndex, 6, ParityFocusCause::Navigation},
    {0, NoIndex, 5, ParityFocusCause::Direct},
    {0, NoIndex, 6, ParityFocusCause::Navigation},
    {0, NoIndex, 6, ParityFocusCause::Navigation},
};
inline constexpr StateLine RuleEscapeStates[] = {
    {0, Span<const UserLine>(RuleEscapeUsers + 0, 1), NoIndex},
    {1, Span<const UserLine>(RuleEscapeUsers + 1, 1), NoIndex},
    {2, Span<const UserLine>(RuleEscapeUsers + 2, 1), NoIndex},
    {3, Span<const UserLine>(RuleEscapeUsers + 3, 1), NoIndex},
    {4, Span<const UserLine>(RuleEscapeUsers + 4, 1), NoIndex},
    {5, Span<const UserLine>(RuleEscapeUsers + 5, 1), NoIndex},
    {6, Span<const UserLine>(RuleEscapeUsers + 6, 1), NoIndex},
};
inline constexpr SceneDesc RuleEscapeScene = {"RuleEscape", ParitySuite::Focus, 200.0f, 60.0f, 1.0f, 1.0f, 1, RuleEscapeNodes, RuleEscapeSteps, RuleEscapeLayout, RuleEscapeRecords, RuleEscapeStates};

inline constexpr NodeDesc RuleStopNodes[] = {
    {.id = "root", .type = NodeType::Probe, .parent = NoIndex, .visibility = ParityVisibility::Visible, .probe = {.size = {0.0f, 0.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}},
    {.id = "row", .type = NodeType::HStack, .parent = 0, .visibility = ParityVisibility::Visible, .stack = {.flow = ParityFlow::Inherit}},
    {.id = "group", .type = NodeType::Probe, .parent = 1, .visibility = ParityVisibility::Visible, .probe = {.size = {0.0f, 0.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true, .navigationRule = {ParityNavRule::Escape, ParityNavRule::Stop, ParityNavRule::Escape, ParityNavRule::Escape, ParityNavRule::Stop, ParityNavRule::Escape}, .navigationTarget = {"", "", "", "", "", ""}}, .slot = {.rule = SlotRule::Auto, .weight = 1.0f, .shrink = 1.0f, .minSize = 0.0f, .maxSize = 0.0f, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
    {.id = "inside", .type = NodeType::HStack, .parent = 2, .visibility = ParityVisibility::Visible, .stack = {.flow = ParityFlow::Inherit}},
    {.id = "g1", .type = NodeType::Probe, .parent = 3, .visibility = ParityVisibility::Visible, .probe = {.size = {30.0f, 20.0f}, .focusable = true, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.rule = SlotRule::Auto, .weight = 1.0f, .shrink = 1.0f, .minSize = 0.0f, .maxSize = 0.0f, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
    {.id = "g2", .type = NodeType::Probe, .parent = 3, .visibility = ParityVisibility::Visible, .probe = {.size = {30.0f, 20.0f}, .focusable = true, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.rule = SlotRule::Auto, .weight = 1.0f, .shrink = 1.0f, .minSize = 0.0f, .maxSize = 0.0f, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
    {.id = "out", .type = NodeType::Probe, .parent = 1, .visibility = ParityVisibility::Visible, .probe = {.size = {30.0f, 20.0f}, .focusable = true, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.rule = SlotRule::Auto, .weight = 1.0f, .shrink = 1.0f, .minSize = 0.0f, .maxSize = 0.0f, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
};
inline constexpr StepDesc RuleStopSteps[] = {
    {"enter", StepKind::Move, 190.0f, 50.0f, ParityButton::Left, "", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"focus", StepKind::Focus, 0.0f, 0.0f, ParityButton::Left, "", 4, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"inner", StepKind::KeyDown, 0.0f, 0.0f, ParityButton::Left, "Right", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"innerUp", StepKind::KeyUp, 0.0f, 0.0f, ParityButton::Left, "Right", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"edge", StepKind::KeyDown, 0.0f, 0.0f, ParityButton::Left, "Right", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"edgeUp", StepKind::KeyUp, 0.0f, 0.0f, ParityButton::Left, "Right", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"tab", StepKind::KeyDown, 0.0f, 0.0f, ParityButton::Left, "Tab", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"tabUp", StepKind::KeyUp, 0.0f, 0.0f, ParityButton::Left, "Tab", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
};
inline constexpr LayoutLine RuleStopLayout[] = {
    {0, 0.0f, 0.0f, 200.0f, 60.0f, 1.0f},
    {1, 0.0f, 0.0f, 200.0f, 60.0f, 1.0f},
    {2, 0.0f, 0.0f, 60.0f, 60.0f, 1.0f},
    {3, 0.0f, 0.0f, 60.0f, 60.0f, 1.0f},
    {4, 0.0f, 0.0f, 30.0f, 60.0f, 1.0f},
    {5, 30.0f, 0.0f, 30.0f, 60.0f, 1.0f},
    {6, 60.0f, 0.0f, 30.0f, 60.0f, 1.0f},
};
inline constexpr RecordLine RuleStopRecords[] = {
    {0, 0, ParityEvent::PointerEnter, ParityPhase::Direct, ParityResult::None},
    {0, 0, ParityEvent::PointerMove, ParityPhase::Bubble, ParityResult::Unhandled},
    {1, 4, ParityEvent::FocusReceived, ParityPhase::Direct, ParityResult::None},
    {2, 0, ParityEvent::KeyDown, ParityPhase::Preview, ParityResult::Unhandled},
    {2, 2, ParityEvent::KeyDown, ParityPhase::Preview, ParityResult::Unhandled},
    {2, 4, ParityEvent::KeyDown, ParityPhase::Preview, ParityResult::Unhandled},
    {2, 4, ParityEvent::KeyDown, ParityPhase::Bubble, ParityResult::Handled},
    {2, 4, ParityEvent::Navigation, ParityPhase::Bubble, ParityResult::Escape},
    {2, 2, ParityEvent::Navigation, ParityPhase::Bubble, ParityResult::Stop},
    {2, 4, ParityEvent::FocusLost, ParityPhase::Direct, ParityResult::None},
    {2, 5, ParityEvent::FocusReceived, ParityPhase::Direct, ParityResult::None},
    {3, 5, ParityEvent::KeyUp, ParityPhase::Bubble, ParityResult::Unhandled},
    {3, 2, ParityEvent::KeyUp, ParityPhase::Bubble, ParityResult::Unhandled},
    {3, 0, ParityEvent::KeyUp, ParityPhase::Bubble, ParityResult::Unhandled},
    {4, 0, ParityEvent::KeyDown, ParityPhase::Preview, ParityResult::Unhandled},
    {4, 2, ParityEvent::KeyDown, ParityPhase::Preview, ParityResult::Unhandled},
    {4, 5, ParityEvent::KeyDown, ParityPhase::Preview, ParityResult::Unhandled},
    {4, 5, ParityEvent::KeyDown, ParityPhase::Bubble, ParityResult::Handled},
    {4, 5, ParityEvent::Navigation, ParityPhase::Bubble, ParityResult::Escape},
    {4, 2, ParityEvent::Navigation, ParityPhase::Bubble, ParityResult::Stop},
    {5, 5, ParityEvent::KeyUp, ParityPhase::Bubble, ParityResult::Unhandled},
    {5, 2, ParityEvent::KeyUp, ParityPhase::Bubble, ParityResult::Unhandled},
    {5, 0, ParityEvent::KeyUp, ParityPhase::Bubble, ParityResult::Unhandled},
    {6, 0, ParityEvent::KeyDown, ParityPhase::Preview, ParityResult::Unhandled},
    {6, 2, ParityEvent::KeyDown, ParityPhase::Preview, ParityResult::Unhandled},
    {6, 5, ParityEvent::KeyDown, ParityPhase::Preview, ParityResult::Unhandled},
    {6, 5, ParityEvent::KeyDown, ParityPhase::Bubble, ParityResult::Handled},
    {6, 5, ParityEvent::Navigation, ParityPhase::Bubble, ParityResult::Escape},
    {6, 2, ParityEvent::Navigation, ParityPhase::Bubble, ParityResult::Stop},
    {7, 5, ParityEvent::KeyUp, ParityPhase::Bubble, ParityResult::Unhandled},
    {7, 2, ParityEvent::KeyUp, ParityPhase::Bubble, ParityResult::Unhandled},
    {7, 0, ParityEvent::KeyUp, ParityPhase::Bubble, ParityResult::Unhandled},
};
inline constexpr UserLine RuleStopUsers[] = {
    {0, NoIndex, NoIndex, ParityFocusCause::None},
    {0, NoIndex, 4, ParityFocusCause::Direct},
    {0, NoIndex, 5, ParityFocusCause::Navigation},
    {0, NoIndex, 5, ParityFocusCause::Navigation},
    {0, NoIndex, 5, ParityFocusCause::Navigation},
    {0, NoIndex, 5, ParityFocusCause::Navigation},
    {0, NoIndex, 5, ParityFocusCause::Navigation},
    {0, NoIndex, 5, ParityFocusCause::Navigation},
};
inline constexpr StateLine RuleStopStates[] = {
    {0, Span<const UserLine>(RuleStopUsers + 0, 1), NoIndex},
    {1, Span<const UserLine>(RuleStopUsers + 1, 1), NoIndex},
    {2, Span<const UserLine>(RuleStopUsers + 2, 1), NoIndex},
    {3, Span<const UserLine>(RuleStopUsers + 3, 1), NoIndex},
    {4, Span<const UserLine>(RuleStopUsers + 4, 1), NoIndex},
    {5, Span<const UserLine>(RuleStopUsers + 5, 1), NoIndex},
    {6, Span<const UserLine>(RuleStopUsers + 6, 1), NoIndex},
    {7, Span<const UserLine>(RuleStopUsers + 7, 1), NoIndex},
};
inline constexpr SceneDesc RuleStopScene = {"RuleStop", ParitySuite::Focus, 200.0f, 60.0f, 1.0f, 1.0f, 1, RuleStopNodes, RuleStopSteps, RuleStopLayout, RuleStopRecords, RuleStopStates};

inline constexpr NodeDesc RuleWrapNodes[] = {
    {.id = "root", .type = NodeType::Probe, .parent = NoIndex, .visibility = ParityVisibility::Visible, .probe = {.size = {0.0f, 0.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}},
    {.id = "row", .type = NodeType::HStack, .parent = 0, .visibility = ParityVisibility::Visible, .stack = {.flow = ParityFlow::Inherit}},
    {.id = "group", .type = NodeType::Probe, .parent = 1, .visibility = ParityVisibility::Visible, .probe = {.size = {0.0f, 0.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true, .navigationRule = {ParityNavRule::Escape, ParityNavRule::Wrap, ParityNavRule::Escape, ParityNavRule::Escape, ParityNavRule::Wrap, ParityNavRule::Escape}, .navigationTarget = {"", "", "", "", "", ""}}, .slot = {.rule = SlotRule::Auto, .weight = 1.0f, .shrink = 1.0f, .minSize = 0.0f, .maxSize = 0.0f, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
    {.id = "inside", .type = NodeType::HStack, .parent = 2, .visibility = ParityVisibility::Visible, .stack = {.flow = ParityFlow::Inherit}},
    {.id = "g1", .type = NodeType::Probe, .parent = 3, .visibility = ParityVisibility::Visible, .probe = {.size = {30.0f, 20.0f}, .focusable = true, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.rule = SlotRule::Auto, .weight = 1.0f, .shrink = 1.0f, .minSize = 0.0f, .maxSize = 0.0f, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
    {.id = "g2", .type = NodeType::Probe, .parent = 3, .visibility = ParityVisibility::Visible, .probe = {.size = {30.0f, 20.0f}, .focusable = true, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.rule = SlotRule::Auto, .weight = 1.0f, .shrink = 1.0f, .minSize = 0.0f, .maxSize = 0.0f, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
    {.id = "out", .type = NodeType::Probe, .parent = 1, .visibility = ParityVisibility::Visible, .probe = {.size = {30.0f, 20.0f}, .focusable = true, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.rule = SlotRule::Auto, .weight = 1.0f, .shrink = 1.0f, .minSize = 0.0f, .maxSize = 0.0f, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
};
inline constexpr StepDesc RuleWrapSteps[] = {
    {"enter", StepKind::Move, 190.0f, 50.0f, ParityButton::Left, "", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"focus", StepKind::Focus, 0.0f, 0.0f, ParityButton::Left, "", 5, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"edge", StepKind::KeyDown, 0.0f, 0.0f, ParityButton::Left, "Right", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"edgeUp", StepKind::KeyUp, 0.0f, 0.0f, ParityButton::Left, "Right", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"refocus", StepKind::Focus, 0.0f, 0.0f, ParityButton::Left, "", 5, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"tab", StepKind::KeyDown, 0.0f, 0.0f, ParityButton::Left, "Tab", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"tabUp", StepKind::KeyUp, 0.0f, 0.0f, ParityButton::Left, "Tab", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
};
inline constexpr LayoutLine RuleWrapLayout[] = {
    {0, 0.0f, 0.0f, 200.0f, 60.0f, 1.0f},
    {1, 0.0f, 0.0f, 200.0f, 60.0f, 1.0f},
    {2, 0.0f, 0.0f, 60.0f, 60.0f, 1.0f},
    {3, 0.0f, 0.0f, 60.0f, 60.0f, 1.0f},
    {4, 0.0f, 0.0f, 30.0f, 60.0f, 1.0f},
    {5, 30.0f, 0.0f, 30.0f, 60.0f, 1.0f},
    {6, 60.0f, 0.0f, 30.0f, 60.0f, 1.0f},
};
inline constexpr RecordLine RuleWrapRecords[] = {
    {0, 0, ParityEvent::PointerEnter, ParityPhase::Direct, ParityResult::None},
    {0, 0, ParityEvent::PointerMove, ParityPhase::Bubble, ParityResult::Unhandled},
    {1, 5, ParityEvent::FocusReceived, ParityPhase::Direct, ParityResult::None},
    {2, 0, ParityEvent::KeyDown, ParityPhase::Preview, ParityResult::Unhandled},
    {2, 2, ParityEvent::KeyDown, ParityPhase::Preview, ParityResult::Unhandled},
    {2, 5, ParityEvent::KeyDown, ParityPhase::Preview, ParityResult::Unhandled},
    {2, 5, ParityEvent::KeyDown, ParityPhase::Bubble, ParityResult::Handled},
    {2, 5, ParityEvent::Navigation, ParityPhase::Bubble, ParityResult::Escape},
    {2, 2, ParityEvent::Navigation, ParityPhase::Bubble, ParityResult::Wrap},
    {2, 5, ParityEvent::FocusLost, ParityPhase::Direct, ParityResult::None},
    {2, 4, ParityEvent::FocusReceived, ParityPhase::Direct, ParityResult::None},
    {3, 4, ParityEvent::KeyUp, ParityPhase::Bubble, ParityResult::Unhandled},
    {3, 2, ParityEvent::KeyUp, ParityPhase::Bubble, ParityResult::Unhandled},
    {3, 0, ParityEvent::KeyUp, ParityPhase::Bubble, ParityResult::Unhandled},
    {4, 4, ParityEvent::FocusLost, ParityPhase::Direct, ParityResult::None},
    {4, 5, ParityEvent::FocusReceived, ParityPhase::Direct, ParityResult::None},
    {5, 0, ParityEvent::KeyDown, ParityPhase::Preview, ParityResult::Unhandled},
    {5, 2, ParityEvent::KeyDown, ParityPhase::Preview, ParityResult::Unhandled},
    {5, 5, ParityEvent::KeyDown, ParityPhase::Preview, ParityResult::Unhandled},
    {5, 5, ParityEvent::KeyDown, ParityPhase::Bubble, ParityResult::Handled},
    {5, 5, ParityEvent::Navigation, ParityPhase::Bubble, ParityResult::Escape},
    {5, 2, ParityEvent::Navigation, ParityPhase::Bubble, ParityResult::Wrap},
    {5, 5, ParityEvent::FocusLost, ParityPhase::Direct, ParityResult::None},
    {5, 4, ParityEvent::FocusReceived, ParityPhase::Direct, ParityResult::None},
    {6, 4, ParityEvent::KeyUp, ParityPhase::Bubble, ParityResult::Unhandled},
    {6, 2, ParityEvent::KeyUp, ParityPhase::Bubble, ParityResult::Unhandled},
    {6, 0, ParityEvent::KeyUp, ParityPhase::Bubble, ParityResult::Unhandled},
};
inline constexpr UserLine RuleWrapUsers[] = {
    {0, NoIndex, NoIndex, ParityFocusCause::None},
    {0, NoIndex, 5, ParityFocusCause::Direct},
    {0, NoIndex, 4, ParityFocusCause::Navigation},
    {0, NoIndex, 4, ParityFocusCause::Navigation},
    {0, NoIndex, 5, ParityFocusCause::Direct},
    {0, NoIndex, 4, ParityFocusCause::Navigation},
    {0, NoIndex, 4, ParityFocusCause::Navigation},
};
inline constexpr StateLine RuleWrapStates[] = {
    {0, Span<const UserLine>(RuleWrapUsers + 0, 1), NoIndex},
    {1, Span<const UserLine>(RuleWrapUsers + 1, 1), NoIndex},
    {2, Span<const UserLine>(RuleWrapUsers + 2, 1), NoIndex},
    {3, Span<const UserLine>(RuleWrapUsers + 3, 1), NoIndex},
    {4, Span<const UserLine>(RuleWrapUsers + 4, 1), NoIndex},
    {5, Span<const UserLine>(RuleWrapUsers + 5, 1), NoIndex},
    {6, Span<const UserLine>(RuleWrapUsers + 6, 1), NoIndex},
};
inline constexpr SceneDesc RuleWrapScene = {"RuleWrap", ParitySuite::Focus, 200.0f, 60.0f, 1.0f, 1.0f, 1, RuleWrapNodes, RuleWrapSteps, RuleWrapLayout, RuleWrapRecords, RuleWrapStates};

inline constexpr NodeDesc RuleExplicitNodes[] = {
    {.id = "root", .type = NodeType::Probe, .parent = NoIndex, .visibility = ParityVisibility::Visible, .probe = {.size = {0.0f, 0.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}},
    {.id = "row", .type = NodeType::HStack, .parent = 0, .visibility = ParityVisibility::Visible, .stack = {.flow = ParityFlow::Inherit}},
    {.id = "g1", .type = NodeType::Probe, .parent = 1, .visibility = ParityVisibility::Visible, .probe = {.size = {30.0f, 20.0f}, .focusable = true, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true, .navigationRule = {ParityNavRule::Explicit, ParityNavRule::Explicit, ParityNavRule::Escape, ParityNavRule::Escape, ParityNavRule::Explicit, ParityNavRule::Escape}, .navigationTarget = {"plain", "out", "", "", "out", ""}}, .slot = {.rule = SlotRule::Auto, .weight = 1.0f, .shrink = 1.0f, .minSize = 0.0f, .maxSize = 0.0f, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
    {.id = "g2", .type = NodeType::Probe, .parent = 1, .visibility = ParityVisibility::Visible, .probe = {.size = {30.0f, 20.0f}, .focusable = true, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.rule = SlotRule::Auto, .weight = 1.0f, .shrink = 1.0f, .minSize = 0.0f, .maxSize = 0.0f, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
    {.id = "out", .type = NodeType::Probe, .parent = 1, .visibility = ParityVisibility::Visible, .probe = {.size = {30.0f, 20.0f}, .focusable = true, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.rule = SlotRule::Auto, .weight = 1.0f, .shrink = 1.0f, .minSize = 0.0f, .maxSize = 0.0f, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
    {.id = "plain", .type = NodeType::Probe, .parent = 1, .visibility = ParityVisibility::Visible, .probe = {.size = {30.0f, 20.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.rule = SlotRule::Auto, .weight = 1.0f, .shrink = 1.0f, .minSize = 0.0f, .maxSize = 0.0f, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
};
inline constexpr StepDesc RuleExplicitSteps[] = {
    {"enter", StepKind::Move, 190.0f, 50.0f, ParityButton::Left, "", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"focus", StepKind::Focus, 0.0f, 0.0f, ParityButton::Left, "", 2, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"toPlain", StepKind::KeyDown, 0.0f, 0.0f, ParityButton::Left, "Left", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"toPlainUp", StepKind::KeyUp, 0.0f, 0.0f, ParityButton::Left, "Left", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"toOut", StepKind::KeyDown, 0.0f, 0.0f, ParityButton::Left, "Right", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"toOutUp", StepKind::KeyUp, 0.0f, 0.0f, ParityButton::Left, "Right", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"refocus", StepKind::Focus, 0.0f, 0.0f, ParityButton::Left, "", 2, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"tab", StepKind::KeyDown, 0.0f, 0.0f, ParityButton::Left, "Tab", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"tabUp", StepKind::KeyUp, 0.0f, 0.0f, ParityButton::Left, "Tab", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
};
inline constexpr LayoutLine RuleExplicitLayout[] = {
    {0, 0.0f, 0.0f, 200.0f, 60.0f, 1.0f},
    {1, 0.0f, 0.0f, 200.0f, 60.0f, 1.0f},
    {2, 0.0f, 0.0f, 30.0f, 60.0f, 1.0f},
    {3, 30.0f, 0.0f, 30.0f, 60.0f, 1.0f},
    {4, 60.0f, 0.0f, 30.0f, 60.0f, 1.0f},
    {5, 90.0f, 0.0f, 30.0f, 60.0f, 1.0f},
};
inline constexpr RecordLine RuleExplicitRecords[] = {
    {0, 0, ParityEvent::PointerEnter, ParityPhase::Direct, ParityResult::None},
    {0, 0, ParityEvent::PointerMove, ParityPhase::Bubble, ParityResult::Unhandled},
    {1, 2, ParityEvent::FocusReceived, ParityPhase::Direct, ParityResult::None},
    {2, 0, ParityEvent::KeyDown, ParityPhase::Preview, ParityResult::Unhandled},
    {2, 2, ParityEvent::KeyDown, ParityPhase::Preview, ParityResult::Unhandled},
    {2, 2, ParityEvent::KeyDown, ParityPhase::Bubble, ParityResult::Handled},
    {2, 2, ParityEvent::Navigation, ParityPhase::Bubble, ParityResult::Explicit},
    {3, 2, ParityEvent::KeyUp, ParityPhase::Bubble, ParityResult::Unhandled},
    {3, 0, ParityEvent::KeyUp, ParityPhase::Bubble, ParityResult::Unhandled},
    {4, 0, ParityEvent::KeyDown, ParityPhase::Preview, ParityResult::Unhandled},
    {4, 2, ParityEvent::KeyDown, ParityPhase::Preview, ParityResult::Unhandled},
    {4, 2, ParityEvent::KeyDown, ParityPhase::Bubble, ParityResult::Handled},
    {4, 2, ParityEvent::Navigation, ParityPhase::Bubble, ParityResult::Explicit},
    {4, 2, ParityEvent::FocusLost, ParityPhase::Direct, ParityResult::None},
    {4, 4, ParityEvent::FocusReceived, ParityPhase::Direct, ParityResult::None},
    {5, 4, ParityEvent::KeyUp, ParityPhase::Bubble, ParityResult::Unhandled},
    {5, 0, ParityEvent::KeyUp, ParityPhase::Bubble, ParityResult::Unhandled},
    {6, 4, ParityEvent::FocusLost, ParityPhase::Direct, ParityResult::None},
    {6, 2, ParityEvent::FocusReceived, ParityPhase::Direct, ParityResult::None},
    {7, 0, ParityEvent::KeyDown, ParityPhase::Preview, ParityResult::Unhandled},
    {7, 2, ParityEvent::KeyDown, ParityPhase::Preview, ParityResult::Unhandled},
    {7, 2, ParityEvent::KeyDown, ParityPhase::Bubble, ParityResult::Handled},
    {7, 2, ParityEvent::Navigation, ParityPhase::Bubble, ParityResult::Explicit},
    {7, 2, ParityEvent::FocusLost, ParityPhase::Direct, ParityResult::None},
    {7, 4, ParityEvent::FocusReceived, ParityPhase::Direct, ParityResult::None},
    {8, 4, ParityEvent::KeyUp, ParityPhase::Bubble, ParityResult::Unhandled},
    {8, 0, ParityEvent::KeyUp, ParityPhase::Bubble, ParityResult::Unhandled},
};
inline constexpr UserLine RuleExplicitUsers[] = {
    {0, NoIndex, NoIndex, ParityFocusCause::None},
    {0, NoIndex, 2, ParityFocusCause::Direct},
    {0, NoIndex, 2, ParityFocusCause::Direct},
    {0, NoIndex, 2, ParityFocusCause::Direct},
    {0, NoIndex, 4, ParityFocusCause::Navigation},
    {0, NoIndex, 4, ParityFocusCause::Navigation},
    {0, NoIndex, 2, ParityFocusCause::Direct},
    {0, NoIndex, 4, ParityFocusCause::Navigation},
    {0, NoIndex, 4, ParityFocusCause::Navigation},
};
inline constexpr StateLine RuleExplicitStates[] = {
    {0, Span<const UserLine>(RuleExplicitUsers + 0, 1), NoIndex},
    {1, Span<const UserLine>(RuleExplicitUsers + 1, 1), NoIndex},
    {2, Span<const UserLine>(RuleExplicitUsers + 2, 1), NoIndex},
    {3, Span<const UserLine>(RuleExplicitUsers + 3, 1), NoIndex},
    {4, Span<const UserLine>(RuleExplicitUsers + 4, 1), NoIndex},
    {5, Span<const UserLine>(RuleExplicitUsers + 5, 1), NoIndex},
    {6, Span<const UserLine>(RuleExplicitUsers + 6, 1), NoIndex},
    {7, Span<const UserLine>(RuleExplicitUsers + 7, 1), NoIndex},
    {8, Span<const UserLine>(RuleExplicitUsers + 8, 1), NoIndex},
};
inline constexpr SceneDesc RuleExplicitScene = {"RuleExplicit", ParitySuite::Focus, 200.0f, 60.0f, 1.0f, 1.0f, 1, RuleExplicitNodes, RuleExplicitSteps, RuleExplicitLayout, RuleExplicitRecords, RuleExplicitStates};

inline constexpr NodeDesc RuleCustomNodes[] = {
    {.id = "root", .type = NodeType::Probe, .parent = NoIndex, .visibility = ParityVisibility::Visible, .probe = {.size = {0.0f, 0.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}},
    {.id = "row", .type = NodeType::HStack, .parent = 0, .visibility = ParityVisibility::Visible, .stack = {.flow = ParityFlow::Inherit}},
    {.id = "g1", .type = NodeType::Probe, .parent = 1, .visibility = ParityVisibility::Visible, .probe = {.size = {30.0f, 20.0f}, .focusable = true, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true, .navigationRule = {ParityNavRule::Custom, ParityNavRule::Custom, ParityNavRule::Escape, ParityNavRule::Escape, ParityNavRule::Custom, ParityNavRule::Escape}, .navigationTarget = {"plain", "out", "", "", "out", ""}}, .slot = {.rule = SlotRule::Auto, .weight = 1.0f, .shrink = 1.0f, .minSize = 0.0f, .maxSize = 0.0f, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
    {.id = "g2", .type = NodeType::Probe, .parent = 1, .visibility = ParityVisibility::Visible, .probe = {.size = {30.0f, 20.0f}, .focusable = true, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.rule = SlotRule::Auto, .weight = 1.0f, .shrink = 1.0f, .minSize = 0.0f, .maxSize = 0.0f, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
    {.id = "out", .type = NodeType::Probe, .parent = 1, .visibility = ParityVisibility::Visible, .probe = {.size = {30.0f, 20.0f}, .focusable = true, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.rule = SlotRule::Auto, .weight = 1.0f, .shrink = 1.0f, .minSize = 0.0f, .maxSize = 0.0f, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
    {.id = "plain", .type = NodeType::Probe, .parent = 1, .visibility = ParityVisibility::Visible, .probe = {.size = {30.0f, 20.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.rule = SlotRule::Auto, .weight = 1.0f, .shrink = 1.0f, .minSize = 0.0f, .maxSize = 0.0f, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
};
inline constexpr StepDesc RuleCustomSteps[] = {
    {"enter", StepKind::Move, 190.0f, 50.0f, ParityButton::Left, "", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"focus", StepKind::Focus, 0.0f, 0.0f, ParityButton::Left, "", 2, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"right", StepKind::KeyDown, 0.0f, 0.0f, ParityButton::Left, "Right", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"rightUp", StepKind::KeyUp, 0.0f, 0.0f, ParityButton::Left, "Right", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"refocus", StepKind::Focus, 0.0f, 0.0f, ParityButton::Left, "", 2, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"tab", StepKind::KeyDown, 0.0f, 0.0f, ParityButton::Left, "Tab", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"tabUp", StepKind::KeyUp, 0.0f, 0.0f, ParityButton::Left, "Tab", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"refocus2", StepKind::Focus, 0.0f, 0.0f, ParityButton::Left, "", 2, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"toPlain", StepKind::KeyDown, 0.0f, 0.0f, ParityButton::Left, "Left", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"toPlainUp", StepKind::KeyUp, 0.0f, 0.0f, ParityButton::Left, "Left", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
};
inline constexpr LayoutLine RuleCustomLayout[] = {
    {0, 0.0f, 0.0f, 200.0f, 60.0f, 1.0f},
    {1, 0.0f, 0.0f, 200.0f, 60.0f, 1.0f},
    {2, 0.0f, 0.0f, 30.0f, 60.0f, 1.0f},
    {3, 30.0f, 0.0f, 30.0f, 60.0f, 1.0f},
    {4, 60.0f, 0.0f, 30.0f, 60.0f, 1.0f},
    {5, 90.0f, 0.0f, 30.0f, 60.0f, 1.0f},
};
inline constexpr RecordLine RuleCustomRecords[] = {
    {0, 0, ParityEvent::PointerEnter, ParityPhase::Direct, ParityResult::None},
    {0, 0, ParityEvent::PointerMove, ParityPhase::Bubble, ParityResult::Unhandled},
    {1, 2, ParityEvent::FocusReceived, ParityPhase::Direct, ParityResult::None},
    {2, 0, ParityEvent::KeyDown, ParityPhase::Preview, ParityResult::Unhandled},
    {2, 2, ParityEvent::KeyDown, ParityPhase::Preview, ParityResult::Unhandled},
    {2, 2, ParityEvent::KeyDown, ParityPhase::Bubble, ParityResult::Handled},
    {2, 2, ParityEvent::Navigation, ParityPhase::Bubble, ParityResult::Custom},
    {2, 2, ParityEvent::FocusLost, ParityPhase::Direct, ParityResult::None},
    {2, 4, ParityEvent::FocusReceived, ParityPhase::Direct, ParityResult::None},
    {3, 4, ParityEvent::KeyUp, ParityPhase::Bubble, ParityResult::Unhandled},
    {3, 0, ParityEvent::KeyUp, ParityPhase::Bubble, ParityResult::Unhandled},
    {4, 4, ParityEvent::FocusLost, ParityPhase::Direct, ParityResult::None},
    {4, 2, ParityEvent::FocusReceived, ParityPhase::Direct, ParityResult::None},
    {5, 0, ParityEvent::KeyDown, ParityPhase::Preview, ParityResult::Unhandled},
    {5, 2, ParityEvent::KeyDown, ParityPhase::Preview, ParityResult::Unhandled},
    {5, 2, ParityEvent::KeyDown, ParityPhase::Bubble, ParityResult::Handled},
    {5, 2, ParityEvent::Navigation, ParityPhase::Bubble, ParityResult::Custom},
    {5, 2, ParityEvent::FocusLost, ParityPhase::Direct, ParityResult::None},
    {5, 4, ParityEvent::FocusReceived, ParityPhase::Direct, ParityResult::None},
    {6, 4, ParityEvent::KeyUp, ParityPhase::Bubble, ParityResult::Unhandled},
    {6, 0, ParityEvent::KeyUp, ParityPhase::Bubble, ParityResult::Unhandled},
    {7, 4, ParityEvent::FocusLost, ParityPhase::Direct, ParityResult::None},
    {7, 2, ParityEvent::FocusReceived, ParityPhase::Direct, ParityResult::None},
    {8, 0, ParityEvent::KeyDown, ParityPhase::Preview, ParityResult::Unhandled},
    {8, 2, ParityEvent::KeyDown, ParityPhase::Preview, ParityResult::Unhandled},
    {8, 2, ParityEvent::KeyDown, ParityPhase::Bubble, ParityResult::Handled},
    {8, 2, ParityEvent::Navigation, ParityPhase::Bubble, ParityResult::Custom},
    {8, 2, ParityEvent::FocusLost, ParityPhase::Direct, ParityResult::None},
};
inline constexpr UserLine RuleCustomUsers[] = {
    {0, NoIndex, NoIndex, ParityFocusCause::None},
    {0, NoIndex, 2, ParityFocusCause::Direct},
    {0, NoIndex, 4, ParityFocusCause::Navigation},
    {0, NoIndex, 4, ParityFocusCause::Navigation},
    {0, NoIndex, 2, ParityFocusCause::Direct},
    {0, NoIndex, 4, ParityFocusCause::Navigation},
    {0, NoIndex, 4, ParityFocusCause::Navigation},
    {0, NoIndex, 2, ParityFocusCause::Direct},
    {0, NoIndex, WindowIndex, ParityFocusCause::Navigation},
    {0, NoIndex, WindowIndex, ParityFocusCause::Navigation},
};
inline constexpr StateLine RuleCustomStates[] = {
    {0, Span<const UserLine>(RuleCustomUsers + 0, 1), NoIndex},
    {1, Span<const UserLine>(RuleCustomUsers + 1, 1), NoIndex},
    {2, Span<const UserLine>(RuleCustomUsers + 2, 1), NoIndex},
    {3, Span<const UserLine>(RuleCustomUsers + 3, 1), NoIndex},
    {4, Span<const UserLine>(RuleCustomUsers + 4, 1), NoIndex},
    {5, Span<const UserLine>(RuleCustomUsers + 5, 1), NoIndex},
    {6, Span<const UserLine>(RuleCustomUsers + 6, 1), NoIndex},
    {7, Span<const UserLine>(RuleCustomUsers + 7, 1), NoIndex},
    {8, Span<const UserLine>(RuleCustomUsers + 8, 1), NoIndex},
    {9, Span<const UserLine>(RuleCustomUsers + 9, 1), NoIndex},
};
inline constexpr SceneDesc RuleCustomScene = {"RuleCustom", ParitySuite::Focus, 200.0f, 60.0f, 1.0f, 1.0f, 1, RuleCustomNodes, RuleCustomSteps, RuleCustomLayout, RuleCustomRecords, RuleCustomStates};

inline constexpr NodeDesc RuleCustomBoundaryNodes[] = {
    {.id = "root", .type = NodeType::Probe, .parent = NoIndex, .visibility = ParityVisibility::Visible, .probe = {.size = {0.0f, 0.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}},
    {.id = "row", .type = NodeType::HStack, .parent = 0, .visibility = ParityVisibility::Visible, .stack = {.flow = ParityFlow::Inherit}},
    {.id = "group", .type = NodeType::Probe, .parent = 1, .visibility = ParityVisibility::Visible, .probe = {.size = {0.0f, 0.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true, .navigationRule = {ParityNavRule::Escape, ParityNavRule::CustomBoundary, ParityNavRule::Escape, ParityNavRule::Escape, ParityNavRule::CustomBoundary, ParityNavRule::Escape}, .navigationTarget = {"", "far", "", "", "far", ""}}, .slot = {.rule = SlotRule::Auto, .weight = 1.0f, .shrink = 1.0f, .minSize = 0.0f, .maxSize = 0.0f, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
    {.id = "inside", .type = NodeType::HStack, .parent = 2, .visibility = ParityVisibility::Visible, .stack = {.flow = ParityFlow::Inherit}},
    {.id = "g1", .type = NodeType::Probe, .parent = 3, .visibility = ParityVisibility::Visible, .probe = {.size = {30.0f, 20.0f}, .focusable = true, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.rule = SlotRule::Auto, .weight = 1.0f, .shrink = 1.0f, .minSize = 0.0f, .maxSize = 0.0f, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
    {.id = "g2", .type = NodeType::Probe, .parent = 3, .visibility = ParityVisibility::Visible, .probe = {.size = {30.0f, 20.0f}, .focusable = true, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.rule = SlotRule::Auto, .weight = 1.0f, .shrink = 1.0f, .minSize = 0.0f, .maxSize = 0.0f, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
    {.id = "out", .type = NodeType::Probe, .parent = 1, .visibility = ParityVisibility::Visible, .probe = {.size = {30.0f, 20.0f}, .focusable = true, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.rule = SlotRule::Auto, .weight = 1.0f, .shrink = 1.0f, .minSize = 0.0f, .maxSize = 0.0f, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
    {.id = "far", .type = NodeType::Probe, .parent = 1, .visibility = ParityVisibility::Visible, .probe = {.size = {30.0f, 20.0f}, .focusable = true, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.rule = SlotRule::Auto, .weight = 1.0f, .shrink = 1.0f, .minSize = 0.0f, .maxSize = 0.0f, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
};
inline constexpr StepDesc RuleCustomBoundarySteps[] = {
    {"enter", StepKind::Move, 190.0f, 50.0f, ParityButton::Left, "", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"focus", StepKind::Focus, 0.0f, 0.0f, ParityButton::Left, "", 4, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"inner", StepKind::KeyDown, 0.0f, 0.0f, ParityButton::Left, "Right", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"innerUp", StepKind::KeyUp, 0.0f, 0.0f, ParityButton::Left, "Right", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"edge", StepKind::KeyDown, 0.0f, 0.0f, ParityButton::Left, "Right", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"edgeUp", StepKind::KeyUp, 0.0f, 0.0f, ParityButton::Left, "Right", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"refocus", StepKind::Focus, 0.0f, 0.0f, ParityButton::Left, "", 5, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"tab", StepKind::KeyDown, 0.0f, 0.0f, ParityButton::Left, "Tab", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"tabUp", StepKind::KeyUp, 0.0f, 0.0f, ParityButton::Left, "Tab", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
};
inline constexpr LayoutLine RuleCustomBoundaryLayout[] = {
    {0, 0.0f, 0.0f, 200.0f, 60.0f, 1.0f},
    {1, 0.0f, 0.0f, 200.0f, 60.0f, 1.0f},
    {2, 0.0f, 0.0f, 60.0f, 60.0f, 1.0f},
    {3, 0.0f, 0.0f, 60.0f, 60.0f, 1.0f},
    {4, 0.0f, 0.0f, 30.0f, 60.0f, 1.0f},
    {5, 30.0f, 0.0f, 30.0f, 60.0f, 1.0f},
    {6, 60.0f, 0.0f, 30.0f, 60.0f, 1.0f},
    {7, 90.0f, 0.0f, 30.0f, 60.0f, 1.0f},
};
inline constexpr RecordLine RuleCustomBoundaryRecords[] = {
    {0, 0, ParityEvent::PointerEnter, ParityPhase::Direct, ParityResult::None},
    {0, 0, ParityEvent::PointerMove, ParityPhase::Bubble, ParityResult::Unhandled},
    {1, 4, ParityEvent::FocusReceived, ParityPhase::Direct, ParityResult::None},
    {2, 0, ParityEvent::KeyDown, ParityPhase::Preview, ParityResult::Unhandled},
    {2, 2, ParityEvent::KeyDown, ParityPhase::Preview, ParityResult::Unhandled},
    {2, 4, ParityEvent::KeyDown, ParityPhase::Preview, ParityResult::Unhandled},
    {2, 4, ParityEvent::KeyDown, ParityPhase::Bubble, ParityResult::Handled},
    {2, 4, ParityEvent::Navigation, ParityPhase::Bubble, ParityResult::Escape},
    {2, 2, ParityEvent::Navigation, ParityPhase::Bubble, ParityResult::CustomBoundary},
    {2, 4, ParityEvent::FocusLost, ParityPhase::Direct, ParityResult::None},
    {2, 5, ParityEvent::FocusReceived, ParityPhase::Direct, ParityResult::None},
    {3, 5, ParityEvent::KeyUp, ParityPhase::Bubble, ParityResult::Unhandled},
    {3, 2, ParityEvent::KeyUp, ParityPhase::Bubble, ParityResult::Unhandled},
    {3, 0, ParityEvent::KeyUp, ParityPhase::Bubble, ParityResult::Unhandled},
    {4, 0, ParityEvent::KeyDown, ParityPhase::Preview, ParityResult::Unhandled},
    {4, 2, ParityEvent::KeyDown, ParityPhase::Preview, ParityResult::Unhandled},
    {4, 5, ParityEvent::KeyDown, ParityPhase::Preview, ParityResult::Unhandled},
    {4, 5, ParityEvent::KeyDown, ParityPhase::Bubble, ParityResult::Handled},
    {4, 5, ParityEvent::Navigation, ParityPhase::Bubble, ParityResult::Escape},
    {4, 2, ParityEvent::Navigation, ParityPhase::Bubble, ParityResult::CustomBoundary},
    {4, 5, ParityEvent::FocusLost, ParityPhase::Direct, ParityResult::None},
    {4, 7, ParityEvent::FocusReceived, ParityPhase::Direct, ParityResult::None},
    {5, 7, ParityEvent::KeyUp, ParityPhase::Bubble, ParityResult::Unhandled},
    {5, 0, ParityEvent::KeyUp, ParityPhase::Bubble, ParityResult::Unhandled},
    {6, 7, ParityEvent::FocusLost, ParityPhase::Direct, ParityResult::None},
    {6, 5, ParityEvent::FocusReceived, ParityPhase::Direct, ParityResult::None},
    {7, 0, ParityEvent::KeyDown, ParityPhase::Preview, ParityResult::Unhandled},
    {7, 2, ParityEvent::KeyDown, ParityPhase::Preview, ParityResult::Unhandled},
    {7, 5, ParityEvent::KeyDown, ParityPhase::Preview, ParityResult::Unhandled},
    {7, 5, ParityEvent::KeyDown, ParityPhase::Bubble, ParityResult::Handled},
    {7, 5, ParityEvent::Navigation, ParityPhase::Bubble, ParityResult::Escape},
    {7, 2, ParityEvent::Navigation, ParityPhase::Bubble, ParityResult::CustomBoundary},
    {7, 5, ParityEvent::FocusLost, ParityPhase::Direct, ParityResult::None},
    {7, 6, ParityEvent::FocusReceived, ParityPhase::Direct, ParityResult::None},
    {8, 6, ParityEvent::KeyUp, ParityPhase::Bubble, ParityResult::Unhandled},
    {8, 0, ParityEvent::KeyUp, ParityPhase::Bubble, ParityResult::Unhandled},
};
inline constexpr UserLine RuleCustomBoundaryUsers[] = {
    {0, NoIndex, NoIndex, ParityFocusCause::None},
    {0, NoIndex, 4, ParityFocusCause::Direct},
    {0, NoIndex, 5, ParityFocusCause::Navigation},
    {0, NoIndex, 5, ParityFocusCause::Navigation},
    {0, NoIndex, 7, ParityFocusCause::Navigation},
    {0, NoIndex, 7, ParityFocusCause::Navigation},
    {0, NoIndex, 5, ParityFocusCause::Direct},
    {0, NoIndex, 6, ParityFocusCause::Navigation},
    {0, NoIndex, 6, ParityFocusCause::Navigation},
};
inline constexpr StateLine RuleCustomBoundaryStates[] = {
    {0, Span<const UserLine>(RuleCustomBoundaryUsers + 0, 1), NoIndex},
    {1, Span<const UserLine>(RuleCustomBoundaryUsers + 1, 1), NoIndex},
    {2, Span<const UserLine>(RuleCustomBoundaryUsers + 2, 1), NoIndex},
    {3, Span<const UserLine>(RuleCustomBoundaryUsers + 3, 1), NoIndex},
    {4, Span<const UserLine>(RuleCustomBoundaryUsers + 4, 1), NoIndex},
    {5, Span<const UserLine>(RuleCustomBoundaryUsers + 5, 1), NoIndex},
    {6, Span<const UserLine>(RuleCustomBoundaryUsers + 6, 1), NoIndex},
    {7, Span<const UserLine>(RuleCustomBoundaryUsers + 7, 1), NoIndex},
    {8, Span<const UserLine>(RuleCustomBoundaryUsers + 8, 1), NoIndex},
};
inline constexpr SceneDesc RuleCustomBoundaryScene = {"RuleCustomBoundary", ParitySuite::Focus, 200.0f, 60.0f, 1.0f, 1.0f, 1, RuleCustomBoundaryNodes, RuleCustomBoundarySteps, RuleCustomBoundaryLayout, RuleCustomBoundaryRecords, RuleCustomBoundaryStates};

inline constexpr NodeDesc WindowFocusTabNodes[] = {
    {.id = "root", .type = NodeType::Probe, .parent = NoIndex, .visibility = ParityVisibility::Visible, .probe = {.size = {0.0f, 0.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}},
    {.id = "row", .type = NodeType::HStack, .parent = 0, .visibility = ParityVisibility::Visible, .stack = {.flow = ParityFlow::Inherit}},
    {.id = "a", .type = NodeType::Probe, .parent = 1, .visibility = ParityVisibility::Visible, .probe = {.size = {30.0f, 20.0f}, .focusable = true, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.rule = SlotRule::Auto, .weight = 1.0f, .shrink = 1.0f, .minSize = 0.0f, .maxSize = 0.0f, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
    {.id = "b", .type = NodeType::Probe, .parent = 1, .visibility = ParityVisibility::Visible, .probe = {.size = {30.0f, 20.0f}, .focusable = true, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.rule = SlotRule::Auto, .weight = 1.0f, .shrink = 1.0f, .minSize = 0.0f, .maxSize = 0.0f, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
};
inline constexpr StepDesc WindowFocusTabSteps[] = {
    {"enter", StepKind::Move, 190.0f, 50.0f, ParityButton::Left, "", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"press1", StepKind::Down, 190.0f, 50.0f, ParityButton::Left, "", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"release1", StepKind::Up, 190.0f, 50.0f, ParityButton::Left, "", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"tab", StepKind::KeyDown, 0.0f, 0.0f, ParityButton::Left, "Tab", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"tabUp", StepKind::KeyUp, 0.0f, 0.0f, ParityButton::Left, "Tab", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
};
inline constexpr LayoutLine WindowFocusTabLayout[] = {
    {0, 0.0f, 0.0f, 200.0f, 60.0f, 1.0f},
    {1, 0.0f, 0.0f, 200.0f, 60.0f, 1.0f},
    {2, 0.0f, 0.0f, 30.0f, 60.0f, 1.0f},
    {3, 30.0f, 0.0f, 30.0f, 60.0f, 1.0f},
};
inline constexpr RecordLine WindowFocusTabRecords[] = {
    {0, 0, ParityEvent::PointerEnter, ParityPhase::Direct, ParityResult::None},
    {0, 0, ParityEvent::PointerMove, ParityPhase::Bubble, ParityResult::Unhandled},
    {1, 0, ParityEvent::PointerDown, ParityPhase::Preview, ParityResult::Unhandled},
    {1, 0, ParityEvent::PointerDown, ParityPhase::Bubble, ParityResult::Unhandled},
    {2, 0, ParityEvent::PointerUp, ParityPhase::Bubble, ParityResult::Unhandled},
    {3, 2, ParityEvent::FocusReceived, ParityPhase::Direct, ParityResult::None},
    {4, 2, ParityEvent::KeyUp, ParityPhase::Bubble, ParityResult::Unhandled},
    {4, 0, ParityEvent::KeyUp, ParityPhase::Bubble, ParityResult::Unhandled},
};
inline constexpr UserLine WindowFocusTabUsers[] = {
    {0, NoIndex, NoIndex, ParityFocusCause::None},
    {0, NoIndex, WindowIndex, ParityFocusCause::Pointer},
    {0, NoIndex, WindowIndex, ParityFocusCause::Pointer},
    {0, NoIndex, 2, ParityFocusCause::Navigation},
    {0, NoIndex, 2, ParityFocusCause::Navigation},
};
inline constexpr StateLine WindowFocusTabStates[] = {
    {0, Span<const UserLine>(WindowFocusTabUsers + 0, 1), NoIndex},
    {1, Span<const UserLine>(WindowFocusTabUsers + 1, 1), NoIndex},
    {2, Span<const UserLine>(WindowFocusTabUsers + 2, 1), NoIndex},
    {3, Span<const UserLine>(WindowFocusTabUsers + 3, 1), NoIndex},
    {4, Span<const UserLine>(WindowFocusTabUsers + 4, 1), NoIndex},
};
inline constexpr SceneDesc WindowFocusTabScene = {"WindowFocusTab", ParitySuite::Focus, 200.0f, 60.0f, 1.0f, 1.0f, 1, WindowFocusTabNodes, WindowFocusTabSteps, WindowFocusTabLayout, WindowFocusTabRecords, WindowFocusTabStates};

inline constexpr NodeDesc WindowFocusShiftTabNodes[] = {
    {.id = "root", .type = NodeType::Probe, .parent = NoIndex, .visibility = ParityVisibility::Visible, .probe = {.size = {0.0f, 0.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}},
    {.id = "row", .type = NodeType::HStack, .parent = 0, .visibility = ParityVisibility::Visible, .stack = {.flow = ParityFlow::Inherit}},
    {.id = "a", .type = NodeType::Probe, .parent = 1, .visibility = ParityVisibility::Visible, .probe = {.size = {30.0f, 20.0f}, .focusable = true, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.rule = SlotRule::Auto, .weight = 1.0f, .shrink = 1.0f, .minSize = 0.0f, .maxSize = 0.0f, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
    {.id = "b", .type = NodeType::Probe, .parent = 1, .visibility = ParityVisibility::Visible, .probe = {.size = {30.0f, 20.0f}, .focusable = true, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.rule = SlotRule::Auto, .weight = 1.0f, .shrink = 1.0f, .minSize = 0.0f, .maxSize = 0.0f, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
};
inline constexpr StepDesc WindowFocusShiftTabSteps[] = {
    {"enter", StepKind::Move, 190.0f, 50.0f, ParityButton::Left, "", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"press", StepKind::Down, 190.0f, 50.0f, ParityButton::Left, "", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"release", StepKind::Up, 190.0f, 50.0f, ParityButton::Left, "", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"shift", StepKind::KeyDown, 0.0f, 0.0f, ParityButton::Left, "LeftShift", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"back", StepKind::KeyDown, 0.0f, 0.0f, ParityButton::Left, "Tab", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"backUp", StepKind::KeyUp, 0.0f, 0.0f, ParityButton::Left, "Tab", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"shiftUp", StepKind::KeyUp, 0.0f, 0.0f, ParityButton::Left, "LeftShift", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
};
inline constexpr LayoutLine WindowFocusShiftTabLayout[] = {
    {0, 0.0f, 0.0f, 200.0f, 60.0f, 1.0f},
    {1, 0.0f, 0.0f, 200.0f, 60.0f, 1.0f},
    {2, 0.0f, 0.0f, 30.0f, 60.0f, 1.0f},
    {3, 30.0f, 0.0f, 30.0f, 60.0f, 1.0f},
};
inline constexpr RecordLine WindowFocusShiftTabRecords[] = {
    {0, 0, ParityEvent::PointerEnter, ParityPhase::Direct, ParityResult::None},
    {0, 0, ParityEvent::PointerMove, ParityPhase::Bubble, ParityResult::Unhandled},
    {1, 0, ParityEvent::PointerDown, ParityPhase::Preview, ParityResult::Unhandled},
    {1, 0, ParityEvent::PointerDown, ParityPhase::Bubble, ParityResult::Unhandled},
    {2, 0, ParityEvent::PointerUp, ParityPhase::Bubble, ParityResult::Unhandled},
};
inline constexpr UserLine WindowFocusShiftTabUsers[] = {
    {0, NoIndex, NoIndex, ParityFocusCause::None},
    {0, NoIndex, WindowIndex, ParityFocusCause::Pointer},
    {0, NoIndex, WindowIndex, ParityFocusCause::Pointer},
    {0, NoIndex, WindowIndex, ParityFocusCause::Pointer},
    {0, NoIndex, WindowIndex, ParityFocusCause::Pointer},
    {0, NoIndex, WindowIndex, ParityFocusCause::Pointer},
    {0, NoIndex, WindowIndex, ParityFocusCause::Pointer},
};
inline constexpr StateLine WindowFocusShiftTabStates[] = {
    {0, Span<const UserLine>(WindowFocusShiftTabUsers + 0, 1), NoIndex},
    {1, Span<const UserLine>(WindowFocusShiftTabUsers + 1, 1), NoIndex},
    {2, Span<const UserLine>(WindowFocusShiftTabUsers + 2, 1), NoIndex},
    {3, Span<const UserLine>(WindowFocusShiftTabUsers + 3, 1), NoIndex},
    {4, Span<const UserLine>(WindowFocusShiftTabUsers + 4, 1), NoIndex},
    {5, Span<const UserLine>(WindowFocusShiftTabUsers + 5, 1), NoIndex},
    {6, Span<const UserLine>(WindowFocusShiftTabUsers + 6, 1), NoIndex},
};
inline constexpr SceneDesc WindowFocusShiftTabScene = {"WindowFocusShiftTab", ParitySuite::Focus, 200.0f, 60.0f, 1.0f, 1.0f, 1, WindowFocusShiftTabNodes, WindowFocusShiftTabSteps, WindowFocusShiftTabLayout, WindowFocusShiftTabRecords, WindowFocusShiftTabStates};

inline constexpr NodeDesc WindowFocusArrowsNodes[] = {
    {.id = "root", .type = NodeType::Probe, .parent = NoIndex, .visibility = ParityVisibility::Visible, .probe = {.size = {0.0f, 0.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}},
    {.id = "row", .type = NodeType::HStack, .parent = 0, .visibility = ParityVisibility::Visible, .stack = {.flow = ParityFlow::Inherit}},
    {.id = "a", .type = NodeType::Probe, .parent = 1, .visibility = ParityVisibility::Visible, .probe = {.size = {30.0f, 20.0f}, .focusable = true, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.rule = SlotRule::Auto, .weight = 1.0f, .shrink = 1.0f, .minSize = 0.0f, .maxSize = 0.0f, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
    {.id = "b", .type = NodeType::Probe, .parent = 1, .visibility = ParityVisibility::Visible, .probe = {.size = {30.0f, 20.0f}, .focusable = true, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.rule = SlotRule::Auto, .weight = 1.0f, .shrink = 1.0f, .minSize = 0.0f, .maxSize = 0.0f, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
};
inline constexpr StepDesc WindowFocusArrowsSteps[] = {
    {"enter", StepKind::Move, 190.0f, 50.0f, ParityButton::Left, "", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"press", StepKind::Down, 190.0f, 50.0f, ParityButton::Left, "", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"release", StepKind::Up, 190.0f, 50.0f, ParityButton::Left, "", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"right", StepKind::KeyDown, 0.0f, 0.0f, ParityButton::Left, "Right", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"rightUp", StepKind::KeyUp, 0.0f, 0.0f, ParityButton::Left, "Right", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"down", StepKind::KeyDown, 0.0f, 0.0f, ParityButton::Left, "Down", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"downUp", StepKind::KeyUp, 0.0f, 0.0f, ParityButton::Left, "Down", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
};
inline constexpr LayoutLine WindowFocusArrowsLayout[] = {
    {0, 0.0f, 0.0f, 200.0f, 60.0f, 1.0f},
    {1, 0.0f, 0.0f, 200.0f, 60.0f, 1.0f},
    {2, 0.0f, 0.0f, 30.0f, 60.0f, 1.0f},
    {3, 30.0f, 0.0f, 30.0f, 60.0f, 1.0f},
};
inline constexpr RecordLine WindowFocusArrowsRecords[] = {
    {0, 0, ParityEvent::PointerEnter, ParityPhase::Direct, ParityResult::None},
    {0, 0, ParityEvent::PointerMove, ParityPhase::Bubble, ParityResult::Unhandled},
    {1, 0, ParityEvent::PointerDown, ParityPhase::Preview, ParityResult::Unhandled},
    {1, 0, ParityEvent::PointerDown, ParityPhase::Bubble, ParityResult::Unhandled},
    {2, 0, ParityEvent::PointerUp, ParityPhase::Bubble, ParityResult::Unhandled},
};
inline constexpr UserLine WindowFocusArrowsUsers[] = {
    {0, NoIndex, NoIndex, ParityFocusCause::None},
    {0, NoIndex, WindowIndex, ParityFocusCause::Pointer},
    {0, NoIndex, WindowIndex, ParityFocusCause::Pointer},
    {0, NoIndex, WindowIndex, ParityFocusCause::Pointer},
    {0, NoIndex, WindowIndex, ParityFocusCause::Pointer},
    {0, NoIndex, WindowIndex, ParityFocusCause::Pointer},
    {0, NoIndex, WindowIndex, ParityFocusCause::Pointer},
};
inline constexpr StateLine WindowFocusArrowsStates[] = {
    {0, Span<const UserLine>(WindowFocusArrowsUsers + 0, 1), NoIndex},
    {1, Span<const UserLine>(WindowFocusArrowsUsers + 1, 1), NoIndex},
    {2, Span<const UserLine>(WindowFocusArrowsUsers + 2, 1), NoIndex},
    {3, Span<const UserLine>(WindowFocusArrowsUsers + 3, 1), NoIndex},
    {4, Span<const UserLine>(WindowFocusArrowsUsers + 4, 1), NoIndex},
    {5, Span<const UserLine>(WindowFocusArrowsUsers + 5, 1), NoIndex},
    {6, Span<const UserLine>(WindowFocusArrowsUsers + 6, 1), NoIndex},
};
inline constexpr SceneDesc WindowFocusArrowsScene = {"WindowFocusArrows", ParitySuite::Focus, 200.0f, 60.0f, 1.0f, 1.0f, 1, WindowFocusArrowsNodes, WindowFocusArrowsSteps, WindowFocusArrowsLayout, WindowFocusArrowsRecords, WindowFocusArrowsStates};

inline constexpr NodeDesc WindowFocusFromElementNodes[] = {
    {.id = "root", .type = NodeType::Probe, .parent = NoIndex, .visibility = ParityVisibility::Visible, .probe = {.size = {0.0f, 0.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}},
    {.id = "row", .type = NodeType::HStack, .parent = 0, .visibility = ParityVisibility::Visible, .stack = {.flow = ParityFlow::Inherit}},
    {.id = "a", .type = NodeType::Probe, .parent = 1, .visibility = ParityVisibility::Visible, .probe = {.size = {30.0f, 20.0f}, .focusable = true, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.rule = SlotRule::Auto, .weight = 1.0f, .shrink = 1.0f, .minSize = 0.0f, .maxSize = 0.0f, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
    {.id = "b", .type = NodeType::Probe, .parent = 1, .visibility = ParityVisibility::Visible, .probe = {.size = {30.0f, 20.0f}, .focusable = true, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.rule = SlotRule::Auto, .weight = 1.0f, .shrink = 1.0f, .minSize = 0.0f, .maxSize = 0.0f, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
};
inline constexpr StepDesc WindowFocusFromElementSteps[] = {
    {"enter", StepKind::Move, 190.0f, 50.0f, ParityButton::Left, "", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"focus", StepKind::Focus, 0.0f, 0.0f, ParityButton::Left, "", 3, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"press", StepKind::Down, 190.0f, 50.0f, ParityButton::Left, "", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"release", StepKind::Up, 190.0f, 50.0f, ParityButton::Left, "", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"tab", StepKind::KeyDown, 0.0f, 0.0f, ParityButton::Left, "Tab", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"tabUp", StepKind::KeyUp, 0.0f, 0.0f, ParityButton::Left, "Tab", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
};
inline constexpr LayoutLine WindowFocusFromElementLayout[] = {
    {0, 0.0f, 0.0f, 200.0f, 60.0f, 1.0f},
    {1, 0.0f, 0.0f, 200.0f, 60.0f, 1.0f},
    {2, 0.0f, 0.0f, 30.0f, 60.0f, 1.0f},
    {3, 30.0f, 0.0f, 30.0f, 60.0f, 1.0f},
};
inline constexpr RecordLine WindowFocusFromElementRecords[] = {
    {0, 0, ParityEvent::PointerEnter, ParityPhase::Direct, ParityResult::None},
    {0, 0, ParityEvent::PointerMove, ParityPhase::Bubble, ParityResult::Unhandled},
    {1, 3, ParityEvent::FocusReceived, ParityPhase::Direct, ParityResult::None},
    {2, 0, ParityEvent::PointerDown, ParityPhase::Preview, ParityResult::Unhandled},
    {2, 0, ParityEvent::PointerDown, ParityPhase::Bubble, ParityResult::Unhandled},
    {2, 3, ParityEvent::FocusLost, ParityPhase::Direct, ParityResult::None},
    {3, 0, ParityEvent::PointerUp, ParityPhase::Bubble, ParityResult::Unhandled},
    {4, 2, ParityEvent::FocusReceived, ParityPhase::Direct, ParityResult::None},
    {5, 2, ParityEvent::KeyUp, ParityPhase::Bubble, ParityResult::Unhandled},
    {5, 0, ParityEvent::KeyUp, ParityPhase::Bubble, ParityResult::Unhandled},
};
inline constexpr UserLine WindowFocusFromElementUsers[] = {
    {0, NoIndex, NoIndex, ParityFocusCause::None},
    {0, NoIndex, 3, ParityFocusCause::Direct},
    {0, NoIndex, WindowIndex, ParityFocusCause::Pointer},
    {0, NoIndex, WindowIndex, ParityFocusCause::Pointer},
    {0, NoIndex, 2, ParityFocusCause::Navigation},
    {0, NoIndex, 2, ParityFocusCause::Navigation},
};
inline constexpr StateLine WindowFocusFromElementStates[] = {
    {0, Span<const UserLine>(WindowFocusFromElementUsers + 0, 1), NoIndex},
    {1, Span<const UserLine>(WindowFocusFromElementUsers + 1, 1), NoIndex},
    {2, Span<const UserLine>(WindowFocusFromElementUsers + 2, 1), NoIndex},
    {3, Span<const UserLine>(WindowFocusFromElementUsers + 3, 1), NoIndex},
    {4, Span<const UserLine>(WindowFocusFromElementUsers + 4, 1), NoIndex},
    {5, Span<const UserLine>(WindowFocusFromElementUsers + 5, 1), NoIndex},
};
inline constexpr SceneDesc WindowFocusFromElementScene = {"WindowFocusFromElement", ParitySuite::Focus, 200.0f, 60.0f, 1.0f, 1.0f, 1, WindowFocusFromElementNodes, WindowFocusFromElementSteps, WindowFocusFromElementLayout, WindowFocusFromElementRecords, WindowFocusFromElementStates};

inline constexpr NodeDesc FocusDisabledDirectNodes[] = {
    {.id = "root", .type = NodeType::Probe, .parent = NoIndex, .visibility = ParityVisibility::Visible, .probe = {.size = {0.0f, 0.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}},
    {.id = "row", .type = NodeType::HStack, .parent = 0, .visibility = ParityVisibility::Visible, .stack = {.flow = ParityFlow::Inherit}},
    {.id = "a", .type = NodeType::Probe, .parent = 1, .visibility = ParityVisibility::Visible, .probe = {.size = {30.0f, 20.0f}, .focusable = true, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.rule = SlotRule::Auto, .weight = 1.0f, .shrink = 1.0f, .minSize = 0.0f, .maxSize = 0.0f, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
    {.id = "b", .type = NodeType::Probe, .parent = 1, .visibility = ParityVisibility::Visible, .enabled = false, .probe = {.size = {30.0f, 20.0f}, .focusable = true, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.rule = SlotRule::Auto, .weight = 1.0f, .shrink = 1.0f, .minSize = 0.0f, .maxSize = 0.0f, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
};
inline constexpr StepDesc FocusDisabledDirectSteps[] = {
    {"enter", StepKind::Move, 190.0f, 50.0f, ParityButton::Left, "", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"focus", StepKind::Focus, 0.0f, 0.0f, ParityButton::Left, "", 3, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
};
inline constexpr LayoutLine FocusDisabledDirectLayout[] = {
    {0, 0.0f, 0.0f, 200.0f, 60.0f, 1.0f},
    {1, 0.0f, 0.0f, 200.0f, 60.0f, 1.0f},
    {2, 0.0f, 0.0f, 30.0f, 60.0f, 1.0f},
    {3, 30.0f, 0.0f, 30.0f, 60.0f, 1.0f},
};
inline constexpr RecordLine FocusDisabledDirectRecords[] = {
    {0, 0, ParityEvent::PointerEnter, ParityPhase::Direct, ParityResult::None},
    {0, 0, ParityEvent::PointerMove, ParityPhase::Bubble, ParityResult::Unhandled},
    {1, 3, ParityEvent::FocusReceived, ParityPhase::Direct, ParityResult::None},
};
inline constexpr UserLine FocusDisabledDirectUsers[] = {
    {0, NoIndex, NoIndex, ParityFocusCause::None},
    {0, NoIndex, 3, ParityFocusCause::Direct},
};
inline constexpr StateLine FocusDisabledDirectStates[] = {
    {0, Span<const UserLine>(FocusDisabledDirectUsers + 0, 1), NoIndex},
    {1, Span<const UserLine>(FocusDisabledDirectUsers + 1, 1), NoIndex},
};
inline constexpr SceneDesc FocusDisabledDirectScene = {"FocusDisabledDirect", ParitySuite::Focus, 200.0f, 60.0f, 1.0f, 1.0f, 1, FocusDisabledDirectNodes, FocusDisabledDirectSteps, FocusDisabledDirectLayout, FocusDisabledDirectRecords, FocusDisabledDirectStates};

inline constexpr NodeDesc WindowConvertNodes[] = {
    {.id = "root", .type = NodeType::Probe, .parent = NoIndex, .visibility = ParityVisibility::Visible, .probe = {.size = {0.0f, 0.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}},
    {.id = "row", .type = NodeType::HStack, .parent = 0, .visibility = ParityVisibility::Visible, .stack = {.flow = ParityFlow::Inherit}},
    {.id = "inner", .type = NodeType::Probe, .parent = 1, .visibility = ParityVisibility::Visible, .probe = {.size = {30.0f, 20.0f}, .focusable = true, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = false}, .slot = {.rule = SlotRule::Auto, .weight = 1.0f, .shrink = 1.0f, .minSize = 0.0f, .maxSize = 0.0f, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
    {.id = "right", .type = NodeType::Probe, .parent = 1, .visibility = ParityVisibility::Visible, .probe = {.size = {30.0f, 20.0f}, .focusable = true, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.rule = SlotRule::Auto, .weight = 1.0f, .shrink = 1.0f, .minSize = 0.0f, .maxSize = 0.0f, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
};
inline constexpr StepDesc WindowConvertSteps[] = {
    {"enter", StepKind::Move, 190.0f, 50.0f, ParityButton::Left, "", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"focus", StepKind::Focus, 0.0f, 0.0f, ParityButton::Left, "", 2, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"arrow", StepKind::KeyDown, 0.0f, 0.0f, ParityButton::Left, "Right", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"arrowUp", StepKind::KeyUp, 0.0f, 0.0f, ParityButton::Left, "Right", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"refocus", StepKind::Focus, 0.0f, 0.0f, ParityButton::Left, "", 2, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"tab", StepKind::KeyDown, 0.0f, 0.0f, ParityButton::Left, "Tab", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"tabUp", StepKind::KeyUp, 0.0f, 0.0f, ParityButton::Left, "Tab", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
};
inline constexpr LayoutLine WindowConvertLayout[] = {
    {0, 0.0f, 0.0f, 200.0f, 60.0f, 1.0f},
    {1, 0.0f, 0.0f, 200.0f, 60.0f, 1.0f},
    {2, 0.0f, 0.0f, 30.0f, 60.0f, 1.0f},
    {3, 30.0f, 0.0f, 30.0f, 60.0f, 1.0f},
};
inline constexpr RecordLine WindowConvertRecords[] = {
    {0, 0, ParityEvent::PointerEnter, ParityPhase::Direct, ParityResult::None},
    {0, 0, ParityEvent::PointerMove, ParityPhase::Bubble, ParityResult::Unhandled},
    {1, 2, ParityEvent::FocusReceived, ParityPhase::Direct, ParityResult::None},
    {2, 0, ParityEvent::KeyDown, ParityPhase::Preview, ParityResult::Unhandled},
    {2, 2, ParityEvent::KeyDown, ParityPhase::Preview, ParityResult::Unhandled},
    {2, 2, ParityEvent::KeyDown, ParityPhase::Bubble, ParityResult::Unhandled},
    {2, 0, ParityEvent::KeyDown, ParityPhase::Bubble, ParityResult::Unhandled},
    {2, 2, ParityEvent::Navigation, ParityPhase::Bubble, ParityResult::Escape},
    {2, 0, ParityEvent::Navigation, ParityPhase::Bubble, ParityResult::Escape},
    {2, 2, ParityEvent::FocusLost, ParityPhase::Direct, ParityResult::None},
    {2, 3, ParityEvent::FocusReceived, ParityPhase::Direct, ParityResult::None},
    {3, 3, ParityEvent::KeyUp, ParityPhase::Bubble, ParityResult::Unhandled},
    {3, 0, ParityEvent::KeyUp, ParityPhase::Bubble, ParityResult::Unhandled},
    {4, 3, ParityEvent::FocusLost, ParityPhase::Direct, ParityResult::None},
    {4, 2, ParityEvent::FocusReceived, ParityPhase::Direct, ParityResult::None},
    {5, 0, ParityEvent::KeyDown, ParityPhase::Preview, ParityResult::Unhandled},
    {5, 2, ParityEvent::KeyDown, ParityPhase::Preview, ParityResult::Unhandled},
    {5, 2, ParityEvent::KeyDown, ParityPhase::Bubble, ParityResult::Unhandled},
    {5, 0, ParityEvent::KeyDown, ParityPhase::Bubble, ParityResult::Unhandled},
    {5, 2, ParityEvent::Navigation, ParityPhase::Bubble, ParityResult::Escape},
    {5, 0, ParityEvent::Navigation, ParityPhase::Bubble, ParityResult::Escape},
    {5, 2, ParityEvent::FocusLost, ParityPhase::Direct, ParityResult::None},
    {5, 3, ParityEvent::FocusReceived, ParityPhase::Direct, ParityResult::None},
    {6, 3, ParityEvent::KeyUp, ParityPhase::Bubble, ParityResult::Unhandled},
    {6, 0, ParityEvent::KeyUp, ParityPhase::Bubble, ParityResult::Unhandled},
};
inline constexpr UserLine WindowConvertUsers[] = {
    {0, NoIndex, NoIndex, ParityFocusCause::None},
    {0, NoIndex, 2, ParityFocusCause::Direct},
    {0, NoIndex, 3, ParityFocusCause::Navigation},
    {0, NoIndex, 3, ParityFocusCause::Navigation},
    {0, NoIndex, 2, ParityFocusCause::Direct},
    {0, NoIndex, 3, ParityFocusCause::Navigation},
    {0, NoIndex, 3, ParityFocusCause::Navigation},
};
inline constexpr StateLine WindowConvertStates[] = {
    {0, Span<const UserLine>(WindowConvertUsers + 0, 1), NoIndex},
    {1, Span<const UserLine>(WindowConvertUsers + 1, 1), NoIndex},
    {2, Span<const UserLine>(WindowConvertUsers + 2, 1), NoIndex},
    {3, Span<const UserLine>(WindowConvertUsers + 3, 1), NoIndex},
    {4, Span<const UserLine>(WindowConvertUsers + 4, 1), NoIndex},
    {5, Span<const UserLine>(WindowConvertUsers + 5, 1), NoIndex},
    {6, Span<const UserLine>(WindowConvertUsers + 6, 1), NoIndex},
};
inline constexpr SceneDesc WindowConvertScene = {"WindowConvert", ParitySuite::Focus, 200.0f, 60.0f, 1.0f, 1.0f, 1, WindowConvertNodes, WindowConvertSteps, WindowConvertLayout, WindowConvertRecords, WindowConvertStates};

inline constexpr NodeDesc DisabledHolderTabNodes[] = {
    {.id = "root", .type = NodeType::Probe, .parent = NoIndex, .visibility = ParityVisibility::Visible, .probe = {.size = {0.0f, 0.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}},
    {.id = "row", .type = NodeType::HStack, .parent = 0, .visibility = ParityVisibility::Visible, .stack = {.flow = ParityFlow::Inherit}},
    {.id = "a", .type = NodeType::Probe, .parent = 1, .visibility = ParityVisibility::Visible, .probe = {.size = {30.0f, 20.0f}, .focusable = true, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.rule = SlotRule::Auto, .weight = 1.0f, .shrink = 1.0f, .minSize = 0.0f, .maxSize = 0.0f, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
    {.id = "b", .type = NodeType::Probe, .parent = 1, .visibility = ParityVisibility::Visible, .probe = {.size = {30.0f, 20.0f}, .focusable = true, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.rule = SlotRule::Auto, .weight = 1.0f, .shrink = 1.0f, .minSize = 0.0f, .maxSize = 0.0f, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
    {.id = "c", .type = NodeType::Probe, .parent = 1, .visibility = ParityVisibility::Visible, .probe = {.size = {30.0f, 20.0f}, .focusable = true, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.rule = SlotRule::Auto, .weight = 1.0f, .shrink = 1.0f, .minSize = 0.0f, .maxSize = 0.0f, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
};
inline constexpr StepDesc DisabledHolderTabSteps[] = {
    {"enter", StepKind::Move, 190.0f, 50.0f, ParityButton::Left, "", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"focus", StepKind::Focus, 0.0f, 0.0f, ParityButton::Left, "", 3, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"disable", StepKind::SetEnabled, 0.0f, 0.0f, ParityButton::Left, "", 3, 0, 0.0f, 0, ParityVisibility::Visible, false, true},
    {"tab", StepKind::KeyDown, 0.0f, 0.0f, ParityButton::Left, "Tab", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"tabUp", StepKind::KeyUp, 0.0f, 0.0f, ParityButton::Left, "Tab", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"enable1", StepKind::SetEnabled, 0.0f, 0.0f, ParityButton::Left, "", 3, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"refocus", StepKind::Focus, 0.0f, 0.0f, ParityButton::Left, "", 3, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"disable1", StepKind::SetEnabled, 0.0f, 0.0f, ParityButton::Left, "", 3, 0, 0.0f, 0, ParityVisibility::Visible, false, true},
    {"shift", StepKind::KeyDown, 0.0f, 0.0f, ParityButton::Left, "LeftShift", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"back", StepKind::KeyDown, 0.0f, 0.0f, ParityButton::Left, "Tab", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"backUp", StepKind::KeyUp, 0.0f, 0.0f, ParityButton::Left, "Tab", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"shiftUp", StepKind::KeyUp, 0.0f, 0.0f, ParityButton::Left, "LeftShift", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"enable", StepKind::SetEnabled, 0.0f, 0.0f, ParityButton::Left, "", 3, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"refocus2", StepKind::Focus, 0.0f, 0.0f, ParityButton::Left, "", 3, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"disable2", StepKind::SetEnabled, 0.0f, 0.0f, ParityButton::Left, "", 3, 0, 0.0f, 0, ParityVisibility::Visible, false, true},
    {"right", StepKind::KeyDown, 0.0f, 0.0f, ParityButton::Left, "Right", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"rightUp", StepKind::KeyUp, 0.0f, 0.0f, ParityButton::Left, "Right", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
};
inline constexpr LayoutLine DisabledHolderTabLayout[] = {
    {0, 0.0f, 0.0f, 200.0f, 60.0f, 1.0f},
    {1, 0.0f, 0.0f, 200.0f, 60.0f, 1.0f},
    {2, 0.0f, 0.0f, 30.0f, 60.0f, 1.0f},
    {3, 30.0f, 0.0f, 30.0f, 60.0f, 1.0f},
    {4, 60.0f, 0.0f, 30.0f, 60.0f, 1.0f},
};
inline constexpr RecordLine DisabledHolderTabRecords[] = {
    {0, 0, ParityEvent::PointerEnter, ParityPhase::Direct, ParityResult::None},
    {0, 0, ParityEvent::PointerMove, ParityPhase::Bubble, ParityResult::Unhandled},
    {1, 3, ParityEvent::FocusReceived, ParityPhase::Direct, ParityResult::None},
    {3, 0, ParityEvent::KeyDown, ParityPhase::Preview, ParityResult::Unhandled},
    {3, 0, ParityEvent::KeyDown, ParityPhase::Bubble, ParityResult::Unhandled},
    {3, 0, ParityEvent::Navigation, ParityPhase::Bubble, ParityResult::Escape},
    {3, 3, ParityEvent::FocusLost, ParityPhase::Direct, ParityResult::None},
    {3, 4, ParityEvent::FocusReceived, ParityPhase::Direct, ParityResult::None},
    {4, 4, ParityEvent::KeyUp, ParityPhase::Bubble, ParityResult::Unhandled},
    {4, 0, ParityEvent::KeyUp, ParityPhase::Bubble, ParityResult::Unhandled},
    {6, 4, ParityEvent::FocusLost, ParityPhase::Direct, ParityResult::None},
    {6, 3, ParityEvent::FocusReceived, ParityPhase::Direct, ParityResult::None},
    {8, 0, ParityEvent::KeyDown, ParityPhase::Preview, ParityResult::Unhandled},
    {8, 0, ParityEvent::KeyDown, ParityPhase::Bubble, ParityResult::Unhandled},
    {9, 0, ParityEvent::KeyDown, ParityPhase::Preview, ParityResult::Unhandled},
    {9, 0, ParityEvent::KeyDown, ParityPhase::Bubble, ParityResult::Unhandled},
    {9, 0, ParityEvent::Navigation, ParityPhase::Bubble, ParityResult::Escape},
    {9, 3, ParityEvent::FocusLost, ParityPhase::Direct, ParityResult::None},
    {9, 2, ParityEvent::FocusReceived, ParityPhase::Direct, ParityResult::None},
    {10, 2, ParityEvent::KeyUp, ParityPhase::Bubble, ParityResult::Unhandled},
    {10, 0, ParityEvent::KeyUp, ParityPhase::Bubble, ParityResult::Unhandled},
    {11, 2, ParityEvent::KeyUp, ParityPhase::Bubble, ParityResult::Unhandled},
    {11, 0, ParityEvent::KeyUp, ParityPhase::Bubble, ParityResult::Unhandled},
    {13, 2, ParityEvent::FocusLost, ParityPhase::Direct, ParityResult::None},
    {13, 3, ParityEvent::FocusReceived, ParityPhase::Direct, ParityResult::None},
    {15, 0, ParityEvent::KeyDown, ParityPhase::Preview, ParityResult::Unhandled},
    {15, 0, ParityEvent::KeyDown, ParityPhase::Bubble, ParityResult::Unhandled},
    {15, 0, ParityEvent::Navigation, ParityPhase::Bubble, ParityResult::Escape},
    {15, 3, ParityEvent::FocusLost, ParityPhase::Direct, ParityResult::None},
    {15, 4, ParityEvent::FocusReceived, ParityPhase::Direct, ParityResult::None},
    {16, 4, ParityEvent::KeyUp, ParityPhase::Bubble, ParityResult::Unhandled},
    {16, 0, ParityEvent::KeyUp, ParityPhase::Bubble, ParityResult::Unhandled},
};
inline constexpr UserLine DisabledHolderTabUsers[] = {
    {0, NoIndex, NoIndex, ParityFocusCause::None},
    {0, NoIndex, 3, ParityFocusCause::Direct},
    {0, NoIndex, 3, ParityFocusCause::Direct},
    {0, NoIndex, 4, ParityFocusCause::Navigation},
    {0, NoIndex, 4, ParityFocusCause::Navigation},
    {0, NoIndex, 4, ParityFocusCause::Navigation},
    {0, NoIndex, 3, ParityFocusCause::Direct},
    {0, NoIndex, 3, ParityFocusCause::Direct},
    {0, NoIndex, 3, ParityFocusCause::Direct},
    {0, NoIndex, 2, ParityFocusCause::Navigation},
    {0, NoIndex, 2, ParityFocusCause::Navigation},
    {0, NoIndex, 2, ParityFocusCause::Navigation},
    {0, NoIndex, 2, ParityFocusCause::Navigation},
    {0, NoIndex, 3, ParityFocusCause::Direct},
    {0, NoIndex, 3, ParityFocusCause::Direct},
    {0, NoIndex, 4, ParityFocusCause::Navigation},
    {0, NoIndex, 4, ParityFocusCause::Navigation},
};
inline constexpr StateLine DisabledHolderTabStates[] = {
    {0, Span<const UserLine>(DisabledHolderTabUsers + 0, 1), NoIndex},
    {1, Span<const UserLine>(DisabledHolderTabUsers + 1, 1), NoIndex},
    {2, Span<const UserLine>(DisabledHolderTabUsers + 2, 1), NoIndex},
    {3, Span<const UserLine>(DisabledHolderTabUsers + 3, 1), NoIndex},
    {4, Span<const UserLine>(DisabledHolderTabUsers + 4, 1), NoIndex},
    {5, Span<const UserLine>(DisabledHolderTabUsers + 5, 1), NoIndex},
    {6, Span<const UserLine>(DisabledHolderTabUsers + 6, 1), NoIndex},
    {7, Span<const UserLine>(DisabledHolderTabUsers + 7, 1), NoIndex},
    {8, Span<const UserLine>(DisabledHolderTabUsers + 8, 1), NoIndex},
    {9, Span<const UserLine>(DisabledHolderTabUsers + 9, 1), NoIndex},
    {10, Span<const UserLine>(DisabledHolderTabUsers + 10, 1), NoIndex},
    {11, Span<const UserLine>(DisabledHolderTabUsers + 11, 1), NoIndex},
    {12, Span<const UserLine>(DisabledHolderTabUsers + 12, 1), NoIndex},
    {13, Span<const UserLine>(DisabledHolderTabUsers + 13, 1), NoIndex},
    {14, Span<const UserLine>(DisabledHolderTabUsers + 14, 1), NoIndex},
    {15, Span<const UserLine>(DisabledHolderTabUsers + 15, 1), NoIndex},
    {16, Span<const UserLine>(DisabledHolderTabUsers + 16, 1), NoIndex},
};
inline constexpr SceneDesc DisabledHolderTabScene = {"DisabledHolderTab", ParitySuite::Focus, 200.0f, 60.0f, 1.0f, 1.0f, 1, DisabledHolderTabNodes, DisabledHolderTabSteps, DisabledHolderTabLayout, DisabledHolderTabRecords, DisabledHolderTabStates};

inline constexpr NodeDesc DisabledHolderAncestorKeyNodes[] = {
    {.id = "dialog", .type = NodeType::Probe, .parent = NoIndex, .visibility = ParityVisibility::Visible, .probe = {.size = {0.0f, 0.0f}, .focusable = false, .handles = EventBit(ParityEvent::KeyDown) | EventBit(ParityEvent::KeyUp), .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}},
    {.id = "row", .type = NodeType::HStack, .parent = 0, .visibility = ParityVisibility::Visible, .stack = {.flow = ParityFlow::Inherit}},
    {.id = "apply", .type = NodeType::Probe, .parent = 1, .visibility = ParityVisibility::Visible, .probe = {.size = {30.0f, 20.0f}, .focusable = true, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.rule = SlotRule::Auto, .weight = 1.0f, .shrink = 1.0f, .minSize = 0.0f, .maxSize = 0.0f, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
    {.id = "cancel", .type = NodeType::Probe, .parent = 1, .visibility = ParityVisibility::Visible, .probe = {.size = {30.0f, 20.0f}, .focusable = true, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.rule = SlotRule::Auto, .weight = 1.0f, .shrink = 1.0f, .minSize = 0.0f, .maxSize = 0.0f, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
};
inline constexpr StepDesc DisabledHolderAncestorKeySteps[] = {
    {"enter", StepKind::Move, 190.0f, 50.0f, ParityButton::Left, "", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"focus", StepKind::Focus, 0.0f, 0.0f, ParityButton::Left, "", 2, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"disable", StepKind::SetEnabled, 0.0f, 0.0f, ParityButton::Left, "", 2, 0, 0.0f, 0, ParityVisibility::Visible, false, true},
    {"escape", StepKind::KeyDown, 0.0f, 0.0f, ParityButton::Left, "Escape", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"escapeUp", StepKind::KeyUp, 0.0f, 0.0f, ParityButton::Left, "Escape", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
};
inline constexpr LayoutLine DisabledHolderAncestorKeyLayout[] = {
    {0, 0.0f, 0.0f, 200.0f, 60.0f, 1.0f},
    {1, 0.0f, 0.0f, 200.0f, 60.0f, 1.0f},
    {2, 0.0f, 0.0f, 30.0f, 60.0f, 1.0f},
    {3, 30.0f, 0.0f, 30.0f, 60.0f, 1.0f},
};
inline constexpr RecordLine DisabledHolderAncestorKeyRecords[] = {
    {0, 0, ParityEvent::PointerEnter, ParityPhase::Direct, ParityResult::None},
    {0, 0, ParityEvent::PointerMove, ParityPhase::Bubble, ParityResult::Unhandled},
    {1, 2, ParityEvent::FocusReceived, ParityPhase::Direct, ParityResult::None},
    {3, 0, ParityEvent::KeyDown, ParityPhase::Preview, ParityResult::Unhandled},
    {3, 0, ParityEvent::KeyDown, ParityPhase::Bubble, ParityResult::Handled},
    {4, 0, ParityEvent::KeyUp, ParityPhase::Bubble, ParityResult::Handled},
};
inline constexpr UserLine DisabledHolderAncestorKeyUsers[] = {
    {0, NoIndex, NoIndex, ParityFocusCause::None},
    {0, NoIndex, 2, ParityFocusCause::Direct},
    {0, NoIndex, 2, ParityFocusCause::Direct},
    {0, NoIndex, 2, ParityFocusCause::Direct},
    {0, NoIndex, 2, ParityFocusCause::Direct},
};
inline constexpr StateLine DisabledHolderAncestorKeyStates[] = {
    {0, Span<const UserLine>(DisabledHolderAncestorKeyUsers + 0, 1), NoIndex},
    {1, Span<const UserLine>(DisabledHolderAncestorKeyUsers + 1, 1), NoIndex},
    {2, Span<const UserLine>(DisabledHolderAncestorKeyUsers + 2, 1), NoIndex},
    {3, Span<const UserLine>(DisabledHolderAncestorKeyUsers + 3, 1), NoIndex},
    {4, Span<const UserLine>(DisabledHolderAncestorKeyUsers + 4, 1), NoIndex},
};
inline constexpr SceneDesc DisabledHolderAncestorKeyScene = {"DisabledHolderAncestorKey", ParitySuite::Focus, 200.0f, 60.0f, 1.0f, 1.0f, 1, DisabledHolderAncestorKeyNodes, DisabledHolderAncestorKeySteps, DisabledHolderAncestorKeyLayout, DisabledHolderAncestorKeyRecords, DisabledHolderAncestorKeyStates};

inline constexpr NodeDesc TwoUsersNodes[] = {
    {.id = "root", .type = NodeType::Probe, .parent = NoIndex, .visibility = ParityVisibility::Visible, .probe = {.size = {0.0f, 0.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}},
    {.id = "row", .type = NodeType::HStack, .parent = 0, .visibility = ParityVisibility::Visible, .stack = {.flow = ParityFlow::Inherit}},
    {.id = "a", .type = NodeType::Probe, .parent = 1, .visibility = ParityVisibility::Visible, .probe = {.size = {30.0f, 20.0f}, .focusable = true, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.rule = SlotRule::Auto, .weight = 1.0f, .shrink = 1.0f, .minSize = 0.0f, .maxSize = 0.0f, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
    {.id = "b", .type = NodeType::Probe, .parent = 1, .visibility = ParityVisibility::Visible, .probe = {.size = {30.0f, 20.0f}, .focusable = true, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.rule = SlotRule::Auto, .weight = 1.0f, .shrink = 1.0f, .minSize = 0.0f, .maxSize = 0.0f, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
    {.id = "c", .type = NodeType::Probe, .parent = 1, .visibility = ParityVisibility::Visible, .probe = {.size = {30.0f, 20.0f}, .focusable = true, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.rule = SlotRule::Auto, .weight = 1.0f, .shrink = 1.0f, .minSize = 0.0f, .maxSize = 0.0f, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
};
inline constexpr StepDesc TwoUsersSteps[] = {
    {"enter", StepKind::Move, 190.0f, 50.0f, ParityButton::Left, "", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"enter1", StepKind::Move, 180.0f, 50.0f, ParityButton::Left, "", NoIndex, 1, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"focus", StepKind::Focus, 0.0f, 0.0f, ParityButton::Left, "", 2, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"focus1", StepKind::Focus, 0.0f, 0.0f, ParityButton::Left, "", 4, 1, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"tab", StepKind::KeyDown, 0.0f, 0.0f, ParityButton::Left, "Tab", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"tabUp", StepKind::KeyUp, 0.0f, 0.0f, ParityButton::Left, "Tab", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"left1", StepKind::KeyDown, 0.0f, 0.0f, ParityButton::Left, "Left", NoIndex, 1, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"left1Up", StepKind::KeyUp, 0.0f, 0.0f, ParityButton::Left, "Left", NoIndex, 1, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"tab1", StepKind::KeyDown, 0.0f, 0.0f, ParityButton::Left, "Tab", NoIndex, 1, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"tab1Up", StepKind::KeyUp, 0.0f, 0.0f, ParityButton::Left, "Tab", NoIndex, 1, 0.0f, 0, ParityVisibility::Visible, true, true},
};
inline constexpr LayoutLine TwoUsersLayout[] = {
    {0, 0.0f, 0.0f, 200.0f, 60.0f, 1.0f},
    {1, 0.0f, 0.0f, 200.0f, 60.0f, 1.0f},
    {2, 0.0f, 0.0f, 30.0f, 60.0f, 1.0f},
    {3, 30.0f, 0.0f, 30.0f, 60.0f, 1.0f},
    {4, 60.0f, 0.0f, 30.0f, 60.0f, 1.0f},
};
inline constexpr RecordLine TwoUsersRecords[] = {
    {0, 0, ParityEvent::PointerEnter, ParityPhase::Direct, ParityResult::None},
    {0, 0, ParityEvent::PointerMove, ParityPhase::Bubble, ParityResult::Unhandled},
    {1, 0, ParityEvent::PointerEnter, ParityPhase::Direct, ParityResult::None},
    {1, 0, ParityEvent::PointerMove, ParityPhase::Bubble, ParityResult::Unhandled},
    {2, 2, ParityEvent::FocusReceived, ParityPhase::Direct, ParityResult::None},
    {3, 4, ParityEvent::FocusReceived, ParityPhase::Direct, ParityResult::None},
    {4, 0, ParityEvent::KeyDown, ParityPhase::Preview, ParityResult::Unhandled},
    {4, 2, ParityEvent::KeyDown, ParityPhase::Preview, ParityResult::Unhandled},
    {4, 2, ParityEvent::KeyDown, ParityPhase::Bubble, ParityResult::Handled},
    {4, 2, ParityEvent::Navigation, ParityPhase::Bubble, ParityResult::Escape},
    {4, 0, ParityEvent::Navigation, ParityPhase::Bubble, ParityResult::Escape},
    {4, 2, ParityEvent::FocusLost, ParityPhase::Direct, ParityResult::None},
    {4, 3, ParityEvent::FocusReceived, ParityPhase::Direct, ParityResult::None},
    {5, 3, ParityEvent::KeyUp, ParityPhase::Bubble, ParityResult::Unhandled},
    {5, 0, ParityEvent::KeyUp, ParityPhase::Bubble, ParityResult::Unhandled},
    {6, 0, ParityEvent::KeyDown, ParityPhase::Preview, ParityResult::Unhandled},
    {6, 4, ParityEvent::KeyDown, ParityPhase::Preview, ParityResult::Unhandled},
    {6, 4, ParityEvent::KeyDown, ParityPhase::Bubble, ParityResult::Handled},
    {6, 4, ParityEvent::Navigation, ParityPhase::Bubble, ParityResult::Escape},
    {6, 0, ParityEvent::Navigation, ParityPhase::Bubble, ParityResult::Escape},
    {6, 4, ParityEvent::FocusLost, ParityPhase::Direct, ParityResult::None},
    {6, 3, ParityEvent::FocusReceived, ParityPhase::Direct, ParityResult::None},
    {7, 3, ParityEvent::KeyUp, ParityPhase::Bubble, ParityResult::Unhandled},
    {7, 0, ParityEvent::KeyUp, ParityPhase::Bubble, ParityResult::Unhandled},
    {8, 0, ParityEvent::KeyDown, ParityPhase::Preview, ParityResult::Unhandled},
    {8, 3, ParityEvent::KeyDown, ParityPhase::Preview, ParityResult::Unhandled},
    {8, 3, ParityEvent::KeyDown, ParityPhase::Bubble, ParityResult::Handled},
    {8, 3, ParityEvent::Navigation, ParityPhase::Bubble, ParityResult::Escape},
    {8, 0, ParityEvent::Navigation, ParityPhase::Bubble, ParityResult::Escape},
    {8, 3, ParityEvent::FocusLost, ParityPhase::Direct, ParityResult::None},
    {8, 4, ParityEvent::FocusReceived, ParityPhase::Direct, ParityResult::None},
    {9, 4, ParityEvent::KeyUp, ParityPhase::Bubble, ParityResult::Unhandled},
    {9, 0, ParityEvent::KeyUp, ParityPhase::Bubble, ParityResult::Unhandled},
};
inline constexpr UserLine TwoUsersUsers[] = {
    {0, NoIndex, NoIndex, ParityFocusCause::None},
    {1, NoIndex, NoIndex, ParityFocusCause::None},
    {0, NoIndex, NoIndex, ParityFocusCause::None},
    {1, NoIndex, NoIndex, ParityFocusCause::None},
    {0, NoIndex, 2, ParityFocusCause::Direct},
    {1, NoIndex, NoIndex, ParityFocusCause::None},
    {0, NoIndex, 2, ParityFocusCause::Direct},
    {1, NoIndex, 4, ParityFocusCause::Direct},
    {0, NoIndex, 3, ParityFocusCause::Navigation},
    {1, NoIndex, 4, ParityFocusCause::Direct},
    {0, NoIndex, 3, ParityFocusCause::Navigation},
    {1, NoIndex, 4, ParityFocusCause::Direct},
    {0, NoIndex, 3, ParityFocusCause::Navigation},
    {1, NoIndex, 3, ParityFocusCause::Navigation},
    {0, NoIndex, 3, ParityFocusCause::Navigation},
    {1, NoIndex, 3, ParityFocusCause::Navigation},
    {0, NoIndex, 3, ParityFocusCause::Navigation},
    {1, NoIndex, 4, ParityFocusCause::Navigation},
    {0, NoIndex, 3, ParityFocusCause::Navigation},
    {1, NoIndex, 4, ParityFocusCause::Navigation},
};
inline constexpr StateLine TwoUsersStates[] = {
    {0, Span<const UserLine>(TwoUsersUsers + 0, 2), NoIndex},
    {1, Span<const UserLine>(TwoUsersUsers + 2, 2), NoIndex},
    {2, Span<const UserLine>(TwoUsersUsers + 4, 2), NoIndex},
    {3, Span<const UserLine>(TwoUsersUsers + 6, 2), NoIndex},
    {4, Span<const UserLine>(TwoUsersUsers + 8, 2), NoIndex},
    {5, Span<const UserLine>(TwoUsersUsers + 10, 2), NoIndex},
    {6, Span<const UserLine>(TwoUsersUsers + 12, 2), NoIndex},
    {7, Span<const UserLine>(TwoUsersUsers + 14, 2), NoIndex},
    {8, Span<const UserLine>(TwoUsersUsers + 16, 2), NoIndex},
    {9, Span<const UserLine>(TwoUsersUsers + 18, 2), NoIndex},
};
inline constexpr SceneDesc TwoUsersScene = {"TwoUsers", ParitySuite::Focus, 200.0f, 60.0f, 1.0f, 1.0f, 2, TwoUsersNodes, TwoUsersSteps, TwoUsersLayout, TwoUsersRecords, TwoUsersStates};

inline constexpr NodeDesc SkipDisabledCollapsedNodes[] = {
    {.id = "root", .type = NodeType::Probe, .parent = NoIndex, .visibility = ParityVisibility::Visible, .probe = {.size = {0.0f, 0.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}},
    {.id = "row", .type = NodeType::HStack, .parent = 0, .visibility = ParityVisibility::Visible, .stack = {.flow = ParityFlow::Inherit}},
    {.id = "a", .type = NodeType::Probe, .parent = 1, .visibility = ParityVisibility::Visible, .probe = {.size = {30.0f, 20.0f}, .focusable = true, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.rule = SlotRule::Auto, .weight = 1.0f, .shrink = 1.0f, .minSize = 0.0f, .maxSize = 0.0f, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
    {.id = "b", .type = NodeType::Probe, .parent = 1, .visibility = ParityVisibility::Visible, .enabled = false, .probe = {.size = {30.0f, 20.0f}, .focusable = true, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.rule = SlotRule::Auto, .weight = 1.0f, .shrink = 1.0f, .minSize = 0.0f, .maxSize = 0.0f, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
    {.id = "c", .type = NodeType::Probe, .parent = 1, .visibility = ParityVisibility::Collapsed, .probe = {.size = {30.0f, 20.0f}, .focusable = true, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.rule = SlotRule::Auto, .weight = 1.0f, .shrink = 1.0f, .minSize = 0.0f, .maxSize = 0.0f, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
    {.id = "h", .type = NodeType::Probe, .parent = 1, .visibility = ParityVisibility::Hidden, .probe = {.size = {30.0f, 20.0f}, .focusable = true, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.rule = SlotRule::Auto, .weight = 1.0f, .shrink = 1.0f, .minSize = 0.0f, .maxSize = 0.0f, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
    {.id = "d", .type = NodeType::Probe, .parent = 1, .visibility = ParityVisibility::Visible, .probe = {.size = {30.0f, 20.0f}, .focusable = true, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.rule = SlotRule::Auto, .weight = 1.0f, .shrink = 1.0f, .minSize = 0.0f, .maxSize = 0.0f, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
};
inline constexpr StepDesc SkipDisabledCollapsedSteps[] = {
    {"enter", StepKind::Move, 190.0f, 50.0f, ParityButton::Left, "", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"focus", StepKind::Focus, 0.0f, 0.0f, ParityButton::Left, "", 2, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"tab", StepKind::KeyDown, 0.0f, 0.0f, ParityButton::Left, "Tab", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"tabUp", StepKind::KeyUp, 0.0f, 0.0f, ParityButton::Left, "Tab", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"left", StepKind::KeyDown, 0.0f, 0.0f, ParityButton::Left, "Left", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"leftUp", StepKind::KeyUp, 0.0f, 0.0f, ParityButton::Left, "Left", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"right", StepKind::KeyDown, 0.0f, 0.0f, ParityButton::Left, "Right", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"rightUp", StepKind::KeyUp, 0.0f, 0.0f, ParityButton::Left, "Right", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
};
inline constexpr LayoutLine SkipDisabledCollapsedLayout[] = {
    {0, 0.0f, 0.0f, 200.0f, 60.0f, 1.0f},
    {1, 0.0f, 0.0f, 200.0f, 60.0f, 1.0f},
    {2, 0.0f, 0.0f, 30.0f, 60.0f, 1.0f},
    {3, 30.0f, 0.0f, 30.0f, 60.0f, 1.0f},
    {5, 60.0f, 0.0f, 30.0f, 60.0f, 1.0f},
    {6, 90.0f, 0.0f, 30.0f, 60.0f, 1.0f},
};
inline constexpr RecordLine SkipDisabledCollapsedRecords[] = {
    {0, 0, ParityEvent::PointerEnter, ParityPhase::Direct, ParityResult::None},
    {0, 0, ParityEvent::PointerMove, ParityPhase::Bubble, ParityResult::Unhandled},
    {1, 2, ParityEvent::FocusReceived, ParityPhase::Direct, ParityResult::None},
    {2, 0, ParityEvent::KeyDown, ParityPhase::Preview, ParityResult::Unhandled},
    {2, 2, ParityEvent::KeyDown, ParityPhase::Preview, ParityResult::Unhandled},
    {2, 2, ParityEvent::KeyDown, ParityPhase::Bubble, ParityResult::Handled},
    {2, 2, ParityEvent::Navigation, ParityPhase::Bubble, ParityResult::Escape},
    {2, 0, ParityEvent::Navigation, ParityPhase::Bubble, ParityResult::Escape},
    {2, 2, ParityEvent::FocusLost, ParityPhase::Direct, ParityResult::None},
    {2, 6, ParityEvent::FocusReceived, ParityPhase::Direct, ParityResult::None},
    {3, 6, ParityEvent::KeyUp, ParityPhase::Bubble, ParityResult::Unhandled},
    {3, 0, ParityEvent::KeyUp, ParityPhase::Bubble, ParityResult::Unhandled},
    {4, 0, ParityEvent::KeyDown, ParityPhase::Preview, ParityResult::Unhandled},
    {4, 6, ParityEvent::KeyDown, ParityPhase::Preview, ParityResult::Unhandled},
    {4, 6, ParityEvent::KeyDown, ParityPhase::Bubble, ParityResult::Handled},
    {4, 6, ParityEvent::Navigation, ParityPhase::Bubble, ParityResult::Escape},
    {4, 0, ParityEvent::Navigation, ParityPhase::Bubble, ParityResult::Escape},
    {4, 6, ParityEvent::FocusLost, ParityPhase::Direct, ParityResult::None},
    {4, 2, ParityEvent::FocusReceived, ParityPhase::Direct, ParityResult::None},
    {5, 2, ParityEvent::KeyUp, ParityPhase::Bubble, ParityResult::Unhandled},
    {5, 0, ParityEvent::KeyUp, ParityPhase::Bubble, ParityResult::Unhandled},
    {6, 0, ParityEvent::KeyDown, ParityPhase::Preview, ParityResult::Unhandled},
    {6, 2, ParityEvent::KeyDown, ParityPhase::Preview, ParityResult::Unhandled},
    {6, 2, ParityEvent::KeyDown, ParityPhase::Bubble, ParityResult::Handled},
    {6, 2, ParityEvent::Navigation, ParityPhase::Bubble, ParityResult::Escape},
    {6, 0, ParityEvent::Navigation, ParityPhase::Bubble, ParityResult::Escape},
    {6, 2, ParityEvent::FocusLost, ParityPhase::Direct, ParityResult::None},
    {6, 6, ParityEvent::FocusReceived, ParityPhase::Direct, ParityResult::None},
    {7, 6, ParityEvent::KeyUp, ParityPhase::Bubble, ParityResult::Unhandled},
    {7, 0, ParityEvent::KeyUp, ParityPhase::Bubble, ParityResult::Unhandled},
};
inline constexpr UserLine SkipDisabledCollapsedUsers[] = {
    {0, NoIndex, NoIndex, ParityFocusCause::None},
    {0, NoIndex, 2, ParityFocusCause::Direct},
    {0, NoIndex, 6, ParityFocusCause::Navigation},
    {0, NoIndex, 6, ParityFocusCause::Navigation},
    {0, NoIndex, 2, ParityFocusCause::Navigation},
    {0, NoIndex, 2, ParityFocusCause::Navigation},
    {0, NoIndex, 6, ParityFocusCause::Navigation},
    {0, NoIndex, 6, ParityFocusCause::Navigation},
};
inline constexpr StateLine SkipDisabledCollapsedStates[] = {
    {0, Span<const UserLine>(SkipDisabledCollapsedUsers + 0, 1), NoIndex},
    {1, Span<const UserLine>(SkipDisabledCollapsedUsers + 1, 1), NoIndex},
    {2, Span<const UserLine>(SkipDisabledCollapsedUsers + 2, 1), NoIndex},
    {3, Span<const UserLine>(SkipDisabledCollapsedUsers + 3, 1), NoIndex},
    {4, Span<const UserLine>(SkipDisabledCollapsedUsers + 4, 1), NoIndex},
    {5, Span<const UserLine>(SkipDisabledCollapsedUsers + 5, 1), NoIndex},
    {6, Span<const UserLine>(SkipDisabledCollapsedUsers + 6, 1), NoIndex},
    {7, Span<const UserLine>(SkipDisabledCollapsedUsers + 7, 1), NoIndex},
};
inline constexpr SceneDesc SkipDisabledCollapsedScene = {"SkipDisabledCollapsed", ParitySuite::Focus, 200.0f, 60.0f, 1.0f, 1.0f, 1, SkipDisabledCollapsedNodes, SkipDisabledCollapsedSteps, SkipDisabledCollapsedLayout, SkipDisabledCollapsedRecords, SkipDisabledCollapsedStates};

inline constexpr NodeDesc TabWithAltNodes[] = {
    {.id = "root", .type = NodeType::Probe, .parent = NoIndex, .visibility = ParityVisibility::Visible, .probe = {.size = {0.0f, 0.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}},
    {.id = "row", .type = NodeType::HStack, .parent = 0, .visibility = ParityVisibility::Visible, .stack = {.flow = ParityFlow::Inherit}},
    {.id = "a", .type = NodeType::Probe, .parent = 1, .visibility = ParityVisibility::Visible, .probe = {.size = {30.0f, 20.0f}, .focusable = true, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.rule = SlotRule::Auto, .weight = 1.0f, .shrink = 1.0f, .minSize = 0.0f, .maxSize = 0.0f, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
    {.id = "b", .type = NodeType::Probe, .parent = 1, .visibility = ParityVisibility::Visible, .probe = {.size = {30.0f, 20.0f}, .focusable = true, .handles = 0, .previewHandles = 0, .captures = 0, .releases = 0, .keyNavigation = true}, .slot = {.rule = SlotRule::Auto, .weight = 1.0f, .shrink = 1.0f, .minSize = 0.0f, .maxSize = 0.0f, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
};
inline constexpr StepDesc TabWithAltSteps[] = {
    {"enter", StepKind::Move, 190.0f, 50.0f, ParityButton::Left, "", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"focus", StepKind::Focus, 0.0f, 0.0f, ParityButton::Left, "", 2, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"alt", StepKind::KeyDown, 0.0f, 0.0f, ParityButton::Left, "LeftAlt", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"tab", StepKind::KeyDown, 0.0f, 0.0f, ParityButton::Left, "Tab", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"tabUp", StepKind::KeyUp, 0.0f, 0.0f, ParityButton::Left, "Tab", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
    {"altUp", StepKind::KeyUp, 0.0f, 0.0f, ParityButton::Left, "LeftAlt", NoIndex, 0, 0.0f, 0, ParityVisibility::Visible, true, true},
};
inline constexpr LayoutLine TabWithAltLayout[] = {
    {0, 0.0f, 0.0f, 200.0f, 60.0f, 1.0f},
    {1, 0.0f, 0.0f, 200.0f, 60.0f, 1.0f},
    {2, 0.0f, 0.0f, 30.0f, 60.0f, 1.0f},
    {3, 30.0f, 0.0f, 30.0f, 60.0f, 1.0f},
};
inline constexpr RecordLine TabWithAltRecords[] = {
    {0, 0, ParityEvent::PointerEnter, ParityPhase::Direct, ParityResult::None},
    {0, 0, ParityEvent::PointerMove, ParityPhase::Bubble, ParityResult::Unhandled},
    {1, 2, ParityEvent::FocusReceived, ParityPhase::Direct, ParityResult::None},
    {2, 0, ParityEvent::KeyDown, ParityPhase::Preview, ParityResult::Unhandled},
    {2, 2, ParityEvent::KeyDown, ParityPhase::Preview, ParityResult::Unhandled},
    {2, 2, ParityEvent::KeyDown, ParityPhase::Bubble, ParityResult::Unhandled},
    {2, 0, ParityEvent::KeyDown, ParityPhase::Bubble, ParityResult::Unhandled},
    {3, 0, ParityEvent::KeyDown, ParityPhase::Preview, ParityResult::Unhandled},
    {3, 2, ParityEvent::KeyDown, ParityPhase::Preview, ParityResult::Unhandled},
    {3, 2, ParityEvent::KeyDown, ParityPhase::Bubble, ParityResult::Unhandled},
    {3, 0, ParityEvent::KeyDown, ParityPhase::Bubble, ParityResult::Unhandled},
    {4, 2, ParityEvent::KeyUp, ParityPhase::Bubble, ParityResult::Unhandled},
    {4, 0, ParityEvent::KeyUp, ParityPhase::Bubble, ParityResult::Unhandled},
    {5, 2, ParityEvent::KeyUp, ParityPhase::Bubble, ParityResult::Unhandled},
    {5, 0, ParityEvent::KeyUp, ParityPhase::Bubble, ParityResult::Unhandled},
};
inline constexpr UserLine TabWithAltUsers[] = {
    {0, NoIndex, NoIndex, ParityFocusCause::None},
    {0, NoIndex, 2, ParityFocusCause::Direct},
    {0, NoIndex, 2, ParityFocusCause::Direct},
    {0, NoIndex, 2, ParityFocusCause::Direct},
    {0, NoIndex, 2, ParityFocusCause::Direct},
    {0, NoIndex, 2, ParityFocusCause::Direct},
};
inline constexpr StateLine TabWithAltStates[] = {
    {0, Span<const UserLine>(TabWithAltUsers + 0, 1), NoIndex},
    {1, Span<const UserLine>(TabWithAltUsers + 1, 1), NoIndex},
    {2, Span<const UserLine>(TabWithAltUsers + 2, 1), NoIndex},
    {3, Span<const UserLine>(TabWithAltUsers + 3, 1), NoIndex},
    {4, Span<const UserLine>(TabWithAltUsers + 4, 1), NoIndex},
    {5, Span<const UserLine>(TabWithAltUsers + 5, 1), NoIndex},
};
inline constexpr SceneDesc TabWithAltScene = {"TabWithAlt", ParitySuite::Focus, 200.0f, 60.0f, 1.0f, 1.0f, 1, TabWithAltNodes, TabWithAltSteps, TabWithAltLayout, TabWithAltRecords, TabWithAltStates};

inline constexpr SceneDesc Scenes[] = {
    StackAutoFillMaxScene,
    StackShortSpaceScene,
    StackFillContentGrowScene,
    StackMinMaxScene,
    VStackPaddingAlignScene,
    HStackPaddingAlignScene,
    StackRightToLeftScene,
    VStackRightToLeftScene,
    StackCollapsedScene,
    BoxSizesScene,
    BoxAspectScene,
    OverlayZOrderScene,
    DpiOneHalfScene,
    DpiTwoScene,
    AppScaleScene,
    SetDpiStepScene,
    CanvasPointScene,
    CanvasStretchScene,
    CanvasStretchShortScene,
    CanvasZOrderScene,
    CanvasAutoSizeScene,
    CanvasDesiredScene,
    GridMeasureScene,
    GridSpanScene,
    GridFillScene,
    GridFillShortScene,
    GridFillEndScene,
    GridLayerScene,
    GridAlignNudgeScene,
    GridCollapsedColumnScene,
    GridDesiredScene,
    WrapBasicScene,
    WrapSlotRulesScene,
    WrapAllottedScene,
    VWrapBasicScene,
    WrapDesiredScene,
    WrapLineAlignScene,
    WrapLineEndScene,
    WrapLineFillScene,
    WrapRightToLeftScene,
    VWrapRightToLeftScene,
    WrapRightToLeftAlignScene,
    WrapFillNotLastScene,
    WrapCollapsedScene,
    VWrapCollapsedScene,
    VWrapAllottedFillScene,
    FitModesScene,
    FitUserDirectionScene,
    FitUserIgnoresDirectionScene,
    FitDirectionModesScene,
    FitAlignScene,
    FitDesiredScene,
    FitIgnoreInheritedScaleScene,
    FitIgnoreInheritedModesScene,
    ScaleLayerScene,
    PointerDownUpScene,
    TunnelBubbleScene,
    PreviewStopsScene,
    CaptureOutsideScene,
    CaptureRepressScene,
    CaptureChildScene,
    CaptureReleaseOverScene,
    CaptureKeepOnUpScene,
    VisibilityKindsScene,
    OverlayLayersScene,
    DisabledPathScene,
    FocusNonFocusableScene,
    PreprocessorPointerKeyScene,
    PreprocessorMoveScene,
    PreprocessorMoveFrameScene,
    FrameVisibilityScene,
    FrameUnchangedScene,
    FrameEnabledScene,
    FrameDuringCaptureScene,
    DisableHolderScene,
    MenuOutsidePressScene,
    MenuInsidePressScene,
    MenuOutsideEmptyScene,
    MenuOpenUnfocusedScene,
    TabOrderScene,
    TabNestedScene,
    BubbleConvertScene,
    GeometricStaggerScene,
    RuleEscapeScene,
    RuleStopScene,
    RuleWrapScene,
    RuleExplicitScene,
    RuleCustomScene,
    RuleCustomBoundaryScene,
    WindowFocusTabScene,
    WindowFocusShiftTabScene,
    WindowFocusArrowsScene,
    WindowFocusFromElementScene,
    FocusDisabledDirectScene,
    WindowConvertScene,
    DisabledHolderTabScene,
    DisabledHolderAncestorKeyScene,
    TwoUsersScene,
    SkipDisabledCollapsedScene,
    TabWithAltScene,
};
// clang-format on

} // namespace rocks::ui::ue_parity

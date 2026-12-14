// Generated file. Do not edit by hand: Rocks.ToolTests ue-ui-parity-tables --root . --write
// Generator version 1. Unreal Engine 5.8.4 changelist 58902052.
// Scenes: Extras/UeUiParityDump/Scenes. Baselines: Extras/UeUiParityDump/Baselines.
#pragma once

#include "UeParityTypes.h"

namespace rocks::ui::ue_parity {

// clang-format off
inline constexpr NodeDesc StackAutoFillMaxNodes[] = {
    {.id = "stack", .type = NodeType::VStack, .parent = NoIndex, .visibility = ParityVisibility::Visible, .stack = {.flow = ParityFlow::Inherit}},
    {.id = "auto", .type = NodeType::Probe, .parent = 0, .visibility = ParityVisibility::Visible, .probe = {.size = {40.0f, 20.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0}, .slot = {.rule = SlotRule::Auto, .weight = 1.0f, .shrink = 1.0f, .minSize = 0.0f, .maxSize = 0.0f, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
    {.id = "fill1", .type = NodeType::Probe, .parent = 0, .visibility = ParityVisibility::Visible, .probe = {.size = {30.0f, 10.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0}, .slot = {.rule = SlotRule::Fill, .weight = 1.0f, .shrink = 1.0f, .minSize = 0.0f, .maxSize = 0.0f, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
    {.id = "fill2", .type = NodeType::Probe, .parent = 0, .visibility = ParityVisibility::Visible, .probe = {.size = {30.0f, 10.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0}, .slot = {.rule = SlotRule::Fill, .weight = 2.0f, .shrink = 2.0f, .minSize = 0.0f, .maxSize = 50.0f, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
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
    {.id = "auto", .type = NodeType::Probe, .parent = 0, .visibility = ParityVisibility::Visible, .probe = {.size = {40.0f, 10.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0}, .slot = {.rule = SlotRule::Auto, .weight = 1.0f, .shrink = 1.0f, .minSize = 0.0f, .maxSize = 0.0f, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
    {.id = "content1", .type = NodeType::Probe, .parent = 0, .visibility = ParityVisibility::Visible, .probe = {.size = {50.0f, 10.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0}, .slot = {.rule = SlotRule::FillContent, .weight = 1.0f, .shrink = 1.0f, .minSize = 0.0f, .maxSize = 0.0f, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
    {.id = "content2", .type = NodeType::Probe, .parent = 0, .visibility = ParityVisibility::Visible, .probe = {.size = {50.0f, 10.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0}, .slot = {.rule = SlotRule::FillContent, .weight = 1.0f, .shrink = 3.0f, .minSize = 0.0f, .maxSize = 0.0f, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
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
    {.id = "content1", .type = NodeType::Probe, .parent = 0, .visibility = ParityVisibility::Visible, .probe = {.size = {30.0f, 10.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0}, .slot = {.rule = SlotRule::FillContent, .weight = 1.0f, .shrink = 1.0f, .minSize = 0.0f, .maxSize = 0.0f, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
    {.id = "content2", .type = NodeType::Probe, .parent = 0, .visibility = ParityVisibility::Visible, .probe = {.size = {50.0f, 10.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0}, .slot = {.rule = SlotRule::FillContent, .weight = 3.0f, .shrink = 3.0f, .minSize = 0.0f, .maxSize = 0.0f, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
    {.id = "fill", .type = NodeType::Probe, .parent = 0, .visibility = ParityVisibility::Visible, .probe = {.size = {10.0f, 10.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0}, .slot = {.rule = SlotRule::Fill, .weight = 1.0f, .shrink = 1.0f, .minSize = 0.0f, .maxSize = 0.0f, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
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
    {.id = "autoMax", .type = NodeType::Probe, .parent = 0, .visibility = ParityVisibility::Visible, .probe = {.size = {20.0f, 60.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0}, .slot = {.rule = SlotRule::Auto, .weight = 1.0f, .shrink = 1.0f, .minSize = 0.0f, .maxSize = 40.0f, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
    {.id = "fillMin", .type = NodeType::Probe, .parent = 0, .visibility = ParityVisibility::Visible, .probe = {.size = {20.0f, 10.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0}, .slot = {.rule = SlotRule::Fill, .weight = 1.0f, .shrink = 1.0f, .minSize = 80.0f, .maxSize = 0.0f, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
    {.id = "fillMax", .type = NodeType::Probe, .parent = 0, .visibility = ParityVisibility::Visible, .probe = {.size = {20.0f, 10.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0}, .slot = {.rule = SlotRule::Fill, .weight = 1.0f, .shrink = 1.0f, .minSize = 0.0f, .maxSize = 30.0f, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
    {.id = "fill", .type = NodeType::Probe, .parent = 0, .visibility = ParityVisibility::Visible, .probe = {.size = {20.0f, 10.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0}, .slot = {.rule = SlotRule::Fill, .weight = 2.0f, .shrink = 2.0f, .minSize = 0.0f, .maxSize = 0.0f, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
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
    {.id = "center", .type = NodeType::Probe, .parent = 0, .visibility = ParityVisibility::Visible, .probe = {.size = {30.0f, 20.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0}, .slot = {.rule = SlotRule::Auto, .weight = 1.0f, .shrink = 1.0f, .minSize = 0.0f, .maxSize = 0.0f, .padding = {5.0f, 6.0f, 7.0f, 8.0f}, .hAlign = ParityAlign::Center, .vAlign = ParityAlign::Fill}},
    {.id = "end", .type = NodeType::Probe, .parent = 0, .visibility = ParityVisibility::Visible, .probe = {.size = {30.0f, 20.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0}, .slot = {.rule = SlotRule::Auto, .weight = 1.0f, .shrink = 1.0f, .minSize = 0.0f, .maxSize = 0.0f, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::End, .vAlign = ParityAlign::Start}},
    {.id = "fillCenter", .type = NodeType::Probe, .parent = 0, .visibility = ParityVisibility::Visible, .probe = {.size = {20.0f, 20.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0}, .slot = {.rule = SlotRule::Fill, .weight = 1.0f, .shrink = 1.0f, .minSize = 0.0f, .maxSize = 0.0f, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Start, .vAlign = ParityAlign::Center}},
    {.id = "fillEnd", .type = NodeType::Probe, .parent = 0, .visibility = ParityVisibility::Visible, .probe = {.size = {20.0f, 20.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0}, .slot = {.rule = SlotRule::Fill, .weight = 1.0f, .shrink = 1.0f, .minSize = 0.0f, .maxSize = 0.0f, .padding = {3.0f, 4.0f, 5.0f, 6.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::End}},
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
    {.id = "top", .type = NodeType::Probe, .parent = 0, .visibility = ParityVisibility::Visible, .probe = {.size = {20.0f, 20.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0}, .slot = {.rule = SlotRule::Auto, .weight = 1.0f, .shrink = 1.0f, .minSize = 0.0f, .maxSize = 0.0f, .padding = {5.0f, 6.0f, 7.0f, 8.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Start}},
    {.id = "center", .type = NodeType::Probe, .parent = 0, .visibility = ParityVisibility::Visible, .probe = {.size = {20.0f, 20.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0}, .slot = {.rule = SlotRule::Auto, .weight = 1.0f, .shrink = 1.0f, .minSize = 0.0f, .maxSize = 0.0f, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Center}},
    {.id = "fillRight", .type = NodeType::Probe, .parent = 0, .visibility = ParityVisibility::Visible, .probe = {.size = {20.0f, 20.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0}, .slot = {.rule = SlotRule::Fill, .weight = 1.0f, .shrink = 1.0f, .minSize = 0.0f, .maxSize = 0.0f, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::End, .vAlign = ParityAlign::End}},
    {.id = "fillCenter", .type = NodeType::Probe, .parent = 0, .visibility = ParityVisibility::Visible, .probe = {.size = {20.0f, 20.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0}, .slot = {.rule = SlotRule::Fill, .weight = 1.0f, .shrink = 1.0f, .minSize = 0.0f, .maxSize = 0.0f, .padding = {2.0f, 0.0f, 8.0f, 0.0f}, .hAlign = ParityAlign::Center, .vAlign = ParityAlign::Fill}},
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
    {.id = "first", .type = NodeType::Probe, .parent = 0, .visibility = ParityVisibility::Visible, .probe = {.size = {20.0f, 10.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0}, .slot = {.rule = SlotRule::Auto, .weight = 1.0f, .shrink = 1.0f, .minSize = 0.0f, .maxSize = 0.0f, .padding = {4.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
    {.id = "inner", .type = NodeType::HStack, .parent = 0, .visibility = ParityVisibility::Visible, .stack = {.flow = ParityFlow::Inherit}, .slot = {.rule = SlotRule::Auto, .weight = 1.0f, .shrink = 1.0f, .minSize = 0.0f, .maxSize = 0.0f, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
    {.id = "innerA", .type = NodeType::Probe, .parent = 2, .visibility = ParityVisibility::Visible, .probe = {.size = {10.0f, 10.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0}, .slot = {.rule = SlotRule::Auto, .weight = 1.0f, .shrink = 1.0f, .minSize = 0.0f, .maxSize = 0.0f, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
    {.id = "innerB", .type = NodeType::Probe, .parent = 2, .visibility = ParityVisibility::Visible, .probe = {.size = {15.0f, 10.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0}, .slot = {.rule = SlotRule::Auto, .weight = 1.0f, .shrink = 1.0f, .minSize = 0.0f, .maxSize = 0.0f, .padding = {3.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
    {.id = "layers", .type = NodeType::Overlay, .parent = 0, .visibility = ParityVisibility::Visible, .slot = {.rule = SlotRule::Fill, .weight = 1.0f, .shrink = 1.0f, .minSize = 0.0f, .maxSize = 0.0f, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
    {.id = "layerStart", .type = NodeType::Probe, .parent = 5, .visibility = ParityVisibility::Visible, .probe = {.size = {10.0f, 10.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0}, .slot = {.padding = {5.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Start, .vAlign = ParityAlign::Fill}},
    {.id = "layerEnd", .type = NodeType::Probe, .parent = 5, .visibility = ParityVisibility::Visible, .probe = {.size = {10.0f, 10.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0}, .slot = {.padding = {0.0f, 0.0f, 7.0f, 0.0f}, .hAlign = ParityAlign::End, .vAlign = ParityAlign::Fill}},
    {.id = "layerCenter", .type = NodeType::Probe, .parent = 5, .visibility = ParityVisibility::Visible, .probe = {.size = {10.0f, 10.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0}, .slot = {.padding = {2.0f, 0.0f, 8.0f, 0.0f}, .hAlign = ParityAlign::Center, .vAlign = ParityAlign::Fill}},
    {.id = "box", .type = NodeType::Box, .parent = 0, .visibility = ParityVisibility::Visible, .box = {.width = 40.0f, .height = NoSize, .minWidth = NoSize, .minHeight = NoSize, .maxWidth = NoSize, .maxHeight = NoSize, .minAspect = NoSize, .maxAspect = NoSize, .padding = {6.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Start, .vAlign = ParityAlign::Fill}, .slot = {.rule = SlotRule::Auto, .weight = 1.0f, .shrink = 1.0f, .minSize = 0.0f, .maxSize = 0.0f, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
    {.id = "boxed", .type = NodeType::Probe, .parent = 9, .visibility = ParityVisibility::Visible, .probe = {.size = {10.0f, 10.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0}},
    {.id = "ltr", .type = NodeType::HStack, .parent = 0, .visibility = ParityVisibility::Visible, .stack = {.flow = ParityFlow::LeftToRight}, .slot = {.rule = SlotRule::Auto, .weight = 1.0f, .shrink = 1.0f, .minSize = 0.0f, .maxSize = 0.0f, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
    {.id = "ltrA", .type = NodeType::Probe, .parent = 11, .visibility = ParityVisibility::Visible, .probe = {.size = {10.0f, 10.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0}, .slot = {.rule = SlotRule::Auto, .weight = 1.0f, .shrink = 1.0f, .minSize = 0.0f, .maxSize = 0.0f, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
    {.id = "ltrB", .type = NodeType::Probe, .parent = 11, .visibility = ParityVisibility::Visible, .probe = {.size = {12.0f, 10.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0}, .slot = {.rule = SlotRule::Auto, .weight = 1.0f, .shrink = 1.0f, .minSize = 0.0f, .maxSize = 0.0f, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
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
    {.id = "start", .type = NodeType::Probe, .parent = 0, .visibility = ParityVisibility::Visible, .probe = {.size = {20.0f, 10.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0}, .slot = {.rule = SlotRule::Auto, .weight = 1.0f, .shrink = 1.0f, .minSize = 0.0f, .maxSize = 0.0f, .padding = {5.0f, 0.0f, 9.0f, 0.0f}, .hAlign = ParityAlign::Start, .vAlign = ParityAlign::Fill}},
    {.id = "end", .type = NodeType::Probe, .parent = 0, .visibility = ParityVisibility::Visible, .probe = {.size = {20.0f, 10.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0}, .slot = {.rule = SlotRule::Auto, .weight = 1.0f, .shrink = 1.0f, .minSize = 0.0f, .maxSize = 0.0f, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::End, .vAlign = ParityAlign::Fill}},
    {.id = "center", .type = NodeType::Probe, .parent = 0, .visibility = ParityVisibility::Visible, .probe = {.size = {20.0f, 10.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0}, .slot = {.rule = SlotRule::Auto, .weight = 1.0f, .shrink = 1.0f, .minSize = 0.0f, .maxSize = 0.0f, .padding = {5.0f, 0.0f, 9.0f, 0.0f}, .hAlign = ParityAlign::Center, .vAlign = ParityAlign::Fill}},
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
    {.id = "first", .type = NodeType::Probe, .parent = 0, .visibility = ParityVisibility::Visible, .probe = {.size = {20.0f, 10.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0}, .slot = {.rule = SlotRule::Auto, .weight = 1.0f, .shrink = 1.0f, .minSize = 0.0f, .maxSize = 0.0f, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
    {.id = "collapsed", .type = NodeType::Probe, .parent = 0, .visibility = ParityVisibility::Collapsed, .probe = {.size = {20.0f, 30.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0}, .slot = {.rule = SlotRule::Auto, .weight = 1.0f, .shrink = 1.0f, .minSize = 0.0f, .maxSize = 0.0f, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
    {.id = "hidden", .type = NodeType::Probe, .parent = 0, .visibility = ParityVisibility::Hidden, .probe = {.size = {20.0f, 30.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0}, .slot = {.rule = SlotRule::Auto, .weight = 1.0f, .shrink = 1.0f, .minSize = 0.0f, .maxSize = 0.0f, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
    {.id = "collapsedRow", .type = NodeType::HStack, .parent = 0, .visibility = ParityVisibility::Collapsed, .stack = {.flow = ParityFlow::Inherit}, .slot = {.rule = SlotRule::Fill, .weight = 1.0f, .shrink = 1.0f, .minSize = 0.0f, .maxSize = 0.0f, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
    {.id = "underCollapsed", .type = NodeType::Probe, .parent = 4, .visibility = ParityVisibility::Visible, .probe = {.size = {10.0f, 10.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0}, .slot = {.rule = SlotRule::Auto, .weight = 1.0f, .shrink = 1.0f, .minSize = 0.0f, .maxSize = 0.0f, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
    {.id = "fill", .type = NodeType::Probe, .parent = 0, .visibility = ParityVisibility::HitTestInvisible, .probe = {.size = {20.0f, 10.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0}, .slot = {.rule = SlotRule::Fill, .weight = 1.0f, .shrink = 1.0f, .minSize = 0.0f, .maxSize = 0.0f, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
    {.id = "wrapper", .type = NodeType::Probe, .parent = 0, .visibility = ParityVisibility::Visible, .probe = {.size = {5.0f, 5.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0}, .slot = {.rule = SlotRule::Auto, .weight = 1.0f, .shrink = 1.0f, .minSize = 0.0f, .maxSize = 0.0f, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
    {.id = "collapsedChild", .type = NodeType::Probe, .parent = 7, .visibility = ParityVisibility::Collapsed, .probe = {.size = {50.0f, 50.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0}},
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
    {.id = "fixedChild", .type = NodeType::Probe, .parent = 1, .visibility = ParityVisibility::Visible, .probe = {.size = {10.0f, 10.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0}},
    {.id = "minMax", .type = NodeType::Box, .parent = 0, .visibility = ParityVisibility::Visible, .box = {.width = NoSize, .height = NoSize, .minWidth = 60.0f, .minHeight = NoSize, .maxWidth = NoSize, .maxHeight = 15.0f, .minAspect = NoSize, .maxAspect = NoSize, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::End, .vAlign = ParityAlign::Start}, .slot = {.rule = SlotRule::Auto, .weight = 1.0f, .shrink = 1.0f, .minSize = 0.0f, .maxSize = 0.0f, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Start, .vAlign = ParityAlign::Fill}},
    {.id = "minMaxChild", .type = NodeType::Probe, .parent = 3, .visibility = ParityVisibility::Visible, .probe = {.size = {20.0f, 40.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0}},
    {.id = "maxWidth", .type = NodeType::Box, .parent = 0, .visibility = ParityVisibility::Visible, .box = {.width = NoSize, .height = NoSize, .minWidth = NoSize, .minHeight = 25.0f, .maxWidth = 30.0f, .maxHeight = NoSize, .minAspect = NoSize, .maxAspect = NoSize, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}, .slot = {.rule = SlotRule::Auto, .weight = 1.0f, .shrink = 1.0f, .minSize = 0.0f, .maxSize = 0.0f, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Start, .vAlign = ParityAlign::Fill}},
    {.id = "maxWidthChild", .type = NodeType::Probe, .parent = 5, .visibility = ParityVisibility::Visible, .probe = {.size = {80.0f, 10.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0}},
    {.id = "empty", .type = NodeType::Box, .parent = 0, .visibility = ParityVisibility::Visible, .box = {.width = 15.0f, .height = 12.0f, .minWidth = NoSize, .minHeight = NoSize, .maxWidth = NoSize, .maxHeight = NoSize, .minAspect = NoSize, .maxAspect = NoSize, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}, .slot = {.rule = SlotRule::Auto, .weight = 1.0f, .shrink = 1.0f, .minSize = 0.0f, .maxSize = 0.0f, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Start, .vAlign = ParityAlign::Fill}},
    {.id = "fill", .type = NodeType::Box, .parent = 0, .visibility = ParityVisibility::Visible, .box = {.width = NoSize, .height = NoSize, .minWidth = NoSize, .minHeight = NoSize, .maxWidth = NoSize, .maxHeight = NoSize, .minAspect = NoSize, .maxAspect = NoSize, .padding = {10.0f, 10.0f, 10.0f, 10.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}, .slot = {.rule = SlotRule::Fill, .weight = 1.0f, .shrink = 1.0f, .minSize = 0.0f, .maxSize = 0.0f, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
    {.id = "fillChild", .type = NodeType::Probe, .parent = 8, .visibility = ParityVisibility::Visible, .probe = {.size = {10.0f, 10.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0}},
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
    {.id = "wideChild", .type = NodeType::Probe, .parent = 1, .visibility = ParityVisibility::Visible, .probe = {.size = {10.0f, 10.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0}},
    {.id = "tall", .type = NodeType::Box, .parent = 0, .visibility = ParityVisibility::Visible, .box = {.width = NoSize, .height = NoSize, .minWidth = NoSize, .minHeight = NoSize, .maxWidth = NoSize, .maxHeight = NoSize, .minAspect = NoSize, .maxAspect = 0.5f, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}, .slot = {.rule = SlotRule::Fill, .weight = 1.0f, .shrink = 1.0f, .minSize = 0.0f, .maxSize = 0.0f, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
    {.id = "tallChild", .type = NodeType::Probe, .parent = 3, .visibility = ParityVisibility::Visible, .probe = {.size = {10.0f, 10.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0}},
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
    {.id = "high", .type = NodeType::Probe, .parent = 0, .visibility = ParityVisibility::Visible, .probe = {.size = {40.0f, 40.0f}, .focusable = false, .handles = EventBit(ParityEvent::PointerDown) | EventBit(ParityEvent::PointerUp), .previewHandles = 0, .captures = 0}, .slot = {.padding = {10.0f, 10.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Start, .vAlign = ParityAlign::Start, .hasZOrder = true, .zOrder = 5}},
    {.id = "next", .type = NodeType::Probe, .parent = 0, .visibility = ParityVisibility::Visible, .probe = {.size = {40.0f, 40.0f}, .focusable = false, .handles = EventBit(ParityEvent::PointerDown) | EventBit(ParityEvent::PointerUp), .previewHandles = 0, .captures = 0}, .slot = {.padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Start, .vAlign = ParityAlign::Start}},
    {.id = "low", .type = NodeType::Probe, .parent = 0, .visibility = ParityVisibility::Visible, .probe = {.size = {40.0f, 40.0f}, .focusable = false, .handles = EventBit(ParityEvent::PointerDown) | EventBit(ParityEvent::PointerUp), .previewHandles = 0, .captures = 0}, .slot = {.padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Start, .vAlign = ParityAlign::Start, .hasZOrder = true, .zOrder = -2}},
    {.id = "corner", .type = NodeType::Probe, .parent = 0, .visibility = ParityVisibility::Visible, .probe = {.size = {20.0f, 20.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0}, .slot = {.padding = {0.0f, 0.0f, 5.0f, 5.0f}, .hAlign = ParityAlign::End, .vAlign = ParityAlign::End}},
    {.id = "middle", .type = NodeType::Probe, .parent = 0, .visibility = ParityVisibility::Visible, .probe = {.size = {20.0f, 10.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0}, .slot = {.padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Center, .vAlign = ParityAlign::Center}},
};
inline constexpr StepDesc OverlayZOrderSteps[] = {
    {"move", StepKind::Move, 20.0f, 20.0f, ParityButton::Left, "", NoIndex, 0, 0.0f},
    {"down", StepKind::Down, 20.0f, 20.0f, ParityButton::Left, "", NoIndex, 0, 0.0f},
    {"up", StepKind::Up, 20.0f, 20.0f, ParityButton::Left, "", NoIndex, 0, 0.0f},
    {"moveLow", StepKind::Move, 5.0f, 5.0f, ParityButton::Left, "", NoIndex, 0, 0.0f},
    {"downLow", StepKind::Down, 5.0f, 5.0f, ParityButton::Left, "", NoIndex, 0, 0.0f},
    {"upLow", StepKind::Up, 5.0f, 5.0f, ParityButton::Left, "", NoIndex, 0, 0.0f},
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
    {0, Span<const UserLine>(OverlayZOrderUsers + 0, 1)},
    {1, Span<const UserLine>(OverlayZOrderUsers + 1, 1)},
    {2, Span<const UserLine>(OverlayZOrderUsers + 2, 1)},
    {3, Span<const UserLine>(OverlayZOrderUsers + 3, 1)},
    {4, Span<const UserLine>(OverlayZOrderUsers + 4, 1)},
    {5, Span<const UserLine>(OverlayZOrderUsers + 5, 1)},
};
inline constexpr SceneDesc OverlayZOrderScene = {"OverlayZOrder", ParitySuite::Layout, 100.0f, 100.0f, 1.0f, 1.0f, 1, OverlayZOrderNodes, OverlayZOrderSteps, OverlayZOrderLayout, OverlayZOrderRecords, OverlayZOrderStates};

inline constexpr NodeDesc DpiOneHalfNodes[] = {
    {.id = "row", .type = NodeType::HStack, .parent = NoIndex, .visibility = ParityVisibility::Visible, .stack = {.flow = ParityFlow::Inherit}},
    {.id = "a", .type = NodeType::Probe, .parent = 0, .visibility = ParityVisibility::Visible, .probe = {.size = {30.0f, 20.0f}, .focusable = false, .handles = EventBit(ParityEvent::PointerDown) | EventBit(ParityEvent::PointerUp), .previewHandles = 0, .captures = 0}, .slot = {.rule = SlotRule::Auto, .weight = 1.0f, .shrink = 1.0f, .minSize = 0.0f, .maxSize = 0.0f, .padding = {3.0f, 2.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
    {.id = "b", .type = NodeType::Probe, .parent = 0, .visibility = ParityVisibility::Visible, .probe = {.size = {10.0f, 10.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0}, .slot = {.rule = SlotRule::Fill, .weight = 1.0f, .shrink = 1.0f, .minSize = 0.0f, .maxSize = 0.0f, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Center}},
};
inline constexpr StepDesc DpiOneHalfSteps[] = {
    {"move", StepKind::Move, 20.0f, 10.0f, ParityButton::Left, "", NoIndex, 0, 0.0f},
    {"down", StepKind::Down, 20.0f, 10.0f, ParityButton::Left, "", NoIndex, 0, 0.0f},
    {"up", StepKind::Up, 20.0f, 10.0f, ParityButton::Left, "", NoIndex, 0, 0.0f},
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
    {0, Span<const UserLine>(DpiOneHalfUsers + 0, 1)},
    {1, Span<const UserLine>(DpiOneHalfUsers + 1, 1)},
    {2, Span<const UserLine>(DpiOneHalfUsers + 2, 1)},
};
inline constexpr SceneDesc DpiOneHalfScene = {"DpiOneHalf", ParitySuite::Layout, 100.0f, 60.0f, 1.5f, 1.0f, 1, DpiOneHalfNodes, DpiOneHalfSteps, DpiOneHalfLayout, DpiOneHalfRecords, DpiOneHalfStates};

inline constexpr NodeDesc DpiTwoNodes[] = {
    {.id = "stack", .type = NodeType::VStack, .parent = NoIndex, .visibility = ParityVisibility::Visible, .stack = {.flow = ParityFlow::Inherit}},
    {.id = "a", .type = NodeType::Probe, .parent = 0, .visibility = ParityVisibility::Visible, .probe = {.size = {30.0f, 15.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0}, .slot = {.rule = SlotRule::Auto, .weight = 1.0f, .shrink = 1.0f, .minSize = 0.0f, .maxSize = 0.0f, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Center, .vAlign = ParityAlign::Fill}},
    {.id = "b", .type = NodeType::Probe, .parent = 0, .visibility = ParityVisibility::Visible, .probe = {.size = {10.0f, 10.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0}, .slot = {.rule = SlotRule::Fill, .weight = 1.0f, .shrink = 1.0f, .minSize = 0.0f, .maxSize = 0.0f, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
};
inline constexpr LayoutLine DpiTwoLayout[] = {
    {0, 0.0f, 0.0f, 120.0f, 80.0f, 2.0f},
    {1, 90.0f, 0.0f, 30.0f, 15.0f, 2.0f},
    {2, 0.0f, 30.0f, 120.0f, 65.0f, 2.0f},
};
inline constexpr SceneDesc DpiTwoScene = {"DpiTwo", ParitySuite::Layout, 120.0f, 80.0f, 2.0f, 1.0f, 1, DpiTwoNodes, {}, DpiTwoLayout, {}, {}};

inline constexpr NodeDesc AppScaleNodes[] = {
    {.id = "row", .type = NodeType::HStack, .parent = NoIndex, .visibility = ParityVisibility::Visible, .stack = {.flow = ParityFlow::Inherit}},
    {.id = "a", .type = NodeType::Probe, .parent = 0, .visibility = ParityVisibility::Visible, .probe = {.size = {40.0f, 20.0f}, .focusable = false, .handles = EventBit(ParityEvent::PointerDown) | EventBit(ParityEvent::PointerUp), .previewHandles = 0, .captures = 0}, .slot = {.rule = SlotRule::Auto, .weight = 1.0f, .shrink = 1.0f, .minSize = 0.0f, .maxSize = 0.0f, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
    {.id = "b", .type = NodeType::Probe, .parent = 0, .visibility = ParityVisibility::Visible, .probe = {.size = {10.0f, 10.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0}, .slot = {.rule = SlotRule::Fill, .weight = 1.0f, .shrink = 1.0f, .minSize = 0.0f, .maxSize = 0.0f, .padding = {4.0f, 4.0f, 4.0f, 4.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
};
inline constexpr StepDesc AppScaleSteps[] = {
    {"move", StepKind::Move, 45.0f, 20.0f, ParityButton::Left, "", NoIndex, 0, 0.0f},
    {"down", StepKind::Down, 45.0f, 20.0f, ParityButton::Left, "", NoIndex, 0, 0.0f},
    {"up", StepKind::Up, 45.0f, 20.0f, ParityButton::Left, "", NoIndex, 0, 0.0f},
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
    {0, Span<const UserLine>(AppScaleUsers + 0, 1)},
    {1, Span<const UserLine>(AppScaleUsers + 1, 1)},
    {2, Span<const UserLine>(AppScaleUsers + 2, 1)},
};
inline constexpr SceneDesc AppScaleScene = {"AppScale", ParitySuite::Layout, 200.0f, 100.0f, 1.0f, 1.25f, 1, AppScaleNodes, AppScaleSteps, AppScaleLayout, AppScaleRecords, AppScaleStates};

inline constexpr NodeDesc SetDpiStepNodes[] = {
    {.id = "row", .type = NodeType::HStack, .parent = NoIndex, .visibility = ParityVisibility::Visible, .stack = {.flow = ParityFlow::Inherit}},
    {.id = "a", .type = NodeType::Probe, .parent = 0, .visibility = ParityVisibility::Visible, .probe = {.size = {30.0f, 20.0f}, .focusable = false, .handles = EventBit(ParityEvent::PointerDown) | EventBit(ParityEvent::PointerUp), .previewHandles = 0, .captures = 0}, .slot = {.rule = SlotRule::Auto, .weight = 1.0f, .shrink = 1.0f, .minSize = 0.0f, .maxSize = 0.0f, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
    {.id = "b", .type = NodeType::Probe, .parent = 0, .visibility = ParityVisibility::Visible, .probe = {.size = {10.0f, 10.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0}, .slot = {.rule = SlotRule::Fill, .weight = 1.0f, .shrink = 1.0f, .minSize = 0.0f, .maxSize = 0.0f, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
};
inline constexpr StepDesc SetDpiStepSteps[] = {
    {"grow", StepKind::SetDpi, 0.0f, 0.0f, ParityButton::Left, "", NoIndex, 0, 2.0f},
    {"move", StepKind::Move, 25.0f, 10.0f, ParityButton::Left, "", NoIndex, 0, 0.0f},
    {"down", StepKind::Down, 25.0f, 10.0f, ParityButton::Left, "", NoIndex, 0, 0.0f},
    {"up", StepKind::Up, 25.0f, 10.0f, ParityButton::Left, "", NoIndex, 0, 0.0f},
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
    {0, Span<const UserLine>(SetDpiStepUsers + 0, 1)},
    {1, Span<const UserLine>(SetDpiStepUsers + 1, 1)},
    {2, Span<const UserLine>(SetDpiStepUsers + 2, 1)},
    {3, Span<const UserLine>(SetDpiStepUsers + 3, 1)},
};
inline constexpr SceneDesc SetDpiStepScene = {"SetDpiStep", ParitySuite::Layout, 100.0f, 60.0f, 1.0f, 1.0f, 1, SetDpiStepNodes, SetDpiStepSteps, SetDpiStepLayout, SetDpiStepRecords, SetDpiStepStates};

inline constexpr NodeDesc PointerDownUpNodes[] = {
    {.id = "root", .type = NodeType::Probe, .parent = NoIndex, .visibility = ParityVisibility::Visible, .probe = {.size = {0.0f, 0.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0}},
    {.id = "row", .type = NodeType::HStack, .parent = 0, .visibility = ParityVisibility::Visible, .stack = {.flow = ParityFlow::Inherit}},
    {.id = "a", .type = NodeType::Probe, .parent = 1, .visibility = ParityVisibility::Visible, .probe = {.size = {50.0f, 50.0f}, .focusable = false, .handles = EventBit(ParityEvent::PointerDown) | EventBit(ParityEvent::PointerUp), .previewHandles = 0, .captures = 0}, .slot = {.rule = SlotRule::Auto, .weight = 1.0f, .shrink = 1.0f, .minSize = 0.0f, .maxSize = 0.0f, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
    {.id = "b", .type = NodeType::Probe, .parent = 1, .visibility = ParityVisibility::Visible, .probe = {.size = {50.0f, 50.0f}, .focusable = false, .handles = 0, .previewHandles = 0, .captures = 0}, .slot = {.rule = SlotRule::Auto, .weight = 1.0f, .shrink = 1.0f, .minSize = 0.0f, .maxSize = 0.0f, .padding = {0.0f, 0.0f, 0.0f, 0.0f}, .hAlign = ParityAlign::Fill, .vAlign = ParityAlign::Fill}},
};
inline constexpr StepDesc PointerDownUpSteps[] = {
    {"moveB", StepKind::Move, 75.0f, 25.0f, ParityButton::Left, "", NoIndex, 0, 0.0f},
    {"downB", StepKind::Down, 75.0f, 25.0f, ParityButton::Left, "", NoIndex, 0, 0.0f},
    {"upB", StepKind::Up, 75.0f, 25.0f, ParityButton::Left, "", NoIndex, 0, 0.0f},
    {"moveA", StepKind::Move, 25.0f, 25.0f, ParityButton::Left, "", NoIndex, 0, 0.0f},
    {"downA", StepKind::Down, 25.0f, 25.0f, ParityButton::Left, "", NoIndex, 0, 0.0f},
    {"upA", StepKind::Up, 25.0f, 25.0f, ParityButton::Left, "", NoIndex, 0, 0.0f},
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
inline constexpr SceneDesc PointerDownUpScene = {"PointerDownUp", ParitySuite::Routing, 200.0f, 100.0f, 1.0f, 1.0f, 1, PointerDownUpNodes, PointerDownUpSteps, PointerDownUpLayout, PointerDownUpRecords, PointerDownUpStates};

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
    PointerDownUpScene,
};
// clang-format on

} // namespace rocks::ui::ue_parity

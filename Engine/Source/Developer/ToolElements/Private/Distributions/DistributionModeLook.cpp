#include "DistributionModeLook.h"

#include <Localization/Loc.h>
#include <ToolElements/Distributions/DistributionIcons.h>

namespace rocks::ui {

namespace {

// 형태 셋이 채널 하나·하나로·채널마다·색 순서로 넷씩이다.
constexpr usize DistributionLookColumns = 4;

struct DistributionLook {
    TextLiteral name;
    TextLiteral description;
};

constexpr DistributionLook DistributionLooks[] = {
    {Loc("ToolElements.DistributionMode.Constant", "Constant"),
     Loc("ToolElements.DistributionMode.ConstantToolTip", "A single constant value.")},
    {Loc("ToolElements.DistributionMode.UniformConstant", "Uniform Constant"),
     Loc("ToolElements.DistributionMode.UniformConstantToolTip",
         "A constant value applied to all channels.")},
    {Loc("ToolElements.DistributionMode.PerChannelConstant", "Per-Channel Constant"),
     Loc("ToolElements.DistributionMode.PerChannelConstantToolTip",
         "A constant value for each channel.")},
    {Loc("ToolElements.DistributionMode.ColorConstant", "Color Constant"),
     Loc("ToolElements.DistributionMode.ColorConstantToolTip", "A constant color.")},
    {Loc("ToolElements.DistributionMode.Range", "Range"),
     Loc("ToolElements.DistributionMode.RangeToolTip", "A minimum and a maximum value.")},
    {Loc("ToolElements.DistributionMode.UniformRange", "Uniform Range"),
     Loc("ToolElements.DistributionMode.UniformRangeToolTip",
         "A minimum and a maximum value applied to all channels.")},
    {Loc("ToolElements.DistributionMode.PerChannelRange", "Per-Channel Range"),
     Loc("ToolElements.DistributionMode.PerChannelRangeToolTip",
         "A minimum and a maximum value for each channel.")},
    {Loc("ToolElements.DistributionMode.ColorRange", "Color Range"),
     Loc("ToolElements.DistributionMode.ColorRangeToolTip", "A minimum and a maximum color.")},
    {Loc("ToolElements.DistributionMode.Curve", "Curve"),
     Loc("ToolElements.DistributionMode.CurveToolTip", "A value that follows a curve.")},
    {Loc("ToolElements.DistributionMode.UniformCurve", "Uniform Curve"),
     Loc("ToolElements.DistributionMode.UniformCurveToolTip",
         "All channels follow the same curve.")},
    {Loc("ToolElements.DistributionMode.PerChannelCurve", "Per-Channel Curve"),
     Loc("ToolElements.DistributionMode.PerChannelCurveToolTip",
         "Each channel follows its own curve.")},
    {Loc("ToolElements.DistributionMode.ColorGradient", "Color Gradient"),
     Loc("ToolElements.DistributionMode.ColorGradientToolTip", "A color that follows a gradient.")},
};

constexpr VectorImageKey DistributionModeIcons[] = {
    icons::DistributionConstant,        icons::DistributionConstantPerChannel,
    icons::DistributionConstantColor,   icons::DistributionRange,
    icons::DistributionRangePerChannel, icons::DistributionRangeColor,
    icons::DistributionCurve,           icons::DistributionCurvePerChannel,
    icons::DistributionGradient};
constexpr usize DistributionIconColumns = 3;

const DistributionLook& FindLook(const DistributionMode& mode, bool single) noexcept {
    const usize column = single ? 0 : static_cast<usize>(mode.layout) + 1;
    return DistributionLooks[static_cast<usize>(mode.form) * DistributionLookColumns + column];
}

} // namespace

Text DistributionModeName(const DistributionMode& mode, bool single) noexcept {
    return FindLook(mode, single).name;
}

Text DistributionModeDescription(const DistributionMode& mode, bool single) noexcept {
    return FindLook(mode, single).description;
}

VectorImageKey DistributionModeIcon(const DistributionMode& mode) noexcept {
    return DistributionModeIcons[static_cast<usize>(mode.form) * DistributionIconColumns +
                                 static_cast<usize>(mode.layout)];
}

} // namespace rocks::ui

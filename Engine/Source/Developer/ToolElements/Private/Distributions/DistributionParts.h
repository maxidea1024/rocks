#pragma once

#include <ToolElements/Colors/ColorPickerButton.h>
#include <ToolElements/Curves/CurvePreview.h>
#include <ToolElements/Curves/GradientEditor.h>
#include <ToolElements/Distributions/DistributionSource.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Controls/NumericEntryBox.h>
#include <UiFramework/Controls/VectorInputBox.h>
#include <UiFramework/Layout/Grid.h>
#include <UiFramework/Layout/StackPanel.h>
#include <UiFramework/Text/TextLabel.h>

namespace rocks::ui {

// 방식 하나의 칸들이다(DistributionValueBox만 쓴다). content만 트리에 붙고 나머지는 그 안을
// 가리킨다.
struct DistributionParts {
    SharedPtr<Element> content;
    // 한 줄에 놓인 칸이나 세로로 쌓은 미리보기다. 최소와 최대를 두 줄에 놓으면 null이다.
    SharedPtr<StackPanel> stack;
    // 최소와 최대를 두 줄에 놓은 표다.
    SharedPtr<Grid> grid;
    // 범위의 이름과 칸이다.
    SharedPtr<TextLabel> labels[DistributionEndCount];
    SharedPtr<Element> ends[DistributionEndCount];
    SharedPtr<NumericEntryBox> numbers[DistributionEndCount];
    SharedPtr<VectorInputBox> vectors[DistributionEndCount];
    SharedPtr<ColorPickerButton> colors[DistributionEndCount];
    SharedPtr<CurvePreview> previews[MaxDistributionChannels];
    SharedPtr<Button> previewButtons[MaxDistributionChannels];
    SharedPtr<GradientEditor> gradient;
};

} // namespace rocks::ui

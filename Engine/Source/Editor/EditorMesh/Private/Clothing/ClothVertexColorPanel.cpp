#include "ClothVertexColorPanel.h"

#include "ClothFieldRow.h"

#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Localization/Loc.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Controls/NumericEntryBox.h>
#include <UiFramework/Controls/TextComboBox.h>
#include <UiFramework/Popups/TextToolTip.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks::editor {

namespace {

// 범주와 칸의 글이다(UE FCopyVertexColorToClothParams의 범주·속성 이름과 도움말).
constexpr TextLiteral VertexColorHeadingText =
    Loc("MeshEditor.ClothVertexColor.Heading", "Copy Vertex Colors");
constexpr TextLiteral VertexColorChannelText =
    Loc("MeshEditor.ClothVertexColor.Channel", "Color Channel");
constexpr TextLiteral VertexColorChannelToolTipText =
    Loc("MeshEditor.ClothVertexColor.ChannelToolTip", "Color channel to copy from vertex colors.");
constexpr TextLiteral VertexColorScaleText =
    Loc("MeshEditor.ClothVertexColor.Scale", "Scaling Factor");
constexpr TextLiteral VertexColorScaleToolTipText =
    Loc("MeshEditor.ClothVertexColor.ScaleToolTip",
        "Scaling factor applied to vertex colours (in range 0-1) before applying to mask.");
constexpr TextLiteral VertexColorCopyText = Loc("MeshEditor.ClothVertexColor.Copy", "Copy");
constexpr TextLiteral VertexColorCopyToolTipText =
    Loc("MeshEditor.ClothVertexColor.CopyToolTip",
        "Copy vertex colors from selected channel to this mask.");

// ClothColorChannel 차례다.
constexpr TextLiteral VertexColorChannelNames[] = {
    Loc("MeshEditor.ClothVertexColor.Red", "Red"),
    Loc("MeshEditor.ClothVertexColor.Green", "Green"),
    Loc("MeshEditor.ClothVertexColor.Blue", "Blue"),
    Loc("MeshEditor.ClothVertexColor.Alpha", "Alpha"),
};
constexpr StringView VertexColorChannelOptions[] = {"Red", "Green", "Blue", "Alpha"};
constexpr usize VertexColorChannelCount = 4;

constexpr double VertexColorDefaultScale = 1.0;

} // namespace

ClothVertexColorPanel::ClothVertexColorPanel(Allocator& allocator) noexcept
    : StackPanel(allocator, ui::StackDirection::Vertical), allocator_(allocator) {
}

Result<SharedPtr<ClothVertexColorPanel>> ClothVertexColorPanel::Make(Allocator& allocator,
                                                                     Args&& args) noexcept {
    using PanelResult = Result<SharedPtr<ClothVertexColorPanel>>;
    if (!args.shaper || !args.onCopy.IsBound()) {
        return PanelResult::Failure(ErrorCode::InvalidArgument);
    }

    auto panel = SharedPtr<ClothVertexColorPanel>::TryMake(allocator, allocator);
    if (!panel) {
        return PanelResult::Failure(panel.Error());
    }

    panel.Value()->args_ = Move(args);
    if (auto built = panel.Value()->Build(); !built) {
        return PanelResult::Failure(built.Error());
    }

    return PanelResult::Success(Move(panel.Value()));
}

Result<void> ClothVertexColorPanel::Build() noexcept {
    auto made = AddClothHeading(*this, allocator_, args_.shaper, Text(VertexColorHeadingText));
    if (made) {
        made = AddChannelRow();
    }

    if (made) {
        made = AddScaleRow();
    }

    return made ? AddCopyRow() : Move(made);
}

Result<void> ClothVertexColorPanel::AddChannelRow() noexcept {
    auto combo = SharedPtr<ui::TextComboBox>::TryMake(allocator_, allocator_, args_.shaper);
    if (!combo) {
        return Result<void>::Failure(combo.Error());
    }

    if (auto ready = combo.Value()->Initialize(
            {.options = VertexColorChannelOptions,
             .selected = 0,
             .labelFor = ui::TextComboBox::LabelFactory::CreateLambda([](usize index) noexcept {
                 return index < VertexColorChannelCount ? Text(VertexColorChannelNames[index])
                                                        : Text();
             })});
        !ready) {
        return ready;
    }

    channel_ = combo.Value();
    return AddClothFieldRow(*this, allocator_, args_.shaper, Text(VertexColorChannelText),
                            Text(VertexColorChannelToolTipText), SharedPtr<ui::Element>(channel_));
}

Result<void> ClothVertexColorPanel::AddScaleRow() noexcept {
    auto box = SharedPtr<ui::NumericEntryBox>::TryMake(allocator_, allocator_, args_.shaper,
                                                       args_.platform);
    if (!box) {
        return Result<void>::Failure(box.Error());
    }

    ui::NumericEntryBox& entry = *box.Value();
    auto made = entry.Initialize(ui::NormalFontSize, true);
    if (made) {
        made = entry.SetNumericKind(ui::NumericKind::Float);
    }

    if (made) {
        made = entry.SetValue(VertexColorDefaultScale);
    }

    if (!made) {
        return made;
    }

    scale_ = box.Value();
    return AddClothFieldRow(*this, allocator_, args_.shaper, Text(VertexColorScaleText),
                            Text(VertexColorScaleToolTipText), SharedPtr<ui::Element>(scale_));
}

Result<void> ClothVertexColorPanel::AddCopyRow() noexcept {
    ClothVertexColorPanel* self = this;
    auto button =
        AddClothButton(*this, allocator_, args_.shaper, Text(VertexColorCopyText),
                       Delegate<void()>::CreateLambda([self]() noexcept { self->Copy(); }));
    if (!button) {
        return Result<void>::Failure(button.Error());
    }

    copy_ = button.Value();
    return ui::SetTextToolTip(*copy_, allocator_, args_.shaper, Text(VertexColorCopyToolTipText));
}

void ClothVertexColorPanel::Copy() noexcept {
    const auto channel = static_cast<ClothColorChannel>(channel_->SelectedIndex());
    const Optional<double> scale = scale_->Value();
    args_.onCopy.Execute(
        channel, static_cast<float>(scale.HasValue() ? scale.Value() : VertexColorDefaultScale));
}

Vec2 ClothVertexColorPanel::ComputeDesiredSize(float scale) const noexcept {
    const Vec2 size = StackPanel::ComputeDesiredSize(scale);
    return {math::Max(size.x, ClothSettingsPanelMinWidth), size.y};
}

ui::TextComboBox* ClothVertexColorPanel::Channel() const noexcept {
    return channel_.Get();
}

ui::NumericEntryBox* ClothVertexColorPanel::ScalingFactor() const noexcept {
    return scale_.Get();
}

ui::Button* ClothVertexColorPanel::CopyButton() const noexcept {
    return copy_.Get();
}

} // namespace rocks::editor

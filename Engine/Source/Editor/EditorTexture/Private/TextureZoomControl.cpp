#include "TextureZoomControl.h"

#include "TextureEditorPreferences.h"
#include "TexturePreviewPanel.h"

#include <Core/Delegate.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <EditorTexture/TextureEditorIds.h>
#include <Localization/Loc.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Application/Commands.h>
#include <UiFramework/Controls/ComboButton.h>
#include <UiFramework/Controls/Slider.h>
#include <UiFramework/Layout/HorizontalStack.h>
#include <UiFramework/Menus/MenuBuilder.h>
#include <UiFramework/Menus/MenuContext.h>
#include <UiFramework/Menus/MenuPanel.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>

// 텍스처 편집기 툴바의 배율 칸이다(Docs/Design/TextureEditor.ko.md 3장 2).
namespace rocks::editor {

namespace {

namespace texture_zoom_control_file {

// UE MakeZoomControlWidget의 치수다(TextureEditorToolkit.cpp 3875–3917행). 막대는 폭 200을
// 바라지만 전체 폭 250에서 글과 콤보를 뺀 자리만 받는다.
constexpr float ZoomControlWidth = 250.0f;
constexpr float ZoomPartGap = 4.0f;
constexpr double ZoomPercentPerUnit = 100.0;

constexpr TextLiteral ZoomText = Loc("TextureEditor.ToolBar.Zoom", "Zoom");
constexpr TextLiteral ZoomPercentText = Loc("TextureEditor.ToolBar.ZoomPercent", "{Percent}%");
constexpr TextLiteral ZoomFitText = Loc("TextureEditor.ToolBar.ZoomFit", "Fit ({Percent}%)");
constexpr TextLiteral ZoomFillText = Loc("TextureEditor.ToolBar.ZoomFill", "Fill ({Percent}%)");

// 콤보에서 바로 고르는 배율이다(UE HandleZoomMenuEntryClicked).
struct ZoomPreset {
    int32 percent = 100;
    int32 octave = 0;
    TextLiteral toolTip;
};

constexpr ZoomPreset ZoomPresets[] = {
    {25, -2,
     Loc("TextureEditor.ToolBar.Zoom25ToolTip", "Show the texture at a quarter of its size.")},
    {50, -1, Loc("TextureEditor.ToolBar.Zoom50ToolTip", "Show the texture at half its size.")},
    {100, 0, Loc("TextureEditor.ToolBar.Zoom100ToolTip", "Show the texture in its original size.")},
    {200, 1, Loc("TextureEditor.ToolBar.Zoom200ToolTip", "Show the texture at twice its size.")},
    {400, 2,
     Loc("TextureEditor.ToolBar.Zoom400ToolTip", "Show the texture at four times its size.")},
};

SharedPtr<TexturePreviewPanel> LiveZoomPanel(const WeakPtr<TexturePreviewPanel>& panel) noexcept {
    SharedPtr<TexturePreviewPanel> live = panel.Lock();
    return live && !live->IsReleased() ? live : SharedPtr<TexturePreviewPanel>{};
}

Text ZoomPercentLabel(TextLiteral pattern, int32 percent) noexcept {
    return Text::Format(Text(pattern), {{"Percent", Text::Integer(percent)}});
}

Text ZoomLabel(const TextureViewLayout& layout) noexcept {
    const int32 percent = math::Max(math::RoundToInt32(layout.Zoom() * ZoomPercentPerUnit), 1);
    switch (layout.Fit()) {
    case TextureViewFit::ScaleToFit:
        return ZoomPercentLabel(ZoomFitText, percent);
    case TextureViewFit::ScaleToFill:
        return ZoomPercentLabel(ZoomFillText, percent);
    case TextureViewFit::Custom:
        break;
    }

    return ZoomPercentLabel(ZoomPercentText, percent);
}

} // namespace texture_zoom_control_file

} // namespace

using namespace texture_zoom_control_file;

TextureZoomControl::SliderAttribute::SliderAttribute(TextureZoomControl& owner) noexcept
    : AttributeBinding(owner), control_(owner) {
}

void TextureZoomControl::SliderAttribute::Start() noexcept {
    SetRegistered(true);
}

void TextureZoomControl::SliderAttribute::EvaluateValue() noexcept {
    control_.SyncSlider();
}

TextureZoomControl::TextureZoomControl(Allocator& allocator, SharedPtr<ui::TextShaper> shaper,
                                       const SharedPtr<TexturePreviewPanel>& panel,
                                       SharedPtr<ui::CommandList> commands,
                                       TextureEditorPreferences* preferences) noexcept
    : SizeBox(allocator), allocator_(allocator), shaper_(Move(shaper)), panel_(panel),
      commands_(Move(commands)), preferences_(preferences) {
}

void TextureZoomControl::SyncSlider() noexcept {
    if (const SharedPtr<TexturePreviewPanel> live = LiveZoomPanel(panel_)) {
        // [0, 1] 안이라 늘 받는 값이다.
        (void)slider_->SetValue(TextureZoomSliderOf(live->Layout().Zoom()));
    }
}

Result<void> TextureZoomControl::BuildSlider() noexcept {
    auto slider = SharedPtr<ui::Slider>::TryMake(allocator_, allocator_);
    if (!slider) {
        return Result<void>::Failure(slider.Error());
    }

    slider_ = Move(slider.Value());
    slider_->SetOnChanged(
        Delegate<void(float)>::CreateLambda([panel = panel_](float value) noexcept {
            if (const SharedPtr<TexturePreviewPanel> live = LiveZoomPanel(panel)) {
                live->SetZoomStep(TextureZoomStepOfSlider(value));
            }
        }));
    SyncSlider();
    sliderValue_.Start();
    return Result<void>::Success();
}

Result<void> TextureZoomControl::BuildCombo() noexcept {
    const SharedPtr<TexturePreviewPanel> shown = LiveZoomPanel(panel_);
    auto label = ui::MakePlainLabel(allocator_, shaper_,
                                    shown ? ZoomLabel(shown->Layout())
                                          : ZoomPercentLabel(ZoomPercentText, 100),
                                    ui::NormalFontSize);
    auto combo = SharedPtr<ui::ComboButton>::TryMake(allocator_, allocator_);
    if (!label || !combo) {
        return Result<void>::Failure(!label ? label.Error() : combo.Error());
    }

    combo_ = Move(combo.Value());
    Result<void> built = combo_->Construct({.content = label.Value(),
                                            .makeMenu = ui::MenuAnchor::MenuFactory::CreateRaw(
                                                this, &TextureZoomControl::MakeZoomMenu)});
    if (built) {
        built =
            combo_->SetThemeComboStyle(ui::SimpleComboBoxStyleName, ui::DefaultSimpleComboBoxStyle);
    }

    if (built) {
        percent_.Bind(label.Value(), shaper_, ui::NormalFontSize,
                      Delegate<Text()>::CreateLambda([panel = panel_]() noexcept {
                          const SharedPtr<TexturePreviewPanel> live = LiveZoomPanel(panel);
                          return live ? ZoomLabel(live->Layout()) : Text();
                      }));
    }

    return built;
}

Result<void> TextureZoomControl::Initialize() noexcept {
    if (combo_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (!shaper_ || !commands_ || preferences_ == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    Result<void> built = BuildSlider();
    if (built) {
        built = BuildCombo();
    }

    if (!built) {
        return built;
    }

    auto row = SharedPtr<ui::HorizontalStack>::TryMake(allocator_, allocator_);
    auto label = ui::MakePlainLabel(allocator_, shaper_, Text(ZoomText), ui::NormalFontSize);
    if (!row || !label) {
        return Result<void>::Failure(!row ? row.Error() : label.Error());
    }

    built = row.Value()->TryAddSlot(label.Value(), {.alignment = ui::StackAlignment::Center});
    if (built) {
        built = row.Value()->TryAddSlot(SharedPtr<ui::Element>(slider_),
                                        {.rule = ui::StackSizeRule::Fill,
                                         .before = ZoomPartGap,
                                         .after = ZoomPartGap,
                                         .alignment = ui::StackAlignment::Center});
    }

    if (built) {
        built = row.Value()->TryAddSlot(
            SharedPtr<ui::Element>(combo_),
            {.before = ZoomPartGap, .alignment = ui::StackAlignment::Center});
    }

    if (built) {
        built = SetWidthOverride(ZoomControlWidth);
    }

    return built ? TryAddChild(row.Value()) : Move(built);
}

Result<SharedPtr<ui::Element>> TextureZoomControl::MakeZoomMenu() noexcept {
    using Made = Result<SharedPtr<ui::Element>>;
    auto context = ui::MenuContext::ForElement(allocator_, *combo_, shaper_, *combo_);
    if (!context) {
        return Made::Failure(context.Error());
    }

    ui::MenuBuilder menu(context.Value(), combo_.Get());
    for (const ZoomPreset& preset : ZoomPresets) {
        ui::MenuAction action;
        action.toolTip = Text(preset.toolTip);
        action.execute = Delegate<void()>::CreateLambda(
            [panel = panel_, preferences = preferences_, octave = preset.octave]() noexcept {
                if (const SharedPtr<TexturePreviewPanel> live = LiveZoomPanel(panel)) {
                    live->SetZoomStep(octave * TextureZoomStepsPerOctave);
                    // 저장하지 못한 까닭은 preferences가 남긴다 — 이 창의 배율은 바뀌었다.
                    (void)preferences->SetFit(TextureViewFit::Custom);
                }
            });
        menu.AddEntry(ZoomPercentLabel(ZoomPercentText, preset.percent), Move(action));
    }

    menu.AddSeparator();
    menu.AddCommand(TextureScaleToFitCommand, *commands_, ui::MenuCheckKind::Radio);
    menu.AddCommand(TextureScaleToFillCommand, *commands_, ui::MenuCheckKind::Radio);
    auto made = menu.MakePanel();
    return made ? Made::Success(SharedPtr<ui::Element>(made.Value())) : Made::Failure(made.Error());
}

} // namespace rocks::editor

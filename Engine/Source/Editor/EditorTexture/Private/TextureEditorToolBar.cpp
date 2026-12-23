#include "TextureEditorToolBar.h"

#include "TexturePreviewPanel.h"

#include <Core/Delegate.h>
#include <Core/Move.h>
#include <EditorFramework/Rendering/ShellTexturePreview.h>
#include <EditorTexture/TextureEditorIds.h>
#include <GraphicsTypes/TextureDimension.h>
#include <Localization/Loc.h>
#include <PlatformWindow/Clipboard.h>
#include <ToolElements/ToolBars/ToolBarBuilder.h>
#include <UiCore/ColorRef.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiCore/Styles/StyleMetrics.h>
#include <UiCore/ThemeColors.h>
#include <UiCore/VectorImageKey.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Application/Commands.h>
#include <UiFramework/Application/Platform.h>
#include <UiFramework/Controls/CheckBox.h>
#include <UiFramework/Controls/SpinBox.h>
#include <UiFramework/Menus/MenuBuilder.h>
#include <UiFramework/Popups/ToolTip.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>

// 텍스처 편집기 툴바다(Docs/Design/TextureEditor.ko.md 3장 2).
namespace rocks::editor {

namespace {

constexpr ui::VectorImageKey TextureViewIcon = ui::VectorImageKey::FromPath("Viewport/Show");

constexpr TextLiteral MipLabel = Loc("TextureEditor.ToolBar.Mip", "Mip");
constexpr TextLiteral ExposureLabel = Loc("TextureEditor.ToolBar.Exposure", "Exposure");
constexpr TextLiteral SliceLabel = Loc("TextureEditor.ToolBar.Slice", "Slice");
constexpr TextLiteral CubeLabel = Loc("TextureEditor.ToolBar.Cube", "Cube");
constexpr TextLiteral FaceToolTip =
    Loc("TextureEditor.ToolBar.FaceToolTip", "Choose which cube face to show");
constexpr TextLiteral ViewLabel = Loc("TextureEditor.ToolBar.View", "View");
constexpr TextLiteral ViewToolTip =
    Loc("TextureEditor.ToolBar.ViewToolTip", "Zoom, background and sampling options");
constexpr TextLiteral ZoomHeading = Loc("TextureEditor.ToolBar.ZoomHeading", "Zoom");
constexpr TextLiteral MipHeading = Loc("TextureEditor.ToolBar.MipHeading", "Mip Level");
constexpr TextLiteral BackgroundHeading =
    Loc("TextureEditor.ToolBar.BackgroundHeading", "Background");
constexpr TextLiteral SamplingHeading = Loc("TextureEditor.ToolBar.SamplingHeading", "Sampling");
constexpr TextLiteral DisplayHeading = Loc("TextureEditor.ToolBar.DisplayHeading", "Display");

// 면 글이다(0 펼침, 1–6은 graphics::CubeFace 순서).
constexpr TextLiteral CubeFaceTexts[] = {
    Loc("TextureEditor.ToolBar.AllFaces", "All Faces"),
    Invariant("+X"),
    Invariant("-X"),
    Invariant("+Y"),
    Invariant("-Y"),
    Invariant("+Z"),
    Invariant("-Z"),
};
static_assert(sizeof(CubeFaceTexts) / sizeof(CubeFaceTexts[0]) == graphics::CubeFaceCount + 1);

// 숫자 칸 폭이다(논리 픽셀 — 네 자리 층 번호가 든다).
constexpr float ToolBarSpinWidth = 56.0f;

// 채널 단추 하나다.
struct ChannelButtonRow {
    render::TextureInspectorChannel channel;
    TextLiteral label;
    TextLiteral toolTip;
    // 켰을 때의 글자 색이다.
    ui::ThemeSlot color;
};

constexpr ChannelButtonRow ChannelButtonRows[] = {
    {render::TextureInspectorChannel::Red, Invariant("R"),
     Loc("TextureEditor.ToolBar.RedToolTip",
         "Show the red channel. Hold Alt to show only this channel"),
     ui::ThemeSlot::AccentRed},
    {render::TextureInspectorChannel::Green, Invariant("G"),
     Loc("TextureEditor.ToolBar.GreenToolTip",
         "Show the green channel. Hold Alt to show only this channel"),
     ui::ThemeSlot::AccentGreen},
    {render::TextureInspectorChannel::Blue, Invariant("B"),
     Loc("TextureEditor.ToolBar.BlueToolTip",
         "Show the blue channel. Hold Alt to show only this channel"),
     ui::ThemeSlot::AccentBlue},
    {render::TextureInspectorChannel::Alpha, Invariant("A"),
     Loc("TextureEditor.ToolBar.AlphaToolTip",
         "Show the alpha channel. Hold Alt to show only this channel"),
     ui::ThemeSlot::White},
};

using PanelRef = WeakPtr<TexturePreviewPanel>;

// 글 한 줄 툴팁을 단다(열 때 만든다).
Result<void> SetToolBarToolTip(ui::Element& element, Allocator& allocator,
                               const SharedPtr<ui::TextShaper>& shaper, TextLiteral text) noexcept {
    Allocator* memory = &allocator;
    return element.SetToolTipFactory(
        ui::Element::ToolTipFactory::CreateLambda(
            [memory, shaper, text]() noexcept -> Result<SharedPtr<ui::Element>> {
                auto label = ui::MakePlainLabel(*memory, shaper, Text(text), ui::ToolTipFontSize);
                auto tip = SharedPtr<ui::ToolTip>::TryMake(*memory, *memory);
                if (!label || !tip) {
                    return Result<SharedPtr<ui::Element>>::Failure(!label ? label.Error()
                                                                          : tip.Error());
                }

                ui::ToolTip::Args args;
                args.text = label.Value();
                if (auto built = tip.Value()->Construct(Move(args)); !built) {
                    return Result<SharedPtr<ui::Element>>::Failure(built.Error());
                }

                return Result<SharedPtr<ui::Element>>::Success(SharedPtr<ui::Element>(tip.Value()));
            }),
        Text(text));
}

// 채널 단추 모양이다: 켜면 글자가 그 채널 색이고 끄면 흐리다. 바탕은 다른 토글과 같다.
ui::CheckBoxStyle ChannelButtonStyle(ui::ThemeSlot color) noexcept {
    ui::CheckBoxStyle style = ui::DefaultToggleButtonCheckBoxAltStyle();
    const ui::ColorRef on = ui::ColorRef::FromTheme(color);
    style.foreground = ui::ColorRef{ui::ColorSource::SubduedForeground};
    style.checkedForeground = on;
    style.checkedHoveredForeground = on;
    style.checkedPressedForeground = on;
    const ui::StyleMetrics& metrics = ui::DefaultStyleMetrics();
    style.padding = Vec4(metrics.spacing.medium, metrics.spacing.xxSmall, metrics.spacing.medium,
                         metrics.spacing.xxSmall);
    return style;
}

Result<SharedPtr<ui::Element>> MakeChannelButton(Allocator& allocator, const PanelRef& panel,
                                                 const SharedPtr<ui::TextShaper>& shaper,
                                                 const ChannelButtonRow& row) noexcept {
    auto button = SharedPtr<ui::CheckBox>::TryMake(allocator, allocator);
    auto label = ui::MakeStyledLabel(
        allocator, shaper, Text(row.label),
        ui::FontStyle{.typeface = ui::Typeface::Bold, .size = ui::NormalFontSize});
    if (!button || !label) {
        return Result<SharedPtr<ui::Element>>::Failure(!button ? button.Error() : label.Error());
    }

    label.Value()->SetColor(ui::ColorRef{ui::ColorSource::Foreground});
    ui::CheckBox& box = *button.Value();
    Result<void> ready = box.SetCheckBoxStyle(ChannelButtonStyle(row.color));
    if (ready) {
        ready = box.TryAddChild(label.Value());
    }

    if (ready) {
        ready = SetToolBarToolTip(box, allocator, shaper, row.toolTip);
    }

    if (!ready) {
        return Result<SharedPtr<ui::Element>>::Failure(ready.Error());
    }

    const render::TextureInspectorChannel channel = row.channel;
    if (const SharedPtr<TexturePreviewPanel> shown = panel.Lock()) {
        box.SetEnabled(shown->UsesChannels());
    }

    box.BindState(Delegate<ui::CheckState()>::CreateLambda([panel, channel]() noexcept {
        const SharedPtr<TexturePreviewPanel> shown = panel.Lock();
        return shown && (shown->State().channels & static_cast<uint32>(channel)) != 0
                   ? ui::CheckState::Checked
                   : ui::CheckState::Unchecked;
    }));
    box.SetOnChanged(
        Delegate<void(ui::CheckState)>::CreateLambda([panel, channel](ui::CheckState) noexcept {
            const SharedPtr<TexturePreviewPanel> shown = panel.Lock();
            if (!shown || shown->IsReleased()) {
                return;
            }

            const ui::Application* app = ui::Application::Find(*shown);
            shown->PressChannel(channel, app != nullptr && app->IsAltDown(app->LastInputUser()));
        }));
    return Result<SharedPtr<ui::Element>>::Success(SharedPtr<ui::Element>(button.Value()));
}

// 숫자 칸의 값과 범위다.
struct SpinRange {
    ui::NumericKind kind = ui::NumericKind::Int32;
    double value = 0.0;
    double minimum = 0.0;
    double maximum = 0.0;
};

Result<SharedPtr<ui::Element>> MakeToolBarSpin(Allocator& allocator,
                                               const SharedPtr<ui::TextShaper>& shaper,
                                               const SpinRange& range,
                                               Delegate<void(double)>&& onChanged) noexcept {
    const ui::Platform platform{.readClipboardText = &platform::ReadClipboardText,
                                .writeClipboardText = &platform::WriteClipboardText};
    auto made = SharedPtr<ui::SpinBox>::TryMake(allocator, allocator, shaper, platform);
    if (!made) {
        return Result<SharedPtr<ui::Element>>::Failure(made.Error());
    }

    ui::SpinBox& spin = *made.Value();
    Result<void> ready = spin.Initialize(ui::NormalFontSize);
    if (ready) {
        ready = spin.SetNumericKind(range.kind);
    }

    if (ready) {
        ready = spin.SetValueRange(range.minimum, range.maximum);
    }

    if (ready) {
        ready = spin.SetMinDesiredWidth(ToolBarSpinWidth);
    }

    if (ready) {
        ready = spin.SetValue(range.value);
    }

    if (!ready) {
        return Result<SharedPtr<ui::Element>>::Failure(ready.Error());
    }

    spin.SetOnChanged(Move(onChanged));
    return Result<SharedPtr<ui::Element>>::Success(SharedPtr<ui::Element>(made.Value()));
}

// 화면의 값 하나를 움직이는 숫자 칸을 더한다.
template <class Set>
Result<void> AddToolBarSpin(ui::ToolBarBuilder& bar, Allocator& allocator, const Text& label,
                            const TextureEditorToolBarTarget& target, const SpinRange& range,
                            Set set) noexcept {
    const PanelRef panel(target.panel);
    auto factory = ui::ToolBarWidgetFactory::TryCreateLambda(
        allocator, [panel, shaper = target.shaper, range, set](Allocator& memory) noexcept {
            return MakeToolBarSpin(
                memory, shaper, range,
                Delegate<void(double)>::CreateLambda([panel, set](double value) noexcept {
                    const SharedPtr<TexturePreviewPanel> shown = panel.Lock();
                    if (shown && !shown->IsReleased()) {
                        set(*shown, value);
                    }
                }));
        });
    if (!factory) {
        return Result<void>::Failure(factory.Error());
    }

    bar.AddWidget(label, Move(factory.Value()));
    return Result<void>::Success();
}

Result<void> AddChannelButtons(ui::ToolBarBuilder& bar, Allocator& allocator,
                               const TextureEditorToolBarTarget& target) noexcept {
    const PanelRef panel(target.panel);
    for (const ChannelButtonRow& row : ChannelButtonRows) {
        const ChannelButtonRow* shown = &row;
        auto factory = ui::ToolBarWidgetFactory::TryCreateLambda(
            allocator, [panel, shaper = target.shaper, shown](Allocator& memory) noexcept {
                return MakeChannelButton(memory, panel, shaper, *shown);
            });
        if (!factory) {
            return Result<void>::Failure(factory.Error());
        }

        bar.AddWidget(Text(), Move(factory.Value()), true);
    }

    return Result<void>::Success();
}

Result<void> AddMipControls(ui::ToolBarBuilder& bar, Allocator& allocator,
                            const TextureEditorToolBarTarget& target,
                            const TextureRenderInfo& info) noexcept {
    bar.AddCommand(TextureFixedMipCommand, *target.commands, ui::MenuCheckKind::Check, {},
                   Text(MipLabel));
    if (!target.panel->State().fixedMip) {
        // 배율을 따르는 동안 고를 숫자가 없다(지금 mip은 화면 아래 글에 있다).
        return Result<void>::Success();
    }

    return AddToolBarSpin(bar, allocator, Text(), target,
                          {.value = static_cast<double>(target.panel->ShownMip()),
                           .minimum = static_cast<double>(info.baseMip),
                           .maximum = static_cast<double>(info.mips - 1)},
                          [](TexturePreviewPanel& shown, double value) noexcept {
                              shown.SetMip(static_cast<uint32>(value));
                          });
}

Result<void> FillFaces(ui::MenuBuilder& menu, const PanelRef& panel) noexcept {
    for (uint32 face = 0; face <= graphics::CubeFaceCount; ++face) {
        ui::MenuAction action;
        action.execute = Delegate<void()>::CreateLambda([panel, face]() noexcept {
            const SharedPtr<TexturePreviewPanel> shown = panel.Lock();
            if (shown && !shown->IsReleased()) {
                shown->SetFace(face);
            }
        });
        action.check = ui::MenuCheckKind::Radio;
        action.isChecked = Delegate<bool()>::CreateLambda([panel, face]() noexcept {
            const SharedPtr<TexturePreviewPanel> shown = panel.Lock();
            return shown && shown->State().face == face;
        });
        menu.AddEntry(Text(CubeFaceTexts[face]), Move(action));
    }

    return Result<void>::Success();
}

Result<void> FillView(ui::MenuBuilder& menu, const ui::CommandList& commands) noexcept {
    menu.BeginSection(Text(ZoomHeading));
    menu.AddCommand(TextureScaleToFitCommand, commands, ui::MenuCheckKind::Radio);
    menu.AddCommand(TextureScaleToFillCommand, commands, ui::MenuCheckKind::Radio);
    menu.AddCommand(TextureActualSizeCommand, commands, ui::MenuCheckKind::Radio);
    menu.AddSeparator();
    menu.AddCommand(TextureZoomInCommand, commands);
    menu.AddCommand(TextureZoomOutCommand, commands);

    menu.BeginSection(Text(MipHeading));
    menu.AddCommand(TextureFixedMipCommand, commands, ui::MenuCheckKind::Check);
    menu.AddCommand(TexturePreviousMipCommand, commands);
    menu.AddCommand(TextureNextMipCommand, commands);

    menu.BeginSection(Text(BackgroundHeading));
    menu.AddCommand(TextureCheckeredBackgroundCommand, commands, ui::MenuCheckKind::Radio);
    menu.AddCommand(TextureCheckeredFillBackgroundCommand, commands, ui::MenuCheckKind::Radio);
    menu.AddCommand(TextureSolidBackgroundCommand, commands, ui::MenuCheckKind::Radio);

    menu.BeginSection(Text(SamplingHeading));
    menu.AddCommand(TextureDefaultSamplingCommand, commands, ui::MenuCheckKind::Radio);
    menu.AddCommand(TextureNearestSamplingCommand, commands, ui::MenuCheckKind::Radio);

    menu.BeginSection(Text(DisplayHeading));
    menu.AddCommand(TextureDesaturateCommand, commands, ui::MenuCheckKind::Check);
    menu.AddCommand(TextureDrawBorderCommand, commands, ui::MenuCheckKind::Check);
    return Result<void>::Success();
}

bool IsCubeTexture(const TextureRenderInfo& info) noexcept {
    return info.dimension == graphics::TextureDimension::TextureCube ||
           info.dimension == graphics::TextureDimension::TextureCubeArray;
}

// 텍스처가 준비되어야 아는 칸이다(mip·노출·층·면).
Result<void> AddTextureControls(ui::ToolBarBuilder& bar, Allocator& allocator,
                                const TextureEditorToolBarTarget& target,
                                const TextureRenderInfo& info) noexcept {
    const TextureViewState& state = target.panel->State();
    if (info.mips > 1) {
        bar.AddSeparator();
        if (auto added = AddMipControls(bar, allocator, target, info); !added) {
            return added;
        }
    }

    if (TexturePreviewUsesExposure(info)) {
        bar.AddSeparator();
        if (auto added = AddToolBarSpin(bar, allocator, Text(ExposureLabel), target,
                                        {.kind = ui::NumericKind::Float,
                                         .value = static_cast<double>(state.exposure),
                                         .minimum = static_cast<double>(TextureViewMinExposure),
                                         .maximum = static_cast<double>(TextureViewMaxExposure)},
                                        [](TexturePreviewPanel& shown, double value) noexcept {
                                            shown.SetExposure(static_cast<float>(value));
                                        });
            !added) {
            return added;
        }
    }

    const bool isCube = IsCubeTexture(info);
    const uint32 slices = TextureViewSliceCount(info);
    if (slices > 1) {
        bar.AddSeparator();
        if (auto added =
                AddToolBarSpin(bar, allocator, Text(isCube ? CubeLabel : SliceLabel), target,
                               {.value = static_cast<double>(state.slice),
                                .maximum = static_cast<double>(slices - 1)},
                               [](TexturePreviewPanel& shown, double value) noexcept {
                                   shown.SetSlice(static_cast<uint32>(value));
                               });
            !added) {
            return added;
        }
    }

    if (isCube) {
        bar.AddSeparator();
        const PanelRef panel(target.panel);
        bar.AddComboButton(Text(CubeFaceTexts[state.face]), {},
                           ui::MenuFill::CreateLambda([panel](ui::MenuBuilder& menu) noexcept {
                               return FillFaces(menu, panel);
                           }),
                           Text(FaceToolTip));
    }

    return Result<void>::Success();
}

} // namespace

Result<void> AppendTextureEditorToolBar(ui::ToolBarBuilder& bar, Allocator& allocator,
                                        const TextureEditorToolBarTarget& target) noexcept {
    if (!target.panel || !target.commands || !target.shaper) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    bar.BeginSection(TextureEditorViewSection);
    if (auto added = AddChannelButtons(bar, allocator, target); !added) {
        return added;
    }

    if (const TextureRenderInfo* info = target.panel->Info()) {
        if (auto added = AddTextureControls(bar, allocator, target, *info); !added) {
            return added;
        }
    }

    bar.AddSeparator();
    const SharedPtr<ui::CommandList> commands = target.commands;
    bar.AddComboButton(Text(ViewLabel), TextureViewIcon,
                       ui::MenuFill::CreateLambda([commands](ui::MenuBuilder& menu) noexcept {
                           return FillView(menu, *commands);
                       }),
                       Text(ViewToolTip));
    return Result<void>::Success();
}

} // namespace rocks::editor

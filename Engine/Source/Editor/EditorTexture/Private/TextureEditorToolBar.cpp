#include "TextureEditorToolBar.h"

#include "TextureMipControl.h"
#include "TexturePreviewPanel.h"
#include "TextureZoomControl.h"

#include <Core/Delegate.h>
#include <Core/Move.h>
#include <EditorFramework/Rendering/ShellTexturePreview.h>
#include <EditorTexture/TextureEditorIds.h>
#include <GraphicsTypes/TextureDimension.h>
#include <Localization/Loc.h>
#include <PlatformWindow/Clipboard.h>
#include <ToolElements/ToolBars/ToolBarBuilder.h>
#include <UiCore/ColorRef.h>
#include <UiCore/Styles/CoreIcons.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiCore/Styles/StyleBrush.h>
#include <UiCore/ThemeColors.h>
#include <UiCore/VectorImageKey.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Application/Commands.h>
#include <UiFramework/Application/Platform.h>
#include <UiFramework/Controls/CheckBox.h>
#include <UiFramework/Controls/SpinBox.h>
#include <UiFramework/Layout/HorizontalStack.h>
#include <UiFramework/Layout/SizeBox.h>
#include <UiFramework/Menus/MenuBuilder.h>
#include <UiFramework/Popups/TextToolTip.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>

// 텍스처 편집기 툴바다(Docs/Design/TextureEditor.ko.md 3장 2).
namespace rocks::editor {

namespace {

constexpr ui::VectorImageKey TextureReimportIcon =
    ui::VectorImageKey::FromPath("MeshEditor/Reimport");

constexpr TextLiteral ExposureLabel = Loc("TextureEditor.ToolBar.ExposureBias", "Exposure Bias");
constexpr TextLiteral SliceLabel = Loc("TextureEditor.ToolBar.Slice", "Slice");
constexpr TextLiteral CubeLabel = Loc("TextureEditor.ToolBar.Cube", "Cube");
constexpr TextLiteral FaceLabel = Loc("TextureEditor.ToolBar.Face", "Face");
constexpr TextLiteral FaceToolTip =
    Loc("TextureEditor.ToolBar.FaceToolTip", "Show one cube face: +X, -X, +Y, -Y, +Z or -Z");
constexpr TextLiteral ViewLabel = Loc("TextureEditor.ToolBar.ViewSettings", "View Settings");
constexpr TextLiteral ViewToolTip =
    Loc("TextureEditor.ToolBar.ViewSettingsToolTip", "Background and sampling options");
constexpr TextLiteral ViewportHeading =
    Loc("TextureEditor.ToolBar.ViewportHeading", "Viewport Options");
constexpr TextLiteral BackgroundLabel = Loc("TextureEditor.ToolBar.Background", "Background");
constexpr TextLiteral BackgroundToolTip =
    Loc("TextureEditor.ToolBar.BackgroundToolTip", "Set the viewport's background");
constexpr TextLiteral SamplingLabel = Loc("TextureEditor.ToolBar.Sampling", "Sampling Mode");
constexpr TextLiteral SamplingToolTip =
    Loc("TextureEditor.ToolBar.SamplingToolTip", "Set the texture sampling mode");

// UE TextureEditorToolkit.cpp의 칸 치수다(논리 픽셀).
constexpr float FaceCellWidth = 212.0f;
constexpr float ValueCellWidth = 160.0f;
constexpr float CellGap = 4.0f;
constexpr float CellCheckGap = 2.0f;
constexpr float ExposureLeadingGap = 8.0f;
constexpr float ChannelButtonGap = 2.0f;
// 채널 단추의 글꼴 크기·여백·바탕 불투명도다(UE "TextureEditor.ChannelButtonStyle").
constexpr float ChannelFontSize = 12.0f;
constexpr Vec4 ChannelButtonPadding{8.0f, 4.0f, 8.0f, 4.0f};
constexpr float ChannelOnAlpha = 0.8f;

// 채널 단추 하나다.
struct ChannelButtonRow {
    render::TextureInspectorChannel channel;
    TextLiteral label;
    TextLiteral toolTip;
    // 켰을 때의 바탕색이다.
    LinearColor color;
};

constexpr ChannelButtonRow ChannelButtonRows[] = {
    {render::TextureInspectorChannel::Red, Invariant("R"),
     Loc("TextureEditor.ToolBar.RedToolTip",
         "Show the red channel. Hold Alt to show only this channel"),
     LinearColor{1.0f, 0.0f, 0.0f, 1.0f}},
    {render::TextureInspectorChannel::Green, Invariant("G"),
     Loc("TextureEditor.ToolBar.GreenToolTip",
         "Show the green channel. Hold Alt to show only this channel"),
     LinearColor{0.0f, 1.0f, 0.0f, 1.0f}},
    {render::TextureInspectorChannel::Blue, Invariant("B"),
     Loc("TextureEditor.ToolBar.BlueToolTip",
         "Show the blue channel. Hold Alt to show only this channel"),
     LinearColor{0.0f, 0.0f, 1.0f, 1.0f}},
    {render::TextureInspectorChannel::Alpha, Invariant("A"),
     Loc("TextureEditor.ToolBar.AlphaToolTip",
         "Show the alpha channel. Hold Alt to show only this channel"),
     LinearColor{1.0f, 1.0f, 1.0f, 1.0f}},
};

using PanelRef = WeakPtr<TexturePreviewPanel>;

// 채널 단추 모양이다: 켜면 그 채널 색 바탕에 검은 글, 끄면 콤보 색 바탕이다.
ui::CheckBoxStyle ChannelButtonStyle(const LinearColor& color) noexcept {
    const ui::StyleBrush off =
        ui::StyleBrush::RoundedBox(ui::ThemeSlot::Dropdown, ui::FocusOutlineRadius);
    const ui::StyleBrush offHovered =
        ui::StyleBrush::RoundedBox(ui::ThemeSlot::Hover, ui::FocusOutlineRadius);
    const LinearColor none{0.0f, 0.0f, 0.0f, 0.0f};
    const ui::StyleBrush on = ui::StyleBrush::RoundedBox(
        LinearColor{color.r, color.g, color.b, ChannelOnAlpha}, ui::FocusOutlineRadius, none, 0.0f);
    const ui::StyleBrush onHovered =
        ui::StyleBrush::RoundedBox(color, ui::FocusOutlineRadius, none, 0.0f);
    const ui::ColorRef black = ui::ColorRef::Specified(LinearColor{0.0f, 0.0f, 0.0f, 1.0f});
    const ui::ColorRef foreground = ui::ColorRef::FromTheme(ui::ThemeSlot::Foreground);

    ui::CheckBoxStyle style = ui::DefaultToggleButtonCheckBoxStyle();
    style.uncheckedImage = off;
    style.uncheckedHoveredImage = offHovered;
    style.uncheckedPressedImage = offHovered;
    style.checkedImage = on;
    style.checkedHoveredImage = onHovered;
    style.checkedPressedImage = onHovered;
    style.foreground = foreground;
    style.hoveredForeground = foreground;
    style.pressedForeground = foreground;
    style.checkedForeground = black;
    style.checkedHoveredForeground = black;
    style.checkedPressedForeground = black;
    style.padding = ChannelButtonPadding;
    return style;
}

Result<SharedPtr<ui::Element>> MakeChannelButton(Allocator& allocator, const PanelRef& panel,
                                                 const SharedPtr<ui::TextShaper>& shaper,
                                                 const ChannelButtonRow& row) noexcept {
    auto button = SharedPtr<ui::CheckBox>::TryMake(allocator, allocator);
    auto label =
        ui::MakeStyledLabel(allocator, shaper, Text(row.label),
                            ui::FontStyle{.typeface = ui::Typeface::Bold, .size = ChannelFontSize});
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
        ready = ui::SetTextToolTip(box, allocator, shaper, Text(row.toolTip));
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

// 채널 단추 넷을 한 칸에 놓는다.
Result<SharedPtr<ui::Element>>
MakeChannelButtons(Allocator& allocator, const PanelRef& panel,
                   const SharedPtr<ui::TextShaper>& shaper) noexcept {
    using Made = Result<SharedPtr<ui::Element>>;
    auto stack = SharedPtr<ui::HorizontalStack>::TryMake(allocator, allocator);
    if (!stack) {
        return Made::Failure(stack.Error());
    }

    for (const ChannelButtonRow& row : ChannelButtonRows) {
        auto button = MakeChannelButton(allocator, panel, shaper, row);
        if (!button) {
            return button;
        }

        if (auto added = stack.Value()->TryAddSlot(button.Value(),
                                                   {.before = ChannelButtonGap,
                                                    .after = ChannelButtonGap,
                                                    .crossBefore = ChannelButtonGap,
                                                    .crossAfter = ChannelButtonGap,
                                                    .alignment = ui::StackAlignment::Center});
            !added) {
            return Made::Failure(added.Error());
        }
    }

    return Made::Success(SharedPtr<ui::Element>(stack.Value()));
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
        ready = spin.SetValue(range.value);
    }

    if (!ready) {
        return Result<SharedPtr<ui::Element>>::Failure(ready.Error());
    }

    spin.SetOnChanged(Move(onChanged));
    return Result<SharedPtr<ui::Element>>::Success(SharedPtr<ui::Element>(made.Value()));
}

// 이름과 숫자 칸을 정한 폭에 놓는다. check를 주면 둘 사이에 선다.
struct ToolBarCellParts {
    TextLiteral label;
    float width = ValueCellWidth;
    float leadingGap = CellGap;
    SharedPtr<ui::Element> check{};
    SharedPtr<ui::Element> value{};
};

Result<SharedPtr<ui::Element>> MakeToolBarCell(Allocator& allocator,
                                               const SharedPtr<ui::TextShaper>& shaper,
                                               const ToolBarCellParts& parts) noexcept {
    using Made = Result<SharedPtr<ui::Element>>;
    auto label = ui::MakePlainLabel(allocator, shaper, Text(parts.label), ui::NormalFontSize);
    auto stack = SharedPtr<ui::HorizontalStack>::TryMake(allocator, allocator);
    auto box = SharedPtr<ui::SizeBox>::TryMake(allocator, allocator);
    if (!label || !stack || !box) {
        return Made::Failure(!label ? label.Error() : !stack ? stack.Error() : box.Error());
    }

    Result<void> built = stack.Value()->TryAddSlot(
        label.Value(),
        {.before = parts.leadingGap, .after = CellGap, .alignment = ui::StackAlignment::Center});
    if (built && parts.check) {
        built = stack.Value()->TryAddSlot(
            parts.check,
            {.before = CellGap, .after = CellCheckGap, .alignment = ui::StackAlignment::Center});
    }

    if (built) {
        built = stack.Value()->TryAddSlot(parts.value, {.rule = ui::StackSizeRule::Fill,
                                                        .after = CellGap,
                                                        .alignment = ui::StackAlignment::Center});
    }

    if (built) {
        built = box.Value()->SetWidthOverride(parts.width);
    }

    if (built) {
        built = box.Value()->TryAddChild(stack.Value());
    }

    return built ? Made::Success(SharedPtr<ui::Element>(box.Value()))
                 : Made::Failure(built.Error());
}

// 칸 하나를 짓는 함수를 툴바에 더한다.
template <class Make>
Result<void> AddToolBarCell(ui::ToolBarBuilder& bar, Allocator& allocator, const Text& name,
                            Make make) noexcept {
    auto factory = ui::ToolBarWidgetFactory::TryCreateLambda(allocator, Move(make));
    if (!factory) {
        return Result<void>::Failure(factory.Error());
    }

    bar.AddWidget(name, Move(factory.Value()));
    return Result<void>::Success();
}

// 화면의 값 하나를 움직이는 칸이다.
struct ValueCell {
    TextLiteral label;
    float leadingGap = CellGap;
    SpinRange range{};
};

template <class Set>
Result<void> AddValueCell(ui::ToolBarBuilder& bar, Allocator& allocator,
                          const TextureEditorToolBarTarget& target, const ValueCell& cell,
                          Set set) noexcept {
    return AddToolBarCell(
        bar, allocator, Text(),
        [panel = PanelRef(target.panel), shaper = target.shaper, cell,
         set](Allocator& memory) noexcept -> Result<SharedPtr<ui::Element>> {
            auto spin = MakeToolBarSpin(
                memory, shaper, cell.range,
                Delegate<void(double)>::CreateLambda([panel, set](double value) noexcept {
                    const SharedPtr<TexturePreviewPanel> shown = panel.Lock();
                    if (shown && !shown->IsReleased()) {
                        set(*shown, value);
                    }
                }));
            return spin ? MakeToolBarCell(memory, shaper,
                                          {.label = cell.label,
                                           .leadingGap = cell.leadingGap,
                                           .value = spin.Value()})
                        : Move(spin);
        });
}

// 면 칸이다: 체크하면 고른 면 하나를, 끄면 펼친 cube를 보인다.
Result<SharedPtr<ui::Element>> MakeFaceCell(Allocator& allocator, const PanelRef& panel,
                                            const SharedPtr<ui::TextShaper>& shaper) noexcept {
    using Made = Result<SharedPtr<ui::Element>>;
    const auto isFixed = [panel]() noexcept {
        const SharedPtr<TexturePreviewPanel> shown = panel.Lock();
        return shown && !shown->IsReleased() && shown->State().face != 0;
    };
    const SharedPtr<TexturePreviewPanel> shown = panel.Lock();
    auto check = SharedPtr<ui::CheckBox>::TryMake(allocator, allocator);
    // 숫자는 graphics::CubeFace 순서의 0–5다(UE와 같다).
    auto spin =
        MakeToolBarSpin(allocator, shaper,
                        {.value = static_cast<double>(shown ? shown->ChosenFace() - 1 : 0),
                         .maximum = static_cast<double>(graphics::CubeFaceCount - 1)},
                        Delegate<void(double)>::CreateLambda([panel](double value) noexcept {
                            const SharedPtr<TexturePreviewPanel> live = panel.Lock();
                            if (live && !live->IsReleased()) {
                                live->SetFace(static_cast<uint32>(value) + 1);
                            }
                        }));
    if (!check || !spin) {
        return Made::Failure(!check ? check.Error() : spin.Error());
    }

    check.Value()->BindState(Delegate<ui::CheckState()>::CreateLambda([isFixed]() noexcept {
        return isFixed() ? ui::CheckState::Checked : ui::CheckState::Unchecked;
    }));
    check.Value()->SetOnChanged(
        Delegate<void(ui::CheckState)>::CreateLambda([panel](ui::CheckState state) noexcept {
            const SharedPtr<TexturePreviewPanel> live = panel.Lock();
            if (live && !live->IsReleased()) {
                live->SetFaceFixed(state == ui::CheckState::Checked);
            }
        }));
    Result<void> ready = spin.Value()->BindEnabled(
        Delegate<bool()>::CreateLambda([isFixed]() noexcept { return isFixed(); }));
    auto cell = ready ? MakeToolBarCell(allocator, shaper,
                                        {.label = FaceLabel,
                                         .width = FaceCellWidth,
                                         .check = SharedPtr<ui::Element>(check.Value()),
                                         .value = spin.Value()})
                      : Made::Failure(ready.Error());
    if (cell) {
        ready = ui::SetTextToolTip(*cell.Value(), allocator, shaper, Text(FaceToolTip));
    }

    return ready ? Move(cell) : Made::Failure(ready.Error());
}

Result<void> FillBackground(ui::MenuBuilder& menu, const ui::CommandList& commands) noexcept {
    menu.AddCommand(TextureCheckeredBackgroundCommand, commands, ui::MenuCheckKind::Radio);
    menu.AddCommand(TextureCheckeredFillBackgroundCommand, commands, ui::MenuCheckKind::Radio);
    menu.AddCommand(TextureSolidBackgroundCommand, commands, ui::MenuCheckKind::Radio);
    return Result<void>::Success();
}

Result<void> FillSampling(ui::MenuBuilder& menu, const ui::CommandList& commands) noexcept {
    menu.AddCommand(TextureDefaultSamplingCommand, commands, ui::MenuCheckKind::Radio);
    menu.AddCommand(TextureNearestSamplingCommand, commands, ui::MenuCheckKind::Radio);
    return Result<void>::Success();
}

// 항목과 차례는 UE FTextureEditorViewOptionsMenu::MakeMenu다.
Result<void> FillViewSettings(ui::MenuBuilder& menu,
                              const SharedPtr<ui::CommandList>& commands) noexcept {
    menu.BeginSection(Text(ViewportHeading));
    menu.AddCommand(TextureDesaturateCommand, *commands, ui::MenuCheckKind::Check);
    ui::MenuAction background;
    background.toolTip = Text(BackgroundToolTip);
    menu.AddSubMenu(Text(BackgroundLabel),
                    ui::MenuFill::CreateLambda([commands](ui::MenuBuilder& sub) noexcept {
                        return FillBackground(sub, *commands);
                    }),
                    Move(background));
    menu.AddCommand(TextureDrawBorderCommand, *commands, ui::MenuCheckKind::Check);
    ui::MenuAction sampling;
    sampling.toolTip = Text(SamplingToolTip);
    menu.AddSubMenu(Text(SamplingLabel),
                    ui::MenuFill::CreateLambda([commands](ui::MenuBuilder& sub) noexcept {
                        return FillSampling(sub, *commands);
                    }),
                    Move(sampling));
    menu.AddSeparator();
    menu.AddCommand(TextureSettingsCommand, *commands);
    return Result<void>::Success();
}

bool IsCubeTexture(const TextureRenderInfo& info) noexcept {
    return info.dimension == graphics::TextureDimension::TextureCube ||
           info.dimension == graphics::TextureDimension::TextureCubeArray;
}

Result<void> AddMipCell(ui::ToolBarBuilder& bar, Allocator& allocator,
                        const TextureEditorToolBarTarget& target) noexcept {
    return AddToolBarCell(
        bar, allocator, Text(),
        [panel = PanelRef(target.panel),
         shaper = target.shaper](Allocator& memory) noexcept -> Result<SharedPtr<ui::Element>> {
            using Made = Result<SharedPtr<ui::Element>>;
            auto made = SharedPtr<TextureMipControl>::TryMake(memory, memory, shaper, panel.Lock());
            if (!made) {
                return Made::Failure(made.Error());
            }

            const Result<void> ready = made.Value()->Initialize();
            return ready ? Made::Success(SharedPtr<ui::Element>(made.Value()))
                         : Made::Failure(ready.Error());
        });
}

Result<void> AddZoomCell(ui::ToolBarBuilder& bar, Allocator& allocator,
                         const TextureEditorToolBarTarget& target) noexcept {
    return AddToolBarCell(bar, allocator, Text(),
                          [panel = PanelRef(target.panel), shaper = target.shaper,
                           commands = target.commands, preferences = target.preferences](
                              Allocator& memory) noexcept -> Result<SharedPtr<ui::Element>> {
                              using Made = Result<SharedPtr<ui::Element>>;
                              auto made = SharedPtr<TextureZoomControl>::TryMake(
                                  memory, memory, shaper, panel.Lock(), commands, preferences);
                              if (!made) {
                                  return Made::Failure(made.Error());
                              }

                              const Result<void> ready = made.Value()->Initialize();
                              return ready ? Made::Success(SharedPtr<ui::Element>(made.Value()))
                                           : Made::Failure(ready.Error());
                          });
}

// 텍스처가 준비되어야 아는 칸이다(노출·층·면).
Result<void> AddTextureCells(ui::ToolBarBuilder& bar, Allocator& allocator,
                             const TextureEditorToolBarTarget& target,
                             const TextureRenderInfo& info) noexcept {
    const TextureViewState& state = target.panel->State();
    Result<void> added = Result<void>::Success();
    if (TexturePreviewUsesExposure(info)) {
        added = AddValueCell(bar, allocator, target,
                             {.label = ExposureLabel,
                              .leadingGap = ExposureLeadingGap,
                              .range = {.value = static_cast<double>(state.exposure),
                                        .minimum = static_cast<double>(TextureViewMinExposure),
                                        .maximum = static_cast<double>(TextureViewMaxExposure)}},
                             [](TexturePreviewPanel& shown, double value) noexcept {
                                 shown.SetExposure(static_cast<float>(value));
                             });
    }

    const bool isCube = IsCubeTexture(info);
    const uint32 slices = TextureViewSliceCount(info);
    if (added && slices > 1) {
        bar.AddSeparator();
        added = AddValueCell(bar, allocator, target,
                             {.label = isCube ? CubeLabel : SliceLabel,
                              .range = {.value = static_cast<double>(state.slice),
                                        .maximum = static_cast<double>(slices - 1)}},
                             [](TexturePreviewPanel& shown, double value) noexcept {
                                 shown.SetSlice(static_cast<uint32>(value));
                             });
    }

    if (added && isCube) {
        bar.AddSeparator();
        added = AddToolBarCell(
            bar, allocator, Text(),
            [panel = PanelRef(target.panel), shaper = target.shaper](Allocator& memory) noexcept {
                return MakeFaceCell(memory, panel, shaper);
            });
    }

    return added;
}

} // namespace

Result<void> AppendTextureEditorToolBar(ui::ToolBarBuilder& bar, Allocator& allocator,
                                        const TextureEditorToolBarTarget& target) noexcept {
    if (!target.panel || !target.commands || !target.shaper || target.preferences == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    bar.BeginSection(TextureEditorViewSection);
    if (target.showsReimport) {
        bar.AddCommand(TextureReimportCommand, *target.commands, ui::MenuCheckKind::None,
                       TextureReimportIcon);
        bar.AddSeparator();
    }

    Result<void> added = AddToolBarCell(
        bar, allocator, Text(),
        [panel = PanelRef(target.panel), shaper = target.shaper](Allocator& memory) noexcept {
            return MakeChannelButtons(memory, panel, shaper);
        });
    if (added) {
        bar.AddSeparator();
        added = AddMipCell(bar, allocator, target);
    }

    const TextureRenderInfo* info = target.panel->Info();
    if (added && info != nullptr) {
        added = AddTextureCells(bar, allocator, target, *info);
    }

    if (added) {
        bar.AddSeparator();
        added = AddZoomCell(bar, allocator, target);
    }

    if (!added) {
        return added;
    }

    bar.AddStretch();
    bar.AddComboButton(
        Text(ViewLabel), ui::icons::Settings,
        ui::MenuFill::CreateLambda([commands = target.commands](ui::MenuBuilder& menu) noexcept {
            return FillViewSettings(menu, commands);
        }),
        Text(ViewToolTip));
    return Result<void>::Success();
}

} // namespace rocks::editor

#include "TextureMipControl.h"

#include "TexturePreviewPanel.h"

#include <Base/InitializerList.h>
#include <Core/Delegate.h>
#include <Core/Move.h>
#include <Localization/Loc.h>
#include <UiCore/Styles/CoreIcons.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiCore/Styles/StyleBrush.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Controls/CheckBox.h>
#include <UiFramework/Controls/ComboButton.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Layout/HorizontalStack.h>
#include <UiFramework/Menus/MenuBuilder.h>
#include <UiFramework/Menus/MenuContext.h>
#include <UiFramework/Menus/MenuPanel.h>
#include <UiFramework/Popups/TextToolTip.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>

// 텍스처 편집기 툴바의 mip 칸이다(Docs/Design/TextureEditor.ko.md 3장 2).
namespace rocks::editor {

namespace {

namespace texture_mip_control_file {

// UE MakeLODControlWidget의 치수다(TextureEditorToolkit.cpp 3473–3530행).
constexpr float MipControlWidth = 212.0f;
constexpr float MipOuterGap = 4.0f;
constexpr float MipInnerGap = 2.0f;
// UE "TextureEditor.MipmapButtonStyle"의 여백이다(StarshipStyle.cpp 7761–7764행).
constexpr Vec4 MipStepPadding{2.0f, 2.0f, 2.0f, 2.0f};
constexpr Vec4 MipPressedStepPadding{2.0f, 3.0f, 2.0f, 1.0f};

constexpr ui::VectorImageKey MipMinusIcon = ui::VectorImageKey::FromPath("Common/Minus");

constexpr TextLiteral MipLevelText = Loc("TextureEditor.ToolBar.MipLevel", "Mip Level {Level}");
constexpr TextLiteral MipLevelToolTip =
    Loc("TextureEditor.ToolBar.MipLevelToolTip", "Display Mip Level {Level}");
constexpr TextLiteral MipFixedToolTip =
    Loc("TextureEditor.Commands.FixedMipToolTip",
        "Shows one mip level. Otherwise the mip level follows the zoom");
constexpr TextLiteral MipNextToolTip =
    Loc("TextureEditor.Commands.NextMipToolTip", "Shows the next smaller mip level");
constexpr TextLiteral MipPreviousToolTip =
    Loc("TextureEditor.Commands.PreviousMipToolTip", "Shows the next larger mip level");

using MipPanelRef = WeakPtr<TexturePreviewPanel>;

SharedPtr<TexturePreviewPanel> LiveMipPanel(const MipPanelRef& panel) noexcept {
    SharedPtr<TexturePreviewPanel> live = panel.Lock();
    return live && !live->IsReleased() ? live : SharedPtr<TexturePreviewPanel>{};
}

Text MipLevelLabel(TextLiteral pattern, uint32 level) noexcept {
    return Text::Format(Text(pattern), {{"Level", Text::Integer(level)}});
}

// 고른 mip에서 한 단계 옮기는 단추다.
Result<SharedPtr<ui::Element>> MakeMipStepButton(Allocator& allocator,
                                                 const SharedPtr<ui::TextShaper>& shaper,
                                                 const MipPanelRef& panel, ui::VectorImageKey icon,
                                                 int32 delta, TextLiteral toolTip) noexcept {
    using Made = Result<SharedPtr<ui::Element>>;
    auto image = SharedPtr<ui::Frame>::TryMake(allocator, allocator);
    auto button = SharedPtr<ui::Button>::TryMake(allocator, allocator);
    if (!image || !button) {
        return Made::Failure(ErrorCode::OutOfMemory);
    }

    image.Value()->SetDesiredSize(ui::icons::Icon16);
    ui::ButtonStyle style = ui::DefaultButtonStyle();
    style.normalPadding = MipStepPadding;
    style.pressedPadding = MipPressedStepPadding;
    Result<void> built =
        image.Value()->SetStyleBrush(ui::StyleBrush::SvgForeground(icon, ui::icons::Icon16));
    if (built) {
        built = button.Value()->Construct(
            {.content = image.Value(),
             .style = style,
             .horizontalAlignment = ui::StackAlignment::Center,
             .verticalAlignment = ui::StackAlignment::Center,
             .onClicked = Delegate<void()>::CreateLambda([panel, delta]() noexcept {
                 if (const SharedPtr<TexturePreviewPanel> live = LiveMipPanel(panel)) {
                     live->StepMip(delta);
                 }
             })});
    }

    if (built) {
        built = button.Value()->BindEnabled(Delegate<bool()>::CreateLambda([panel]() noexcept {
            const SharedPtr<TexturePreviewPanel> live = LiveMipPanel(panel);
            return live && live->State().fixedMip;
        }));
    }

    if (built) {
        built = ui::SetTextToolTip(*button.Value(), allocator, shaper, Text(toolTip));
    }

    return built ? Made::Success(SharedPtr<ui::Element>(button.Value()))
                 : Made::Failure(built.Error());
}

// mip을 고정하는 체크 칸이다.
Result<SharedPtr<ui::Element>> MakeMipFixedCheck(Allocator& allocator,
                                                 const SharedPtr<ui::TextShaper>& shaper,
                                                 const MipPanelRef& panel) noexcept {
    using Made = Result<SharedPtr<ui::Element>>;
    auto check = SharedPtr<ui::CheckBox>::TryMake(allocator, allocator);
    if (!check) {
        return Made::Failure(check.Error());
    }

    check.Value()->BindState(Delegate<ui::CheckState()>::CreateLambda([panel]() noexcept {
        const SharedPtr<TexturePreviewPanel> live = LiveMipPanel(panel);
        return live && live->State().fixedMip ? ui::CheckState::Checked : ui::CheckState::Unchecked;
    }));
    check.Value()->SetOnChanged(
        Delegate<void(ui::CheckState)>::CreateLambda([panel](ui::CheckState state) noexcept {
            if (const SharedPtr<TexturePreviewPanel> live = LiveMipPanel(panel)) {
                live->SetMipFixed(state == ui::CheckState::Checked);
            }
        }));
    if (auto set = ui::SetTextToolTip(*check.Value(), allocator, shaper, Text(MipFixedToolTip));
        !set) {
        return Made::Failure(set.Error());
    }

    return Made::Success(SharedPtr<ui::Element>(check.Value()));
}

} // namespace texture_mip_control_file

} // namespace

using namespace texture_mip_control_file;

TextureMipControl::TextureMipControl(Allocator& allocator, SharedPtr<ui::TextShaper> shaper,
                                     const SharedPtr<TexturePreviewPanel>& panel) noexcept
    : SizeBox(allocator), allocator_(allocator), shaper_(Move(shaper)), panel_(panel) {
}

Result<void> TextureMipControl::BuildCombo() noexcept {
    const SharedPtr<TexturePreviewPanel> shown = LiveMipPanel(panel_);
    auto label = ui::MakePlainLabel(allocator_, shaper_,
                                    MipLevelLabel(MipLevelText, shown ? shown->ShownMip() : 0),
                                    ui::NormalFontSize);
    auto combo = SharedPtr<ui::ComboButton>::TryMake(allocator_, allocator_);
    if (!label || !combo) {
        return Result<void>::Failure(!label ? label.Error() : combo.Error());
    }

    combo_ = Move(combo.Value());
    Result<void> built = combo_->Construct({.content = label.Value(),
                                            .makeMenu = ui::MenuAnchor::MenuFactory::CreateRaw(
                                                this, &TextureMipControl::MakeLevelMenu)});
    if (built) {
        built = combo_->BindEnabled(Delegate<bool()>::CreateLambda([panel = panel_]() noexcept {
            const SharedPtr<TexturePreviewPanel> live = LiveMipPanel(panel);
            return live && live->State().fixedMip;
        }));
    }

    if (built) {
        level_.Bind(label.Value(), shaper_, ui::NormalFontSize,
                    Delegate<Text()>::CreateLambda([panel = panel_]() noexcept {
                        const SharedPtr<TexturePreviewPanel> live = LiveMipPanel(panel);
                        return live ? MipLevelLabel(MipLevelText, live->ShownMip()) : Text();
                    }));
    }

    return built;
}

Result<void> TextureMipControl::Initialize() noexcept {
    if (combo_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (!shaper_) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto built = BuildCombo(); !built) {
        return built;
    }

    auto row = SharedPtr<ui::HorizontalStack>::TryMake(allocator_, allocator_);
    auto check = MakeMipFixedCheck(allocator_, shaper_, panel_);
    auto next = MakeMipStepButton(allocator_, shaper_, panel_, ui::icons::Plus, 1, MipNextToolTip);
    auto previous =
        MakeMipStepButton(allocator_, shaper_, panel_, MipMinusIcon, -1, MipPreviousToolTip);
    if (!row) {
        return Result<void>::Failure(row.Error());
    }

    for (const Result<SharedPtr<ui::Element>>* part : {&check, &next, &previous}) {
        if (!*part) {
            return Result<void>::Failure(part->Error());
        }
    }

    constexpr ui::StackSlot MipStepSlot{.before = MipOuterGap,
                                        .after = MipOuterGap,
                                        .crossBefore = MipOuterGap,
                                        .crossAfter = MipOuterGap,
                                        .alignment = ui::StackAlignment::Center};
    Result<void> built = row.Value()->TryAddSlot(
        check.Value(),
        {.before = MipOuterGap, .after = MipInnerGap, .alignment = ui::StackAlignment::Center});
    if (built) {
        built = row.Value()->TryAddSlot(SharedPtr<ui::Element>(combo_),
                                        {.rule = ui::StackSizeRule::Fill,
                                         .before = MipInnerGap,
                                         .after = MipOuterGap,
                                         .alignment = ui::StackAlignment::Center});
    }

    if (built) {
        built = row.Value()->TryAddSlot(next.Value(), MipStepSlot);
    }

    if (built) {
        built = row.Value()->TryAddSlot(previous.Value(), MipStepSlot);
    }

    // mip이 하나뿐인 텍스처에서는 칸 전체가 꺼진다.
    if (built) {
        built =
            row.Value()->BindEnabled(Delegate<bool()>::CreateLambda([panel = panel_]() noexcept {
                const SharedPtr<TexturePreviewPanel> live = LiveMipPanel(panel);
                const TextureRenderInfo* info = live ? live->Info() : nullptr;
                return info != nullptr && info->mips > 1;
            }));
    }

    if (built) {
        built = SetWidthOverride(MipControlWidth);
    }

    return built ? TryAddChild(row.Value()) : Move(built);
}

Result<SharedPtr<ui::Element>> TextureMipControl::MakeLevelMenu() noexcept {
    using Made = Result<SharedPtr<ui::Element>>;
    const SharedPtr<TexturePreviewPanel> shown = LiveMipPanel(panel_);
    const TextureRenderInfo* info = shown ? shown->Info() : nullptr;
    if (info == nullptr) {
        return Made::Failure(ErrorCode::NotReady);
    }

    auto context = ui::MenuContext::ForElement(allocator_, *combo_, shaper_, *combo_);
    if (!context) {
        return Made::Failure(context.Error());
    }

    ui::MenuBuilder menu(context.Value(), combo_.Get());
    // GPU에 올리지 않은 위쪽 mip은 보일 수 없으므로 넣지 않는다.
    for (uint32 level = info->baseMip; level < info->mips; ++level) {
        ui::MenuAction action;
        action.toolTip = MipLevelLabel(MipLevelToolTip, level);
        action.execute = Delegate<void()>::CreateLambda([panel = panel_, level]() noexcept {
            if (const SharedPtr<TexturePreviewPanel> live = LiveMipPanel(panel)) {
                live->SetMip(level);
            }
        });
        menu.AddEntry(MipLevelLabel(MipLevelText, level), Move(action));
    }

    auto made = menu.MakePanel();
    return made ? Made::Success(SharedPtr<ui::Element>(made.Value())) : Made::Failure(made.Error());
}

} // namespace rocks::editor

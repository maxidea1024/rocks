#include "AnimationPreviewTransport.h"

#include "../EditorAnimationLog.h"
#include "AnimationPreviewCommands.h"
#include "AnimationPreviewControl.h"
#include "AnimationPreviewMenus.h"

#include <Core/Containers/Span.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Localization/Loc.h>
#include <ToolElements/ToolBars/ToolBar.h>
#include <ToolElements/ToolBars/ToolBarBuilder.h>
#include <ToolElements/ToolBars/ToolBarKind.h>
#include <UiCore/Styles/ComboBoxStyle.h>
#include <UiCore/Styles/CoreIcons.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Application/Commands.h>
#include <UiFramework/Controls/ComboButton.h>
#include <UiFramework/Layout/HorizontalStack.h>
#include <UiFramework/Menus/MenuBuilder.h>
#include <UiFramework/Menus/MenuContext.h>
#include <UiFramework/Menus/MenuPanel.h>
#include <UiFramework/Popups/TextToolTip.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>

namespace rocks::editor {

namespace animation_preview_transport {

constexpr TextLiteral SpeedToolTipText =
    Loc("AnimationPreview.Playback.ToolTip",
        "Playback Speed Options. Control the time dilation of the scene's update.");
constexpr ui::VectorImageKey RestartIcon = ui::VectorImageKey::FromPath("AnimationPreview/Restart");
constexpr ui::VectorImageKey ToStartIcon = ui::VectorImageKey::FromPath("AnimationPreview/ToStart");
constexpr ui::VectorImageKey StepBackwardIcon =
    ui::VectorImageKey::FromPath("AnimationPreview/StepBackward");
constexpr ui::VectorImageKey ToEndIcon = ui::VectorImageKey::FromPath("AnimationPreview/ToEnd");
constexpr ui::VectorImageKey LoopIcon = ui::VectorImageKey::FromPath("AnimationPreview/Loop");
// 콤보와 창 끝 사이다.
constexpr float EdgeMargin = 4.0f;

struct ButtonRow {
    AnimationPreviewCommand command;
    ui::VectorImageKey icon;
    ui::MenuCheckKind check = ui::MenuCheckKind::None;
};

constexpr ButtonRow LiveButtons[] = {{AnimationPreviewCommand::Restart, RestartIcon},
                                     {AnimationPreviewCommand::PlayPause, ui::icons::Play},
                                     {AnimationPreviewCommand::StepForward, ui::icons::Skip}};

constexpr ButtonRow TimelineButtons[] = {
    {AnimationPreviewCommand::ToStart, ToStartIcon},
    {AnimationPreviewCommand::StepBackward, StepBackwardIcon},
    {AnimationPreviewCommand::PlayReverse, AnimationPreviewPlayReverseIcon},
    {AnimationPreviewCommand::PlayForward, ui::icons::Play},
    {AnimationPreviewCommand::StepForward, ui::icons::Skip},
    {AnimationPreviewCommand::ToEnd, ToEndIcon},
    {AnimationPreviewCommand::Loop, LoopIcon, ui::MenuCheckKind::Check}};

Span<const ButtonRow> ButtonsOf(AnimationPreviewKind kind) noexcept {
    return kind == AnimationPreviewKind::Live ? Span<const ButtonRow>(LiveButtons)
                                              : Span<const ButtonRow>(TimelineButtons);
}

} // namespace animation_preview_transport

AnimationPreviewTransport::AnimationPreviewTransport(Allocator& allocator) noexcept
    : allocator_(allocator) {
}

AnimationPreviewTransport::~AnimationPreviewTransport() noexcept {
    Release();
}

Result<void> AnimationPreviewTransport::Build(AnimationPreviewTransportArgs&& args) noexcept {
    const SharedPtr<AnimationPreviewControl> control = args.control.Lock();
    if (!args.shaper || !args.commands || !control) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (row_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    args_ = Move(args);
    auto row = SharedPtr<ui::HorizontalStack>::TryMake(allocator_, allocator_);
    if (!row) {
        return Result<void>::Failure(row.Error());
    }

    row_ = Move(row.Value());
    auto buttons = MakeButtons();
    if (!buttons) {
        return Result<void>::Failure(buttons.Error());
    }

    // 단추는 남은 폭의 가운데에 있다.
    ui::StackSlot middle = ui::Fill(1.0f);
    middle.mainAlignment = ui::StackAlignment::Center;
    middle.alignment = ui::StackAlignment::Center;
    if (auto added = row_->TryAddSlot(buttons.Value(), middle); !added) {
        return added;
    }

    if (auto built = BuildSpeed(); !built) {
        return built;
    }

    return row_->TryAddSlot(SharedPtr<ui::Element>(speed_),
                            {.after = animation_preview_transport::EdgeMargin,
                             .alignment = ui::StackAlignment::Center});
}

Result<SharedPtr<ui::Element>> AnimationPreviewTransport::MakeButtons() noexcept {
    using Made = Result<SharedPtr<ui::Element>>;
    // Slim 툴바의 단추는 초점을 받지 않는다. 받으면 누른 뒤의 Space가 그 단추를 다시 누른다.
    ui::ToolBarBuilder bar(allocator_, args_.shaper,
                           SharedPtr<const ui::CommandList>(args_.commands), ui::ToolBarKind::Slim);
    for (const animation_preview_transport::ButtonRow& button :
         animation_preview_transport::ButtonsOf(args_.kind)) {
        bar.AddIconCommand(AnimationPreviewCommandId(args_.domain, button.command), *args_.commands,
                           button.check, button.icon);
    }

    auto made = bar.MakeToolBar();
    return made ? Made::Success(SharedPtr<ui::Element>(made.Value())) : Made::Failure(made.Error());
}

Result<void> AnimationPreviewTransport::BuildSpeed() noexcept {
    const SharedPtr<AnimationPreviewControl> control = args_.control.Lock();
    if (!control) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    shownSpeed_ = control->Speed().Value();
    auto label = ui::MakePlainLabel(allocator_, args_.shaper, control->Speed().Label(allocator_),
                                    ui::NormalFontSize);
    auto combo = SharedPtr<ui::ComboButton>::TryMake(allocator_, allocator_);
    if (!label || !combo) {
        return Result<void>::Failure(!label ? label.Error() : combo.Error());
    }

    speedText_ = Move(label.Value());
    speed_ = Move(combo.Value());
    if (auto built = speed_->Construct({.content = speedText_,
                                        .makeMenu = ui::MenuAnchor::MenuFactory::CreateRaw(
                                            this, &AnimationPreviewTransport::MakeSpeedMenu)});
        !built) {
        return built;
    }

    if (auto styled =
            speed_->SetThemeComboStyle(ui::SimpleComboBoxStyleName, ui::DefaultSimpleComboBoxStyle);
        !styled) {
        return styled;
    }

    speed_->SetFocusable(false);
    return ui::SetTextToolTip(*speed_, allocator_, args_.shaper,
                              animation_preview_transport::SpeedToolTipText);
}

Result<SharedPtr<ui::Element>> AnimationPreviewTransport::MakeSpeedMenu() noexcept {
    using Made = Result<SharedPtr<ui::Element>>;
    auto context = ui::MenuContext::ForElement(allocator_, *speed_, args_.shaper, *speed_);
    if (!context) {
        return Made::Failure(context.Error());
    }

    ui::MenuBuilder menu(context.Value(), speed_.Get());
    if (auto filled = FillAnimationPlaybackMenu(menu, *args_.commands, args_.domain, args_.control,
                                                args_.shaper, allocator_);
        !filled) {
        return Made::Failure(filled.Error());
    }

    auto panel = menu.MakePanel();
    return panel ? Made::Success(SharedPtr<ui::Element>(panel.Value()))
                 : Made::Failure(panel.Error());
}

void AnimationPreviewTransport::Update() noexcept {
    const SharedPtr<AnimationPreviewControl> control = args_.control.Lock();
    if (!control || !speedText_) {
        return;
    }

    speed_->SetEnabled(control->CanPlay());
    const double speed = control->Speed().Value();
    const AnimationPreviewSpeedChoice choice = control->Speed().Choice();
    if (speed == shownSpeed_ && choice == shownChoice_) {
        return;
    }

    // 실패해도 다음 변경까지 되풀이하지 않는다.
    shownSpeed_ = speed;
    shownChoice_ = choice;
    if (auto bound = ui::BindPlainLabel(*speedText_, args_.shaper,
                                        control->Speed().Label(allocator_), ui::NormalFontSize);
        !bound) {
        Log::Warning(LogEditorAnimation, "The playback speed {Speed} could not be shown ({Error})",
                     speed, ErrorCodeName(bound.Error()));
    }
}

void AnimationPreviewTransport::Release() noexcept {
    if (speed_) {
        speed_->DisconnectMenu();
    }

    args_ = {};
}

SharedPtr<ui::Element> AnimationPreviewTransport::Element() const noexcept {
    return SharedPtr<ui::Element>(row_);
}

} // namespace rocks::editor

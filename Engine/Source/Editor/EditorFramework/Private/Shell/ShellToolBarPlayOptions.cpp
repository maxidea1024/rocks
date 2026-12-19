#include "ShellToolBar.h"
#include "ShellTryout.h"

#include <EditorFramework/Menus/MenuSectionFill.h>
#include <EditorFramework/Shell/ShellMenuNames.h>

#include <Localization/Loc.h>
#include <UiCore/Styles/CoreIcons.h>
#include <UiCore/Styles/StyleBrush.h>
#include <UiCore/Styles/ToolBarStyle.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Menus/MenuBuilder.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>

namespace rocks::editor {

namespace {

// Play Options 콤보·메뉴 글자다(Docs/Design/RocksStrata 44.4.1 4 — UE DebuggerCommands.cpp
// PIEComboLabel·PIEComboToolTip·PlayButtonModesSection·PlayInViewport·PlayInTip).
constexpr TextLiteral PlayOptionsText = Loc("Shell.ToolBar.PlayOptions", "Play Options");
constexpr TextLiteral PlayOptionsToolTip =
    Loc("Shell.ToolBar.PlayOptionsToolTip", "Change Play Mode and Play Settings");
constexpr TextLiteral PlayModesHeadingText = Loc("Shell.ToolBar.PlayModes", "Modes");
constexpr TextLiteral PlaySelectedViewportText =
    Loc("Shell.ToolBar.PlaySelectedViewport", "Selected Viewport");
constexpr TextLiteral PlaySelectedViewportToolTip =
    Loc("Shell.ToolBar.PlaySelectedViewportToolTip",
        "Play this level in the active level editor viewport");
constexpr TextLiteral PlayTipText =
    Loc("Shell.ToolBar.PlayTip", "Launching a game (preview or on device) with a different mode "
                                 "will change your default 'Play' mode in the toolbar");

// 안내 글 줄바꿈 폭과 여백이다(UE WrapTextAt(250)·SBox Padding(16, 3)).
constexpr float PlayTipWrapWidth = 250.0f;
constexpr Vec4 PlayTipPadding{16.0f, 3.0f, 16.0f, 3.0f};

} // namespace

Result<void> ShellToolBar::RegisterPlayOptionsEntries() noexcept {
    auto added = registry_.RegisterMenu(owner_, ShellPlayOptionsMenuName);
    // Modes: 지금 모드는 Selected Viewport 하나다(늘 체크 — UE PlayInViewport, 44.4.1 4). 누르면
    // 바로 Play한다(UE PlayInViewport_Clicked).
    if (added) {
        added = registry_.AddSection(
            owner_, ShellPlayOptionsMenuName,
            {.name = ShellPlayOptionsModesSection, .heading = Text(PlayModesHeadingText)});
    }

    if (added) {
        added = registry_.AddEntry(
            owner_, ShellPlayOptionsMenuName, ShellPlayOptionsModesSection,
            {.kind = MenuEntryKind::Action,
             .name = ShellPlayOptionsSelectedViewportEntry,
             .label = PlaySelectedViewportText,
             .action = {.execute = Delegate<void()>::CreateLambda(
                            [this]() noexcept { tryout_.RequestPlay(); }),
                        .canExecute = Delegate<bool()>::CreateLambda(
                            [this]() noexcept { return tryout_.CanPlay(); }),
                        .isChecked = Delegate<bool()>::CreateLambda([]() noexcept { return true; }),
                        .check = ui::MenuCheckKind::Check,
                        .icon = ui::icons::Play,
                        .toolTip = PlaySelectedViewportToolTip}});
    }

    // Tip: 구분선 + 흐린 안내 글이다(UE "LevelEditorPlayTip" — 위젯이라 동적 묶음이 짓는다).
    if (added) {
        added = registry_.AddDynamicSection(
            owner_, ShellPlayOptionsMenuName, {.name = ShellPlayOptionsTipSection},
            {.menu = MenuDynamicFill::CreateLambda(
                 [this](ui::MenuBuilder& menu, const MenuFillContext&) noexcept -> Result<void> {
                     auto tip = MakePlayTip();
                     if (!tip) {
                         return Result<void>::Failure(tip.Error());
                     }

                     menu.AddSeparator();
                     menu.AddWidget(Text(), tip.Value());
                     return Result<void>::Success();
                 })});
    }

    // 콤보는 Play 묶음 끝이다(backplate 오른쪽 — UE PIECombo). Tryout 중엔 꺼진다(UE
    // CanShowNonPlayWorldOnlyActions).
    if (added) {
        added =
            registry_.AddEntry(owner_, ShellMainToolBarName, ShellToolBarPlaySection,
                               {.kind = MenuEntryKind::SubMenu,
                                .name = ShellToolBarPlayOptionsEntry,
                                .label = PlayOptionsText,
                                .action = {.canExecute = Delegate<bool()>::CreateLambda(
                                               [this]() noexcept { return !tryout_.HasSession(); }),
                                           .toolTip = PlayOptionsToolTip},
                                .subMenu = ShellPlayOptionsMenuName,
                                .styleName = ui::BackplateRightComboToolBarStyleName});
    }

    return added;
}

Result<SharedPtr<ui::Element>> ShellToolBar::MakePlayTip() noexcept {
    using Out = Result<SharedPtr<ui::Element>>;
    auto label = ui::MakePlainLabel(allocator_, shaper_, PlayTipText, ui::NormalFontSize);
    if (!label) {
        return Out::Failure(label.Error());
    }

    Result<void> built =
        label.Value()->SetLayoutOptions(PlayTipWrapWidth, text::TextAlignment::Left, true);
    label.Value()->SetColor(ui::ColorRef{ui::ColorSource::SubduedForeground});
    auto frame = SharedPtr<ui::Frame>::TryMake(allocator_, allocator_);
    if (built && !frame) {
        built = Result<void>::Failure(frame.Error());
    }

    // 여백용 Frame은 바탕을 그리지 않는다(Frame 기본 brush는 흰 상자다).
    if (built) {
        built = frame.Value()->SetStyleBrush(ui::StyleBrush::None());
    }

    if (built) {
        built = frame.Value()->SetPadding(PlayTipPadding);
    }

    if (built) {
        built = frame.Value()->TryAddChild(label.Value());
    }

    if (!built) {
        return Out::Failure(built.Error());
    }

    return Out::Success(frame.Value());
}

} // namespace rocks::editor

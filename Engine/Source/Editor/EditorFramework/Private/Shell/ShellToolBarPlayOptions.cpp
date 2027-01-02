#include "ShellToolBar.h"
#include "ShellTryout.h"

#include <Base/InitializerList.h>
#include <EditorBackend/Tryout/TryoutPlaySettings.h>
#include <EditorFramework/Commands/GenericCommandIds.h>
#include <EditorFramework/Menus/MenuSectionFill.h>
#include <EditorFramework/Shell/ShellMenuNames.h>

#include <Localization/Loc.h>
#include <PlatformWindow/Clipboard.h>
#include <UiCore/Styles/CoreIcons.h>
#include <UiCore/Styles/StyleBrush.h>
#include <UiCore/Styles/ToolBarStyle.h>
#include <UiFramework/Controls/SpinBox.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Menus/MenuBuilder.h>
#include <UiFramework/Popups/TextToolTip.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>

namespace rocks::editor {

namespace {

// Play Options 콤보·메뉴 글자다(Docs/Design/RocksStrata 44.4.1 4 — UE DebuggerCommands.cpp
// PIEComboLabel·PIEComboToolTip·PlayButtonModesSection·PlayInTip).
constexpr TextLiteral PlayOptionsText = Loc("Shell.ToolBar.PlayOptions", "Play Options");
constexpr TextLiteral PlayOptionsToolTip =
    Loc("Shell.ToolBar.PlayOptionsToolTip", "Change Play Mode and Play Settings");
constexpr TextLiteral PlayModesHeadingText = Loc("Shell.ToolBar.PlayModes", "Modes");
constexpr TextLiteral PlayPlayersHeadingText =
    Loc("Shell.ToolBar.PlayPlayersHeading", "Multiplayer Options");
constexpr TextLiteral PlayPlayersText = Loc("Shell.ToolBar.PlayPlayers", "Number of Players");
constexpr TextLiteral PlayPlayersToolTip =
    Loc("Shell.ToolBar.PlayPlayersToolTip",
        "How many games do you want to run? The first one follows the play mode, the others open "
        "in their own windows.");
constexpr TextLiteral PlayTipText =
    Loc("Shell.ToolBar.PlayTip", "Launching a game (preview or on device) with a different mode "
                                 "will change your default 'Play' mode in the toolbar");

constexpr StringView PlayOptionsSimulateSeparator = "SimulateSeparator";

// 플레이어 수 칸의 최소 너비다.
constexpr float PlayPlayersMinWidth = 60.0f;
// 안내 글 줄바꿈 폭과 여백이다(UE WrapTextAt(250)·SBox Padding(16, 3)).
constexpr float PlayTipWrapWidth = 250.0f;
constexpr Vec4 PlayTipPadding{16.0f, 3.0f, 16.0f, 3.0f};

} // namespace

Result<void> ShellToolBar::RegisterPlayOptionsEntries() noexcept {
    auto added = registry_.RegisterMenu(owner_, ShellPlayOptionsMenuName);
    // Modes: 고르면 그 방식을 기억하고 바로 Play한다. 마지막 방식에 체크가 선다(44.4.1 4, 53.5c절 —
    // 글과 툴팁은 Strata.PlayWorld 명령).
    if (added) {
        added = registry_.AddSection(
            owner_, ShellPlayOptionsMenuName,
            {.name = ShellPlayOptionsModesSection, .heading = Text(PlayModesHeadingText)});
    }

    struct ModeEntry {
        StringView name;
        ui::VectorImageKey icon;
        Guid command;
    };

    for (const ModeEntry& entry : {ModeEntry{ShellPlayOptionsSelectedViewportEntry, ui::icons::Play,
                                             PlayWorldPlayInViewportCommand},
                                   ModeEntry{ShellPlayOptionsNewWindowEntry,
                                             ui::VectorImageKey::FromPath("Toolbar/PlayNewWindow"),
                                             PlayWorldPlayInNewWindowCommand}}) {
        if (added) {
            added = registry_.AddEntry(
                owner_, ShellPlayOptionsMenuName, ShellPlayOptionsModesSection,
                {.kind = MenuEntryKind::Command,
                 .name = entry.name,
                 .action = {.check = ui::MenuCheckKind::Mark, .icon = entry.icon},
                 .command = entry.command});
        }
    }

    // Simulate는 구분선 아래에 있고 마지막 방식의 체크가 없다(54.6절 — UE "SimulateSeparator").
    if (added) {
        added = registry_.AddEntry(
            owner_, ShellPlayOptionsMenuName, ShellPlayOptionsModesSection,
            {.kind = MenuEntryKind::Separator, .name = PlayOptionsSimulateSeparator});
    }

    if (added) {
        added = registry_.AddEntry(
            owner_, ShellPlayOptionsMenuName, ShellPlayOptionsModesSection,
            {.kind = MenuEntryKind::Command,
             .name = ShellPlayOptionsSimulateEntry,
             .action = {.icon = ui::VectorImageKey::FromPath("Toolbar/Simulate")},
             .command = PlayWorldSimulateCommand});
    }

    // Tip: 방식 바로 아래의 구분선 + 흐린 안내 글이다(UE "LevelEditorPlayTip" — 위젯이라 동적
    // 묶음이 짓는다).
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

    // 플레이어 수다(57.4절 12). 칸은 메뉴를 열 때마다 새로 만들어 지금 값에서 시작한다.
    if (added) {
        added = registry_.AddDynamicSection(
            owner_, ShellPlayOptionsMenuName,
            {.name = ShellPlayOptionsPlayersSection, .heading = Text(PlayPlayersHeadingText)},
            {.menu = MenuDynamicFill::CreateLambda(
                 [this](ui::MenuBuilder& menu, const MenuFillContext&) noexcept -> Result<void> {
                     auto count = MakePlayerCountBox();
                     if (!count) {
                         return Result<void>::Failure(count.Error());
                     }

                     menu.AddWidget(Text(PlayPlayersText), count.Value());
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

Result<SharedPtr<ui::Element>> ShellToolBar::MakePlayerCountBox() noexcept {
    using Out = Result<SharedPtr<ui::Element>>;
    const ui::Platform platform{.readClipboardText = &platform::ReadClipboardText,
                                .writeClipboardText = &platform::WriteClipboardText};
    auto made = SharedPtr<ui::SpinBox>::TryMake(allocator_, allocator_, shaper_, platform);
    if (!made) {
        return Out::Failure(made.Error());
    }

    ui::SpinBox& spin = *made.Value();
    Result<void> ready = spin.Initialize(ui::NormalFontSize);
    if (ready) {
        ready = spin.SetNumericKind(ui::NumericKind::Int32);
    }

    if (ready) {
        ready = spin.SetValueRange(1.0, static_cast<double>(TryoutMaxPlayers));
    }

    if (ready) {
        ready = spin.SetDelta(1.0);
    }

    if (ready) {
        ready = spin.SetMinDesiredWidth(PlayPlayersMinWidth);
    }

    if (ready) {
        ready = spin.SetValue(static_cast<double>(tryout_.NumberOfPlayers()));
    }

    if (ready) {
        ready = ui::SetTextToolTip(spin, allocator_, shaper_, Text(PlayPlayersToolTip));
    }

    if (!ready) {
        return Out::Failure(ready.Error());
    }

    spin.SetOnCommitted(Delegate<void(double, ui::SpinCommitReason)>::CreateLambda(
        [this](double value, ui::SpinCommitReason) noexcept {
            tryout_.SetNumberOfPlayers(static_cast<int32>(value));
        }));
    return Out::Success(made.Value());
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

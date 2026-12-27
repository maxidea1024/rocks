#include "ShellToolBar.h"

#include "ShellLevels.h"
#include "ShellTryout.h"

#include <EditorFramework/Commands/GenericCommandIds.h>
#include <EditorFramework/EditorFrameworkLog.h>
#include <EditorFramework/Shell/ShellAssetBrowsing.h>
#include <EditorFramework/Shell/ShellMenuNames.h>

#include <Base/InitializerList.h>
#include <Core/Diagnostics/Log.h>
#include <Localization/Loc.h>
#include <ToolElements/Dialogs/MessageDialog.h>
#include <ToolElements/ToolBars/ToolBar.h>
#include <ToolElements/ToolBars/ToolBarBuilder.h>
#include <UiCore/Styles/CoreIcons.h>
#include <UiCore/Styles/ToolBarStyle.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Layout/HorizontalStack.h>
#include <UiFramework/Layout/Overlay.h>

namespace rocks::editor {

namespace {

// 주 툴바 글자다(Docs/Design/RocksStrata 20.11절 STD166).
constexpr TextLiteral ToolBarBrowseLevelText = Loc("Shell.ToolBar.BrowseLevel", "Browse Level");
constexpr TextLiteral ToolBarBrowseLevelToolTip =
    Loc("Shell.ToolBar.BrowseLevelToolTip", "Shows the open level in the Asset Browser.");
constexpr TextLiteral ToolBarSettingsText = Loc("Shell.ToolBar.Settings", "Settings");
constexpr TextLiteral ToolBarSettingsToolTip =
    Loc("Shell.ToolBar.SettingsToolTip", "Project and Editor settings");

// 셸 항목 이름이다(자리 대상).
constexpr StringView ToolBarSaveEntry = "SaveCurrentLevel";
constexpr StringView ToolBarBrowseEntry = "BrowseLevel";
constexpr StringView ToolBarPlayEntry = "Play";
constexpr StringView ToolBarResumeEntry = "Resume";
constexpr StringView ToolBarPauseEntry = "Pause";
constexpr StringView ToolBarSkipEntry = "Skip";
constexpr StringView ToolBarStopEntry = "Stop";
constexpr StringView ToolBarSimulateEntry = "Simulate";
constexpr StringView ToolBarPossessEjectEntry = "PossessEject";
constexpr StringView ToolBarSettingsEntry = "LevelToolbarQuickSettings";

} // namespace

ShellToolBar::ShellToolBar(Allocator& allocator, MenuRegistry& registry, ShellLevels& levels,
                           ShellTryout& tryout, ShellAssetBrowsing& assetBrowsing,
                           SharedPtr<ui::TextShaper> shaper,
                           LevelEditorMenuContext menuContext) noexcept
    : allocator_(allocator), registry_(registry), levels_(levels), tryout_(tryout),
      assetBrowsing_(assetBrowsing), shaper_(Move(shaper)), menuContext_(menuContext) {
}

ShellToolBar::~ShellToolBar() noexcept {
    if (message_ && message_->IsOpen()) {
        (void)message_->Close();
    }

    if (listening_) {
        registry_.RemoveListener(*this);
    }
}

Result<void> ShellToolBar::Register() noexcept {
    if (owner_.IsActive()) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    auto owner = registry_.CreateOwner("EditorFramework.ToolBar");
    if (!owner) {
        return Result<void>::Failure(owner.Error());
    }

    owner_ = Move(owner.Value());
    auto registered = RegisterEntries();
    if (!registered) {
        owner_.Reset();
    }

    return registered;
}

Result<void> ShellToolBar::RegisterEntries() noexcept {
    auto added = registry_.RegisterMenu(owner_, ShellMainToolBarName, {.kind = MenuKind::ToolBar});
    if (added) {
        added =
            registry_.RegisterMenu(owner_, ShellSettingsToolBarName, {.kind = MenuKind::ToolBar});
    }

    if (added) {
        added = registry_.RegisterMenu(owner_, ShellToolBarSettingsMenuName);
    }

    // 왼쪽 묶음 넷이다(UE 모드·에셋·재생 툴바 순 — 빈 묶음은 그려지지 않는다).
    for (const StringView section : {ShellToolBarFileSection, ShellToolBarModesSection,
                                     ShellToolBarContentSection, ShellToolBarPlaySection}) {
        if (added) {
            added = registry_.AddSection(
                owner_, ShellMainToolBarName,
                {.name = section, .insert = {.position = MenuInsertPosition::Default}});
        }
    }

    if (added) {
        added = registry_.AddSection(owner_, ShellSettingsToolBarName,
                                     {.name = ShellToolBarSettingsSection});
    }

    if (added) {
        added = registry_.AddSection(owner_, ShellToolBarSettingsMenuName,
                                     {.name = ShellToolBarSettingsMenuSection});
    }

    // File: Save Current Level(글·툴팁·켜짐·단축키는 Strata.MainFrame 명령)과 Browse Level이다.
    if (added) {
        added = registry_.AddEntry(owner_, ShellMainToolBarName, ShellToolBarFileSection,
                                   {.kind = MenuEntryKind::Command,
                                    .name = ToolBarSaveEntry,
                                    .action = {.icon = ui::icons::Save},
                                    .command = MainFrameSaveLevelCommand});
    }

    if (added) {
        added = registry_.AddEntry(owner_, ShellMainToolBarName, ShellToolBarFileSection,
                                   {.kind = MenuEntryKind::Action,
                                    .name = ToolBarBrowseEntry,
                                    .label = ToolBarBrowseLevelText,
                                    .action = {.execute = Delegate<void()>::CreateLambda(
                                                   [this]() noexcept { BrowseLevel(); }),
                                               .canExecute = Delegate<bool()>::CreateLambda(
                                                   [this]() noexcept { return HasLevel(); }),
                                               .icon = ui::icons::BrowseContent,
                                               .toolTip = ToolBarBrowseLevelToolTip}});
    }

    // Play: Tryout Play·Resume·Pause·Skip·Stop이다(35.14절 4 — 글·툴팁·켜짐·보임·단축키는
    // Strata.PlayWorld 명령, UE FPlayWorldCommands 툴바 순서). 보임은 명령이 정한다: 세션이
    // 없으면 Play·Skip·Stop, 돌면 Pause·Skip·Stop, pause면 Resume·Skip·Stop이다. 칸 스타일은
    // backplate 묶음이다(44.4.1 4 — UE BuildToolbar StyleNameOverride: Play LeftPlay, Resume·Pause
    // Left, Skip Center, Stop CenterStop, 끝의 Play Options RightCombo). Stop 뒤의 한 칸은 세션이
    // 없으면 Simulate, 조종을 놓거나 잡을 수 있으면 Eject나 Possess다(54.5절·54.6절).
    struct PlayEntry {
        StringView name;
        ui::VectorImageKey icon;
        Guid command;
        StringView style;
    };

    for (const PlayEntry& entry :
         {PlayEntry{ToolBarPlayEntry, ui::icons::Play, PlayWorldPlayCommand,
                    ui::BackplateLeftPlayToolBarStyleName},
          PlayEntry{ToolBarResumeEntry, ui::icons::Play, PlayWorldResumeCommand,
                    ui::BackplateLeftToolBarStyleName},
          PlayEntry{ToolBarPauseEntry, ui::icons::Pause, PlayWorldPauseCommand,
                    ui::BackplateLeftToolBarStyleName},
          PlayEntry{ToolBarSkipEntry, ui::icons::Skip, PlayWorldSkipCommand,
                    ui::BackplateCenterToolBarStyleName},
          PlayEntry{ToolBarStopEntry, ui::icons::Stop, PlayWorldStopCommand,
                    ui::BackplateCenterStopToolBarStyleName},
          PlayEntry{ToolBarSimulateEntry, ui::VectorImageKey::FromPath("Toolbar/Simulate"),
                    PlayWorldSimulateCommand, ui::BackplateCenterToolBarStyleName},
          PlayEntry{ToolBarPossessEjectEntry, ui::VectorImageKey::FromPath("Toolbar/Eject"),
                    PlayWorldPossessEjectCommand, ui::BackplateCenterToolBarStyleName}}) {
        if (added) {
            added = registry_.AddEntry(owner_, ShellMainToolBarName, ShellToolBarPlaySection,
                                       {.kind = MenuEntryKind::Command,
                                        .name = entry.name,
                                        .action = {.icon = entry.icon},
                                        .command = entry.command,
                                        .styleName = entry.style});
        }
    }

    if (added) {
        added = RegisterPlayOptionsEntries();
    }

    // Content: Add 콤보와 그 메뉴다(36장 36.3절 16).
    if (added) {
        added = RegisterAddEntries();
    }

    // 오른쪽 Settings 콤보다(UE LevelToolbarQuickSettings — 메뉴 항목은 설정 화면 모듈이 더한다).
    if (added) {
        added = registry_.AddEntry(
            owner_, ShellSettingsToolBarName, ShellToolBarSettingsSection,
            {.kind = MenuEntryKind::SubMenu,
             .name = ToolBarSettingsEntry,
             .label = ToolBarSettingsText,
             .action = {.icon = ui::icons::Settings, .toolTip = ToolBarSettingsToolTip},
             .subMenu = ShellToolBarSettingsMenuName,
             .downArrow = false});
    }

    return added;
}

Result<void> ShellToolBar::Build(ui::Application& app,
                                 const SharedPtr<ui::Overlay>& host) noexcept {
    if (host_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (!host || !levels_.MainFrameCommandList() || !tryout_.CommandList()) {
        return Result<void>::Failure(!host ? ErrorCode::InvalidArgument : ErrorCode::NotReady);
    }

    if (fill_.CommandListCount() == 0) {
        Result<void> commands = fill_.AddCommands(*levels_.MainFrameCommandList());
        if (commands) {
            commands = fill_.AddCommands(*tryout_.CommandList());
        }

        if (commands) {
            commands = fill_.Add(menuContext_);
        }

        if (!commands) {
            return commands;
        }
    }

    auto row = MakeRow();
    Result<void> ready = row ? host->TryAddChild(row.Value()) : Result<void>::Failure(row.Error());
    if (ready) {
        ready = registry_.AddListener(*this);
    }

    if (!ready) {
        if (row) {
            (void)host->RemoveChild(*row.Value());
        }

        row_.Reset();
        main_.Reset();
        settings_.Reset();
        return ready;
    }

    listening_ = true;
    app_ = &app;
    host_ = host;
    return Result<void>::Success();
}

void ShellToolBar::OnMenusChanged(MenuRegistry&, uint64) noexcept {
    if (!host_ || rebuild_) {
        return;
    }

    // 툴바를 바꾸는 일은 다음 프레임이다(알림은 등록 호출 안 — 툴바 단추 동작 안일 수도 있다).
    auto timer = app_->StartFrameTimer(
        host_, Delegate<void(double)>::CreateLambda([this](double) noexcept { Rebuild(); }));
    if (!timer) {
        Log::Error(LogEditorFramework,
                   "The main tool bar rebuild could not be scheduled ({Error}); the old tool bar "
                   "stays",
                   ErrorCodeName(timer.Error()));
        return;
    }

    rebuild_ = Move(timer.Value());
}

Result<SharedPtr<ui::ToolBar>> ShellToolBar::MakeToolBar(StringView menu,
                                                         bool showLabels) noexcept {
    ui::ToolBarBuilder builder(allocator_, shaper_, levels_.MainFrameCommandList(),
                               ui::ToolBarKind::Slim);
    builder.SetLabelVisibility(showLabels);
    if (auto filled = registry_.FillToolBar(menu, builder, fill_); !filled) {
        return Result<SharedPtr<ui::ToolBar>>::Failure(filled.Error());
    }

    return builder.MakeToolBar();
}

Result<SharedPtr<ui::Element>> ShellToolBar::MakeRow() noexcept {
    // 두 툴바 모두 아이콘만 보인다. 오른쪽 Settings는 화살표도 없는 톱니다(44.4.5절 — UE는 글자를
    // 보인다). 이름은 툴팁과 접근 이름으로 남는다.
    auto main = MakeToolBar(ShellMainToolBarName, false);
    if (!main) {
        return Result<SharedPtr<ui::Element>>::Failure(main.Error());
    }

    auto settings = MakeToolBar(ShellSettingsToolBarName, false);
    if (!settings) {
        return Result<SharedPtr<ui::Element>>::Failure(settings.Error());
    }

    auto row = SharedPtr<ui::HorizontalStack>::TryMake(allocator_, allocator_);
    if (!row) {
        return Result<SharedPtr<ui::Element>>::Failure(row.Error());
    }

    // 왼쪽 툴바가 남는 폭을 채워 넘치면 넘침 메뉴로 보낸다(두 툴바 사이 = UE 사용자 툴바 자리).
    auto added = row.Value()->TryAddSlot(main.Value(), ui::Fill(1));
    if (added) {
        added = row.Value()->TryAddSlot(settings.Value(), ui::Auto);
    }

    if (!added) {
        return Result<SharedPtr<ui::Element>>::Failure(added.Error());
    }

    main_ = Move(main.Value());
    settings_ = Move(settings.Value());
    row_ = row.Value();
    return Result<SharedPtr<ui::Element>>::Success(Move(row.Value()));
}

void ShellToolBar::Rebuild() noexcept {
    // 예약은 한 번이다(콜백 안에서 놓아도 된다 — UiTimer 계약).
    rebuild_.Reset();
    SharedPtr<ui::Element> previous = row_;
    SharedPtr<ui::ToolBar> previousMain = main_;
    SharedPtr<ui::ToolBar> previousSettings = settings_;
    auto row = MakeRow();
    if (!row) {
        Log::Error(LogEditorFramework,
                   "The main tool bar could not be rebuilt ({Error}); the old tool bar stays",
                   ErrorCodeName(row.Error()));
        return;
    }

    // 새 줄을 먼저 놓고 앞 줄을 뺀다(놓지 못하면 앞 툴바가 그대로 남는다 — 같은 프레임 안이라 둘이
    // 함께 그려지지 않는다).
    if (auto added = host_->TryAddChild(row.Value()); !added) {
        row_ = Move(previous);
        main_ = Move(previousMain);
        settings_ = Move(previousSettings);
        Log::Error(LogEditorFramework,
                   "The rebuilt main tool bar could not be placed ({Error}); the old tool bar "
                   "stays",
                   ErrorCodeName(added.Error()));
        return;
    }

    if (previous) {
        (void)host_->RemoveChild(*previous);
    }
}

void ShellToolBar::BrowseLevel() noexcept {
    if (!HasLevel()) {
        return;
    }

    if (auto shown = assetBrowsing_.ShowAsset(levels_.Session().LevelId()); !shown) {
        Log::Warning(LogEditorFramework,
                     "The open level could not be shown in the Asset Browser ({Error})",
                     ErrorCodeName(shown.Error()));
    }
}

bool ShellToolBar::HasLevel() const noexcept {
    return levels_.Session().IsOpen();
}

} // namespace rocks::editor

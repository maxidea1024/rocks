#include "ShellMajorTabs.h"

#include "../Home/HomeView.h"
#include "ShellContent.h"
#include "ShellMenuBar.h"

#include <EditorFramework/EditorFrameworkLog.h>
#include <EditorFramework/Shell/ShellMenuNames.h>

#include <Core/Diagnostics/Log.h>
#include <Localization/Loc.h>
#include <ToolElements/Docking/DockManager.h>
#include <ToolElements/Docking/DockTabSpawners.h>
#include <UiCore/Styles/FontStyle.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Layout/Overlay.h>
#include <UiFramework/Text/TextLabel.h>

namespace rocks::editor {

namespace {

constexpr TextLiteral HomeTabText = Loc("Shell.MajorTab.Home", "Home");
constexpr TextLiteral LevelTabText = Loc("Shell.MajorTab.LevelEditor", "Level Editor");
// 레벨 에셋 종류와 같은 아이콘이다(UE SLevelEditor::GetTabIcon).
constexpr ui::VectorImageKey LevelTabIcon = ui::VectorImageKey::FromPath("AssetBrowser/Level");
// 레벨 에셋의 색이다(UE LevelEditor.AssetColor).
constexpr Color LevelTabColor{255, 156, 0, 255};
constexpr ui::VectorImageKey HomeTabIcon = ui::VectorImageKey::FromPath("GraphView/Home");
// 저장하지 않은 편집 마커다(UE SLevelEditor::GetTabSuffix).
constexpr StringView LevelTabDirtyMark = "*";
// 주 창 키 초점의 사용자다.
constexpr uint32 FocusUser = 0;

} // namespace

ShellMajorTabs::ShellMajorTabs(Allocator& allocator, const ShellContent& content,
                               SharedPtr<ui::TextShaper> shaper) noexcept
    : allocator_(allocator), tabs_(content.majorTabs), level_(content.level),
      notificationArea_(content.notificationArea), notificationInset_(content.notificationInset),
      shaper_(Move(shaper)), levelTitle_(allocator) {
}

ShellMajorTabs::~ShellMajorTabs() noexcept = default;

Result<void> ShellMajorTabs::Initialize(HomeFactory&& makeHome,
                                        Delegate<void()>&& reloadProjects) noexcept {
    if (homeHost_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    auto host = SharedPtr<ui::Overlay>::TryMake(allocator_, allocator_);
    if (!host) {
        return Result<void>::Failure(host.Error());
    }

    homeHost_ = Move(host.Value());
    makeHome_ = Move(makeHome);
    reloadProjects_ = Move(reloadProjects);
    SharedPtr<ui::TextLabel> homeLabel;
    auto added = AddTab(ShellHomeTabId, HomeTabText, HomeTabIcon, homeHost_, homeLabel);
    if (added) {
        added = tabs_->SetTabNameHidden(ShellHomeTabId, true);
    }

    // 나중에 연 탭이 앞에 선다(STD393 — 레벨 탭으로 시작한다).
    if (added) {
        added = AddTab(ShellLevelTabId, LevelTabText, LevelTabIcon, level_, levelLabel_);
    }

    if (added) {
        added = tabs_->SetTabIconColor(ShellLevelTabId, LinearColor::FromSRGB(LevelTabColor));
    }

    return added;
}

Result<void> ShellMajorTabs::AddTab(StringView id, const Text& name, const ui::VectorImageKey& icon,
                                    SharedPtr<ui::Element> content,
                                    SharedPtr<ui::TextLabel>& label) noexcept {
    auto made = ui::MakeDockTabLabel(allocator_, shaper_, name);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    label = made.Value();
    auto spawner = ui::DockTabSpawner::TryCreateLambda(
        allocator_, [header = label, body = Move(content)](Allocator&) noexcept {
            return Result<ui::DockTabViews>::Success({.header = header, .content = body});
        });
    if (!spawner) {
        return Result<void>::Failure(spawner.Error());
    }

    auto added = tabs_->RegisterSpawner(id, name, {}, ui::DockRole::Major, false, false,
                                        Move(spawner.Value()));
    if (added) {
        added = tabs_->SetTabIcon(id, icon);
    }

    return added ? tabs_->OpenTab(id) : Move(added);
}

Result<SharedPtr<ui::Element>> ShellMajorTabs::BuildMenuBars(ui::Application& app,
                                                             ShellMenuBar& level,
                                                             ShellMenuBar& home) noexcept {
    auto host = SharedPtr<ui::Overlay>::TryMake(allocator_, allocator_);
    if (!host) {
        return Result<SharedPtr<ui::Element>>::Failure(host.Error());
    }

    // 감춘 막대는 자리도 입력도 없다(ShellMenuBar::SetShown).
    auto levelHost = level.Build(app, ShellMainMenuName);
    if (!levelHost) {
        return levelHost;
    }

    auto homeHost = home.Build(app, ShellHomeMenuName);
    if (!homeHost) {
        return homeHost;
    }

    auto added = host.Value()->TryAddChild(levelHost.Value());
    if (added) {
        added = host.Value()->TryAddChild(homeHost.Value());
    }

    if (added) {
        added = (homeApplied_ ? level : home).SetShown(false);
    }

    if (!added) {
        return Result<SharedPtr<ui::Element>>::Failure(added.Error());
    }

    levelBar_ = &level;
    homeBar_ = &home;
    return Result<SharedPtr<ui::Element>>::Success(host.Value());
}

void ShellMajorTabs::ReleaseMenuBars() noexcept {
    levelBar_ = nullptr;
    homeBar_ = nullptr;
    menuBarsPending_ = false;
}

void ShellMajorTabs::SetApplication(ui::Application* app) noexcept {
    app_ = app;
    levelFocus_ = {};
}

void ShellMajorTabs::SetLevelTitle(StringView level, bool dirty) noexcept {
    String title(allocator_);
    Result<void> built = title.TryAppend(level);
    if (built && dirty && !level.IsEmpty()) {
        built = title.TryAppend(LevelTabDirtyMark);
    }

    // 레벨 이름은 파일 이름이라 번역하지 않는다.
    if (built && levelLabel_ && title.View() != levelTitle_.View()) {
        const Text shown = title.IsEmpty() ? Text(LevelTabText) : Text::FromValue(title.View());
        built = levelLabel_->BindText(shown, shaper_, ui::FontStyle{});
        // 탭 툴팁도 같은 이름이다.
        if (built) {
            built = tabs_->SetTabDisplayName(ShellLevelTabId, shown);
        }
    }

    if (!built) {
        Log::Warning(LogEditorFramework, "The level tab name could not be updated ({Error})",
                     ErrorCodeName(built.Error()));
        return;
    }

    levelTitle_ = Move(title);
}

void ShellMajorTabs::ShowLevel() noexcept {
    Show(ShellLevelTabId);
}

void ShellMajorTabs::ShowHome() noexcept {
    Show(ShellHomeTabId);
}

void ShellMajorTabs::Show(StringView id) noexcept {
    if (tabs_->IsActive(id)) {
        return;
    }

    if (auto shown = tabs_->ActivateTab(id); !shown) {
        Log::Warning(LogEditorFramework, "The {Tab} tab could not come to the front ({Error})", id,
                     ErrorCodeName(shown.Error()));
    }
}

bool ShellMajorTabs::IsHomeShown() const noexcept {
    return tabs_->IsActive(ShellHomeTabId);
}

void ShellMajorTabs::Tick() noexcept {
    bool home = IsHomeShown();
    if (home && !home_ && !MakeHome()) {
        ShowLevel();
        home = false;
    }

    if (home != homeApplied_) {
        ApplyShown(home);
    } else if (menuBarsPending_) {
        ApplyMenuBars(home);
    }

    if (home) {
        home_->Update();
        return;
    }

    if (app_ != nullptr) {
        const SharedPtr<ui::Element> focus = app_->GetFocus(FocusUser);
        if (focus && focus->IsWithin(*level_)) {
            levelFocus_ = WeakPtr<ui::Element>(focus);
        }
    }
}

bool ShellMajorTabs::MakeHome() noexcept {
    auto made = makeHome_.IsBound() ? makeHome_.Execute()
                                    : Result<SharedPtr<HomeView>>::Failure(ErrorCode::NotReady);
    const Result<void> added =
        made ? homeHost_->TryAddChild(made.Value()) : Result<void>::Failure(made.Error());
    if (!added) {
        Log::Error(LogEditorFramework, "The Home tab could not be built ({Error})",
                   ErrorCodeName(added.Error()));
        return false;
    }

    home_ = Move(made.Value());
    return true;
}

void ShellMajorTabs::ApplyShown(bool home) noexcept {
    homeApplied_ = home;
    ApplyMenuBars(home);
    // 상태 표시줄은 레벨 탭에만 있다.
    const Vec4 padding{0.0f, 0.0f, 0.0f, home ? 0.0f : notificationInset_};
    if (auto moved = notificationArea_->SetPadding(padding); !moved) {
        Log::Warning(LogEditorFramework, "The notification area could not move ({Error})",
                     ErrorCodeName(moved.Error()));
    }

    if (home) {
        reloadProjects_.ExecuteIfBound();
        home_->Refresh();
    }

    ApplyFocus(home);
}

void ShellMajorTabs::ApplyMenuBars(bool home) noexcept {
    if (levelBar_ == nullptr || homeBar_ == nullptr) {
        return;
    }

    // 감출 막대가 가속키를 먼저 놓는다.
    Result<void> applied = (home ? levelBar_ : homeBar_)->SetShown(false);
    if (applied) {
        applied = (home ? homeBar_ : levelBar_)->SetShown(true);
    }

    // 짓지 못한 막대는 다음 프레임에 다시 짓는다. 원인은 처음 한 번만 남긴다.
    if (!applied && !menuBarsPending_) {
        Log::Error(LogEditorFramework, "The menu bar could not be switched ({Error})",
                   ErrorCodeName(applied.Error()));
    }

    menuBarsPending_ = !applied;
}

void ShellMajorTabs::ApplyFocus(bool home) noexcept {
    if (app_ == nullptr) {
        return;
    }

    // 앞에 온 탭이 이미 초점을 가졌으면(탭을 연 동작이 정한 초점) 그대로 둔다.
    const ui::Element& front = home ? static_cast<const ui::Element&>(*home_) : *level_;
    const SharedPtr<ui::Element> current = app_->GetFocus(FocusUser);
    if (current && current->IsWithin(front)) {
        return;
    }

    Result<void> focused = Result<void>::Success();
    if (home) {
        if (ui::Element* target = home_->InitialFocus(); target != nullptr) {
            focused = app_->SetFocus(FocusUser, *target);
        }
    } else if (const SharedPtr<ui::Element> target = levelFocus_.Lock();
               target && target->IsWithin(*level_)) {
        focused = app_->SetFocus(FocusUser, target);
    }

    // 그 사이 꺼지거나 감춘 요소는 초점을 받지 못한다. 탭 바꾸기에는 영향이 없다.
    if (!focused && focused.Error() != ErrorCode::InvalidArgument) {
        Log::Warning(LogEditorFramework, "The front tab could not take the key focus ({Error})",
                     ErrorCodeName(focused.Error()));
    }
}

} // namespace rocks::editor

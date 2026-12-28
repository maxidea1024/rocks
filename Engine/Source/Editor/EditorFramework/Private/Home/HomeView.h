#pragma once

#include "../Shell/ProjectsWindowMode.h"

#include <Core/Delegate.h>
#include <Core/Memory/SharedPtr.h>
#include <Localization/Text.h>
#include <UiCore/Element.h>
#include <UiCore/VectorImageKey.h>

namespace rocks::ui {

class Button;
class NotificationList;
class Overlay;
class TextComboBox;
class TextLabel;
class TextShaper;
class UiRenderer;
class VerticalStack;

} // namespace rocks::ui

namespace rocks::editor {

class EditorNotifications;
class HomeTiles;
class RecentProjects;
class ShellProjectSwitch;
class StartupProject;

// 알림이 뜨는 자리다.
enum class HomeNotificationPlace : uint8 {
    // 본체가 알림 목록을 가진다(홈 창).
    Own,
    // 창에 이미 목록이 있다(주 창의 Home 탭 — 43.4.4절).
    Window
};

// 홈 창 본체다(Docs/Design/RocksStrata 43.4.1절 3 — UE SHomeScreen에서 웹 구획을 뺀 것). 왼쪽 열은
// 로고·New Project·My Projects와 맨 아래 "Load on Startup" 콤보, 오른쪽은 "Recent
// Projects" 머리 줄(See all projects)과 타일 판(HomeTiles)이다. 맨 위 층은 홈 창 알림 목록이다.
//
// New Project와 My Projects·See all projects는 모드와 함께 onBrowse를 부른다(셸이 프로젝트 창을
// 연다).
//
// 수명: recent·projects·notifications·startup·renderer는 본체보다 오래 산다(RunHome 수명). UI
// 스레드 전용이다.
class HomeView final : public ui::Element {
    ROCKS_UI_ELEMENT(HomeView, ui::Element)

public:
    HomeView(Allocator& allocator, SharedPtr<ui::TextShaper> shaper, RecentProjects& recent,
             ShellProjectSwitch& projects, EditorNotifications& notifications,
             StartupProject& startup, ui::UiRenderer& renderer) noexcept;
    ~HomeView() noexcept override;

    // 화면을 짓는다. 오류: 두 번 부르면 AlreadyExists, 빈 shaper InvalidArgument, 할당·셰이핑 오류.
    Result<void> Initialize(Delegate<void(ProjectsWindowMode)>&& onBrowse,
                            HomeNotificationPlace place = HomeNotificationPlace::Own) noexcept;

    // 저장소 세대가 바뀌었으면 타일을 다시 읽는다(프레임마다 부른다).
    void Update() noexcept;
    // 타일을 바로 다시 묶는다(파일이 있는지·기술자 버전도 다시 본다 — 화면이 다시 앞에 올 때).
    void Refresh() noexcept;
    // 처음 키 초점 대상이다(타일 줄, 목록이 비면 My Projects — 43.4.1절 7).
    ui::Element* InitialFocus() const noexcept;

    HomeTiles* Tiles() const noexcept {
        return tiles_.Get();
    }

    ui::Button* NewProjectButton() const noexcept {
        return newProject_.Get();
    }

    ui::Button* MyProjectsButton() const noexcept {
        return myProjects_.Get();
    }

    ui::Button* SeeAllProjectsButton() const noexcept {
        return seeAll_.Get();
    }

    // "Load on Startup" 콤보다.
    ui::TextComboBox* StartupCombo() const noexcept {
        return startupCombo_.Get();
    }

    // 본체의 알림 목록이다(HomeNotificationPlace::Window면 null).
    const SharedPtr<ui::NotificationList>& Notifications() const noexcept {
        return notifications_;
    }

    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const ui::Geometry& geometry) noexcept override;

private:
    Result<SharedPtr<ui::Element>> BuildLeftColumn() noexcept;
    // 왼쪽 열 맨 아래의 "Load on Startup" 글과 콤보를 stack에 더한다(남는 높이의 바닥).
    Result<void> AddStartupSection(ui::VerticalStack& stack) noexcept;
    Result<SharedPtr<ui::Element>> BuildRecentSection() noexcept;
    // 아이콘 + 글 단추 내용이다(가운데 정렬 — 아이콘은 단추 전경색을 따른다).
    Result<SharedPtr<ui::Element>> MakeIconLabel(const ui::VectorImageKey& icon,
                                                 const Text& text) noexcept;

    Allocator& allocator_;
    SharedPtr<ui::TextShaper> shaper_;
    RecentProjects& recent_;
    ShellProjectSwitch& projects_;
    EditorNotifications& editorNotifications_;
    StartupProject& startup_;
    ui::UiRenderer& renderer_;
    Delegate<void(ProjectsWindowMode)> onBrowse_;
    SharedPtr<ui::Overlay> root_;
    SharedPtr<HomeTiles> tiles_;
    SharedPtr<ui::Button> newProject_;
    SharedPtr<ui::Button> myProjects_;
    SharedPtr<ui::Button> seeAll_;
    SharedPtr<ui::TextComboBox> startupCombo_;
    SharedPtr<ui::NotificationList> notifications_;
    bool initialized_ = false;
};

} // namespace rocks::editor

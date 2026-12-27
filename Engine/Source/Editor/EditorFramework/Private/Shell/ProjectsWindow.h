#pragma once

#include "../Projects/NewProjectTools.h"
#include "ProjectsWindowMode.h"

#include <Core/Memory/SharedPtr.h>
#include <Core/Optional.h>
#include <Core/Text/StringView.h>
#include <UiWindowHost/Window/UiWindowSetListener.h>

namespace rocks::ui {

class Element;
class TextShaper;
class UiWindow;
class UiWindowSet;
class VectorImageAtlas;

} // namespace rocks::ui

namespace rocks::editor {

class CreatedProjectPaths;
class NewProjectSession;
class NewProjectView;
class ProjectsView;
class RecentProjects;
class ShellProjectSwitch;

// 열기 모드의 창 크기다(논리 픽셀 — 목록 하나라 UE 최소 900×640보다 작다).
inline constexpr uint32 ProjectsWindowWidth = 720;
inline constexpr uint32 ProjectsWindowHeight = 480;
// 만들기 모드의 창 크기와 가장 작은 크기다(UE GetProjectBrowserWindowSize·MinWidth·MinHeight).
inline constexpr uint32 NewProjectWindowWidth = 1206;
inline constexpr uint32 NewProjectWindowHeight = 822;
inline constexpr uint32 NewProjectWindowMinimumWidth = 900;
inline constexpr uint32 NewProjectWindowMinimumHeight = 640;

// 프로젝트 창의 재료다. 참조와 글은 창보다 오래 산다.
struct ProjectsWindowArgs {
    RecentProjects& recent;
    CreatedProjectPaths& created;
    ShellProjectSwitch& projects;
    // 창 집합이 쓰는 아이콘 묶음이다(템플릿 그림을 더 등록한다).
    ui::VectorImageAtlas& images;
    // 이 실행 파일의 절대 경로와 구성 이름이다(SDK 빌드 도구를 찾고 새 프로젝트를 빌드한다). 경로가
    // 비면 새 프로젝트를 만들 수 없다는 오류를 보인다.
    StringView executablePath{};
    StringView configuration{};
    // 참이면 창을 숨긴 채 만든다(사람 없는 실행 — 주 창과 같다, 캡처는 된다).
    bool hidden = false;
};

// 프로젝트를 고르거나 새로 만드는 별도 창이다(Docs/Design/RocksStrata 30장 STD126 개정 17·30.4절 8
// ST7c4, 43.4.3절 STD388 — UE FMainFrameActionCallbacks::NewProject의 Project Browser 창). 주 창을
// owner로 한 비모달 창이고(UE AddWindowAsNativeChild — 주 창 위, 작업 표시줄 단추 없음) 하나만
// 연다. 내용은 모드가 정한다: ProjectsView(최근 목록과 Browse... / Open / Cancel)나
// NewProjectView(템플릿·위치·이름과 Create / Cancel)다.
//
// - Open: 창이 없으면 만들고, 같은 모드로 열려 있으면 앞으로 가져와 깜박인다(UE BringToFront·
//   FlashWindow). 다른 모드로 열려 있으면 닫고 다음 Step에 새 모드로 연다. 프로젝트를 만드는
//   동안에는 모드를 바꾸지 않고 앞으로만 가져온다.
// - 닫기: OS 닫기·Cancel·Escape다. Cancel·Escape는 다음 Step에 집합이 뺀다(ShouldCloseWindow).
//   프로젝트를 만드는 동안의 닫기는 취소이고, 도구가 끝난 뒤 닫힌다.
//
// 사용 예(셸 — 메뉴가 창 집합보다 먼저 만들어지므로 집합은 Attach로 받는다):
//   ProjectsWindow projectsWindow(allocator, shaper, {.recent = recent, ...});
//   ... 주 창을 만든 뒤:
//   projectsWindow.Attach(windows, *primary);
//   ROCKS_ON_SCOPE_EXIT { projectsWindow.Detach(); };   // 창 집합보다 먼저
//   ... File › Open Project...: projectsWindow.Open(ProjectsWindowMode::OpenProject);
//
// 수명: 붙인 창 집합이 부서지기 전에 Detach한다(소멸자도 Detach하지만 그때 집합이 살아 있어야
// 한다). UI 스레드 전용이다.
class ProjectsWindow final : public ui::UiWindowSetListener {
public:
    ProjectsWindow(Allocator& allocator, SharedPtr<ui::TextShaper> shaper,
                   const ProjectsWindowArgs& args) noexcept;
    ~ProjectsWindow() noexcept override;

    ProjectsWindow(const ProjectsWindow&) = delete;
    ProjectsWindow& operator=(const ProjectsWindow&) = delete;

    // 창 집합과 owner 주 창을 단다(listener 등록). 오류: 두 번째 호출 AlreadyExists, listener 등록
    // 할당 실패.
    Result<void> Attach(ui::UiWindowSet& windows, ui::UiWindow& primary) noexcept;
    // 집합에서 뗀다(열린 창은 집합이 닫는다 — 이 객체는 더 부르지 않는다). 만들던 프로젝트는
    // 취소한다. 붙지 않았으면 아무것도 하지 않는다.
    void Detach() noexcept;

    // mode로 창을 연다(닫는 중이던 같은 모드의 창은 닫기를 거둔다). 오류: Attach 전 NotReady, 내용
    // 짓기·OS 창 만들기·창 더하기 오류(만든 것은 되돌린다).
    Result<void> Open(ProjectsWindowMode mode) noexcept;

    // 다음 Step에 창을 닫는다(Cancel·Escape). 열려 있지 않으면 아무것도 하지 않는다.
    void Close() noexcept;

    bool IsOpen() const noexcept {
        return window_ != nullptr && !closing_;
    }

    // 열린(닫는 중인) 창의 모드다. 창이 없으면 마지막 모드다.
    ProjectsWindowMode Mode() const noexcept {
        return mode_;
    }

    // 열린 창과 내용이다(없거나 다른 모드면 null — self-test).
    ui::UiWindow* Window() const noexcept {
        return window_;
    }

    ProjectsView* View() const noexcept {
        return view_.Get();
    }

    // 만든 때 받은 재료다(self-test).
    const ProjectsWindowArgs& Args() const noexcept {
        return args_;
    }

    NewProjectSession* NewProject() const noexcept {
        return session_.Get();
    }

    // 다음에 여는 만들기 창이 쓸 도구를 바꾼다(self-test — 빈 값이면 되돌린다).
    void SetNewProjectTools(const NewProjectTools& tools) noexcept {
        tools_ = tools;
    }

    // 열린 창의 목록을 다시 읽는다(최근 목록을 바꾼 뒤).
    void Refresh() noexcept;
    // mode로 연다(이미 열려 있으면 앞으로 가져온다). 실패는 Warning으로 남긴다(단추·메뉴 동작).
    void Show(ProjectsWindowMode mode) noexcept;

    void OnStepBegin() noexcept override;
    bool ShouldCloseWindow(ui::UiWindow& window) noexcept override;
    Result<void> OnWindowClosing(ui::UiWindow& window, bool closeRequested) noexcept override;
    void OnWindowRemoved(ui::UiWindow& window) noexcept override;

private:
    // 모드의 내용을 짓는다(view_나 session_을 채운다).
    Result<SharedPtr<ui::Element>> MakeContent(ProjectsWindowMode mode) noexcept;
    Result<void> OpenWindow(ProjectsWindowMode mode) noexcept;
    void BringToFront() noexcept;
    // 창이 이 객체를 더 부르지 않게 내용을 놓는다.
    void DropContent() noexcept;

    Allocator& allocator_;
    SharedPtr<ui::TextShaper> shaper_;
    ProjectsWindowArgs args_;
    NewProjectTools tools_;
    ui::UiWindowSet* windows_ = nullptr;
    ui::UiWindow* primary_ = nullptr;
    ui::UiWindow* window_ = nullptr;
    SharedPtr<ProjectsView> view_;
    SharedPtr<NewProjectSession> session_;
    // 지금 창이 빠진 뒤 열 모드다.
    Optional<ProjectsWindowMode> next_;
    ProjectsWindowMode mode_ = ProjectsWindowMode::OpenProject;
    bool closing_ = false;
};

} // namespace rocks::editor

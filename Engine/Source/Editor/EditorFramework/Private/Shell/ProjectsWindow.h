#pragma once

#include <Core/Memory/SharedPtr.h>
#include <UiWindowHost/Window/UiWindowSetListener.h>

namespace rocks::ui {

class TextShaper;
class UiWindow;
class UiWindowSet;

} // namespace rocks::ui

namespace rocks::editor {

class ProjectsView;
class RecentProjects;
class ShellProjectSwitch;

// Open Project 창 크기다(논리 픽셀 — 목록 하나라 UE 최소 900×640보다 작다).
inline constexpr uint32 ProjectsWindowWidth = 720;
inline constexpr uint32 ProjectsWindowHeight = 480;

// 프로젝트를 고르는 별도 창 "Open Project"다(Docs/Design/RocksStrata 30장 STD126 개정 17·30.4절 8
// ST7c4 — UE FMainFrameActionCallbacks::NewProject(true, false)의 Project Browser 창). 주 창을
// owner로 한 비모달 창이고(UE AddWindowAsNativeChild — 주 창 위, 작업 표시줄 단추 없음) 하나만
// 연다. 내용은 ProjectsView(최근 목록과 Browse... / Open / Cancel)다.
//
// - Open: 창이 없으면 만들고, 있으면 앞으로 가져와 깜박인다(UE BringToFront·FlashWindow).
// - 닫기: OS 닫기·Cancel·Escape다. Cancel·Escape는 다음 Step에 집합이 뺀다(ShouldCloseWindow).
//
// 사용 예(셸 — 메뉴가 창 집합보다 먼저 만들어지므로 집합은 Attach로 받는다):
//   ProjectsWindow projectsWindow(allocator, shaper, recent, projectSwitch, headless);
//   ... 주 창을 만든 뒤:
//   projectsWindow.Attach(windows, *primary);
//   ROCKS_ON_SCOPE_EXIT { projectsWindow.Detach(); };   // 창 집합보다 먼저
//   ... File › Open Project...: projectsWindow.Open();
//
// 수명: recent·projects는 이 객체보다 오래 산다. 붙인 창 집합이 부서지기 전에 Detach한다(소멸자도
// Detach하지만 그때 집합이 살아 있어야 한다). UI 스레드 전용이다.
class ProjectsWindow final : public ui::UiWindowSetListener {
public:
    // hidden이면 창을 숨긴 채 만든다(사람 없는 실행 — 주 창과 같다, 캡처는 된다).
    ProjectsWindow(Allocator& allocator, SharedPtr<ui::TextShaper> shaper, RecentProjects& recent,
                   ShellProjectSwitch& projects, bool hidden) noexcept;
    ~ProjectsWindow() noexcept override;

    ProjectsWindow(const ProjectsWindow&) = delete;
    ProjectsWindow& operator=(const ProjectsWindow&) = delete;

    // 창 집합과 owner 주 창을 단다(listener 등록). 오류: 두 번째 호출 AlreadyExists, listener 등록
    // 할당 실패.
    Result<void> Attach(ui::UiWindowSet& windows, ui::UiWindow& primary) noexcept;
    // 집합에서 뗀다(열린 창은 집합이 닫는다 — 이 객체는 더 부르지 않는다). 붙지 않았으면 아무것도
    // 하지 않는다.
    void Detach() noexcept;

    // 창을 연다(이미 열려 있으면 앞으로 가져온다 — 닫는 중이던 창은 닫기를 거둔다). 오류: Attach
    // 전 NotReady, 내용 짓기·OS 창 만들기·창 더하기 오류(만든 것은 되돌린다).
    Result<void> Open() noexcept;

    // 다음 Step에 창을 닫는다(Cancel·Escape). 열려 있지 않으면 아무것도 하지 않는다.
    void Close() noexcept;

    bool IsOpen() const noexcept {
        return window_ != nullptr && !closing_;
    }

    // 열린 창과 내용이다(없으면 null — self-test).
    ui::UiWindow* Window() const noexcept {
        return window_;
    }

    ProjectsView* View() const noexcept {
        return view_.Get();
    }

    // 열린 창의 목록을 다시 읽는다(최근 목록을 바꾼 뒤).
    void Refresh() noexcept;

    bool ShouldCloseWindow(ui::UiWindow& window) noexcept override;
    void OnWindowRemoved(ui::UiWindow& window) noexcept override;

private:
    Allocator& allocator_;
    SharedPtr<ui::TextShaper> shaper_;
    RecentProjects& recent_;
    ShellProjectSwitch& projects_;
    ui::UiWindowSet* windows_ = nullptr;
    ui::UiWindow* primary_ = nullptr;
    ui::UiWindow* window_ = nullptr;
    SharedPtr<ProjectsView> view_;
    bool hidden_ = false;
    bool closing_ = false;
};

} // namespace rocks::editor

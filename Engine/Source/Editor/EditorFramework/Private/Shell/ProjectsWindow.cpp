#include "ProjectsWindow.h"

#include "../Projects/ProjectsView.h"

#include <EditorFramework/EditorFrameworkLog.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Memory/UniquePtr.h>
#include <Localization/Loc.h>
#include <PlatformWindow/Window.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Lists/ListView.h>
#include <UiWindowHost/Window/UiWindow.h>
#include <UiWindowHost/Window/UiWindowSet.h>

namespace rocks::editor {

namespace {

// 창 제목이다(UE CreateProjectBrowserWindow 열기 모드 "Open Project").
constexpr TextLiteral ProjectsWindowTitleText = Loc("Shell.ProjectsWindow.Title", "Open Project");

} // namespace

ProjectsWindow::ProjectsWindow(Allocator& allocator, SharedPtr<ui::TextShaper> shaper,
                               RecentProjects& recent, ShellProjectSwitch& projects,
                               bool hidden) noexcept
    : allocator_(allocator), shaper_(Move(shaper)), recent_(recent), projects_(projects),
      hidden_(hidden) {
}

ProjectsWindow::~ProjectsWindow() noexcept {
    Detach();
}

Result<void> ProjectsWindow::Attach(ui::UiWindowSet& windows, ui::UiWindow& primary) noexcept {
    if (windows_ != nullptr) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (auto added = windows.AddListener(*this); !added) {
        return added;
    }

    windows_ = &windows;
    primary_ = &primary;
    return Result<void>::Success();
}

void ProjectsWindow::Detach() noexcept {
    if (windows_ == nullptr) {
        return;
    }

    // 창 집합이 창을 나중에 부숴도 Cancel이 이 객체를 부르지 않게 끊는다.
    if (view_) {
        view_->SetOnCancel({});
    }

    windows_->RemoveListener(*this);
    windows_ = nullptr;
    primary_ = nullptr;
    window_ = nullptr;
    view_.Reset();
    closing_ = false;
}

Result<void> ProjectsWindow::Open() noexcept {
    if (windows_ == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    // 하나만 연다: 있는 창을 앞으로 가져와 깜박인다(UE BringToFront·FlashWindow). 깜박임이 없는
    // 플랫폼(Unsupported)은 앞으로 가져오기만으로 충분하다.
    if (window_ != nullptr) {
        closing_ = false;
        if (!hidden_) {
            platform::Window& native = window_->NativeWindow();
            native.ShowAndActivate();
            (void)native.DrawAttention(platform::WindowAttention::UntilActivated);
        }

        return Result<void>::Success();
    }

    auto view =
        SharedPtr<ProjectsView>::TryMake(allocator_, allocator_, shaper_, recent_, projects_);
    if (!view) {
        return Result<void>::Failure(view.Error());
    }

    if (auto ready = view.Value()->Initialize(); !ready) {
        return ready;
    }

    ProjectsWindow* self = this;
    view.Value()->SetOnCancel(Delegate<void()>::CreateLambda([self]() noexcept { self->Close(); }));
    platform::WindowDesc desc;
    desc.title = ProjectsWindowTitleText.Source();
    desc.width = ProjectsWindowWidth;
    desc.height = ProjectsWindowHeight;
    desc.visible = !hidden_;
    desc.icons = windows_->WindowIcons();
    // 주 창의 native child다(UE AddWindowAsNativeChild): 주 창 위, 작업 표시줄 단추 없음, 주 창
    // 가운데. UE처럼 크기는 바꾸고 최소화·최대화는 없다.
    desc.owner = &primary_->NativeWindow();
    desc.centerOnOwner = true;
    desc.minimizable = false;
    desc.maximizable = false;
    desc.frame = platform::WindowFrame::Custom;
    auto window = platform::Window::Create(allocator_, desc);
    // 직접 그린 테두리를 지원하지 않는 플랫폼은 OS 테두리로 연다(주 창과 같다).
    if (!window && window.Error() == ErrorCode::Unsupported) {
        desc.frame = platform::WindowFrame::System;
        window = platform::Window::Create(allocator_, desc);
    }

    if (!window) {
        return Result<void>::Failure(window.Error());
    }

    // 창 바탕은 다른 대화상자와 같은 패널 색이다.
    auto background = SharedPtr<ui::Frame>::TryMake(allocator_, allocator_);
    if (!background) {
        return Result<void>::Failure(background.Error());
    }

    Result<void> filled =
        background.Value()->SetStyleBrush(ui::StyleBrush::Color(ui::ThemeSlot::Panel));
    if (filled) {
        filled = background.Value()->TryAddChild(view.Value());
    }

    if (!filled) {
        return filled;
    }

    auto added =
        windows_->Add(Move(window.Value()), background.Value(), Text(ProjectsWindowTitleText));
    if (!added) {
        return Result<void>::Failure(added.Error());
    }

    window_ = added.Value();
    view_ = view.Value();
    closing_ = false;
    // 키보드만으로 고르고 열 수 있게 목록에 초점을 둔다(Enter = Open, Escape = Cancel).
    if (auto focused = window_->App().SetFocus(0, *view_->List()); !focused) {
        Log::Info(LogEditorFramework, "The Open Project list could not take focus ({Error})",
                  ErrorCodeName(focused.Error()));
    }

    Log::Info(LogEditorFramework, "The Open Project window is open with {Count} recent projects",
              view_->Count());
    return Result<void>::Success();
}

void ProjectsWindow::Close() noexcept {
    if (window_ != nullptr) {
        closing_ = true;
    }
}

void ProjectsWindow::Refresh() noexcept {
    if (view_) {
        view_->Refresh();
    }
}

bool ProjectsWindow::ShouldCloseWindow(ui::UiWindow& window) noexcept {
    return &window == window_ && closing_;
}

void ProjectsWindow::OnWindowRemoved(ui::UiWindow& window) noexcept {
    if (&window != window_) {
        return;
    }

    if (view_) {
        view_->SetOnCancel({});
    }

    view_.Reset();
    window_ = nullptr;
    closing_ = false;
}

} // namespace rocks::editor

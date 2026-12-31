#include "ProjectsWindow.h"

#include "../Projects/NewProjectSession.h"
#include "../Projects/NewProjectView.h"
#include "../Projects/ProjectsView.h"

#include <EditorFramework/EditorFrameworkLog.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/ScopeExit.h>
#include <Localization/Loc.h>
#include <PlatformWindow/Window.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Lists/ListView.h>
#include <UiWindowHost/Window/UiWindow.h>
#include <UiWindowHost/Window/UiWindowSet.h>

namespace rocks::editor {

namespace {

// 창 제목이다(UE CreateProjectBrowserWindow "Open Project"·"New Project").
constexpr TextLiteral ProjectsWindowTitleText = Loc("Shell.ProjectsWindow.Title", "Open Project");
constexpr TextLiteral NewProjectWindowTitleText =
    Loc("Shell.ProjectsWindow.NewTitle", "New Project");

const TextLiteral& WindowTitle(ProjectsWindowMode mode) noexcept {
    return mode == ProjectsWindowMode::NewProject ? NewProjectWindowTitleText
                                                  : ProjectsWindowTitleText;
}

} // namespace

ProjectsWindow::ProjectsWindow(Allocator& allocator, SharedPtr<ui::TextShaper> shaper,
                               const ProjectsWindowArgs& args) noexcept
    : allocator_(allocator), shaper_(Move(shaper)), args_(args) {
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

    // 창 집합이 창을 나중에 부숴도 내용이 이 객체를 부르지 않게 끊는다.
    DropContent();
    windows_->RemoveListener(*this);
    windows_ = nullptr;
    primary_ = nullptr;
    window_ = nullptr;
    next_.Reset();
    closing_ = false;
}

void ProjectsWindow::DropContent() noexcept {
    if (view_) {
        view_->SetOnCancel({});
    }

    view_.Reset();
    session_.Reset();
}

Result<void> ProjectsWindow::Open(ProjectsWindowMode mode) noexcept {
    if (windows_ == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    next_.Reset();
    if (window_ == nullptr) {
        return OpenWindow(mode);
    }

    const bool creating = session_ && session_->IsRunning();
    if (mode_ != mode && !creating) {
        // 내용과 크기가 다른 창이라 닫고 다시 연다(STD388 — UE는 앞의 창을 그대로 남긴다).
        next_ = mode;
        closing_ = true;
        return Result<void>::Success();
    }

    closing_ = false;
    BringToFront();
    return Result<void>::Success();
}

void ProjectsWindow::BringToFront() noexcept {
    // 깜박임이 없는 플랫폼(Unsupported)은 앞으로 가져오기만으로 충분하다.
    if (!args_.hidden) {
        platform::Window& native = window_->NativeWindow();
        native.ShowAndActivate();
        (void)native.DrawAttention(platform::WindowAttention::UntilActivated);
    }
}

Result<SharedPtr<ui::Element>> ProjectsWindow::MakeContent(ProjectsWindowMode mode) noexcept {
    ProjectsWindow* self = this;
    auto close = Delegate<void()>::CreateLambda([self]() noexcept { self->Close(); });
    if (mode == ProjectsWindowMode::NewProject) {
        auto session =
            SharedPtr<NewProjectSession>::TryMake(allocator_, allocator_, shaper_, args_.recent,
                                                  args_.created, args_.projects, args_.images);
        if (!session) {
            return Result<SharedPtr<ui::Element>>::Failure(session.Error());
        }

        if (auto ready = session.Value()->Initialize({.executablePath = args_.executablePath,
                                                      .configuration = args_.configuration,
                                                      .tools = tools_,
                                                      .onClose = Move(close)});
            !ready) {
            return Result<SharedPtr<ui::Element>>::Failure(ready.Error());
        }

        session_ = session.Value();
        return Result<SharedPtr<ui::Element>>::Success(session_->View());
    }

    auto view = SharedPtr<ProjectsView>::TryMake(allocator_, allocator_, shaper_, args_.recent,
                                                 args_.projects);
    if (!view) {
        return Result<SharedPtr<ui::Element>>::Failure(view.Error());
    }

    if (auto ready = view.Value()->Initialize(); !ready) {
        return Result<SharedPtr<ui::Element>>::Failure(ready.Error());
    }

    view_ = view.Value();
    view_->SetOnCancel(Move(close));
    return Result<SharedPtr<ui::Element>>::Success(view_);
}

Result<void> ProjectsWindow::OpenWindow(ProjectsWindowMode mode) noexcept {
    auto content = MakeContent(mode);
    if (!content) {
        return Result<void>::Failure(content.Error());
    }

    // 여는 데 실패하면 내용을 놓는다.
    bool opened = false;
    ROCKS_ON_SCOPE_EXIT {
        if (!opened) {
            DropContent();
        }
    };

    const bool creates = mode == ProjectsWindowMode::NewProject;
    const TextLiteral& title = WindowTitle(mode);
    platform::WindowDesc desc;
    desc.title = title.Source();
    desc.width = creates ? NewProjectWindowWidth : ProjectsWindowWidth;
    desc.height = creates ? NewProjectWindowHeight : ProjectsWindowHeight;
    desc.minimumWidth = creates ? NewProjectWindowMinimumWidth : 0;
    desc.minimumHeight = creates ? NewProjectWindowMinimumHeight : 0;
    desc.visible = !args_.hidden;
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
        filled = background.Value()->TryAddChild(content.Value());
    }

    if (!filled) {
        return filled;
    }

    auto added = windows_->Add(Move(window.Value()), background.Value(), Text(title));
    if (!added) {
        return Result<void>::Failure(added.Error());
    }

    window_ = added.Value();
    // 초점이 없어도 Escape로 닫는다(Docs/Design/UiToolkit 20.7절 창 키 대상).
    window_->App().SetWindowKeyTarget(content.Value());
    mode_ = mode;
    closing_ = false;
    opened = true;
    if (session_) {
        // 타이머만 없는 창이라 쓸 수 있다(오류 글은 글자를 고칠 때 바뀐다).
        if (auto attached = session_->AttachWindow(*window_); !attached) {
            Log::Warning(LogEditorFramework,
                         "The New Project window will not check its folder again ({Error})",
                         ErrorCodeName(attached.Error()));
        }

        Log::Info(LogEditorFramework, "The New Project window is open");
        return Result<void>::Success();
    }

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

void ProjectsWindow::Show(ProjectsWindowMode mode) noexcept {
    if (auto opened = Open(mode); !opened) {
        Log::Warning(LogEditorFramework, "The project window could not be opened ({Error})",
                     ErrorCodeName(opened.Error()));
    }
}

void ProjectsWindow::Refresh() noexcept {
    if (view_) {
        view_->Refresh();
    }
}

void ProjectsWindow::OnStepBegin() noexcept {
    if (session_) {
        session_->Tick();
    }

    if (window_ != nullptr || !next_) {
        return;
    }

    const ProjectsWindowMode mode = next_.Value();
    next_.Reset();
    if (auto opened = OpenWindow(mode); !opened) {
        Log::Warning(LogEditorFramework, "The project window could not be opened ({Error})",
                     ErrorCodeName(opened.Error()));
    }
}

bool ProjectsWindow::ShouldCloseWindow(ui::UiWindow& window) noexcept {
    return &window == window_ && closing_;
}

Result<void> ProjectsWindow::OnWindowClosing(ui::UiWindow& window, bool closeRequested) noexcept {
    // OS 닫기만 막는다. 스스로 닫는 창은 이미 끝났고, 셸이 끝날 때는 창을 빼며 취소한다.
    if (&window != window_ || !closeRequested || !session_ || session_->RequestClose()) {
        return Result<void>::Success();
    }

    return Result<void>::Failure(ErrorCode::Busy);
}

void ProjectsWindow::OnWindowRemoved(ui::UiWindow& window) noexcept {
    if (&window != window_) {
        return;
    }

    DropContent();
    window_ = nullptr;
    closing_ = false;
}

} // namespace rocks::editor

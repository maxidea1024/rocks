#include <EditorFramework/Menus/ShellMenuToolBar.h>

#include <EditorFramework/EditorFrameworkLog.h>

#include <Core/Diagnostics/Log.h>
#include <ToolElements/ToolBars/ToolBar.h>
#include <ToolElements/ToolBars/ToolBarBuilder.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Layout/Overlay.h>

namespace rocks::editor {

ShellMenuToolBar::ShellMenuToolBar(Allocator& allocator, MenuRegistry& registry,
                                   SharedPtr<ui::TextShaper> shaper, bool showLabels) noexcept
    : allocator_(allocator), registry_(registry), shaper_(Move(shaper)), showLabels_(showLabels),
      menuName_(allocator), styleName_(allocator) {
}

ShellMenuToolBar::~ShellMenuToolBar() noexcept {
    if (listening_) {
        registry_.RemoveListener(*this);
    }

    // 툴바 블록은 명령 목록을 날 포인터로 잡는다 — 목록과 함께 버려지도록 자리에서 뗀다(창이 이
    // 객체보다 늦게 부서져도 그리기·Tick이 놓인 목록을 묻지 않게).
    if (host_ && toolBar_) {
        (void)host_->RemoveChild(*toolBar_);
    }
}

Result<void> ShellMenuToolBar::Build(ui::Application& app, StringView menuName,
                                     const SharedPtr<ui::Overlay>& host) noexcept {
    if (host_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (menuName.IsEmpty() || !host) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto weak = app.WeakContext();
    if (!weak) {
        return Result<void>::Failure(weak.Error());
    }

    // 이름은 툴바를 짓기 바로 앞에 정한다(실패하면 아래 한곳에서 비운다).
    Result<void> ready = menuName_.TryAssign(menuName);
    SharedPtr<ui::ToolBar> toolBar;
    if (ready) {
        auto made = MakeToolBar();
        ready = made ? host->TryAddChild(made.Value()) : Result<void>::Failure(made.Error());
        if (made) {
            toolBar = Move(made.Value());
        }
    }

    if (ready) {
        ready = registry_.AddListener(*this);
        if (!ready) {
            (void)host->RemoveChild(*toolBar);
        }
    }

    if (!ready) {
        menuName_.Clear();
        return ready;
    }

    listening_ = true;
    app_ = Move(weak.Value());
    host_ = host;
    toolBar_ = Move(toolBar);
    return Result<void>::Success();
}

void ShellMenuToolBar::OnMenusChanged(MenuRegistry&, uint64) noexcept {
    RequestRebuild();
}

void ShellMenuToolBar::RequestRebuild() noexcept {
    if (!host_ || rebuild_) {
        return;
    }

    ui::Application* app = LiveApplication();
    if (app == nullptr) {
        return;
    }

    // 툴바를 바꾸는 일은 다음 프레임이다(알림은 등록 호출 안 — 툴바 단추 동작 안일 수도 있다).
    auto timer = app->StartFrameTimer(
        host_, Delegate<void(double)>::CreateLambda([this](double) noexcept { Rebuild(); }));
    if (!timer) {
        Log::Error(
            LogEditorFramework,
            "The tool bar '{Menu}' rebuild could not be scheduled ({Error}); the old tool bar "
            "stays",
            menuName_.View(), ErrorCodeName(timer.Error()));
        return;
    }

    rebuild_ = Move(timer.Value());
}

Result<SharedPtr<ui::ToolBar>> ShellMenuToolBar::MakeToolBar() noexcept {
    // 명령 항목은 채우기 문맥의 목록에서 찾는다(빌더 목록은 없다 — 25.5절 5).
    ui::ToolBarBuilder builder(allocator_, shaper_, {}, ui::ToolBarKind::Slim);
    builder.SetLabelVisibility(showLabels_);
    builder.SetStyleName(styleName_.View());
    if (auto filled = registry_.FillToolBar(menuName_.View(), builder, fill_); !filled) {
        return Result<SharedPtr<ui::ToolBar>>::Failure(filled.Error());
    }

    return builder.MakeToolBar();
}

void ShellMenuToolBar::Rebuild() noexcept {
    // 예약은 한 번이다(콜백 안에서 놓아도 된다 — UiTimer 계약).
    rebuild_.Reset();
    if (LiveApplication() == nullptr) {
        return;
    }

    auto made = MakeToolBar();
    if (!made) {
        Log::Error(LogEditorFramework,
                   "The tool bar '{Menu}' could not be rebuilt ({Error}); the old tool bar stays",
                   menuName_.View(), ErrorCodeName(made.Error()));
        return;
    }

    // 새 막대를 먼저 붙이고, 붙은 뒤에 앞 막대를 뗀다(실패하면 앞 막대가 그대로 — 32.122절 N1).
    if (auto added = host_->TryAddChild(made.Value()); !added) {
        Log::Error(LogEditorFramework,
                   "The rebuilt tool bar '{Menu}' could not be placed ({Error}); the old tool bar "
                   "stays",
                   menuName_.View(), ErrorCodeName(added.Error()));
        return;
    }

    if (toolBar_) {
        (void)host_->RemoveChild(*toolBar_);
    }

    toolBar_ = Move(made.Value());
}

ui::Application* ShellMenuToolBar::LiveApplication() noexcept {
    if (auto app = app_.Lock(); app && *app) {
        return *app;
    }

    Log::Error(LogEditorFramework,
               "The tool bar '{Menu}' outlived its window; menu changes are ignored (destroy the "
               "tool bar with its window)",
               menuName_.View());
    return nullptr;
}

} // namespace rocks::editor

#include "ShellStatusBarToolBar.h"

#include <EditorFramework/EditorFrameworkLog.h>
#include <EditorFramework/Shell/ShellMenuNames.h>

#include <Core/Diagnostics/Log.h>
#include <ToolElements/ToolBars/ToolBar.h>
#include <ToolElements/ToolBars/ToolBarBuilder.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Layout/Overlay.h>

namespace rocks::editor {

ShellStatusBarToolBar::ShellStatusBarToolBar(Allocator& allocator, MenuRegistry& registry,
                                             SharedPtr<ui::TextShaper> shaper) noexcept
    : allocator_(allocator), registry_(registry), shaper_(Move(shaper)) {
}

ShellStatusBarToolBar::~ShellStatusBarToolBar() noexcept {
    if (listening_) {
        registry_.RemoveListener(*this);
    }
}

Result<void> ShellStatusBarToolBar::Register() noexcept {
    if (owner_.IsActive()) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    auto owner = registry_.CreateOwner("EditorFramework.StatusBar");
    if (!owner) {
        return Result<void>::Failure(owner.Error());
    }

    owner_ = Move(owner.Value());
    auto registered =
        registry_.RegisterMenu(owner_, ShellStatusBarToolBarName, {.kind = MenuKind::ToolBar});
    if (!registered) {
        owner_.Reset();
    }

    return registered;
}

Result<void> ShellStatusBarToolBar::Build(ui::Application& app,
                                          const SharedPtr<ui::Overlay>& host) noexcept {
    if (host_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (!host) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto made = MakeToolBar();
    Result<void> ready =
        made ? host->TryAddChild(made.Value()) : Result<void>::Failure(made.Error());
    if (ready) {
        ready = registry_.AddListener(*this);
    }

    if (!ready) {
        if (made) {
            (void)host->RemoveChild(*made.Value());
        }

        return ready;
    }

    toolBar_ = made.Value();
    listening_ = true;
    app_ = &app;
    host_ = host;
    return Result<void>::Success();
}

void ShellStatusBarToolBar::OnMenusChanged(MenuRegistry&, uint64) noexcept {
    if (!host_ || rebuild_) {
        return;
    }

    // 툴바를 바꾸는 일은 다음 프레임이다(알림은 등록 호출 안 — 툴바 단추 동작 안일 수도 있다).
    auto timer = app_->StartFrameTimer(
        host_, Delegate<void(double)>::CreateLambda([this](double) noexcept { Rebuild(); }));
    if (!timer) {
        Log::Error(LogEditorFramework,
                   "The status bar tool bar rebuild could not be scheduled ({Error}); the old tool "
                   "bar stays",
                   ErrorCodeName(timer.Error()));
        return;
    }

    rebuild_ = Move(timer.Value());
}

Result<SharedPtr<ui::ToolBar>> ShellStatusBarToolBar::MakeToolBar() noexcept {
    // 아이콘만이다(UE 상태 표시줄 Compile 단추). 동작 항목만 쓰므로 빌더 명령 목록은 없다.
    ui::ToolBarBuilder builder(allocator_, shaper_, {}, ui::ToolBarKind::Slim);
    builder.SetLabelVisibility(false);
    if (auto filled = registry_.FillToolBar(ShellStatusBarToolBarName, builder, fill_); !filled) {
        return Result<SharedPtr<ui::ToolBar>>::Failure(filled.Error());
    }

    return builder.MakeToolBar();
}

void ShellStatusBarToolBar::Rebuild() noexcept {
    // 예약은 한 번이다(콜백 안에서 놓아도 된다 — UiTimer 계약).
    rebuild_.Reset();
    auto made = MakeToolBar();
    if (!made) {
        Log::Error(LogEditorFramework,
                   "The status bar tool bar could not be rebuilt ({Error}); the old tool bar stays",
                   ErrorCodeName(made.Error()));
        return;
    }

    // 새 막대를 먼저 붙이고, 붙은 뒤에 앞 막대를 뗀다(실패하면 앞 막대가 그대로 — 32.122절 N1).
    if (auto added = host_->TryAddChild(made.Value()); !added) {
        Log::Error(LogEditorFramework,
                   "The rebuilt status bar tool bar could not be placed ({Error}); the old tool "
                   "bar stays",
                   ErrorCodeName(added.Error()));
        return;
    }

    if (toolBar_) {
        (void)host_->RemoveChild(*toolBar_);
    }

    toolBar_ = made.Value();
}

} // namespace rocks::editor

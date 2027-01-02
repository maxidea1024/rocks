#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "FrameRefresh.h"

#include "../MeshModelingEditorLog.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <UiCore/Element.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Application/UiTimer.h>

namespace rocks::editor {

FrameRefresh::~FrameRefresh() noexcept = default;

void FrameRefresh::Schedule() noexcept {
    if (isStopped_) {
        return;
    }

    isPending_ = true;
    ui::Application* const app = ui::Application::Find(element_);
    ui::Element* const parent = element_.Parent();
    const SharedPtr<ui::Element> self =
        parent != nullptr ? parent->FindChild(&element_) : SharedPtr<ui::Element>{};
    const SharedPtr<ui::Application*> timerApp = timerApp_.Lock();
    if ((timer_ && timerApp && *timerApp == app) || app == nullptr || !self) {
        return;
    }

    auto timer = app->StartFrameTimer(
        self, Delegate<void(double)>::CreateLambda([this](double) noexcept { Flush(); }));
    if (!timer) {
        Log::Warning(LogMeshModelingEditor, "The mesh tool panel could not be updated ({Error})",
                     ErrorCodeName(timer.Error()));
        return;
    }

    timer_ = Move(timer.Value());
    // 실패하면 다음 Schedule이 타이머를 새로 건다.
    auto context = app->WeakContext();
    timerApp_ = context ? Move(context.Value()) : WeakPtr<ui::Application*>();
}

void FrameRefresh::Flush() noexcept {
    // 타이머 콜백 안에서 토큰을 놓아도 된다.
    timer_.Reset();
    if (isPending_ && !isStopped_) {
        isPending_ = false;
        (void)refresh_.ExecuteIfBound();
    }
}

void FrameRefresh::Stop() noexcept {
    timer_.Reset();
    isPending_ = false;
    isStopped_ = true;
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA

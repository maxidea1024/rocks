#include "FrameUpdate.h"

#include "EditorFontLog.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <UiCore/Element.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Application/UiTimer.h>

namespace rocks::editor {

FrameUpdate::FrameUpdate(ui::Element& owner, Delegate<void()>&& update) noexcept
    : owner_(owner), update_(Move(update)) {
}

FrameUpdate::~FrameUpdate() noexcept = default;

void FrameUpdate::Request() noexcept {
    pending_ = !stopped_;
    Start();
}

void FrameUpdate::OnArranged() noexcept {
    if (pending_) {
        Start();
    }
}

void FrameUpdate::Stop() noexcept {
    stopped_ = true;
    pending_ = false;
    timer_.Reset();
}

void FrameUpdate::Start() noexcept {
    if (timer_ || stopped_) {
        return;
    }

    ui::Application* const app = ui::Application::Find(owner_);
    const SharedPtr<ui::Element> self =
        owner_.Parent() != nullptr ? owner_.Parent()->FindChild(&owner_) : SharedPtr<ui::Element>{};
    if (app == nullptr || !self) {
        return;
    }

    FrameUpdate* update = this;
    auto timer =
        app->StartFrameTimer(self, Delegate<void(double)>::CreateLambda([update](double) noexcept {
                                 if (update->pending_) {
                                     // 한 프레임을 더 돈다. 바뀐 글꼴은 다음 프레임에 글자에
                                     // 나타난다.
                                     update->pending_ = false;
                                     update->update_.ExecuteIfBound();
                                     return;
                                 }

                                 update->timer_.Reset();
                             }));
    if (!timer) {
        Log::Warning(LogEditorFont, "A font panel could not schedule its update ({Error})",
                     ErrorCodeName(timer.Error()));
        return;
    }

    timer_ = Move(timer.Value());
}

} // namespace rocks::editor

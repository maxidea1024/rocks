#include <ToolElements/Drawers/OutsidePressWatcher.h>

#include <Core/Diagnostics/Log.h>
#include <ToolElements/ToolElementsLog.h>
#include <UiFramework/Application/Application.h>

namespace rocks::ui {

OutsidePressWatcher::~OutsidePressWatcher() noexcept {
    Stop();
}

void OutsidePressWatcher::Start(Element& owner, Handler&& handler) noexcept {
    if (observer_ != 0) {
        return;
    }

    Application* app = Application::Find(owner);
    if (app == nullptr) {
        // 트리 밖(시험) — 바깥 누름 닫기만 빠진다.
        return;
    }

    handler_ = Move(handler);
    auto weak = app->WeakContext();
    auto observer = app->AddPressObserver(Application::PressObserver::CreateLambda(
        [this](const PointerEvent&, Span<const SharedPtr<Element>> path) noexcept {
            handler_.ExecuteIfBound(path);
        }));
    if (!weak || !observer) {
        Log::Warning(LogToolElements,
                     "Presses cannot be watched ({Error}); clicking elsewhere does not close the "
                     "drawer",
                     ErrorCodeName(!weak ? weak.Error() : observer.Error()));
        if (observer) {
            app->RemovePressObserver(observer.Value());
        }

        return;
    }

    app_ = Move(weak.Value());
    observer_ = observer.Value();
}

void OutsidePressWatcher::Stop() noexcept {
    if (observer_ == 0) {
        return;
    }

    if (auto app = app_.Lock(); app && *app) {
        (*app)->RemovePressObserver(observer_);
    }

    observer_ = 0;
    app_ = {};
}

bool OutsidePressWatcher::IsWatching() const noexcept {
    return observer_ != 0;
}

} // namespace rocks::ui

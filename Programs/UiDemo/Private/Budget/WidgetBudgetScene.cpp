#include "WidgetBudgetScene.h"

#include "../DemoLog.h"

#include <Core/Diagnostics/Log.h>
#include <UiBudgetModels/BudgetModelTypes.h>
#include <UiWidget/Core/Widget.generated.h>

namespace rocks::ui::budget {

WidgetBudgetScene::~WidgetBudgetScene() noexcept {
    ReleaseRoot();
    host_.Reset();
}

Result<void> WidgetBudgetScene::PrepareHost(BudgetSceneContext& context) noexcept {
    if (host_) {
        return Result<void>::Success();
    }

    auto host =
        UniquePtr<gallery::GalleryWidgetHost>::TryMake(context.allocator, context.allocator);
    if (!host) {
        return Result<void>::Failure(host.Error());
    }

    if (auto registered = RegisterBudgetModelTypes(host.Value()->Modules()); !registered) {
        return registered;
    }

    if (auto ready = host.Value()->Initialize(context.font); !ready) {
        return ready;
    }

    host_ = Move(host.Value());
    return Result<void>::Success();
}

gallery::GalleryWidgetHost& WidgetBudgetScene::Host() noexcept {
    return *host_;
}

Result<SharedPtr<Element>> WidgetBudgetScene::TakeRoot(ObjectHandle widget) noexcept {
    ReleaseRoot();
    auto element = host_->Take(widget);
    if (!element) {
        return element;
    }

    rootWidget_ = widget;
    root_ = element.Value();
    return element;
}

void WidgetBudgetScene::ReleaseRoot() noexcept {
    if (!host_ || rootWidget_.IsNull()) {
        return;
    }

    auto released = host_->Edit<Widget>(rootWidget_, [](Widget& widget) noexcept {
        widget.ReleaseElements();
        return Result<void>::Success();
    });
    if (!released) {
        Log::Warning(LogUiDemo,
                     "A budget scene root widget could not release its elements ({Error})",
                     ErrorCodeName(released.Error()));
    }

    rootWidget_ = {};
    root_.Reset();
}

} // namespace rocks::ui::budget

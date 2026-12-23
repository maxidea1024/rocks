#include "InlineWidgetHost.h"

#include <Core/Diagnostics/Log.h>
#include <UiWidget/Core/Widget.generated.h>

namespace rocks::ui {

namespace {

constexpr LogCategory LogInlineWidget{"UiWidget.InlineWidget"};

} // namespace

InlineWidgetHost::InlineWidgetHost(Allocator& allocator, ObjectRegistry& objects,
                                   RootRef<Widget> widget,
                                   WeakPtr<UiHostServices> services) noexcept
    : Overlay(allocator), objects_(objects), widget_(Move(widget)), services_(Move(services)) {
}

InlineWidgetHost::~InlineWidgetHost() noexcept {
    if (!widget_.IsValid()) {
        return;
    }

    SharedPtr<Element> content = ChildRefAt(0);
    if (content) {
        (void)RemoveChild(*content);
    }

    auto services = services_.Lock();
    if (!services) {
        // 해체를 미룰 앱이 없다. 안쪽 UserWidget은 자기 Element가 버려질 때 스스로 경고한다.
        return;
    }

    // Element도 함께 넘긴다. 해체 때까지 살아 있어야 안쪽 UserWidget의 OnDestruct가 자식을 볼 수
    // 있다(21.4절).
    auto queued = services->DeferTeardown(Delegate<void()>::CreateLambda(
        [objects = &objects_, widget = Move(widget_), content = Move(content)]() noexcept {
            (void)content;
            ReleaseWidget(*objects, widget.Handle());
        }));
    if (!queued) {
        Log::Warning(LogInlineWidget,
                     "Could not queue an inline widget teardown ({Error}); it is dropped",
                     ErrorCodeName(queued.Error()));
    }
}

void InlineWidgetHost::OnUiHostServicesChanged() noexcept {
    if (SharedPtr<UiHostServices> services = FindUiHostServicesRef()) {
        services_ = WeakPtr<UiHostServices>(services);
    }
}

void InlineWidgetHost::Release() noexcept {
    if (!widget_.IsValid()) {
        return;
    }

    const RootRef<Widget> widget = Move(widget_);
    const SharedPtr<Element> content = ChildRefAt(0);
    if (content) {
        (void)RemoveChild(*content);
    }

    ReleaseWidget(objects_, widget.Handle());
}

void InlineWidgetHost::ReleaseWidget(ObjectRegistry& objects, ObjectHandle widget) noexcept {
    if (auto live = objects.ResolveForWrite<Widget>(objects.OwnerAccess(), widget)) {
        live.Value().Get().Value()->ReleaseElements();
    }
}

} // namespace rocks::ui

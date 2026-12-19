#include "ViewModelDeferredBindings.h"
#include <UiWidget/Lists/ListViewWidget.generated.h>
#include <UiWidget/ViewModel/WidgetViewModels.h>
#include <UiWidget/ViewModel/WidgetViewModels.generated.h>

#include <Core/Diagnostics/Log.h>
#include <Core/ScopeExit.h>

namespace rocks::ui {

namespace {

constexpr LogCategory LogViewModelDeferred{"UiWidget.ViewModel"};

// 대기열 항목이 WidgetViewModels를 쓰기로 빌리지 못했다(53.5.4절 7항). 지금 세대면 대기 표시를
// 내려 다음 Queue·Schedule이 다시 걸게 하고, 대상이 사라진 것(StaleHandle·Destroyed)이 아니면
// Warning이다. frame이면 프레임 시작 항목, 아니면 배치 전 항목이다.
void ViewModelDeferredResolveFailed(const WeakPtr<ViewModelDeferredBindings>& weak, uint64 stamp,
                                    ErrorCode error, bool frame) noexcept {
    SharedPtr<ViewModelDeferredBindings> state = weak.Lock();
    if (!state || state->generation != stamp) {
        return;
    }

    if (frame) {
        state->frameQueued = false;
    } else {
        state->layoutQueued = false;
    }

    if (error == ErrorCode::StaleHandle || error == ErrorCode::Destroyed) {
        return;
    }

    Log::Warning(LogViewModelDeferred,
                 "Deferred view model bindings of object slot {Slot} could not run: {Error}; "
                 "they run on the next change",
                 state->self.slot, ErrorCodeName(error));
}

} // namespace

Result<void> ViewModelBindingGuard::Run(ObjectRegistry& objects, ObjectHandle written,
                                        const FieldValue& value) noexcept {
    if (running) {
        Log::Warning(LogViewModelDeferred,
                     "The view model binding {Binding} was skipped because it is already running "
                     "(recursive view model binding)",
                     binding);
        return Result<void>::Success();
    }

    if (!setter.IsBound()) {
        Log::Warning(LogViewModelDeferred,
                     "The view model binding {Binding} has no value setter; it was not executed",
                     binding);
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    running = true;
    ROCKS_ON_SCOPE_EXIT {
        running = false;
    };
    return setter.Execute(objects, written, value);
}

Result<void> ViewModelBindingGuard::ApplyItems(ObjectRegistry& objects, ObjectHandle list,
                                               Span<const ObjectHandle> items) noexcept {
    auto view = objects.ResolveForWrite<ListViewWidget>(objects.OwnerAccess(), list);
    if (!view) {
        return Result<void>::Failure(view.Error());
    }

    ListViewWidget& widget = *view.Value().Get().Value();
    const Span<const ObjectHandle> current = widget.Items();
    bool same = current.Size() == items.Size();
    for (usize index = 0; same && index < items.Size(); ++index) {
        same = current[index] == items[index];
    }

    return same ? Result<void>::Success() : widget.SetListItems(objects, items);
}

Result<void> ViewModelBindingGuard::RunItems(ObjectRegistry& objects, ObjectHandle list,
                                             Span<const ObjectHandle> items) noexcept {
    if (running) {
        Log::Warning(LogViewModelDeferred,
                     "The view model binding {Binding} was skipped because it is already running "
                     "(recursive view model binding)",
                     binding);
        return Result<void>::Success();
    }

    running = true;
    ROCKS_ON_SCOPE_EXIT {
        running = false;
    };
    return ApplyItems(objects, list, items);
}

void ViewModelDeferredBindings::Queue(usize key) noexcept {
    bool present = false;
    for (const usize waiting : pending) {
        present = present || waiting == key;
    }

    if (!present) {
        if (auto added = pending.TryPushBack(key); !added) {
            Log::Warning(LogViewModelDeferred,
                         "A delayed view model binding could not be queued ({Error}); it does "
                         "not run",
                         ErrorCodeName(added.Error()));
            return;
        }
    }

    // 도는 중이면 도는 쪽이 줍는다.
    if (!flushing) {
        Schedule();
    }
}

void ViewModelDeferredBindings::Schedule() noexcept {
    if (layoutQueued) {
        return;
    }

    SharedPtr<UiHostServices> live = host.Lock();
    if (!live) {
        return;
    }

    auto queued = live->DeferUntilLayout(Delegate<void()>::CreateLambda(
        [registry = objects, owner = self, stamp = generation, state = weakSelf]() noexcept {
            auto models =
                registry->ResolveForWrite<WidgetViewModels>(registry->OwnerAccess(), owner);
            if (models) {
                models.Value().Get().Value()->RunDeferred(*registry, stamp);
                return;
            }

            ViewModelDeferredResolveFailed(state, stamp, models.Error(), false);
        }));
    if (!queued) {
        Log::Warning(LogViewModelDeferred,
                     "Delayed view model bindings could not be queued before layout ({Error}); "
                     "they wait for the next change or FlushDelayed",
                     ErrorCodeName(queued.Error()));
        return;
    }

    layoutQueued = true;
}

void ViewModelDeferredBindings::ScheduleNextFrame() noexcept {
    if (frameQueued) {
        return;
    }

    SharedPtr<UiHostServices> live = host.Lock();
    if (!live) {
        return;
    }

    // 프레임 시작 대기열은 도는 중 넣은 항목을 다음 프레임에 돌린다 — 거기서 배치 전 처리를 건다.
    auto queued = live->DeferFrameAction(Delegate<void()>::CreateLambda(
        [registry = objects, owner = self, stamp = generation, state = weakSelf]() noexcept {
            auto models =
                registry->ResolveForWrite<WidgetViewModels>(registry->OwnerAccess(), owner);
            if (models) {
                models.Value().Get().Value()->ContinueDeferred(stamp);
                return;
            }

            ViewModelDeferredResolveFailed(state, stamp, models.Error(), true);
        }));
    if (!queued) {
        Log::Warning(LogViewModelDeferred,
                     "View model bindings could not be queued for the next frame ({Error}); tick "
                     "bindings stop until the widget is attached again",
                     ErrorCodeName(queued.Error()));
        return;
    }

    frameQueued = true;
}

void ViewModelDeferredBindings::Rebind(const SharedPtr<UiHostServices>& next) noexcept {
    ++generation;
    host = next ? WeakPtr<UiHostServices>(next) : WeakPtr<UiHostServices>();
    layoutQueued = false;
    frameQueued = false;
    if (!pending.IsEmpty() || hasTick) {
        Schedule();
    }
}

void ViewModelDeferredBindings::Reset() noexcept {
    ++generation;
    host = WeakPtr<UiHostServices>();
    layoutQueued = false;
    frameQueued = false;
    pending.Clear();
    executed.Clear();
    forward.Clear();
    reverse.Clear();
    hasTick = false;
    for (bool& warned : emptyWarned) {
        warned = false;
    }
}

bool ViewModelDeferredBindings::FirstEmpty(usize binding) noexcept {
    if (binding >= emptyWarned.Size()) {
        if (auto grown = emptyWarned.TryResize(binding + 1); !grown) {
            return false;
        }
    }

    if (emptyWarned[binding]) {
        return false;
    }

    emptyWarned[binding] = true;
    return true;
}

void ViewModelDeferredBindings::ClearEmpty(usize binding) noexcept {
    if (binding < emptyWarned.Size()) {
        emptyWarned[binding] = false;
    }
}

WidgetFieldBindings::Setter
ViewModelDeferredBindings::NotifySetter(const SharedPtr<ViewModelBindingGuard>& guard,
                                        const SharedPtr<ViewModelDeferredBindings>& state,
                                        ViewModelExecution execution, usize key) noexcept {
    if (execution == ViewModelExecution::Delayed) {
        return WidgetFieldBindings::Setter::CreateLambda(
            [state, key](ObjectRegistry&, ObjectHandle, const FieldValue&) noexcept {
                state->Queue(key);
                return Result<void>::Success();
            });
    }

    return WidgetFieldBindings::Setter::CreateLambda(
        [guard](ObjectRegistry& objects, ObjectHandle target, const FieldValue& value) noexcept {
            return guard->Run(objects, target, value);
        });
}

} // namespace rocks::ui

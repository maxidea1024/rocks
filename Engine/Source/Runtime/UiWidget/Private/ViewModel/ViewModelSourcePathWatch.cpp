#include "ViewModelSourcePathWatch.h"

#include <Core/Diagnostics/Log.h>
#include <UiWidget/ViewModel/WidgetViewModels.h>
#include <UiWidget/ViewModel/WidgetViewModels.generated.h>
#include <Object/PropertyPath.h>

namespace rocks::ui {

namespace {

constexpr LogCategory LogViewModelPaths{"UiWidget.ViewModel"};

// object의 객체 참조 필드 field를 읽은 객체다(읽기 실패·객체 참조가 아님·빈 참조면 null).
ObjectHandle ReadViewModelPathStep(ObjectRegistry& objects, ObjectHandle object,
                                   Guid field) noexcept {
    if (object.IsNull()) {
        return {};
    }

    FieldValue value(objects.ObjectAllocator());
    const PathStep step{field};
    auto read = PathRead(objects, objects.OwnerAccess(), PathTarget(object),
                         PropertyPath{{&step, 1}}, value);
    if (!read) {
        return {};
    }

    if (value.kind != ValueKind::ObjectReference && value.kind != ValueKind::WeakObjectReference) {
        return {};
    }

    return value.reference;
}

} // namespace

ViewModelSourcePathWatch::ViewModelSourcePathWatch(ObjectRegistry& objects) noexcept
    : objects_(objects), bindings_(objects) {
}

Result<void> ViewModelSourcePathWatch::Start(const SharedPtr<ViewModelSourcePathWatch>& self,
                                             const Setup& setup) noexcept {
    if (!self || setup.path.IsEmpty() || setup.path.Size() > MaxViewModelSourcePath) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    ViewModelSourcePathWatch& watch = *self;
    watch.self_ = self;
    watch.setup_ = setup;
    watch.setup_.path = {};
    watch.length_ = setup.path.Size();
    for (usize index = 0; index < watch.length_; ++index) {
        watch.path_[index] = setup.path[index];
    }

    watch.chain_[0] = setup.root;
    // 첫 단계는 소스 객체의 필드다 — 소스가 바뀌면 WidgetViewModels가 감시자를 새로 만든다.
    auto first =
        watch.bindings_.SubscribeField(setup.root, watch.path_[0], setup.root, watch.HopSetter(0));
    if (first) {
        watch.hops_[0] = first.Value();
    } else if (!watch.WatchesDefinition()) {
        return Result<void>::Failure(first.Error());
    }

    watch.Evaluate(0);
    // 역방향은 대상 위젯 필드 통지를 지금 끝 객체 쓰기로 옮긴다(대상은 바뀌지 않는다).
    if (!setup.reverse) {
        return Result<void>::Success();
    }

    WidgetFieldBindings::Setter writer;
    if (setup.execution == ViewModelExecution::Delayed) {
        writer = ViewModelDeferredBindings::NotifySetter(setup.reverse, setup.deferred,
                                                         setup.execution, setup.key + 1);
    } else {
        writer = WidgetFieldBindings::Setter::CreateLambda(
            [weak = WeakPtr<ViewModelSourcePathWatch>(self)](ObjectRegistry& objects, ObjectHandle,
                                                             const FieldValue& value) noexcept {
                SharedPtr<ViewModelSourcePathWatch> alive = weak.Lock();
                return alive ? alive->WriteReverse(objects, value) : Result<void>::Success();
            });
    }

    auto reverse =
        watch.bindings_.SubscribeField(setup.target, setup.targetField, setup.target, Move(writer));
    if (!reverse) {
        return Result<void>::Failure(reverse.Error());
    }

    watch.reverse_ = reverse.Value();
    return Result<void>::Success();
}

ObjectHandle ViewModelSourcePathWatch::Leaf() const noexcept {
    return chain_[length_];
}

usize ViewModelSourcePathWatch::SubscriptionCount() const noexcept {
    return bindings_.BindingCount();
}

ObjectHandle ViewModelSourcePathWatch::Walk(ObjectRegistry& objects, ObjectHandle root,
                                            Span<const Guid> path) noexcept {
    ObjectHandle current = root;
    for (const Guid& field : path) {
        current = ReadViewModelPathStep(objects, current, field);
        if (current.IsNull()) {
            return {};
        }
    }

    return current;
}

void ViewModelSourcePathWatch::Evaluate(usize hop) noexcept {
    // 옛 객체의 더 깊은 구독과 끝 구독을 푼다(옛 끝 필드 통지는 더는 결합을 부르지 않는다).
    for (usize index = hop + 1; index < length_; ++index) {
        bindings_.Unbind(hops_[index]);
        hops_[index] = {};
    }

    bindings_.Unbind(leaf_);
    leaf_ = {};
    for (usize index = hop; index < length_; ++index) {
        const ObjectHandle next = ReadViewModelPathStep(objects_, chain_[index], path_[index]);
        chain_[index + 1] = next;
        if (next.IsNull() || index + 1 == length_) {
            continue;
        }

        auto subscribed =
            bindings_.SubscribeField(next, path_[index + 1], next, HopSetter(index + 1));
        if (subscribed) {
            hops_[index + 1] = subscribed.Value();
            continue;
        }

        if (WatchesDefinition()) {
            continue;
        }

        Log::Warning(LogViewModelPaths,
                     "The view model binding {Binding} could not follow its source path at step "
                     "{Step} ({Error})",
                     setup_.binding, index + 1, ErrorCodeName(subscribed.Error()));
    }

    const ObjectHandle leaf = Leaf();
    if (leaf.IsNull() || !setup_.forward || setup_.execution == ViewModelExecution::Tick) {
        return;
    }

    auto setter = ViewModelDeferredBindings::NotifySetter(setup_.forward, setup_.deferred,
                                                          setup_.execution, setup_.key);
    auto subscribed =
        setup_.valueless
            ? bindings_.SubscribeChange(leaf, setup_.sourceField, setup_.target, Move(setter))
            : bindings_.SubscribeField(leaf, setup_.sourceField, setup_.target, Move(setter));
    if (!subscribed) {
        Log::Warning(LogViewModelPaths,
                     "The view model binding {Binding} could not subscribe to its source field "
                     "({Error})",
                     setup_.binding, ErrorCodeName(subscribed.Error()));
        return;
    }

    leaf_ = subscribed.Value();
}

void ViewModelSourcePathWatch::OnHopChanged(usize hop) noexcept {
    Evaluate(hop);
    if (WatchesDefinition()) {
        // 정의 소스를 다시 정한다(WidgetViewModels를 다시 빌린다 — 컬렉션 알림과 같은 꼴).
        auto models =
            objects_.ResolveForWrite<WidgetViewModels>(objects_.OwnerAccess(), setup_.owner);
        if (!models) {
            Log::Warning(LogViewModelPaths,
                         "A view model path change could not be applied ({Error})",
                         ErrorCodeName(models.Error()));
            return;
        }

        models.Value().Get().Value()->OnDefinitionPathChanged(objects_, setup_.definition);
        return;
    }

    const ObjectHandle leaf = Leaf();
    if (leaf.IsNull()) {
        WarnEmpty();
        return;
    }

    // 소스가 바뀌면 그 결합을 실행한다(UE EvaluateSource → SetSourceInternal). → 소스 결합은
    // 대상 쪽 통지만 따른다.
    if (!setup_.forward) {
        return;
    }

    if (setup_.execution == ViewModelExecution::Delayed) {
        if (setup_.deferred) {
            setup_.deferred->Queue(setup_.key);
        }

        return;
    }

    if (setup_.execution != ViewModelExecution::Immediate) {
        return;
    }

    FieldValue value(objects_.ObjectAllocator());
    Result<void> read = Result<void>::Success();
    if (!setup_.valueless) {
        const PathStep step{setup_.sourceField};
        read = PathRead(objects_, objects_.OwnerAccess(), PathTarget(leaf),
                        PropertyPath{{&step, 1}}, value);
    }

    Result<void> applied = read ? setup_.forward->Run(objects_, setup_.target, value)
                                : Result<void>::Failure(read.Error());
    if (!applied) {
        Log::Warning(LogViewModelPaths,
                     "The view model binding {Binding} could not be executed ({Error})",
                     setup_.binding, ErrorCodeName(applied.Error()));
    }
}

Result<void> ViewModelSourcePathWatch::WriteReverse(ObjectRegistry& objects,
                                                    const FieldValue& value) noexcept {
    if (!setup_.reverse) {
        return Result<void>::Success();
    }

    // 끝이 비면 쓸 곳이 없다 — 조용히 버리지 않고 결합마다 한 번 알린다(53.5.4절 11항).
    const ObjectHandle leaf = Leaf();
    if (leaf.IsNull()) {
        WarnEmpty();
        return Result<void>::Success();
    }

    return setup_.reverse->Run(objects, leaf, value);
}

void ViewModelSourcePathWatch::WarnEmpty() noexcept {
    // 표시는 결합마다 하나다(WidgetViewModels·다른 감시자와 함께 — 53.5.4절 11항). 감시자를 다시
    // 지어도 이어진다.
    if (setup_.optional || !setup_.deferred || !setup_.deferred->FirstEmpty(setup_.key / 2)) {
        return;
    }

    Log::Warning(LogViewModelPaths,
                 "The view model binding {Binding} was not executed because its source path ends "
                 "at an empty reference",
                 setup_.binding);
}

bool ViewModelSourcePathWatch::WatchesDefinition() const noexcept {
    return setup_.definition != IndexNone;
}

WidgetFieldBindings::Setter ViewModelSourcePathWatch::HopSetter(usize hop) const noexcept {
    return WidgetFieldBindings::Setter::CreateLambda(
        [weak = self_, hop](ObjectRegistry&, ObjectHandle, const FieldValue&) noexcept {
            if (SharedPtr<ViewModelSourcePathWatch> alive = weak.Lock()) {
                alive->OnHopChanged(hop);
            }

            return Result<void>::Success();
        });
}

} // namespace rocks::ui

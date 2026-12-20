#include <Core/ScopeExit.h>
#include <UiWidget/Binding/WidgetModelConnections.h>

namespace rocks::ui {

WidgetModelConnections::WidgetModelConnections(Allocator& allocator,
                                               ObjectRegistry& objects) noexcept
    : allocator_(allocator), bindings_(objects), pending_(allocator) {
}

Result<void> WidgetModelConnections::Add(ObjectHandle source, Guid field, ObjectHandle target,
                                         WidgetFieldBindings::Setter setter) noexcept {
    return pending_.TryPushBack({source, field, target, Move(setter)});
}

Result<void> WidgetModelConnections::AddChange(ObjectHandle source, Guid field, ObjectHandle target,
                                               WidgetFieldBindings::Setter setter) noexcept {
    return pending_.TryPushBack({source, field, target, Move(setter), true});
}

Result<void> WidgetModelConnections::AddToSource(ObjectHandle target, Guid targetField,
                                                 ObjectHandle source,
                                                 WidgetFieldBindings::Setter writer) noexcept {
    return pending_.TryPushBack({target, targetField, source, Move(writer)});
}

WidgetFieldBindings::Setter WidgetModelConnections::FieldWriter(Guid field) noexcept {
    return WidgetFieldBindings::Setter::CreateLambda(
        [field](ObjectRegistry& objects, ObjectHandle handle, const FieldValue& value) noexcept {
            const PathStep step{field};
            return PathWrite(objects, objects.OwnerAccess(), handle, PropertyPath{{&step, 1}},
                             value);
        });
}

void WidgetModelConnections::AllowReentrantSetters() noexcept {
    bindings_.AllowReentrantSetters();
}

usize WidgetModelConnections::BindingCount() const noexcept {
    return bindings_.BindingCount();
}

Result<void> WidgetModelConnections::Activate() noexcept {
    // 모두 걸거나 하나도 걸지 않는다(반쯤 연결된 화면을 남기지 않는다).
    Array<FieldNotifyHandle> added(allocator_);
    Result<void> activated = added.TryEnsureCapacity(pending_.Size());
    for (usize i = 0; activated && i < pending_.Size(); ++i) {
        Pending& entry = pending_[i];
        auto subscribed = entry.change ? bindings_.SubscribeChange(entry.source, entry.field,
                                                                   entry.target, Move(entry.setter))
                                       : bindings_.SubscribeField(entry.source, entry.field,
                                                                  entry.target, Move(entry.setter));
        if (!subscribed) {
            activated = Result<void>::Failure(subscribed.Error());
            break;
        }

        // 용량은 위에서 확보했다.
        activated = added.TryPushBack(subscribed.Value());
        if (!activated) {
            bindings_.Unbind(subscribed.Value());
        }
    }

    if (!activated) {
        for (const FieldNotifyHandle& handle : added) {
            bindings_.Unbind(handle);
        }
    }

    pending_.Clear();
    return activated;
}

namespace {

// 양방향 짝이다. 한쪽 적용이 다른 쪽 통지를 부르면 되돌아오지 않게 막는다.
struct BindingPair {
    WidgetFieldBindings::Setter forward;
    WidgetFieldBindings::Setter reverse;
    bool updating = false;

    Result<void> Apply(bool toSource, ObjectRegistry& objects, ObjectHandle target,
                       const FieldValue& value) noexcept {
        if (updating) {
            return Result<void>::Success();
        }

        updating = true;
        ROCKS_ON_SCOPE_EXIT {
            updating = false;
        };
        return (toSource ? reverse : forward).Execute(objects, target, value);
    }
};

} // namespace

Result<void> WidgetModelConnections::AddTwoWay(ObjectHandle model, Guid field, ObjectHandle target,
                                               Guid targetField,
                                               WidgetFieldBindings::Setter forward,
                                               WidgetFieldBindings::Setter reverse) noexcept {
    auto pair = SharedPtr<BindingPair>::TryMake(allocator_);
    if (!pair) {
        return Result<void>::Failure(pair.Error());
    }

    pair.Value()->forward = Move(forward);
    pair.Value()->reverse = reverse.IsBound() ? Move(reverse) : FieldWriter(field);
    auto connect = [&](bool toSource) noexcept {
        return WidgetFieldBindings::Setter::CreateLambda(
            [edge = pair.Value(), toSource](ObjectRegistry& objects, ObjectHandle handle,
                                            const FieldValue& value) noexcept {
                return edge->Apply(toSource, objects, handle, value);
            });
    };
    auto reserved = pending_.TryEnsureCapacity(pending_.Size() + 2);
    if (!reserved) {
        return reserved;
    }

    auto first = pending_.TryPushBack({model, field, target, connect(false)});
    if (first) {
        first = pending_.TryPushBack({target, targetField, model, connect(true)});
    }

    return first;
}

} // namespace rocks::ui

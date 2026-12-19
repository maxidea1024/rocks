#include <Core/Diagnostics/Log.h>
#include <Core/ScopeExit.h>
#include <UiWidget/Binding/WidgetFieldBindings.h>

namespace rocks::ui {

namespace {

constexpr LogCategory LogWidgetBinding{"UiWidget.Binding"};

} // namespace

// 구독 하나다. 구독 delegate가 이 연결을 강하게 잡는다(전달 중 구독이 지워져도 그 호출 동안
// 살아 있다 — CN-D7). 묶음 포인터는 생존 마커를 본 뒤에만 쓴다.
struct WidgetFieldBindings::Connection {
    Connection(ObjectHandle sourceHandle, ObjectHandle targetHandle, Setter callback) noexcept
        : source(sourceHandle), target(targetHandle), setter(Move(callback)) {
    }

    Result<void> Apply(ObjectRegistry& objects) noexcept {
        // 적용이 다시 같은 통지를 부르는 순환(대상 setter가 소스를 바꿈)을 막는다.
        if (applying && !reentrant) {
            return Result<void>::Failure(ErrorCode::CycleDetected);
        }

        applying = true;
        ROCKS_ON_SCOPE_EXIT {
            applying = false;
        };
        FieldValue value(objects.ObjectAllocator());
        if (readValue) {
            auto read = PathRead(objects, objects.OwnerAccess(), source, path.View(), value);
            if (!read) {
                return read;
            }
        }

        if (!setter.IsBound()) {
            return Result<void>::Failure(ErrorCode::Destroyed);
        }

        return setter.Execute(objects, target, value);
    }

    ObjectHandle source;
    ObjectHandle target;
    Setter setter;
    PropertyPathBuffer path;
    FieldNotifyHandle handle;
    bool applying = false;
    // 재진입을 setter가 막는다(AllowReentrantSetters).
    bool reentrant = false;
    // 거짓이면 값을 읽지 않고 빈 값으로 setter를 부른다(SubscribeChange).
    bool readValue = true;
};

WidgetFieldBindings::WidgetFieldBindings(ObjectRegistry& objects) noexcept
    : objects_(objects), connections_(objects.ObjectAllocator()) {
}

WidgetFieldBindings::~WidgetFieldBindings() noexcept {
    // 전달 중인 delegate가 이 묶음에 더 닿지 않게 생존 마커를 먼저 놓는다.
    life_.Reset();
    // 구독 delegate가 이 묶음을 가리킨다 — 남기지 않는다(객체가 이미 파괴됐으면 false — 할 일
    // 없음).
    for (const SharedPtr<Connection>& connection : connections_) {
        objects_.Unsubscribe(objects_.OwnerAccess(), connection->handle);
    }
}

Result<FieldNotifyHandle> WidgetFieldBindings::Bind(ObjectHandle source, StringView path,
                                                    ObjectHandle target, Setter setter) noexcept {
    if (!setter.IsBound()) {
        return Result<FieldNotifyHandle>::Failure(ErrorCode::InvalidArgument);
    }

    PropertyPathBuffer resolved;
    auto parsed = ParsePropertyPath(objects_, objects_.OwnerAccess(), source, path, resolved);
    if (!parsed) {
        return Result<FieldNotifyHandle>::Failure(parsed.Error());
    }

    return Connect(source, resolved, target, Move(setter), true);
}

Result<FieldNotifyHandle> WidgetFieldBindings::SubscribeField(ObjectHandle source, Guid field,
                                                              ObjectHandle target,
                                                              Setter setter) noexcept {
    if (!setter.IsBound() || field == Guid{}) {
        return Result<FieldNotifyHandle>::Failure(ErrorCode::InvalidArgument);
    }

    PropertyPathBuffer resolved;
    resolved.steps[0] = {field};
    resolved.count = 1;
    return Connect(source, resolved, target, Move(setter), false);
}

Result<FieldNotifyHandle> WidgetFieldBindings::SubscribeChange(ObjectHandle source, Guid field,
                                                               ObjectHandle target,
                                                               Setter setter) noexcept {
    if (!setter.IsBound() || field == Guid{}) {
        return Result<FieldNotifyHandle>::Failure(ErrorCode::InvalidArgument);
    }

    PropertyPathBuffer resolved;
    resolved.steps[0] = {field};
    resolved.count = 1;
    return Connect(source, resolved, target, Move(setter), false, false);
}

Result<FieldNotifyHandle> WidgetFieldBindings::Connect(ObjectHandle source,
                                                       const PropertyPathBuffer& path,
                                                       ObjectHandle target, Setter setter,
                                                       bool initial, bool readValue) noexcept {
    PruneDead();
    if (!life_) {
        auto life = SharedPtr<uint8>::TryMake(objects_.ObjectAllocator(), uint8{0});
        if (!life) {
            return Result<FieldNotifyHandle>::Failure(life.Error());
        }

        life_ = life.Value();
    }

    auto reserved = connections_.TryEnsureCapacity(connections_.Size() + 1);
    if (!reserved) {
        return Result<FieldNotifyHandle>::Failure(reserved.Error());
    }

    auto made =
        SharedPtr<Connection>::TryMake(objects_.ObjectAllocator(), source, target, Move(setter));
    if (!made) {
        return Result<FieldNotifyHandle>::Failure(made.Error());
    }

    Connection& entry = *made.Value();
    entry.path = path;
    entry.reentrant = reentrantSetters_;
    entry.readValue = readValue;
    // 구독을 먼저 건다(Notify가 아닌 소스는 첫 값 전에 거부 — InvalidArgument), 첫 값은 그 뒤다.
    auto subscribed = objects_.TrySubscribe(
        objects_.OwnerAccess(), source, NotifyTarget{path.steps[0].fieldId},
        FieldChangeDelegate::CreateLambda([this, registry = &objects_, life = WeakPtr<uint8>(life_),
                                           connection = made.Value()](ObjectHandle, Guid) noexcept {
            auto result = connection->Apply(*registry);
            // setter가 이 묶음을 부쉈으면 묶음에 닿지 않는다.
            if (!result && life.Lock()) {
                HandleFailure(*connection, result.Error());
            }
        }));
    if (!subscribed) {
        return subscribed;
    }

    entry.handle = subscribed.Value();
    if (initial) {
        auto applied = entry.Apply(objects_);
        if (!applied) {
            objects_.Unsubscribe(objects_.OwnerAccess(), entry.handle);
            return Result<FieldNotifyHandle>::Failure(applied.Error());
        }
    }

    // 용량은 위에서 확보했다.
    auto stored = connections_.TryPushBack(made.Value());
    if (!stored) {
        objects_.Unsubscribe(objects_.OwnerAccess(), entry.handle);
        return Result<FieldNotifyHandle>::Failure(stored.Error());
    }

    return subscribed;
}

void WidgetFieldBindings::HandleFailure(Connection& connection, ErrorCode error) noexcept {
    if (error == ErrorCode::Destroyed || error == ErrorCode::StaleHandle) {
        // 대상(또는 setter 주인)이 사라졌다 — 더 부르지 않는다.
        Unbind(connection.handle);
        return;
    }

    Log::Warning(LogWidgetBinding,
                 "A widget binding from object slot {Source} to slot {Target} could not apply a "
                 "field change: {Error}",
                 connection.source.slot, connection.target.slot, ErrorCodeName(error));
}

bool WidgetFieldBindings::IsAlive(ObjectHandle object) const noexcept {
    auto state = objects_.InspectLifecycle(objects_.OwnerAccess(), object);
    return state && state.Value() == ObjectLifecycle::Alive;
}

void WidgetFieldBindings::PruneDead() noexcept {
    for (usize i = connections_.Size(); i > 0; --i) {
        if (IsAlive(connections_[i - 1]->source)) {
            continue;
        }

        // 구독은 이미 사라졌다(CN-D11) — 연결만 놓는다(없는 구독 해제는 false로 끝난다).
        objects_.Unsubscribe(objects_.OwnerAccess(), connections_[i - 1]->handle);
        auto removed = connections_.TryRemoveAt(i - 1);
        if (!removed) {
            Log::Warning(LogWidgetBinding, "A dead widget binding could not be released: {Error}",
                         ErrorCodeName(removed.Error()));
        }
    }
}

Result<void> WidgetFieldBindings::ApplyOnce(ObjectHandle source, StringView path,
                                            ObjectHandle target, Setter setter) noexcept {
    if (!setter.IsBound()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    Connection entry(source, target, Move(setter));
    auto parsed = ParsePropertyPath(objects_, objects_.OwnerAccess(), source, path, entry.path);
    if (!parsed) {
        return parsed;
    }

    return entry.Apply(objects_);
}

void WidgetFieldBindings::Unbind(const FieldNotifyHandle& handle) noexcept {
    for (usize i = 0; i < connections_.Size(); ++i) {
        const FieldNotifyHandle& held = connections_[i]->handle;
        if (held.object == handle.object && held.delegate == handle.delegate &&
            held.serial == handle.serial && held.target == handle.target) {
            // 통지 안에서 불릴 수 있다 — 구독은 바로 빠지고(CN-D7) 연결은 delegate 사본이 쥔다.
            objects_.Unsubscribe(objects_.OwnerAccess(), held);
            auto removed = connections_.TryRemoveAt(i);
            if (!removed) {
                Log::Warning(LogWidgetBinding, "A widget binding could not be released: {Error}",
                             ErrorCodeName(removed.Error()));
            }

            return;
        }
    }
}

void WidgetFieldBindings::AllowReentrantSetters() noexcept {
    reentrantSetters_ = true;
}

usize WidgetFieldBindings::BindingCount() const noexcept {
    usize alive = 0;
    for (const SharedPtr<Connection>& connection : connections_) {
        alive += IsAlive(connection->source) ? 1 : 0;
    }

    return alive;
}

ObjectRegistry& WidgetFieldBindings::Registry() const noexcept {
    return objects_;
}

} // namespace rocks::ui

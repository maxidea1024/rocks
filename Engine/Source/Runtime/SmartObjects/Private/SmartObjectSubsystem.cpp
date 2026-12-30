#include "SmartObjectCollectionId.h"
#include "SmartObjectCommands.h"
#include "SmartObjectDrawSource.h"
#include "SmartObjectWorldState.h"
#include "SmartObjectsLog.h"
#include "SmartObjectsSettingsRegistration.h"

#include <Core/Move.h>
#include <SmartObjects/SmartObjectComponent.generated.h>
#include <SmartObjects/SmartObjectComponent.h>
#include <SmartObjects/SmartObjectSubsystem.h>
#include <World/World.h>

ROCKS_DEFINE_NATIVE_TYPE_KEY(rocks::SmartObjectSubsystem)

// Smart Object의 수명이다: World의 시작과 끝, 등록, 만들기, 없애기, 옮기기(Docs/Design/SmartObject
// 4.2·4.3·4.9절). 모음은 SmartObjectSubsystemCollection.cpp에 있다.
namespace rocks {

namespace {

// 순서를 정해 도는 컴포넌트나 객체 하나다.
template <class T>
struct SmartObjectOrdered {
    uint64 order = 0;
    T value;
};

template <class T>
bool EarlierSmartObject(const SmartObjectOrdered<T>& left,
                        const SmartObjectOrdered<T>& right) noexcept {
    return left.order < right.order;
}

} // namespace

SmartObjectSubsystem::SmartObjectSubsystem(Allocator& allocator) noexcept : allocator_(allocator) {
}

SmartObjectSubsystem::~SmartObjectSubsystem() noexcept = default;

WorldSubsystemType SmartObjectSubsystem::Type() noexcept {
    WorldSubsystemType type;
    type.key = SubsystemKeyOf<SmartObjectSubsystem>();
    type.name = "SmartObjects";
    type.create = [](Allocator& allocator) noexcept -> Result<UniquePtr<WorldSubsystem>> {
        auto created = UniquePtr<SmartObjectSubsystem>::TryMake(allocator, allocator);
        if (!created) {
            return Result<UniquePtr<WorldSubsystem>>::Failure(created.Error());
        }

        return Result<UniquePtr<WorldSubsystem>>::Success(
            UniquePtr<WorldSubsystem>(Move(created.Value())));
    };
    return type;
}

// --- World의 시작과 끝(4.2절) ---

Result<void> SmartObjectSubsystem::Initialize(World& world) noexcept {
    auto state = UniquePtr<SmartObjectWorldState>::TryMake(allocator_, allocator_);
    if (!state) {
        return Result<void>::Failure(state.Error());
    }

    if (auto indexed = state.Value()->index.Initialize(); !indexed) {
        return indexed;
    }

    const tags::TagDictionary* const dictionary = world.Tags();
    state.Value()->dictionary = dictionary != nullptr ? dictionary : &state.Value()->noTags;
    state_ = Move(state.Value());
    world_ = &world;
    return Result<void>::Success();
}

void SmartObjectSubsystem::PostInitialize(World& world) noexcept {
    auto attached = detail::SmartObjectDrawSource::Attach(
        world, {}, &SmartObjectSubsystem::DrawBounds, allocator_);
    if (!attached) {
        Log::Warning(LogSmartObjects, "Smart objects will not be drawn: {Error}",
                     ErrorCodeName(attached.Error()));
        return;
    }

    drawSource_ = Move(attached.Value());
}

void SmartObjectSubsystem::PreDeinitialize(World&) noexcept {
    drawSource_.Reset();
    // 편집 World를 돌리는 채로 닫는다. 컴포넌트는 이미 풀렸고 컴포넌트 없는 객체만 남았다.
    if (IsRunning()) {
        Stop(false);
    }
}

void SmartObjectSubsystem::Deinitialize(World&) noexcept {
    state_.Reset();
    world_ = nullptr;
}

void SmartObjectSubsystem::OnWorldBeginPlay(World&) noexcept {
    if (!AreSmartObjectsEnabled()) {
        state_->phase = SmartObjectPhase::Disabled;
        return;
    }

    Start();
}

void SmartObjectSubsystem::Start() noexcept {
    state_->phase = SmartObjectPhase::Running;
    state_->commandTarget.objects = this;
    detail::BindSmartObjectCommands(*world_, state_->commandTarget);
    AddPendingCollections();
    RegisterPending();
}

void SmartObjectSubsystem::RegisterPending() noexcept {
    Array<SmartObjectOrdered<ObjectHandle>> waiting(allocator_);
    if (auto reserved = waiting.TryReserve(state_->pending.Count()); !reserved) {
        Log::Error(LogSmartObjects, "{Count} smart object components are not registered: {Error}",
                   state_->pending.Count(), ErrorCodeName(reserved.Error()));
        state_->pending.Clear();
        return;
    }

    for (const auto [component, order] : state_->pending) {
        (void)waiting.TryPushBack({order, component});
    }

    waiting.Sort(EarlierSmartObject<ObjectHandle>);
    for (const SmartObjectOrdered<ObjectHandle>& item : waiting) {
        // 앞 컴포넌트의 event를 받은 쪽이 편집 World를 멈췄다. 남은 것은 다음 시작이 한다.
        if (!IsRunning()) {
            return;
        }

        // 그 쪽이 등록을 풀었으면 없다.
        if (!state_->pending.Erase(item.value)) {
            continue;
        }

        (void)world_->With<SmartObjectComponent>(
            item.value, [&](SmartObjectComponent& component) noexcept {
                if (auto registered = RegisterNow(component); !registered) {
                    Log::Error(LogSmartObjects,
                               "The smart object of actor {Owner} is not registered: {Error}",
                               world_->GetEntityId(component.GetOwner()),
                               ErrorCodeName(registered.Error()));
                }
            });
    }
}

void SmartObjectSubsystem::OnWorldEndPlay(World& world) noexcept {
    // 게임이 끝날 때는 Actor가 먼저 없어지므로 컴포넌트 없는 객체만 남는다. 시작에 실패했을 때는
    // 컴포넌트가 그대로 있고 World가 다시 시작할 수 있어 등록을 다시 모은다.
    const bool canStartAgain = world.State() != WorldState::EndingPlay;
    if (state_->phase == SmartObjectPhase::Disabled) {
        state_->phase = canStartAgain ? SmartObjectPhase::BeforeStart : SmartObjectPhase::Ending;
        return;
    }

    Stop(canStartAgain);
}

void SmartObjectSubsystem::Stop(bool canStartAgain) noexcept {
    detail::UnbindSmartObjectCommands(state_->commandTarget);
    state_->phase = SmartObjectPhase::Ending;
    state_->collectsWhileEnding = canStartAgain;
    const auto keep = [this](ObjectHandle component, uint64 order) noexcept {
        if (auto kept = state_->pending.Insert(component, order); !kept) {
            Log::Error(LogSmartObjects,
                       "A smart object component is lost when the world restarts: {Error}",
                       ErrorCodeName(kept.Error()));
        }
    };
    if (canStartAgain) {
        for (const auto [component, order] : state_->released) {
            keep(component, order);
        }
    }

    state_->released.Clear();
    Array<SmartObjectOrdered<SmartObjectHandle>> remaining(allocator_);
    for (usize index = 0; index < state_->objects.SlotCount(); ++index) {
        const SmartObjectRuntime* const object = state_->objects.FindAt(index);
        if (object == nullptr) {
            continue;
        }

        // 없어지던 객체의 컴포넌트는 등록을 푸는 중이다.
        if (canStartAgain && !object->destroying && !object->component.IsNull()) {
            keep(object->component, object->serial);
        }

        // 할당에 실패하면 아래 두 번째 loop가 남은 것을 없앤다.
        (void)remaining.TryPushBack(
            {object->serial, ToSmartObjectHandle(state_->objects.HandleAt(index))});
    }

    remaining.Sort(EarlierSmartObject<SmartObjectHandle>);
    for (usize index = remaining.Size(); index > 0; --index) {
        DestroyNow(remaining[index - 1].value);
    }

    for (usize index = state_->objects.SlotCount(); index > 0; --index) {
        DestroyNow(ToSmartObjectHandle(state_->objects.HandleAt(index - 1)));
    }

    state_->moved.Clear();
    state_->collectsWhileEnding = false;
    if (canStartAgain) {
        state_->phase = SmartObjectPhase::BeforeStart;
    }
}

void SmartObjectSubsystem::OnTick(World&, const TickContext&) noexcept {
    if (state_->phase == SmartObjectPhase::Running) {
        FlushMoves();
        state_->index.Maintain();
    }
}

// --- 등록(4.3절) ---

Result<void> SmartObjectSubsystem::Register(SmartObjectComponent& component) noexcept {
    if (auto writable = CheckWritable("Register"); !writable) {
        return writable;
    }

    // World에 있지 않은 컴포넌트는 객체를 없애 줄 때가 오지 않는다.
    if (!component.active_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (state_->phase != SmartObjectPhase::BeforeStart && !state_->collectsWhileEnding) {
        // World가 끝나는 동안이면 모아 둔 것을 지우지 않는다.
        if (auto running = CheckRunning("Register"); !running) {
            return running;
        }

        // 시작하면서 앞 컴포넌트의 event를 받은 쪽이 먼저 등록할 수 있다.
        (void)state_->pending.Erase(component.Handle());
        return RegisterNow(component);
    }

    auto added = state_->pending.Insert(component.Handle(), state_->nextSerial);
    if (!added) {
        return Result<void>::Failure(added.Error());
    }

    if (added.Value() == InsertOutcome::AlreadyPresent) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    ++state_->nextSerial;
    return Result<void>::Success();
}

Result<void> SmartObjectSubsystem::RegisterNow(SmartObjectComponent& component) noexcept {
    if (FindAny(component.SmartObject()) != nullptr) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    // 등록한 동안 undo로 바뀐 에셋이다. 로드가 끝나면 컴포넌트가 다시 등록한다. 에셋을 비웠으면
    // 등록할 것이 없다.
    if (component.definitionEdited_) {
        component.ReloadDefinition();
        if (component.IsLoadPending() || !component.Definition()) {
            return Result<void>::Success();
        }
    }

    component.UseNextDefinition();

    Guid id;
    ObjectHandle collection;
    if (component.CanBePartOfCollection()) {
        const auto made = SmartObjectCollectionId(*world_, component.Handle());
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        id = made.Value();
        const auto bound = BindToCollection(id, component, collection);
        if (!bound || bound.Value()) {
            return bound ? Result<void>::Success() : Result<void>::Failure(bound.Error());
        }

        if (auto reserved = state_->byCollectionId.Reserve(state_->byCollectionId.Count() + 1);
            !reserved) {
            return reserved;
        }
    }

    auto created =
        Insert(component.Definition(), component.SmartObjectTransform(), {}, component.Handle());
    if (!created) {
        return Result<void>::Failure(created.Error());
    }

    const SmartObjectHandle object = created.Value();
    component.object_ = object;
    if (id != Guid{}) {
        LinkCollectionId(object, id, collection);
    }

    ActivateConditions(object);
    SmartObjectEvent event;
    event.object = object;
    event.reason = SmartObjectChangeReason::ComponentBound;
    Send(event);
    return Result<void>::Success();
}

Result<void> SmartObjectSubsystem::Unregister(SmartObjectComponent& component) noexcept {
    if (!state_) {
        return Result<void>::Success();
    }

    if (auto writable = CheckWritable("Unregister"); !writable) {
        return writable;
    }

    (void)state_->pending.Erase(component.Handle());
    (void)state_->released.Erase(component.Handle());
    const SmartObjectHandle object = component.SmartObject();
    // 레벨만 내려가고 게임은 계속될 때 모음의 객체는 남는다.
    if (IsInCollection(object) && state_->phase == SmartObjectPhase::Running &&
        world_->State() != WorldState::EndingPlay) {
        Detach(object);
    } else if (object.IsSet()) {
        DestroyNow(object);
    }

    return Result<void>::Success();
}

Result<SmartObjectHandle>
SmartObjectSubsystem::Create(SharedPtr<const SmartObjectTemplate> definition,
                             const Transform& transform, InstancedStruct<> ownerData) noexcept {
    return Insert(Move(definition), transform, Move(ownerData), ObjectHandle{});
}

Result<SmartObjectHandle>
SmartObjectSubsystem::Insert(SharedPtr<const SmartObjectTemplate> definition,
                             const Transform& transform, InstancedStruct<> ownerData,
                             ObjectHandle component) noexcept {
    using Output = Result<SmartObjectHandle>;
    if (auto running = CheckRunning("Create"); !running) {
        return Output::Failure(running.Error());
    }

    // 태그 번호는 사전마다 다르다.
    if (!definition || &definition->ActivityTags().Dictionary() != state_->dictionary ||
        !transform.IsValid()) {
        return Output::Failure(ErrorCode::InvalidArgument);
    }

    SmartObjectRuntime object(*state_->dictionary, allocator_);
    object.serial = state_->nextSerial;
    object.transform = transform;
    object.component = component;
    object.ownerData = Move(ownerData);
    if (definition->Preconditions()) {
        if (auto made = object.conditions.Initialize(definition->Preconditions()); !made) {
            return Output::Failure(made.Error());
        }
    }

    const Span<const SmartObjectTemplate::Slot> slots = definition->Slots();
    if (auto reserved = object.slots.TryReserve(slots.Size()); !reserved) {
        return Output::Failure(reserved.Error());
    }

    for (const SmartObjectTemplate::Slot& source : slots) {
        SmartObjectSlotRuntime slot(*state_->dictionary, allocator_);
        slot.enabled = source.enabled;
        slot.announcedEnabled = source.enabled;
        if (source.selectionConditions) {
            if (auto made = slot.conditions.Initialize(source.selectionConditions); !made) {
                return Output::Failure(made.Error());
            }
        }

        for (const tags::TagId tag : source.runtimeTags.Tags()) {
            if (auto added = slot.tags.TryAdd(tag); !added) {
                return Output::Failure(added.Error());
            }
        }

        if (auto added = object.slots.TryPushBack(Move(slot)); !added) {
            return Output::Failure(added.Error());
        }
    }

    const Box<double> bounds = definition->LocalBounds();
    object.definition = Move(definition);
    auto stored = state_->objects.TryAdd(Move(object));
    if (!stored) {
        return Output::Failure(stored.Error());
    }

    auto proxy = state_->index.Add(stored.Value().index, bounds, transform);
    if (!proxy) {
        (void)state_->objects.TryTake(stored.Value());
        return Output::Failure(proxy.Error());
    }

    state_->objects[stored.Value()].proxy = proxy.Value();
    ++state_->nextSerial;
    ++state_->layoutSerial;
    return Output::Success(ToSmartObjectHandle(stored.Value()));
}

// --- 없애기 ---

Result<void> SmartObjectSubsystem::Destroy(SmartObjectHandle object) noexcept {
    if (auto writable = CheckWritable("Destroy"); !writable) {
        return writable;
    }

    if (FindAny(object) == nullptr) {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    DestroyNow(object);
    return Result<void>::Success();
}

void SmartObjectSubsystem::DestroyNow(SmartObjectHandle object) noexcept {
    SmartObjectRuntime* found = FindLive(object);
    if (found == nullptr) {
        return;
    }

    // 여기부터 이 객체를 꺼내는 곳은 이 함수뿐이다. 콜백이 저장소를 옮길 수 있어 다시 찾는다.
    found->destroying = true;
    ++state_->layoutSerial;
    if (found->collectionId != Guid{}) {
        (void)state_->byCollectionId.Erase(found->collectionId);
        found->collectionId = Guid{};
    }

    const usize slotCount = found->slots.Size();
    Unbind(object);
    state_->index.Remove(state_->objects[ToSlotHandle(object)].proxy);
    for (usize index = 0; index < slotCount; ++index) {
        const SmartObjectSlotRuntime& slot = state_->objects[ToSlotHandle(object)].slots[index];
        if (slot.state != SmartObjectSlotState::Free) {
            Interrupt(SlotOf(object, index), slot.user);
        }
    }

    SmartObjectEvent event;
    event.object = object;
    event.reason = SmartObjectChangeReason::ObjectDisabled;
    Send(event);
    // 꺼낸 뒤에 없앤다. 사용자 값의 소멸자가 저장소를 다시 불러도 된다.
    const Result<SmartObjectRuntime> taken = state_->objects.TryTake(ToSlotHandle(object));
    static_cast<void>(taken);
}

void SmartObjectSubsystem::Unbind(SmartObjectHandle object) noexcept {
    SmartObjectRuntime* found = FindAny(object);
    const ObjectHandle component = found->component;
    if (component.IsNull()) {
        DeactivateConditions(object);
        return;
    }

    // 컴포넌트에도 마지막 event를 보내고, 조건이 소유 Actor를 볼 수 있을 때 끝낸 뒤 푼다.
    if (!found->unbinding) {
        found->unbinding = true;
        SmartObjectEvent event;
        event.object = object;
        event.reason = SmartObjectChangeReason::ComponentUnbound;
        Send(event);
        found = FindAny(object);
        // 알림을 받은 쪽이 모음의 객체를 없앴다. 푸는 일도 그쪽이 마쳤다.
        if (found == nullptr || found->component != component) {
            return;
        }
    }

    DeactivateConditions(object);
    SmartObjectRuntime& unbound = state_->objects[ToSlotHandle(object)];
    // 뒤의 알림이 읽을 마지막 위치다.
    RefreshTransform(unbound);
    // 모음에 남는 객체는 다음 FlushMoves가 색인을 옮긴다.
    unbound.moved = unbound.moved && !unbound.destroying;
    unbound.unbinding = false;
    unbound.component = ObjectHandle{};
    (void)world_->With<SmartObjectComponent>(component, [&](SmartObjectComponent& bound) noexcept {
        if (bound.object_ == object) {
            bound.object_ = SmartObjectHandle{};
        }
    });
}

// --- 옮기기 ---

Result<void> SmartObjectSubsystem::SetTransform(SmartObjectHandle object,
                                                const Transform& transform) noexcept {
    if (auto writable = CheckWritable("SetTransform"); !writable) {
        return writable;
    }

    SmartObjectRuntime* const found = FindLive(object);
    if (found == nullptr) {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    if (!transform.IsValid()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto moved = state_->index.Move(found->proxy, found->definition->LocalBounds(), transform);
        !moved) {
        return moved;
    }

    found->transform = transform;
    ++state_->layoutSerial;
    // 앞서 밀린 컴포넌트의 이동은 이 값이 덮는다.
    found->moved = false;
    found->moveFailed = false;
    return Result<void>::Success();
}

void SmartObjectSubsystem::MarkMoved(const SmartObjectComponent& component) noexcept {
    // 없애는 중에도 표시한다. 남은 알림이 마지막 위치를 읽는다.
    SmartObjectRuntime* const found = FindAny(component.SmartObject());
    if (found == nullptr || found->moved) {
        return;
    }

    found->moved = true;
    if (!state_->moved.TryPushBack(component.SmartObject())) {
        state_->movedIncomplete = true;
    }
}

void SmartObjectSubsystem::RefreshTransform(SmartObjectRuntime& object) const noexcept {
    if (!object.moved) {
        return;
    }

    (void)world_->With<SmartObjectComponent>(
        object.component, [&](const SmartObjectComponent& component) noexcept {
            const Transform transform = component.SmartObjectTransform();
            if (transform.IsValid()) {
                object.transform = transform;
            }
        });
}

void SmartObjectSubsystem::FlushMoves() noexcept {
    if (state_->movedIncomplete) {
        // 목록에 빠진 것이 있다. 모두 본다.
        state_->movedIncomplete = false;
        state_->moved.Clear();
        for (usize index = 0; index < state_->objects.SlotCount(); ++index) {
            if (!FlushMove(state_->objects.FindAt(index))) {
                state_->movedIncomplete = true;
            }
        }

        return;
    }

    // 옮기지 못한 것만 앞으로 모아 남긴다. 다음에 다시 한다.
    usize kept = 0;
    for (usize index = 0; index < state_->moved.Size(); ++index) {
        const SmartObjectHandle handle = state_->moved[index];
        if (!FlushMove(FindAny(handle))) {
            state_->moved[kept++] = handle;
        }
    }

    // 줄기만 하므로 할당하지 않는다.
    (void)state_->moved.TryResize(kept);
}

bool SmartObjectSubsystem::FlushMove(SmartObjectRuntime* object) noexcept {
    if (object == nullptr || object->destroying || !object->moved) {
        return true;
    }

    RefreshTransform(*object);
    const auto moved =
        state_->index.Move(object->proxy, object->definition->LocalBounds(), object->transform);
    object->moved = !moved;
    // 색인에 옛 상자가 남는 동안 한 번만 알린다.
    if (!moved && !object->moveFailed) {
        Log::Error(LogSmartObjects,
                   "Smart object {Definition} can't be found until its move succeeds: {Error}",
                   object->definition->Name(), ErrorCodeName(moved.Error()));
    }

    object->moveFailed = !moved;
    state_->layoutSerial += moved ? 1 : 0;
    return moved.IsOk();
}

// --- 찾는 도우미 ---

SmartObjectSubsystem::ReadScope::ReadScope(const SmartObjectSubsystem& owner) noexcept
    : owner_(owner) {
    ++owner_.readDepth_;
}

SmartObjectSubsystem::ReadScope::~ReadScope() noexcept {
    --owner_.readDepth_;
}

Result<void> SmartObjectSubsystem::CheckWritable(const char* operation) const noexcept {
    if (!state_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (readDepth_ != 0) {
        Log::Error(LogSmartObjects,
                   "SmartObjectSubsystem {Operation} can't run while a predicate, a condition or a "
                   "read function uses smart object data",
                   StringView(operation));
        return Result<void>::Failure(ErrorCode::Busy);
    }

    return Result<void>::Success();
}

Result<void> SmartObjectSubsystem::CheckRunning(const char* operation) const noexcept {
    if (auto writable = CheckWritable(operation); !writable) {
        return writable;
    }

    // 게임이 끝나는 동안은 Actor를 정리하는 중에도 받지 않는다.
    if (state_->phase == SmartObjectPhase::Ending || world_->State() == WorldState::EndingPlay) {
        return Result<void>::Failure(ErrorCode::ShuttingDown);
    }

    return state_->phase == SmartObjectPhase::Running ? Result<void>::Success()
                                                      : Result<void>::Failure(ErrorCode::NotReady);
}

SmartObjectRuntime* SmartObjectSubsystem::FindAny(SmartObjectHandle object) const noexcept {
    return state_ ? state_->objects.Find(ToSlotHandle(object)) : nullptr;
}

SmartObjectRuntime* SmartObjectSubsystem::FindLive(SmartObjectHandle object) const noexcept {
    SmartObjectRuntime* const found = FindAny(object);
    return found != nullptr && !found->destroying ? found : nullptr;
}

SmartObjectSlotRuntime*
SmartObjectSubsystem::FindAnySlot(SmartObjectSlotHandle slot) const noexcept {
    SmartObjectRuntime* const found = FindAny(slot.object);
    return found != nullptr && slot.slot < found->slots.Size() ? &found->slots[slot.slot] : nullptr;
}

SmartObjectSlotRuntime*
SmartObjectSubsystem::FindLiveSlot(SmartObjectSlotHandle slot) const noexcept {
    return FindLive(slot.object) != nullptr ? FindAnySlot(slot) : nullptr;
}

} // namespace rocks

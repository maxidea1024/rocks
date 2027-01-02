#include <Base/InitializerList.h>
#include <Core/Diagnostics/Log.h>
#include <Gameplay/GameplayTypes.h>
#include <Gameplay/NetStepSubsystem.h>
#include <Object/TypeRegistry.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/Primitives/PrimitiveComponent.generated.h>

ROCKS_DEFINE_NATIVE_TYPE_KEY(rocks::NetStepSubsystem)

namespace rocks {

namespace {

// 파괴 대기가 끝나 World의 장부에서 빠졌는지다.
bool IsGone(World& world, ObjectHandle object, ObjectHandle actor) noexcept {
    return !world.HasActor(actor) || (object != actor && !world.GetComponentState(object));
}

} // namespace

NetStepSubsystem::NetStepSubsystem(Allocator& allocator) noexcept
    : entries_(allocator), index_(allocator), actors_(allocator), events_(allocator) {
}

WorldSubsystemType NetStepSubsystem::Type() noexcept {
    WorldSubsystemType type;
    type.key = SubsystemKeyOf<NetStepSubsystem>();
    type.name = "NetStep";
    type.create = [](Allocator& allocator) noexcept -> Result<UniquePtr<WorldSubsystem>> {
        auto created = UniquePtr<NetStepSubsystem>::TryMake(allocator, allocator);
        if (!created) {
            return Result<UniquePtr<WorldSubsystem>>::Failure(created.Error());
        }

        return Result<UniquePtr<WorldSubsystem>>::Success(
            UniquePtr<WorldSubsystem>(Move(created.Value())));
    };
    return type;
}

Result<void> NetStepSubsystem::Initialize(World& world) noexcept {
    world_ = &world;
    if (auto staged = world.SetEngineStage(EngineStage::StepSimulate, &RunSimulate, this);
        !staged) {
        return staged;
    }

    if (auto staged = world.SetEngineStage(EngineStage::NetStepEnd, &RunCapture, this); !staged) {
        return staged;
    }

    return world.SetEngineStage(EngineStage::StepView, &RunView, this);
}

void NetStepSubsystem::Deinitialize(World& world) noexcept {
    world.ClearEngineStage(EngineStage::StepView);
    world.ClearEngineStage(EngineStage::NetStepEnd);
    world.ClearEngineStage(EngineStage::StepSimulate);
    index_.Clear();
    actors_.Clear();
    entries_.Clear();
    events_.Clear();
    world_ = nullptr;
}

const NetStepSubsystem::Entry* NetStepSubsystem::Find(ObjectHandle object) const noexcept {
    const uint32* at = index_.Find(object);
    return at != nullptr ? &entries_[*at] : nullptr;
}

NetStepSubsystem::Entry* NetStepSubsystem::Find(ObjectHandle object) noexcept {
    const uint32* at = index_.Find(object);
    return at != nullptr ? &entries_[*at] : nullptr;
}

bool NetStepSubsystem::IsRegistered(ObjectHandle object) const noexcept {
    return index_.Contains(object);
}

const TypeId* NetStepSubsystem::FindInputType(ObjectHandle object) const noexcept {
    const Entry* entry = Find(object);
    return entry != nullptr ? &entry->inputType : nullptr;
}

Result<void> NetStepSubsystem::Link(uint32 at) noexcept {
    Entry& entry = entries_[at];
    entry.nextOfActor = NoEntry;
    auto chain = actors_.FindOrAdd(entry.actor, Chain{});
    if (!chain) {
        return Result<void>::Failure(chain.Error());
    }

    if (auto indexed = index_.Insert(entry.object, at); !indexed) {
        return Result<void>::Failure(indexed.Error());
    }

    Chain& linked = *chain.Value().value;
    if (linked.last == NoEntry) {
        linked.first = at;
    } else {
        entries_[linked.last].nextOfActor = at;
    }

    linked.last = at;
    return Result<void>::Success();
}

ObjectHandle NetStepSubsystem::FindMovedRoot(ObjectHandle object) const noexcept {
    const Entry* entry = Find(object);
    return entry != nullptr && entry->movesRoot ? entry->actor : ObjectHandle{};
}

bool NetStepSubsystem::IsRootSimulated(ObjectHandle actor) const noexcept {
    const auto root = world_->With<Actor>(
        actor, [](const Actor& value) noexcept { return value.RootComponent(); });
    const auto simulated = world_->With<PrimitiveComponent>(
        root ? root.Value() : ObjectHandle{},
        [](const PrimitiveComponent& value) noexcept { return value.IsSimulatingPhysics(); });
    return simulated && simulated.Value();
}

Result<void> NetStepSubsystem::Add(ObjectHandle object, NetInputType input, bool movesRoot,
                                   Visit visit) noexcept {
    if (world_ == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (IsRegistered(object)) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    Entry entry;
    entry.object = object;
    entry.visit = visit;
    entry.inputType = input.id;
    entry.order = nextOrder_;
    entry.movesRoot = movesRoot;
    if (world_->HasActor(object)) {
        entry.actor = object;
    } else {
        auto owner = world_->With<Component>(
            object, [](Component& component) noexcept { return component.GetOwner(); });
        if (!owner) {
            return Result<void>::Failure(owner.Error());
        }

        entry.actor = owner.Value();
    }

    if (movesRoot && IsRootSimulated(entry.actor)) {
        Log::Error(LogGameplay,
                   "Actor #{Slot} simulates the physics of its root, so a NetSteppable cannot move "
                   "it. Turn the simulation off before the object is registered",
                   entry.actor.slot);
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    if (input.id != TypeId{}) {
        Allocator& allocator = entries_.GetAllocator();
        for (InstancedStruct<>* value : {&entry.input, &entry.neutral}) {
            auto type = world_->Objects().Types().AcquireValueType(input.id, TypeKind::Struct);
            if (!type) {
                return Result<void>::Failure(type.Error());
            }

            const TypeSchema& schema = type.Value().Struct().Schema();
            if (!HasFlag(schema.flags, TypeFlags::NetInput) ||
                type.Value().StructOps().copy == nullptr) {
                Log::Error(LogGameplay,
                           "{Type} cannot be the input of a NetSteppable: only a "
                           "ROCKS_STRUCT(NetInput) can",
                           StringView(schema.name.Data(), schema.name.Size()));
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }

            if (auto made = value->Emplace(Move(type.Value()), allocator); !made) {
                return made;
            }
        }
    }

    if (auto pushed = entries_.TryPushBack(Move(entry)); !pushed) {
        return pushed;
    }

    if (auto linked = Link(static_cast<uint32>(entries_.Size() - 1)); !linked) {
        (void)entries_.TryPopBack();
        return linked;
    }

    ++nextOrder_;
    return Result<void>::Success();
}

void NetStepSubsystem::Unregister(ObjectHandle object) noexcept {
    Entry* entry = Find(object);
    if (entry == nullptr) {
        return;
    }

    entry->removed = true;
    hasRemoved_ = true;
    (void)index_.Erase(object);
    ReleaseView(*entry);
}

void NetStepSubsystem::Prune() noexcept {
    // 되돌리는 동안 게임 코드가 등록을 바꿀 수 있으므로 번호로 돈다.
    for (usize at = 0; at < entries_.Size(); ++at) {
        Entry& entry = entries_[at];
        if (!entry.removed && IsGone(*world_, entry.object, entry.actor)) {
            entry.removed = true;
            hasRemoved_ = true;
            ReleaseView(entry);
        }
    }

    if (!hasRemoved_) {
        return;
    }

    hasRemoved_ = false;
    usize kept = 0;
    for (usize at = 0; at < entries_.Size(); ++at) {
        if (!entries_[at].removed) {
            if (kept != at) {
                entries_[kept] = Move(entries_[at]);
            }

            ++kept;
        }
    }

    (void)entries_.TryRemoveAt(kept, entries_.Size() - kept);
    index_.Clear();
    actors_.Clear();
    for (usize at = 0; at < entries_.Size(); ++at) {
        // 전보다 적게 넣으므로 자리가 늘 있다.
        if (!Link(static_cast<uint32>(at))) {
            platform::Fatal("NetStepSubsystem could not rebuild an index that only shrank");
        }
    }
}

bool NetStepSubsystem::Call(const Entry& entry, Visitor visitor, void* user) noexcept {
    const auto enabled = world_->With<Actor>(entry.actor, [](const Actor& actor) noexcept {
        return actor.GetState() == ActorState::Playing && actor.IsEnabled();
    });
    return enabled && enabled.Value() && !entry.removed &&
           entry.visit(*world_, entry.object, visitor, user);
}

void* NetStepSubsystem::ResetInputOf(Entry& entry) noexcept {
    if (entry.input.IsEmpty()) {
        return nullptr;
    }

    const auto copied = entry.input.Type().StructOps().copy(
        entry.input.Data(), entry.neutral.Data(), *entry.input.GetAllocator());
    return copied ? entry.input.Data() : nullptr;
}

void* NetStepSubsystem::ResetInput(ObjectHandle object, TypeId type) noexcept {
    Entry* entry = Find(object);
    return entry != nullptr && entry->inputType == type ? ResetInputOf(*entry) : nullptr;
}

void* NetStepSubsystem::ProduceInput(ObjectHandle object, TypeId type) noexcept {
    Entry* entry = Find(object);
    void* input = entry != nullptr && entry->inputType == type ? ResetInputOf(*entry) : nullptr;
    if (input == nullptr) {
        return nullptr;
    }

    const bool produced = Call(
        *entry,
        [](NetSteppable& steppable, void* target) noexcept { steppable.ProduceInput(target); },
        input);
    return produced ? input : nullptr;
}

bool NetStepSubsystem::IsDue(const Entry& entry) const noexcept {
    return entry.ranStep != serial_ && entry.order < firstLateOrder_;
}

bool NetStepSubsystem::RunEntry(uint32 at, const NetStepContext& context) noexcept {
    Entry& entry = entries_[at];
    if (!IsDue(entry)) {
        return false;
    }

    entry.ranStep = serial_;
    NetStepContext own = context;
    own.inputType = entry.inputType;
    own.input = entry.input.Data();
    own.object = entry.object;
    own.events = &events_;
    lastTick_ = context.Has(NetStepFlags::FirstRun) ? context.tick : lastTick_;
    ++stepping_;
    // 도는 동안 entries_가 늘 수 있으므로 entry는 여기까지만 쓴다.
    const bool ran = Call(
        entry,
        [](NetSteppable& steppable, void* step) noexcept {
            steppable.NetStep(*static_cast<const NetStepContext*>(step));
        },
        &own);
    --stepping_;
    if (ran) {
        events_.NoteRerun(own.object, own.tick);
    }

    return ran;
}

bool NetStepSubsystem::Step(ObjectHandle object, const NetStepContext& context) noexcept {
    const uint32* at = index_.Find(object);
    return at != nullptr && RunEntry(*at, context);
}

void NetStepSubsystem::StepRest(const NetStepContext& context) noexcept {
    const auto count = static_cast<uint32>(entries_.Size());
    const auto isMine = [&](const Entry& entry) noexcept {
        return !entry.removed && IsDue(entry) && world_->HasActorAuthority(entry.actor);
    };
    for (uint32 at = 0; at < count; ++at) {
        if (isMine(entries_[at])) {
            (void)ProduceInput(entries_[at].object, entries_[at].inputType);
        }
    }

    NetStepContext own = context;
    for (uint32 at = 0; at < count; ++at) {
        if (isMine(entries_[at])) {
            own.randomSeed = MixHash(entries_[at].order);
            (void)RunEntry(at, own);
        }
    }
}

void NetStepSubsystem::BeginRerun() noexcept {
    ++serial_;
    firstLateOrder_ = nextOrder_;
    NoteStepBegin();
}

void NetStepSubsystem::BeginRepair(uint64 tick) noexcept {
    events_.BeginRepair(tick);
    NoteTeleports();
    for (Entry& entry : entries_) {
        if (entry.shown) {
            entry.shown->isRepaired = false;
            entry.shown->hasRerun = false;
        }
    }
}

void NetStepSubsystem::TellCancelled(uint64 beforeTick) noexcept {
    NetEventLedger::Event cancelled;
    while (events_.TakeCancelled(beforeTick, cancelled)) {
        if (const Entry* entry = Find(cancelled.object)) {
            (void)Call(
                *entry,
                [](NetSteppable& steppable, void* key) noexcept {
                    steppable.OnPredictionCancelled(*static_cast<const NetEventKey*>(key));
                },
                &cancelled.key);
        }
    }
}

void NetStepSubsystem::EndRepair(bool hasRerun) noexcept {
    events_.EndRepair(hasRerun);
    CorrectViews();
    // 가장 새 tick의 일은 다음 스텝으로 밀렸을 수 있다. 그 스텝이 끝나면 알린다.
    TellCancelled(lastTick_);
    Array<NetEventLedger::Deferred> later = events_.TakeDeferred();
    for (NetEventLedger::Deferred& deferred : later) {
        if (const Entry* entry = Find(deferred.object)) {
            (void)Call(
                *entry,
                [](NetSteppable&, void* function) noexcept {
                    static_cast<Delegate<void()>*>(function)->Execute();
                },
                &deferred.function);
        }
    }
}

bool NetStepSubsystem::IsSameState(ObjectHandle object, StringView field, Span<const uint8> ours,
                                   Span<const uint8> theirs) noexcept {
    struct Question {
        StringView field;
        Span<const uint8> ours;
        Span<const uint8> theirs;
        bool isSame = false;
    } question{.field = field, .ours = ours, .theirs = theirs};
    const Entry* entry = Find(object);
    return entry != nullptr &&
           Call(
               *entry,
               [](NetSteppable& steppable, void* user) noexcept {
                   auto& asked = *static_cast<Question*>(user);
                   asked.isSame = steppable.IsSameState(asked.field, asked.ours, asked.theirs);
               },
               &question) &&
           question.isSame;
}

bool NetStepSubsystem::Capture(ObjectHandle object) noexcept {
    const Entry* entry = Find(object);
    ++stepping_;
    const bool called =
        entry != nullptr &&
        Call(
            *entry, [](NetSteppable& steppable, void*) noexcept { steppable.CaptureState(); },
            nullptr);
    --stepping_;
    return called;
}

bool NetStepSubsystem::Restore(ObjectHandle object) noexcept {
    const Entry* entry = Find(object);
    if (entry == nullptr) {
        return false;
    }

    const ObjectHandle actor = entry->actor;
    const Shown* const shown = entry->shown.Get();
    const Optional<RootState> before = shown != nullptr ? ReadRoot(actor) : Optional<RootState>{};
    if (shown != nullptr && events_.IsRepairing()) {
        entry->shown->isRepaired = true;
    }

    ++stepping_;
    const bool called = Call(
        *entry, [](NetSteppable& steppable, void*) noexcept { steppable.RestoreState(); }, nullptr);
    --stepping_;
    // 그사이 등록이 풀렸을 수 있다.
    entry = Find(object);
    const Optional<RootState> after = before ? ReadRoot(actor) : Optional<RootState>{};
    if (after && entry != nullptr && entry->shown.Get() == shown) {
        entry->shown->teleports += after->teleports - before->teleports;
    }

    return called;
}

Result<void> NetStepSubsystem::RunSimulate(World&, const TickContext& context,
                                           void* user) noexcept {
    auto& self = *static_cast<NetStepSubsystem*>(user);
    self.Prune();
    ++self.serial_;
    self.firstLateOrder_ = self.nextOrder_;
    self.NoteStepBegin();
    if (self.driver_ != nullptr) {
        self.driver_->RunStep(self, context);
    } else {
        const uint64 tick = context.fixedStepIndex + 1;
        self.StepRest({.tick = tick,
                       .deltaSeconds = static_cast<float>(context.deltaSeconds),
                       .stepTimeSeconds = static_cast<double>(tick) * context.deltaSeconds,
                       .flags = NetStepFlags::Authority | NetStepFlags::FirstRun |
                                NetStepFlags::InputReal | NetStepFlags::Standalone});
    }

    return Result<void>::Success();
}

Result<void> NetStepSubsystem::RunCapture(World&, const TickContext& context, void* user) noexcept {
    auto& self = *static_cast<NetStepSubsystem*>(user);
    for (usize at = 0; at < self.entries_.Size(); ++at) {
        if (self.entries_[at].ranStep == self.serial_) {
            (void)self.Call(
                self.entries_[at],
                [](NetSteppable& steppable, void*) noexcept { steppable.CaptureState(); }, nullptr);
        }
    }

    if (self.driver_ != nullptr) {
        self.driver_->EndStep(self, context);
    }

    self.NoteStepEnd();
    self.TellCancelled(self.lastTick_);
    return Result<void>::Success();
}

} // namespace rocks

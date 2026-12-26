#include "ActorInitStates.h"

#include "ModularGameplayLog.h"

#include <Core/Algorithms.h>
#include <Core/Assert.h>
#include <Core/Math/MathUtility.h>
#include <Object/NativeClass.h>
#include <Object/ObjectRegistry.h>
#include <Object/TypeRegistry.h>
#include <Tags/TagDictionary.h>
#include <World/Actor.generated.h>
#include <World/Actor.h>
#include <World/World.h>

// 상태 순서, Actor 기능 기록, 재생성이다(Docs/Design/ModularGameplay 4.2·4.3절). 감시와 알림은
// ActorInitStateChanges.cpp에 있다.
namespace rocks::detail {

namespace {

// 사라진 Actor의 기록을 버리기 시작하는 가장 작은 수다.
constexpr usize MinFeatureActorPrune = 64;

// 진단이 한 줄씩 보이는 Actor의 상한이다.
constexpr usize MaxDescribedActors = 64;

// 참여자를 이만큼 다시 돌아도 상태가 계속 바뀌면 그만둔다.
constexpr uint32 MaxCheckPasses = 1024;

} // namespace

ActorInitStates::ActorInitStates(TypeRegistry& types, Allocator& allocator) noexcept
    : types_(types), allocator_(allocator), order_(allocator), actors_(allocator),
      classWatches_(allocator), chains_(allocator), changes_(allocator),
      pruneAt_(MinFeatureActorPrune) {
}

ActorInitStates::~ActorInitStates() noexcept {
    // 처리기 안에서 게임을 끝냈다. 돌아갈 코드가 사라진 객체를 만지기 전에 멈춘다.
    ROCKS_ASSERT(!processing_);
}

Result<void> ActorInitStates::OpenWorld(World& world) noexcept {
    if (world_ != nullptr) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    if (auto listening = world.AddRegenerationHandleListener(&RemapHandles, this); !listening) {
        return listening;
    }

    world_ = &world;
    return Result<void>::Success();
}

void ActorInitStates::CloseWorld(World& world) noexcept {
    if (world_ != &world) {
        return;
    }

    // World가 이미 파괴됐으면 지울 listener도 없다.
    (void)world.RemoveRegenerationHandleListener(&RemapHandles, this);
    world_ = nullptr;
    changes_.Clear();
    nextChange_ = 0;
    chains_.Clear();
    pruneAt_ = MinFeatureActorPrune;
    // 처리기가 사라지며 다른 감시를 풀 수 있으므로 목록을 먼저 비운다.
    const HashMap<ObjectHandle, FeatureActor> closing = Move(actors_);
    for (auto [actor, record] : closing) {
        for (const SharedPtr<InitStateWatch>& watch : record.watches) {
            watch->removed = true;
        }
    }
}

// --- 상태 순서 ---

Result<void> ActorInitStates::RegisterState(tags::TagId state, InitStatePlacement placement,
                                            tags::TagId relativeTo) noexcept {
    const bool relative =
        placement == InitStatePlacement::Before || placement == InitStatePlacement::After;
    if (!state.IsValid() || relative != relativeTo.IsValid()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    usize index = placement == InitStatePlacement::First ? 0 : order_.Size();
    bool found = false;
    for (usize at = 0; at < order_.Size(); ++at) {
        if (order_[at] == state) {
            return Result<void>::Failure(ErrorCode::AlreadyExists);
        }

        if (relative && order_[at] == relativeTo) {
            index = placement == InitStatePlacement::Before ? at : at + 1;
            found = true;
        }
    }

    if (relative && !found) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    return order_.TryInsert(state, index);
}

bool ActorInitStates::IsAtOrAfter(tags::TagId state, tags::TagId relative) const noexcept {
    if (!relative.IsValid()) {
        return true;
    }

    if (!state.IsValid()) {
        return false;
    }

    usize stateIndex = IndexNone;
    usize relativeIndex = IndexNone;
    for (usize index = 0; index < order_.Size(); ++index) {
        stateIndex = order_[index] == state ? index : stateIndex;
        relativeIndex = order_[index] == relative ? index : relativeIndex;
    }

    if (stateIndex != IndexNone && relativeIndex != IndexNone) {
        return stateIndex >= relativeIndex;
    }

    ReportUnknown(stateIndex == IndexNone ? state : relative);
    return false;
}

void ActorInitStates::ReportUnknown(tags::TagId state) const noexcept {
    if (unknownReported_) {
        return;
    }

    unknownReported_ = true;
    Log::Warning(LogModularGameplay,
                 "Init state #{Tag} is not in the state order; add it with RegisterInitState",
                 state.value);
}

// --- Actor 기능 ---

Result<void> ActorInitStates::CheckActor(World& world, ObjectHandle actor) const noexcept {
    if (world_ != &world) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto state = world.GetActorState(actor);
    if (!state) {
        return Result<void>::Failure(state.Error());
    }

    return state.Value() == ActorState::PendingDestroy ? Result<void>::Failure(ErrorCode::Destroyed)
                                                       : Result<void>::Success();
}

Result<void> ActorInitStates::CheckFeature(World& world, ObjectHandle actor, Name feature,
                                           ObjectHandle implementer) const noexcept {
    if (feature.IsNone()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto checked = CheckActor(world, actor); !checked) {
        return checked;
    }

    // 구현 객체는 비워도 된다. 있으면 이 World의 살아 있는 Actor나 Component다.
    return implementer.IsNull() || !LiveImplementer(implementer).IsNull()
               ? Result<void>::Success()
               : Result<void>::Failure(ErrorCode::StaleHandle);
}

ObjectHandle ActorInitStates::LiveImplementer(ObjectHandle implementer) const noexcept {
    return !implementer.IsNull() && !world_->GetOwningActor(implementer).IsNull() &&
                   !world_->IsPendingDestroy(implementer)
               ? implementer
               : ObjectHandle{};
}

Result<SharedPtr<ActorClassChain>> ActorInitStates::ClassChainOf(ObjectHandle actor) noexcept {
    using Output = Result<SharedPtr<ActorClassChain>>;
    TypeId actorClass;
    {
        ObjectAccessScope scope(world_->Access());
        auto type = world_->Objects().AcquireType(world_->Access(), actor);
        if (!type) {
            return Output::Failure(type.Error());
        }

        actorClass = type.Value().Id();
    }

    if (const SharedPtr<ActorClassChain>* known = chains_.Find(actorClass)) {
        return Output::Success(*known);
    }

    auto read = ReadActorClassChain(types_, allocator_, actorClass);
    if (!read) {
        return read;
    }

    if (auto kept = chains_.Insert(actorClass, read.Value()); !kept) {
        return Output::Failure(kept.Error());
    }

    return read;
}

Result<FeatureActor*> ActorInitStates::FindOrAddActor(ObjectHandle actor) noexcept {
    using Output = Result<FeatureActor*>;
    if (FeatureActor* known = actors_.Find(actor)) {
        return Output::Success(known);
    }

    if (actors_.Count() >= pruneAt_) {
        PruneActors();
    }

    auto chain = ClassChainOf(actor);
    if (!chain) {
        return Output::Failure(chain.Error());
    }

    FeatureActor record(allocator_);
    record.chain = Move(chain.Value());
    record.serial = nextSerial_++;
    if (auto inserted = actors_.Insert(actor, Move(record)); !inserted) {
        return Output::Failure(inserted.Error());
    }

    return Output::Success(actors_.Find(actor));
}

void ActorInitStates::DropEmptyActor(ObjectHandle actor) noexcept {
    const FeatureActor* record = actors_.Find(actor);
    if (record != nullptr && record->IsEmpty()) {
        actors_.Erase(actor);
    }
}

void ActorInitStates::ForgetActor(ObjectHandle actor) noexcept {
    FeatureActor* record = actors_.Find(actor);
    if (record == nullptr) {
        return;
    }

    // 처리기가 사라지며 다른 감시를 풀 수 있으므로 목록에서 먼저 뺀다.
    const FeatureActor forgotten(Move(*record));
    actors_.Erase(actor);
    for (const SharedPtr<InitStateWatch>& watch : forgotten.watches) {
        watch->removed = true;
    }
}

void ActorInitStates::PruneActors() noexcept {
    Array<ObjectHandle> gone(allocator_);
    for (auto [actor, record] : actors_) {
        // 재생성하는 도중의 옛 Actor는 곧 새 Actor로 옮겨진다.
        if (!world_->HasActor(actor) && !world_->IsEndedForRegeneration(actor) &&
            !gone.TryPushBack(actor)) {
            // 나머지는 다음에 버린다.
            break;
        }
    }

    for (const ObjectHandle actor : gone) {
        ForgetActor(actor);
    }

    pruneAt_ = math::Max(MinFeatureActorPrune, actors_.Count() * 2);
}

FeatureRecord* ActorInitStates::FindFeature(FeatureActor& record, Name feature) noexcept {
    for (FeatureRecord& item : record.features) {
        if (item.name == feature) {
            return &item;
        }
    }

    return nullptr;
}

const FeatureRecord* ActorInitStates::FindFeature(const FeatureActor& record,
                                                  Name feature) noexcept {
    for (const FeatureRecord& item : record.features) {
        if (item.name == feature) {
            return &item;
        }
    }

    return nullptr;
}

Result<FeatureRecord*> ActorInitStates::AddFeature(FeatureActor& record, Name feature) noexcept {
    FeatureRecord added;
    added.name = feature;
    added.serial = nextSerial_++;
    if (auto pushed = record.features.TryPushBack(added); !pushed) {
        return Result<FeatureRecord*>::Failure(pushed.Error());
    }

    return Result<FeatureRecord*>::Success(&record.features[record.features.Size() - 1]);
}

Result<void> ActorInitStates::RegisterFeature(World& world, ObjectHandle actor, Name feature,
                                              ObjectHandle implementer) noexcept {
    if (auto checked = CheckFeature(world, actor, feature, implementer); !checked) {
        return checked;
    }

    auto record = FindOrAddActor(actor);
    if (!record) {
        return Result<void>::Failure(record.Error());
    }

    FeatureRecord* known = FindFeature(*record.Value(), feature);
    if (known == nullptr) {
        auto added = AddFeature(*record.Value(), feature);
        if (!added) {
            DropEmptyActor(actor);
            return Result<void>::Failure(added.Error());
        }

        known = added.Value();
    }

    known->implementer = implementer;
    return Result<void>::Success();
}

Result<void> ActorInitStates::CheckStep(World& world, ObjectHandle actor, Name feature,
                                        ObjectHandle implementer,
                                        tags::TagId state) const noexcept {
    if (!state.IsValid()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (!order_.Contains(state)) {
        ReportUnknown(state);
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return CheckFeature(world, actor, feature, implementer);
}

Result<void> ActorInitStates::ChangeState(World& world, ObjectHandle actor, Name feature,
                                          ObjectHandle implementer, tags::TagId state) noexcept {
    if (!state.IsValid() || !order_.Contains(state)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto checked = CheckFeature(world, actor, feature, implementer); !checked) {
        return checked;
    }

    // 알릴 자리를 먼저 확보한다. 상태만 바뀌고 알림이 없는 일이 없다.
    if (auto reserved = changes_.TryEnsureCapacity(changes_.Size() + 1); !reserved) {
        return reserved;
    }

    auto found = FindOrAddActor(actor);
    if (!found) {
        return Result<void>::Failure(found.Error());
    }

    FeatureActor& record = *found.Value();
    FeatureRecord* known = FindFeature(record, feature);
    if (known == nullptr) {
        auto added = AddFeature(record, feature);
        if (!added) {
            DropEmptyActor(actor);
            return Result<void>::Failure(added.Error());
        }

        known = added.Value();
    }

    known->state = state;
    known->implementer = implementer;
    ++record.changeCount;
    (void)QueueChange(MakeChange(actor, *known));
    ProcessChanges();
    return Result<void>::Success();
}

Result<void> ActorInitStates::RemoveImplementer(World& world, ObjectHandle actor,
                                                ObjectHandle implementer) noexcept {
    if (world_ != &world || implementer.IsNull()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    FeatureActor* record = actors_.Find(actor);
    if (record == nullptr) {
        return Result<void>::Success();
    }

    for (usize index = 0; index < record->features.Size();) {
        // 이미 사라진 구현 객체의 기능도 함께 지운다. 파괴 대기는 스스로 지울 기회가 있다.
        const ObjectHandle current = record->features[index].implementer;
        if (current == implementer ||
            (!current.IsNull() && world.GetOwningActor(current).IsNull())) {
            (void)record->features.TryRemoveAt(index);
        } else {
            ++index;
        }
    }

    DropEmptyActor(actor);
    return Result<void>::Success();
}

Result<void> ActorInitStates::RemoveActor(World& world, ObjectHandle actor) noexcept {
    if (world_ != &world) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 재생성으로 끝나는 Actor다. 남이 건 감시는 새 Actor로 옮겨진다(Remap).
    if (world.IsEndedForRegeneration(actor)) {
        return RemoveImplementer(world, actor, actor);
    }

    ForgetActor(actor);
    return Result<void>::Success();
}

tags::TagId ActorInitStates::StateOf(ObjectHandle actor, Name feature) const noexcept {
    const FeatureActor* record = actors_.Find(actor);
    const FeatureRecord* found = record != nullptr ? FindFeature(*record, feature) : nullptr;
    return found != nullptr ? found->state : tags::TagId{};
}

bool ActorInitStates::HaveAllReached(ObjectHandle actor, tags::TagId state,
                                     Name excluding) const noexcept {
    const FeatureActor* record = actors_.Find(actor);
    if (record == nullptr || record->features.IsEmpty()) {
        return false;
    }

    for (const FeatureRecord& item : record->features) {
        if ((excluding.IsNone() || item.name != excluding) && !IsAtOrAfter(item.state, state)) {
            return false;
        }
    }

    return true;
}

ObjectHandle ActorInitStates::ImplementerOf(ObjectHandle actor, Name feature,
                                            tags::TagId required) const noexcept {
    const FeatureActor* record = actors_.Find(actor);
    const FeatureRecord* found = record != nullptr ? FindFeature(*record, feature) : nullptr;
    return found != nullptr && IsAtOrAfter(found->state, required)
               ? LiveImplementer(found->implementer)
               : ObjectHandle{};
}

Result<void> ActorInitStates::CollectImplementers(ObjectHandle actor, tags::TagId required,
                                                  Name excluding,
                                                  Array<ObjectHandle>& out) const noexcept {
    const FeatureActor* record = actors_.Find(actor);
    if (record == nullptr) {
        return Result<void>::Success();
    }

    for (const FeatureRecord& item : record->features) {
        const ObjectHandle implementer = LiveImplementer(item.implementer);
        if (implementer.IsNull() || (!excluding.IsNone() && item.name == excluding) ||
            !IsAtOrAfter(item.state, required)) {
            continue;
        }

        if (auto pushed = out.TryPushBack(implementer); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

uint64 ActorInitStates::BeginCheckingOthers(ObjectHandle actor) noexcept {
    FeatureActor* record = actors_.Find(actor);
    if (record == nullptr) {
        return 0;
    }

    if (record->checkingOthers) {
        record->checkAgain = true;
        return 0;
    }

    record->checkingOthers = true;
    record->checkAgain = false;
    record->checkPasses = 0;
    record->checkedChanges = record->changeCount;
    return record->serial;
}

bool ActorInitStates::ShouldCheckOthersAgain(ObjectHandle actor, uint64 serial) noexcept {
    FeatureActor* record = actors_.Find(actor);
    if (record == nullptr || record->serial != serial || !record->checkAgain ||
        record->changeCount == record->checkedChanges) {
        return false;
    }

    if (++record->checkPasses == MaxCheckPasses) {
        Log::Error(LogModularGameplay,
                   "Init state participants of actor #{Actor} keep changing states; they are not "
                   "checked again after {Limit} passes",
                   actor.slot, MaxCheckPasses);
        return false;
    }

    record->checkAgain = false;
    record->checkedChanges = record->changeCount;
    return true;
}

void ActorInitStates::EndCheckingOthers(ObjectHandle actor, uint64 serial) noexcept {
    FeatureActor* record = actors_.Find(actor);
    if (record != nullptr && record->serial == serial) {
        record->checkingOthers = false;
    }
}

// --- 재생성 ---

uint32 ActorInitStates::RemapHandles(void* owner, ActorRegenerationRemap remap,
                                     void* user) noexcept {
    auto& states = *static_cast<ActorInitStates*>(owner);
    return states.Remap(*states.world_, remap, user);
}

uint32 ActorInitStates::Remap(World& world, ActorRegenerationRemap remap, void* user) noexcept {
    // 다시 읽은 클래스는 부모가 달라졌을 수 있다.
    chains_.Clear();
    const auto replaced = [&](ObjectHandle object) noexcept {
        ObjectHandle fresh = object;
        return !object.IsNull() && (world.IsEndedForRegeneration(object) ||
                                    RemapRegenerationHandle(fresh, remap, user) != 0);
    };
    uint32 changed = 0;
    usize lost = 0;
    Array<ObjectHandle> moving(allocator_);
    Array<ObjectHandle> emptied(allocator_);
    for (auto [actor, record] : actors_) {
        // 새 객체는 OnAwake부터 다시 하므로 상태도 처음부터 나아간다.
        for (usize index = 0; index < record.features.Size();) {
            if (replaced(record.features[index].implementer)) {
                (void)record.features.TryRemoveAt(index);
            } else {
                ++index;
            }
        }

        if (replaced(actor)) {
            lost += moving.TryPushBack(actor) ? 0 : 1;
        } else if (record.IsEmpty()) {
            // 할당이 실패하면 빈 기록이 남지만 하는 일은 없다.
            (void)emptied.TryPushBack(actor);
        }
    }

    for (const ObjectHandle actor : emptied) {
        DropEmptyActor(actor);
    }

    for (const ObjectHandle old : moving) {
        ObjectHandle fresh = old;
        if (RemapRegenerationHandle(fresh, remap, user) == 0) {
            // 만들지 못한 Actor다.
            ForgetActor(old);
            continue;
        }

        FeatureActor record(Move(*actors_.Find(old)));
        actors_.Erase(old);
        if (record.IsEmpty()) {
            continue;
        }

        // 클래스 사슬을 읽지 못하면 전에 읽은 것을 쓴다.
        if (auto chain = ClassChainOf(fresh); chain) {
            record.chain = Move(chain.Value());
        }

        for (const SharedPtr<InitStateWatch>& watch : record.watches) {
            watch->actor = fresh;
        }

        record.checkingOthers = false;
        auto inserted = actors_.Insert(fresh, Move(record));
        if (inserted && inserted.Value() == InsertOutcome::Inserted) {
            ++changed;
            continue;
        }

        ++lost;
        for (const SharedPtr<InitStateWatch>& watch : record.watches) {
            watch->removed = true;
        }
    }

    if (lost != 0) {
        Log::Error(LogModularGameplay,
                   "{Count} regenerated actors of World {World} lost their init state records",
                   lost, world.Name());
    }

    return changed;
}

// --- 진단 ---

Result<NameLease> ActorInitStates::ReadName(Name name) const noexcept {
    NamePool* const names = world_->Objects().Names();
    return names != nullptr ? names->Acquire(name)
                            : Result<NameLease>::Failure(ErrorCode::NotFound);
}

StringView ActorInitStates::TextOf(const Result<NameLease>& name) noexcept {
    return name ? name.Value().View() : StringView("(unknown name)");
}

Result<void> ActorInitStates::Describe(StringBuilderBase& text,
                                       const tags::TagDictionary& tags) const noexcept {
    // 첫 실패를 쥐고 끝까지 부른다.
    Result<void> written = Result<void>::Success();
    const auto keep = [&written](Result<void>&& next) noexcept {
        if (written && !next) {
            written = Move(next);
        }
    };

    keep(text.TryAppend("init state order:"));
    for (const tags::TagId state : order_) {
        keep(text.TryAppendFormat(" {}", tags.Name(state)));
    }

    usize watches = 0;
    for (auto [actorClass, list] : classWatches_) {
        watches += list.Size();
    }

    keep(text.TryAppendFormat("\nclass watches: {}\nactors with features: {}\n", watches,
                              actors_.Count()));
    Array<FeatureActorKey> keys(allocator_);
    for (auto [actor, record] : actors_) {
        keep(keys.TryPushBack(FeatureActorKey{actor, record.serial}));
    }

    algo::Sort(keys.View(), [](const FeatureActorKey& left, const FeatureActorKey& right) noexcept {
        return left.serial < right.serial;
    });
    const usize shown = math::Min(keys.Size(), MaxDescribedActors);
    for (usize index = 0; index < shown; ++index) {
        const FeatureActor& record = *actors_.Find(keys[index].actor);
        keep(text.TryAppendFormat("  #{} ({} watches):", keys[index].actor.slot,
                                  record.watches.Size()));
        for (const FeatureRecord& item : record.features) {
            const Result<NameLease> name = ReadName(item.name);
            keep(text.TryAppendFormat(" {}={}", TextOf(name),
                                      item.state.IsValid() ? tags.Name(item.state)
                                                           : StringView("(none)")));
        }

        keep(text.TryAppend("\n"));
    }

    if (shown < keys.Size()) {
        keep(text.TryAppendFormat("  and {} more\n", keys.Size() - shown));
    }

    return written;
}

} // namespace rocks::detail

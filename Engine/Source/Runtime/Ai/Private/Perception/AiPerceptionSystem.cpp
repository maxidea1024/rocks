#include <Ai/AiSettings.generated.h>
#include <Ai/AiSettings.h>
#include <Ai/AiSystemSwitch.h>
#include <Ai/Perception/AiPerceptionComponent.generated.h>
#include <Ai/Perception/AiPerceptionComponent.h>
#include <Ai/Perception/AiPerceptionSystem.h>
#include <Ai/Perception/AiSenseConfigDamage.generated.h>
#include <Ai/Perception/AiSenseConfigDamage.h>
#include <Ai/Perception/AiSenseConfigHearing.generated.h>
#include <Ai/Perception/AiSenseConfigHearing.h>
#include <Ai/Perception/AiSenseConfigPrediction.generated.h>
#include <Ai/Perception/AiSenseConfigPrediction.h>
#include <Ai/Perception/AiSenseConfigSight.generated.h>
#include <Ai/Perception/AiSenseConfigSight.h>
#include <Ai/Perception/AiSenseConfigTeam.generated.h>
#include <Ai/Perception/AiSenseConfigTeam.h>
#include <Ai/Perception/AiSenseConfigTouch.generated.h>
#include <Ai/Perception/AiSenseConfigTouch.h>
#include <Ai/Perception/AiSenseDamage.h>
#include <Ai/Perception/AiSenseHearing.h>
#include <Ai/Perception/AiSensePrediction.h>
#include <Ai/Perception/AiSenseSight.h>
#include <Ai/Perception/AiSenseTeam.h>
#include <Ai/Perception/AiSenseTouch.h>
#include <Core/Algorithms.h>
#include <Core/Text/NamePool.h>
#include <Gameplay/Pawn.generated.h>
#include <Gameplay/Pawn.h>
#include <World/Actor.generated.h>
#include <World/WorldTypes.h>

#include "../AiLog.h"

ROCKS_DEFINE_NATIVE_TYPE_KEY(rocks::AiPerceptionSystem)

// World의 AI perception이다(Docs/Design/AiRuntime 9.10절 — UE AIPerceptionSystem.cpp).
namespace rocks {

namespace {

// UE는 게임 World에서 AI 시스템(perception 포함)을 만든다. 편집·비활성 World는 만들지 않는다.
bool AiPerceptionSystemWanted(const void* owner) noexcept {
    const auto* world = static_cast<const World*>(owner);
    const WorldKind kind = world->Kind();
    return kind == WorldKind::Game || kind == WorldKind::Tryout || kind == WorldKind::Preview;
}

// actor가 Playing·Initialized인 살아 있는 Actor인지다(UE IsPendingKillPending이 아님).
bool IsLiveActor(const World& world, ObjectHandle actor) noexcept {
    auto state = world.GetActorState(actor);
    return state && state.Value() != ActorState::PendingDestroy;
}

bool IsPawn(World& world, ObjectHandle actor) noexcept {
    return static_cast<bool>(world.With<Pawn>(actor, [](Pawn&) noexcept {}));
}

} // namespace

AiPerceptionSystem::AiPerceptionSystem(Allocator& allocator) noexcept
    : allocator_(&allocator), senseTypes_(allocator), listeners_(allocator),
      registeredSources_(allocator), sourcesToRegister_(allocator), delayedStimuli_(allocator) {
}

AiPerceptionSystem::~AiPerceptionSystem() noexcept = default;

WorldSubsystemType AiPerceptionSystem::Type() noexcept {
    WorldSubsystemType type;
    type.key = SubsystemKeyOf<AiPerceptionSystem>();
    type.name = "AiPerceptionSystem";
    type.create = [](Allocator& allocator) noexcept -> Result<UniquePtr<WorldSubsystem>> {
        auto created = UniquePtr<AiPerceptionSystem>::TryMake(allocator, allocator);
        if (!created) {
            return Result<UniquePtr<WorldSubsystem>>::Failure(created.Error());
        }

        return Result<UniquePtr<WorldSubsystem>>::Success(
            UniquePtr<WorldSubsystem>(Move(created.Value())));
    };
    type.shouldCreate = &AiPerceptionSystemWanted;
    return type;
}

// --- 수명 ---

Result<void> AiPerceptionSystem::Initialize(World& world) noexcept {
    world_ = &world;
    // 설정(9.7절): 설정 문맥이 없으면 기본 상수다.
    const AiSettings* settings = AiSettings::Find(world);
    settings_ = settings != nullptr ? *settings : AiSettings();

    if (auto registered = RegisterBuiltInSenses(); !registered) {
        return registered;
    }

    if (world.CurrentNoiseHandler() != nullptr) {
        Log::Error(
            LogAiPerception,
            "Perception system could not take the World noise handler: it is already in use");
        return Result<void>::Failure(ErrorCode::AlreadyRegistered);
    }

    if (auto observed = world.AddActorObserver(&AiPerceptionSystem::OnActor, this); !observed) {
        Log::Error(LogAiPerception,
                   "Perception system could not observe the World actors ({Error})",
                   ErrorCodeName(observed.Error()));
        return observed;
    }

    world.SetNoiseHandler(&AiPerceptionSystem::OnNoise, this);
    tookNoiseHandler_ = true;
    tookActorObserver_ = true;
    return Result<void>::Success();
}

void AiPerceptionSystem::OnWorldBeginPlay(World& world) noexcept {
    // UE StartPlay: Pawn을 자동 원천으로 받는 감각에 모든 Pawn을 등록하고 aging 시각을 지금으로.
    for (usize index = 0; index < senseTypes_.Size(); ++index) {
        const AiSense* sense = senseTypes_[index].instance.Get();
        if (sense != nullptr && sense->ShouldAutoRegisterAllPawnsAsSources()) {
            RegisterPlayingPawns(static_cast<AiSenseId>(index));
        }
    }

    nextStimuliAgingTick_ = world.Clock().GameTimeSeconds();
}

void AiPerceptionSystem::Deinitialize(World& world) noexcept {
    if (tookNoiseHandler_) {
        world.SetNoiseHandler(nullptr, nullptr);
        tookNoiseHandler_ = false;
    }

    if (tookActorObserver_) {
        (void)world.RemoveActorObserver(&AiPerceptionSystem::OnActor, this);
        tookActorObserver_ = false;
    }

    listeners_.Clear();
    registeredSources_.Clear();
    sourcesToRegister_.Clear();
    delayedStimuli_.Clear();
    senseTypes_.Clear();
}

Result<void> AiPerceptionSystem::RegisterBuiltInSenses() noexcept {
    // 내장 감각 순서다(Docs/Design/AiRuntime 9.9절 — Sight 0 … Prediction 5).
    const AiSenseTypeInfo builtIns[] = {
        AiSenseTypeInfo::Of<AiSenseSight, AiSenseConfigSight>(AiSenseSight::SenseTypeName),
        AiSenseTypeInfo::Of<AiSenseHearing, AiSenseConfigHearing>(AiSenseHearing::SenseTypeName),
        AiSenseTypeInfo::Of<AiSenseDamage, AiSenseConfigDamage>(AiSenseDamage::SenseTypeName),
        AiSenseTypeInfo::Of<AiSenseTouch, AiSenseConfigTouch>(AiSenseTouch::SenseTypeName),
        AiSenseTypeInfo::Of<AiSenseTeam, AiSenseConfigTeam>(AiSenseTeam::SenseTypeName),
        AiSenseTypeInfo::Of<AiSensePrediction, AiSenseConfigPrediction>(
            AiSensePrediction::SenseTypeName),
    };
    for (const AiSenseTypeInfo& info : builtIns) {
        auto registered = RegisterSenseType(info);
        if (!registered) {
            return Result<void>::Failure(registered.Error());
        }
    }

    return Result<void>::Success();
}

// --- 감각 종류 ---

Result<AiSenseId> AiPerceptionSystem::RegisterSenseType(const AiSenseTypeInfo& info) noexcept {
    if (info.name.IsEmpty() || info.matchConfig == nullptr || info.create == nullptr) {
        return Result<AiSenseId>::Failure(ErrorCode::InvalidArgument);
    }

    if (SenseIdOf(info.name) != InvalidAiSenseId) {
        return Result<AiSenseId>::Failure(ErrorCode::AlreadyExists);
    }

    if (senseTypes_.Size() >= MaxAiSenses) {
        return Result<AiSenseId>::Failure(ErrorCode::CapacityExceeded);
    }

    SenseTypeEntry entry;
    entry.info = info;
    if (world_ != nullptr) {
        if (NamePool* names = world_->Objects().Names()) {
            auto interned = names->TryIntern(info.name);
            if (!interned) {
                return Result<AiSenseId>::Failure(interned.Error());
            }

            entry.name = interned.Value();
        }
    }

    auto pushed = senseTypes_.TryPushBack(Move(entry));
    if (!pushed) {
        return Result<AiSenseId>::Failure(pushed.Error());
    }

    return Result<AiSenseId>::Success(static_cast<AiSenseId>(senseTypes_.Size() - 1));
}

AiSenseId AiPerceptionSystem::SenseIdOf(Name sense) const noexcept {
    if (sense.IsNone()) {
        return InvalidAiSenseId;
    }

    for (usize index = 0; index < senseTypes_.Size(); ++index) {
        if (senseTypes_[index].name == sense) {
            return static_cast<AiSenseId>(index);
        }
    }

    return InvalidAiSenseId;
}

AiSenseId AiPerceptionSystem::SenseIdOf(StringView sense) const noexcept {
    for (usize index = 0; index < senseTypes_.Size(); ++index) {
        if (NameTextEquals(senseTypes_[index].info.name, sense)) {
            return static_cast<AiSenseId>(index);
        }
    }

    return InvalidAiSenseId;
}

Name AiPerceptionSystem::SenseNameOf(AiSenseId sense) const noexcept {
    return sense < senseTypes_.Size() ? senseTypes_[sense].name : Name();
}

StringView AiPerceptionSystem::SenseText(AiSenseId sense) const noexcept {
    return sense < senseTypes_.Size() ? senseTypes_[sense].info.name : StringView("None");
}

AiSenseId
AiPerceptionSystem::SenseIdOfConfig(const InstancedStruct<AiSenseConfig>& config) const noexcept {
    for (usize index = 0; index < senseTypes_.Size(); ++index) {
        if (senseTypes_[index].info.matchConfig(config) != nullptr) {
            return static_cast<AiSenseId>(index);
        }
    }

    return InvalidAiSenseId;
}

const AiSenseConfig*
AiPerceptionSystem::ConfigBase(AiSenseId sense,
                               const InstancedStruct<AiSenseConfig>& config) const noexcept {
    return sense < senseTypes_.Size() ? senseTypes_[sense].info.matchConfig(config) : nullptr;
}

AiSense* AiPerceptionSystem::SenseInstance(AiSenseId sense) const noexcept {
    return sense < senseTypes_.Size() ? senseTypes_[sense].instance.Get() : nullptr;
}

Result<AiSense*> AiPerceptionSystem::InstantiateSense(AiSenseId sense) noexcept {
    // UE RegisterSenseClass: 처음 필요할 때 만든다.
    if (sense >= senseTypes_.Size()) {
        return Result<AiSense*>::Failure(ErrorCode::InvalidArgument);
    }

    SenseTypeEntry& entry = senseTypes_[sense];
    if (entry.instance) {
        return Result<AiSense*>::Success(entry.instance.Get());
    }

    auto created = entry.info.create(*allocator_, *this, sense);
    if (!created) {
        return Result<AiSense*>::Failure(created.Error());
    }

    senseTypes_[sense].instance = Move(created.Value());
    AiSense* instance = senseTypes_[sense].instance.Get();
    handlePawnNotification_ = handlePawnNotification_ ||
                              instance->ShouldAutoRegisterAllPawnsAsSources() ||
                              instance->WantsNewPawnNotification();
    // World가 이미 시작했으면 Playing Pawn을 다음 Tick에 원천으로 등록한다(UE 다음 Tick timer).
    if (instance->ShouldAutoRegisterAllPawnsAsSources() && world_ != nullptr &&
        world_->State() == WorldState::Playing) {
        RegisterPlayingPawns(sense);
    }

    return Result<AiSense*>::Success(instance);
}

// --- listener ---

void AiPerceptionSystem::ReadListenerProperties(AiPerceptionListener& listener,
                                                const AiPerceptionComponent& component) noexcept {
    // UE UpdateListenerProperties: team과 filter.
    listener.component = component.Handle();
    listener.owner = component.GetOwner();
    listener.teamId = component.TeamIdentifier();
    listener.filter = component.PerceptionFilter();
}

Result<void> AiPerceptionSystem::UpdateListener(AiPerceptionComponent& component) noexcept {
    const AiPerceptionListenerId existing = component.ListenerId();
    if (existing != InvalidAiPerceptionListenerId) {
        AiPerceptionListener* listener = listeners_.Find(existing);
        if (listener != nullptr) {
            ReadListenerProperties(*listener, component);
            for (SenseTypeEntry& entry : senseTypes_) {
                if (entry.instance) {
                    entry.instance->OnListenerUpdate(*listener, component);
                }
            }

            return Result<void>::Success();
        }
    }

    if (!IsAiSystemEnabled(*world_)) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    const AiPerceptionListenerId id = nextListenerId_++;
    AiPerceptionListener fresh;
    fresh.id = id;
    ReadListenerProperties(fresh, component);
    (void)component.LocationAndDirection(fresh.cachedLocation, fresh.cachedDirection);
    auto inserted = listeners_.Insert(id, fresh);
    if (!inserted) {
        return Result<void>::Failure(inserted.Error());
    }

    component.StoreListenerId(id);
    AiPerceptionListener* listener = listeners_.Find(id);
    for (SenseTypeEntry& entry : senseTypes_) {
        if (entry.instance && listener->HasSense(entry.instance->SenseId())) {
            entry.instance->OnNewListener(*listener, component);
        }
    }

    return Result<void>::Success();
}

void AiPerceptionSystem::UnregisterListener(AiPerceptionComponent& component) noexcept {
    const AiPerceptionListenerId id = component.ListenerId();
    if (id == InvalidAiPerceptionListenerId || listeners_.Find(id) == nullptr) {
        return;
    }

    RemoveListener(id);
    component.StoreListenerId(InvalidAiPerceptionListenerId);
}

void AiPerceptionSystem::RemoveListener(AiPerceptionListenerId id) noexcept {
    const AiPerceptionListener* listener = listeners_.Find(id);
    if (listener == nullptr) {
        return;
    }

    for (SenseTypeEntry& entry : senseTypes_) {
        if (entry.instance && listener->HasSense(entry.instance->SenseId())) {
            entry.instance->OnListenerRemoved(*listener);
        }
    }

    (void)listeners_.Erase(id);
}

void AiPerceptionSystem::OnListenerConfigUpdated(AiSenseId sense,
                                                 AiPerceptionComponent& component) noexcept {
    AiSense* instance = SenseInstance(sense);
    if (instance == nullptr) {
        Log::Warning(LogAiPerception, "Sense must exist to update its sense config");
        return;
    }

    AiPerceptionListener* listener = listeners_.Find(component.ListenerId());
    if (listener == nullptr) {
        Log::Warning(LogAiPerception, "Listener must have a valid id to update its sense config");
        return;
    }

    instance->OnListenerConfigUpdated(*listener, component);
}

void AiPerceptionSystem::OnListenerForgetsActor(const AiPerceptionComponent& component,
                                                ObjectHandle actor) noexcept {
    const AiPerceptionListener* listener = listeners_.Find(component.ListenerId());
    if (listener == nullptr) {
        return;
    }

    for (SenseTypeEntry& entry : senseTypes_) {
        if (entry.instance && entry.instance->NeedsNotificationOnForgetting() &&
            listener->HasSense(entry.instance->SenseId())) {
            entry.instance->OnListenerForgetsActor(*listener, actor);
        }
    }
}

void AiPerceptionSystem::OnListenerForgetsAll(const AiPerceptionComponent& component) noexcept {
    const AiPerceptionListener* listener = listeners_.Find(component.ListenerId());
    if (listener == nullptr) {
        return;
    }

    for (SenseTypeEntry& entry : senseTypes_) {
        if (entry.instance && entry.instance->NeedsNotificationOnForgetting() &&
            listener->HasSense(entry.instance->SenseId())) {
            entry.instance->OnListenerForgetsAll(*listener);
        }
    }
}

AiPerceptionListener* AiPerceptionSystem::FindListener(AiPerceptionListenerId id) noexcept {
    return listeners_.Find(id);
}

// --- 원천 ---

Result<void> AiPerceptionSystem::RegisterSource(Name sense, ObjectHandle actor) noexcept {
    const AiSenseId id = SenseIdOf(sense);
    if (id == InvalidAiSenseId) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    return RegisterSource(id, actor);
}

Result<void> AiPerceptionSystem::RegisterSource(AiSenseId sense, ObjectHandle actor) noexcept {
    if (actor.IsNull()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (!IsAiSystemEnabled(*world_)) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    auto instance = InstantiateSense(sense);
    if (!instance) {
        return Result<void>::Failure(instance.Error());
    }

    for (const SourceRegistration& pending : sourcesToRegister_) {
        if (pending.sense == sense && pending.actor == actor) {
            return Result<void>::Success();
        }
    }

    SourceRegistration registration;
    registration.sense = sense;
    registration.actor = actor;
    return sourcesToRegister_.TryPushBack(registration);
}

Result<void> AiPerceptionSystem::RegisterSource(ObjectHandle actor) noexcept {
    for (usize index = 0; index < senseTypes_.Size(); ++index) {
        if (senseTypes_[index].instance) {
            auto registered = RegisterSource(static_cast<AiSenseId>(index), actor);
            if (!registered) {
                return registered;
            }
        }
    }

    return Result<void>::Success();
}

void AiPerceptionSystem::UnregisterSource(ObjectHandle actor, AiSenseId sense) noexcept {
    // UE UnregisterSource.
    bool known = false;
    if (AiSenseMask* mask = registeredSources_.Find(actor)) {
        known = true;
        if (sense != InvalidAiSenseId) {
            AiSense* instance = SenseInstance(sense);
            if (instance != nullptr && mask->ShouldRespondTo(sense)) {
                instance->UnregisterSource(actor);
                mask->FilterOut(sense);
            }
        } else {
            for (SenseTypeEntry& entry : senseTypes_) {
                if (entry.instance && mask->ShouldRespondTo(entry.instance->SenseId())) {
                    entry.instance->UnregisterSource(actor);
                }
            }

            mask->Clear();
        }

        if (mask->IsEmpty()) {
            (void)registeredSources_.Erase(actor);
        }
    }

    for (usize index = sourcesToRegister_.Size(); index > 0; --index) {
        const SourceRegistration& pending = sourcesToRegister_[index - 1];
        if (pending.actor == actor) {
            known = true;
            if (sense == InvalidAiSenseId || pending.sense == sense) {
                (void)sourcesToRegister_.TryRemoveAt(index - 1);
            }
        }
    }

    if (!known) {
        Log::Debug(LogAiPerception,
                   "UnregisterSource called for actor #{Slot} but it is not a registered source",
                   actor.slot);
    }
}

AiSenseMask AiPerceptionSystem::SourceSenses(ObjectHandle actor) const noexcept {
    const AiSenseMask* mask = registeredSources_.Find(actor);
    return mask != nullptr ? *mask : AiSenseMask();
}

void AiPerceptionSystem::PerformSourceRegistration() noexcept {
    // UE PerformSourceRegistration: 살아 있고 감각이 있으면 등록한다.
    for (const SourceRegistration& registration : sourcesToRegister_) {
        AiSense* instance = SenseInstance(registration.sense);
        if (instance == nullptr || !IsLiveActor(*world_, registration.actor)) {
            continue;
        }

        auto mask = registeredSources_.FindOrAdd(registration.actor, AiSenseMask());
        if (!mask) {
            Log::Error(LogAiPerception,
                       "Perception source #{Slot} could not be registered ({Error})",
                       registration.actor.slot, ErrorCodeName(mask.Error()));
            continue;
        }

        instance->RegisterSource(registration.actor);
        if (AiSenseMask* stored = registeredSources_.Find(registration.actor)) {
            stored->Accept(registration.sense);
        }
    }

    sourcesToRegister_.Clear();
}

void AiPerceptionSystem::RegisterPlayingPawns(AiSenseId sense) noexcept {
    // UE RegisterAllPawnsAsSourcesForSense: World의 모든 Pawn을 등록 대기에 넣는다.
    World& world = *world_;
    if (!IsAiSystemEnabled(world)) {
        return;
    }

    world.ForEachActor([&](ObjectHandle actor) noexcept {
        if (IsLiveActor(world, actor) && IsPawn(world, actor)) {
            auto registered = RegisterSource(sense, actor);
            if (!registered) {
                Log::Error(LogAiPerception,
                           "Pawn #{Slot} could not be registered as a {Sense} source ({Error})",
                           actor.slot, SenseText(sense), ErrorCodeName(registered.Error()));
            }
        }
    });
}

void AiPerceptionSystem::OnNewPawn(ObjectHandle pawn) noexcept {
    // UE OnNewPawn.
    if (!handlePawnNotification_ || !IsAiSystemEnabled(*world_)) {
        return;
    }

    for (usize index = 0; index < senseTypes_.Size(); ++index) {
        AiSense* sense = senseTypes_[index].instance.Get();
        if (sense == nullptr) {
            continue;
        }

        if (sense->WantsNewPawnNotification()) {
            sense->OnNewPawn(pawn);
        }

        if (sense->ShouldAutoRegisterAllPawnsAsSources()) {
            auto registered = RegisterSource(static_cast<AiSenseId>(index), pawn);
            if (!registered) {
                Log::Error(LogAiPerception,
                           "Pawn #{Slot} could not be registered as a {Sense} source ({Error})",
                           pawn.slot, SenseText(static_cast<AiSenseId>(index)),
                           ErrorCodeName(registered.Error()));
            }
        }
    }
}

void AiPerceptionSystem::OnActor(void* context, World& world, const ActorNotice& notice) noexcept {
    auto& system = *static_cast<AiPerceptionSystem*>(context);
    const ObjectHandle actor = notice.actor;
    if (notice.kind == ActorNoticeKind::Started) {
        if (system.handlePawnNotification_ && IsPawn(world, actor)) {
            system.OnNewPawn(actor);
        }

        return;
    }

    if (notice.kind != ActorNoticeKind::Ending) {
        return;
    }

    // Actor 끝(UE OnPerceptionStimuliSourceEndPlay): 등록된 원천이나 대기면 뺀다.
    bool pending = false;
    for (const SourceRegistration& registration : system.sourcesToRegister_) {
        pending = pending || registration.actor == actor;
    }

    if (pending || system.registeredSources_.Find(actor) != nullptr) {
        system.UnregisterSource(actor);
    }
}

void AiPerceptionSystem::OnNoise(void* context, const ActorNoise& noise) noexcept {
    // UE MakeNoiseImpl: instigator가 없으면 noiseMaker(AI4c1 MakeNoise가 이미 채운다).
    auto& system = *static_cast<AiPerceptionSystem*>(context);
    AiSenseHearing* hearing = system.InstantiatedSense<AiSenseHearing>();
    if (hearing == nullptr || !IsAiSystemEnabled(*system.world_)) {
        return;
    }

    AiNoiseEvent event;
    event.location = noise.location;
    event.loudness = noise.loudness;
    event.maxRange = noise.maxRange;
    event.instigator = !noise.instigator.IsNull() ? noise.instigator : noise.noiseMaker;
    event.tag = noise.tag;
    event.Compile(*system.world_);
    hearing->RegisterEvent(event);
}

// --- 자극 ---

void AiPerceptionSystem::RegisterDelayedStimulus(AiPerceptionListenerId listener, float delay,
                                                 ObjectHandle instigator,
                                                 const AiStimulus& stimulus) noexcept {
    DelayedStimulus delayed;
    delayed.deliveryTime = currentTime_ + static_cast<double>(delay);
    delayed.listener = listener;
    delayed.instigator = instigator;
    delayed.stimulus = stimulus;
    auto pushed = delayedStimuli_.TryPushBack(delayed);
    if (!pushed) {
        Log::Error(LogAiPerception, "Delayed perception stimulus was dropped ({Error})",
                   ErrorCodeName(pushed.Error()));
    }
}

bool AiPerceptionSystem::DeliverDelayedStimuli(bool sort) noexcept {
    // UE DeliverDelayedStimuli: 이미 지난(배달 시각 < 지금) 앞부분을 넘긴다.
    if (delayedStimuli_.IsEmpty()) {
        return false;
    }

    if (sort) {
        algo::Sort(Span<DelayedStimulus>(delayedStimuli_.Data(), delayedStimuli_.Size()),
                   [](const DelayedStimulus& a, const DelayedStimulus& b) noexcept {
                       return a.deliveryTime < b.deliveryTime;
                   });
    }

    usize index = 0;
    while (index < delayedStimuli_.Size() && delayedStimuli_[index].deliveryTime < currentTime_) {
        const DelayedStimulus& delayed = delayedStimuli_[index];
        if (AiPerceptionListener* listener = listeners_.Find(delayed.listener)) {
            listener->RegisterStimulus(*world_, delayed.instigator, delayed.stimulus);
        }

        ++index;
    }

    if (index > 0) {
        (void)delayedStimuli_.TryRemoveAt(0, index);
    }

    return index > 0;
}

bool AiPerceptionSystem::AgeStimuli(float amount) noexcept {
    // UE AgeStimuli: listener마다 나이를 더하고 만료가 생기면 처리 표지를 둔다.
    bool tagged = false;
    World& world = *world_;
    for (auto [id, listener] : listeners_) {
        (void)id;
        auto expired = world.With<AiPerceptionComponent>(
            listener.component, [amount](AiPerceptionComponent& component) noexcept {
                return component.AgeStimuli(amount);
            });
        if (expired && expired.Value()) {
            listener.hasStimulusToProcess = true;
            tagged = true;
        }
    }

    return tagged;
}

void AiPerceptionSystem::CacheListenerLocations() noexcept {
    // UE Tick: 살아 있는 listener는 위치를 담고 죽은 listener는 뺀다.
    World& world = *world_;
    Array<AiPerceptionListenerId> dead(*allocator_);
    for (auto [id, listener] : listeners_) {
        Vec3d location = listener.cachedLocation;
        Vec3d direction = listener.cachedDirection;
        auto viewed = world.With<AiPerceptionComponent>(
            listener.component, [&](AiPerceptionComponent& component) noexcept {
                return component.LocationAndDirection(location, direction);
            });
        if (!viewed) {
            if (auto pushed = dead.TryPushBack(id); !pushed) {
                Log::Error(LogAiPerception,
                           "Dead perception listener {Id} stays registered ({Error})", id,
                           ErrorCodeName(pushed.Error()));
            }

            continue;
        }

        if (viewed.Value()) {
            listener.cachedLocation = location;
            listener.cachedDirection = direction;
        }
    }

    for (const AiPerceptionListenerId id : dead) {
        RemoveListener(id);
    }
}

void AiPerceptionSystem::ProcessListenerStimuli() noexcept {
    // UE Tick 끝: 새 자극을 가진 listener마다 ProcessStimuli. 처리 중 listener 표가 바뀔 수 있어
    // 번호를 먼저 모은다.
    World& world = *world_;
    Array<AiPerceptionListenerId> pending(*allocator_);
    for (auto [id, listener] : listeners_) {
        if (listener.hasStimulusToProcess) {
            if (auto pushed = pending.TryPushBack(id); !pushed) {
                Log::Error(LogAiPerception, "Perception stimuli of listener {Id} wait ({Error})",
                           id, ErrorCodeName(pushed.Error()));
            }
        }
    }

    for (const AiPerceptionListenerId id : pending) {
        AiPerceptionListener* listener = listeners_.Find(id);
        if (listener == nullptr) {
            continue;
        }

        listener->hasStimulusToProcess = false;
        const ObjectHandle component = listener->component;
        (void)world.With<AiPerceptionComponent>(
            component, [](AiPerceptionComponent& value) noexcept { value.ProcessStimuli(); });
    }
}

void AiPerceptionSystem::OnTick(World& world, const TickContext& context) noexcept {
    // UE UAIPerceptionSystem::Tick 순서(9.10절).
    currentTime_ = world.Clock().GameTimeSeconds();
    if (!sourcesToRegister_.IsEmpty()) {
        PerformSourceRegistration();
    }

    bool aged = false;
    if (nextStimuliAgingTick_ <= currentTime_) {
        const float late = static_cast<float>(currentTime_ - nextStimuliAgingTick_);
        aged = AgeStimuli(settings_.perceptionAgingRate + late);
        nextStimuliAgingTick_ = currentTime_ + static_cast<double>(settings_.perceptionAgingRate);
    }

    bool needsUpdate = false;
    const float deltaSeconds = static_cast<float>(context.deltaSeconds);
    for (SenseTypeEntry& entry : senseTypes_) {
        if (entry.instance && entry.instance->ProgressTime(deltaSeconds)) {
            needsUpdate = true;
        }
    }

    if (needsUpdate) {
        CacheListenerLocations();
        for (SenseTypeEntry& entry : senseTypes_) {
            if (entry.instance) {
                entry.instance->Tick();
            }
        }
    }

    const bool delivered = DeliverDelayedStimuli(needsUpdate);
    if (needsUpdate || delivered || aged) {
        ProcessListenerStimuli();
    }
}

} // namespace rocks

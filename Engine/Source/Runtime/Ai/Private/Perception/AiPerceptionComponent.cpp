#include <Ai/AiSettings.generated.h>
#include <Ai/AiSettings.h>
#include <Ai/AiSystemSwitch.h>
#include <Ai/Perception/AiPerceptionComponent.generated.h>
#include <Ai/Perception/AiPerceptionComponent.h>
#include <Ai/Perception/AiPerceptionSystem.h>
#include <Ai/Perception/AiSenseConfig.generated.h>
#include <Core/Math/MathUtility.h>
#include <Gameplay/Ai/AiController.generated.h>
#include <Gameplay/Ai/AiController.h>
#include <Gameplay/Controller.generated.h>
#include <Gameplay/Controller.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/World.h>

#include "../AiLog.h"

// AI perception component다(Docs/Design/AiRuntime 9.11절 — UE AIPerceptionComponent.cpp).
namespace rocks {

AiPerceptionComponent::AiPerceptionComponent(Allocator& allocator) noexcept
    : Component(allocator), sensesConfig(allocator), allocator_(&allocator),
      perceptualData_(allocator), stimuliToProcess_(allocator), maxActiveAge_(allocator),
      observers_(allocator) {
}

AiPerceptionComponent::~AiPerceptionComponent() noexcept = default;

AiPerceptionSystem* AiPerceptionComponent::System() const noexcept {
    return HasWorld() ? GetWorld().GetSubsystem<AiPerceptionSystem>() : nullptr;
}

AiPerceptionSystem* AiPerceptionComponent::ListeningSystem() const noexcept {
    if (!HasWorld()) {
        return nullptr;
    }

    return listenerId_ != InvalidAiPerceptionListenerId
               ? System()
               : FindActiveAiSubsystem<AiPerceptionSystem>(GetWorld());
}

TypeRegistry& AiPerceptionComponent::ConfigTypes() const noexcept {
    return GetWorld().Objects().Types();
}

Allocator& AiPerceptionComponent::ConfigAllocator() const noexcept {
    return GetWorld().Objects().ObjectAllocator();
}

AiSenseId AiPerceptionComponent::SenseIdOf(Name sense) const noexcept {
    const AiPerceptionSystem* system = System();
    return system != nullptr ? system->SenseIdOf(sense) : InvalidAiSenseId;
}

bool AiPerceptionComponent::IsAlive(ObjectHandle actor) const noexcept {
    if (actor.IsNull() || !HasWorld()) {
        return false;
    }

    auto state = GetWorld().GetActorState(actor);
    return state && state.Value() != ActorState::PendingDestroy;
}

// --- 수명 ---

Result<void> AiPerceptionComponent::OnAwake() noexcept {
    // UE OnRegister.
    World& world = GetWorld();
    const AiSettings* settings = AiSettings::Find(world);
    forgetStaleActors_ =
        settings != nullptr ? settings->forgetStaleActors : AiPerceptionDefaults::ForgetStaleActors;
    cleanedUp_ = false;
    awake_ = true;

    if (AiPerceptionSystem* system = ListeningSystem()) {
        if (auto registered = RegisterSenses(*system); !registered) {
            return registered;
        }
    } else if (IsAiSystemEnabled(world)) {
        // AI를 끈 맵에서는 등록하지 않는 것이 정상이다.
        Log::Warning(LogAiPerception, "Perception component #{Slot} found no perception system",
                     Handle().slot);
    }

    // owner가 AiController면 그 perception component로 건다(UE OnRegister AIOwner).
    const ObjectHandle self = Handle();
    auto linked = world.With<AiController>(GetOwner(), [self](AiController& controller) noexcept {
        const ObjectHandle current = controller.PerceptionComponent();
        if (current.IsNull()) {
            controller.SetPerceptionComponent(self);
        } else if (current != self) {
            Log::Warning(LogAiPerception,
                         "Perception component #{Slot} is not the perception component of its AI "
                         "controller",
                         self.slot);
        }
    });
    if (!linked) {
        Log::Info(LogAiPerception,
                  "Perception component #{Slot}: owner is not an AI controller, observe perception "
                  "notices to react",
                  self.slot);
    }

    return Result<void>::Success();
}

void AiPerceptionComponent::OnDestroy(EndPlayReason reason) noexcept {
    (void)reason;
    CleanUp();
}

void AiPerceptionComponent::CleanUp() noexcept {
    // UE CleanUp: 한 번만 잊고 listener·원천에서 뺀다.
    if (cleanedUp_) {
        return;
    }

    ForgetAll();
    if (AiPerceptionSystem* system = System()) {
        system->UnregisterListener(*this);
        const ObjectHandle body = BodyActor();
        if (!body.IsNull()) {
            system->UnregisterSource(body);
        }
    }

    cleanedUp_ = true;
}

// --- 설정 ---

Result<void> AiPerceptionComponent::SetMaxStimulusAge(AiSenseId sense, float maxAge) noexcept {
    if (sense == InvalidAiSenseId) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const usize previous = maxActiveAge_.Size();
    if (sense >= previous) {
        if (auto grown = maxActiveAge_.TryResize(static_cast<usize>(sense) + 1); !grown) {
            return grown;
        }

        for (usize index = previous; index < maxActiveAge_.Size(); ++index) {
            maxActiveAge_[index] = AiStimulus::NeverHappenedAge;
        }
    }

    maxActiveAge_[sense] = maxAge;
    return Result<void>::Success();
}

Result<void>
AiPerceptionComponent::RegisterSenseConfig(AiPerceptionSystem& system,
                                           const InstancedStruct<AiSenseConfig>& config) noexcept {
    // UE RegisterSenseConfig.
    const AiSenseId sense = system.SenseIdOfConfig(config);
    const AiSenseConfig* base = system.ConfigBase(sense, config);
    if (sense == InvalidAiSenseId || base == nullptr) {
        Log::Warning(LogAiPerception,
                     "Perception component #{Slot} has a sense config without a sense type",
                     Handle().slot);
        return Result<void>::Success();
    }

    auto instance = system.InstantiateSense(sense);
    if (!instance) {
        return Result<void>::Failure(instance.Error());
    }

    if (base->startsEnabled) {
        perceptionFilter_.Accept(sense);
    }

    return SetMaxStimulusAge(sense, base->MaxAge());
}

Result<void> AiPerceptionComponent::RegisterSenses(AiPerceptionSystem& system) noexcept {
    perceptionFilter_.Clear();
    dominantSenseId_ = system.SenseIdOf(dominantSense);
    if (sensesConfig.IsEmpty()) {
        return Result<void>::Success();
    }

    for (const InstancedStruct<AiSenseConfig>& config : sensesConfig) {
        if (auto registered = RegisterSenseConfig(system, config); !registered) {
            return registered;
        }
    }

    return system.UpdateListener(*this);
}

Result<void> AiPerceptionComponent::ApplyConfiguredSense(usize index, bool added) noexcept {
    // UE ConfigureSense의 등록 뒤 부분(9.11절·9.18절): 깨어난 뒤면 시스템에 알린다.
    AiPerceptionSystem* system = ListeningSystem();
    if (!awake_ || system == nullptr) {
        return Result<void>::Success();
    }

    // 아직 listener가 아니면(감각 없이 깨어났거나 AI가 꺼진 동안 깨어났다) 감각을 모두 건다.
    if (listenerId_ == InvalidAiPerceptionListenerId) {
        return RegisterSenses(*system);
    }

    const InstancedStruct<AiSenseConfig>& config = sensesConfig[index];
    const AiSenseId sense = system->SenseIdOfConfig(config);
    if (added) {
        if (auto registered = RegisterSenseConfig(*system, config); !registered) {
            return registered;
        }

        // 새 감각은 listener filter를 다시 읽어야 감각이 받는다.
        return system->UpdateListener(*this);
    }

    const AiSenseConfig* base = system->ConfigBase(sense, config);
    if (base != nullptr) {
        if (auto aged = SetMaxStimulusAge(sense, base->MaxAge()); !aged) {
            return aged;
        }
    }

    system->OnListenerConfigUpdated(sense, *this);
    return Result<void>::Success();
}

const AiSenseConfig* AiPerceptionComponent::SenseConfig(AiSenseId sense) const noexcept {
    const AiPerceptionSystem* system = System();
    if (system == nullptr || sense == InvalidAiSenseId) {
        return nullptr;
    }

    for (const InstancedStruct<AiSenseConfig>& config : sensesConfig) {
        if (const AiSenseConfig* base = system->ConfigBase(sense, config)) {
            return base;
        }
    }

    return nullptr;
}

void AiPerceptionComponent::RequestStimuliListenerUpdate() noexcept {
    if (AiPerceptionSystem* system = ListeningSystem()) {
        if (auto updated = system->UpdateListener(*this); !updated) {
            Log::Error(LogAiPerception,
                       "Perception component #{Slot} could not update its listener ({Error})",
                       Handle().slot, ErrorCodeName(updated.Error()));
        }
    }
}

void AiPerceptionComponent::UpdatePerceptionAllowList(AiSenseId sense, bool enable) noexcept {
    // UE UpdatePerceptionAllowList.
    if (SenseConfig(sense) == nullptr) {
        Log::Warning(LogAiPerception,
                     "Perception component #{Slot} has no config for sense {Sense}", Handle().slot,
                     sense);
        return;
    }

    if (perceptionFilter_.ShouldRespondTo(sense) != enable) {
        if (enable) {
            perceptionFilter_.Accept(sense);
        } else {
            perceptionFilter_.FilterOut(sense);
        }

        RequestStimuliListenerUpdate();
    }
}

void AiPerceptionComponent::SetSenseEnabled(Name sense, bool enable) noexcept {
    const AiSenseId id = SenseIdOf(sense);
    if (id != InvalidAiSenseId) {
        UpdatePerceptionAllowList(id, enable);
    }
}

bool AiPerceptionComponent::IsSenseEnabled(Name sense) const noexcept {
    return IsSenseEnabled(SenseIdOf(sense));
}

bool AiPerceptionComponent::IsSenseEnabled(AiSenseId sense) const noexcept {
    return sense != InvalidAiSenseId && SenseConfig(sense) != nullptr &&
           perceptionFilter_.ShouldRespondTo(sense);
}

void AiPerceptionComponent::SetDominantSense(Name sense) noexcept {
    // UE SetDominantSense.
    if (dominantSense == sense) {
        return;
    }

    dominantSense = sense;
    dominantSenseId_ = SenseIdOf(sense);
    for (auto [actor, info] : perceptualData_) {
        (void)actor;
        info.dominantSense = dominantSenseId_;
    }
}

// --- 몸·위치 ---

ObjectHandle AiPerceptionComponent::BodyActor() const noexcept {
    // UE GetBodyActor: owner가 Controller면 그 Pawn.
    const ObjectHandle owner = GetOwner();
    if (!HasWorld()) {
        return owner;
    }

    auto pawn = GetWorld().With<Controller>(
        owner, [](Controller& controller) noexcept { return controller.PawnHandle(); });
    return pawn ? pawn.Value() : owner;
}

bool AiPerceptionComponent::LocationAndDirection(Vec3d& location, Vec3d& direction) const noexcept {
    // UE GetLocationAndDirection: owner의 눈 시점.
    if (!HasWorld()) {
        return false;
    }

    Vec3d eye;
    Rotator<double> facing;
    auto viewed = GetWorld().With<Actor>(
        GetOwner(), [&](Actor& actor) noexcept { return actor.ActorEyesViewPoint(eye, facing); });
    if (!viewed || !viewed.Value()) {
        return false;
    }

    location = eye;
    direction = facing.Vector();
    return true;
}

GenericTeamId AiPerceptionComponent::TeamIdentifier() const noexcept {
    return HasWorld() ? GenericTeamId::TeamIdentifier(GetWorld(), GetOwner())
                      : GenericTeamId::NoTeam();
}

// --- 질의 ---

const AiActorPerceptionInfo* AiPerceptionComponent::ActorInfo(ObjectHandle actor) const noexcept {
    return perceptualData_.Find(actor);
}

Vec3d AiPerceptionComponent::PerceivedActorLocation(ObjectHandle actor) const noexcept {
    const AiActorPerceptionInfo* info = ActorInfo(actor);
    return info != nullptr ? info->LastStimulusLocation() : AiInvalidLocation;
}

template <class Predicate>
Result<void> AiPerceptionComponent::FilteredActors(Predicate&& predicate,
                                                   Array<ObjectHandle>& out) const noexcept {
    // UE GetFilteredActors: 죽은 대상은 빼고 다음 처리에서 지운다(9.15절 9).
    for (const auto [actor, info] : perceptualData_) {
        if (predicate(info) && IsAlive(actor)) {
            if (auto pushed = out.TryPushBack(actor); !pushed) {
                return pushed;
            }
        }
    }

    return Result<void>::Success();
}

Result<void> AiPerceptionComponent::HostileActors(Array<ObjectHandle>& out) const noexcept {
    return FilteredActors(
        [](const AiActorPerceptionInfo& info) noexcept {
            return info.isHostile && info.HasAnyKnownStimulus();
        },
        out);
}

Result<void> AiPerceptionComponent::HostileActorsBySense(Name sense,
                                                         Array<ObjectHandle>& out) const noexcept {
    const AiSenseId id = SenseIdOf(sense);
    if (id == InvalidAiSenseId) {
        Log::Warning(LogAiPerception,
                     "Perception component #{Slot}: HostileActorsBySense got an unknown sense",
                     Handle().slot);
        return Result<void>::Success();
    }

    return FilteredActors(
        [id](const AiActorPerceptionInfo& info) noexcept {
            return info.isHostile && info.HasKnownStimulusOfSense(id);
        },
        out);
}

Result<void>
AiPerceptionComponent::CurrentlyPerceivedActors(Name sense,
                                                Array<ObjectHandle>& out) const noexcept {
    const bool anySense = sense.IsNone();
    const AiSenseId id = SenseIdOf(sense);
    return FilteredActors(
        [anySense, id](const AiActorPerceptionInfo& info) noexcept {
            return anySense ? info.HasAnyCurrentStimulus() : info.IsSenseActive(id);
        },
        out);
}

Result<void> AiPerceptionComponent::KnownPerceivedActors(Name sense,
                                                         Array<ObjectHandle>& out) const noexcept {
    const bool anySense = sense.IsNone();
    const AiSenseId id = SenseIdOf(sense);
    return FilteredActors(
        [anySense, id](const AiActorPerceptionInfo& info) noexcept {
            return anySense ? info.HasAnyKnownStimulus() : info.HasKnownStimulusOfSense(id);
        },
        out);
}

const AiActorPerceptionInfo* AiPerceptionComponent::FreshestTrace(AiSenseId sense) const noexcept {
    // UE GetFreshestTrace: 나이 0을 만나면 멈춘다.
    float bestAge = AiStimulus::NeverHappenedAge;
    const AiActorPerceptionInfo* result = nullptr;
    for (const auto [actor, info] : perceptualData_) {
        if (sense >= info.lastSensedStimuli.Size()) {
            continue;
        }

        const float age = info.lastSensedStimuli[sense].Age();
        if (age < bestAge && IsAlive(actor)) {
            bestAge = age;
            result = &info;
            if (bestAge == 0.0f) {
                break;
            }
        }
    }

    return result;
}

float AiPerceptionComponent::YoungestStimulusAge(ObjectHandle actor) const noexcept {
    const AiActorPerceptionInfo* info = ActorInfo(actor);
    float smallest = AiStimulus::NeverHappenedAge;
    if (info == nullptr) {
        return smallest;
    }

    for (const AiStimulus& stimulus : info->lastSensedStimuli) {
        if (stimulus.WasSuccessfullySensed()) {
            smallest = math::Min(smallest, stimulus.Age());
        }
    }

    return smallest;
}

bool AiPerceptionComponent::HasAnyActiveStimulus(ObjectHandle actor) const noexcept {
    const AiActorPerceptionInfo* info = ActorInfo(actor);
    return info != nullptr && info->HasAnyKnownStimulus();
}

bool AiPerceptionComponent::HasAnyCurrentStimulus(ObjectHandle actor) const noexcept {
    const AiActorPerceptionInfo* info = ActorInfo(actor);
    return info != nullptr && info->HasAnyCurrentStimulus();
}

bool AiPerceptionComponent::HasActiveStimulus(ObjectHandle actor, AiSenseId sense) const noexcept {
    // UE HasActiveStimulus: 감지했고 나이가 그 감각 최대 활성 나이 안(0이면 제한 없음).
    const AiActorPerceptionInfo* info = ActorInfo(actor);
    if (info == nullptr || sense >= info->lastSensedStimuli.Size() ||
        sense >= maxActiveAge_.Size()) {
        return false;
    }

    const AiStimulus& stimulus = info->lastSensedStimuli[sense];
    const float maxAge = maxActiveAge_[sense];
    return stimulus.WasSuccessfullySensed() && stimulus.Age() < AiStimulus::NeverHappenedAge &&
           (stimulus.Age() <= maxAge || maxAge == 0.0f);
}

// --- 잊기 ---

void AiPerceptionComponent::ForgetActor(ObjectHandle actor) noexcept {
    // UE ForgetActor.
    if (perceptualData_.IsEmpty()) {
        return;
    }

    if (AiPerceptionSystem* system = System(); system != nullptr && !actor.IsNull()) {
        system->OnListenerForgetsActor(*this, actor);
    }

    if (perceptualData_.Erase(actor) && HasObservers()) {
        AiPerceptionNotice notice;
        notice.kind = AiPerceptionNoticeKind::TargetPerceptionForgotten;
        notice.target = actor;
        Notify(notice);
    }
}

void AiPerceptionComponent::ForgetAll() noexcept {
    // UE ForgetAll.
    if (perceptualData_.IsEmpty()) {
        return;
    }

    if (AiPerceptionSystem* system = System()) {
        system->OnListenerForgetsAll(*this);
    }

    if (HasObservers()) {
        Array<ObjectHandle> forgotten(*allocator_);
        for (const auto [actor, info] : perceptualData_) {
            (void)info;
            if (IsAlive(actor)) {
                if (auto pushed = forgotten.TryPushBack(actor); !pushed) {
                    Log::Error(LogAiPerception,
                               "Perception component #{Slot} skipped a forgotten notice ({Error})",
                               Handle().slot, ErrorCodeName(pushed.Error()));
                }
            }
        }

        for (const ObjectHandle actor : forgotten) {
            AiPerceptionNotice notice;
            notice.kind = AiPerceptionNoticeKind::TargetPerceptionForgotten;
            notice.target = actor;
            Notify(notice);
        }
    }

    perceptualData_.Clear();
}

void AiPerceptionComponent::RemoveDeadData() noexcept {
    // UE RemoveDeadData: 죽은 대상의 정보를 지운다.
    auto removed = perceptualData_.EraseIf(
        [this](const ObjectHandle& actor, const AiActorPerceptionInfo&) noexcept {
            return !IsAlive(actor);
        });
    (void)removed;
}

// --- 자극 ---

void AiPerceptionComponent::RegisterStimulus(ObjectHandle source,
                                             const AiStimulus& stimulus) noexcept {
    // UE RegisterStimulus: 만료 나이는 그 감각의 최대 활성 나이.
    StimulusToProcess entry;
    entry.source = source;
    entry.stimulus = stimulus;
    if (stimulus.type < maxActiveAge_.Size()) {
        entry.stimulus.SetExpirationAge(maxActiveAge_[stimulus.type]);
    } else {
        Log::Error(
            LogAiPerception,
            "Perception component #{Slot} got a stimulus of sense {Sense} it has no config for",
            Handle().slot, stimulus.type);
    }

    if (auto pushed = stimuliToProcess_.TryPushBack(entry); !pushed) {
        Log::Error(LogAiPerception, "Perception component #{Slot} dropped a stimulus ({Error})",
                   Handle().slot, ErrorCodeName(pushed.Error()));
    }
}

bool AiPerceptionComponent::ConditionallyStoreSuccessfulStimulus(
    AiStimulus& store, const AiStimulus& stimulus) noexcept {
    // UE: 더 어리거나 강하면 바꾼다. 바뀜으로 보지 않는다.
    if (stimulus.Age() <= store.Age() || store.strength < stimulus.strength) {
        store = stimulus;
    }

    return false;
}

void AiPerceptionComponent::ProcessStimuli() noexcept {
    // UE ProcessStimuli(9.11절).
    if (stimuliToProcess_.IsEmpty()) {
        Log::Warning(LogAiPerception,
                     "Perception component #{Slot}: ProcessStimuli called without any stimuli",
                     Handle().slot);
        return;
    }

    AiPerceptionSystem* system = System();
    const usize senseCount = system != nullptr ? system->SenseTypeCount() : 0;
    World& world = GetWorld();
    const ObjectHandle owner = GetOwner();
    Array<StimulusToProcess> processing = Move(stimuliToProcess_);
    stimuliToProcess_ = Array<StimulusToProcess>(*allocator_);
    Array<ObjectHandle> updated(*allocator_);
    Array<ObjectHandle> toForget(*allocator_);
    Array<ObjectHandle> toRemove(*allocator_);
    const bool observed = HasObservers();

    auto note = [this](Array<ObjectHandle>& list, ObjectHandle actor, bool unique) noexcept {
        if (unique) {
            for (const ObjectHandle existing : list) {
                if (existing == actor) {
                    return;
                }
            }
        }

        if (auto pushed = list.TryPushBack(actor); !pushed) {
            Log::Error(LogAiPerception, "Perception component #{Slot} lost an update ({Error})",
                       Handle().slot, ErrorCodeName(pushed.Error()));
        }
    };

    for (const StimulusToProcess& sourced : processing) {
        const ObjectHandle source = sourced.source;
        const AiStimulus& stimulus = sourced.stimulus;
        AiActorPerceptionInfo* info = perceptualData_.Find(source);
        if (info == nullptr) {
            // 새 대상은 성공 자극이고 살아 있을 때만 만든다.
            if (!stimulus.WasSuccessfullySensed() || !IsAlive(source)) {
                continue;
            }

            AiActorPerceptionInfo fresh(*allocator_);
            fresh.target = source;
            fresh.dominantSense = dominantSenseId_;
            const TeamAttitude attitude = GenericTeamId::Attitude(world, owner, source);
            fresh.isHostile = attitude == TeamAttitude::Hostile;
            fresh.isFriendly = !fresh.isHostile && attitude == TeamAttitude::Friendly;
            if (auto sized = fresh.lastSensedStimuli.TryResize(senseCount); !sized) {
                Log::Error(LogAiPerception, "Perception component #{Slot} lost a target ({Error})",
                           Handle().slot, ErrorCodeName(sized.Error()));
                continue;
            }

            if (auto inserted = perceptualData_.Insert(source, Move(fresh)); !inserted) {
                Log::Error(LogAiPerception, "Perception component #{Slot} lost a target ({Error})",
                           Handle().slot, ErrorCodeName(inserted.Error()));
                continue;
            }

            info = perceptualData_.Find(source);
        }

        if (stimulus.type == InvalidAiSenseId) {
            continue;
        }

        if (info->lastSensedStimuli.Size() <= stimulus.type) {
            if (auto grown =
                    info->lastSensedStimuli.TryResize(static_cast<usize>(stimulus.type) + 1);
                !grown) {
                Log::Error(LogAiPerception,
                           "Perception component #{Slot} dropped a stimulus ({Error})",
                           Handle().slot, ErrorCodeName(grown.Error()));
                continue;
            }
        }

        AiStimulus& store = info->lastSensedStimuli[stimulus.type];
        const bool infoUpdated = !stimulus.WantsToNotifyOnlyOnPerceptionChange() ||
                                 stimulus.WasSuccessfullySensed() != store.WasSuccessfullySensed();
        bool requiresUpdate = infoUpdated;
        if (stimulus.WasSuccessfullySensed()) {
            requiresUpdate =
                ConditionallyStoreSuccessfulStimulus(store, stimulus) || requiresUpdate;
        } else if (!store.IsExpired()) {
            if (infoUpdated) {
                store.MarkNoLongerSensed();
                store.SetStimulusAge(0.0f);
            }
        } else {
            HandleExpiredStimulus(store);
            if (forgetStaleActors_ && !info->HasAnyCurrentStimulus() && IsAlive(info->target)) {
                note(toForget, info->target, true);
            }
        }

        if (!requiresUpdate) {
            continue;
        }

        if (!IsAlive(source)) {
            note(toRemove, source, true);
        } else {
            note(updated, source, true);
            if (observed) {
                AiPerceptionNotice notice;
                notice.kind = AiPerceptionNoticeKind::TargetPerceptionUpdated;
                notice.target = source;
                notice.stimulus = &store;
                Notify(notice);
            }
        }

        if (observed) {
            // 앞 통지의 관찰자가 handle로 component를 빌려 잊기를 불렀을 수 있으므로 다시 찾는다
            // (9.11절 — UE는 같은 자리에서 지워진 원소를 볼 수 있다).
            const AiActorPerceptionInfo* current = perceptualData_.Find(source);
            if (current == nullptr || current->lastSensedStimuli.Size() <= stimulus.type) {
                continue;
            }

            AiPerceptionNotice notice;
            notice.kind = AiPerceptionNoticeKind::TargetPerceptionInfoUpdated;
            notice.target = current->target;
            notice.stimulus = &current->lastSensedStimuli[stimulus.type];
            Notify(notice);
        }
    }

    if (!updated.IsEmpty()) {
        const Span<const ObjectHandle> actors(updated.Data(), updated.Size());
        (void)world.With<AiController>(owner, [actors](AiController& controller) noexcept {
            controller.ActorsPerceptionUpdated(actors);
        });
        if (HasObservers()) {
            AiPerceptionNotice notice;
            notice.kind = AiPerceptionNoticeKind::PerceptionUpdated;
            notice.updatedActors = actors;
            Notify(notice);
        }
    }

    for (const ObjectHandle actor : toForget) {
        ForgetActor(actor);
    }

    for (const ObjectHandle actor : toRemove) {
        (void)perceptualData_.Erase(actor);
    }

    RemoveDeadData();
}

bool AiPerceptionComponent::AgeStimuli(float rate) noexcept {
    // UE AgeStimuli: 만료된 활성(또는 변화만 알리는) 자극을 만료 자극으로 다시 넣는다.
    bool expired = false;
    for (auto [actor, info] : perceptualData_) {
        (void)actor;
        for (AiStimulus& stimulus : info.lastSensedStimuli) {
            if (!stimulus.AgeStimulus(rate) &&
                (stimulus.IsActive() || stimulus.WantsToNotifyOnlyOnPerceptionChange()) &&
                !stimulus.IsExpired() && IsAlive(info.target)) {
                stimulus.MarkExpired();
                RegisterStimulus(info.target, stimulus);
                expired = true;
            }
        }
    }

    // 죽은 대상은 aging이 지운다(다음 자극이 없어도 정보·메모리가 남지 않는다 — 9.11절).
    RemoveDeadData();
    return expired;
}

// --- 관찰자 ---

Result<AiPerceptionObserverHandle>
AiPerceptionComponent::AddObserver(const void* owner, AiPerceptionObserver observer) noexcept {
    if (!observer.IsBound()) {
        return Result<AiPerceptionObserverHandle>::Failure(ErrorCode::InvalidArgument);
    }

    auto entry = UniquePtr<ObserverEntry>::TryMake(*allocator_);
    if (!entry) {
        return Result<AiPerceptionObserverHandle>::Failure(entry.Error());
    }

    entry.Value()->handle = nextObserverHandle_++;
    entry.Value()->owner = owner;
    entry.Value()->observer = Move(observer);
    const AiPerceptionObserverHandle handle = entry.Value()->handle;
    if (auto pushed = observers_.TryPushBack(Move(entry.Value())); !pushed) {
        return Result<AiPerceptionObserverHandle>::Failure(pushed.Error());
    }

    return Result<AiPerceptionObserverHandle>::Success(handle);
}

void AiPerceptionComponent::RemoveObserver(AiPerceptionObserverHandle handle) noexcept {
    for (UniquePtr<ObserverEntry>& entry : observers_) {
        if (entry->handle == handle) {
            entry->removed = true;
            pendingObserverRemoval_ = true;
        }
    }

    if (notifyDepth_ == 0 && pendingObserverRemoval_) {
        SweepRemovedObservers();
    }
}

void AiPerceptionComponent::RemoveObserversFrom(const void* owner) noexcept {
    for (UniquePtr<ObserverEntry>& entry : observers_) {
        if (entry->owner == owner) {
            entry->removed = true;
            pendingObserverRemoval_ = true;
        }
    }

    if (notifyDepth_ == 0 && pendingObserverRemoval_) {
        SweepRemovedObservers();
    }
}

bool AiPerceptionComponent::HasObservers() const noexcept {
    for (const UniquePtr<ObserverEntry>& entry : observers_) {
        if (!entry->removed) {
            return true;
        }
    }

    return false;
}

void AiPerceptionComponent::Notify(const AiPerceptionNotice& notice) noexcept {
    ++notifyDepth_;
    // 통지 중 더한 관찰자는 이번 통지에서 부르지 않는다(시작 때 수까지만).
    const usize count = observers_.Size();
    for (usize index = 0; index < count && index < observers_.Size(); ++index) {
        ObserverEntry& entry = *observers_[index];
        if (entry.removed) {
            continue;
        }

        if (!entry.observer.IsBound()) {
            entry.removed = true;
            pendingObserverRemoval_ = true;
            continue;
        }

        entry.observer.Execute(*this, notice);
    }

    --notifyDepth_;
    if (notifyDepth_ == 0 && pendingObserverRemoval_) {
        SweepRemovedObservers();
    }
}

void AiPerceptionComponent::SweepRemovedObservers() noexcept {
    pendingObserverRemoval_ = false;
    for (usize index = 0; index < observers_.Size();) {
        if (observers_[index]->removed) {
            (void)observers_.TryRemoveAt(index);
        } else {
            ++index;
        }
    }
}

} // namespace rocks

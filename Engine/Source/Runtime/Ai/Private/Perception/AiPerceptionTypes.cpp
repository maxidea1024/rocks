#include <Ai/Perception/AiActorPerceptionInfo.h>
#include <Ai/Perception/AiPerceptionComponent.generated.h>
#include <Ai/Perception/AiPerceptionComponent.h>
#include <Ai/Perception/AiPerceptionListener.h>
#include <Ai/Perception/AiPerceptionSystem.h>
#include <Ai/Perception/AiSense.h>
#include <Ai/Perception/AiSenseAffiliationFilter.generated.h>
#include <Ai/Perception/AiSenseAffiliationFilter.h>
#include <Ai/Perception/AiStimulus.h>
#include <Core/Math/MathUtility.h>
#include <Gameplay/Ai/IGenericTeamAgent.generated.h>
#include <Gameplay/Ai/IGenericTeamAgent.h>
#include <Gameplay/Controller.generated.h>
#include <Gameplay/Controller.h>
#include <Object/Interface.h>
#include <World/Actor.generated.h>
#include <World/World.h>

#include "../AiLog.h"

// perception 공용 형식이다(Docs/Design/AiRuntime 9.8·9.9절 — UE AIPerceptionTypes.cpp·AISense.cpp).
namespace rocks {

// --- AiStimulus ---

AiStimulus::AiStimulus(const AiSense& sense, float stimulusStrength, const Vec3d& stimulus,
                       const Vec3d& receiver, SensingResult result, Name stimulusTag) noexcept
    : age(0.0f), expirationAge(NeverHappenedAge),
      strength(result == SensingResult::Succeeded ? stimulusStrength : -1.0f),
      stimulusLocation(stimulus), receiverLocation(receiver), tag(stimulusTag),
      type(sense.SenseId()),
      wantsNotifyOnlyOnValueChange(sense.WantsUpdateOnlyOnPerceptionValueChange()),
      successfullySensed(result == SensingResult::Succeeded), expired(false) {
}

// --- AiSenseAffiliationFilter ---

uint8 AiSenseAffiliationFilter::DetectAllFlags() noexcept {
    return static_cast<uint8>((1u << static_cast<uint32>(TeamAttitude::Hostile)) |
                              (1u << static_cast<uint32>(TeamAttitude::Neutral)) |
                              (1u << static_cast<uint32>(TeamAttitude::Friendly)));
}

uint8 AiSenseAffiliationFilter::Flags() const noexcept {
    uint32 flags = 0;
    if (detectEnemies) {
        flags |= 1u << static_cast<uint32>(TeamAttitude::Hostile);
    }

    if (detectNeutrals) {
        flags |= 1u << static_cast<uint32>(TeamAttitude::Neutral);
    }

    if (detectFriendlies) {
        flags |= 1u << static_cast<uint32>(TeamAttitude::Friendly);
    }

    return static_cast<uint8>(flags);
}

bool AiSenseAffiliationFilter::ShouldSenseTeam(GenericTeamId a, GenericTeamId b,
                                               uint8 flags) noexcept {
    if (flags == DetectAllFlags()) {
        return true;
    }

    const uint32 attitude = static_cast<uint32>(GenericTeamId::Attitude(a, b));
    return (flags & (1u << attitude)) != 0;
}

bool AiSenseAffiliationFilter::ShouldSenseTeam(World& world, ObjectHandle teamAgent,
                                               ObjectHandle target, uint8 flags) noexcept {
    if (flags == DetectAllFlags()) {
        return true;
    }

    // agent가 아니면 GenericTeamId::Attitude가 Neutral이다(UE TeamAgent == nullptr → Neutral bit).
    const uint32 attitude = static_cast<uint32>(GenericTeamId::Attitude(world, teamAgent, target));
    return (flags & (1u << attitude)) != 0;
}

// --- AiPerceptionListener ---

ObjectHandle AiPerceptionListener::BodyActor(World& world) const noexcept {
    // UE GetBodyActor: owner가 Controller면 그 Pawn, 아니면 owner.
    auto pawn = world.With<Controller>(
        owner, [](Controller& value) noexcept { return value.PawnHandle(); });
    return pawn ? pawn.Value() : owner;
}

ObjectHandle AiPerceptionListener::TeamAgent(World& world) const noexcept {
    // UE GetTeamAgent: owner가 agent면 owner, 아니면 body.
    auto borrow = world.Resolve<Object>(owner);
    if (borrow) {
        auto agent = ObjectCast<IGenericTeamAgent>(borrow.Value());
        if (agent && agent.Value() != nullptr) {
            return owner;
        }
    }

    return BodyActor(world);
}

void AiPerceptionListener::RegisterStimulus(World& world, ObjectHandle source,
                                            const AiStimulus& stimulus) noexcept {
    auto registered =
        world.With<AiPerceptionComponent>(component, [&](AiPerceptionComponent& value) noexcept {
            value.RegisterStimulus(source, stimulus);
        });
    if (registered) {
        hasStimulusToProcess = true;
    }
}

// --- AiActorPerceptionInfo ---

Vec3d AiActorPerceptionInfo::LastStimulusLocation(float* age) const noexcept {
    // UE GetLastStimulusLocation: 감지 중인 자극을 먼저, 그다음 가장 어린 것, 우세 감각이 감지
    // 중이면 그것에서 멈춘다.
    Vec3d location = AiInvalidLocation;
    float bestAge = AiStimulus::NeverHappenedAge;
    bool bestSensed = false;
    for (usize sense = 0; sense < lastSensedStimuli.Size(); ++sense) {
        const AiStimulus& stimulus = lastSensedStimuli[sense];
        const float stimulusAge = stimulus.Age();
        const bool sensed = stimulus.WasSuccessfullySensed();
        const bool dominant = sense == dominantSense && sensed;
        if (stimulusAge >= 0.0f && (stimulusAge < bestAge || (!bestSensed && sensed) || dominant)) {
            bestAge = stimulusAge;
            location = stimulus.stimulusLocation;
            bestSensed = sensed;
            if (dominant) {
                break;
            }
        }
    }

    if (age != nullptr) {
        *age = bestAge;
    }

    return location;
}

bool AiActorPerceptionInfo::HasAnyKnownStimulus() const noexcept {
    for (const AiStimulus& stimulus : lastSensedStimuli) {
        if (stimulus.IsValid() && (stimulus.WasSuccessfullySensed() || !stimulus.IsExpired())) {
            return true;
        }
    }

    return false;
}

bool AiActorPerceptionInfo::HasAnyCurrentStimulus() const noexcept {
    for (const AiStimulus& stimulus : lastSensedStimuli) {
        if (stimulus.IsValid() && stimulus.WasSuccessfullySensed() && !stimulus.IsExpired()) {
            return true;
        }
    }

    return false;
}

bool AiActorPerceptionInfo::HasKnownStimulusOfSense(AiSenseId sense) const noexcept {
    return sense < lastSensedStimuli.Size() && lastSensedStimuli[sense].IsValid() &&
           !lastSensedStimuli[sense].IsExpired();
}

Vec3d AiActorPerceptionInfo::StimulusLocation(AiSenseId sense) const noexcept {
    return HasKnownStimulusOfSense(sense) ? lastSensedStimuli[sense].stimulusLocation
                                          : AiInvalidLocation;
}

Vec3d AiActorPerceptionInfo::ReceiverLocation(AiSenseId sense) const noexcept {
    return HasKnownStimulusOfSense(sense) ? lastSensedStimuli[sense].receiverLocation
                                          : AiInvalidLocation;
}

bool AiActorPerceptionInfo::IsSenseActive(AiSenseId sense) const noexcept {
    return sense < lastSensedStimuli.Size() && lastSensedStimuli[sense].IsActive();
}

void AiActorPerceptionInfo::Merge(const AiActorPerceptionInfo& other) noexcept {
    const usize count = math::Min(lastSensedStimuli.Size(), other.lastSensedStimuli.Size());
    for (usize index = 0; index < count; ++index) {
        if (lastSensedStimuli[index].Age() > other.lastSensedStimuli[index].Age()) {
            lastSensedStimuli[index] = other.lastSensedStimuli[index];
        }
    }
}

// --- AiSense ---

void AiSense::OnNewPawn(ObjectHandle pawn) noexcept {
    (void)pawn;
    if (WantsNewPawnNotification()) {
        Log::Warning(LogAiPerception,
                     "{Sense} wants new pawn notifications but does not override OnNewPawn",
                     SenseName());
    }
}

StringView AiSense::SenseName() const noexcept {
    return system_->SenseText(senseId_);
}

World& AiSense::GetWorld() const noexcept {
    return system_->GetWorld();
}

} // namespace rocks

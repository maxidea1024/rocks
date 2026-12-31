#include <Ai/AiSystemSwitch.h>
#include <Ai/Perception/AiPerceptionComponent.generated.h>
#include <Ai/Perception/AiPerceptionComponent.h>
#include <Ai/Perception/AiPerceptionSystem.h>
#include <Ai/Perception/AiSenseConfigHearing.generated.h>
#include <Ai/Perception/AiSenseConfigHearing.h>
#include <Ai/Perception/AiSenseConfigTouch.generated.h>
#include <Ai/Perception/AiSenseConfigTouch.h>
#include <Ai/Perception/AiSenseDamage.h>
#include <Ai/Perception/AiSenseHearing.h>
#include <Ai/Perception/AiSensePrediction.h>
#include <Ai/Perception/AiSenseTeam.h>
#include <Ai/Perception/AiSenseTouch.h>
#include <Core/Math/MathUtility.h>
#include <Gameplay/Ai/IAiPerceptionListener.generated.h>
#include <Gameplay/Ai/IAiPerceptionListener.h>
#include <Gameplay/Pawn.generated.h>
#include <Gameplay/Pawn.h>
#include <Object/Interface.h>
#include <World/Actor.generated.h>
#include <World/World.h>

#include "../AiLog.h"

// 사건 감각 다섯이다(Docs/Design/AiRuntime 9.13절 — UE
// AISense_Hearing·Damage·Touch·Team·Prediction).
namespace rocks {

namespace {

// object가 IAiPerceptionListener면 그 perception component다(아니면 null).
ObjectHandle PerceptionComponentOf(World& world, ObjectHandle object) noexcept {
    if (object.IsNull()) {
        return {};
    }

    auto borrow = world.Resolve<Object>(object);
    if (!borrow) {
        return {};
    }

    auto listener = ObjectCast<IAiPerceptionListener>(borrow.Value());
    if (!listener || listener.Value() == nullptr) {
        return {};
    }

    return listener.Value()->PerceptionComponent();
}

// actor(또는 Pawn이면 그 Controller)의 perception listener다(UE Get*AsPerceptionListener).
// listener가 actor 자신이거나 Pawn의 Controller이고, 그 component가 시스템에 등록됐을 때만 찾는다.
AiPerceptionListener* EventListenerOf(AiPerceptionSystem& system, ObjectHandle actor,
                                      bool allowPawnController) noexcept {
    World& world = system.GetWorld();
    ObjectHandle perception = PerceptionComponentOf(world, actor);
    if (perception.IsNull() && allowPawnController) {
        auto controller =
            world.With<Pawn>(actor, [](Pawn& pawn) noexcept { return pawn.ControllerHandle(); });
        if (controller) {
            perception = PerceptionComponentOf(world, controller.Value());
        }
    }

    if (perception.IsNull()) {
        return nullptr;
    }

    auto id = world.With<AiPerceptionComponent>(
        perception,
        [](AiPerceptionComponent& component) noexcept { return component.ListenerId(); });
    return id ? system.FindListener(id.Value()) : nullptr;
}

// 사건 목록에 넣는다(할당 실패는 Error 로그 — 사건 하나를 잃는다).
template <class Event>
bool PushSenseEvent(Array<Event>& events, const Event& event, StringView sense) noexcept {
    if (auto pushed = events.TryPushBack(event); !pushed) {
        Log::Error(LogAiPerception, "{Sense} event was dropped ({Error})", sense,
                   ErrorCodeName(pushed.Error()));
        return false;
    }

    return true;
}

AiPerceptionSystem* PerceptionSystemOf(World& world) noexcept {
    return FindActiveAiSubsystem<AiPerceptionSystem>(world);
}

} // namespace

// --- 사건 ---

void AiNoiseEvent::Compile(World& world) noexcept {
    // UE FAINoiseEvent::Compile.
    teamId = GenericTeamId::TeamIdentifier(world, instigator);
    if (!IsValidAiLocation(location) && !instigator.IsNull()) {
        auto at = world.With<Actor>(instigator,
                                    [](Actor& actor) noexcept { return actor.ActorLocation(); });
        if (at) {
            location = at.Value();
        }
    }
}

void AiDamageEvent::Compile(World& world) noexcept {
    // UE FAIDamageEvent::Compile.
    if (damagedActor.IsNull()) {
        return;
    }

    const bool hitValid = IsValidAiLocation(hitLocation);
    const bool locationValid = IsValidAiLocation(location);
    if (hitValid != locationValid) {
        if (hitValid) {
            location = hitLocation;
        } else {
            hitLocation = location;
        }
    } else if (!hitValid) {
        auto at = world.With<Actor>(damagedActor,
                                    [](Actor& actor) noexcept { return actor.ActorLocation(); });
        if (at) {
            location = at.Value();
            hitLocation = at.Value();
        }
    }
}

AiTeamStimulusEvent AiTeamStimulusEvent::Make(World& world, ObjectHandle broadcaster,
                                              ObjectHandle enemy, const Vec3d& lastKnownLocation,
                                              float range, float informationAge,
                                              float strength) noexcept {
    // UE FAITeamStimulusEvent 생성자: broadcaster 위치·team을 담는다.
    AiTeamStimulusEvent event;
    event.lastKnownLocation = lastKnownLocation;
    event.rangeSq = range * range;
    event.informationAge = informationAge;
    event.strength = strength;
    event.broadcaster = broadcaster;
    event.enemy = enemy;
    auto at =
        world.With<Actor>(broadcaster, [](Actor& actor) noexcept { return actor.ActorLocation(); });
    event.broadcastLocation = at ? at.Value() : AiInvalidLocation;
    event.teamId = GenericTeamId::TeamIdentifier(world, broadcaster);
    return event;
}

// --- hearing ---

AiSenseHearing::AiSenseHearing(AiPerceptionSystem& system, AiSenseId id) noexcept
    : AiSense(system, id), events_(system.GetAllocator()), digests_(system.GetAllocator()) {
}

void AiSenseHearing::RegisterEvent(const AiNoiseEvent& event) noexcept {
    if (PushSenseEvent(events_, event, SenseTypeName)) {
        RequestImmediateUpdate();
    }
}

void AiSenseHearing::ReportNoiseEvent(World& world, const Vec3d& location, float loudness,
                                      ObjectHandle instigator, float maxRange, Name tag) noexcept {
    AiPerceptionSystem* system = PerceptionSystemOf(world);
    AiSenseHearing* hearing =
        system != nullptr ? system->InstantiatedSense<AiSenseHearing>() : nullptr;
    if (hearing == nullptr) {
        return;
    }

    AiNoiseEvent event;
    event.location = location;
    event.loudness = loudness;
    event.maxRange = maxRange;
    event.instigator = instigator;
    event.tag = tag;
    event.Compile(world);
    hearing->RegisterEvent(event);
}

void AiSenseHearing::StoreDigest(const AiPerceptionListener& listener,
                                 const AiPerceptionComponent& component) noexcept {
    const AiSenseConfigHearing* config = component.SenseConfig<AiSenseConfigHearing>();
    if (config == nullptr) {
        Log::Error(LogAiPerception, "Hearing listener {Id} has no hearing config", listener.id);
        return;
    }

    Digest digest;
    digest.hearingRangeSq = config->hearingRange * config->hearingRange;
    digest.affiliationFlags = config->detectionByAffiliation.Flags();
    if (auto stored = digests_.InsertOrAssign(listener.id, digest); !stored) {
        Log::Error(LogAiPerception, "Hearing listener {Id} could not be stored ({Error})",
                   listener.id, ErrorCodeName(stored.Error()));
    }
}

void AiSenseHearing::OnNewListener(const AiPerceptionListener& listener,
                                   const AiPerceptionComponent& component) noexcept {
    StoreDigest(listener, component);
}

void AiSenseHearing::OnListenerUpdate(const AiPerceptionListener& listener,
                                      const AiPerceptionComponent& component) noexcept {
    if (listener.HasSense(SenseId())) {
        StoreDigest(listener, component);
    } else {
        (void)digests_.Erase(listener.id);
    }
}

void AiSenseHearing::OnListenerRemoved(const AiPerceptionListener& listener) noexcept {
    (void)digests_.Erase(listener.id);
}

float AiSenseHearing::Update() noexcept {
    // UE UAISense_Hearing::Update.
    AiPerceptionSystem& system = System();
    const float speedOfSoundSq = system.HearingSpeedOfSoundSq();
    const float delayScale = speedOfSoundSq > 0.0f ? 1.0f / speedOfSoundSq : 0.0f;
    system.ForEachListener([&](AiPerceptionListener& listener) noexcept {
        if (!listener.HasSense(SenseId())) {
            return;
        }

        const Digest* digest = digests_.Find(listener.id);
        if (digest == nullptr) {
            return;
        }

        for (const AiNoiseEvent& event : events_) {
            const float loudness = math::Max(0.0f, event.loudness);
            const double distanceSq = DistanceSquared(event.location, listener.cachedLocation);
            if (distanceSq > static_cast<double>(digest->hearingRangeSq * loudness * loudness)) {
                continue;
            }

            const double maxRange = static_cast<double>(event.maxRange * loudness);
            if (event.maxRange > 0.0f && distanceSq > maxRange * maxRange) {
                continue;
            }

            if (!AiSenseAffiliationFilter::ShouldSenseTeam(listener.teamId, event.teamId,
                                                           digest->affiliationFlags)) {
                continue;
            }

            const float delay =
                static_cast<float>(math::Sqrt(distanceSq * static_cast<double>(delayScale)));
            system.RegisterDelayedStimulus(
                listener.id, delay, event.instigator,
                AiStimulus(*this, loudness, event.location, listener.cachedLocation,
                           AiStimulus::SensingResult::Succeeded, event.tag));
        }
    });
    events_.Clear();
    return SuspendNextUpdate;
}

// --- damage ---

AiSenseDamage::AiSenseDamage(AiPerceptionSystem& system, AiSenseId id) noexcept
    : AiSense(system, id), events_(system.GetAllocator()) {
}

void AiSenseDamage::RegisterEvent(const AiDamageEvent& event) noexcept {
    if (event.IsValid() && PushSenseEvent(events_, event, SenseTypeName)) {
        RequestImmediateUpdate();
    }
}

void AiSenseDamage::ReportDamageEvent(World& world, ObjectHandle damagedActor,
                                      ObjectHandle instigator, float amount, const Vec3d& location,
                                      const Vec3d& hitLocation, Name tag) noexcept {
    AiPerceptionSystem* system = PerceptionSystemOf(world);
    AiSenseDamage* damage =
        system != nullptr ? system->InstantiatedSense<AiSenseDamage>() : nullptr;
    if (damage == nullptr) {
        return;
    }

    AiDamageEvent event;
    event.amount = amount;
    event.location = location;
    event.hitLocation = hitLocation;
    event.damagedActor = damagedActor;
    event.instigator = instigator;
    event.tag = tag;
    event.Compile(world);
    damage->RegisterEvent(event);
}

float AiSenseDamage::Update() noexcept {
    // UE UAISense_Damage::Update: 맞은 쪽 listener에 원천 = instigator 자극.
    AiPerceptionSystem& system = System();
    for (const AiDamageEvent& event : events_) {
        AiPerceptionListener* listener = EventListenerOf(system, event.damagedActor, true);
        if (listener != nullptr && listener->HasSense(SenseId())) {
            listener->RegisterStimulus(GetWorld(), event.instigator,
                                       AiStimulus(*this, event.amount, event.location,
                                                  event.hitLocation,
                                                  AiStimulus::SensingResult::Succeeded, event.tag));
        }
    }

    events_.Clear();
    return SuspendNextUpdate;
}

// --- touch ---

AiSenseTouch::AiSenseTouch(AiPerceptionSystem& system, AiSenseId id) noexcept
    : AiSense(system, id), events_(system.GetAllocator()),
      affiliationFlags_(system.GetAllocator()) {
}

void AiSenseTouch::RegisterEvent(const AiTouchEvent& event) noexcept {
    if (PushSenseEvent(events_, event, SenseTypeName)) {
        RequestImmediateUpdate();
    }
}

void AiSenseTouch::ReportTouchEvent(World& world, ObjectHandle touchReceiver,
                                    ObjectHandle otherActor, const Vec3d& location) noexcept {
    AiPerceptionSystem* system = PerceptionSystemOf(world);
    AiSenseTouch* touch = system != nullptr ? system->InstantiatedSense<AiSenseTouch>() : nullptr;
    if (touch == nullptr) {
        return;
    }

    AiTouchEvent event;
    event.location = location;
    event.touchReceiver = touchReceiver;
    event.otherActor = otherActor;
    event.teamId = GenericTeamId::TeamIdentifier(world, otherActor);
    touch->RegisterEvent(event);
}

void AiSenseTouch::StoreDigest(const AiPerceptionListener& listener,
                               const AiPerceptionComponent& component) noexcept {
    const AiSenseConfigTouch* config = component.SenseConfig<AiSenseConfigTouch>();
    if (config == nullptr) {
        Log::Error(LogAiPerception, "Touch listener {Id} has no touch config", listener.id);
        return;
    }

    if (auto stored =
            affiliationFlags_.InsertOrAssign(listener.id, config->detectionByAffiliation.Flags());
        !stored) {
        Log::Error(LogAiPerception, "Touch listener {Id} could not be stored ({Error})",
                   listener.id, ErrorCodeName(stored.Error()));
    }
}

void AiSenseTouch::OnNewListener(const AiPerceptionListener& listener,
                                 const AiPerceptionComponent& component) noexcept {
    StoreDigest(listener, component);
}

void AiSenseTouch::OnListenerUpdate(const AiPerceptionListener& listener,
                                    const AiPerceptionComponent& component) noexcept {
    if (listener.HasSense(SenseId())) {
        StoreDigest(listener, component);
    } else {
        (void)affiliationFlags_.Erase(listener.id);
    }
}

void AiSenseTouch::OnListenerRemoved(const AiPerceptionListener& listener) noexcept {
    (void)affiliationFlags_.Erase(listener.id);
}

float AiSenseTouch::Update() noexcept {
    // UE UAISense_Touch::Update: 닿은 쪽 listener에 소속이 맞으면 원천 = other 자극.
    AiPerceptionSystem& system = System();
    for (const AiTouchEvent& event : events_) {
        if (event.touchReceiver.IsNull() || event.otherActor.IsNull()) {
            continue;
        }

        AiPerceptionListener* listener = EventListenerOf(system, event.touchReceiver, true);
        if (listener == nullptr || !listener->HasSense(SenseId())) {
            continue;
        }

        const uint8* flags = affiliationFlags_.Find(listener->id);
        if (flags != nullptr &&
            !AiSenseAffiliationFilter::ShouldSenseTeam(listener->teamId, event.teamId, *flags)) {
            continue;
        }

        listener->RegisterStimulus(GetWorld(), event.otherActor,
                                   AiStimulus(*this, 1.0f, event.location, event.location));
    }

    events_.Clear();
    return SuspendNextUpdate;
}

// --- team ---

AiSenseTeam::AiSenseTeam(AiPerceptionSystem& system, AiSenseId id) noexcept
    : AiSense(system, id), events_(system.GetAllocator()) {
}

void AiSenseTeam::RegisterEvent(const AiTeamStimulusEvent& event) noexcept {
    if (PushSenseEvent(events_, event, SenseTypeName)) {
        RequestImmediateUpdate();
    }
}

void AiSenseTeam::ReportTeamEvent(World& world, const AiTeamStimulusEvent& event) noexcept {
    AiPerceptionSystem* system = PerceptionSystemOf(world);
    AiSenseTeam* team = system != nullptr ? system->InstantiatedSense<AiSenseTeam>() : nullptr;
    if (team != nullptr) {
        team->RegisterEvent(event);
    }
}

float AiSenseTeam::Update() noexcept {
    // UE UAISense_Team::Update: 같은 team이고 broadcaster에서 범위 안인 listener.
    AiPerceptionSystem& system = System();
    system.ForEachListener([&](AiPerceptionListener& listener) noexcept {
        if (!listener.HasSense(SenseId())) {
            return;
        }

        for (const AiTeamStimulusEvent& event : events_) {
            if (listener.teamId != event.teamId ||
                DistanceSquared(event.broadcastLocation, listener.cachedLocation) >
                    static_cast<double>(event.rangeSq)) {
                continue;
            }

            listener.RegisterStimulus(
                GetWorld(), event.enemy,
                AiStimulus(*this, event.strength, event.lastKnownLocation, event.broadcastLocation)
                    .SetStimulusAge(event.informationAge));
        }
    });
    events_.Clear();
    return SuspendNextUpdate;
}

// --- prediction ---

AiSensePrediction::AiSensePrediction(AiPerceptionSystem& system, AiSenseId id) noexcept
    : AiSense(system, id), events_(system.GetAllocator()) {
}

void AiSensePrediction::RegisterEvent(const AiPredictionEvent& event) noexcept {
    if (PushSenseEvent(events_, event, SenseTypeName)) {
        RequestImmediateUpdate();
    }
}

void AiSensePrediction::RequestControllerPredictionEvent(World& world, ObjectHandle controller,
                                                         ObjectHandle predictedActor,
                                                         float predictionTime) noexcept {
    AiPerceptionSystem* system = PerceptionSystemOf(world);
    AiSensePrediction* prediction =
        system != nullptr ? system->InstantiatedSense<AiSensePrediction>() : nullptr;
    if (prediction == nullptr) {
        return;
    }

    AiPredictionEvent event;
    event.requestor = controller;
    event.predictedActor = predictedActor;
    event.timeToPredict = predictionTime;
    prediction->RegisterEvent(event);
}

void AiSensePrediction::RequestPawnPredictionEvent(World& world, ObjectHandle pawn,
                                                   ObjectHandle predictedActor,
                                                   float predictionTime) noexcept {
    // UE: Pawn의 Controller가 있을 때만.
    auto controller =
        world.With<Pawn>(pawn, [](Pawn& value) noexcept { return value.ControllerHandle(); });
    if (controller && !controller.Value().IsNull()) {
        RequestControllerPredictionEvent(world, controller.Value(), predictedActor, predictionTime);
    }
}

float AiSensePrediction::Update() noexcept {
    // UE UAISense_Prediction::Update: requestor listener에 예측 위치 자극.
    AiPerceptionSystem& system = System();
    World& world = GetWorld();
    for (const AiPredictionEvent& event : events_) {
        if (event.requestor.IsNull() || event.predictedActor.IsNull()) {
            continue;
        }

        AiPerceptionListener* listener = EventListenerOf(system, event.requestor, false);
        if (listener == nullptr || !listener->HasSense(SenseId())) {
            continue;
        }

        auto predicted = world.With<Actor>(event.predictedActor, [&](Actor& actor) noexcept {
            return actor.ActorLocation() +
                   actor.Velocity() * static_cast<double>(event.timeToPredict);
        });
        if (!predicted) {
            continue;
        }

        listener->RegisterStimulus(
            world, event.predictedActor,
            AiStimulus(*this, 1.0f, predicted.Value(), listener->cachedLocation));
    }

    events_.Clear();
    return SuspendNextUpdate;
}

} // namespace rocks

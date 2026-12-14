#include <Ai/Perception/AiPerceptionComponent.generated.h>
#include <Ai/Perception/AiPerceptionComponent.h>
#include <Ai/Perception/AiPerceptionSystem.h>
#include <Ai/Perception/AiSenseConfigSight.generated.h>
#include <Ai/Perception/AiSenseConfigSight.h>
#include <Ai/Perception/AiSenseSight.h>
#include <Ai/Perception/AiSightCone.h>
#include <Base/InitializerList.h>
#include <Ai/Perception/IAiSightTarget.generated.h>
#include <Ai/Perception/IAiSightTarget.h>
#include <Core/Algorithms.h>
#include <Core/Math/MathUtility.h>
#include <Object/Interface.h>
#include <Platform/Clock.h>
#include <World/Actor.generated.h>
#include <World/Physics/QueryFilter.h>
#include <World/Physics/QueryParams.h>
#include <World/Physics/WorldCollision.h>
#include <World/World.h>

#include "../AiLog.h"

// sight 감각이다(Docs/Design/AiRuntime 9.14절 — UE AISense_Sight.cpp, AIHelpers.cpp).
namespace rocks {

namespace {

// 꼭짓점 이동이 없다고 보는 거리(cm)·같은 점으로 보는 거리²다(UE FMath::IsNearlyZero·SMALL_NUMBER).
constexpr float SightNearlyZeroOffset = 1.0e-8f;
constexpr double SightSmallDistanceSq = 1.0e-8;
// 기본 자극 세기다(UE DefaultStimulusStrength).
constexpr float SightDefaultStimulusStrength = 1.0f;
// 시야 반각 상한(도)이다(UE Clamp(…, 0, PI)).
constexpr float SightMaxHalfAngleDegrees = 180.0f;
// 초 → ns다.
constexpr double SightNanosecondsPerSecond = 1.0e9;

bool SightScoreHigher(const AiSenseSight::Query& a, const AiSenseSight::Query& b) noexcept {
    return a.score > b.score;
}

// 질의 목록을 점수 큰 순으로 정렬한다(UE FSortPredicate).
void SortSightQueries(Array<AiSenseSight::Query>& queries) noexcept {
    algo::Sort(Span<AiSenseSight::Query>(queries.Data(), queries.Size()), &SightScoreHigher);
}

} // namespace

// --- 원뿔 ---

bool AiSightCone::IsTargetInSightCone(const Vec3d& start, const Vec3d& coneDirection,
                                      float peripheralVisionAngleCos, float backwardOffset,
                                      float nearClippingRadiusSq, float farClippingRadiusSq,
                                      const Vec3d& target) noexcept {
    // UE FAISystem::CheckIsTargetInSightCone(AIHelpers.cpp:57).
    const Vec3d base = math::Abs(backwardOffset) <= SightNearlyZeroOffset
                           ? start
                           : start - coneDirection * static_cast<double>(backwardOffset);
    const Vec3d toTarget = target - base;
    const double distanceSq = toTarget.LengthSquared();
    if (distanceSq > static_cast<double>(farClippingRadiusSq) ||
        distanceSq < static_cast<double>(nearClippingRadiusSq)) {
        return false;
    }

    if (distanceSq < SightSmallDistanceSq) {
        return true;
    }

    const Vec3d direction = toTarget * (1.0 / math::Sqrt(distanceSq));
    return Dot(direction, coneDirection) > static_cast<double>(peripheralVisionAngleCos);
}

// --- AiSenseSight ---

AiSenseSight::AiSenseSight(AiPerceptionSystem& system, AiSenseId id) noexcept
    : AiSense(system, id), targets_(system.GetAllocator()), digests_(system.GetAllocator()),
      inRange_(system.GetAllocator()), outOfRange_(system.GetAllocator()) {
    // UE 생성자: 바뀔 때만 알리고, 모든 Pawn을 원천으로 받고, 잊기 알림을 받는다.
    notifyType_ = AiSenseNotifyType::OnPerceptionChange;
    autoRegisterAllPawnsAsSources_ = true;
    needsForgettingNotification_ = true;
}

bool AiSenseSight::IsLive(ObjectHandle actor) const noexcept {
    auto state = GetWorld().GetActorState(actor);
    return state && state.Value() != ActorState::PendingDestroy;
}

Vec3d AiSenseSight::TargetLocation(ObjectHandle actor) const noexcept {
    auto location =
        GetWorld().With<Actor>(actor, [](Actor& value) noexcept { return value.ActorLocation(); });
    return location ? location.Value() : Vec3d();
}

bool AiSenseSight::IsOwnedBy(ObjectHandle actor, ObjectHandle owner) const noexcept {
    // UE AActor::IsOwnedBy: 자기부터 Owner 사슬을 올라간다.
    World& world = GetWorld();
    ObjectHandle current = actor;
    while (!current.IsNull()) {
        if (current == owner) {
            return true;
        }

        auto next = world.With<Actor>(current, [](Actor& value) noexcept { return value.Owner(); });
        if (!next || next.Value() == current) {
            return false;
        }

        current = next.Value();
    }

    return false;
}

ObjectHandle AiSenseSight::FindSightTarget(ObjectHandle actor) const noexcept {
    // UE RegisterTarget: interface를 구현한 component가 먼저, 없으면 Actor.
    World& world = GetWorld();
    auto implements = [&world](ObjectHandle object) noexcept {
        auto borrow = world.Resolve<Object>(object);
        if (!borrow) {
            return false;
        }

        auto cast = ObjectCast<IAiSightTarget>(borrow.Value());
        return cast && cast.Value() != nullptr;
    };

    ObjectHandle found;
    (void)world.With<Actor>(actor, [&](Actor& value) noexcept {
        for (const ObjectHandle component : value.Components()) {
            if (!component.IsNull() && implements(component)) {
                found = component;
                return;
            }
        }
    });
    if (found.IsNull() && implements(actor)) {
        found = actor;
    }

    return found;
}

AiSenseSight::Digest
AiSenseSight::MakeDigest(const AiPerceptionComponent& component) const noexcept {
    // UE FDigestedSightProperties.
    Digest digest;
    const AiSenseConfigSight* config = component.SenseConfig<AiSenseConfigSight>();
    if (config == nullptr) {
        Log::Error(LogAiPerception, "Sight listener #{Slot} has no sight config",
                   component.Handle().slot);
        return digest;
    }

    const float back = config->pointOfViewBackwardOffset;
    digest.sightRadiusSq = (config->sightRadius + back) * (config->sightRadius + back);
    digest.loseSightRadiusSq = (config->loseSightRadius + back) * (config->loseSightRadius + back);
    digest.pointOfViewBackwardOffset = back;
    digest.nearClippingRadiusSq = config->nearClippingRadius * config->nearClippingRadius;
    const float halfAngle =
        math::Clamp(config->peripheralVisionAngleDegrees, 0.0f, SightMaxHalfAngleDegrees);
    digest.peripheralVisionAngleCos =
        static_cast<float>(math::Cos(math::DegreesToRadians(static_cast<double>(halfAngle))));
    digest.affiliationFlags = config->detectionByAffiliation.Flags();
    const float autoRange = config->autoSuccessRangeFromLastSeenLocation;
    digest.autoSuccessRangeSqFromLastSeenLocation =
        autoRange < 0.0f ? AiInvalidRange : autoRange * autoRange;
    return digest;
}

float AiSenseSight::CalcQueryImportance(const AiPerceptionListener& listener,
                                        const Vec3d& targetLocation,
                                        float sightRadiusSq) const noexcept {
    // UE CalcQueryImportance.
    const AiSettings& settings = System().Settings();
    const double distanceSq = DistanceSquared(listener.cachedLocation, targetLocation);
    const double high = static_cast<double>(settings.sightHighImportanceQueryDistanceThreshold);
    const float maxImportance = settings.sightMaxQueryImportance;
    if (distanceSq <= high * high) {
        return maxImportance;
    }

    const double slope = static_cast<double>(settings.sightLimitQueryImportance - maxImportance) /
                         static_cast<double>(sightRadiusSq);
    const double importance = slope * distanceSq + static_cast<double>(maxImportance);
    return static_cast<float>(math::Clamp(importance, 0.0, static_cast<double>(maxImportance)));
}

bool AiSenseSight::ShouldAutomaticallySeeTarget(const Digest& digest, const Query& query,
                                                const Vec3d& targetLocation,
                                                float& strength) const noexcept {
    // UE ShouldAutomaticallySeeTarget.
    strength = SightDefaultStimulusStrength;
    if (digest.autoSuccessRangeSqFromLastSeenLocation != AiInvalidRange &&
        query.lastSeenLocation != AiInvalidLocation) {
        return DistanceSquared(targetLocation, query.lastSeenLocation) <=
               static_cast<double>(digest.autoSuccessRangeSqFromLastSeenLocation);
    }

    return false;
}

bool AiSenseSight::RegisterNewQuery(const AiPerceptionListener& listener, ObjectHandle teamAgent,
                                    ObjectHandle actor, const Vec3d& targetLocation,
                                    const Digest& digest, QueryAdded added,
                                    void* context) noexcept {
    // UE RegisterNewQuery.
    if (!AiSenseAffiliationFilter::ShouldSenseTeam(GetWorld(), teamAgent, actor,
                                                   digest.affiliationFlags)) {
        return false;
    }

    Query query;
    query.observer = listener.id;
    query.target = actor;
    query.importance = CalcQueryImportance(listener, targetLocation, digest.sightRadiusSq);
    query.lastProcessedUpdate = updateCounter_;
    if (added != nullptr) {
        added(context, query);
    }

    const bool inRange = query.importance > 0.0f;
    if (!inRange) {
        outOfRangeDirty_ = true;
    }

    auto pushed = inRange ? inRange_.TryPushBack(query) : outOfRange_.TryPushBack(query);
    if (!pushed) {
        Log::Error(LogAiPerception, "Sight query of listener {Id} was dropped ({Error})",
                   listener.id, ErrorCodeName(pushed.Error()));
        return false;
    }

    return true;
}

bool AiSenseSight::RegisterTarget(ObjectHandle actor, QueryAdded added, void* context) noexcept {
    // UE RegisterTarget.
    World& world = GetWorld();
    Target* target = targets_.Find(actor);
    if (target == nullptr) {
        Target fresh;
        fresh.actor = actor;
        fresh.sightTarget = FindSightTarget(actor);
        if (auto inserted = targets_.Insert(actor, fresh); !inserted) {
            Log::Error(LogAiPerception, "Sight target #{Slot} was dropped ({Error})", actor.slot,
                       ErrorCodeName(inserted.Error()));
            return false;
        }

        target = targets_.Find(actor);
    }

    target->teamId = GenericTeamId::TeamIdentifier(world, actor);
    const Vec3d targetLocation = TargetLocation(actor);
    bool addedQueries = false;
    System().ForEachListener([&](AiPerceptionListener& listener) noexcept {
        if (!listener.HasSense(SenseId()) || listener.BodyActor(world) == actor) {
            return;
        }

        const Digest* digest = digests_.Find(listener.id);
        if (digest == nullptr) {
            return;
        }

        if (RegisterNewQuery(listener, listener.TeamAgent(world), actor, targetLocation, *digest,
                             added, context)) {
            addedQueries = true;
        }
    });
    if (addedQueries) {
        RequestImmediateUpdate();
    }

    return addedQueries;
}

void AiSenseSight::GenerateQueriesForListener(const AiPerceptionListener& listener,
                                              const Digest& digest, QueryAdded added,
                                              void* context) noexcept {
    // UE GenerateQueriesForListener.
    World& world = GetWorld();
    const ObjectHandle body = listener.BodyActor(world);
    const ObjectHandle teamAgent = listener.TeamAgent(world);
    bool addedQueries = false;
    for (const auto [actor, target] : targets_) {
        (void)target;
        if (actor == body || !IsLive(actor)) {
            continue;
        }

        if (RegisterNewQuery(listener, teamAgent, actor, TargetLocation(actor), digest, added,
                             context)) {
            addedQueries = true;
        }
    }

    if (addedQueries) {
        RequestImmediateUpdate();
    }
}

void AiSenseSight::RemoveQueries(bool byListener, AiPerceptionListenerId listener,
                                 ObjectHandle target, QueryRemoved removed,
                                 void* context) noexcept {
    // UE RemoveAllQueriesByListener·RemoveAllQueriesToTarget: 뒤에서부터 지운다.
    auto matches = [&](const Query& query) noexcept {
        return byListener ? query.observer == listener : query.target == target;
    };
    for (usize index = inRange_.Size(); index > 0; --index) {
        if (matches(inRange_[index - 1])) {
            if (removed != nullptr) {
                removed(context, inRange_[index - 1]);
            }

            (void)inRange_.TryRemoveAtSwap(index - 1);
        }
    }

    for (usize index = outOfRange_.Size(); index > 0; --index) {
        if (matches(outOfRange_[index - 1])) {
            if (removed != nullptr) {
                removed(context, outOfRange_[index - 1]);
            }

            (void)outOfRange_.TryRemoveAtSwap(index - 1);
            outOfRangeDirty_ = true;
        }
    }
}

void AiSenseSight::RegisterSource(ObjectHandle actor) noexcept {
    (void)RegisterTarget(actor, nullptr, nullptr);
}

void AiSenseSight::UnregisterSource(ObjectHandle actor) noexcept {
    // UE UnregisterSource: 질의를 지우고 보이던 쪽에 실패 자극을 넘긴다.
    if (!targets_.Erase(actor)) {
        return;
    }

    struct Lost {
        AiSenseSight* sense;
        ObjectHandle actor;
    } lost{this, actor};
    RemoveQueries(
        false, InvalidAiPerceptionListenerId, actor,
        [](void* context, const Query& query) noexcept {
            auto& state = *static_cast<Lost*>(context);
            if (!query.lastResult) {
                return;
            }

            AiPerceptionListener* listener = state.sense->System().FindListener(query.observer);
            if (listener != nullptr) {
                listener->RegisterStimulus(state.sense->GetWorld(), state.actor,
                                           AiStimulus(*state.sense, 0.0f, query.lastSeenLocation,
                                                      listener->cachedLocation,
                                                      AiStimulus::SensingResult::Failed));
            }
        },
        &lost);
}

void AiSenseSight::OnNewListener(const AiPerceptionListener& listener,
                                 const AiPerceptionComponent& component) noexcept {
    // UE OnNewListenerImpl.
    const Digest digest = MakeDigest(component);
    if (auto stored = digests_.InsertOrAssign(listener.id, digest); !stored) {
        Log::Error(LogAiPerception, "Sight listener {Id} could not be stored ({Error})",
                   listener.id, ErrorCodeName(stored.Error()));
        return;
    }

    GenerateQueriesForListener(listener, digest, nullptr, nullptr);
}

namespace {

// lastResult를 옮길 번호 목록이다(지울 때 모으고 다시 만들 때 찾는다).
struct SightVisibleSet {
    explicit SightVisibleSet(Allocator& allocator) noexcept
        : observers(allocator), targets(allocator) {
    }

    Array<AiPerceptionListenerId> observers;
    Array<ObjectHandle> targets;
};

void SightRememberObserver(void* context, const AiSenseSight::Query& query) noexcept {
    if (query.lastResult) {
        (void)static_cast<SightVisibleSet*>(context)->observers.TryPushBack(query.observer);
    }
}

void SightRestoreObserver(void* context, AiSenseSight::Query& query) noexcept {
    for (const AiPerceptionListenerId observer :
         static_cast<SightVisibleSet*>(context)->observers) {
        if (observer == query.observer) {
            query.lastResult = true;
            return;
        }
    }
}

void SightRememberTarget(void* context, const AiSenseSight::Query& query) noexcept {
    if (query.lastResult) {
        (void)static_cast<SightVisibleSet*>(context)->targets.TryPushBack(query.target);
    }
}

void SightRestoreTarget(void* context, AiSenseSight::Query& query) noexcept {
    for (const ObjectHandle target : static_cast<SightVisibleSet*>(context)->targets) {
        if (target == query.target) {
            query.lastResult = true;
            return;
        }
    }
}

} // namespace

void AiSenseSight::OnListenerUpdate(const AiPerceptionListener& listener,
                                    const AiPerceptionComponent& component) noexcept {
    // UE OnListenerUpdateImpl: listener 몸이 대상이면 대상 질의를, 감각이 있으면 listener 질의를
    // 다시 만들며 보임 상태를 옮긴다.
    World& world = GetWorld();
    SightVisibleSet visible(System().GetAllocator());
    const ObjectHandle body = listener.BodyActor(world);
    if (!body.IsNull() && targets_.Find(body) != nullptr) {
        RemoveQueries(false, InvalidAiPerceptionListenerId, body, &SightRememberObserver, &visible);
        if (IsLive(body)) {
            (void)RegisterTarget(body, &SightRestoreObserver, &visible);
        }
    }

    if (listener.HasSense(SenseId())) {
        RemoveQueries(true, listener.id, ObjectHandle(), &SightRememberTarget, &visible);
        const Digest digest = MakeDigest(component);
        if (auto stored = digests_.InsertOrAssign(listener.id, digest); !stored) {
            Log::Error(LogAiPerception, "Sight listener {Id} could not be stored ({Error})",
                       listener.id, ErrorCodeName(stored.Error()));
            return;
        }

        GenerateQueriesForListener(listener, digest, &SightRestoreTarget, &visible);
    } else {
        RemoveQueries(true, listener.id, ObjectHandle(), nullptr, nullptr);
        (void)digests_.Erase(listener.id);
    }
}

void AiSenseSight::OnListenerConfigUpdated(const AiPerceptionListener& listener,
                                           const AiPerceptionComponent& component) noexcept {
    // UE OnListenerConfigUpdated: 소속이 같으면 digest만 바꾼다.
    if (Digest* digest = digests_.Find(listener.id)) {
        const Digest fresh = MakeDigest(component);
        const bool sameAffiliation = fresh.affiliationFlags == digest->affiliationFlags;
        *digest = fresh;
        if (sameAffiliation) {
            return;
        }
    }

    OnListenerUpdate(listener, component);
}

void AiSenseSight::OnListenerRemoved(const AiPerceptionListener& listener) noexcept {
    RemoveQueries(true, listener.id, ObjectHandle(), nullptr, nullptr);
    (void)digests_.Erase(listener.id);
}

void AiSenseSight::OnListenerForgetsActor(const AiPerceptionListener& listener,
                                          ObjectHandle actor) noexcept {
    // UE OnListenerForgetsActor: 그 질의의 앞 결과를 잊는다.
    auto forget = [&](Array<Query>& queries) noexcept {
        for (Query& query : queries) {
            if (query.observer == listener.id && query.target == actor) {
                query.lastSeenLocation = AiInvalidLocation;
                query.lastResult = false;
                return true;
            }
        }

        return false;
    };
    if (!forget(inRange_)) {
        (void)forget(outOfRange_);
    }
}

void AiSenseSight::OnListenerForgetsAll(const AiPerceptionListener& listener) noexcept {
    for (Array<Query>* queries : {&inRange_, &outOfRange_}) {
        for (Query& query : *queries) {
            if (query.observer == listener.id) {
                query.lastSeenLocation = AiInvalidLocation;
                query.lastResult = false;
            }
        }
    }
}

AiSightVisibility AiSenseSight::ComputeVisibility(Query& query, AiPerceptionListener& listener,
                                                  ObjectHandle listenerBody, const Target& target,
                                                  const Digest& digest, float& strength,
                                                  Vec3d& seen, int32& losChecks) noexcept {
    // UE ComputeVisibility(동기 몫).
    World& world = GetWorld();
    const Vec3d targetLocation = TargetLocation(target.actor);
    if (ShouldAutomaticallySeeTarget(digest, query, targetLocation, strength)) {
        seen = AiInvalidLocation;
        return AiSightVisibility::Visible;
    }

    const float radiusSq = query.lastResult ? digest.loseSightRadiusSq : digest.sightRadiusSq;
    if (!AiSightCone::IsTargetInSightCone(listener.cachedLocation, listener.cachedDirection,
                                          digest.peripheralVisionAngleCos,
                                          digest.pointOfViewBackwardOffset,
                                          digest.nearClippingRadiusSq, radiusSq, targetLocation)) {
        return AiSightVisibility::NotVisible;
    }

    if (!target.sightTarget.IsNull()) {
        auto borrow = world.Resolve<Object>(target.sightTarget);
        if (borrow) {
            auto cast = ObjectCast<IAiSightTarget>(borrow.Value());
            if (cast && cast.Value() != nullptr) {
                const bool wasVisible = query.lastResult;
                AiCanBeSeenFromContext context;
                context.observerId = query.observer;
                context.target = target.actor;
                context.observerLocation = listener.cachedLocation;
                context.ignoreActor = listenerBody;
                context.wasVisible = &wasVisible;
                return cast.Value()->CanBeSeenFrom(world, context, seen, losChecks, strength,
                                                   &query.userData);
            }
        }
    }

    // 기본: 눈 → 대상 위치 line trace(UE LineTraceSingleByChannel, 보는 쪽 몸 무시).
    const ObjectHandle ignored[] = {listenerBody};
    QueryParams params;
    params.traceTag = "AILineOfSight";
    // UE AISense_Sight.cpp:546 FCollisionQueryParams(…, bTraceComplex = true, …).
    params.traceComplex = true;
    params.ignoreActors = Span<const ObjectHandle>(ignored, listenerBody.IsNull() ? 0 : 1);
    HitResult hit;
    const bool blocked =
        LineTraceFirst(world, listener.cachedLocation, targetLocation,
                       QueryFilter::ByChannel(System().SightCollisionChannel()), params, hit);
    ++losChecks;
    // UE IsTraceConsideredVisible: 막는 것이 없거나 대상(또는 대상이 소유한 Actor)이다.
    if (!blocked || IsOwnedBy(hit.actor, target.actor)) {
        seen = targetLocation;
        return AiSightVisibility::Visible;
    }

    return AiSightVisibility::NotVisible;
}

void AiSenseSight::UpdateQueryVisibilityStatus(Query& query, AiPerceptionListener& listener,
                                               bool visible, const Vec3d& seen, float strength,
                                               ObjectHandle targetActor,
                                               const Vec3d& targetLocation) noexcept {
    // UE UpdateQueryVisibilityStatus.
    World& world = GetWorld();
    if (visible) {
        const bool validSeen = seen != AiInvalidLocation;
        listener.RegisterStimulus(world, targetActor,
                                  AiStimulus(*this, strength,
                                             validSeen ? seen : query.lastSeenLocation,
                                             listener.cachedLocation));
        query.lastResult = true;
        if (validSeen) {
            query.lastSeenLocation = seen;
        }
    } else if (query.lastResult) {
        listener.RegisterStimulus(world, targetActor,
                                  AiStimulus(*this, 0.0f, targetLocation, listener.cachedLocation,
                                             AiStimulus::SensingResult::Failed));
        query.lastResult = false;
        query.lastSeenLocation = AiInvalidLocation;
    }
}

float AiSenseSight::Update() noexcept {
    // UE UAISense_Sight::Update(9.14절).
    ++updateCounter_;
    const AiSettings& settings = System().Settings();
    auto recalc = [this](Query& query) noexcept {
        query.score =
            static_cast<float>(updateCounter_ - query.lastProcessedUpdate) + query.importance;
    };
    if (outOfRangeDirty_) {
        for (Query& query : outOfRange_) {
            recalc(query);
        }

        SortSightQueries(outOfRange_);
        nextOutOfRangeIndex_ = 0;
        outOfRangeDirty_ = false;
    }

    for (Query& query : inRange_) {
        recalc(query);
    }

    SortSightQueries(inRange_);

    const usize maxTraces = static_cast<usize>(settings.sightMaxTracesPerTick);
    const usize minQueriesPerCheck = static_cast<usize>(settings.sightMinQueriesPerTimeSliceCheck);
    const uint64 deadline =
        platform::MonotonicNanoseconds() +
        static_cast<uint64>(settings.sightMaxTimeSlicePerTick * SightNanosecondsPerSecond);
    usize traces = 0;
    usize processed = 0;
    bool hitTimeSlice = false;
    Array<PendingOperation> operations(System().GetAllocator());
    Array<ObjectHandle> invalidTargets(System().GetAllocator());
    // 파괴를 요청한 대상이다(Rocks는 Actor 끝을 frame 끝에 처리한다 — UnregisterSource처럼 놓친다).
    Array<ObjectHandle> endingTargets(System().GetAllocator());
    auto noteOnce = [](Array<ObjectHandle>& list, ObjectHandle actor) noexcept {
        for (const ObjectHandle listed : list) {
            if (listed == actor) {
                return;
            }
        }

        (void)list.TryPushBack(actor);
    };
    usize inIterator = 0;
    usize outIterator = 0;
    const usize total = inRange_.Size() + outOfRange_.Size();
    for (usize step = 0; step < total; ++step) {
        ++processed;
        if (processed % minQueriesPerCheck == 0 && platform::MonotonicNanoseconds() > deadline) {
            hitTimeSlice = true;
        }

        if (hitTimeSlice || traces >= maxTraces) {
            break;
        }

        const bool hasIn = inIterator < inRange_.Size();
        const bool hasOut = outIterator < outOfRange_.Size();
        const usize inIndex = inIterator;
        const usize outIndex =
            hasOut ? (nextOutOfRangeIndex_ + outIterator) % outOfRange_.Size() : 0;
        if (hasOut) {
            recalc(outOfRange_[outIndex]);
        }

        const bool isIn =
            hasIn && hasOut ? inRange_[inIndex].score > outOfRange_[outIndex].score : !hasOut;
        Query& query = isIn ? inRange_[inIndex] : outOfRange_[outIndex];
        const usize index = isIn ? inIndex : outIndex;
        if (isIn) {
            ++inIterator;
        } else {
            ++outIterator;
        }

        AiPerceptionListener* listener = System().FindListener(query.observer);
        const Target* target = targets_.Find(query.target);
        const bool targetAlive = target != nullptr && IsLive(query.target);
        const Digest* digest = digests_.Find(query.observer);
        if (targetAlive && listener != nullptr && digest != nullptr) {
            float strength = SightDefaultStimulusStrength;
            Vec3d seen;
            int32 losChecks = 0;
            const ObjectHandle body = listener->BodyActor(GetWorld());
            const AiSightVisibility visibility = ComputeVisibility(
                query, *listener, body, *target, *digest, strength, seen, losChecks);
            traces += static_cast<usize>(math::Max(losChecks, 0));
            const bool visible = visibility == AiSightVisibility::Visible;
            const bool wasVisible = query.lastResult;
            const Vec3d targetLocation = TargetLocation(query.target);
            UpdateQueryVisibilityStatus(query, *listener, visible, seen, strength, query.target,
                                        targetLocation);
            const float radiusSq = wasVisible ? digest->loseSightRadiusSq : digest->sightRadiusSq;
            query.importance = CalcQueryImportance(*listener, targetLocation, radiusSq);
            const bool shouldBeIn = query.importance > 0.0f;
            if (isIn != shouldBeIn) {
                (void)operations.TryPushBack(
                    PendingOperation{isIn, QueryOperation::SwapList, index});
            }

            query.lastProcessedUpdate = updateCounter_;
        } else if (target != nullptr && !targetAlive &&
                   static_cast<bool>(GetWorld().GetActorState(query.target))) {
            // 파괴 요청된 대상: 질의는 아래 UnregisterSource가 보임 상태와 함께 지운다.
            noteOnce(endingTargets, query.target);
        } else {
            (void)operations.TryPushBack(PendingOperation{isIn, QueryOperation::Remove, index});
            if (!targetAlive) {
                noteOnce(invalidTargets, query.target);
            }
        }
    }

    lastProcessedQueries_ = inIterator + outIterator;
    lastTraceCount_ = traces;
    nextOutOfRangeIndex_ =
        outOfRange_.Size() > 0 ? (nextOutOfRangeIndex_ + outIterator) % outOfRange_.Size() : 0;

    // 표시를 적용한다(UE: 범위 안 먼저, 같은 목록은 뒤 번호부터).
    algo::Sort(Span<PendingOperation>(operations.Data(), operations.Size()),
               [](const PendingOperation& a, const PendingOperation& b) noexcept {
                   if (a.inRange != b.inRange) {
                       return a.inRange;
                   }

                   return a.index > b.index;
               });
    Array<Query> moveToOutOfRange(System().GetAllocator());
    for (const PendingOperation& operation : operations) {
        if (operation.operation == QueryOperation::SwapList) {
            if (operation.inRange) {
                (void)moveToOutOfRange.TryPushBack(inRange_[operation.index]);
            } else {
                (void)inRange_.TryPushBack(outOfRange_[operation.index]);
            }
        }

        if (operation.inRange) {
            (void)inRange_.TryRemoveAtSwap(operation.index);
        } else {
            (void)outOfRange_.TryRemoveAt(operation.index);
            if (operation.index < nextOutOfRangeIndex_) {
                --nextOutOfRangeIndex_;
            }
        }
    }

    for (usize index = 0; index < moveToOutOfRange.Size(); ++index) {
        const usize at = math::Min(nextOutOfRangeIndex_ + index, outOfRange_.Size());
        (void)outOfRange_.TryInsert(moveToOutOfRange[index], at);
    }

    nextOutOfRangeIndex_ += moveToOutOfRange.Size();

    for (const ObjectHandle ending : endingTargets) {
        UnregisterSource(ending);
    }

    if (!invalidTargets.IsEmpty()) {
        // Actor 끝 관찰자가 먼저 풀어야 한다(계약 위반 — 9.14절).
        Log::Error(LogAiPerception, "Invalid sight targets found during the sight update");
        for (const ObjectHandle invalid : invalidTargets) {
            RemoveQueries(false, InvalidAiPerceptionListenerId, invalid, nullptr, nullptr);
            (void)targets_.Erase(invalid);
        }
    }

    return 0.0f;
}

} // namespace rocks

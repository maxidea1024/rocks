#pragma once

#include <Ai/AiTypes.h>
#include <Ai/Perception/AiSense.h>
#include <Ai/Perception/AiSightVisibility.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/OrderedMap.h>
#include <Core/Text/StringView.h>
#include <Gameplay/Ai/GenericTeamId.h>

namespace rocks {

// sight 감각이다(UE UAISense_Sight — Docs/Design/AiRuntime 9.14절). 원천(기본은 모든 Pawn)마다
// listener와 짝지은 질의를 두고, 매 Tick 점수(나이 + 중요도) 순으로 trace 예산 안에서 보인다·안
// 보인다를 판정한다. 보이게 되거나 안 보이게 될 때만 자극을 넘긴다(OnPerceptionChange).
//
// 사용 예:
//   AiSenseConfigSight sight;
//   (void)perception.ConfigureSense(sight);   // 시스템이 처음 필요할 때 이 감각을 만든다
//
// 스레드: World의 게임 스레드 전용이다.
class ROCKS_AI_API AiSenseSight : public AiSense {
public:
    static constexpr StringView SenseTypeName = "Sight";

    // listener마다 설정을 계산한 값이다(UE FDigestedSightProperties).
    struct Digest {
        float peripheralVisionAngleCos = 0.0f;
        float sightRadiusSq = -1.0f;
        float autoSuccessRangeSqFromLastSeenLocation = -1.0f;
        float loseSightRadiusSq = -1.0f;
        float pointOfViewBackwardOffset = 0.0f;
        float nearClippingRadiusSq = 0.0f;
        uint8 affiliationFlags = 0;
    };

    // listener·대상 짝 하나다(UE FAISightQuery).
    struct Query {
        AiPerceptionListenerId observer = InvalidAiPerceptionListenerId;
        ObjectHandle target;
        float score = 0.0f;
        float importance = 0.0f;
        Vec3d lastSeenLocation = AiInvalidLocation;
        int32 userData = 0;
        bool lastResult = false;
        uint64 lastProcessedUpdate = 0;
    };

    AiSenseSight(AiPerceptionSystem& system, AiSenseId id) noexcept;

    void RegisterSource(ObjectHandle actor) noexcept override;
    void UnregisterSource(ObjectHandle actor) noexcept override;
    void OnNewListener(const AiPerceptionListener& listener,
                       const AiPerceptionComponent& component) noexcept override;
    void OnListenerUpdate(const AiPerceptionListener& listener,
                          const AiPerceptionComponent& component) noexcept override;
    void OnListenerConfigUpdated(const AiPerceptionListener& listener,
                                 const AiPerceptionComponent& component) noexcept override;
    void OnListenerRemoved(const AiPerceptionListener& listener) noexcept override;
    void OnListenerForgetsActor(const AiPerceptionListener& listener,
                                ObjectHandle actor) noexcept override;
    void OnListenerForgetsAll(const AiPerceptionListener& listener) noexcept override;
    // 대상의 수와 질의의 수를 쓴다.
    void DescribeTo(GameplayDebuggerReport& out) const noexcept override;

    // --- 진단·시험 ---

    usize TargetCount() const noexcept {
        return targets_.Count();
    }

    usize InRangeQueryCount() const noexcept {
        return inRange_.Size();
    }

    usize OutOfRangeQueryCount() const noexcept {
        return outOfRange_.Size();
    }

    // 마지막 Update가 처리한 질의 수·trace 수다.
    usize LastProcessedQueries() const noexcept {
        return lastProcessedQueries_;
    }

    usize LastTraceCount() const noexcept {
        return lastTraceCount_;
    }

protected:
    float Update() noexcept override;

    // 마지막 본 위치에서 자동 성공 범위 안이면 trace 없이 본다(UE ShouldAutomaticallySeeTarget —
    // strength 1).
    virtual bool ShouldAutomaticallySeeTarget(const Digest& digest, const Query& query,
                                              const Vec3d& targetLocation,
                                              float& strength) const noexcept;

private:
    // 관찰 대상이다(UE FAISightTarget).
    struct Target {
        ObjectHandle actor;
        // IAiSightTarget을 구현한 component 또는 Actor다(없으면 null).
        ObjectHandle sightTarget;
        GenericTeamId teamId;
    };

    enum class QueryOperation : uint8 {
        Remove,
        SwapList
    };

    struct PendingOperation {
        bool inRange = false;
        QueryOperation operation = QueryOperation::Remove;
        usize index = 0;
    };

    // 새 질의를 받을 때 부르는 함수다(lastResult 옮기기).
    using QueryAdded = void (*)(void* context, Query& query) noexcept;
    // 질의를 지울 때 부르는 함수다.
    using QueryRemoved = void (*)(void* context, const Query& query) noexcept;

    Digest MakeDigest(const AiPerceptionComponent& component) const noexcept;
    float CalcQueryImportance(const AiPerceptionListener& listener, const Vec3d& targetLocation,
                              float sightRadiusSq) const noexcept;
    bool RegisterTarget(ObjectHandle actor, QueryAdded added, void* context) noexcept;
    bool RegisterNewQuery(const AiPerceptionListener& listener, ObjectHandle teamAgent,
                          ObjectHandle actor, const Vec3d& targetLocation, const Digest& digest,
                          QueryAdded added, void* context) noexcept;
    void GenerateQueriesForListener(const AiPerceptionListener& listener, const Digest& digest,
                                    QueryAdded added, void* context) noexcept;
    void RemoveQueries(bool byListener, AiPerceptionListenerId listener, ObjectHandle target,
                       QueryRemoved removed, void* context) noexcept;
    AiSightVisibility ComputeVisibility(Query& query, AiPerceptionListener& listener,
                                        ObjectHandle listenerBody, const Target& target,
                                        const Digest& digest, float& strength, Vec3d& seen,
                                        int32& losChecks) noexcept;
    void UpdateQueryVisibilityStatus(Query& query, AiPerceptionListener& listener, bool visible,
                                     const Vec3d& seen, float strength, ObjectHandle targetActor,
                                     const Vec3d& targetLocation) noexcept;
    ObjectHandle FindSightTarget(ObjectHandle actor) const noexcept;
    bool IsOwnedBy(ObjectHandle actor, ObjectHandle owner) const noexcept;
    Vec3d TargetLocation(ObjectHandle actor) const noexcept;
    bool IsLive(ObjectHandle actor) const noexcept;

    OrderedMap<ObjectHandle, Target, Hash<ObjectHandle>> targets_;
    OrderedMap<AiPerceptionListenerId, Digest> digests_;
    Array<Query> inRange_;
    Array<Query> outOfRange_;
    usize nextOutOfRangeIndex_ = 0;
    bool outOfRangeDirty_ = true;
    uint64 updateCounter_ = 0;
    usize lastProcessedQueries_ = 0;
    usize lastTraceCount_ = 0;
};

} // namespace rocks

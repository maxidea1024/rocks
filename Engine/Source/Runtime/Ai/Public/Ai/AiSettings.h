#pragma once

#include <Ai/AiEqsDefaults.h>
#include <Ai/AiMoveDefaults.h>
#include <Ai/AiPerceptionDefaults.h>
#include <Collision/CollisionTypes.h>
#include <Core/Result.h>
#include <Meta/Annotations.h>

namespace rocks {

class World;

// AI 설정이다(설정 branch Engine, 섹션 Ai — UE UAISystem globalconfig의 이동 값,
// Docs/Design/AiRuntime 8.11절). 기본값은 AiMoveDefaults 상수다(UE 생성자 기본과 같다).
//
// UE에서 이 값이 실제로 닿는 곳은 behavior tree MoveTo 노드의 기본값뿐이다(AITask_MoveTo는
// SetUp이 요청을 덮는다). Rocks 클래스 기본값은 설정을 읽지 않으므로 새 노드를 만드는 쪽(편집기)이
// BtTaskMoveTo::ApplyAiSettings로 채운다(AID41). 실행 중에는 다시 읽지 않는다.
//
// 사용 예:
//   if (const AiSettings* settings = AiSettings::Find(world)) {
//       node.ApplyAiSettings(*settings);
//   }
ROCKS_STRUCT(Settings(Branch = "Engine", Section = "Ai"), DisplayName = "Ai")
struct AiSettings {
    ROCKS_GENERATED_BODY()

    // 리플렉션 검증 hook이다: acceptanceRadius·perception 수 값이 비유한이거나 음수, trace·질의
    // 수가 1 미만, 중요도 상한이 0 이하면 Warning 뒤 InvalidArgument(그 층을 얹지 않는다).
    ROCKS_AI_API static Result<void> Validate(const AiSettings& settings) noexcept;

    // world 설정 문맥에 등록된 값이다. 설정 문맥이 없거나(시험·도구 World — 정상이라 로그하지
    // 않는다) 등록되지 않았으면 null이다. 포인터는 설정 문맥이 층을 다시 게시할 때까지 유효하다.
    ROCKS_AI_API static const AiSettings* Find(const World& world) noexcept;

    // 이동 도착 반경(cm)이다(UE AcceptanceRadius).
    ROCKS_PROPERTY(Edit, Category = "Movement", Units = "Centimeters",
                   Help = "Default acceptance radius in cm for new behavior tree Move To nodes.")
    double acceptanceRadius = AiMoveDefaults::AcceptanceRadius;
    // 도착 판정에 agent·목표 반경을 넣는지다(UE bFinishMoveOnGoalOverlap).
    ROCKS_PROPERTY(Edit, Category = "Movement",
                   Help = "New Move To nodes finish when the agent overlaps the goal.")
    bool finishMoveOnGoalOverlap = AiMoveDefaults::FinishMoveOnGoalOverlap;
    // 부분 경로를 받는지다(UE bAcceptPartialPaths).
    ROCKS_PROPERTY(Edit, Category = "Movement", Help = "New Move To nodes accept partial paths.")
    bool acceptPartialPaths = AiMoveDefaults::AcceptPartialPaths;
    // 옆걸음을 허용하는지다(UE bAllowStrafing).
    ROCKS_PROPERTY(Edit, Category = "Movement", Help = "New Move To nodes allow strafing.")
    bool allowStrafing = AiMoveDefaults::AllowStrafing;

    // --- perception(Docs/Design/AiRuntime 9.7절 — AiPerceptionDefaults) ---

    // 만료된 자극만 남은 대상을 잊는다(UE bForgetStaleActors).
    ROCKS_PROPERTY(Edit, Category = "Perception",
                   Help = "Forget sensed actors whose stimuli all expired.")
    bool forgetStaleActors = AiPerceptionDefaults::ForgetStaleActors;
    // sight 감각의 trace 채널이다(UE DefaultSightCollisionChannel).
    ROCKS_PROPERTY(Edit, Category = "Perception", Help = "Trace channel of the sight sense.")
    CollisionChannel defaultSightCollisionChannel =
        AiPerceptionDefaults::DefaultSightCollisionChannel;
    // 자극 나이를 더하는 주기(초)다(UE PerceptionAgingRate).
    ROCKS_PROPERTY(Edit, Category = "Perception", Units = "Seconds",
                   Help = "Interval in seconds between stimulus aging steps.")
    float perceptionAgingRate = AiPerceptionDefaults::PerceptionAgingRate;
    // 소리 속도²다(UE SpeedOfSoundSq — 0이면 바로 듣는다).
    ROCKS_PROPERTY(Edit, Category = "Perception",
                   Help = "Squared speed of sound. Zero delivers heard noises at once.")
    float hearingSpeedOfSoundSq = AiPerceptionDefaults::HearingSpeedOfSoundSq;
    // sight 갱신 한 번의 trace 수 상한이다(UE MaxTracesPerTick).
    ROCKS_PROPERTY(Edit, Category = "Perception", Help = "Sight traces per update.")
    int32 sightMaxTracesPerTick = AiPerceptionDefaults::SightMaxTracesPerTick;
    // 시간 조각을 확인하는 질의 간격이다(UE MinQueriesPerTimeSliceCheck).
    ROCKS_PROPERTY(Edit, Category = "Perception", Help = "Sight queries between time slice checks.")
    int32 sightMinQueriesPerTimeSliceCheck = AiPerceptionDefaults::SightMinQueriesPerTimeSliceCheck;
    // sight 갱신 한 번의 시간 상한(초)이다(UE MaxTimeSlicePerTick).
    ROCKS_PROPERTY(Edit, Category = "Perception", Units = "Seconds",
                   Help = "Time budget in seconds of one sight update.")
    double sightMaxTimeSlicePerTick = AiPerceptionDefaults::SightMaxTimeSlicePerTick;
    // 이 거리 안의 대상은 최고 중요도다(UE HighImportanceQueryDistanceThreshold).
    ROCKS_PROPERTY(Edit, Category = "Perception", Units = "Centimeters",
                   Help = "Targets closer than this distance get the highest sight priority.")
    float sightHighImportanceQueryDistanceThreshold =
        AiPerceptionDefaults::SightHighImportanceQueryDistanceThreshold;
    // 질의 중요도 상한이다(UE MaxQueryImportance).
    ROCKS_PROPERTY(Edit, Category = "Perception", Help = "Highest sight query importance.")
    float sightMaxQueryImportance = AiPerceptionDefaults::SightMaxQueryImportance;
    // 시야 반경 끝의 질의 중요도다(UE SightLimitQueryImportance).
    ROCKS_PROPERTY(Edit, Category = "Perception",
                   Help = "Sight query importance at the edge of the sight radius.")
    float sightLimitQueryImportance = AiPerceptionDefaults::SightLimitQueryImportance;

    // --- EQS(Docs/Design/AiRuntime 11.9절 — AiEqsDefaults) ---

    // Tick 한 번의 시험 시간(초)이다(UE MaxAllowedTestingTime).
    ROCKS_PROPERTY(Edit, Category = "EQS", Units = "Seconds",
                   Help = "Time budget in seconds of one EQS manager update.")
    double eqsMaxAllowedTestingTime = AiEqsDefaults::MaxAllowedTestingTime;
    // 질의를 번갈아 한 단계씩 돌린다(UE bTestQueriesUsingBreadth).
    ROCKS_PROPERTY(Edit, Category = "EQS",
                   Help = "Run one step of each query in turn instead of one query to the end.")
    bool eqsTestQueriesUsingBreadth = AiEqsDefaults::TestQueriesUsingBreadth;
    // 질의 수가 이 이상이면 경고한다(0이면 끔 — UE QueryCountWarningThreshold).
    ROCKS_PROPERTY(Edit, Category = "EQS",
                   Help = "Warn when this many queries run at once. Zero turns it off.")
    int32 eqsQueryCountWarningThreshold = AiEqsDefaults::QueryCountWarningThreshold;
    // 질의 수 경고 간격(초)이다(UE QueryCountWarningInterval).
    ROCKS_PROPERTY(Edit, Category = "EQS", Units = "Seconds",
                   Help = "Seconds between query count warnings.")
    double eqsQueryCountWarningInterval = AiEqsDefaults::QueryCountWarningInterval;
    // 질의 실행 시간 경고 한도(초)다(UE ExecutionTimeWarningSeconds).
    ROCKS_PROPERTY(Edit, Category = "EQS", Units = "Seconds",
                   Help = "Warn when a query runs longer than this many seconds.")
    double eqsExecutionTimeWarningSeconds = AiEqsDefaults::ExecutionTimeWarningSeconds;
    // 완료 delegate 처리 시간 경고 한도(초)다(UE HandlingResultTimeWarningSeconds).
    ROCKS_PROPERTY(Edit, Category = "EQS", Units = "Seconds",
                   Help = "Warn when a query result handler runs longer than this many seconds.")
    double eqsHandlingResultTimeWarningSeconds = AiEqsDefaults::HandlingResultTimeWarningSeconds;
    // 생성기 시간 경고 한도(초)다(UE GenerationTimeWarningSeconds).
    ROCKS_PROPERTY(Edit, Category = "EQS", Units = "Seconds",
                   Help = "Warn when a generator runs longer than this many seconds.")
    double eqsGenerationTimeWarningSeconds = AiEqsDefaults::GenerationTimeWarningSeconds;
    // Controller를 질의 주인으로 써도 경고하지 않는다(UE bAllowControllersAsEQSQuerier).
    ROCKS_PROPERTY(Edit, Category = "EQS",
                   Help = "Do not warn when a controller is used as the query owner.")
    bool allowControllersAsEqsQuerier = AiEqsDefaults::AllowControllersAsEqsQuerier;
    // behavior tree EQS 노드가 실패하면 key를 지운다(UE bClearBBEntryOnBTEQSFail — AI8c).
    ROCKS_PROPERTY(Edit, Category = "EQS",
                   Help = "Behavior tree EQS nodes clear their key when the query fails.")
    bool clearBlackboardEntryOnBtEqsFail = AiEqsDefaults::ClearBlackboardEntryOnBtEqsFail;
};

} // namespace rocks

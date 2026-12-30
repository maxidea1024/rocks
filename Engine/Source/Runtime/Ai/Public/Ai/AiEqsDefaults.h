#pragma once

#include <Base/Types.h>

namespace rocks {

// EQS 기본값이다(UE BaseGame.ini [/Script/AIModule.EnvQueryManager]·UEnvQueryManager 생성자·
// UAISystem — Docs/Design/AiRuntime 11.9절). AiSettings EQS 필드 기본이고, 설정 문맥이 없는
// World(시험·도구)에서는 EnvQueryManager가 이 값을 쓴다.
//
// 사용 예:
//   const double budget = AiEqsDefaults::MaxAllowedTestingTime;
struct AiEqsDefaults {
    // Tick 한 번의 시험 시간(초)이다(UE MaxAllowedTestingTime).
    static constexpr double MaxAllowedTestingTime = 0.01;
    // 질의를 번갈아 한 단계씩 돌린다(참) — 거짓이면 하나를 끝까지(UE bTestQueriesUsingBreadth).
    static constexpr bool TestQueriesUsingBreadth = true;
    // 질의 수가 이 이상이면 경고한다(0이면 끔 — UE QueryCountWarningThreshold).
    static constexpr int32 QueryCountWarningThreshold = 0;
    // 질의 수 경고 간격(초)이다(UE QueryCountWarningInterval).
    static constexpr double QueryCountWarningInterval = 30.0;
    // 질의 실행 시간 경고 한도(초)다(UE ExecutionTimeWarningSeconds).
    static constexpr double ExecutionTimeWarningSeconds = 0.025;
    // 완료 delegate 처리 시간 경고 한도(초)다(UE HandlingResultTimeWarningSeconds).
    static constexpr double HandlingResultTimeWarningSeconds = 0.025;
    // 생성기 시간 경고 한도(초)다(UE GenerationTimeWarningSeconds).
    static constexpr double GenerationTimeWarningSeconds = 0.01;
    // Controller를 질의 주인으로 써도 경고하지 않는다(UE bAllowControllersAsEQSQuerier).
    static constexpr bool AllowControllersAsEqsQuerier = false;
    // behavior tree EQS 노드가 실패하면 key를 지운다(UE bClearBBEntryOnBTEQSFail — AI8c).
    static constexpr bool ClearBlackboardEntryOnBtEqsFail = true;
};

} // namespace rocks

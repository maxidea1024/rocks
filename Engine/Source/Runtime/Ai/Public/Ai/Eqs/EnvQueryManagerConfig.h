#pragma once

#include <Ai/AiEqsDefaults.h>
#include <Base/Types.h>

namespace rocks {

// EnvQueryManager 동작 설정이다(UE FEnvQueryManagerConfig — Docs/Design/AiRuntime 11.9절). 만들 때
// AiSettings에서 읽고 EnvQueryManager::Configure로 바꾼다.
//
// 사용 예:
//   EnvQueryManagerConfig config = manager.Config();
//   config.testQueriesUsingBreadth = false;
//   manager.Configure(config);
struct EnvQueryManagerConfig {
    double maxAllowedTestingTime = AiEqsDefaults::MaxAllowedTestingTime;
    bool testQueriesUsingBreadth = AiEqsDefaults::TestQueriesUsingBreadth;
    int32 queryCountWarningThreshold = AiEqsDefaults::QueryCountWarningThreshold;
    double queryCountWarningInterval = AiEqsDefaults::QueryCountWarningInterval;
    double executionTimeWarningSeconds = AiEqsDefaults::ExecutionTimeWarningSeconds;
    double handlingResultTimeWarningSeconds = AiEqsDefaults::HandlingResultTimeWarningSeconds;
    double generationTimeWarningSeconds = AiEqsDefaults::GenerationTimeWarningSeconds;
    bool allowControllersAsEqsQuerier = AiEqsDefaults::AllowControllersAsEqsQuerier;
};

} // namespace rocks

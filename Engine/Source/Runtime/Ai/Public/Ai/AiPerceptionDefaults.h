#pragma once

#include <Base/Types.h>
#include <Collision/CollisionTypes.h>

namespace rocks {

// AI perception의 기본값이다(UE UAISystem·UAIPerceptionSystem·UAISense_Hearing·UAISense_Sight
// 생성자와 BaseGame.ini 기본 — Docs/Design/AiRuntime 9.7절). AiSettings 필드 기본이고, 설정 문맥이
// 없는 World(시험·도구)에서는 perception 시스템이 이 값을 쓴다.
//
// 사용 예:
//   const float aging = AiPerceptionDefaults::PerceptionAgingRate;
struct AiPerceptionDefaults {
    // 오래된 인지 정보를 잊는지다(UE bForgetStaleActors — 기본 거짓).
    static constexpr bool ForgetStaleActors = false;
    // sight 감각의 trace 채널이다(UE DefaultSightCollisionChannel — ECC_Visibility).
    static constexpr CollisionChannel DefaultSightCollisionChannel = CollisionChannel::Visibility;
    // 자극 나이를 더하는 주기(초)다(UE PerceptionAgingRate).
    static constexpr float PerceptionAgingRate = 0.3f;
    // 소리 속도²(cm²/s²)다. 0이면 바로 듣는다(UE SpeedOfSoundSq).
    static constexpr float HearingSpeedOfSoundSq = 0.0f;
    // sight 갱신 한 번의 trace 수 상한이다(UE MaxTracesPerTick).
    static constexpr int32 SightMaxTracesPerTick = 6;
    // 시간 조각을 확인하는 질의 간격이다(UE MinQueriesPerTimeSliceCheck).
    static constexpr int32 SightMinQueriesPerTimeSliceCheck = 40;
    // sight 갱신 한 번의 시간 상한(초)이다(UE MaxTimeSlicePerTick — 5 ms).
    static constexpr double SightMaxTimeSlicePerTick = 0.005;
    // 이 거리(cm) 안의 대상은 최고 중요도다(UE HighImportanceQueryDistanceThreshold).
    static constexpr float SightHighImportanceQueryDistanceThreshold = 300.0f;
    // 질의 중요도 상한이다(UE MaxQueryImportance).
    static constexpr float SightMaxQueryImportance = 60.0f;
    // 시야 반경 끝의 질의 중요도다(UE SightLimitQueryImportance).
    static constexpr float SightLimitQueryImportance = 10.0f;
};

} // namespace rocks

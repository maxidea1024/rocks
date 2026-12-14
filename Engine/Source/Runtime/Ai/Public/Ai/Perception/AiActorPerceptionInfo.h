#pragma once

#include <Ai/Perception/AiSenseId.h>
#include <Ai/Perception/AiStimulus.h>
#include <Core/Containers/Array.h>
#include <Object/ObjectHandle.h>

namespace rocks {

// perception component가 대상 Actor 하나에 대해 아는 것이다(UE FActorPerceptionInfo —
// Docs/Design/AiRuntime 9.8절). 감각마다 마지막 자극을 둔다(배열 자리 = 감각 번호).
//
// 사용 예:
//   if (const AiActorPerceptionInfo* info = perception.ActorInfo(enemy)) {
//       const Vec3d last = info->LastStimulusLocation();
//   }
//
// 스레드: World의 게임 스레드 전용이다.
struct ROCKS_AI_API AiActorPerceptionInfo {
    explicit AiActorPerceptionInfo(Allocator& allocator) noexcept : lastSensedStimuli(allocator) {
    }

    // 마지막으로 안 위치다(UE GetLastStimulusLocation): 감지 중인 자극을 먼저, 그다음 가장 어린
    // 자극이고, 우세 감각이 감지 중이면 그 값이다. 없으면 AiInvalidLocation. age가 있으면 고른
    // 나이(없으면 NeverHappenedAge)를 쓴다.
    Vec3d LastStimulusLocation(float* age = nullptr) const noexcept;

    // 지금 감지 중이거나 기억하는(만료 전) 자극이 있다(UE HasAnyKnownStimulus).
    bool HasAnyKnownStimulus() const noexcept;

    // 지금 감지 중인 자극이 있다(UE HasAnyCurrentStimulus).
    bool HasAnyCurrentStimulus() const noexcept;

    // sense 자극 위치·받은 위치다(만료 전 유효 자극이 없으면 AiInvalidLocation — UE).
    Vec3d StimulusLocation(AiSenseId sense) const noexcept;
    Vec3d ReceiverLocation(AiSenseId sense) const noexcept;

    // sense 자극이 유효하고 만료 전이다(UE HasKnownStimulusOfSense).
    bool HasKnownStimulusOfSense(AiSenseId sense) const noexcept;

    // sense 자극이 지금 감지 중이다(UE IsSenseActive).
    bool IsSenseActive(AiSenseId sense) const noexcept;

    // other의 감각마다 더 어린 자극을 받는다(UE Merge). 자리 수가 다르면 겹치는 자리만 본다.
    void Merge(const AiActorPerceptionInfo& other) noexcept;

    // 대상 Actor다.
    ObjectHandle target;
    // 감각마다 마지막 자극이다(UE LastSensedStimuli).
    Array<AiStimulus> lastSensedStimuli;
    // 위치를 정할 때 앞서는 감각이다(UE DominantSense).
    AiSenseId dominantSense = InvalidAiSenseId;
    // 처음 감지할 때 정한 태도다(UE bIsHostile·bIsFriendly).
    bool isHostile = false;
    bool isFriendly = false;
};

} // namespace rocks

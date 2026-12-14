#pragma once

#include <Ai/AiTypes.h>
#include <Ai/Perception/AiSenseId.h>
#include <Base/NumericLimits.h>
#include <Core/Math/Vector3.h>
#include <Core/Text/Name.h>

namespace rocks {

class AiSense;

// 감각 하나가 대상 하나에 대해 준 자극이다(UE FAIStimulus — Docs/Design/AiRuntime 9.8절).
// perception component가 대상마다 감각별로 마지막 자극을 둔다. 기본 생성은 무효(감각 없음·위치
// 무효)다.
//
// 사용 예:
//   const AiStimulus heard(hearing, 1.0f, noiseLocation, listenerLocation);
//   if (heard.IsActive()) { ... }
//
// 스레드: 값 타입이다.
struct ROCKS_AI_API AiStimulus {
    // 한 번도 감지하지 않은 나이다(UE NeverHappenedAge — float 최댓값).
    static constexpr float NeverHappenedAge = NumericLimits<float>::Max();

    // 감지 결과다(UE FAIStimulus::FResult).
    enum class SensingResult : uint8 {
        Succeeded,
        Failed,
    };

    AiStimulus() noexcept = default;

    // sense의 자극이다(UE 권장 생성자): 실패면 strength −1, sense가 변화만 알리면 그 표지를 둔다.
    AiStimulus(const AiSense& sense, float stimulusStrength, const Vec3d& stimulus,
               const Vec3d& receiver, SensingResult result = SensingResult::Succeeded,
               Name stimulusTag = Name()) noexcept;

    AiStimulus& SetExpirationAge(float value) noexcept {
        expirationAge = value;
        return *this;
    }

    AiStimulus& SetStimulusAge(float value) noexcept {
        age = value;
        return *this;
    }

    // 나이다(UE GetAge): strength가 0보다 클 때만 age, 아니면 NeverHappenedAge.
    float Age() const noexcept {
        return strength > 0.0f ? age : NeverHappenedAge;
    }

    // rate만큼 나이를 더하고 만료 전인지 돌려준다(UE AgeStimulus).
    bool AgeStimulus(float rate) noexcept {
        age += rate;
        return age < expirationAge;
    }

    bool WasSuccessfullySensed() const noexcept {
        return successfullySensed;
    }

    bool IsExpired() const noexcept {
        return expired;
    }

    void MarkNoLongerSensed() noexcept {
        successfullySensed = false;
    }

    void MarkExpired() noexcept {
        expired = true;
        MarkNoLongerSensed();
    }

    // 지금 감지 중이고 유효하다(UE IsActive).
    bool IsActive() const noexcept {
        return WasSuccessfullySensed() && IsValid();
    }

    bool WantsToNotifyOnlyOnPerceptionChange() const noexcept {
        return wantsNotifyOnlyOnValueChange;
    }

    // 감각이 있고 한 번이라도 감지했다(UE IsValid).
    bool IsValid() const noexcept {
        return type != InvalidAiSenseId && Age() < NeverHappenedAge;
    }

    float age = NeverHappenedAge;
    float expirationAge = NeverHappenedAge;
    float strength = -1.0f;
    Vec3d stimulusLocation = AiInvalidLocation;
    Vec3d receiverLocation = AiInvalidLocation;
    Name tag;
    AiSenseId type = InvalidAiSenseId;
    bool wantsNotifyOnlyOnValueChange = false;
    bool successfullySensed = false;
    bool expired = false;
};

} // namespace rocks

#pragma once

#include <Gameplay/Camera/Shakes/CameraShakePatternTypes.h>
#include <Gameplay/GameplayTypes.h>

namespace rocks {

// shake 패턴의 시간·blend 상태다(UE FCameraShakeState — Docs/Design/EngineRuntime 37.8.2절).
// 패턴이 Start·Update·Stop에서 부르고 Update가 돌려준 가중치를 결과에 곱한다.
//
// 사용 예(패턴 안):
//   void Start(const CameraShakePatternStartParams& params) noexcept override {
//       state_.Start(Info(), params.overrideDuration, params.duration);
//   }
//   void Update(const CameraShakePatternUpdateParams& params,
//               CameraShakePatternUpdateResult& result) noexcept override {
//       result.location = ...;
//       result.ApplyScale(state_.Update(params.deltaSeconds));
//   }
class ROCKS_GAMEPLAY_API CameraShakeState {
public:
    // 시작한다(UE Start). 재생 중 재시작이면 blend out 중이던 만큼 blend in을 앞당기고, 앞에
    // blend out이 없었으면 blend in을 건너뛴다. overrideDuration이면 길이를 Fixed duration으로
    // 바꾼다.
    void Start(const CameraShakeInfo& info, bool overrideDuration = false,
               double duration = 0.0) noexcept;

    // 시간을 dt만큼 보내고 가중치(0–1)를 돌려준다(UE Update). 끝나면 0이고 재생을 끈다.
    double Update(double deltaSeconds) noexcept;

    // 처음부터 absoluteSeconds만큼 간 가중치다(UE Scrub).
    double Scrub(double absoluteSeconds) noexcept;

    // 멈춘다(UE Stop): immediately이거나 blend out이 없으면 바로 끝, 아니면 blend out 시작.
    void Stop(bool immediately) noexcept;

    bool IsPlaying() const noexcept {
        return playing_;
    }

    double ElapsedTime() const noexcept {
        return elapsed_;
    }

    const CameraShakeInfo& Info() const noexcept {
        return info_;
    }

private:
    void InitializePlaying() noexcept;

    CameraShakeInfo info_;
    double elapsed_ = 0.0;
    double blendInTime_ = 0.0;
    double blendOutTime_ = 0.0;
    bool blendingIn_ = false;
    bool blendingOut_ = false;
    bool playing_ = false;
    bool hasBlendIn_ = false;
    bool hasBlendOut_ = false;
};

} // namespace rocks

#pragma once

#include <Gameplay/Camera/Shakes/CameraShakePatternTypes.h>
#include <Gameplay/GameplayTypes.h>

namespace rocks {

// camera shake 패턴이다(UE UCameraShakePattern — Docs/Design/EngineRuntime 37.8.2절). shake
// 인스턴스(CameraShake)가 소유하고 프레임마다 Update로 오프셋을 받는다. 내장 패턴은
// OscillatorCameraShakePattern·CompositeCameraShakePattern이고, 사용자 패턴은 이 클래스를 상속해
// CameraDirector::StartCameraShakePattern으로 넘긴다. 기본 구현은 UE 기본(아무것도 하지 않고 바로
// 끝난 것)이다.
//
// 사용 예(위로 고정 10cm 올리는 패턴 — 정지할 때까지):
//   class LiftPattern final : public CameraShakePattern {
//   public:
//       CameraShakeInfo Info() const noexcept override {
//           return {CameraShakeDurationType::Infinite, 0.0, 0.0, 0.0};
//       }
//       void Update(const CameraShakePatternUpdateParams&,
//                   CameraShakePatternUpdateResult& result) noexcept override {
//           result.location = Vec3d(0.0, 0.0, 10.0);
//       }
//       bool IsFinished() const noexcept override { return stopped_; }
//       void Start(const CameraShakePatternStartParams&) noexcept override { stopped_ = false; }
//       void Stop(bool) noexcept override { stopped_ = true; }
//   private:
//       bool stopped_ = false;
//   };
//
// Stop(true) 뒤에는 IsFinished가 참이어야 한다(정지 즉시 정리한다). 소멸자에서 World를 부르지
// 않는다. 스레드: World의 게임 스레드 전용이다.
class ROCKS_GAMEPLAY_API CameraShakePattern {
public:
    CameraShakePattern() noexcept = default;
    CameraShakePattern(const CameraShakePattern&) = delete;
    CameraShakePattern& operator=(const CameraShakePattern&) = delete;
    virtual ~CameraShakePattern() noexcept = default;

    // 길이·blend 정보다(UE GetShakePatternInfo).
    virtual CameraShakeInfo Info() const noexcept;

    // 시작·재시작한다(UE StartShakePattern).
    virtual void Start(const CameraShakePatternStartParams& params) noexcept;

    // 이번 프레임 오프셋을 result에 쓴다(UE UpdateShakePattern).
    virtual void Update(const CameraShakePatternUpdateParams& params,
                        CameraShakePatternUpdateResult& result) noexcept;

    // 처음부터 params.deltaSeconds(절대 시간)까지 간 오프셋을 쓴다(UE ScrubShakePattern).
    virtual void Scrub(const CameraShakePatternUpdateParams& params,
                       CameraShakePatternUpdateResult& result) noexcept;

    // 끝났는지다(UE IsFinished — 기본 참).
    virtual bool IsFinished() const noexcept;

    // 멈춘다(UE StopShakePattern). immediately가 아니면 blend out한다.
    virtual void Stop(bool immediately) noexcept;

    // 끝난 뒤 정리한다(UE TeardownShakePattern).
    virtual void Teardown() noexcept;
};

} // namespace rocks

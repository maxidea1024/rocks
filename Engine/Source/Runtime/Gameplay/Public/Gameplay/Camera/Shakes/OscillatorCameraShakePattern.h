#pragma once

#include <Gameplay/Camera/Shakes/CameraShakePattern.h>
#include <Gameplay/Camera/Shakes/CameraShakePatternSettings.h>
#include <Gameplay/Camera/Shakes/CameraShakeState.h>

namespace rocks {

// 내장 Wave·Perlin shake 패턴이다(UE UWaveOscillatorCameraShakePattern·
// UPerlinNoiseCameraShakePattern — Docs/Design/EngineRuntime 37.8.2절). 설정 값 하나를 복사해
// 만든다. 진동자마다 위상·offset을 시간 × 주파수만큼 나아가 값을 내고, 상태(CameraShakeState)
// 가중치를 곱한다.
//
// 사용 예(사용자 패턴 안에서 내장 패턴을 쓰거나 시험에서):
//   OscillatorCameraShakePattern pattern(settings);
//   RandomStream random(seed);
//   pattern.Start(CameraShakePatternStartParams(random));
//   CameraShakePatternUpdateParams params(view);
//   params.deltaSeconds = dt;
//   CameraShakePatternUpdateResult result;
//   pattern.Update(params, result);
class ROCKS_GAMEPLAY_API OscillatorCameraShakePattern final : public CameraShakePattern {
public:
    // 진동자 칸 순서다(x·y·z·pitch·yaw·roll·fov).
    static constexpr uint32 ChannelCount = 7;

    explicit OscillatorCameraShakePattern(const CameraShakePatternSettings& settings) noexcept
        : settings_(settings) {
    }

    const CameraShakePatternSettings& Settings() const noexcept {
        return settings_;
    }

    CameraShakeInfo Info() const noexcept override;
    void Start(const CameraShakePatternStartParams& params) noexcept override;
    void Update(const CameraShakePatternUpdateParams& params,
                CameraShakePatternUpdateResult& result) noexcept override;
    void Scrub(const CameraShakePatternUpdateParams& params,
               CameraShakePatternUpdateResult& result) noexcept override;
    bool IsFinished() const noexcept override;
    void Stop(bool immediately) noexcept override;
    void Teardown() noexcept override;

private:
    void Oscillate(double deltaSeconds, CameraShakePatternUpdateResult& result) noexcept;

    CameraShakePatternSettings settings_;
    CameraShakeState state_;
    double initialOffsets_[ChannelCount] = {};
    double offsets_[ChannelCount] = {};
};

} // namespace rocks

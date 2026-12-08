#pragma once

#include <Base/Types.h>
#include <Gameplay/Camera/Shakes/CameraShakeOscillator.h>
#include <Gameplay/Camera/Shakes/CameraShakePatternKind.h>
#include <Meta/Annotations.h>

namespace rocks {

// 내장 shake 패턴 하나의 값이다(UE USimpleCameraShakePattern·UWaveOscillatorCameraShakePattern·
// UPerlinNoiseCameraShakePattern — Docs/Design/EngineRuntime 37.8.1절). 기본값은 UE 기본값이다:
// 위치만 흔들고(회전 진폭 배율 0, fov 진폭 0) 1초 동안 0.2초 blend in·out한다.
//
// 위치 오프셋은 cm, 회전은 도, fov는 도다. duration이 0 이하면 끝나지 않는다(정지해야 끝난다).
//
// 사용 예(0.5초 동안 세로로 흔드는 Wave):
//   CameraShakePatternSettings bump;
//   bump.kind = CameraShakePatternKind::WaveOscillator;
//   bump.duration = 0.5;
//   bump.x.amplitude = 0.0;
//   bump.y.amplitude = 0.0;
//   bump.z.amplitude = 5.0;   // cm
//   bump.z.frequency = 10.0;  // Hz
ROCKS_STRUCT()
struct CameraShakePatternSettings {
    ROCKS_GENERATED_BODY()

    // UE 생성자 기본값(위치만 흔든다)이다.
    static constexpr double DefaultDuration = 1.0;
    static constexpr double DefaultBlendTime = 0.2;

    ROCKS_PROPERTY(Edit, Category = "Pattern", Help = "Built-in pattern kind.")
    CameraShakePatternKind kind = CameraShakePatternKind::PerlinNoise;
    ROCKS_PROPERTY(Edit, Category = "Timing", Units = "Seconds",
                   Help = "Duration in seconds. Zero or less plays until stopped.")
    double duration = DefaultDuration;
    ROCKS_PROPERTY(Edit, Category = "Timing", Units = "Seconds", Min = 0,
                   Help = "Blend-in time in seconds.")
    double blendInTime = DefaultBlendTime;
    ROCKS_PROPERTY(Edit, Category = "Timing", Units = "Seconds", Min = 0,
                   Help = "Blend-out time in seconds.")
    double blendOutTime = DefaultBlendTime;
    ROCKS_PROPERTY(Edit, Category = "Location",
                   Help = "Amplitude multiplier for all location "
                          "oscillators.")
    double locationAmplitudeMultiplier = 1.0;
    ROCKS_PROPERTY(Edit, Category = "Location",
                   Help = "Frequency multiplier for all location "
                          "oscillators.")
    double locationFrequencyMultiplier = 1.0;
    ROCKS_PROPERTY(Edit, Category = "Location", Help = "Oscillation along the X axis (cm).")
    CameraShakeOscillator x;
    ROCKS_PROPERTY(Edit, Category = "Location", Help = "Oscillation along the Y axis (cm).")
    CameraShakeOscillator y;
    ROCKS_PROPERTY(Edit, Category = "Location", Help = "Oscillation along the Z axis (cm).")
    CameraShakeOscillator z;
    ROCKS_PROPERTY(Edit, Category = "Rotation",
                   Help = "Amplitude multiplier for all rotation "
                          "oscillators.")
    double rotationAmplitudeMultiplier = 0.0;
    ROCKS_PROPERTY(Edit, Category = "Rotation",
                   Help = "Frequency multiplier for all rotation "
                          "oscillators.")
    double rotationFrequencyMultiplier = 1.0;
    ROCKS_PROPERTY(Edit, Category = "Rotation", Help = "Pitch oscillation (degrees).")
    CameraShakeOscillator pitch;
    ROCKS_PROPERTY(Edit, Category = "Rotation", Help = "Yaw oscillation (degrees).")
    CameraShakeOscillator yaw;
    ROCKS_PROPERTY(Edit, Category = "Rotation", Help = "Roll oscillation (degrees).")
    CameraShakeOscillator roll;
    ROCKS_PROPERTY(Edit, Category = "FOV", Help = "Field of view oscillation (degrees).")
    CameraShakeOscillator fov{0.0, 1.0, WaveOscillatorOffset::Random};
};

} // namespace rocks

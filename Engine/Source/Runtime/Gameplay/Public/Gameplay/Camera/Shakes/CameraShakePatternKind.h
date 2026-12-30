#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 내장 shake 패턴 종류다(UE UWaveOscillatorCameraShakePattern·UPerlinNoiseCameraShakePattern —
// 37.8.2절).
ROCKS_ENUM()
enum class CameraShakePatternKind : uint8 {
    WaveOscillator,
    PerlinNoise
};

} // namespace rocks

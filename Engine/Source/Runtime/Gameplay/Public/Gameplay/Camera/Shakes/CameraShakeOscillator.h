#pragma once

#include <Base/Types.h>
#include <Gameplay/Camera/Shakes/WaveOscillatorOffset.h>
#include <Meta/Annotations.h>

namespace rocks {

// shake 진동자 하나다(UE FWaveOscillator·FPerlinNoiseShaker — 37.8.1절). 값은
// amplitude × sin(위상)(Wave) 또는 amplitude × PerlinNoise1D(offset)(Perlin)이고, 위상·offset은
// 초마다 frequency(Wave는 × 2π)만큼 나아간다. initialOffset은 Wave만 쓴다.
ROCKS_STRUCT()
struct CameraShakeOscillator {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY(Edit, Category = "Oscillation", Help = "Amplitude of the oscillation.")
    double amplitude = 1.0;
    ROCKS_PROPERTY(Edit, Category = "Oscillation", Help = "Frequency of the oscillation.")
    double frequency = 1.0;
    ROCKS_PROPERTY(Edit, Category = "Oscillation",
                   Help = "Initial phase of a wave oscillator (perlin noise ignores it).")
    WaveOscillatorOffset initialOffset = WaveOscillatorOffset::Random;
};

} // namespace rocks

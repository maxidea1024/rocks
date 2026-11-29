#pragma once

#include <Base/Types.h>

namespace rocks::ui {

// 단위 종류다(UE EUnitType). 같은 종류끼리만 바꾼다.
enum class NumericUnitType : uint8 {
    Distance,
    Angle,
    Speed,
    AngularSpeed,
    Acceleration,
    Temperature,
    Mass,
    Density,
    Force,
    Torque,
    Impulse,
    PositionalImpulse,
    Loudness,
    Frequency,
    DataSize,
    LuminousFlux,
    LuminousIntensity,
    Illuminance,
    Luminance,
    Time,
    PixelDensity,
    Multipliers,
    ExposureValue,
    Stress,
    None
};

} // namespace rocks::ui

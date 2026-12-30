#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Math/RandomStream.h>
#include <Curves/TangentCurve.h>

// 커브 포트 시험의 무작위 커브다(Docs/Design/Plume/09-DataPorts/09.11-Pu8eCurvePorts.ko.md
// 9.11.12절 — LUT 시험과 포트 시험이 같이 쓴다).
namespace rocks::plume_curve_test {

inline constexpr uint32 MaxKeysPerCurve = 12;
inline constexpr float KeyTimeStart = -2.0f;
inline constexpr float KeyTimeStartRange = 4.0f;
inline constexpr float KeyTimeStepMin = 0.05f;
inline constexpr float KeyTimeStepMax = 1.5f;
inline constexpr float KeyValueRange = 5.0f;
inline constexpr float TangentRange = 4.0f;
inline constexpr float TangentWeightMax = 2.0f;
inline constexpr uint32 InterpCount = 3;
inline constexpr uint32 TangentModeCount = 3;
inline constexpr uint32 TangentWeightCount = 4;
inline constexpr uint32 ExtrapolationCount = 5;
inline constexpr uint32 DefaultValueOdds = 4;

// 무작위 키 커브를 만든다(키 0–12개, 보간·접선·가중치·외삽·기본값 모두 무작위).
inline bool FillRandomCurve(RandomStream& random, TangentCurve& curve) noexcept {
    curve.Reset();
    curve.preExtrapolation =
        static_cast<CurveExtrapolation>(random.NextUInt32Below(ExtrapolationCount));
    curve.postExtrapolation =
        static_cast<CurveExtrapolation>(random.NextUInt32Below(ExtrapolationCount));
    if (random.NextUInt32Below(DefaultValueOdds) == 0) {
        curve.defaultValue = random.NextFloatInRange(-KeyValueRange, KeyValueRange);
    } else {
        curve.defaultValue.Reset();
    }

    const uint32 keyCount = random.NextUInt32Below(MaxKeysPerCurve + 1);
    TangentCurveKey keys[MaxKeysPerCurve];
    float time = KeyTimeStart + random.NextFloat01() * KeyTimeStartRange;
    for (uint32 index = 0; index < keyCount; ++index) {
        TangentCurveKey& key = keys[index];
        key.time = time;
        key.value = random.NextFloatInRange(-KeyValueRange, KeyValueRange);
        key.interp = static_cast<CurveInterp>(random.NextUInt32Below(InterpCount));
        key.tangentMode = static_cast<CurveTangentMode>(random.NextUInt32Below(TangentModeCount));
        key.tangentWeight =
            static_cast<CurveTangentWeight>(random.NextUInt32Below(TangentWeightCount));
        key.arriveTangent = random.NextFloatInRange(-TangentRange, TangentRange);
        key.arriveTangentWeight = random.NextFloatInRange(0.0f, TangentWeightMax);
        key.leaveTangent = random.NextFloatInRange(-TangentRange, TangentRange);
        key.leaveTangentWeight = random.NextFloatInRange(0.0f, TangentWeightMax);
        time += random.NextFloatInRange(KeyTimeStepMin, KeyTimeStepMax);
    }

    return curve.TrySetKeys(Span<const TangentCurveKey>(keys, keyCount)).IsOk();
}

} // namespace rocks::plume_curve_test

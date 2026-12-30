#pragma once

#include "PlumeFunctionBench.h"

#include <Platform/Memory.h>

// Normalize Distance Range 기대값이다(Docs/Design/Plume/06-ScriptGraphAndCompile/
// 06.12.16-AddVelocity.ko.md "PU4f2c2 함수 넷" 식, 그래프 차례 — Direction And Length Safe는 probe
// bit). 거리 함수 시험과 Add Velocity 시험이 같이 쓴다.
namespace rocks::plume_cook_test {

// Normalize Distance Range의 분모 하한(그래프 리터럴 0.0001)과 Direction And Length Safe 문턱
// 1e−5의 bit다.
inline constexpr float DistanceDenominatorFloor = 1.0e-4f;
inline constexpr uint32 DistanceThresholdBits = 0x3727C5ACu;

// Normalize Distance Range 한 경우다(UE 기본값: 위치 0, Distance 100, Fallback (0, 0, 1)).
struct DistanceRangeCase {
    VmVec3 start;
    VmVec3 end;
    float distance = 100.0f;
    VmVec3 fallback{{0.0f, 0.0f, 1.0f}};
};

// Normalize Distance Range 기대값이다(06.12.16절 식, 그래프 차례).
struct DistanceRangeExpected {
    float range = 0.0f;
    float inverse = 0.0f;
    VmVec3 vector;
    bool within = false;
};

inline DistanceRangeExpected DistanceRangeOf(const DistanceRangeCase& test,
                                             FunctionProbes& probes) noexcept {
    VmVec3 difference;
    for (usize axis = 0; axis < VmVector3; ++axis) {
        difference.v[axis] = test.start.v[axis] - test.end.v[axis];
    }

    DistanceRangeExpected out;
    float length = 0.0f;
    bool below = false;
    probes.SafeDirection(difference, test.fallback, platform::BitCast<float>(DistanceThresholdBits),
                         out.vector, length, below);
    const float chosen = below ? 0.0f : length;
    const float nearest = VmMin(chosen, test.distance);
    const float denominator = VmMax(test.distance, DistanceDenominatorFloor);
    out.range = VmClamp(VmDiv(nearest, denominator), 0.0f, 1.0f);
    out.inverse = 1.0f - out.range;
    out.within = chosen <= test.distance;
    return out;
}

} // namespace rocks::plume_cook_test

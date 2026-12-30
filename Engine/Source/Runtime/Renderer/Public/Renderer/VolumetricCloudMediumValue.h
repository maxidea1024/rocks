#pragma once

#include <Core/Math/Vector3.h>

namespace rocks::render {

// 구름 매질의 값이다. 머티리얼이 낸 그대로이고 자르기(소멸·발광 [0, 65000], albedo [0, 1], NaN은
// 0)는 추적이 한다.
struct VolumetricCloudMediumValue {
    // 보수 밀도다. 0 이하이면 그 점은 비었고 나머지 값을 읽지 않는다
    // (VolumetricCloudMediumUse::RayValues는 읽는다).
    double conservativeDensity = 1.0;
    // 소멸(1/m), albedo, 발광(휘도/m)이다.
    Vec3d extinction;
    Vec3d albedo;
    Vec3d emissive;
    // 먼 하늘빛에 곱하는 값이다. overridesAmbientOcclusion일 때만 읽는다.
    double ambientOcclusion = 1.0;
    // 위상 g 둘과 섞는 비율이다.
    double phaseG = 0.0;
    double phaseG2 = 0.0;
    double phaseBlend = 0.0;
    // 다중 산란 배율(산란, 소멸, 위상)이다.
    double multiScatteringScattering = 1.0;
    double multiScatteringExtinction = 1.0;
    double multiScatteringPhase = 1.0;
};

} // namespace rocks::render

#pragma once

#include <Core/Containers/Array.h>
#include <Core/Math/Color.h>
#include <IgnisCore/Scene/BakeLightMobility.h>
#include <StaticLighting/LightBakeKey.h>

namespace rocks {

// 굽기 장면의 하늘이다(Docs/Design/Ignis 4.3·14.8.3절). faces는 RGBA32F cube 여섯 면(+X·−X·+Y·
// −Y·+Z·−Z 순서, 면마다 resolution², 행 우선)이다. 중요도 CDF는 파생 값이라 담지 않는다(worker가
// 만든다).
struct BakeSky {
    explicit BakeSky(Allocator& allocator) noexcept : faces(allocator) {
    }

    LightBakeKey key;
    BakeLightMobility mobility = BakeLightMobility::Static;
    // UE Scene.cpp:617과 같다.
    bool castShadow = true;
    // cube 한 변(texel, 1 이상)이다.
    uint32 resolution = 0;
    Array<LinearColor> faces;
    bool lowerHemisphereIsBlack = true;
    LinearColor lowerHemisphereColor = LinearColor::Black();
    // 광원 색이다(선형 — UE GPU Lightmass는 색 × 세기를 cube에 곱한다, Scene.cpp:625).
    LinearColor color = LinearColor::White();
    float intensity = 1.0f;
    float indirectLightingIntensity = 1.0f;
};

} // namespace rocks

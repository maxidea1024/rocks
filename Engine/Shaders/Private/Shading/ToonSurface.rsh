// Toon 표면의 값이다(Docs/Design/ToonShading 6절). ShadingParameters(Shading/SurfaceShading.rsh)가 TOON_SHADING이 1일
// 때 들고, Shading/ToonShading.rsh의 ApplyToonSurface가 profile atlas에서 픽셀마다 한 번 채운다.
//
// 패턴 UV와 profile 번호의 32 bit 묶음도 여기 있다. GBuffer D와 다층 저장이 같은 묶음을 쓴다: bit 0–11 U, 12–23 V, 24–31
// profile 번호. UE PackToonCustomData와 자리가 같고, 자르지 않고 반올림한다(다시 묶어도 값이 그대로다).
#pragma once

#include "/Engine/Private/Math/BitPacking.rsh"

struct ToonSurface {
    // profile atlas slice와 atlas 폭 N이다.
    uint slice;
    float resolution;
    // 확산 ramp가 그림자를 담는가다.
    bool includeShadow;
    // 확산·반사 ramp 자리에 더하는 패턴 값(세기 × (표본 × 2 − 1))이다.
    float diffuseOffset;
    float specularOffset;
    // 그림자 소멸 계수(1/cm)다.
    float shadowExtinction;
    // 빗금 세기(0이면 빗금 없음)와 이 픽셀의 빗금 네 단계다.
    float hatchingStrength;
    float4 hatching;
    // 간접 확산·반사 배율과 간접 반사 ramp 반복이다.
    float diffuseIndirectScale;
    float specularIndirectScale;
    float reflectionRepetition;
    // 이방성(−1–1)과 world 접선이다. GBuffer에는 없어 Deferred는 0이다(결정 TOD3).
    float anisotropy;
    float3 tangent;
};

ToonSurface DefaultToonSurface() {
    ToonSurface toon;
    toon.slice = 0u;
    toon.resolution = 0.0;
    toon.includeShadow = false;
    toon.diffuseOffset = 0.0;
    toon.specularOffset = 0.0;
    toon.shadowExtinction = 0.0;
    toon.hatchingStrength = 0.0;
    toon.hatching = float4(1.0, 1.0, 1.0, 1.0);
    toon.diffuseIndirectScale = 1.0;
    toon.specularIndirectScale = 1.0;
    toon.reflectionRepetition = 0.0;
    toon.anisotropy = 0.0;
    toon.tangent = float3(1.0, 0.0, 0.0);
    return toon;
}

// 패턴 UV([0, 1])와 profile 값(번호 / 255)을 묶는다.
uint PackToonPattern(float2 patternUv, float profile) {
    return EncodeUnorm(patternUv.x, 12u) | (EncodeUnorm(patternUv.y, 12u) << 12) | (EncodeUnorm(profile, 8u) << 24);
}

float2 UnpackToonPatternUv(uint packed) {
    return float2(DecodeUnorm(packed & 0xFFFu, 12u), DecodeUnorm((packed >> 12) & 0xFFFu, 12u));
}

float UnpackToonProfile(uint packed) {
    return DecodeUnorm(packed >> 24, 8u);
}

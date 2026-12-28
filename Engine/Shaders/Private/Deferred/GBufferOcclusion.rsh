// GBuffer C 알파의 부호화다(Docs/Design/Renderer 30.6.8절 RS7e3 — UE EncodeIndirectIrradiance·DecodeIndirectIrradiance,
// DeferredShadingCommon.ush). 구운 조명이 없는 view는 머티리얼 AO를, 있는 view는 AO를 곱한 간접 조도를 담는다. 규칙은
// 인자로 받는다: View 상수를 묶지 않는 pass도 쓰기 때문이다. CPU 짝은 Renderer/GBufferEncoding.h다.
#pragma once

// 알파를 푸는 규칙이다.
struct GBufferOcclusionStorage {
    // 간접 조도를 담는가다(거짓이면 AO).
    bool bakedLighting;
    float preExposure;
    // 부호화한 간접 조도에 더하는 값이다(쓰는 pass만).
    float dither;
};

// log2(L + 2^-8) / 16 + 0.5다. 조도 0은 0이고, 16단계(2^-8 – 2^8)를 고르게 나눈다.
static const float GBufferIrradianceLogBlackPoint = 0.00390625;
static const float GBufferIrradianceLogRange = 16.0;
static const float GBufferIrradianceLogBias = 0.5;

// AO를 담는 규칙이다(구운 조명이 없는 view와 같다). 두 값이 모두 0인 화소는 어느 규칙으로 써도 0이다.
GBufferOcclusionStorage PlainGBufferOcclusion() {
    GBufferOcclusionStorage storage;
    storage.bakedLighting = false;
    storage.preExposure = 1.0;
    storage.dither = 0.0;
    return storage;
}

float EncodeGBufferIrradiance(float irradiance, float exposure) {
    return log2(irradiance * exposure + GBufferIrradianceLogBlackPoint) / GBufferIrradianceLogRange +
           GBufferIrradianceLogBias;
}

float DecodeGBufferIrradiance(float encoded, float exposure) {
    const float logValue = encoded * GBufferIrradianceLogRange - GBufferIrradianceLogBias * GBufferIrradianceLogRange;
    return max(exp2(logValue) - GBufferIrradianceLogBlackPoint, 0.0) / exposure;
}

float EncodeGBufferOcclusion(float ambientOcclusion, float indirectIrradiance, GBufferOcclusionStorage storage) {
    float encoded = ambientOcclusion;
    if (storage.bakedLighting) {
        encoded = EncodeGBufferIrradiance(indirectIrradiance * ambientOcclusion, storage.preExposure) + storage.dither;
    }

    return encoded;
}

// x = AO, y = 간접 조도다. 담지 않은 쪽은 1이다.
float2 DecodeGBufferOcclusion(float encoded, GBufferOcclusionStorage storage) {
    float2 decoded = float2(encoded, 1.0);
    if (storage.bakedLighting) {
        decoded = float2(1.0, DecodeGBufferIrradiance(encoded, storage.preExposure));
    }

    return decoded;
}

// 경로 추적이 표면마다 더 받는 모델의 세부다(Docs/Design/RayScene 12.2절). 확산색, F0, 거칠기, 법선, 셰이딩 모델은
// RaySurface.rsh의 것이다. 자리는 투과(RaySurfaceTransparency.rsh)의 바로 뒤이고, 시작 byte와 간격이 같다.
//
// slab의 칸은 여러 겹 표면의 뜻 그대로다. slab이 아닌 모델은 칸을 빌려 쓴다.
//   Cloth: hazeWeight = fuzz의 비율(CustomData0), fuzzColor = fuzz 색
//   Eye: hazeWeight = 홍채 마스크, tangent = 홍채 법선, secondNormal = caustic 법선(홍채까지의 거리가 들어 있다)
//   Hair: hazeRoughness = 산란(Metallic), fuzzColor = base color, fuzzAmount = specular
//
// 사용 예:
//   StoreRaySurfaceDetail(raySurfacesOutput, firstByte, slot, detail);
//   const RaySurfaceDetail detail = LoadRaySurfaceDetail(raySurfaces, firstByte, slot);
#pragma once

#include "/Engine/Private/Layered/LayeredSurfaceTypes.rsh"
#include "/Engine/Private/RayTracing/RaySurface.rsh"
#include "/Engine/Shared/RaySceneLayout.h"

// 첫 word: LayeredState* bit들, 단순 clear coat, 위층의 coverage다.
static const uint RaySurfaceDetailStateMask = 0x7FFFFu;
static const uint RaySurfaceDetailClearCoat = 0x80000u;
static const uint RaySurfaceDetailCoverageShift = 20u;
static const uint RaySurfaceDetailCoverageBits = 12u;

struct RaySurfaceDetail {
    // weight는 표면 전체에 곱하는 무게다. diffuseAlbedo, f0, roughness, thickness, clearCoatBottomNormal은 담지 않는다.
    LayeredSlab slab;
    // 이방성의 접선이다.
    float3 tangent;
    // clear coat의 아래 법선이다.
    float3 secondNormal;
};

RaySurfaceDetail DefaultRaySurfaceDetail(float3 normal) {
    RaySurfaceDetail detail;
    detail.slab = DefaultLayeredSlab();
    detail.tangent = float3(1.0, 0.0, 0.0);
    detail.secondNormal = normal;
    return detail;
}

// 버퍼에 있는 모습이다(12.2절의 표).
struct RaySurfaceDetailWords {
    uint4 values[4];
};

uint PackRayDetailWeights(float first, float second, float third, float fourth) {
    return EncodeUnorm(saturate(first), 8u) | (EncodeUnorm(saturate(second), 8u) << 8u) |
           (EncodeUnorm(saturate(third), 8u) << 16u) | (EncodeUnorm(saturate(fourth), 8u) << 24u);
}

RaySurfaceDetailWords PackRaySurfaceDetail(RaySurfaceDetail detail) {
    const LayeredSlab slab = detail.slab;
    RaySurfaceDetailWords words;
    const uint state = (slab.state & RaySurfaceDetailStateMask) |
                       (slab.simpleClearCoat ? RaySurfaceDetailClearCoat : 0u) |
                       (EncodeUnorm(saturate(slab.coverageAbove), RaySurfaceDetailCoverageBits)
                        << RaySurfaceDetailCoverageShift);
    const uint second = EncodeUnorm(saturate(slab.hazeRoughness), 16u) |
                        (EncodeUnorm(saturate(slab.hazeWeight), 16u) << 16u);
    words.values[0] = uint4(state, PackRaySurfaceColor(slab.f90), second, PackRaySurfaceNormal(detail.tangent));
    const uint small = PackRayDetailWeights(slab.fuzzAmount, slab.fuzzRoughness, slab.specularProfile,
                                            float(slab.scatterProfile) / 255.0);
    words.values[1] = uint4(PackRaySurfaceNormal(detail.secondNormal), PackRaySurfaceColor(slab.fuzzColor), small,
                            PackRaySurfaceColor(slab.transmittanceAbove));
    // half의 최댓값이다.
    const float3 path = min(max(slab.meanFreePath, 0.0), 65504.0);
    const float3 weight = min(max(slab.weight, 0.0), 65504.0);
    const uint last = f32tof16(weight.z) | (EncodeUnorm(saturate(slab.scatterRadius), 8u) << 16u) |
                      (uint(round(clamp(slab.anisotropy, -1.0, 1.0) * 127.0) + 128.0) << 24u);
    words.values[2] = uint4(PackHalf2(path.xy), PackHalf2(float2(path.z, slab.phaseAnisotropy)),
                            PackHalf2(weight.xy), last);
    const uint2 uv = EncodeLayeredGlintUv(slab.glintUv);
    words.values[3] = uint4(PackHalf2(float2(slab.glintDensity, slab.glintUvDx.x)),
                            PackHalf2(float2(slab.glintUvDx.y, slab.glintUvDy.x)),
                            f32tof16(slab.glintUvDy.y) | (uv.x << 16u), (uv.x >> 16u) | (uv.y << 8u));
    return words;
}

RaySurfaceDetail UnpackRaySurfaceDetail(RaySurfaceDetailWords words) {
    const uint4 first = words.values[0];
    const uint4 second = words.values[1];
    const uint4 third = words.values[2];
    const uint4 fourth = words.values[3];
    RaySurfaceDetail detail = DefaultRaySurfaceDetail(UnpackRaySurfaceNormal(second.x));
    detail.tangent = UnpackRaySurfaceNormal(first.w);
    detail.slab.state = first.x & RaySurfaceDetailStateMask;
    detail.slab.simpleClearCoat = (first.x & RaySurfaceDetailClearCoat) != 0u;
    detail.slab.coverageAbove = DecodeUnorm(first.x >> RaySurfaceDetailCoverageShift, RaySurfaceDetailCoverageBits);
    detail.slab.f90 = UnpackRaySurfaceColor(first.y);
    detail.slab.hazeRoughness = DecodeUnorm(first.z & 0xFFFFu, 16u);
    detail.slab.hazeWeight = DecodeUnorm(first.z >> 16u, 16u);
    detail.slab.fuzzColor = UnpackRaySurfaceColor(second.y);
    detail.slab.fuzzAmount = DecodeUnorm(second.z & 0xFFu, 8u);
    detail.slab.fuzzRoughness = DecodeUnorm((second.z >> 8u) & 0xFFu, 8u);
    detail.slab.specularProfile = DecodeUnorm((second.z >> 16u) & 0xFFu, 8u);
    detail.slab.scatterProfile = second.z >> 24u;
    detail.slab.transmittanceAbove = UnpackRaySurfaceColor(second.w);
    const float2 pathEnd = UnpackHalf2(third.y);
    detail.slab.meanFreePath = float3(UnpackHalf2(third.x), pathEnd.x);
    detail.slab.phaseAnisotropy = pathEnd.y;
    detail.slab.weight = float3(UnpackHalf2(third.z), f16tof32(third.w));
    detail.slab.scatterRadius = DecodeUnorm((third.w >> 16u) & 0xFFu, 8u);
    // 128이 정확히 0이다.
    detail.slab.anisotropy = (float(third.w >> 24u) - 128.0) / 127.0;
    const float2 glint = UnpackHalf2(fourth.x);
    const float2 glintMiddle = UnpackHalf2(fourth.y);
    detail.slab.glintDensity = glint.x;
    detail.slab.glintUvDx = float2(glint.y, glintMiddle.x);
    detail.slab.glintUvDy = float2(glintMiddle.y, f16tof32(fourth.z));
    detail.slab.glintUv = DecodeLayeredGlintUv(uint2((fourth.z >> 16u) | ((fourth.w & 0xFFu) << 16u), fourth.w >> 8u));
    return detail;
}

uint RaySurfaceDetailAddress(uint firstByte, uint slot) {
    return firstByte + slot * RaySurfacePathBytes + RaySurfaceTransparencyBytes;
}

void StoreRaySurfaceDetail(RWByteAddressBuffer output, uint firstByte, uint slot, RaySurfaceDetail detail) {
    const uint address = RaySurfaceDetailAddress(firstByte, slot);
    const RaySurfaceDetailWords words = PackRaySurfaceDetail(detail);
    [unroll]
    for (uint index = 0u; index < 4u; ++index) {
        output.Store4(address + index * 16u, words.values[index]);
    }
}

RaySurfaceDetail LoadRaySurfaceDetail(ByteAddressBuffer surfaces, uint firstByte, uint slot) {
    const uint address = RaySurfaceDetailAddress(firstByte, slot);
    RaySurfaceDetailWords words;
    [unroll]
    for (uint index = 0u; index < 4u; ++index) {
        words.values[index] = surfaces.Load4(address + index * 16u);
    }

    return UnpackRaySurfaceDetail(words);
}

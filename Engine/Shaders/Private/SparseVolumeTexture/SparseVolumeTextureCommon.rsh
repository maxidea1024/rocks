// sparse volume texture 표본 함수다(Docs/Design/Renderer 48.10절 1 — UE 5.8 SparseVolumeTextureCommon.ush와 같은 식).
// 소비 셰이더(머티리얼 lowering·HV·표본 대조 CS)가 page table(Texture3D<uint>)·tile 텍스처 A·B(Texture3D<float4>)·
// bilinear·clamp 샘플러·packed uniform 두 uint4(48.8절 9 — C++ MakeSparseVolumeTexturePackedUniforms)를 받아 부른다.
//
// 사용 예:
//   const SparseVolumeTextureUniforms svt = SparseVolumeTextureUnpackUniforms(packed0, packed1);
//   const float mip = SparseVolumeTextureCalculateMipLevel(svt, ddx(uvw), ddy(uvw), 0.0, svPosition.xy,
//                                                          frameIndexMod8);
//   const float4 a = SparseVolumeTextureSample(pageTable, tileA, tileB, tileASampler, tileBSampler, svt, uvw,
//                                              SparseVolumeTextureAddressWrap, SparseVolumeTextureAddressWrap,
//                                              SparseVolumeTextureAddressWrap, mip, 0);
#pragma once

#include "/Engine/Private/Math/ScreenNoise.rsh"

// tile 한 축 voxel 수·테두리·덧댄 tile 한 축 voxel 수다(C++ GraphicsTypes SparseVolumeTileSize·…TileBorder·
// …TilePaddedSize).
static const uint SparseVolumeTextureTileSize = 16u;
static const uint SparseVolumeTextureTileBorder = 1u;
static const uint SparseVolumeTextureTilePaddedSize = 18u;

// 주소 모드다(UE SVTADDRESSMODE_* 값 — lowering이 상수로 넣는다).
static const uint SparseVolumeTextureAddressClamp = 0u;
static const uint SparseVolumeTextureAddressWrap = 1u;
static const uint SparseVolumeTextureAddressMirror = 2u;

// 두 mip 표본의 선형 보간을 쓰는가(UE 기본 1). 0이면 mip에 잡음을 더하고 첫 mip만 읽는다(UE 확률 mip).
#ifndef SPARSE_VOLUME_TEXTURE_SOFTWARE_LINEAR_MIP_FILTERING
#define SPARSE_VOLUME_TEXTURE_SOFTWARE_LINEAR_MIP_FILTERING 1
#endif

float SparseVolumeTextureApplyAddressModeMirror(float v) {
    const float t = frac(v * 0.5) * 2.0;
    return 1.0 - abs(t - 1.0);
}

// Clamp는 1이 아니라 1 − 1/65536까지다: floor(uvw × page 해상도)가 page table 끝을 넘지 않게 한다(tile 테두리가
// 있어 표본 값은 거의 같다).
float SparseVolumeTextureApplyAddressMode(float v, uint mode) {
    const float maxTextureSize = 65536.0;
    if (mode == SparseVolumeTextureAddressWrap) {
        return frac(v);
    }

    if (mode == SparseVolumeTextureAddressMirror) {
        return SparseVolumeTextureApplyAddressModeMirror(v);
    }

    return clamp(v, 0.0, 1.0 - 1.0 / maxTextureSize);
}

float3 SparseVolumeTextureApplyAddressMode(float3 uvw, uint addressU, uint addressV, uint addressW) {
    return float3(SparseVolumeTextureApplyAddressMode(uvw.x, addressU),
                  SparseVolumeTextureApplyAddressMode(uvw.y, addressV),
                  SparseVolumeTextureApplyAddressMode(uvw.z, addressW));
}

// packed uniform을 푼 값이다(page 해상도·page table offset·tile 텍스처 texel 크기·프레임 index·상주 최고 mip).
struct SparseVolumeTextureUniforms {
    float3 volumePageResolution;
    float3 pageTableOffset;
    float3 tileDataTexelSize;
    int frameIndex;
    int highestMipLevel;
};

SparseVolumeTextureUniforms SparseVolumeTextureUnpackUniforms(uint4 packed0, uint4 packed1) {
    SparseVolumeTextureUniforms result;
    result.volumePageResolution = asfloat(packed0.xyz);
    result.pageTableOffset.x = float(packed0.w & 0x7FFu);
    result.pageTableOffset.y = float((packed0.w >> 11u) & 0x7FFu);
    result.pageTableOffset.z = float((packed0.w >> 22u) & 0x3FFu);
    result.tileDataTexelSize = asfloat(packed1.xyz);
    result.frameIndex = int(packed1.w & 0xFFFFu);
    result.highestMipLevel = int((packed1.w >> 16u) & 0xFFFFu);
    return result;
}

// voxel 단위 미분 길이의 log2 + bias다(0 아래는 0). frameIndexMod8은 확률 mip 잡음만 쓴다(UE는 View에서 읽는다).
float SparseVolumeTextureCalculateMipLevel(SparseVolumeTextureUniforms uniforms, float3 uvwDdx, float3 uvwDdy,
                                           float mipBias, float2 svPositionXY, uint frameIndexMod8) {
    const float3 resolution = uniforms.volumePageResolution * float(SparseVolumeTextureTileSize);
    const float3 texCoordDdx = uvwDdx * resolution;
    const float3 texCoordDdy = uvwDdy * resolution;
    const float maxLengthSquared = max(dot(texCoordDdx, texCoordDdx), dot(texCoordDdy, texCoordDdy));
    const float computedMipLevel = 0.5 * log2(max(maxLengthSquared, 1e-8));
#if SPARSE_VOLUME_TEXTURE_SOFTWARE_LINEAR_MIP_FILTERING
    const float noise = 0.0;
#else
    const float noise = InterleavedGradientNoise(svPositionXY, frameIndexMod8);
#endif
    return max(0.0, computedMipLevel + mipBias + noise);
}

// page table 좌표(mip 공간)의 tile 텍스처 voxel 좌표다. 항목의 실제 mip이 요청 mip보다 높으면(아직 안 온 tile)
// 좌표를 2^(차이)로 나눠 부모 tile 안 위치를 읽는다.
float3 SparseVolumeTextureGetVoxelCoord(Texture3D<uint> pageTable, SparseVolumeTextureUniforms uniforms,
                                        float3 pageTableCoord, int mipLevel) {
    const uint packedTileCoord = pageTable.Load(int4(int3(floor(pageTableCoord)), mipLevel)).x;
    const int3 tileCoord =
        int3(packedTileCoord & 0xFFu, (packedTileCoord >> 8u) & 0xFFu, (packedTileCoord >> 16u) & 0xFFu);
    const uint tileMipLevel = packedTileCoord >> 24u;
    const float tileRcpMipLevelFactor = rcp(float(1u << (tileMipLevel - uint(mipLevel))));
    const float3 fracTileCoord = frac(pageTableCoord * tileRcpMipLevelFactor);
    return float3(tileCoord) * float(SparseVolumeTextureTilePaddedSize) +
           (fracTileCoord * float(SparseVolumeTextureTileSize) + float(SparseVolumeTextureTileBorder));
}

// 주소 모드를 적용한 uvw의 tile 텍스처 uvw다. mip은 [0, 상주 최고 mip]으로 자른다.
float3 SparseVolumeTextureSamplePageTable(Texture3D<uint> pageTable, SparseVolumeTextureUniforms uniforms, float3 uvw,
                                          uint addressU, uint addressV, uint addressW, int mipLevel) {
    uvw = SparseVolumeTextureApplyAddressMode(uvw, addressU, addressV, addressW);
    mipLevel = clamp(mipLevel, 0, uniforms.highestMipLevel);
    const float rcpMipLevelFactor = rcp(float(1u << uint(mipLevel)));
    const float3 volumePageCoord = uvw * uniforms.volumePageResolution;
    const float3 mipPageTableOffset = floor(uniforms.pageTableOffset * rcpMipLevelFactor);
    const float3 pageTableCoord = volumePageCoord * rcpMipLevelFactor - mipPageTableOffset;
    const float3 voxelCoord = SparseVolumeTextureGetVoxelCoord(pageTable, uniforms, pageTableCoord, mipLevel);
    return voxelCoord * uniforms.tileDataTexelSize;
}

// 가상 voxel 좌표(그 mip)의 tile 텍스처 정수 voxel 좌표다. 범위 밖 mip은 null tile(0)이다.
int3 SparseVolumeTextureLoadPageTable(Texture3D<uint> pageTable, SparseVolumeTextureUniforms uniforms, int3 texelCoord,
                                      int mipLevel) {
    if (mipLevel < 0 || mipLevel > uniforms.highestMipLevel) {
        return int3(0, 0, 0);
    }

    const float rcpMipLevelFactor = rcp(float(1u << uint(mipLevel)));
    const float3 volumeMipPageCoord = (float3(texelCoord) + 0.5) / float(SparseVolumeTextureTileSize);
    const float3 mipPageTableOffset = floor(uniforms.pageTableOffset * rcpMipLevelFactor);
    const float3 pageTableCoord = volumeMipPageCoord - mipPageTableOffset;
    return int3(SparseVolumeTextureGetVoxelCoord(pageTable, uniforms, pageTableCoord, mipLevel));
}

// tile 텍스처 표본이다(mip 0 — tile 텍스처는 mip이 없다). 속성 0 = A, 1 = B, 그 밖은 0이다. UE는 두 tile이 sampler
// 하나를 함께 쓰고 Rocks는 텍스처마다 자기 sampler다(ShaderSystem 7.2절 9항 — 호출자가 같은 desc를 묶는다).
float4 SparseVolumeTextureSamplePhysicalTileData(Texture3D<float4> tileA, Texture3D<float4> tileB,
                                                 SamplerState tileASampler, SamplerState tileBSampler, float3 voxelUvw,
                                                 int attribute) {
    if (attribute == 0) {
        return tileA.SampleLevel(tileASampler, voxelUvw, 0.0);
    }

    if (attribute == 1) {
        return tileB.SampleLevel(tileBSampler, voxelUvw, 0.0);
    }

    return float4(0.0, 0.0, 0.0, 0.0);
}

// 두 번째(위) mip 표본이다. 확률 mip이면 읽지 않는다.
float3 SparseVolumeTextureSamplePageTableSecondMipWrapper(Texture3D<uint> pageTable,
                                                          SparseVolumeTextureUniforms uniforms, float3 uvw,
                                                          uint addressU, uint addressV, uint addressW,
                                                          int mipLevel) {
#if SPARSE_VOLUME_TEXTURE_SOFTWARE_LINEAR_MIP_FILTERING
    return SparseVolumeTextureSamplePageTable(pageTable, uniforms, uvw, addressU, addressV, addressW, mipLevel);
#else
    return float3(0.0, 0.0, 0.0);
#endif
}

float4 SparseVolumeTextureSamplePhysicalTileDataSecondMipWrapper(Texture3D<float4> tileA, Texture3D<float4> tileB,
                                                                 SamplerState tileASampler,
                                                                 SamplerState tileBSampler, float3 voxelUvw,
                                                                 int attribute) {
#if SPARSE_VOLUME_TEXTURE_SOFTWARE_LINEAR_MIP_FILTERING
    return SparseVolumeTextureSamplePhysicalTileData(tileA, tileB, tileASampler, tileBSampler, voxelUvw, attribute);
#else
    return float4(0.0, 0.0, 0.0, 0.0);
#endif
}

float4 SparseVolumeTextureCombineMipSamples(float4 lowerMipSample, float4 upperMipSample, float mipLevelFraction) {
#if SPARSE_VOLUME_TEXTURE_SOFTWARE_LINEAR_MIP_FILTERING
    return lerp(lowerMipSample, upperMipSample, mipLevelFraction);
#else
    return lowerMipSample;
#endif
}

// floor·ceil 두 mip 표본과 frac 보간이다(UE lowering HLSLMaterialTranslator.cpp:16155–16167이 펼치는 순서).
float4 SparseVolumeTextureSample(Texture3D<uint> pageTable, Texture3D<float4> tileA, Texture3D<float4> tileB,
                                 SamplerState tileASampler, SamplerState tileBSampler,
                                 SparseVolumeTextureUniforms uniforms, float3 uvw,
                                 uint addressU, uint addressV, uint addressW, float mipLevel, int attribute) {
    const float3 lowerUvw = SparseVolumeTextureSamplePageTable(pageTable, uniforms, uvw, addressU, addressV, addressW,
                                                               int(floor(mipLevel)));
    const float4 lowerSample =
        SparseVolumeTextureSamplePhysicalTileData(tileA, tileB, tileASampler, tileBSampler, lowerUvw, attribute);
    const float3 upperUvw = SparseVolumeTextureSamplePageTableSecondMipWrapper(pageTable, uniforms, uvw, addressU,
                                                                               addressV, addressW, int(ceil(mipLevel)));
    const float4 upperSample =
        SparseVolumeTextureSamplePhysicalTileDataSecondMipWrapper(tileA, tileB, tileASampler, tileBSampler, upperUvw,
                                                                  attribute);
    return SparseVolumeTextureCombineMipSamples(lowerSample, upperSample, frac(mipLevel));
}

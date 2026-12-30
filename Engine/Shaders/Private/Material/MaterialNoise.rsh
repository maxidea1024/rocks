// 머티리얼 noise 라이브러리다(Docs/Design/MaterialSystem 6.13절 MS2f3). 생성 원문은 IR Library 연산을
// MaterialExpressionNoise·MaterialExpressionVectorNoise 호출로 낸다. 식은 UE 5.8 셰이더와 같다(결과가
// UE와 같아야 한다): Common.ush:1772–1877(진입 함수·옥타브), Random.ush:34–51·117–368·470–593(BBS·
// gradient·value·Voronoi·simplex), RandomPCG.ush:5–44(Rand3DPCG16), LWCOperations.ush:3–9(타일 정규화).
// LUT 함수(SimplexTex·GradientTex·GradientTex3D)는 Random.ush:378–466·600–674·729–760이고 noise 시스템
// 텍스처를 읽는다. pass 공급이 이름 넷(MaterialPassPerlinNoiseGradientTexture·…Sampler·
// MaterialPassPerlinNoise3DTexture·…Sampler — 메시 pass는 MaterialPassSupply.rsh)을 이 파일 앞에
// 정의해야 LUT 함수가 생긴다(MATERIAL_NOISE_TEXTURES_SUPPLIED). view 공급이 없으면 LUT 값은 0(MD15)이고,
// view만 공급하는 pass에서 LUT를 쓰면 MaterialCommon.rsh가 #error를 낸다.
#pragma once

#include "/Engine/Private/Material/MaterialDouble.rsh"

// Blum-Blum-Shub 소수다(2^12 미만 최대 소수 — s*s가 24 bit 가수에 담긴다).
static const float MaterialNoiseBbsPrime = 4093.0;
// MGradient의 방향 bit mask와 크기다.
static const uint3 MaterialNoiseGradientMask = uint3(0x8000, 0x4000, 0x2000);
static const float3 MaterialNoiseGradientScale = float3(1.0 / 0x4000, 1.0 / 0x2000, 1.0 / 0x1000);
// 격자 seed 소수다.
static const float3 MaterialNoisePrimes = float3(19, 47, 101);
// Voronoi 반 칸 seed 오프셋이다(비슷한 이웃 무늬를 피하는 다른 난수 영역).
static const float MaterialNoiseVoronoiOffset = 467.0;
// simplex 크기 보정이다(-1..1).
static const float MaterialNoiseSimplexScale = 1024.0 / 375.0;

// 3D 정수 좌표의 16 bit 난수 셋이다(UE Rand3DPCG16 — LCG 뒤 Feistel MAD 여섯 단계).
uint3 MaterialNoiseRand3DPcg16(int3 p)
{
    uint3 v = uint3(p);
    v = v * 1664525u + 1013904223u;
    v.x += v.y * v.z;
    v.y += v.z * v.x;
    v.z += v.x * v.y;
    v.x += v.y * v.z;
    v.y += v.z * v.x;
    v.z += v.x * v.y;
    return v >> 16u;
}

// 정수 값 float seed의 [0, 1) 난수다(UE RandBBSfloat).
float MaterialNoiseRandBbs(float seed)
{
    float s = frac(seed / MaterialNoiseBbsPrime);
    s = frac(s * s * MaterialNoiseBbsPrime);
    s = frac(s * s * MaterialNoiseBbsPrime);
    return s;
}

// 타일링 좌표다(UE NoiseTileWrap).
float3 MaterialNoiseTileWrap(float3 v, bool tiling, float repeatSize)
{
    return tiling ? (frac(v / repeatSize) * repeatSize) : v;
}

// Perlin 보간 다항식이다(UE PerlinRamp).
float4 MaterialNoisePerlinRamp(float4 t)
{
    return t * t * t * (t * (t * 6 - 15) + 10);
}

// 격자점의 gradient 방향(xyz)과 기여(w)다(UE MGradient).
float4 MaterialNoiseGradient(int seed, float3 offset)
{
    uint rand = MaterialNoiseRand3DPcg16(int3(seed, 0, 0)).x;
    float3 direction = float3(rand.xxx & MaterialNoiseGradientMask) * MaterialNoiseGradientScale - 1;
    return float4(direction, dot(direction, offset));
}

// 여덟 꼭짓점 seed와 소수부다(UE NoiseSeeds).
float3 MaterialNoiseSeeds(float3 v, bool tiling, float repeatSize,
                          out float seed000, out float seed001, out float seed010, out float seed011,
                          out float seed100, out float seed101, out float seed110, out float seed111)
{
    float3 fv = frac(v);
    float3 iv = floor(v);
    if (tiling)
    {
        seed000 = dot(MaterialNoisePrimes, MaterialNoiseTileWrap(iv, true, repeatSize));
        seed100 = dot(MaterialNoisePrimes, MaterialNoiseTileWrap(iv + float3(1, 0, 0), true, repeatSize));
        seed010 = dot(MaterialNoisePrimes, MaterialNoiseTileWrap(iv + float3(0, 1, 0), true, repeatSize));
        seed110 = dot(MaterialNoisePrimes, MaterialNoiseTileWrap(iv + float3(1, 1, 0), true, repeatSize));
        seed001 = dot(MaterialNoisePrimes, MaterialNoiseTileWrap(iv + float3(0, 0, 1), true, repeatSize));
        seed101 = dot(MaterialNoisePrimes, MaterialNoiseTileWrap(iv + float3(1, 0, 1), true, repeatSize));
        seed011 = dot(MaterialNoisePrimes, MaterialNoiseTileWrap(iv + float3(0, 1, 1), true, repeatSize));
        seed111 = dot(MaterialNoisePrimes, MaterialNoiseTileWrap(iv + float3(1, 1, 1), true, repeatSize));
    }
    else
    {
        seed000 = dot(iv, MaterialNoisePrimes);
        seed100 = seed000 + MaterialNoisePrimes.x;
        seed010 = seed000 + MaterialNoisePrimes.y;
        seed110 = seed100 + MaterialNoisePrimes.y;
        seed001 = seed000 + MaterialNoisePrimes.z;
        seed101 = seed100 + MaterialNoisePrimes.z;
        seed011 = seed010 + MaterialNoisePrimes.z;
        seed111 = seed110 + MaterialNoisePrimes.z;
    }

    return fv;
}

// Perlin 식 "modified noise"다(UE GradientNoise3D_ALU — -1..1).
float MaterialNoiseGradient3D(float3 v, bool tiling, float repeatSize)
{
    float seed000, seed001, seed010, seed011, seed100, seed101, seed110, seed111;
    float3 fv = MaterialNoiseSeeds(v, tiling, repeatSize, seed000, seed001, seed010, seed011,
                                   seed100, seed101, seed110, seed111);
    float rand000 = MaterialNoiseGradient(int(seed000), fv - float3(0, 0, 0)).w;
    float rand100 = MaterialNoiseGradient(int(seed100), fv - float3(1, 0, 0)).w;
    float rand010 = MaterialNoiseGradient(int(seed010), fv - float3(0, 1, 0)).w;
    float rand110 = MaterialNoiseGradient(int(seed110), fv - float3(1, 1, 0)).w;
    float rand001 = MaterialNoiseGradient(int(seed001), fv - float3(0, 0, 1)).w;
    float rand101 = MaterialNoiseGradient(int(seed101), fv - float3(1, 0, 1)).w;
    float rand011 = MaterialNoiseGradient(int(seed011), fv - float3(0, 1, 1)).w;
    float rand111 = MaterialNoiseGradient(int(seed111), fv - float3(1, 1, 1)).w;
    float3 weights = MaterialNoisePerlinRamp(float4(fv, 0)).xyz;
    float i = lerp(lerp(rand000, rand100, weights.x), lerp(rand010, rand110, weights.x), weights.y);
    float j = lerp(lerp(rand001, rand101, weights.x), lerp(rand011, rand111, weights.x), weights.y);
    return lerp(i, j, weights.z).x;
}

// value noise다(UE ValueNoise3D_ALU — -1..1).
float MaterialNoiseValue3D(float3 v, bool tiling, float repeatSize)
{
    float seed000, seed001, seed010, seed011, seed100, seed101, seed110, seed111;
    float3 fv = MaterialNoiseSeeds(v, tiling, repeatSize, seed000, seed001, seed010, seed011,
                                   seed100, seed101, seed110, seed111);
    float rand000 = MaterialNoiseRandBbs(seed000) * 2 - 1;
    float rand100 = MaterialNoiseRandBbs(seed100) * 2 - 1;
    float rand010 = MaterialNoiseRandBbs(seed010) * 2 - 1;
    float rand110 = MaterialNoiseRandBbs(seed110) * 2 - 1;
    float rand001 = MaterialNoiseRandBbs(seed001) * 2 - 1;
    float rand101 = MaterialNoiseRandBbs(seed101) * 2 - 1;
    float rand011 = MaterialNoiseRandBbs(seed011) * 2 - 1;
    float rand111 = MaterialNoiseRandBbs(seed111) * 2 - 1;
    float3 weights = MaterialNoisePerlinRamp(float4(fv, 0)).xyz;
    float i = lerp(lerp(rand000, rand100, weights.x), lerp(rand010, rand110, weights.x), weights.y);
    float j = lerp(lerp(rand001, rand101, weights.x), lerp(rand011, rand111, weights.x), weights.y);
    return lerp(i, j, weights.z).x;
}

// Voronoi 칸 안의 흔들림 오프셋이다(UE VoronoiCornerSample).
float3 MaterialNoiseVoronoiCorner(float3 pos, int quality)
{
    float3 noise = float3(MaterialNoiseRand3DPcg16(int3(pos))) / 0xffff - 0.5;
    if (quality <= 2)
    {
        return normalize(noise) * 0.2588;
    }

    if (quality == 3)
    {
        return normalize(noise) * 0.3090;
    }

    return noise;
}

// 지금까지 가장 가까운 점과 새 후보를 견준다(UE VoronoiCompare).
float4 MaterialNoiseVoronoiCompare(float4 minval, float3 candidate, float3 offset, bool distanceOnly)
{
    if (distanceOnly)
    {
        return float4(0, 0, 0, min(minval.w, dot(offset, offset)));
    }

    float newdist = dot(offset, offset);
    return newdist > minval.w ? minval : float4(candidate, newdist);
}

// Worley noise다(UE VoronoiNoise3D_ALU — xyz 가장 가까운 점, w 거리).
float4 MaterialNoiseVoronoi3D(float3 v, int quality, bool tiling, float repeatSize, bool distanceOnly)
{
    float3 fv = frac(v), fv2 = frac(v + 0.5);
    float3 iv = floor(v), iv2 = floor(v + 0.5);
    float4 mindist = float4(0, 0, 0, 100);
    float3 p, offset;
    if (quality == 3)
    {
        [unroll] for (offset.x = -1; offset.x <= 1; ++offset.x)
        {
            [unroll] for (offset.y = -1; offset.y <= 1; ++offset.y)
            {
                [unroll] for (offset.z = -1; offset.z <= 1; ++offset.z)
                {
                    p = offset + MaterialNoiseVoronoiCorner(MaterialNoiseTileWrap(iv2 + offset, tiling, repeatSize), quality);
                    mindist = MaterialNoiseVoronoiCompare(mindist, iv2 + p, fv2 - p, distanceOnly);
                }
            }
        }
    }
    else
    {
        [unroll] for (offset.x = 0; offset.x <= 1; ++offset.x)
        {
            [unroll] for (offset.y = 0; offset.y <= 1; ++offset.y)
            {
                [unroll] for (offset.z = 0; offset.z <= 1; ++offset.z)
                {
                    p = offset + MaterialNoiseVoronoiCorner(MaterialNoiseTileWrap(iv + offset, tiling, repeatSize), quality);
                    mindist = MaterialNoiseVoronoiCompare(mindist, iv + p, fv - p, distanceOnly);
                    if (quality == 2)
                    {
                        p = offset + MaterialNoiseVoronoiCorner(MaterialNoiseTileWrap(iv2 + offset, tiling, repeatSize) + MaterialNoiseVoronoiOffset, quality);
                        mindist = MaterialNoiseVoronoiCompare(mindist, iv2 + p, fv2 - p, distanceOnly);
                    }
                }
            }
        }
    }

    if (quality >= 4)
    {
        [unroll] for (offset.x = -1; offset.x <= 2; offset.x += 3)
        {
            [unroll] for (offset.y = 0; offset.y <= 1; ++offset.y)
            {
                [unroll] for (offset.z = 0; offset.z <= 1; ++offset.z)
                {
                    p = offset.xyz + MaterialNoiseVoronoiCorner(MaterialNoiseTileWrap(iv + offset.xyz, tiling, repeatSize), quality);
                    mindist = MaterialNoiseVoronoiCompare(mindist, iv + p, fv - p, distanceOnly);
                    p = offset.yzx + MaterialNoiseVoronoiCorner(MaterialNoiseTileWrap(iv + offset.yzx, tiling, repeatSize), quality);
                    mindist = MaterialNoiseVoronoiCompare(mindist, iv + p, fv - p, distanceOnly);
                    p = offset.zxy + MaterialNoiseVoronoiCorner(MaterialNoiseTileWrap(iv + offset.zxy, tiling, repeatSize), quality);
                    mindist = MaterialNoiseVoronoiCompare(mindist, iv + p, fv - p, distanceOnly);
                }
            }
        }
    }

    return float4(mindist.xyz, sqrt(mindist.w));
}

// simplex 사면체 꼭짓점 넷이다(UE SimplexCorners).
float4x3 MaterialNoiseSimplexCorners(float3 v)
{
    float3 tet = floor(v + v.x / 3 + v.y / 3 + v.z / 3);
    float3 base = tet - tet.x / 6 - tet.y / 6 - tet.z / 6;
    float3 f = v - base;
    float3 g = step(f.yzx, f.xyz), h = 1 - g.zxy;
    float3 a1 = min(g, h) - 1.0 / 6.0, a2 = max(g, h) - 1.0 / 3.0;
    return float4x3(base, base + a1, base + a2, base + 0.5);
}

// simplex 가중치다(UE SimplexSmooth).
float4 MaterialNoiseSimplexSmooth(float4x3 f)
{
    float4 d = float4(dot(f[0], f[0]), dot(f[1], f[1]), dot(f[2], f[2]), dot(f[3], f[3]));
    float4 s = saturate(2 * d);
    return (1 * MaterialNoiseSimplexScale + s * (-3 * MaterialNoiseSimplexScale + s * (3 * MaterialNoiseSimplexScale - s * MaterialNoiseSimplexScale)));
}

// simplex 가중치의 x·y·z 미분이다(UE SimplexDSmooth).
float3x4 MaterialNoiseSimplexDSmooth(float4x3 f)
{
    float4 d = float4(dot(f[0], f[0]), dot(f[1], f[1]), dot(f[2], f[2]), dot(f[3], f[3]));
    float4 s = saturate(2 * d);
    s = -12 * MaterialNoiseSimplexScale + s * (24 * MaterialNoiseSimplexScale - s * 12 * MaterialNoiseSimplexScale);
    return float3x4(
        s * float4(f[0][0], f[1][0], f[2][0], f[3][0]),
        s * float4(f[0][1], f[1][1], f[2][1], f[3][1]),
        s * float4(f[0][2], f[1][2], f[2][2], f[3][2]));
}

// simplex noise와 그 Jacobian이다(UE JacobianSimplex_ALU — J[i].w가 벡터 noise, J[i].xyz가 미분).
float3x4 MaterialNoiseJacobianSimplex(float3 v, bool tiling, float repeatSize)
{
    float4x3 t = MaterialNoiseSimplexCorners(v);
    uint3 rand;
    float4x3 gvec[3], fv;
    float3x4 grad;
    [unroll] for (int corner = 0; corner < 4; ++corner)
    {
        fv[corner] = v - t[corner];
        rand = MaterialNoiseRand3DPcg16(int3(floor(MaterialNoiseTileWrap(6 * t[corner] + 0.5, tiling, repeatSize))));
        gvec[0][corner] = float3(rand.xxx & MaterialNoiseGradientMask) * MaterialNoiseGradientScale - 1;
        gvec[1][corner] = float3(rand.yyy & MaterialNoiseGradientMask) * MaterialNoiseGradientScale - 1;
        gvec[2][corner] = float3(rand.zzz & MaterialNoiseGradientMask) * MaterialNoiseGradientScale - 1;
        grad[0][corner] = dot(gvec[0][corner], fv[corner]);
        grad[1][corner] = dot(gvec[1][corner], fv[corner]);
        grad[2][corner] = dot(gvec[2][corner], fv[corner]);
    }

    float4 sv = MaterialNoiseSimplexSmooth(fv);
    float3x4 ds = MaterialNoiseSimplexDSmooth(fv);
    float3x4 jacobian;
    jacobian[0] = float4(mul(sv, gvec[0]) + mul(ds, grad[0]), dot(sv, grad[0]));
    jacobian[1] = float4(mul(sv, gvec[1]) + mul(ds, grad[1]), dot(sv, grad[1]));
    jacobian[2] = float4(mul(sv, gvec[2]) + mul(ds, grad[2]), dot(sv, grad[2]));
    return jacobian;
}

// noise 시스템 텍스처 공급 여부다(6.13절 MS2f3 — view 공급과 이름 넷이 모두 있어야 한다).
#if MATERIAL_SUPPLY_VIEW && defined(MaterialPassPerlinNoiseGradientTexture) && \
    defined(MaterialPassPerlinNoiseGradientTextureSampler) && \
    defined(MaterialPassPerlinNoise3DTexture) && defined(MaterialPassPerlinNoise3DTextureSampler)
#define MATERIAL_NOISE_TEXTURES_SUPPLIED 1
#else
#define MATERIAL_NOISE_TEXTURES_SUPPLIED 0
#endif

#if MATERIAL_NOISE_TEXTURES_SUPPLIED
// gradient 텍스처 한 변 texel 수다(UE PerlinNoiseGradientTexture 128²).
static const float MaterialNoiseGradientTextureExtent = 128.0;
// z 층을 xy로 미는 정수 shear다(UE ZShear).
static const float2 MaterialNoiseGradientTextureZShear = float2(17.0, 89.0);
// 3D 텍스처 한 변 texel 수다(UE PerlinNoise3DTexture 16³ — 마지막 texel은 필터용 복사).
static const float MaterialNoiseVolumeTextureExtent = 16.0;
// 8 bit 정규화 값을 부호 있는 값으로 되돌리는 상수다(UE 255·127).
static const float MaterialNoiseByteMax = 255.0;
static const float MaterialNoiseSignedByteMax = 127.0;
// simplex LUT의 꼭짓점 영향 반경 제곱과 결과 크기 보정이다(UE 0.6·32).
static const float MaterialNoiseSimplexTexFalloff = 0.6;
static const float MaterialNoiseSimplexTexScale = 32.0;
// 3D simplex 격자 기울이기·되돌리기 계수다(UE SkewSimplex 1/3·UnSkewSimplex 1/6).
static const float MaterialNoiseSimplexTexSkew = 1.0 / 3.0;
static const float MaterialNoiseSimplexTexUnskew = 1.0 / 6.0;

// gradient 텍스처의 [-1, 1] 방향이다(UE Texture2DSampleLevel(...).xyz * 2 - 1).
float3 MaterialNoiseGradientTexel(float2 uv)
{
    return MaterialPassPerlinNoiseGradientTexture.SampleLevel(MaterialPassPerlinNoiseGradientTextureSampler,
                                                              uv, 0).xyz * 2 - 1;
}

// 필터된 3D gradient noise다(UE GradientNoise3D_TEX — [-1, 1]). UE 원문은 인자 bTiling을 첫 줄에서
// 참으로 덮어쓰므로 늘 타일링한다.
float MaterialNoiseGradientTex(float3 v, float repeatSize)
{
    float3 fv = frac(v);
    float3 iv0 = MaterialNoiseTileWrap(floor(v), true, repeatSize);
    float3 iv1 = MaterialNoiseTileWrap(iv0 + 1, true, repeatSize);
    float2 offsetA = iv0.z * MaterialNoiseGradientTextureZShear;
    float2 offsetB = iv1.z * MaterialNoiseGradientTextureZShear;
    float ts = 1 / MaterialNoiseGradientTextureExtent;
    float2 texA0 = (iv0.xy + offsetA + 0.5f) * ts;
    float2 texB0 = (iv0.xy + offsetB + 0.5f) * ts;
    float2 texA1 = (iv1.xy + offsetA + 0.5f) * ts;
    float2 texB1 = (iv1.xy + offsetB + 0.5f) * ts;
    float3 a = MaterialNoiseGradientTexel(float2(texA0.x, texA0.y));
    float3 b = MaterialNoiseGradientTexel(float2(texA1.x, texA0.y));
    float3 c = MaterialNoiseGradientTexel(float2(texA0.x, texA1.y));
    float3 d = MaterialNoiseGradientTexel(float2(texA1.x, texA1.y));
    float3 e = MaterialNoiseGradientTexel(float2(texB0.x, texB0.y));
    float3 f = MaterialNoiseGradientTexel(float2(texB1.x, texB0.y));
    float3 g = MaterialNoiseGradientTexel(float2(texB0.x, texB1.y));
    float3 h = MaterialNoiseGradientTexel(float2(texB1.x, texB1.y));
    float da = dot(a, fv - float3(0, 0, 0));
    float db = dot(b, fv - float3(1, 0, 0));
    float dc = dot(c, fv - float3(0, 1, 0));
    float dd = dot(d, fv - float3(1, 1, 0));
    float de = dot(e, fv - float3(0, 0, 1));
    float df = dot(f, fv - float3(1, 0, 1));
    float dg = dot(g, fv - float3(0, 1, 1));
    float dh = dot(h, fv - float3(1, 1, 1));
    float3 weights = MaterialNoisePerlinRamp(frac(float4(fv, 0))).xyz;
    float i = lerp(lerp(da, db, weights.x), lerp(dc, dd, weights.x), weights.y);
    float j = lerp(lerp(de, df, weights.x), lerp(dg, dh, weights.x), weights.y);
    return lerp(i, j, weights.z);
}

// 3D 텍스처 하나로 읽는 빠른 Perlin noise다(UE FastGradientPerlinNoise3D_TEX — [-1, 1], 15칸 주기,
// RepeatSize는 쓰지 않는다).
float MaterialNoisePerlinTex3D(float3 xyz)
{
    float extent = MaterialNoiseVolumeTextureExtent;
    xyz = frac(xyz / (extent - 1)) * (extent - 1);
    float3 uvw = frac(xyz);
    float3 p0 = xyz - uvw;
    float3 f = MaterialNoisePerlinRamp(float4(uvw, 0)).xyz;
    float3 p = p0 + f;
    // +0.5 texel은 bilinear 오프셋을 없앤다(UE).
    float4 noiseSample = MaterialPassPerlinNoise3DTexture.SampleLevel(MaterialPassPerlinNoise3DTextureSampler,
                                                                      p / extent + 0.5f / extent, 0);
    float3 n = noiseSample.xyz * MaterialNoiseByteMax / MaterialNoiseSignedByteMax - 1.0f;
    float d = noiseSample.w * MaterialNoiseByteMax - MaterialNoiseSignedByteMax;
    return dot(xyz, n) - d;
}

// simplex 격자점의 gradient다(UE GetPerlinNoiseGradientTextureAt(float3)).
float3 MaterialNoiseSimplexTexGradientAt(float3 v)
{
    float2 offsetA = v.z * MaterialNoiseGradientTextureZShear;
    return MaterialNoiseGradientTexel((v.xy + offsetA + 0.5f) / MaterialNoiseGradientTextureExtent);
}

// 3D 단체 가중치와 꼭짓점 넷이다(UE ComputeSimplexWeights3D — 결과는 꼭짓점 A·B·C·D의 무게중심 좌표).
float4 MaterialNoiseSimplexTexWeights(float3 orthogonalPos, out float3 posA, out float3 posB,
                                      out float3 posC, out float3 posD)
{
    float3 orthogonalPosFloor = floor(orthogonalPos);
    posA = orthogonalPosFloor;
    posB = posA + float3(1, 1, 1);
    orthogonalPos -= orthogonalPosFloor;
    float largest = max(orthogonalPos.x, max(orthogonalPos.y, orthogonalPos.z));
    float smallest = min(orthogonalPos.x, min(orthogonalPos.y, orthogonalPos.z));
    posC = posA + float3(largest == orthogonalPos.x, largest == orthogonalPos.y, largest == orthogonalPos.z);
    posD = posA + float3(smallest != orthogonalPos.x, smallest != orthogonalPos.y, smallest != orthogonalPos.z);
    float4 result;
    float rg = orthogonalPos.x - orthogonalPos.y;
    float rb = orthogonalPos.x - orthogonalPos.z;
    float gb = orthogonalPos.y - orthogonalPos.z;
    result.b = min(max(0, rg), max(0, rb)) + min(max(0, -rg), max(0, gb)) + min(max(0, -rb), max(0, -gb));
    result.a = min(max(0, -rg), max(0, -rb)) + min(max(0, rg), max(0, -gb)) + min(max(0, rb), max(0, gb));
    result.g = smallest;
    result.r = 1.0f - result.g - result.b - result.a;
    return result;
}

// 단체 꼭짓점 하나의 기여다(UE SimplexNoise3D_TEX의 반복 줄 — 반경 감쇠의 네제곱).
float MaterialNoiseSimplexTexCorner(float3 gradient, float3 evalPos, float3 corner)
{
    float3 delta = evalPos - corner;
    float distanceWeight = saturate(MaterialNoiseSimplexTexFalloff - dot(delta, delta));
    distanceWeight *= distanceWeight;
    distanceWeight *= distanceWeight;
    return dot(gradient, delta) * distanceWeight;
}

// 필터된 3D simplex gradient noise다(UE SimplexNoise3D_TEX — [-1, 1]).
float MaterialNoiseSimplexTex(float3 evalPos)
{
    // UE SkewSimplex·UnSkewSimplex(float3)다.
    float3 orthogonalPos = evalPos + dot(evalPos, MaterialNoiseSimplexTexSkew.xxx);
    float3 posA;
    float3 posB;
    float3 posC;
    float3 posD;
    MaterialNoiseSimplexTexWeights(orthogonalPos, posA, posB, posC, posD);
    float3 a = MaterialNoiseSimplexTexGradientAt(posA);
    float3 b = MaterialNoiseSimplexTexGradientAt(posB);
    float3 c = MaterialNoiseSimplexTexGradientAt(posC);
    float3 d = MaterialNoiseSimplexTexGradientAt(posD);
    posA -= dot(posA, MaterialNoiseSimplexTexUnskew.xxx);
    posB -= dot(posB, MaterialNoiseSimplexTexUnskew.xxx);
    posC -= dot(posC, MaterialNoiseSimplexTexUnskew.xxx);
    posD -= dot(posD, MaterialNoiseSimplexTexUnskew.xxx);
    return MaterialNoiseSimplexTexScale *
           (MaterialNoiseSimplexTexCorner(a, evalPos, posA) + MaterialNoiseSimplexTexCorner(b, evalPos, posB) +
            MaterialNoiseSimplexTexCorner(c, evalPos, posC) + MaterialNoiseSimplexTexCorner(d, evalPos, posD));
}
#endif

// 함수 선택이다(UE Noise3D_Multiplexer — 0–2 LUT 함수는 noise 시스템 텍스처를 공급할 때만 있고,
// 없으면 기본 분기 0이다: view 공급 없음은 MD15 기본값, view만 공급하면 MaterialCommon.rsh #error).
float MaterialNoise3D(int function, float3 position, int quality, bool tiling, float repeatSize)
{
    switch (function)
    {
#if MATERIAL_NOISE_TEXTURES_SUPPLIED
    case 0:
        return MaterialNoiseSimplexTex(position);
    case 1:
        return MaterialNoiseGradientTex(position, repeatSize);
    case 2:
        return MaterialNoisePerlinTex3D(position);
#endif
    case 3:
        return MaterialNoiseGradient3D(position, tiling, repeatSize);
    case 4:
        return MaterialNoiseValue3D(position, tiling, repeatSize);
    case 5:
        return MaterialNoiseVoronoi3D(position, quality, tiling, repeatSize, true).w * 2.0 - 1.0;
    default:
        return 0;
    }
}

// Noise 노드다(UE MaterialExpressionNoise — 결과는 OutputMin..OutputMax).
float MaterialExpressionNoise(float3 position, float scale, int quality, int function, bool turbulence,
                              uint levels, float outputMin, float outputMax, float levelScale,
                              float filterWidth, bool tiling, float repeatSize)
{
    position *= scale;
    filterWidth *= scale;
    float result = 0.0f;
    float outScale = 1.0f;
    float inverseLevelScale = 1.0f / levelScale;
    [loop] for (uint level = 0; level < levels; ++level)
    {
        outScale *= saturate(1.0 - filterWidth);
        if (turbulence)
        {
            result += abs(MaterialNoise3D(function, position, quality, tiling, repeatSize)) * outScale;
        }
        else
        {
            result += MaterialNoise3D(function, position, quality, tiling, repeatSize) * outScale;
        }

        position *= levelScale;
        repeatSize *= levelScale;
        outScale *= inverseLevelScale;
        filterWidth *= levelScale;
    }

    if (!turbulence)
    {
        result = result * 0.5f + 0.5f;
    }

    return lerp(outputMin, outputMax, result);
}

// LWC 위치 판이다(UE FLWCVector3 오버로드 — 타일 안 오프셋, LWCNormalizeTile).
float MaterialExpressionNoise(MaterialDouble3 position, float scale, int quality, int function,
                              bool turbulence, uint levels, float outputMin, float outputMax,
                              float levelScale, float filterWidth, bool tiling, float repeatSize)
{
    float3 tile = floor(position.tile + (position.offset * MaterialDoubleTileSizeRcp + 0.5f));
    float3 local = (position.tile - tile) * MaterialDoubleTileSize + position.offset;
    return MaterialExpressionNoise(local, scale, quality, function, turbulence, levels, outputMin,
                                   outputMax, levelScale, filterWidth, tiling, repeatSize);
}

// VectorNoise 노드다(UE MaterialExpressionVectorNoise).
float4 MaterialExpressionVectorNoise(float3 position, int quality, int function, bool tiling, float tileSize)
{
    float4 result = float4(0, 0, 0, 1);
    float3x4 jacobian = MaterialNoiseJacobianSimplex(position, tiling, tileSize);
    switch (function)
    {
    case 0:
        result.xyz = float3(MaterialNoiseRand3DPcg16(int3(floor(MaterialNoiseTileWrap(position, tiling, tileSize))))) / 0xffff;
        break;
    case 1:
        result.xyz = float3(jacobian[0].w, jacobian[1].w, jacobian[2].w);
        break;
    case 2:
        result = jacobian[0];
        break;
    case 3:
        result.xyz = float3(jacobian[2][1] - jacobian[1][2], jacobian[0][2] - jacobian[2][0], jacobian[1][0] - jacobian[0][1]);
        break;
    default:
        result = MaterialNoiseVoronoi3D(position, quality, tiling, tileSize, false);
        break;
    }

    return result;
}

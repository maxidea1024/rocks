#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Vector3.h>
#include <Renderer/HeterogeneousVolumeShadow.h>

// 이종 볼륨 AVSM(adaptive volumetric shadow map — Docs/Design/Renderer 47.5e절 HV6b)의 CPU 참조다.
// 셰이더(HeterogeneousVolumeShadowSampling.rsh·HeterogeneousVolumeAvsm.rsf·
// HeterogeneousVolumeSingleScattering.rsf AVSM 맵 CS)와 같은 식이고 시험이 GPU 배치를 흉내 낼 때
// 쓴다(UE HeterogeneousVolumesLiveShadingShadows.usf·VoxelGridShadows.usf·
// AdaptiveVolumetricShadowMapUtils.ush·AdaptiveVolumetricShadowMapSampling.ush).
//
// 사용 예(한 픽셀 — 행진 표본 셋을 넣고 압축해 깊이 z의 투과율을 읽는다):
//   HeterogeneousVolumeAvsmList list;
//   list.maxSampleCount = 8;
//   uint32 prev = HeterogeneousVolumeAvsmNull;
//   uint32 index = 0;
//   HeterogeneousVolumeAvsmAddSample(list, {100.0f, 0.9f}, prev, index);
//   HeterogeneousVolumeAvsmAddOrReplaceSample(list, {150.0f, 0.5f}, true, prev, index);
//   HeterogeneousVolumeAvsmFinish(list, {200.0f, 0.2f}, prev, index);
//   uint32 indirection[4];
//   uint32 samples[12];
//   HeterogeneousVolumeAvsmCompress(list, 0, indirection, Span<uint32>(samples, 12));
//   const float t = HeterogeneousVolumeAvsmSampleBinary(indirection, samples, 175.0f);

namespace rocks::render {

// linked list의 null 번호(UE AVSM_NULL_PTR)다.
inline constexpr uint32 HeterogeneousVolumeAvsmNull = 0xFF;

// 표본 하나다(UE FAVSMSampleData — world 거리 X, 투과율 휘도 τ).
struct HeterogeneousVolumeAvsmSample {
    float x = 0.0f;
    float tau = 1.0f;
};

// 픽셀 하나의 linked list다: 노드 k는 nodes[2k]·nodes[2k + 1] = (X의 float 비트, (half(τ) << 16) |
// (prev << 8) | next)다(GPU 배치 그대로). maxSampleCount는 2–64다.
struct HeterogeneousVolumeAvsmList {
    uint32 maxSampleCount = 0;
    uint32 nodes[2 * HeterogeneousVolumeAvsmMaxSampleCount] = {};
};

// 노드 값·연결이다(UE AVSM_GetLinkedList*).
ROCKS_RENDERER_API HeterogeneousVolumeAvsmSample
HeterogeneousVolumeAvsmNodeSample(const HeterogeneousVolumeAvsmList& list, uint32 index) noexcept;
ROCKS_RENDERER_API uint32 HeterogeneousVolumeAvsmNodePrev(const HeterogeneousVolumeAvsmList& list,
                                                          uint32 index) noexcept;
ROCKS_RENDERER_API uint32 HeterogeneousVolumeAvsmNodeNext(const HeterogeneousVolumeAvsmList& list,
                                                          uint32 index) noexcept;

// 노드 index에 표본을 두고 prev·next = index + 1로 잇는다(prev = index, index += 1 — UE AddSample).
ROCKS_RENDERER_API void HeterogeneousVolumeAvsmAddSample(HeterogeneousVolumeAvsmList& list,
                                                         HeterogeneousVolumeAvsmSample sample,
                                                         uint32& prev, uint32& index) noexcept;

// 자리가 있으면 AddSample, 없으면 압축(최소 오차 노드 바꾸기) 또는 마지막 노드 덮기다(UE
// AddOrReplaceSample — 47.5e절 HV6b).
ROCKS_RENDERER_API void
HeterogeneousVolumeAvsmAddOrReplaceSample(HeterogeneousVolumeAvsmList& list,
                                          HeterogeneousVolumeAvsmSample sample, bool compression,
                                          uint32& prev, uint32& index) noexcept;

// 빼도 기하 오차가 가장 작은 노드 번호다(1 ≤ j < M − 1, 같으면 앞 번호, 없으면 0 — UE
// FindSampleIndexWithLowestError).
ROCKS_RENDERER_API uint32
HeterogeneousVolumeAvsmLowestErrorIndex(const HeterogeneousVolumeAvsmList& list) noexcept;

// 행진 끝맺기다: 앞 노드가 있으면 그 next = index, 노드 index = (last, prev, null)이다.
ROCKS_RENDERER_API void HeterogeneousVolumeAvsmFinish(HeterogeneousVolumeAvsmList& list,
                                                      HeterogeneousVolumeAvsmSample last,
                                                      uint32 prev, uint32 index) noexcept;

// box 교차가 없는 픽셀이다(노드 0 = (0, 1), prev·next null).
ROCKS_RENDERER_API void HeterogeneousVolumeAvsmEmpty(HeterogeneousVolumeAvsmList& list) noexcept;

// 두 list를 X 순으로 합친다(UE CombineVolumetricShadowMapsCS — 다른 list의 직전 τ를 곱한다).
// out.maxSampleCount는 a와 같다.
ROCKS_RENDERER_API void HeterogeneousVolumeAvsmCombine(const HeterogeneousVolumeAvsmList& a,
                                                       const HeterogeneousVolumeAvsmList& b,
                                                       bool compression,
                                                       HeterogeneousVolumeAvsmList& out) noexcept;

// 압축 indirection이다(UE FAVSMIndirectionData — 표본 시작 위치, 수, 시작·끝 X).
struct HeterogeneousVolumeAvsmIndirection {
    uint32 pixelOffset = 0;
    int32 sampleCount = 0;
    float beginX = 0.0f;
    float endX = 0.0f;
};

// indirection 4 uint 묶기·풀기다(UE AVSM_PackIndirectionData — PixelOffset 26 bit, 수 6 bit).
ROCKS_RENDERER_API void
PackHeterogeneousVolumeAvsmIndirection(const HeterogeneousVolumeAvsmIndirection& indirection,
                                       uint32 (&out)[4]) noexcept;
ROCKS_RENDERER_API HeterogeneousVolumeAvsmIndirection
UnpackHeterogeneousVolumeAvsmIndirection(const uint32 (&packed)[4]) noexcept;

// 표본 형식이다(UE AVSM_PackSampleData — X를 [시작, 끝]에서 0–65504 고정 소수, τ half 상위 16
// bit, 구간 0이면 X 정규화 0 — 47.5e절 결정).
ROCKS_RENDERER_API uint32
PackHeterogeneousVolumeAvsmSample(HeterogeneousVolumeAvsmSample sample,
                                  const HeterogeneousVolumeAvsmIndirection& indirection) noexcept;
ROCKS_RENDERER_API HeterogeneousVolumeAvsmSample UnpackHeterogeneousVolumeAvsmSample(
    uint32 packed, const HeterogeneousVolumeAvsmIndirection& indirection) noexcept;

// 픽셀 하나의 표본 자리 수 S = Align4(⌈M/4⌉) + Align4(M)이다(47.5e절 고정 자리).
ROCKS_RENDERER_API uint32 HeterogeneousVolumeAvsmSampleStride(uint32 maxSampleCount) noexcept;

// list 하나를 압축한다(UE CompressVolumetricShadowMapCS 픽셀 하나): indirection과
// samples[pixelOffset
// ..pixelOffset + S)를 쓴다. samples는 맵 표본 시작 기준이다.
ROCKS_RENDERER_API void HeterogeneousVolumeAvsmCompress(const HeterogeneousVolumeAvsmList& list,
                                                        uint32 pixelOffset,
                                                        uint32 (&indirection)[4],
                                                        Span<uint32> samples) noexcept;

// 지수 맞춤 보간이다(UE Interpolate EXPONENTIAL_FIT — NaN 경우는 47.5e절 Beer 결정과 같다).
ROCKS_RENDERER_API float HeterogeneousVolumeAvsmInterpolate(HeterogeneousVolumeAvsmSample a,
                                                            HeterogeneousVolumeAvsmSample b,
                                                            float z) noexcept;

// 깊이 z의 투과율이다: 이진 탐색(UE AVSM_Sample_BinarySearch)과 2단 벡터(UE
// AVSM_Sample_TwoLevel_Vectorized). samples는 맵 표본 시작 기준이다.
ROCKS_RENDERER_API float HeterogeneousVolumeAvsmSampleBinary(const uint32 (&indirection)[4],
                                                             Span<const uint32> samples,
                                                             float z) noexcept;
ROCKS_RENDERER_API float HeterogeneousVolumeAvsmSampleVectorized(const uint32 (&indirection)[4],
                                                                 Span<const uint32> samples,
                                                                 float z) noexcept;

// Beer 카메라 텍셀 하나를 AVSM 픽셀로 바꾼다(47.5e절 HV6c1 — UE
// ConvertBeerLawShadowMapToVolumetricShadowMapCS): 수 2(데이터가 무효여도), 시작·끝 X = T₀·T₁,
// 위 단계 t[0] = (T₀, τ₀), 아래 단계 b[0] = (T₁, τ₁)이고 나머지 칸(t[1–3]·b[1–3])은 HV6b 압축
// 채우기처럼 (T₁, τ₁)이다(UE는 쓰지 않는다 — 결정). samples[pixelOffset .. pixelOffset + 8)을
// 쓴다.
ROCKS_RENDERER_API void
ConvertHeterogeneousVolumeBeerToAvsm(const HeterogeneousVolumeBeerTexel& texel, uint32 pixelOffset,
                                     uint32 (&indirection)[4], Span<uint32> samples) noexcept;

// 반투명 안개 위 HV 합성이다(47.5e절 HV6c1 — UE AVSM_SampleCameraRadianceAndTransmittance4와
// BasePassPixelShader 식): 가중 = saturate((1 − T)·SafeRcp(1 − radianceAlpha)), 결과 =
// (radiance·가중 + fog.rgb·T, fog.a·T)다. radiance는 노출 전 배율을 나눈 값이다.
ROCKS_RENDERER_API Vector4<double> HeterogeneousVolumeTranslucentFog(const Vector4<double>& fog,
                                                                     const Vec3d& radiance,
                                                                     double radianceAlpha,
                                                                     double transmittance) noexcept;

// 맵 표본 참조다(UE AVSM_SampleTransmittance — 면 고르기·단 섞기는 Beer와 같고, 면 안은 정수 4곳
// 이진 탐색 bilinear). indirection은 맵의 4·n·r² uint, samples는 맵 표본 시작 기준이다.
ROCKS_RENDERER_API float
SampleHeterogeneousVolumeAvsmReference(const HeterogeneousVolumeShadowMapSetup& setup,
                                       Span<const uint32> indirection, Span<const uint32> samples,
                                       const Vec3d& translated) noexcept;

} // namespace rocks::render

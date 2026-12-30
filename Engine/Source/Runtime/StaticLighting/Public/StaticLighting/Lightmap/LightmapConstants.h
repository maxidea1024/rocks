#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 라이트맵 자료의 고정 수다(Docs/Design/Ignis 9.1·9.3·9.5절 — UE NUM_STORED_LIGHTMAP_COEF·
// LQ_LIGHTMAP_COEF_INDEX·FPrecomputedVolumetricLightmapData).

// 할당 하나가 저장하는 계수 수다: HQ 0(색)·1(방향), LQ 2(색)·3(방향).
ROCKS_CONSTANT inline constexpr uint32 LightmapCoefficientCount = 4;

// HQ·LQ 계수 쌍의 첫 번호다(그리기 상수 LightMapScale[2]·LightMapAdd[2]로 고르는 쌍).
inline constexpr uint32 LightmapHqCoefficientIndex = 0;
inline constexpr uint32 LightmapLqCoefficientIndex = 2;

// 쌍 하나의 계수 수다(색·방향).
inline constexpr uint32 LightmapCoefficientPairSize = 2;

// 정적 그림자 채널 수다(texel 하나의 채널 0–3 — 9.3절).
inline constexpr uint32 StaticShadowChannelCount = 4;

// 정적 그림자 채널 mask의 유효 bit다(채널 0–3).
inline constexpr uint8 StaticShadowChannelMaskBits = 0x0f;

// "atlas 없음"(라이트맵 없는 인스턴스)과 "채널 없음"(넘친 광원 — 9.3절)이다.
inline constexpr int32 NoLightmapAtlas = -1;
inline constexpr int32 NoShadowMapChannel = -1;

// 라이트맵 휘도 계수다(Lightmass GetLUVW·ConvertToLightSampleHelper — 0.3R + 0.59G + 0.11B).
// LQ 디코딩도 같은 계수를 쓴다(결정 IGD26 — UE 5.8 셰이더 기본 Luminance는 작업 색공간 계수라
// 인코딩과 어긋난다).
inline constexpr float LightmapLuminanceRed = 0.3f;
inline constexpr float LightmapLuminanceGreen = 0.59f;
inline constexpr float LightmapLuminanceBlue = 0.11f;

// HQ LogL의 범위 배율과 검은 점이다(Lightmass LogScale 11.5, 2^(−11.5 / 2) — 셰이더 상수
// 0.01858136).
inline constexpr float LightmapHqLogScale = 11.5f;
inline constexpr float LightmapHqLogBlackPoint = 0.01858136f;

// LQ LogL의 범위 배율과 검은 점이다(Lightmass SimpleLogScale 16, 2^(−16 / 2) = 2^−8).
inline constexpr float LightmapLqLogScale = 16.0f;
inline constexpr float LightmapLqLogBlackPoint = 0.00390625f;

// 방향 계수의 SH 상수 항이다(양자화가 addVectors[1·3].w에 고정한다 — UE 0.282095f).
inline constexpr float LightmapShConstantTerm = 0.282095f;

// 방향성을 쓰지 않을 때의 방향성 상수다(UE LightmapCommon.ush Directionality = 0.6).
inline constexpr float LightmapNonDirectionalFactor = 0.6f;

// 볼륨 라이트맵 SH 계수 층 수다(색 채널마다 두 층 — 9.5절).
ROCKS_CONSTANT inline constexpr uint32 VolumeLightmapShLayerCount = 6;

// 볼륨 라이트맵 texel 하나가 담는 SH 계수 수다(3 band — L0 하나, L1 셋, L2 다섯).
inline constexpr uint32 VolumeLightmapShCoefficientCount = 9;

} // namespace rocks

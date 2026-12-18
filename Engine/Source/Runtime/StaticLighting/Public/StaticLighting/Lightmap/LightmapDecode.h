#pragma once

#include <Core/Math/Color.h>
#include <Core/Math/Vector4.h>
#include <StaticLighting/Lightmap/LightmapDecodeInput.h>
#include <StaticLighting/Lightmap/LightmapInstanceEntry.h>
#include <StaticLighting/Lightmap/LightmapLighting.h>
#include <StaticLighting/Lightmap/SkyOcclusionSample.h>

// 라이트맵·정적 그림자·하늘 가림의 CPU 디코딩이다(Docs/Design/Ignis 9.1·9.3·9.4·14.6.5절). UE
// 셰이더 식(Shaders/Private/LightmapCommon.ush:78–291)을 그대로 옮긴 float 계산이고, 렌더러 RS7e
// 시험과 13.6절 셰이더 대조의 기준이다. 텍스처 표본 값은 byte / 255로 읽는다(GPU UNORM 표본과
// 같다). 모두 순수 함수이고 실패하지 않는다.
//
// 사용 예:
//   LightmapDecodeInput input;
//   input.coefficient0 = top;                  // atlas 위 절반 texel
//   input.coefficient1 = bottom;               // 같은 자리의 아래 절반 texel
//   SelectLightmapScaleAdd(entry, LightmapHqCoefficientIndex, input);
//   input.worldNormal = normal;
//   const LightmapLighting lighting = DecodeLightmapHq(input);
namespace rocks {

// 텍스처 texel의 UNORM 표본 값이다((r, g, b, a) / 255).
ROCKS_STATICLIGHTING_API Vec4 UnormTexel(Color texel) noexcept;

// 적재 규칙을 entry에 적용한다(UE LightMap.cpp:3214–3221 — LQ scaleVectors[2].xyz ≥ 0,
// addVectors[2].xyz ≥ 0.01, 낮은 정밀도에서 0 나누기 방지). 등록부가 복사할 때 부른다. 두 번
// 불러도 같다.
ROCKS_STATICLIGHTING_API void NormalizeLightmapScaleAdd(LightmapInstanceEntry& entry) noexcept;

// entry의 firstCoefficient 쌍(LightmapHqCoefficientIndex 또는 LightmapLqCoefficientIndex)을
// input.scale·add에 둔다(UE 그리기 상수 LightMapScale[2]·LightMapAdd[2] 고르기). 그 밖의 번호면
// input을 바꾸지 않는다.
ROCKS_STATICLIGHTING_API void SelectLightmapScaleAdd(const LightmapInstanceEntry& entry,
                                                     uint32 firstCoefficient,
                                                     LightmapDecodeInput& input) noexcept;

// HQ 라이트맵 texel을 조도로 바꾼다(UE GetLightMapColorHQ — LogL 잔차, UVW², exp2(LogL) −
// 0.01858136, 방향성 max(0, dot(SH, (N.yzx, 1))), 뒷면은 −N).
ROCKS_STATICLIGHTING_API LightmapLighting
DecodeLightmapHq(const LightmapDecodeInput& input) noexcept;

// LQ 라이트맵 texel을 조도로 바꾼다(UE GetLightMapColorLQ — LogRGB, exp2(LogL × 16 − 8) − 2^−8,
// 색 = LogRGB × L × 방향성 / max(1e−5, LogL)). LogL은 인코딩과 같은 휘도 계수 0.3·0.59·0.11로
// 구한다(결정 IGD26).
ROCKS_STATICLIGHTING_API LightmapLighting
DecodeLightmapLq(const LightmapDecodeInput& input) noexcept;

// 정적 그림자 채널 넷의 그림자 인자다(UE GetPrecomputedShadowMasks — bias = −0.5 × inv + 0.5,
// 인자 = saturate(거리 × inv + bias), 결과 = 채널 mask × 인자²). sampledDistance는 StaticShadow
// texel의 UNORM 표본(채널 0–3 = r, g, b, a), channelMask는 bit 0–3(LightmapInstanceEntry::
// shadowChannelMask)이다. 1이면 빛, 0이면 그림자다.
ROCKS_STATICLIGHTING_API Vec4 DecodeStaticShadow(const Vec4& sampledDistance,
                                                 const Vec4& invUniformPenumbraSize,
                                                 uint8 channelMask) noexcept;

// 하늘 가림 texel이다(UE GetSkyBentNormalAndOcclusion — rgb × 2 − 1, a²).
ROCKS_STATICLIGHTING_API SkyOcclusionSample DecodeSkyOcclusion(Color texel) noexcept;

} // namespace rocks

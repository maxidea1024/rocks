#pragma once

#include <Core/Containers/Span.h>
#include <Core/Math/Color.h>
#include <Core/Math/Vector3.h>
#include <Core/Result.h>
#include <IgnisCore/Lightmap/LightmapPreviewTexel.h>
#include <IgnisCore/Lightmap/LightmapQuantization.h>
#include <IgnisCore/Lightmap/LightmapTexelInput.h>
#include <IgnisCore/Lightmap/LightmapTexelValue.h>
#include <IgnisCore/Lightmap/QuantizedLightmapTexel.h>

// 라이트맵·정적 그림자·하늘 가림 인코딩이다(Docs/Design/Ignis 9.1·9.3·9.4·14.6.5절). UE Lightmass
// 식(LightingSystem.cpp:33–78, LightmapData.cpp:64–337·390–412)을 그대로 옮긴 float 계산이고,
// 디코딩(StaticLighting LightmapDecode)이 그 역이다. atlas 배치·mip·dilation은 IG7이다. 모두 호출
// 동안만 입력을 읽는다.
//
// 사용 예(할당 하나):
//   LightmapTexelValue values[TexelCount];
//   for (...) values[i] = ignis::ConvertLightmapTexel(gathered[i]);
//   QuantizedLightmapTexel texels[TexelCount];
//   ignis::LightmapQuantization range;
//   if (auto done = ignis::QuantizeLightmap(values, texels, range); !done) { /* 크기 다름 */ }
namespace rocks::ignis {

// 누적 결과를 양자화 전 값으로 바꾼다(UE ConvertToLightSampleHelper·ConvertToLightSample).
// HQ·LQ 각각: dirLuma[i] = (0.3 sh[i].R + 0.59 sh[i].G + 0.11 sh[i].B) / max(1e−4, shCorrection) /
// π, 색 = incident × dirLuma[0], 방향 = (−0.325735 dirLuma[1], 0.325735 dirLuma[2],
// −0.325735 dirLuma[3]) / max(1e−4, dirLuma[0]). 실패하지 않는다.
ROCKS_IGNISCORE_API LightmapTexelValue
ConvertLightmapTexel(const LightmapTexelInput& input) noexcept;

// 할당 하나의 texel들을 양자화하고 되돌리기 값을 range에 둔다(UE QuantizeLightSamples). 범위는
// 덮인 texel만으로 정하고(하나도 없으면 0), 방향 범위는 clamp(L × 100)로 약하게 하며, LQ add는
// 1e−2 이상, 방향 상수 항은 scale 0·add 0.282095로 고정한다. 모든 texel을 out에 같은 순서로 쓴다.
// 오류: out 크기가 texels와 다르면 InvalidArgument(out·range를 바꾸지 않는다).
ROCKS_IGNISCORE_API Result<void> QuantizeLightmap(Span<const LightmapTexelValue> texels,
                                                  Span<QuantizedLightmapTexel> out,
                                                  LightmapQuantization& range) noexcept;

// texel을 양자화하지 않고 셰이더가 최종 라이트맵처럼 읽는 값으로
// 바꾼다(Docs/Design/Ignis 14.20.4절, HQ만). 할당의 범위를 몰라도 되므로 굽는 중에 쓴다. 되돌리기
// 값은 LightmapPreviewQuantization이다.
ROCKS_IGNISCORE_API LightmapPreviewTexel
EncodeLightmapPreviewTexel(const LightmapTexelValue& texel) noexcept;

// EncodeLightmapPreviewTexel의 값을 되돌리는 값이다(HQ 계수 둘). 모든 할당이 같다.
ROCKS_IGNISCORE_API LightmapQuantization LightmapPreviewQuantization() noexcept;

// signed distance 그림자 값 하나(정규화 거리 또는 반그림자 폭, [0, 1])를 byte로 바꾼다(UE
// FSignedDistanceFieldShadowMapData2D::Quantize — trunc(x × 255), [0, 255]로 자름, NaN은 0).
ROCKS_IGNISCORE_API uint8 QuantizeStaticShadow(float normalized) noexcept;

// 하늘 bent normal을 texel로 바꾼다(UE QuantizeLightSamples의 SkyOcclusion — rgb = 단위 방향 ×
// 0.5 + 0.5, a = √길이, 모두 반올림). 길이가 0에 가까우면 방향은 0(rgb 128)이다.
ROCKS_IGNISCORE_API Color EncodeSkyOcclusion(const Vec3& skyOcclusion) noexcept;

} // namespace rocks::ignis

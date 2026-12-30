#pragma once

#include "ScreenRenderer.h"

// 화면 경로 self-test의 CPU 기준이다(Docs/Design/RenderBase 18.5절 3·5·7항). tone map(UE 5.8 filmic
// — Engine/Shaders/Private/Color/FilmicToneCurve.rsh와 같은 식)과 텍스처 표시(TextureInspector.rsf
// — 쿠킹 swizzle → 표시 방식)를 double로 계산하고 capture view의 sRGB 부호화로 8 bit 값을 낸다.
//
// 사용 예:
//   const DisplayPixel expected = ExpectedTonemapPixel(sceneColor);
//   const DisplayPixel texel = ExpectedInspectorPixel(texture, decoded, tonemap);
namespace sandbox {

using namespace rocks;

// capture 픽셀 하나(RGB 8 bit, sRGB 부호화)다.
struct DisplayPixel {
    int rgb[3];
};

// 선형 → sRGB 부호화 값([0, 1]로 자른 뒤 — 8 bit 반올림 전)이다.
double EncodeSrgb(double linear) noexcept;

// 선형 → sRGB 8 bit(스왑체인·capture sRGB view의 부호화)다.
int EncodeSrgb8(double linear) noexcept;

// 선형 sRGB 색의 filmic 표시 색(선형, 노출 배율 없음 — 후처리 사슬 CombineLUT 표본의 CPU 기준)이다.
void FilmicDisplayLinear(const double (&linear)[3], const render::TonemapConstants& constants,
                         double (&display)[3]) noexcept;

// FilmicDisplayLinear의 두 단계다. 사이에 색 보정이 들어간다(Renderer 51.8.3절 PP5a).
// 선형 sRGB → 넓힌 선형 AP1(exposure[2]만 쓴다)이다.
void ExpandGamutToAP1(const double (&linear)[3], const render::TonemapConstants& constants,
                      double (&colorAP1)[3]) noexcept;
// 선형 AP1 → filmic 표시 색(선형 sRGB)이다.
void FilmicDisplayFromAP1(const double (&colorAP1)[3], const render::TonemapConstants& constants,
                          double (&display)[3]) noexcept;

// UE FilmToneMap이다(입력 AP1, 출력 AP1 0 이상 — film 칸만 쓴다). exposure fusion CPU 참조(Renderer
// 51.4.4절 PP1d)가 회색 (L, L, L)로 부른다.
void FilmToneMapAP1(const double (&colorAP1)[3], const render::TonemapConstants& constants,
                    double (&tone)[3]) noexcept;

// UE FilmToneMapInverse다(입력 표시 값 sRGB — saturate, 출력 선형 sRGB 0 이상, min(w, 0.8)은 1e-10
// 아래로 내리지 않는다 — FilmicToneCurve.rsh RocksFilmToneMapInverse와 같은 식).
void FilmToneMapInverseSrgb(const double (&tone)[3], double (&linear)[3]) noexcept;

// 장면 색(선형 HDR)의 tone map 결과다(노출 배율 포함, constants 기본값은 UE FPostProcessSettings).
DisplayPixel ExpectedTonemapPixel(const float (&scene)[3],
                                  const render::TonemapConstants& constants = {}) noexcept;

// 텍스처 표시 픽셀이다: texel(셰이더가 읽는 값 — TexelCodec DecodeTexel) → 쿠킹 swizzle → 정수면
// 배율 → 표시 방식(LDR 그대로·HDR 노출 + filmic·깊이 빨강 회색·노멀 맵 복원 법선 n × 0.5 + 0.5).
DisplayPixel ExpectedInspectorPixel(const screen::InspectorTexture& texture,
                                    const float (&texel)[4],
                                    const render::TonemapConstants& constants = {}) noexcept;

} // namespace sandbox

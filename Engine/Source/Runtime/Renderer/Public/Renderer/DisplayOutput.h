#pragma once

#include <GraphicsTypes/PixelFormat.h>
#include <RenderData/ViewDisplayOutput.h>

// view의 표시 출력 규칙이다(Docs/Design/Renderer 51.8.15절 PP5d1). 설정은
// RenderData/ViewDisplayOutput.h, CVar 값은 Renderer/RendererSettings.h의
// FillViewDisplayOutput이다.
//
// 사용 예(HDR view의 출력 대상 만들기):
//   graphics::TextureDesc desc;
//   desc.format = render::DisplayOutputFormat(view.displayOutput);
namespace rocks::render {

// SDR 표시 색 형식이다(29.2절 — 선형 값을 쓰고 sRGB 부호화는 대상 view가 한다).
inline constexpr graphics::PixelFormat RendererDisplayFormat =
    graphics::PixelFormat::RGBA8UnormSrgb;
// SDR 출력의 tone map·FXAA 중간 형식이다(29.8절 — 장치 부호화 값, UE SDR tone map 출력
// PF_B8G8R8A8).
inline constexpr graphics::PixelFormat PostLdrFormat = graphics::PixelFormat::RGBA8Unorm;
// float 출력의 표시 색과 중간 형식이다. 중간 값은 sRGB 곡선을 1 위로 잇고 음수를 대칭으로 이은
// 것이다.
inline constexpr graphics::PixelFormat FloatDisplayFormat = graphics::PixelFormat::RGBA16Float;

// 사용자 밝기를 바꾸지 않는 표시 gamma다.
inline constexpr float ReferenceDisplayGamma = 2.2f;
inline constexpr float MinDisplayGamma = 0.5f;
inline constexpr float MaxDisplayGamma = 5.0f;
inline constexpr float MinPeakNits = 100.0f;
inline constexpr float MaxPeakNits = 10000.0f;

// 표시 대상과 그 앞 중간 텍스처가 float인가다.
ROCKS_RENDERER_API bool IsFloatDisplayOutput(const ViewDisplayOutput& output) noexcept;
// 표시 대상의 형식이다: RGBA8UnormSrgb 또는 RGBA16Float.
ROCKS_RENDERER_API graphics::PixelFormat
DisplayOutputFormat(const ViewDisplayOutput& output) noexcept;
// tone map과 표시 대상 사이 중간 텍스처의 형식이다.
ROCKS_RENDERER_API graphics::PixelFormat
IntermediateOutputFormat(const ViewDisplayOutput& output) noexcept;

// 설정이 범위 안인지 본다. 범위 밖이면 이유(영어, 정적 문자열)를, 맞으면 null을 준다.
ROCKS_RENDERER_API const char* ValidateDisplayOutput(const ViewDisplayOutput& output) noexcept;

} // namespace rocks::render

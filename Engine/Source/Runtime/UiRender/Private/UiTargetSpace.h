#pragma once

#include <Core/Math/Color.h>
#include <Graphics/DeviceTypes.h>
#include <GraphicsTypes/PixelFormat.h>
#include <UiCore/Rendering/UiTexture.h>

// UI 대상의 혼합 공간과 장치 형식의 대응이다(Docs/Design/UiToolkit 53.8절 1항). 대상 형식이 혼합
// 공간을 정하므로 렌더러는 형식만 들고 다니고, 셰이더 순열·지우기 색·백버퍼 view를 여기서 고른다.
namespace rocks::ui::detail {

inline constexpr graphics::PixelFormat GammaTargetFormat = graphics::PixelFormat::RGBA8Unorm;
inline constexpr graphics::PixelFormat LinearTargetFormat = graphics::PixelFormat::RGBA8UnormSrgb;

inline constexpr graphics::PixelFormat TargetFormatOf(UiTargetBlendSpace space) noexcept {
    return space == UiTargetBlendSpace::Gamma ? GammaTargetFormat : LinearTargetFormat;
}

// 셰이더가 부호화한 값을 그대로 담는 대상인지다.
inline constexpr bool IsGammaTargetFormat(graphics::PixelFormat format) noexcept {
    return format == GammaTargetFormat;
}

// UI 파이프라인 묶음이 있는 대상 형식인지다.
inline constexpr bool IsUiTargetFormat(graphics::PixelFormat format) noexcept {
    return format == GammaTargetFormat || format == LinearTargetFormat;
}

// 그 형식의 파이프라인으로 창에 그리는 pass가 백버퍼를 보는 방식이다. 형식과 같은 view여야
// 파이프라인·복사 형식이 맞는다(HDR 형식은 어느 쪽이든 같다).
inline constexpr graphics::SwapChainEncoding
SwapChainEncodingOf(graphics::PixelFormat format) noexcept {
    return IsGammaTargetFormat(format) ? graphics::SwapChainEncoding::Raw
                                       : graphics::SwapChainEncoding::Srgb;
}

// 선형 색을 그 대상에 쓸 값으로 바꾼다. 감마 대상이면 rgb를 sRGB로 부호화하고(알파는 그대로) 선형
// 대상이면 그대로다. 셰이더를 거치지 않는 색(지우기 색)과 대상 값으로 계산하는 셰이더의 상수(유리
// 색조)에 쓴다.
LinearColor EncodeForTarget(LinearColor color, graphics::PixelFormat format) noexcept;

} // namespace rocks::ui::detail

#pragma once

#include <Base/Types.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/Vector2.h>

// 거친 굴절의 설정과 CPU 참조 식이다(Docs/Design/Renderer 53.10절 FU10). 셰이더
// /Engine/Private/Distortion/RoughRefraction*·Math/LobeVariance.rsh와 같은 식이다. 그래프 쪽은
// Renderer/RoughRefractionGpu.h다.
//
// 사용 예(거칠기 0.5인 유리 50 cm 뒤, 카메라에서 2 m인 벽):
//   const double radius = render::RoughRefractionPixelRadius(2.0, tanHalfFov, renderSize, false);
//   const double width = render::RoughRefractionDeviation(0.5) * 50.0 / radius;     // 픽셀
//   const double mip = render::RoughRefractionMip(width, render::RoughRefractionMaxMip(5.0, 1920));
namespace rocks::render {

// render.refraction.*다. 기본값은 CVar 기본값과 같다.
struct RoughRefractionSettings {
    // 끄면 굴절한 배경을 흐리지 않고 머티리얼의 굴절 coverage 방식도 쓰지 않는다.
    bool blur = false;
    // 흐림의 표준편차가 넘지 않는 크기(view 폭의 %, 0–100)다.
    float maxScreenPercent = 5.0f;
    // 흐리기 전에 배경에 TAA를 거는가다. view의 안티에일리어싱 방식과 상관없다.
    bool temporalAntiAliasing = true;
    // 흐리는 배경 색의 상한(노출 전 배율이 곱해진 값, 0보다 크다)이다. 작은 밝은 점이 번쩍이는
    // 것을 막는다.
    float maxLuminance = 10.0f;
    // 밉의 texel을 감추려고 읽는 자리를 흔드는 폭(흐림 폭의 배율, 0 이상)이다.
    float dithering = 0.3f;
};

// 거칠기 ↔ lobe 분산이다. 분산은 더할 수 있어 겹친 표면의 거칠기를 합칠 때 쓴다. 거칠기는
// 0.999에서 잘리고 분산은 0 이상이다.
ROCKS_RENDERER_API double LobeRoughnessToVariance(double roughness) noexcept;
ROCKS_RENDERER_API double LobeVarianceToRoughness(double variance) noexcept;

// 거칠기가 roughness인 표면에서 1 cm 뒤에 맺히는 lobe의 표준편차(cm)다.
ROCKS_RENDERER_API double RoughRefractionDeviation(double roughness) noexcept;

// 카메라에서 distance(m) 떨어진 곳에서 픽셀 하나의 반경(cm)이다. halfExtent는 원근 view면 화각
// 반의 tan(x, y), 직교 view면 화면 반의 크기(cm)다. 직교 view는 distance를 쓰지 않는다.
ROCKS_RENDERER_API double RoughRefractionPixelRadius(double distance, const Vec2d& halfExtent,
                                                     const IntVec2& renderSize,
                                                     bool orthographic) noexcept;

// 표준편차가 deviation(px)인 흐림을 읽을 밉이다. 밉 k의 흐림은 2 × 2^k px이고 maxMip에서 잘린다.
ROCKS_RENDERER_API double RoughRefractionMip(double deviation, double maxMip) noexcept;

// 읽을 가장 높은 밉이다(maxScreenPercent는 설정, renderWidth는 view 폭).
ROCKS_RENDERER_API double RoughRefractionMaxMip(double maxScreenPercent,
                                                int32 renderWidth) noexcept;

// 배경 텍스처의 밉 수(1 이상)다. 거리를 흐린 밉에서도 읽으므로 maxMip이 작아도 다섯을 만들고,
// 작은 view는 짧은 변이 한 texel이 되기 전에 멈춘다.
ROCKS_RENDERER_API uint32 RoughRefractionMipCount(double maxMip,
                                                  const IntVec2& renderSize) noexcept;

// 한 축 흐림의 표본(가운데 texel에서 센 위치와 가중) 여섯이다. 표준편차 2 px, 반지름 5 px의
// Gaussian에서 이웃 두 texel을 bilinear 표본 하나로 묶었다. 가중의 합은 1이다.
inline constexpr uint32 RoughRefractionBlurTapCount = 6;

struct RoughRefractionBlurTaps {
    Vec2d taps[RoughRefractionBlurTapCount];
};

ROCKS_RENDERER_API RoughRefractionBlurTaps MakeRoughRefractionBlurTaps() noexcept;

} // namespace rocks::render

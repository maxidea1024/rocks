#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>

// 광선의 히트에서 평가한 표면(RaySceneVisualization::Surface* 화면)을 같은 view의 래스터가 쓴
// GBuffer와 픽셀마다 견준다(Docs/Design/RayScene 8.5.2절). 두 그림의 표본 자리는 같지만 삼각형의
// 경계와 텍스처의 경계에서 한 픽셀이 어긋날 수 있어, 래스터의 둘레 3 × 3이 만드는 범위에 들면 같은
// 값으로 본다.
//
// 사용 예:
//   RaySurfaceImages images;
//   images.width = images.height = 256;
//   images.gbufferA = gbufferA.View();
//   images.rays = rays.View();
//   const RaySurfaceDifference difference = CompareRaySurface(images, RaySurfaceKind::Normal);
//   if (difference.wrong == 0 && difference.compared > 1000) { ... }
namespace sandbox {

enum class RaySurfaceKind : rocks::uint8 {
    Diffuse,
    Specular,
    Roughness,
    Normal,
    Emissive
};

inline constexpr rocks::uint32 RaySurfaceKindCount = 5;

// 줄 사이의 여백이 없는 그림이다. 고른 값에 쓰지 않는 것은 비워 둔다.
struct RaySurfaceImages {
    rocks::int32 width = 0;
    rocks::int32 height = 0;
    // RGB10A2Unorm이다. Emissive가 아닌 값은 모두 이것으로 조명을 받는 픽셀을 고른다.
    rocks::Span<const rocks::uint8> gbufferA;
    // RGBA8Unorm과 RGBA8UnormSrgb다. Diffuse·Specular는 둘 다, Roughness는 B만 쓴다.
    rocks::Span<const rocks::uint8> gbufferB;
    rocks::Span<const rocks::uint8> gbufferC;
    // 광원이 없는 래스터의 장면 색(RGBA16Float)이다. Emissive만 쓴다.
    rocks::Span<const rocks::uint8> color;
    // 광선의 그림(RGBA16Float)이다.
    rocks::Span<const rocks::uint8> rays;
};

struct RaySurfaceDifference {
    // 그림의 크기가 맞지 않으면 거짓이고 나머지는 0이다.
    bool readable = false;
    rocks::uint32 compared = 0;
    rocks::uint32 wrong = 0;
    // 처음 어긋난 픽셀과, 그 자리의 광선 값과 래스터 값이다. 없으면 -1이다.
    rocks::int32 firstWrong = -1;
    float firstRay[3] = {};
    float firstRaster[3] = {};
};

// ignored(pixel, channel)가 참인 채널과 skipped(픽셀마다 하나)가 0이 아닌 픽셀은 견주지 않는다.
// 비우면 모두 견준다. skipped의 크기가 픽셀 수와 다르면 결과의 readable이 거짓이다.
struct RaySurfaceFilter {
    bool (*ignored)(const RaySurfaceImages& images, rocks::int32 pixel,
                    rocks::uint32 channel) noexcept = nullptr;
    rocks::Span<const rocks::uint8> skipped;
};

RaySurfaceDifference CompareRaySurface(const RaySurfaceImages& images, RaySurfaceKind kind,
                                       const RaySurfaceFilter& filter = {}) noexcept;

// 어긋난 픽셀이 있거나 견준 픽셀이 minimum보다 적으면 거짓이고 까닭을 출력한다.
bool ReportRaySurface(const char* label, const RaySurfaceImages& images,
                      const RaySurfaceDifference& difference, rocks::uint32 minimum) noexcept;

// RGBA16Float 그림의 한 채널이다.
float RaySurfaceChannel(rocks::Span<const rocks::uint8> image, rocks::int32 pixel,
                        rocks::uint32 channel) noexcept;

// GBuffer에 담긴 기본색(선형)의 한 채널이다.
float RasterBaseColor(const RaySurfaceImages& images, rocks::int32 pixel,
                      rocks::uint32 channel) noexcept;

} // namespace sandbox

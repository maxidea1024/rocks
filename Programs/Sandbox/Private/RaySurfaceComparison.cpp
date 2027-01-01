#include "RaySurfaceComparison.h"

#include <Core/Math/MathUtility.h>
#include <Platform/Memory.h>
#include <Platform/PlatformMath.h>
#include <Renderer/GBufferEncoding.h>
#include <stdio.h>

namespace sandbox {

using namespace rocks;

namespace {

// 값마다의 허용 오차다. GBuffer의 8 bit·10 bit 단계와 광선 표면의 단계를 더한 것보다 조금 크다.
constexpr float RaySurfaceTolerances[RaySurfaceKindCount] = {0.008f, 0.012f, 0.004f, 0.004f,
                                                             0.004f};

struct RasterSurface {
    // 조명을 받지 않는 픽셀과 빈 픽셀은 거짓이다.
    bool lit = false;
    Vec3 value;
};

// 래스터가 쓴 표면의 값이다.
RasterSurface RasterSurfaceOf(const RaySurfaceImages& images, int32 pixel,
                              RaySurfaceKind kind) noexcept {
    RasterSurface surface;
    if (kind == RaySurfaceKind::Emissive) {
        surface.lit = true;
        surface.value = Vec3(RaySurfaceChannel(images.color, pixel, 0),
                             RaySurfaceChannel(images.color, pixel, 1),
                             RaySurfaceChannel(images.color, pixel, 2));
        return surface;
    }

    const usize offset = static_cast<usize>(pixel) * 4;
    render::GBufferTexels texels;
    platform::MemoryCopy(&texels.a, images.gbufferA.Data() + offset, sizeof(texels.a));
    if (images.gbufferB.Size() != 0) {
        platform::MemoryCopy(texels.b, images.gbufferB.Data() + offset, sizeof(texels.b));
    }

    if (images.gbufferC.Size() != 0) {
        platform::MemoryCopy(texels.c, images.gbufferC.Data() + offset, sizeof(texels.c));
    }

    // 조명을 받는 픽셀의 법선 코드는 0일 수 없다.
    constexpr uint32 NormalBits = 0x3FFF'FFFFu;
    surface.lit = (texels.a & NormalBits) != 0;
    const render::GBufferSurface stored = render::DecodeGBuffer(texels, {});
    switch (kind) {
    case RaySurfaceKind::Diffuse:
        surface.value = stored.baseColor * (1.0f - stored.metallic);
        break;
    case RaySurfaceKind::Specular:
        surface.value = Vec3::Splat(0.08f * stored.specular * (1.0f - stored.metallic)) +
                        stored.baseColor * stored.metallic;
        break;
    case RaySurfaceKind::Roughness:
        surface.value = Vec3::Splat(stored.roughness);
        break;
    default:
        surface.value = stored.normal * 0.5f + Vec3::Splat(0.5f);
        break;
    }

    return surface;
}

// 둘레 3 × 3의 래스터 값이 만드는 범위다. 조명을 받지 않는 픽셀이 섞이면 거짓이다.
bool RasterRange(const RaySurfaceImages& images, int32 pixel, RaySurfaceKind kind, Vec3& low,
                 Vec3& high) noexcept {
    for (int32 offsetY = -1; offsetY <= 1; ++offsetY) {
        for (int32 offsetX = -1; offsetX <= 1; ++offsetX) {
            const RasterSurface surface =
                RasterSurfaceOf(images, pixel + offsetY * images.width + offsetX, kind);
            if (!surface.lit) {
                return false;
            }

            const bool first = offsetY == -1 && offsetX == -1;
            low = first ? surface.value : ComponentMin(low, surface.value);
            high = first ? surface.value : ComponentMax(high, surface.value);
        }
    }

    return true;
}

bool ImagesFit(const RaySurfaceImages& images, RaySurfaceKind kind) noexcept {
    const usize pixels = static_cast<usize>(images.width) * static_cast<usize>(images.height);
    const bool colors = kind == RaySurfaceKind::Diffuse || kind == RaySurfaceKind::Specular;
    const bool emissive = kind == RaySurfaceKind::Emissive;
    return images.width > 2 && images.height > 2 && images.rays.Size() == pixels * 8 &&
           (emissive ? images.color.Size() == pixels * 8 : images.gbufferA.Size() == pixels * 4) &&
           (!(colors || kind == RaySurfaceKind::Roughness) ||
            images.gbufferB.Size() == pixels * 4) &&
           (!colors || images.gbufferC.Size() == pixels * 4);
}

} // namespace

float RaySurfaceChannel(Span<const uint8> image, int32 pixel, uint32 channel) noexcept {
    uint16 value = 0;
    platform::MemoryCopy(
        &value, image.Data() + static_cast<usize>(pixel) * 8 + usize{channel} * sizeof(value),
        sizeof(value));
    return platform::PlatformMath::HalfToFloat(value);
}

float RasterBaseColor(const RaySurfaceImages& images, int32 pixel, uint32 channel) noexcept {
    render::GBufferTexels texels;
    platform::MemoryCopy(texels.c, images.gbufferC.Data() + static_cast<usize>(pixel) * 4,
                         sizeof(texels.c));
    return render::DecodeGBuffer(texels, {}).baseColor[channel];
}

RaySurfaceDifference CompareRaySurface(const RaySurfaceImages& images, RaySurfaceKind kind,
                                       const RaySurfaceFilter& filter) noexcept {
    RaySurfaceDifference result;
    const usize pixels = static_cast<usize>(images.width) * static_cast<usize>(images.height);
    result.readable =
        ImagesFit(images, kind) && (filter.skipped.IsEmpty() || filter.skipped.Size() == pixels);
    if (!result.readable) {
        return result;
    }

    const float tolerance = RaySurfaceTolerances[static_cast<uint32>(kind)];
    for (int32 y = 1; y + 1 < images.height; ++y) {
        for (int32 x = 1; x + 1 < images.width; ++x) {
            const int32 pixel = y * images.width + x;
            Vec3 low;
            Vec3 high;
            const bool skipped =
                !filter.skipped.IsEmpty() && filter.skipped[static_cast<usize>(pixel)] != 0;
            if (skipped || !RasterRange(images, pixel, kind, low, high)) {
                continue;
            }

            bool same = true;
            for (uint32 channel = 0; channel < 3; ++channel) {
                if (filter.ignored != nullptr && filter.ignored(images, pixel, channel)) {
                    continue;
                }

                // NaN도 틀린 값이다.
                const float seen = RaySurfaceChannel(images.rays, pixel, channel);
                same =
                    same && seen >= low[channel] - tolerance && seen <= high[channel] + tolerance;
            }

            ++result.compared;
            if (same) {
                continue;
            }

            if (result.wrong == 0) {
                const Vec3 raster = RasterSurfaceOf(images, pixel, kind).value;
                result.firstWrong = pixel;
                for (uint32 channel = 0; channel < 3; ++channel) {
                    result.firstRay[channel] = RaySurfaceChannel(images.rays, pixel, channel);
                    result.firstRaster[channel] = raster[channel];
                }
            }

            ++result.wrong;
        }
    }

    return result;
}

bool ReportRaySurface(const char* label, const RaySurfaceImages& images,
                      const RaySurfaceDifference& difference, uint32 minimum) noexcept {
    const bool ok = difference.readable && difference.wrong == 0 && difference.compared >= minimum;
    if (!ok) {
        printf("    %s: %s, %u of %u pixels differ\n", label,
               difference.readable ? "read" : "the images do not fit", difference.wrong,
               difference.compared);
    }

    if (difference.wrong != 0) {
        printf("      first at (%d, %d): rays (%.4f, %.4f, %.4f), raster (%.4f, %.4f, %.4f)\n",
               difference.firstWrong % images.width, difference.firstWrong / images.width,
               static_cast<double>(difference.firstRay[0]),
               static_cast<double>(difference.firstRay[1]),
               static_cast<double>(difference.firstRay[2]),
               static_cast<double>(difference.firstRaster[0]),
               static_cast<double>(difference.firstRaster[1]),
               static_cast<double>(difference.firstRaster[2]));
    }

    return ok;
}

} // namespace sandbox

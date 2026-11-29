#include "TextureBuildSteps.h"

#include <math.h>

// 텍스처 빌드의 Downscale이다(Docs/Design/AssetSystem 12.18 TP3 — UE 5.8
// TextureCompressorModule.cpp 1398–1723 GetDownscaleFinalSizeAndClampedDownscale·DownscaleImage).
// 크기 계산은 UE float 식 그대로, 새 경로는 옵션 필터 재표본(build_resize — UE stb_image_resize2와
// 같은 식의 결정적 구현), 옛 경로는 UE 원본과 같은 식·연산 순서(2× 단계 + 점·bilinear·sharpen
// 표본)다.
namespace rocks::texture_build_detail {

namespace build_downscale {

namespace {

// UE FTextureDownscaleSettings BlockSize다(압축 여부와 무관하게 4).
constexpr int32 DownscaleBlockSize = 4;
// 옛 경로가 2× 단계를 멈추는 배율이다(TCM 1612 — 2보다 클 때만).
constexpr float HalvingRatio = 2.0f;
// 옛 경로 Sharpen 커널 크기와 단계당 sharpen이다(TCM 1658–1662).
constexpr uint32 LegacySharpenKernelSize = 8;
constexpr float LegacySharpenStep = 0.2f;

float UeMinFloat(float a, float b) noexcept {
    return a < b ? a : b;
}

float UeMaxFloat(float a, float b) noexcept {
    return b < a ? a : b;
}

float UeClampFloat(float value, float low, float high) noexcept {
    return UeMaxFloat(UeMinFloat(value, high), low);
}

// UE RoundToInt(float) = FloorToInt32(F + 0.5f)·CeilToInt(float).
int32 UeRoundToInt(float value) noexcept {
    return static_cast<int32>(floorf(value + 0.5f));
}

int32 UeCeilToInt(float value) noexcept {
    return static_cast<int32>(ceilf(value));
}

int32 UeMaxInt(int32 a, int32 b) noexcept {
    return b < a ? a : b;
}

int32 UeGreatestCommonDivisor(int32 a, int32 b) noexcept {
    while (b != 0) {
        const int32 rest = a % b;
        a = b;
        b = rest;
    }

    return a;
}

// 새 경로 필터다(TCM 1504–1563).
build_resize::ResampleFilter FilterFor(TextureDownscaleOptions options) noexcept {
    using build_resize::ResampleFilter;
    switch (options) {
    case TextureDownscaleOptions::Unfiltered:
        return ResampleFilter::PointSample;
    case TextureDownscaleOptions::SimpleAverage:
        return ResampleFilter::Triangle;
    case TextureDownscaleOptions::Sharpen0:
        return ResampleFilter::CubicBSpline;
    case TextureDownscaleOptions::Sharpen3:
    case TextureDownscaleOptions::Sharpen4:
        return ResampleFilter::MitchellQuarter;
    case TextureDownscaleOptions::Sharpen5:
    case TextureDownscaleOptions::Sharpen6:
        return ResampleFilter::MitchellSixth;
    case TextureDownscaleOptions::Sharpen7:
    case TextureDownscaleOptions::Sharpen8:
        return ResampleFilter::CatmullRom;
    case TextureDownscaleOptions::Sharpen9:
        return ResampleFilter::MitchellNegativeSixth;
    case TextureDownscaleOptions::Sharpen10:
        return ResampleFilter::MitchellNegativeThird;
    case TextureDownscaleOptions::Default:
    case TextureDownscaleOptions::Sharpen1:
    case TextureDownscaleOptions::Sharpen2:
        break;
    }

    return ResampleFilter::Mitchell;
}

// UE LookupSourceMipBilinear·Bilerp(TCM 1305–1358): 좌표를 [0, 크기 − 1]로 자르고 Trunc, Lerp는
// A + t · (B − A).
void Bilinear(const Level& source, uint32 plane, float x, float y, float* out) noexcept {
    const int64 width = source.width;
    const int64 height = source.height;
    x = UeClampFloat(x, 0.0f, static_cast<float>(width) - 1.0f);
    y = UeClampFloat(y, 0.0f, static_cast<float>(height) - 1.0f);
    const int64 x0 = static_cast<int64>(x);
    const int64 y0 = static_cast<int64>(y);
    const float fractionX = x - static_cast<float>(x0);
    const float fractionY = y - static_cast<float>(y0);
    const int64 x1 = x0 + 1 < width - 1 ? x0 + 1 : width - 1;
    const int64 y1 = y0 + 1 < height - 1 ? y0 + 1 : height - 1;
    const float* base = source.texels.Data() + plane * source.PlaneTexels() * Channels;
    const float* s00 = base + (x0 + y0 * width) * static_cast<int64>(Channels);
    const float* s10 = base + (x1 + y0 * width) * static_cast<int64>(Channels);
    const float* s01 = base + (x0 + y1 * width) * static_cast<int64>(Channels);
    const float* s11 = base + (x1 + y1 * width) * static_cast<int64>(Channels);
    for (usize channel = 0; channel < Channels; ++channel) {
        const float top = s00[channel] + fractionX * (s10[channel] - s00[channel]);
        const float bottom = s01[channel] + fractionX * (s11[channel] - s01[channel]);
        out[channel] = top + fractionY * (bottom - top);
    }
}

// 옛 경로 마지막 표본 입력이다.
struct LegacyJob {
    const Level* source;
    Level* dest;
    float ratio;
    bool unfiltered;
    bool bilinear;
    build_kernel::MipKernel kernel;
};

// UE DownscaleImage 마지막 단계(TCM 1676–1721)의 대상 행 [begin, end)다(행 번호는 평면 × 높이 + y).
void LegacyRows(void* context, uint64 begin, uint64 end) noexcept {
    const LegacyJob& job = *static_cast<const LegacyJob*>(context);
    const Level& source = *job.source;
    Level& dest = *job.dest;
    const int64 center = static_cast<int64>(job.kernel.size) / 2 - 1;
    for (uint64 row = begin; row < end; ++row) {
        const uint32 plane = static_cast<uint32>(row / dest.height);
        const uint32 y = static_cast<uint32>(row % dest.height);
        const float sourceY = static_cast<float>(y) * job.ratio;
        const int64 roundedY = UeRoundToInt(sourceY);
        float* target =
            dest.texels.Data() + (plane * dest.PlaneTexels() + usize{y} * dest.width) * Channels;
        for (uint32 x = 0; x < dest.width; ++x, target += Channels) {
            const float sourceX = static_cast<float>(x) * job.ratio;
            float color[Channels] = {0.0f, 0.0f, 0.0f, 0.0f};
            if (job.unfiltered) {
                // LookupSourceMip<MGTAM_Clamp>.
                int64 sx = UeRoundToInt(sourceX);
                int64 sy = roundedY;
                sx = sx < 0 ? 0 : (sx < source.width - 1 ? sx : source.width - 1);
                sy = sy < 0 ? 0 : (sy < source.height - 1 ? sy : source.height - 1);
                const float* sample =
                    source.texels.Data() +
                    ((plane * source.PlaneTexels()) + static_cast<usize>(sx + sy * source.width)) *
                        Channels;
                for (usize channel = 0; channel < Channels; ++channel) {
                    color[channel] = sample[channel];
                }
            } else if (job.bilinear) {
                Bilinear(source, plane, sourceX, sourceY, color);
            } else {
                for (uint32 ky = 0; ky < job.kernel.size; ++ky) {
                    for (uint32 kx = 0; kx < job.kernel.size; ++kx) {
                        const float weight = job.kernel.weights2D[kx + ky * job.kernel.size];
                        float sample[Channels];
                        Bilinear(source, plane,
                                 (sourceX + static_cast<float>(kx)) - static_cast<float>(center),
                                 (sourceY + static_cast<float>(ky)) - static_cast<float>(center),
                                 sample);
                        for (usize channel = 0; channel < Channels; ++channel) {
                            const float product = weight * sample[channel];
                            color[channel] += product;
                        }
                    }
                }
            }

            for (usize channel = 0; channel < Channels; ++channel) {
                target[channel] = color[channel];
            }
        }
    }
}

// UE DownscaleImage 옛 경로(TCM 1585–1722).
Result<void> LegacyDownscale(Allocator& allocator, Level& level, uint32 finalX, uint32 finalY,
                             TextureDownscaleOptions options,
                             const TextureBuildExecution& execution) noexcept {
    const bool unfiltered = options == TextureDownscaleOptions::Unfiltered;
    const bool sharpen = options >= TextureDownscaleOptions::Sharpen0 &&
                         options <= TextureDownscaleOptions::Sharpen10;
    // Default는 해석(GetDownscaleOptions)이 SimpleAverage로 바꾼 뒤에만 온다(UE check).
    if (!sharpen && !unfiltered && options != TextureDownscaleOptions::SimpleAverage) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 배율을 블록 정렬 뒤 크기로 다시 구한다(X만 — 종횡비가 어긋나면 Y도 X 배율).
    float ratio = static_cast<float>(level.width) / static_cast<float>(finalX);
    while (ratio > HalvingRatio) {
        Level half(allocator);
        if (auto halved = build_mips::HalveClamped(allocator, level, unfiltered, half, execution);
            !halved) {
            return halved;
        }

        level = rocks::Move(half);
        ratio /= HalvingRatio;
    }

    if (level.width == finalX && level.height == finalY) {
        return Result<void>::Success();
    }

    LegacyJob job{&level, nullptr, 0.0f, unfiltered, false, {}};
    uint32 kernelSize = 2;
    float sharpening = 0.0f;
    if (sharpen) {
        sharpening = static_cast<float>(static_cast<int32>(options) -
                                        static_cast<int32>(TextureDownscaleOptions::Sharpen0)) *
                     LegacySharpenStep;
        kernelSize = LegacySharpenKernelSize;
    } else {
        job.bilinear = options == TextureDownscaleOptions::SimpleAverage;
    }

    job.kernel = build_kernel::BuildMipKernel(kernelSize, sharpening);
    Level dest(allocator);
    if (auto made = dest.Allocate(finalX, finalY, level.depth, level.layers); !made) {
        return made;
    }

    job.dest = &dest;
    job.ratio = static_cast<float>(level.width) / static_cast<float>(finalX);
    const build_mips::RowPlan plan =
        build_mips::PlanRows(uint64{dest.layers} * dest.depth * dest.height, dest.width);
    if (auto ran = build_mips::RunRows(execution, plan, &job, &LegacyRows); !ran) {
        return ran;
    }

    level = rocks::Move(dest);
    return Result<void>::Success();
}

} // namespace

void DownscaleSizeFor(uint32 width, uint32 height, float downscale, bool useNewMipFilter,
                      uint32& outWidth, uint32& outHeight) noexcept {
    const int32 sourceX = static_cast<int32>(width);
    const int32 sourceY = static_cast<int32>(height);
    const float ratio = UeClampFloat(downscale, 1.0f, MaxDownscaleRatio);
    // 원본이 블록 정렬이면 결과도 정렬을 지킨다(DXT 형식 요구).
    const bool aligned = sourceX % DownscaleBlockSize == 0 && sourceY % DownscaleBlockSize == 0;
    int32 finalX = 0;
    int32 finalY = 0;
    if (useNewMipFilter) {
        if (aligned) {
            // 짧은 축의 블록 수를 먼저 정하고 긴 축은 종횡비로 정한다.
            const float blockRatio = ratio * static_cast<float>(DownscaleBlockSize);
            int32 blocksX = 0;
            int32 blocksY = 0;
            if (sourceX >= sourceY) {
                blocksY = UeRoundToInt(static_cast<float>(sourceY) / blockRatio);
                blocksX = UeRoundToInt(static_cast<float>(blocksY * sourceX) /
                                       static_cast<float>(sourceY));
            } else {
                blocksX = UeRoundToInt(static_cast<float>(sourceX) / blockRatio);
                blocksY = UeRoundToInt(static_cast<float>(blocksX * sourceY) /
                                       static_cast<float>(sourceX));
            }

            finalX = UeMaxInt(blocksX, 1) * DownscaleBlockSize;
            finalY = UeMaxInt(blocksY, 1) * DownscaleBlockSize;
        } else {
            finalX = UeMaxInt(1, UeRoundToInt(static_cast<float>(sourceX) / ratio));
            finalY = UeMaxInt(1, UeRoundToInt(static_cast<float>(sourceY) / ratio));
        }
    } else {
        finalX = UeCeilToInt(static_cast<float>(sourceX) / ratio);
        finalY = UeCeilToInt(static_cast<float>(sourceY) / ratio);
        if (aligned) {
            // 종횡비와 블록 정렬을 함께 지키는 격자(GCD)에 맞춘다(int GridSnap — 가장 가까운 칸).
            const int32 divisor = UeGreatestCommonDivisor(sourceX, sourceY);
            const int32 grid = (sourceX / divisor) * DownscaleBlockSize;
            finalX = ((finalX + grid / 2) / grid) * grid;
            finalX = UeMaxInt(grid, finalX);
            finalY = static_cast<int32>((int64{finalX} * sourceY) / sourceX);
        }
    }

    outWidth = static_cast<uint32>(finalX);
    outHeight = static_cast<uint32>(finalY);
}

Result<void> Downscale(Allocator& allocator, Level& level, float downscale,
                       TextureDownscaleOptions options, bool useNewMipFilter,
                       const TextureBuildExecution& execution) noexcept {
    if (!(downscale > 1.0f)) {
        return Result<void>::Success();
    }

    uint32 finalX = 0;
    uint32 finalY = 0;
    DownscaleSizeFor(level.width, level.height, downscale, useNewMipFilter, finalX, finalY);
    if (useNewMipFilter) {
        return build_resize::ResampleWith(allocator, level, finalX, finalY, FilterFor(options));
    }

    return LegacyDownscale(allocator, level, finalX, finalY, options, execution);
}

} // namespace build_downscale

} // namespace rocks::texture_build_detail

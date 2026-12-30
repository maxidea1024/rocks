#include <Renderer/PostLocalExposure.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <RenderData/PostCurve.h>
#include <Renderer/RendererLog.h>

#include <Platform/PlatformMath.h>

// bilateral 지역 노출 CPU 참조다(Docs/Design/Renderer 51.4.3절 PP1c).
namespace rocks::render {

namespace {

double LocalExp2(double value) noexcept {
    return platform::PlatformMath::Pow(2.0, value);
}

double LocalLog2(double value) noexcept {
    return platform::PlatformMath::Log2(value);
}

bool NearlyOne(float value) noexcept {
    return math::Abs(static_cast<double>(value) - 1.0) <= LocalExposureNearlyEqualTolerance;
}

double LocalSaturate(double value) noexcept {
    return math::Clamp(value, 0.0, 1.0);
}

// 고정소수 한쪽(uint(max(x × 512, 0)) & 0xFFFF)이다.
uint32 PackHalf(double value) noexcept {
    constexpr double UintMaximum = 4294967295.0;
    const double scaled = math::Clamp(value * LocalExposurePackScale, 0.0, UintMaximum);
    return static_cast<uint32>(scaled) & LocalExposurePackMask;
}

// detail 0 지역 노출(평균 지역 노출 — 밑 = 휘도)이다.
double AverageLogLocalExposure(double baseLogLuminance, double logMiddleGrey,
                               const LocalExposureParameters& local) noexcept {
    return CalculateLogLocalExposure(baseLogLuminance, baseLogLuminance, logMiddleGrey,
                                     local.highlightContrast, local.shadowContrast, 0.0, local);
}

} // namespace

bool LocalExposureEnabled(const PostSettings& settings) noexcept {
    return !NearlyOne(settings.localExposureHighlightContrastScale) ||
           !NearlyOne(settings.localExposureShadowContrastScale) ||
           settings.localExposureHighlightContrastCurve.present ||
           settings.localExposureShadowContrastCurve.present ||
           !NearlyOne(settings.localExposureDetailStrength);
}

IntVec2 LocalExposureGridTiles(IntVec2 size) noexcept {
    if (size.x <= 0 || size.y <= 0) {
        return IntVec2(0, 0);
    }

    const int32 side = static_cast<int32>(LocalExposureTileSide);
    return IntVec2((size.x + side - 1) / side, (size.y + side - 1) / side);
}

LocalExposureParameters ComputeLocalExposureParameters(const PostSettings& settings,
                                                       const EyeAdaptationParameters& eye,
                                                       IntVec2 gridInputSize,
                                                       double lastAverageSceneLuminance,
                                                       bool visualize) noexcept {
    LocalExposureParameters out;
    const bool on = visualize || LocalExposureEnabled(settings);
    out.enabled = settings.localExposureMethod == LocalExposureMethod::Bilateral && on;
    out.fusion = settings.localExposureMethod == LocalExposureMethod::Fusion && on;
    out.middleGreyCompensation = LocalExp2(settings.localExposureMiddleGreyBias);
    if (eye.manual) {
        // 수동 노출은 노출 보정 설정과 스칼라 커브(LUT를 쓰면 1, 끄면 직전 평균의 CPU 커브 —
        // 51.4.6절 PP1f2)를 middle grey에서 뺀다(UE PostProcessLocalExposure.cpp:202–203).
        out.middleGreyCompensation /= eye.compensation * eye.compensationCurve;
    }

    out.highlightContrast = settings.localExposureHighlightContrastScale;
    out.shadowContrast = settings.localExposureShadowContrastScale;
    if (lastAverageSceneLuminance > 0.0) {
        // UE LuminanceToEV100(LuminanceMax, L) = log2(L ÷ LuminanceMax), 포화 휘도로 log2(1 ÷
        // 0.18).
        const float ev =
            static_cast<float>(LocalLog2(lastAverageSceneLuminance / eye.luminanceMax) +
                               LocalLog2(1.0 / ExposureMiddleGrey));
        // UE UCurveFloat::GetFloatValue는 키가 없으면 0이다(FRichCurve::Eval 기본 0).
        if (settings.localExposureHighlightContrastCurve.present) {
            out.highlightContrast *=
                EvaluatePostCurve(settings.localExposureHighlightContrastCurve, ev, 0.0f);
        }

        if (settings.localExposureShadowContrastCurve.present) {
            out.shadowContrast *=
                EvaluatePostCurve(settings.localExposureShadowContrastCurve, ev, 0.0f);
        }
    }

    if (settings.localExposureMethod == LocalExposureMethod::Fusion) {
        // Fusion은 대비를 노출 배율로 쓴다(UE :230–237 — 커브 곱 다음, lerp(6, 0, c) = 6 − 6c).
        out.highlightContrast = LocalExp2(
            -(ExposureFusionContrastStops - ExposureFusionContrastStops * out.highlightContrast));
        out.shadowContrast = LocalExp2(ExposureFusionContrastStops -
                                       ExposureFusionContrastStops * out.shadowContrast);
    }

    out.detailStrength = settings.localExposureDetailStrength;
    out.blurredLuminanceBlend = settings.localExposureBlurredLuminanceBlend;
    out.highlightThreshold = settings.localExposureHighlightThreshold;
    out.shadowThreshold = settings.localExposureShadowThreshold;
    out.highlightThresholdRangeInverse =
        math::Max(1.0 - static_cast<double>(settings.localExposureHighlightThresholdStrength), 0.0);
    out.shadowThresholdRangeInverse =
        math::Max(1.0 - static_cast<double>(settings.localExposureShadowThresholdStrength), 0.0);
    out.gridTiles = LocalExposureGridTiles(gridInputSize);
    if (out.gridTiles.x > 0 && out.gridTiles.y > 0) {
        const double side = static_cast<double>(LocalExposureTileSide);
        out.gridUvScale[0] = static_cast<double>(gridInputSize.x) / side / out.gridTiles.x;
        out.gridUvScale[1] = static_cast<double>(gridInputSize.y) / side / out.gridTiles.y;
    }

    return out;
}

uint32 PackLocalExposureSample(double weight, double weightedPosition) noexcept {
    return (PackHalf(weight) << LocalExposurePackShift) | PackHalf(weightedPosition);
}

bool BuildLocalExposureGrid(Span<const double> luminance, IntVec2 size,
                            const EyeAdaptationParameters& eye, Span<double> out,
                            Span<uint32> counts) noexcept {
    const IntVec2 tiles = LocalExposureGridTiles(size);
    const usize cells = static_cast<usize>(tiles.x) * static_cast<usize>(tiles.y) *
                        static_cast<usize>(LocalExposureGridDepth);
    if (tiles.x <= 0 ||
        luminance.Size() < static_cast<usize>(size.x) * static_cast<usize>(size.y) ||
        out.Size() != cells * 2 || counts.Size() != cells) {
        return false;
    }

    for (uint32& count : counts) {
        count = 0;
    }

    constexpr uint32 Threads = LocalExposureGroupSide * LocalExposureGroupSide;
    constexpr uint32 Step = LocalExposureGroupSide * 2;
    const double last = static_cast<double>(LocalExposureGridDepth - 1);
    uint32 shared[LocalExposureGridDepth][Threads];
    for (int32 tileY = 0; tileY < tiles.y; ++tileY) {
        for (int32 tileX = 0; tileX < tiles.x; ++tileX) {
            const usize tileIndex = static_cast<usize>(tileY) * tiles.x + tileX;
            const usize plane = static_cast<usize>(tiles.x) * static_cast<usize>(tiles.y);
            for (auto& bucket : shared) {
                for (uint32& value : bucket) {
                    value = 0;
                }
            }

            for (uint32 threadY = 0; threadY < LocalExposureGroupSide; ++threadY) {
                for (uint32 threadX = 0; threadX < LocalExposureGroupSide; ++threadX) {
                    const uint32 thread = threadX + threadY * LocalExposureGroupSide;
                    for (uint32 y = 0; y < LocalExposureTileSide; y += Step) {
                        for (uint32 x = 0; x < LocalExposureTileSide; x += Step) {
                            const int32 texelX = tileX * static_cast<int32>(LocalExposureTileSide) +
                                                 static_cast<int32>(x + threadX * 2);
                            const int32 texelY = tileY * static_cast<int32>(LocalExposureTileSide) +
                                                 static_cast<int32>(y + threadY * 2);
                            if (texelX >= size.x - 1 || texelY >= size.y - 1) {
                                continue;
                            }

                            for (int32 dy = 0; dy < 2; ++dy) {
                                for (int32 dx = 0; dx < 2; ++dx) {
                                    const double value =
                                        luminance[static_cast<usize>(texelY + dy) * size.x +
                                                  static_cast<usize>(texelX + dx)];
                                    const double position =
                                        LocalLog2(value) * eye.histogramScale + eye.histogramBias;
                                    const double bucketPosition = LocalSaturate(position) * last;
                                    const uint32 floored = static_cast<uint32>(bucketPosition);
                                    const uint32 bucket0 = floored < LocalExposureGridDepth - 1
                                                               ? floored
                                                               : LocalExposureGridDepth - 1;
                                    const uint32 bucket1 = bucket0 + 1 < LocalExposureGridDepth
                                                               ? bucket0 + 1
                                                               : LocalExposureGridDepth - 1;
                                    const double weight1 =
                                        bucketPosition - math::Floor(bucketPosition);
                                    const double weight0 = 1.0 - weight1;
                                    shared[bucket0][thread] +=
                                        PackLocalExposureSample(weight0, position * weight0);
                                    shared[bucket1][thread] +=
                                        PackLocalExposureSample(weight1, position * weight1);
                                    ++counts[tileIndex + plane * bucket0];
                                    ++counts[tileIndex + plane * bucket1];
                                }
                            }
                        }
                    }
                }
            }

            for (uint32 bucket = 0; bucket < LocalExposureGridDepth; ++bucket) {
                double sum = 0.0;
                double sumLog = 0.0;
                // UE와 같이 y 바깥·x 안 순서로 푼다.
                for (uint32 threadY = 0; threadY < LocalExposureGroupSide; ++threadY) {
                    for (uint32 threadX = 0; threadX < LocalExposureGroupSide; ++threadX) {
                        const uint32 packed =
                            shared[bucket][threadX + threadY * LocalExposureGroupSide];
                        const double weight =
                            static_cast<double>(packed >> LocalExposurePackShift) /
                            LocalExposurePackScale;
                        const double weighted =
                            static_cast<double>(packed & LocalExposurePackMask) /
                            LocalExposurePackScale;
                        sumLog += (weighted - weight * eye.histogramBias) / eye.histogramScale;
                        sum += weight;
                    }
                }

                const usize cell = tileIndex + plane * bucket;
                out[cell * 2] = sumLog;
                out[cell * 2 + 1] = sum;
            }
        }
    }

    return true;
}

double CalculateLogLocalExposure(double logLuminance, double baseLogLuminance, double logMiddleGrey,
                                 double highlightContrast, double shadowContrast,
                                 double detailStrength,
                                 const LocalExposureParameters& local) noexcept {
    const double detail = logLuminance - baseLogLuminance;
    double centered = baseLogLuminance - logMiddleGrey;
    const bool highlight = centered > 0.0;
    const double contrast = highlight ? highlightContrast : shadowContrast;
    const double threshold = highlight ? local.highlightThreshold : local.shadowThreshold;
    const double rangeInverse =
        highlight ? local.highlightThresholdRangeInverse : local.shadowThresholdRangeInverse;
    const double m =
        highlight ? math::Max(0.0, centered - threshold) : math::Min(0.0, centered + threshold);
    const double t = LocalSaturate((math::Abs(centered) - threshold) * rangeInverse);
    const double smooth = t * t * (3.0 - 2.0 * t);
    const double offset = (centered - m) * (1.0 - smooth);
    centered -= offset;
    const double logLocal = logMiddleGrey + offset + centered * contrast + detail * detailStrength;
    return logLocal - logLuminance;
}

double CalculateBaseLogLuminance(double bilateralLogLuminance, double blurredLogLuminance,
                                 double blend, double exposureScale) noexcept {
    return math::Lerp(bilateralLogLuminance, blurredLogLuminance, blend) + LocalLog2(exposureScale);
}

double AverageLocalExposureFromHistogram(Span<const double> histogram, double exposureScale,
                                         double compensation, const EyeAdaptationParameters& eye,
                                         const LocalExposureParameters& local) noexcept {
    if (!local.enabled) {
        return 1.0;
    }

    const double logMiddleGrey =
        LocalLog2(ExposureMiddleGrey * compensation * local.middleGreyCompensation);
    const double logExposure = LocalLog2(exposureScale);
    double sum = 0.0;
    double weight = 0.0;
    for (usize index = 0; index < histogram.Size(); ++index) {
        const double logLuminance =
            (static_cast<double>(index) / static_cast<double>(PostHistogramBucketCount - 1) -
             eye.histogramBias) /
            eye.histogramScale;
        sum += AverageLogLocalExposure(logLuminance + logExposure, logMiddleGrey, local) *
               histogram[index];
        weight += histogram[index];
    }

    return LocalExp2(sum / math::Max(LocalExposureAverageMinWeight, weight));
}

double AverageLocalExposureBasic(Span<const double> alpha, int32 width, int32 height,
                                 double exposureScale, double compensation,
                                 const EyeAdaptationParameters& eye,
                                 const LocalExposureParameters& local) noexcept {
    const uint32 rectWidth = width > 0 ? static_cast<uint32>(width) : 0u;
    const uint32 rectHeight = height > 0 ? static_cast<uint32>(height) : 0u;
    if (alpha.Size() < static_cast<usize>(rectWidth) * rectHeight) {
        Log::Error(LogRenderer,
                   "Basic average local exposure got {Count} alpha values for a {Width}x{Height} "
                   "stage; the average is 0",
                   alpha.Size(), width, height);
        return 0.0;
    }

    if (!local.enabled) {
        return 1.0;
    }

    const double logMiddleGrey =
        LocalLog2(ExposureMiddleGrey * compensation * local.middleGreyCompensation);
    const double logExposure = LocalLog2(exposureScale);
    const uint32 side = ExposureBasicGridSide;
    double sum = 0.0;
    double count = 0.0;
    for (uint32 gridY = 0; gridY < side; ++gridY) {
        for (uint32 gridX = 0; gridX < side; ++gridX) {
            const uint32 minX = rectWidth * gridX / side;
            const uint32 maxX = rectWidth * (gridX + 1) / side;
            const uint32 minY = rectHeight * gridY / side;
            const uint32 maxY = rectHeight * (gridY + 1) / side;
            double value = 0.0;
            double samples = ExposureBasicEmptyWeight;
            if (maxX != minX && maxY != minY) {
                for (uint32 x = minX; x < maxX; ++x) {
                    for (uint32 y = minY; y < maxY; ++y) {
                        value += alpha[static_cast<usize>(y) * rectWidth + x];
                    }
                }

                samples = static_cast<double>((maxX - minX) * (maxY - minY));
            }

            const double logLuminance = (value / samples - eye.histogramBias) / eye.histogramScale;
            sum +=
                AverageLogLocalExposure(logLuminance + logExposure, logMiddleGrey, local) * samples;
            count += samples;
        }
    }

    return LocalExp2(sum / count);
}

namespace {

int32 LocalExposureClampTexel(int32 index, int32 size) noexcept {
    return index < 0 ? 0 : (index >= size ? size - 1 : index);
}

// grid 칸 하나의 (Σ log 휘도, Σ 가중)이다.
void LocalExposureGridCell(const LocalExposureTextures& textures, int32 x, int32 y, int32 z,
                           double (&out)[2]) noexcept {
    const usize cell = static_cast<usize>(x) +
                       static_cast<usize>(textures.gridTiles.x) *
                           (static_cast<usize>(y) +
                            static_cast<usize>(textures.gridTiles.y) * static_cast<usize>(z));
    out[0] = static_cast<double>(textures.grid[cell * 4]);
    out[1] = static_cast<double>(textures.grid[cell * 4 + 1]);
}

} // namespace

bool SampleLocalExposureGrid(double logLuminance, double u, double v,
                             const LocalExposureTextures& textures,
                             const EyeAdaptationParameters& eye,
                             const LocalExposureParameters& local, double (&out)[2]) noexcept {
    out[0] = 0.0;
    out[1] = 0.0;
    const IntVec2 tiles = textures.gridTiles;
    const usize gridFloats =
        tiles.x > 0 && tiles.y > 0
            ? static_cast<usize>(tiles.x) * static_cast<usize>(tiles.y) * LocalExposureGridDepth * 4
            : 0;
    if (gridFloats == 0 || textures.grid.Size() < gridFloats) {
        Log::Error(LogRenderer,
                   "Local exposure grid sample got a {Width}x{Height} grid with {Floats} floats; "
                   "the sample is 0",
                   tiles.x, tiles.y, textures.grid.Size());
        return false;
    }

    const int32 depth = static_cast<int32>(LocalExposureGridDepth);
    const double position = logLuminance * eye.histogramScale + eye.histogramBias;
    const double uvw[3] = {u * local.gridUvScale[0], v * local.gridUvScale[1],
                           (position * (depth - 1) + 0.5) / depth};
    const int32 sizes[3] = {tiles.x, tiles.y, depth};
    int32 p0[3];
    int32 p1[3];
    double fraction[3];
    for (uint32 axis = 0; axis < 3; ++axis) {
        const double texel = uvw[axis] * sizes[axis] - 0.5;
        const double base = math::Floor(texel);
        fraction[axis] = texel - base;
        p0[axis] = LocalExposureClampTexel(static_cast<int32>(base), sizes[axis]);
        p1[axis] = LocalExposureClampTexel(static_cast<int32>(base) + 1, sizes[axis]);
    }

    for (uint32 k = 0; k < 2; ++k) {
        for (uint32 j = 0; j < 2; ++j) {
            for (uint32 i = 0; i < 2; ++i) {
                double cell[2];
                LocalExposureGridCell(textures, i == 0 ? p0[0] : p1[0], j == 0 ? p0[1] : p1[1],
                                      k == 0 ? p0[2] : p1[2], cell);
                const double weight = (i == 0 ? 1.0 - fraction[0] : fraction[0]) *
                                      (j == 0 ? 1.0 - fraction[1] : fraction[1]) *
                                      (k == 0 ? 1.0 - fraction[2] : fraction[2]);
                out[0] += cell[0] * weight;
                out[1] += cell[1] * weight;
            }
        }
    }

    return true;
}

double SampleBaseLogLuminance(double logLuminance, double exposureScale, double u, double v,
                              const LocalExposureTextures& textures,
                              const EyeAdaptationParameters& eye,
                              const LocalExposureParameters& local) noexcept {
    const usize blurredTexels = textures.blurredSize.x > 0 && textures.blurredSize.y > 0
                                    ? static_cast<usize>(textures.blurredSize.x) *
                                          static_cast<usize>(textures.blurredSize.y)
                                    : 0;
    if (textures.blurred.Size() < blurredTexels) {
        Log::Error(LogRenderer,
                   "Local exposure base luminance got {Blurred} blurred values for a "
                   "{Width}x{Height} blurred texture; the base is 0",
                   textures.blurred.Size(), textures.blurredSize.x, textures.blurredSize.y);
        return 0.0;
    }

    double sampled[2];
    if (!SampleLocalExposureGrid(logLuminance, u, v, textures, eye, local, sampled)) {
        return 0.0;
    }

    double blurred = 0.0;
    if (blurredTexels > 0) {
        const IntVec2 size = textures.blurredSize;
        const double px = u * size.x - 0.5;
        const double py = v * size.y - 0.5;
        const double bx = math::Floor(px);
        const double by = math::Floor(py);
        const double fx = px - bx;
        const double fy = py - by;
        const int32 x0 = LocalExposureClampTexel(static_cast<int32>(bx), size.x);
        const int32 x1 = LocalExposureClampTexel(static_cast<int32>(bx) + 1, size.x);
        const int32 y0 = LocalExposureClampTexel(static_cast<int32>(by), size.y);
        const int32 y1 = LocalExposureClampTexel(static_cast<int32>(by) + 1, size.y);
        auto at = [&](int32 x, int32 y) noexcept {
            return textures.blurred[static_cast<usize>(y) * static_cast<usize>(size.x) + x];
        };
        blurred = math::Lerp(math::Lerp(at(x0, y0), at(x1, y0), fx),
                             math::Lerp(at(x0, y1), at(x1, y1), fx), fy);
    }

    const double bilateral = sampled[1] < LocalExposureGridMinWeight
                                 ? blurred
                                 : sampled[0] / math::Max(sampled[1], LocalExposureGridMinWeight);
    return CalculateBaseLogLuminance(bilateral, blurred, local.blurredLuminanceBlend,
                                     exposureScale);
}

double LocalExposureAt(const double (&color)[3], double exposureScale, double compensation,
                       double u, double v, const LocalExposureTextures& textures,
                       const EyeAdaptationParameters& eye,
                       const LocalExposureParameters& local) noexcept {
    if (!local.enabled) {
        return 1.0;
    }

    const double luminance =
        math::Max(color[0] * eye.luminanceWeights[0] + color[1] * eye.luminanceWeights[1] +
                      color[2] * eye.luminanceWeights[2],
                  eye.luminanceMin);
    const double logLuminance = LocalLog2(luminance);
    const double base =
        SampleBaseLogLuminance(logLuminance, exposureScale, u, v, textures, eye, local);
    const double logMiddleGrey =
        LocalLog2(ExposureMiddleGrey * compensation * local.middleGreyCompensation);
    return LocalExp2(CalculateLogLocalExposure(logLuminance + LocalLog2(exposureScale), base,
                                               logMiddleGrey, local.highlightContrast,
                                               local.shadowContrast, local.detailStrength, local));
}

uint32 ExposureFusionMipCount(IntVec2 extent, int32 levels) noexcept {
    if (extent.x <= 0 || extent.y <= 0) {
        return 0;
    }

    const int32 shortSide = extent.x < extent.y ? extent.x : extent.y;
    const uint32 maximum =
        static_cast<uint32>(math::Floor(LocalLog2(static_cast<double>(shortSide)))) + 1u;
    // UE Clamp((uint32)levels, 1, MaxMips)다 — 음수는 uint32로 아주 커져 maximum이 된다.
    const uint32 requested = static_cast<uint32>(levels);
    if (requested < 1u) {
        return 1;
    }

    return requested < maximum ? requested : maximum;
}

bool ExposureFusionChainSizes(IntVec2 viewRectMin, IntVec2 renderSize, uint32 count,
                              Span<IntVec2> out) noexcept {
    if (count > out.Size() || renderSize.x <= 0 || renderSize.y <= 0) {
        return false;
    }

    IntVec2 rectMin = viewRectMin;
    IntVec2 rectMax = viewRectMin + renderSize;
    for (uint32 stage = 0; stage < count; ++stage) {
        if (stage > 0) {
            rectMin = IntVec2(rectMin.x / 2, rectMin.y / 2);
            rectMax = IntVec2((rectMax.x + 1) / 2, (rectMax.y + 1) / 2);
        }

        const IntVec2 size(rectMax.x - rectMin.x, rectMax.y - rectMin.y);
        out[stage] = IntVec2(size.x > 1 ? size.x : 1, size.y > 1 ? size.y : 1);
    }

    return true;
}

double ExposureFusionWeight(double value, double target) noexcept {
    const double offset = value - target;
    return LocalExp2(-offset * offset /
                     (2.0 * ExposureFusionWeightSigma * ExposureFusionWeightSigma));
}

int32 MirrorTexelIndex(int32 index, int32 size) noexcept {
    if (size <= 0) {
        return 0;
    }

    // mirror는 i와 −1 − i가 같은 texel이다.
    const uint32 folded = index < 0 ? static_cast<uint32>(-1 - index) : static_cast<uint32>(index);
    const uint32 period = static_cast<uint32>(size) * 2u;
    const uint32 m = folded % period;
    return static_cast<int32>(m < static_cast<uint32>(size) ? m : period - 1u - m);
}

} // namespace rocks::render

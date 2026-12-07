#include "PostChainSelfTest.h"

#include "CpuDisplayColor.h"
#include "SandboxShaders.h"
#include <Core/Containers/Array.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/FrameArena.h>
#include <Platform/PlatformMath.h>
#include <RenderBase/PipelineCache.h>
#include <RenderBase/RenderHandle.h>
#include <RenderBase/RenderLane.h>
#include <RenderGraph/GraphResourcePool.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/PostBloom.h>
#include <Renderer/PostChainGpu.h>
#include <Renderer/PostExposure.h>
#include <RendererShaders/RendererShaderTypes.h>
#include <stdio.h>

namespace sandbox {

namespace {

using namespace rocks;

uint32 failures = 0;
const char* backendName = "";

void Check(bool condition, const char* what) noexcept {
    if (!condition) {
        ++failures;
        printf("  [FAIL] %s post chain: %s\n", backendName, what);
    }
}

// 합성 장면이다. 띠 장면(64×48, view (1, 1)–61×45 — 홀수라 마지막 열·행은 histogram에서 빠진다):
// 왼쪽 30열 0.5, 나머지 2.0, view 밖·마지막 열·행은 1000(세면 평균이 크게 바뀐다). 점광 장면
// (400×240, view (4, 2)–390×236 — bloom fast 단이 생긴다): 바탕 0.05, 8×8 사각형 50, 한 픽셀 500,
// 가로 선 8, view 밖 1000(bloom 1단이 view 사각형 안만 읽는지 본다).
enum class ScenePattern : uint8 {
    Bands,
    Spots
};

struct SceneDesc {
    uint32 width = 0;
    uint32 height = 0;
    int32 viewMinX = 0;
    int32 viewMinY = 0;
    int32 viewWidth = 0;
    int32 viewHeight = 0;
    ScenePattern pattern = ScenePattern::Bands;
};

constexpr SceneDesc BandsScene{64, 48, 1, 1, 61, 45, ScenePattern::Bands};
constexpr SceneDesc SpotsScene{400, 240, 4, 2, 390, 236, ScenePattern::Spots};
constexpr int32 DarkColumns = 30;
constexpr double DarkValue = 0.5;
constexpr double BrightValue = 2.0;
constexpr double OutsideValue = 1000.0;
constexpr double SpotsBackground = 0.05;
constexpr double SpotsSquare = 50.0;
constexpr double SpotsPixel = 500.0;
constexpr double SpotsLine = 8.0;
// 점광 장면의 사각형·점·선 위치(버퍼 픽셀)다.
constexpr int32 SquareMinX = 100;
constexpr int32 SquareMinY = 60;
constexpr int32 SquareSide = 8;
constexpr int32 PixelX = 300;
constexpr int32 PixelY = 180;
constexpr int32 LineY = 200;
constexpr int32 LineMinX = 40;
constexpr int32 LineMaxX = 360;
// preExposure 2(장면 값은 미리 곱해 둔다 — 사슬이 1 ÷ preExposure를 곱해 같은 결과).
constexpr float PreExposure = 2.0f;
// 프레임 간격(초): 지수 구간 1/60, 선형 구간 0.5.
constexpr float ShortFrame = 1.0f / 60.0f;
constexpr float LongFrame = 0.5f;
// threshold 프레임의 값(노출 뒤 휘도)이다.
constexpr float TestBloomThreshold = 1.0f;
// 노출 상대 허용(GPU float log2·exp2·고정소수 2^19), histogram bucket 절대 허용, 표시 8 bit 허용,
// bloom 상대 허용과 최대값 대비 절대 허용, bloom 합 상대 허용이다.
constexpr double ExposureTolerance = 2.0e-3;
constexpr double BucketTolerance = 1.0e-4;
constexpr int DisplayTolerance = 2;
constexpr double BloomRelativeTolerance = 1.0e-2;
constexpr double BloomPeakTolerance = 1.0e-3;
constexpr double BloomEnergyTolerance = 1.0e-2;

int32 ClampIndex(int32 value, int32 maximum) noexcept {
    return value < 0 ? 0 : (value > maximum ? maximum : value);
}

bool NearRelative(double actual, double expected, double tolerance) noexcept {
    return math::Abs(actual - expected) <= tolerance * math::Max(1.0, math::Abs(expected));
}

double Saturate(double value) noexcept {
    return math::Clamp(value, 0.0, 1.0);
}

double SceneValue(const SceneDesc& scene, int32 x, int32 y, double scale) noexcept {
    const int32 localX = x - scene.viewMinX;
    const int32 localY = y - scene.viewMinY;
    if (scene.pattern == ScenePattern::Bands) {
        if (localX < 0 || localY < 0 || localX >= scene.viewWidth - 1 ||
            localY >= scene.viewHeight - 1) {
            return OutsideValue;
        }

        return (localX < DarkColumns ? DarkValue : BrightValue) * scale;
    }

    if (localX < 0 || localY < 0 || localX >= scene.viewWidth || localY >= scene.viewHeight) {
        return OutsideValue;
    }

    if (x >= SquareMinX && x < SquareMinX + SquareSide && y >= SquareMinY &&
        y < SquareMinY + SquareSide) {
        return SpotsSquare * scale;
    }

    if (x == PixelX && y == PixelY) {
        return SpotsPixel * scale;
    }

    if (y == LineY && x >= LineMinX && x < LineMaxX) {
        return SpotsLine * scale;
    }

    return SpotsBackground * scale;
}

double RoundHalf(double value) noexcept {
    return static_cast<double>(platform::PlatformMath::HalfToFloat(
        platform::PlatformMath::FloatToHalf(static_cast<float>(value))));
}

// 장면 texel(half로 올라간 값 × preExposure)이다.
double SceneTexel(const SceneDesc& scene, int32 x, int32 y, double scale) noexcept {
    return RoundHalf(SceneValue(scene, x, y, scale) * PreExposure);
}

// CPU histogram이다(GPU와 같은 quad 규칙 — 정규화 전 텍셀 수 단위, 넓이로 나눈다).
void ReferenceHistogram(const SceneDesc& scene, double scale,
                        const render::EyeAdaptationParameters& parameters,
                        double (&histogram)[render::PostHistogramBucketCount]) noexcept {
    for (double& bucket : histogram) {
        bucket = 0.0;
    }

    const int32 endX = scene.viewMinX + scene.viewWidth;
    const int32 endY = scene.viewMinY + scene.viewHeight;
    for (int32 y = scene.viewMinY; y < endY - 1; y += 2) {
        for (int32 x = scene.viewMinX; x < endX - 1; x += 2) {
            for (int32 dy = 0; dy < 2; ++dy) {
                for (int32 dx = 0; dx < 2; ++dx) {
                    const double luminance =
                        math::Max(SceneTexel(scene, x + dx, y + dy, scale) / PreExposure,
                                  parameters.luminanceMin);
                    render::AccumulateHistogram(luminance, 1.0, parameters,
                                                Span<double>(histogram));
                }
            }
        }
    }

    const double area =
        static_cast<double>(scene.viewWidth) * static_cast<double>(scene.viewHeight);
    for (double& bucket : histogram) {
        bucket /= area;
    }
}

// CPU 영상(RGB double)이다. bloom 단 텍스처와 장면 texel의 CPU 기준이다.
struct Image {
    explicit Image(Allocator& allocator) noexcept : values(allocator) {
    }

    bool Reset(int32 newWidth, int32 newHeight) noexcept {
        width = newWidth;
        height = newHeight;
        if (!values.TryResize(static_cast<usize>(newWidth) * static_cast<usize>(newHeight) * 3)) {
            return false;
        }

        for (double& value : values) {
            value = 0.0;
        }

        return true;
    }

    bool CopyFrom(const Image& other) noexcept {
        if (!Reset(other.width, other.height)) {
            return false;
        }

        for (usize index = 0; index < other.values.Size(); ++index) {
            values[index] = other.values[index];
        }

        return true;
    }

    double At(int32 x, int32 y, uint32 channel) const noexcept {
        return values[(static_cast<usize>(y) * static_cast<usize>(width) + x) * 3 + channel];
    }

    double& At(int32 x, int32 y, uint32 channel) noexcept {
        return values[(static_cast<usize>(y) * static_cast<usize>(width) + x) * 3 + channel];
    }

    int32 width = 0;
    int32 height = 0;
    Array<double> values;
};

// PostCommon.rsh PostLoadBilinear와 같은 식이다.
double LoadBilinear(const Image& image, double u, double v, uint32 channel) noexcept {
    const double px = u * image.width - 0.5;
    const double py = v * image.height - 0.5;
    const double bx = math::Floor(px);
    const double by = math::Floor(py);
    const double fx = px - bx;
    const double fy = py - by;
    const int32 x0 = ClampIndex(static_cast<int32>(bx), image.width - 1);
    const int32 x1 = ClampIndex(static_cast<int32>(bx) + 1, image.width - 1);
    const int32 y0 = ClampIndex(static_cast<int32>(by), image.height - 1);
    const int32 y1 = ClampIndex(static_cast<int32>(by) + 1, image.height - 1);
    const double top = math::Lerp(image.At(x0, y0, channel), image.At(x1, y0, channel), fx);
    const double bottom = math::Lerp(image.At(x0, y1, channel), image.At(x1, y1, channel), fx);
    return math::Lerp(top, bottom, fy);
}

// PostSampleRect다(사각형 안쪽 bilinear 경계로 자름).
double SampleRect(const Image& image, int32 minX, int32 minY, int32 maxX, int32 maxY, double u,
                  double v, uint32 channel) noexcept {
    const double cu = math::Clamp(u, (minX + 0.5) / image.width, (maxX - 0.5) / image.width);
    const double cv = math::Clamp(v, (minY + 0.5) / image.height, (maxY - 0.5) / image.height);
    return LoadBilinear(image, cu, cv, channel);
}

double SampleClamped(const Image& image, double u, double v, uint32 channel) noexcept {
    return SampleRect(image, 0, 0, image.width, image.height, u, v, channel);
}

// PostSampleBorder다(경계 밖으로 갈수록 0).
double SampleBorder(const Image& image, double u, double v, uint32 channel) noexcept {
    const double cu = math::Clamp(u, 0.5 / image.width, (image.width - 0.5) / image.width);
    const double cv = math::Clamp(v, 0.5 / image.height, (image.height - 0.5) / image.height);
    const double wx = Saturate(1.0 - math::Abs(cu - u) * image.width);
    const double wy = Saturate(1.0 - math::Abs(cv - v) * image.height);
    return LoadBilinear(image, cu, cv, channel) * wx * wy;
}

void QuantizeHalf(Image& image) noexcept {
    for (double& value : image.values) {
        value = RoundHalf(value);
    }
}

// 축소 단 하나(1단은 장면 view 사각형 표본 하나 + threshold, 2단부터 고품질 넷)다.
void DownsampleStage(const Image& input, int32 minX, int32 minY, int32 rectWidth, int32 rectHeight,
                     bool first, const render::BloomPlan& plan, double exposure,
                     Image& target) noexcept {
    for (int32 y = 0; y < target.height; ++y) {
        for (int32 x = 0; x < target.width; ++x) {
            const double u = (minX + (x + 0.5) / target.width * rectWidth) / input.width;
            const double v = (minY + (y + 0.5) / target.height * rectHeight) / input.height;
            double color[3];
            for (uint32 channel = 0; channel < 3; ++channel) {
                if (first) {
                    color[channel] = SampleRect(input, minX, minY, minX + rectWidth,
                                                minY + rectHeight, u, v, channel);
                } else {
                    const double du = 1.0 / input.width;
                    const double dv = 1.0 / input.height;
                    const double sum = SampleClamped(input, u - du, v - dv, channel) +
                                       SampleClamped(input, u + du, v - dv, channel) +
                                       SampleClamped(input, u - du, v + dv, channel) +
                                       SampleClamped(input, u + du, v + dv, channel);
                    color[channel] = math::Max(sum * 0.25, 0.0);
                }
            }

            if (first && plan.threshold) {
                double luminance = 0.0;
                for (uint32 channel = 0; channel < 3; ++channel) {
                    luminance +=
                        color[channel] / PreExposure * render::PostBloomLuminanceWeights[channel];
                }

                const double amount = Saturate((luminance * exposure - plan.thresholdValue) *
                                               render::PostBloomThresholdSlope);
                for (double& channel : color) {
                    channel *= amount;
                }
            }

            for (uint32 channel = 0; channel < 3; ++channel) {
                target.At(x, y, channel) = color[channel];
            }
        }
    }

    QuantizeHalf(target);
}

// blur 한 축(가로는 offset ÷ 단 폭, 세로는 ÷ 단 높이)이다. 세로는 tint를 곱하고 앞 단을 더한다.
void BlurAxis(const Image& filter, const render::BloomKernel& kernel, bool horizontal,
              IntVec2 stageSize, const float* tint, const Image* additive, Image& target) noexcept {
    for (int32 y = 0; y < target.height; ++y) {
        for (int32 x = 0; x < target.width; ++x) {
            const double u = (x + 0.5) / target.width;
            const double v = (y + 0.5) / target.height;
            for (uint32 channel = 0; channel < 3; ++channel) {
                double sum = 0.0;
                for (uint32 sample = 0; sample < kernel.count; ++sample) {
                    const double su = horizontal ? u + kernel.offsets[sample] / stageSize.x : u;
                    const double sv = horizontal ? v : v + kernel.offsets[sample] / stageSize.y;
                    sum += SampleBorder(filter, su, sv, channel) * kernel.weights[sample];
                }

                if (tint != nullptr) {
                    sum *= tint[channel];
                }

                if (additive != nullptr) {
                    sum += SampleClamped(*additive, u, v, channel);
                }

                target.At(x, y, channel) = sum;
            }
        }
    }

    QuantizeHalf(target);
}

// CPU bloom(29.7절)이다. 결과는 1단 크기 영상이고 bloom이 없으면 거짓이다.
bool ReferenceBloom(const SceneDesc& scene, double scale, const render::PostSettings& settings,
                    double exposure, Allocator& allocator, Image& out) noexcept {
    render::BloomPlan plan;
    if (!render::PlanBloom(IntVec2(scene.viewMinX, scene.viewMinY),
                           IntVec2(scene.viewWidth, scene.viewHeight), settings, plan)) {
        return false;
    }

    Image sceneImage(allocator);
    if (!sceneImage.Reset(static_cast<int32>(scene.width), static_cast<int32>(scene.height))) {
        return false;
    }

    for (int32 y = 0; y < sceneImage.height; ++y) {
        for (int32 x = 0; x < sceneImage.width; ++x) {
            const double texel = SceneTexel(scene, x, y, scale);
            for (uint32 channel = 0; channel < 3; ++channel) {
                sceneImage.At(x, y, channel) = texel;
            }
        }
    }

    Image chain[render::PostBloomStageCount] = {Image(allocator), Image(allocator),
                                                Image(allocator), Image(allocator),
                                                Image(allocator), Image(allocator)};
    for (uint32 stage = 0; stage < render::PostBloomStageCount; ++stage) {
        const IntVec2 size = plan.stages[stage].size;
        if (!chain[stage].Reset(size.x, size.y)) {
            return false;
        }

        if (stage == 0) {
            DownsampleStage(sceneImage, scene.viewMinX, scene.viewMinY, scene.viewWidth,
                            scene.viewHeight, true, plan, exposure, chain[0]);
        } else {
            const Image& input = chain[stage - 1];
            DownsampleStage(input, 0, 0, input.width, input.height, false, plan, exposure,
                            chain[stage]);
        }
    }

    Image horizontal(allocator);
    Image vertical(allocator);
    Image previous(allocator);
    bool hasPrevious = false;
    for (uint32 step = 0; step < render::PostBloomStageCount; ++step) {
        const uint32 stage = render::PostBloomStageCount - 1 - step;
        const render::BloomStagePlan& stagePlan = plan.stages[stage];
        if (!stagePlan.blurred) {
            continue;
        }

        render::BloomKernel kernel;
        render::ComputeBloomKernel(stagePlan.radius, kernel);
        if (!horizontal.Reset(stagePlan.horizontalSize.x, stagePlan.horizontalSize.y) ||
            !vertical.Reset(stagePlan.size.x, stagePlan.size.y)) {
            return false;
        }

        BlurAxis(chain[stage], kernel, true, stagePlan.size, nullptr, nullptr, horizontal);
        BlurAxis(horizontal, kernel, false, stagePlan.size, stagePlan.tint,
                 hasPrevious ? &previous : nullptr, vertical);
        if (!previous.CopyFrom(vertical)) {
            return false;
        }

        hasPrevious = true;
    }

    return hasPrevious && out.CopyFrom(previous);
}

// CPU LUT(32³ — half로 자른 선형 표시 색)와 tone map 픽셀이다(PostTonemap.rsf와 같은 식).
struct ReferenceLut {
    explicit ReferenceLut(Allocator& allocator) noexcept : values(allocator) {
    }

    Array<double> values;
};

double LogToLin(double value) noexcept {
    return platform::PlatformMath::Pow(2.0, (value - 444.0 / 1023.0) * 14.0) * 0.18;
}

double LinToLog(double value) noexcept {
    const double encoded = platform::PlatformMath::Log2(value) / 14.0 -
                           platform::PlatformMath::Log2(0.18) / 14.0 + 444.0 / 1023.0;
    return math::Clamp(encoded, 0.0, 1.0);
}

bool BuildReferenceLut(ReferenceLut& lut) noexcept {
    const uint32 size = render::CombineLutSize;
    if (!lut.values.TryResize(static_cast<usize>(size) * size * size * 3)) {
        return false;
    }

    const render::TonemapConstants film;
    const double zero = LogToLin(0.0);
    for (uint32 z = 0; z < size; ++z) {
        for (uint32 y = 0; y < size; ++y) {
            for (uint32 x = 0; x < size; ++x) {
                const double step = 1.0 / static_cast<double>(size - 1);
                const double linear[3] = {math::Max(LogToLin(x * step) - zero, 0.0),
                                          math::Max(LogToLin(y * step) - zero, 0.0),
                                          math::Max(LogToLin(z * step) - zero, 0.0)};
                double display[3];
                FilmicDisplayLinear(linear, film, display);
                const usize base = ((static_cast<usize>(z) * size + y) * size + x) * 3;
                for (uint32 channel = 0; channel < 3; ++channel) {
                    lut.values[base + channel] = RoundHalf(display[channel]);
                }
            }
        }
    }

    return true;
}

double LutValue(const ReferenceLut& lut, int32 x, int32 y, int32 z, uint32 channel) noexcept {
    const int32 size = static_cast<int32>(render::CombineLutSize);
    const usize base = ((static_cast<usize>(z) * size + y) * size + x) * 3;
    return lut.values[base + channel];
}

void SampleLut(const ReferenceLut& lut, const double (&uvw)[3], double (&out)[3]) noexcept {
    const int32 size = static_cast<int32>(render::CombineLutSize);
    int32 p0[3];
    int32 p1[3];
    double fraction[3];
    for (uint32 axis = 0; axis < 3; ++axis) {
        const double position = uvw[axis] * size - 0.5;
        const double base = math::Floor(position);
        fraction[axis] = position - base;
        p0[axis] = ClampIndex(static_cast<int32>(base), size - 1);
        p1[axis] = ClampIndex(static_cast<int32>(base) + 1, size - 1);
    }

    for (uint32 channel = 0; channel < 3; ++channel) {
        double corner[2][2][2];
        for (uint32 k = 0; k < 2; ++k) {
            for (uint32 j = 0; j < 2; ++j) {
                for (uint32 i = 0; i < 2; ++i) {
                    corner[k][j][i] = LutValue(lut, i == 0 ? p0[0] : p1[0], j == 0 ? p0[1] : p1[1],
                                               k == 0 ? p0[2] : p1[2], channel);
                }
            }
        }

        double planes[2];
        for (uint32 k = 0; k < 2; ++k) {
            const double row0 = math::Lerp(corner[k][0][0], corner[k][0][1], fraction[0]);
            const double row1 = math::Lerp(corner[k][1][0], corner[k][1][1], fraction[0]);
            planes[k] = math::Lerp(row0, row1, fraction[1]);
        }

        out[channel] = math::Lerp(planes[0], planes[1], fraction[2]);
    }
}

// 출력 픽셀 하나의 기대 8 bit 값이다(view 사각형 밖은 clear 검정). bloom은 null이면 없다.
void ExpectedDisplay(const ReferenceLut& lut, const SceneDesc& scene, int32 x, int32 y,
                     double scale, double exposure, const render::PostSettings& settings,
                     const Image* bloom, int (&out)[3]) noexcept {
    const int32 localX = x - scene.viewMinX;
    const int32 localY = y - scene.viewMinY;
    if (localX < 0 || localY < 0 || localX >= scene.viewWidth || localY >= scene.viewHeight) {
        out[0] = out[1] = out[2] = 0;
        return;
    }

    const double aspect = static_cast<double>(scene.viewHeight) / scene.viewWidth;
    const double vignetteScale =
        platform::PlatformMath::Sqrt(2.0) / platform::PlatformMath::Sqrt(1.0 + aspect * aspect);
    const double u = (localX + 0.5) / scene.viewWidth;
    const double v = (localY + 0.5) / scene.viewHeight;
    const double vx = (u * 2.0 - 1.0) * vignetteScale * settings.vignetteIntensity;
    const double vy = (v * 2.0 - 1.0) * aspect * vignetteScale * settings.vignetteIntensity;
    const double cosine = 1.0 / (vx * vx + vy * vy + 1.0);
    const double vignette = settings.vignetteIntensity > 0.0f ? cosine * cosine : 1.0;
    const double size = static_cast<double>(render::CombineLutSize);
    double uvw[3];
    for (uint32 channel = 0; channel < 3; ++channel) {
        const double bloomValue = bloom != nullptr ? SampleClamped(*bloom, u, v, channel) : 0.0;
        const double linear =
            (SceneTexel(scene, x, y, scale) + bloomValue) / PreExposure * exposure * vignette;
        uvw[channel] = LinToLog(linear + LogToLin(0.0)) * ((size - 1.0) / size) + 0.5 / size;
    }

    double display[3];
    SampleLut(lut, uvw, display);
    for (uint32 channel = 0; channel < 3; ++channel) {
        out[channel] = EncodeSrgb8(display[channel]);
    }
}

struct FrameResult {
    explicit FrameResult(Allocator& allocator) noexcept : display(allocator), bloom(allocator) {
    }

    bool ok = false;
    float exposure[4] = {};
    double histogram[render::PostHistogramBucketCount] = {};
    Array<uint8> display;
    // GPU bloom(1단 크기 RGB, 없으면 크기 0)이다.
    Image bloom;
};

struct Rig {
    Rig(graphics::Device& device, Allocator& allocator) noexcept
        : device(device), allocator(allocator), handles(allocator), pool(allocator, device),
          arena(allocator), cache(allocator, device), removals(allocator) {
    }

    graphics::Device& device;
    Allocator& allocator;
    render::RenderHandleTable handles;
    render::GraphResourcePool pool;
    FrameArena arena;
    render::PipelineCache cache;
    render::PostChainShaders post;
    Array<render::RenderHandle> removals;
    render::RenderHandle previousExposure;
    uint64 frame = 0;

    void Retire(render::RenderHandle handle) noexcept {
        if (handle.IsNull()) {
            return;
        }

        auto begun = handles.BeginRetire(handle);
        if (begun) {
            render::ReleaseRetiredResource(device, handle, begun.Value());
            (void)removals.TryPushBack(handle);
        }
    }
};

// 합성 SceneColor(값 × scale × preExposure, half)를 만든다.
render::RenderHandle CreateScene(Rig& rig, const SceneDesc& scene, double scale) noexcept {
    Array<uint16> texels(rig.allocator);
    if (!texels.TryResize(static_cast<usize>(scene.width) * scene.height * 4)) {
        return render::RenderHandle{};
    }

    for (uint32 y = 0; y < scene.height; ++y) {
        for (uint32 x = 0; x < scene.width; ++x) {
            const float value = static_cast<float>(
                SceneValue(scene, static_cast<int32>(x), static_cast<int32>(y), scale) *
                PreExposure);
            const uint16 half = platform::PlatformMath::FloatToHalf(value);
            const usize base = (static_cast<usize>(y) * scene.width + x) * 4;
            texels[base] = texels[base + 1] = texels[base + 2] = half;
            texels[base + 3] = platform::PlatformMath::FloatToHalf(1.0f);
        }
    }

    graphics::TextureDesc desc;
    desc.width = scene.width;
    desc.height = scene.height;
    desc.format = graphics::PixelFormat::RGBA16Float;
    desc.usage = graphics::TextureUsage::Sampled;
    auto handle = rig.handles.Reserve(render::RenderResourceKind::Texture);
    auto created = rig.device.CreateTexture(
        desc, Span<const uint8>(reinterpret_cast<const uint8*>(texels.Data()),
                                texels.Size() * sizeof(uint16)));
    if (!handle || !created || !rig.handles.BindTexture(handle.Value(), created.Value())) {
        if (created) {
            rig.device.Retire(created.Value());
        }

        return render::RenderHandle{};
    }

    return handle.Value();
}

bool ReadBloom(Rig& rig, render::RenderHandle handle, IntVec2 size, Image& out) noexcept {
    Array<uint16> halves(rig.allocator);
    auto texture = rig.handles.Texture(handle);
    const usize texels = static_cast<usize>(size.x) * static_cast<usize>(size.y);
    if (!texture || !halves.TryResize(texels * 4) || !out.Reset(size.x, size.y) ||
        !rig.device
             .ReadTexture(texture.Value(), 0, 0,
                          Span<uint8>(reinterpret_cast<uint8*>(halves.Data()),
                                      halves.Size() * sizeof(uint16)))
             .IsOk()) {
        return false;
    }

    for (usize index = 0; index < texels; ++index) {
        for (uint32 channel = 0; channel < 3; ++channel) {
            out.values[index * 3 + channel] = static_cast<double>(
                platform::PlatformMath::HalfToFloat(halves[index * 4 + channel]));
        }
    }

    return true;
}

// 사슬 한 프레임: 노출·histogram·bloom·표시 색을 readback한다. 새 노출은 다음 프레임 이력이다.
void RunFrame(Rig& rig, const SceneDesc& scene, double scale, const render::PostSettings& settings,
              float deltaTime, bool cut, FrameResult& result) noexcept {
    result.ok = false;
    const render::RenderHandle sceneHandle = CreateScene(rig, scene, scale);
    if (sceneHandle.IsNull()) {
        Check(false, "the synthetic scene color is created");
        return;
    }

    render::RenderHandle exposureHandle;
    render::RenderHandle histogramHandle;
    render::RenderHandle bloomHandle;
    render::RenderHandle displayHandle;
    uint32 rows = 0;
    IntVec2 bloomSize;
    {
        auto cleared = rig.arena.Reset();
        (void)cleared;
        render::RenderGraphDesc graphDesc;
        graphDesc.device = &rig.device;
        graphDesc.handles = &rig.handles;
        graphDesc.pool = &rig.pool;
        graphDesc.arena = &rig.arena;
        graphDesc.frame = ++rig.frame;
        render::RenderGraph graph(graphDesc);
        auto sceneColor = graph.ImportTexture(sceneHandle, "PostTestScene");
        graphics::TextureDesc outputDesc;
        outputDesc.width = scene.width;
        outputDesc.height = scene.height;
        outputDesc.format = render::RendererDisplayFormat;
        outputDesc.usage = graphics::TextureUsage::RenderTarget;
        auto output = graph.CreateTexture(outputDesc, "PostTestDisplay");
        render::PostChainInputs inputs;
        inputs.sceneColor = sceneColor ? sceneColor.Value() : render::GraphTexture{};
        inputs.sceneColorExtent =
            IntVec2(static_cast<int32>(scene.width), static_cast<int32>(scene.height));
        inputs.viewRectMin = IntVec2(scene.viewMinX, scene.viewMinY);
        inputs.renderSize = IntVec2(scene.viewWidth, scene.viewHeight);
        inputs.outputRectMin = inputs.viewRectMin;
        inputs.settings = &settings;
        inputs.preExposure = PreExposure;
        inputs.deltaTime = deltaTime;
        inputs.forceTarget = cut;
        inputs.outputTexture = output ? output.Value() : render::GraphTexture{};
        inputs.clear = graphics::ClearColor{0.0f, 0.0f, 0.0f, 1.0f};
        if (!rig.previousExposure.IsNull()) {
            auto previous = graph.ImportTexture(rig.previousExposure, "PostTestPrevious");
            inputs.previousExposure = previous ? previous.Value() : render::GraphTexture{};
        }

        auto chain = render::AddPostChainPasses(graph, rig.cache, rig.post, inputs);
        Check(chain.IsOk(), "the post chain passes are added");
        if (!chain) {
            rig.Retire(sceneHandle);
            return;
        }

        rows = chain.Value().histogramRows;
        bloomSize = chain.Value().bloomSize;
        auto exposure =
            graph.ExportTexture(chain.Value().exposure, graphics::ResourceAccess::SrvCompute);
        auto histogram =
            graph.ExportTexture(chain.Value().histogram, graphics::ResourceAccess::SrvCompute);
        auto shown = graph.ExportTexture(inputs.outputTexture);
        bool exported = exposure && histogram && shown;
        if (!chain.Value().bloom.IsNull()) {
            auto bloom =
                graph.ExportTexture(chain.Value().bloom, graphics::ResourceAccess::SrvCompute);
            exported = exported && bloom;
            bloomHandle = bloom ? bloom.Value() : render::RenderHandle{};
        }

        auto executed =
            exported ? graph.Execute() : Result<void>::Failure(ErrorCode::InvalidArgument);
        Check(executed.IsOk(), "the post chain graph executes");
        if (!executed) {
            printf("    graph error: %.*s\n", static_cast<int>(graph.LastError().ByteCount()),
                   graph.LastError().Data());
        }

        exposureHandle = exposure ? exposure.Value() : render::RenderHandle{};
        histogramHandle = histogram ? histogram.Value() : render::RenderHandle{};
        displayHandle = shown ? shown.Value() : render::RenderHandle{};
        result.ok = executed.IsOk();
    }

    Check(rig.device.WaitIdle().IsOk(), "the device finishes the post chain frame");
    if (result.ok) {
        auto exposureTexture = rig.handles.Texture(exposureHandle);
        result.ok = exposureTexture &&
                    rig.device
                        .ReadTexture(exposureTexture.Value(), 0, 0,
                                     Span<uint8>(reinterpret_cast<uint8*>(result.exposure),
                                                 sizeof(result.exposure)))
                        .IsOk();
        Check(result.ok, "the exposure texture reads back");
    }

    for (double& bucket : result.histogram) {
        bucket = 0.0;
    }

    if (result.ok && rows != 0) {
        Array<float> rowsData(rig.allocator);
        auto histogramTexture = rig.handles.Texture(histogramHandle);
        const bool read =
            histogramTexture &&
            rowsData.TryResize(static_cast<usize>(rows) * render::PostHistogramBucketCount) &&
            rig.device
                .ReadTexture(histogramTexture.Value(), 0, 0,
                             Span<uint8>(reinterpret_cast<uint8*>(rowsData.Data()),
                                         rowsData.Size() * sizeof(float)))
                .IsOk();
        Check(read, "the histogram rows read back");
        for (uint32 row = 0; read && row < rows; ++row) {
            for (uint32 bucket = 0; bucket < render::PostHistogramBucketCount; ++bucket) {
                result.histogram[bucket] +=
                    rowsData[static_cast<usize>(row) * render::PostHistogramBucketCount + bucket];
            }
        }
    }

    (void)result.bloom.Reset(0, 0);
    if (result.ok && !bloomHandle.IsNull()) {
        result.ok = ReadBloom(rig, bloomHandle, bloomSize, result.bloom);
        Check(result.ok, "the bloom texture reads back");
    }

    if (result.ok) {
        auto displayTexture = rig.handles.Texture(displayHandle);
        result.ok = displayTexture &&
                    result.display.TryResize(static_cast<usize>(scene.width) * scene.height * 4) &&
                    rig.device
                        .ReadTexture(displayTexture.Value(), 0, 0,
                                     Span<uint8>(result.display.Data(), result.display.Size()))
                        .IsOk();
        Check(result.ok, "the display color reads back");
    }

    rig.Retire(sceneHandle);
    rig.Retire(histogramHandle);
    rig.Retire(bloomHandle);
    rig.Retire(displayHandle);
    rig.Retire(rig.previousExposure);
    rig.previousExposure = exposureHandle;
}

void CheckExposure(const FrameResult& frame, const render::EyeAdaptationResult& expected,
                   const char* what) noexcept {
    const bool ok = NearRelative(frame.exposure[0], expected.exposureScale, ExposureTolerance) &&
                    NearRelative(frame.exposure[1], expected.targetScale, ExposureTolerance) &&
                    NearRelative(frame.exposure[2], expected.averageLuminance, ExposureTolerance) &&
                    NearRelative(frame.exposure[3], expected.compensation, ExposureTolerance);
    if (!ok) {
        printf("    %s: GPU (%.6g, %.6g, %.6g, %.6g) CPU (%.6g, %.6g, %.6g, %.6g)\n", what,
               frame.exposure[0], frame.exposure[1], frame.exposure[2], frame.exposure[3],
               expected.exposureScale, expected.targetScale, expected.averageLuminance,
               expected.compensation);
    }

    Check(ok, what);
}

// histogram 합과 CPU 참조의 bucket 대조, 그 평균의 노출 한 걸음을 돌려준다.
render::EyeAdaptationResult ExpectedStep(const FrameResult& frame, const SceneDesc& scene,
                                         double scale,
                                         const render::EyeAdaptationParameters& parameters,
                                         double previousScale, float deltaTime,
                                         bool force) noexcept {
    double reference[render::PostHistogramBucketCount];
    ReferenceHistogram(scene, scale, parameters, reference);
    uint32 bad = 0;
    for (uint32 bucket = 0; bucket < render::PostHistogramBucketCount; ++bucket) {
        if (math::Abs(frame.histogram[bucket] - reference[bucket]) > BucketTolerance) {
            if (bad == 0) {
                printf("    bucket %u: GPU %.6g CPU %.6g\n", bucket, frame.histogram[bucket],
                       reference[bucket]);
            }

            ++bad;
        }
    }

    Check(bad == 0, "the histogram buckets equal the CPU reference");
    const double average =
        render::HistogramAverageLuminance(Span<const double>(reference), parameters);
    return render::EyeAdaptationStep(average, previousScale, deltaTime, force, parameters);
}

// GPU bloom = CPU bloom(픽셀마다 상대·최대값 대비 허용, 합은 에너지 허용)을 보고 CPU bloom을 낸다.
void CheckBloom(const FrameResult& frame, const SceneDesc& scene, double scale,
                const render::PostSettings& settings, Allocator& allocator, Image& expected,
                const char* what) noexcept {
    const bool built =
        ReferenceBloom(scene, scale, settings, frame.exposure[0], allocator, expected);
    Check(built, "the CPU bloom reference is built");
    if (!built) {
        return;
    }

    if (frame.bloom.width != expected.width || frame.bloom.height != expected.height) {
        printf("    %s: GPU bloom %dx%d CPU %dx%d\n", what, frame.bloom.width, frame.bloom.height,
               expected.width, expected.height);
        Check(false, what);
        return;
    }

    double peak = 0.0;
    double expectedSum = 0.0;
    double actualSum = 0.0;
    for (usize index = 0; index < expected.values.Size(); ++index) {
        peak = math::Max(peak, expected.values[index]);
        expectedSum += expected.values[index];
        actualSum += frame.bloom.values[index];
    }

    uint32 bad = 0;
    for (int32 y = 0; y < expected.height; ++y) {
        for (int32 x = 0; x < expected.width; ++x) {
            for (uint32 channel = 0; channel < 3; ++channel) {
                const double want = expected.At(x, y, channel);
                const double got = frame.bloom.At(x, y, channel);
                const double allowed =
                    BloomRelativeTolerance * math::Abs(want) + BloomPeakTolerance * peak;
                if (math::Abs(got - want) > allowed) {
                    if (bad == 0) {
                        printf("    %s texel (%d, %d) channel %u: GPU %.6g CPU %.6g\n", what, x, y,
                               channel, got, want);
                    }

                    ++bad;
                }
            }
        }
    }

    Check(bad == 0, what);
    const bool energy = NearRelative(actualSum, expectedSum, BloomEnergyTolerance);
    if (!energy) {
        printf("    %s: bloom sum GPU %.6g CPU %.6g\n", what, actualSum, expectedSum);
    }

    Check(energy, "the bloom energy (sum) equals the CPU reference");
    Check(peak > 0.0, "the bloom reference is not empty");
}

void CheckDisplay(const ReferenceLut& lut, const FrameResult& frame, const SceneDesc& scene,
                  double scale, const render::PostSettings& settings, const Image* bloom,
                  const char* what) noexcept {
    uint32 bad = 0;
    for (int32 y = 0; y < static_cast<int32>(scene.height); ++y) {
        for (int32 x = 0; x < static_cast<int32>(scene.width); ++x) {
            int expected[3];
            ExpectedDisplay(lut, scene, x, y, scale, frame.exposure[0], settings, bloom, expected);
            const usize base = (static_cast<usize>(y) * scene.width + x) * 4;
            for (uint32 channel = 0; channel < 3; ++channel) {
                const int actual = frame.display[base + channel];
                if (actual - expected[channel] > DisplayTolerance ||
                    expected[channel] - actual > DisplayTolerance) {
                    if (bad == 0) {
                        printf("    %s pixel (%d, %d) channel %u: GPU %d CPU %d\n", what, x, y,
                               channel, actual, expected[channel]);
                    }

                    ++bad;
                }
            }
        }
    }

    Check(bad == 0, what);
}

} // namespace

uint32 RunPostChainChecks(const char* name, graphics::Device& device,
                          Allocator& allocator) noexcept {
    failures = 0;
    backendName = name;
    render::ShaderSet* set = shaders::ActiveSet();
    if (set == nullptr) {
        Check(false, "the active engine shader set is ready");
        return failures;
    }

    const uint64 validationBefore = device.ValidationErrorCount();
    ReferenceLut lut(allocator);
    Check(BuildReferenceLut(lut), "the CPU LUT is built");
    {
        Rig rig(device, allocator);
        Check(render::OpenPostChain(*set, rig.cache, rig.post).IsOk(),
              "the post chain opens with the engine shader set");
        const render::PostSettings settings;
        const render::EyeAdaptationParameters parameters =
            render::ComputeEyeAdaptationParameters(settings);
        FrameResult current(allocator);
        FrameResult previous(allocator);
        Image bloom(allocator);
        // 프레임 1: 이력 없음 → 바로 목표, bloom·표시 색 대조.
        RunFrame(rig, BandsScene, 1.0, settings, ShortFrame, false, current);
        if (current.ok) {
            CheckExposure(current,
                          ExpectedStep(current, BandsScene, 1.0, parameters, 0.0, ShortFrame, true),
                          "the first frame exposure is the target (no history)");
            CheckBloom(current, BandsScene, 1.0, settings, allocator, bloom,
                       "the bloom of the bands scene equals the CPU reference");
            CheckDisplay(lut, current, BandsScene, 1.0, settings, &bloom,
                         "the display color equals the CPU tone map (exposure, bloom, "
                         "vignette, LUT)");
        }

        // 프레임 2: 1 f-stop 밝게, 1/60초 → 지수 구간.
        const float firstExposure = current.exposure[0];
        const bool firstOk = current.ok;
        RunFrame(rig, BandsScene, 2.0, settings, ShortFrame, false, previous);
        if (firstOk && previous.ok) {
            CheckExposure(previous,
                          ExpectedStep(previous, BandsScene, 2.0, parameters, firstExposure,
                                       ShortFrame, false),
                          "the exposure adapts exponentially within 1.5 stops");
            Check(previous.exposure[0] < firstExposure &&
                      previous.exposure[0] > previous.exposure[1],
                  "the brighter scene lowers the exposure without reaching the target");
        }

        // 프레임 3: 4 f-stop 더 밝게, 0.5초 → 선형 구간(내림 1 f-stop/초).
        RunFrame(rig, BandsScene, 32.0, settings, LongFrame, false, current);
        if (previous.ok && current.ok) {
            CheckExposure(current,
                          ExpectedStep(current, BandsScene, 32.0, parameters, previous.exposure[0],
                                       LongFrame, false),
                          "the exposure adapts linearly beyond 1.5 stops");
        }

        // 프레임 4: cut → 바로 목표, bloom·표시 색 대조.
        const float thirdExposure = current.exposure[0];
        const bool thirdOk = current.ok;
        RunFrame(rig, BandsScene, 32.0, settings, ShortFrame, true, current);
        if (thirdOk && current.ok) {
            CheckExposure(current,
                          ExpectedStep(current, BandsScene, 32.0, parameters, thirdExposure,
                                       ShortFrame, true),
                          "a camera cut snaps the exposure to the target");
            CheckBloom(current, BandsScene, 32.0, settings, allocator, bloom,
                       "the bloom after a cut equals the CPU reference");
            CheckDisplay(lut, current, BandsScene, 32.0, settings, &bloom,
                         "the display color after a cut equals the CPU");
        }

        // 프레임 5: 수동 노출(물리 카메라)·bloom 세기 0 → 고정 배율, histogram·bloom 없음.
        render::PostSettings manual;
        manual.exposureMethod = render::AutoExposureMethod::Manual;
        manual.bloomIntensity = 0.0f;
        const render::EyeAdaptationParameters manualParameters =
            render::ComputeEyeAdaptationParameters(manual);
        RunFrame(rig, BandsScene, 1.0, manual, ShortFrame, false, current);
        if (current.ok) {
            render::EyeAdaptationResult expected;
            expected.exposureScale = render::FixedExposureScale(manualParameters);
            expected.targetScale = expected.exposureScale;
            expected.averageLuminance = manualParameters.minAverageLuminance;
            expected.compensation = manualParameters.compensation;
            CheckExposure(current, expected, "manual exposure is the fixed physical camera scale");
            Check(current.bloom.width == 0, "a zero bloom intensity adds no bloom passes");
            CheckDisplay(lut, current, BandsScene, 1.0, manual, nullptr,
                         "the display color without bloom equals the CPU tone map");
        }

        // 프레임 6: 점광 장면(view offset, fast 단) cut → bloom·표시 색 대조.
        RunFrame(rig, SpotsScene, 1.0, settings, ShortFrame, true, current);
        if (current.ok) {
            CheckExposure(current,
                          ExpectedStep(current, SpotsScene, 1.0, parameters, 0.0, ShortFrame, true),
                          "the spots scene exposure is the target after a cut");
            CheckBloom(current, SpotsScene, 1.0, settings, allocator, bloom,
                       "the bloom of the spots scene (fast stages) equals the CPU reference");
            CheckDisplay(lut, current, SpotsScene, 1.0, settings, &bloom,
                         "the spots scene display color equals the CPU tone map");
        }

        // 프레임 7: threshold — 노출 뒤 휘도 1 아래는 bloom에 들지 않는다.
        render::PostSettings threshold;
        threshold.bloomThreshold = TestBloomThreshold;
        RunFrame(rig, SpotsScene, 1.0, threshold, ShortFrame, true, current);
        if (current.ok) {
            CheckBloom(current, SpotsScene, 1.0, threshold, allocator, bloom,
                       "the thresholded bloom equals the CPU reference");
        }

        rig.Retire(rig.previousExposure);
        Check(device.WaitIdle().IsOk(), "the device finishes the post chain cleanup");
        for (const render::RenderHandle handle : rig.removals) {
            Check(rig.handles.Remove(handle).IsOk(),
                  "retired handles are removed after GPU completion");
        }

        Check(rig.handles.Count() == 0, "the handle table is empty after the post chain checks");
    }

    Check(device.ValidationErrorCount() == validationBefore, "no validation errors");
    return failures;
}

} // namespace sandbox

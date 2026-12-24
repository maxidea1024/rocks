#include "PostChainSelfTest.h"

#include "CpuDisplayColor.h"
#include "SandboxShaders.h"
#include "SmaaReference.h"
#include "UpscaleReference.h"
#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/FrameArena.h>
#include <Platform/Memory.h>
#include <Platform/PlatformMath.h>
#include <RenderBase/PipelineCache.h>
#include <RenderBase/RenderHandle.h>
#include <RenderBase/RenderLane.h>
#include <RenderGraph/GraphResourcePool.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/ExposureIlluminance.h>
#include <Renderer/ExposureIlluminanceGpu.h>
#include <Renderer/MiniFont.h>
#include <Renderer/PostBloom.h>
#include <Renderer/PostChainGpu.h>
#include <Renderer/PostExposure.h>
#include <Renderer/PostExposureReadback.h>
#include <Renderer/PostLocalExposure.h>
#include <Renderer/PostSmaa.h>
#include <Renderer/PostVisualizeDepthOfField.h>
#include <Renderer/PostVisualizeHdr.h>
#include <Renderer/PostVisualizeLocalExposure.h>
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
// 가로 선 8, view 밖 1000(bloom 1단이 view 사각형 안만 읽는지 본다). 가장자리 장면(29.8절 RS6c
// 마무리 단): 바탕 0.03, 완만한 계단(3y < x)·대각선(4(x + y) > 3 폭 + 2 높이) 영역 0.8(배율로 노출
// 뒤 선형 값이 되게 한다 — 휘도 대비가 FXAA 임계값에서 멀다), view 밖 1000(sharpen 이웃이 view
// 안만 읽는지 본다). 창 장면(51.4.3절 PP1c1 지역 노출 — 320×200, view (3, 2)–300×180, half-res가
// grid 타일 3 × 2): 어두운 방 0.02에 밝은 창 사각형 20(오른쪽 부분은 20.5 — sharpen 가장자리 배율 ×
// LE를 가려내는 낮은 대비 계단, PP1c2 리뷰 S2), view 밖 1000. HDR 장면(51.4.5절 PP1e3 — 648 × 404,
// view (4, 2)–640 × 400): 가로 log 휘도 −4 + 10t²(t = view 열 ÷ 폭 — histogram이 고르지 않다), 휘도
// 계 자리(view 가운데)와 illuminance 계 자리(가운데 위 100)는 숫자가 자리 경계에서 먼 고른 값, view
// 밖 1000.
enum class ScenePattern : uint8 {
    Bands,
    Spots,
    Edges,
    Window,
    Hdr,
    // 채널마다 다른 색의 가장자리(53.8절 FU8)다.
    Colors
};

struct SceneDesc {
    uint32 width = 0;
    uint32 height = 0;
    int32 viewMinX = 0;
    int32 viewMinY = 0;
    int32 viewWidth = 0;
    int32 viewHeight = 0;
    ScenePattern pattern = ScenePattern::Bands;
    // 채널 배율(51.4.6절 PP1f2 — 휘도 가중 방식 프레임의 색 장면)이다. 1이 아닌 장면은 노출
    // 참조(histogram·Basic 알파)만 채널마다 읽는다.
    double tint[3] = {1.0, 1.0, 1.0};
};

constexpr SceneDesc BandsScene{64, 48, 1, 1, 61, 45, ScenePattern::Bands};
constexpr SceneDesc SpotsScene{400, 240, 4, 2, 390, 236, ScenePattern::Spots};
constexpr SceneDesc WindowScene{320, 200, 3, 2, 300, 180, ScenePattern::Window};
// 같은 view의 높은 텍스처다(Fusion 단 상한이 view가 아니라 텍스처 extent로 정해짐 — 51.4.4절).
constexpr SceneDesc WindowTallScene{320, 256, 3, 2, 300, 180, ScenePattern::Window};
// 4의 배수가 아닌 view다(Overview 칸 텍스처 ⌈÷ 4⌉ 76 × 46 ≠ 칸 그리기 ÷ 4 75 × 45 — 51.4.5절
// PP1e2).
constexpr SceneDesc WindowOddScene{320, 200, 3, 2, 301, 181, ScenePattern::Window};
// HDR 가시화 장면이다(51.4.5절 PP1e3 — 차트 폭 640 − 128 = 512라 bucket 경계가 정확).
constexpr SceneDesc HdrScene{648, 404, 4, 2, 640, 400, ScenePattern::Hdr};
// 휘도 가중 방식 프레임의 색 장면이다(채널 배율 1/4·1·2 — half로 정확, 균등·NTSC·Rec.709 휘도가
// 1.083·0.885·0.913배로 갈린다).
constexpr SceneDesc TintedBandsScene{64, 48, 1, 1, 61, 45, ScenePattern::Bands, {0.25, 1.0, 2.0}};
constexpr SceneDesc TintedSpotsScene{
    400, 240, 4, 2, 390, 236, ScenePattern::Spots, {0.25, 1.0, 2.0}};
// 지역 노출 grid·blurred 휘도 가중 프레임의 색 창 장면(51.4.6절 PP1f2 리뷰 S2-2 — 균등·Rec.709
// 휘도가 1.083·0.913배)과 HDR 가시화 휘도 가중 프레임의 색 장면(리뷰 S2-3 — 채널 배율이 2의
// 거듭제곱이라 half로 정확하고, Rec.709 계 값 0.632·EV100 1.813이 자리 경계에서 멀다)이다.
constexpr SceneDesc TintedWindowScene{
    320, 200, 3, 2, 300, 180, ScenePattern::Window, {0.25, 1.0, 2.0}};
constexpr SceneDesc TintedHdrScene{648, 404, 4, 2, 640, 400, ScenePattern::Hdr, {0.5, 1.0, 0.5}};
constexpr double HdrLogLow = -4.0;
constexpr double HdrLogRange = 10.0;
// 계 자리 고른 사각형의 반변(계 표본 ±11 + bilinear 이웃보다 넓다)과 값(half × preExposure 2로
// 0.7373047·0.421875 — 휘도 계 000.737, illuminance 계 × π 001.325)이다.
constexpr int32 HdrPatchHalf = 24;
constexpr double HdrMeterValue = 0.7371;
constexpr double HdrIlluminanceValue = 0.4219;
constexpr int32 HdrIlluminanceRise = 100;
constexpr double WindowRoom = 0.02;
constexpr double WindowBright = 20.0;
// 창 사각형(버퍼 픽셀 — 끝 제외)이다.
constexpr int32 WindowMinX = 60;
constexpr int32 WindowMinY = 40;
constexpr int32 WindowMaxX = 140;
constexpr int32 WindowMaxY = 110;
// 창 안 계단(이 열부터 끝까지 WindowStep — × preExposure 2도 half로 정확)이다. sharpen 프레임에서
// LE 없는 가장자리 배율은 1을 넘고(mask 0) LE를 곱한 배율은 1 아래다.
constexpr int32 WindowStepX = 100;
constexpr double WindowStep = 30.0;
constexpr int32 DarkColumns = 30;
constexpr double DarkValue = 0.5;
constexpr double BrightValue = 2.0;
constexpr double OutsideValue = 1000.0;
constexpr double SpotsBackground = 0.05;
constexpr double SpotsSquare = 50.0;
constexpr double SpotsPixel = 500.0;
constexpr double SpotsLine = 8.0;
constexpr double EdgesDark = 0.03;
constexpr double EdgesBright = 0.8;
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
// view 노출 선택 프레임(51.4.6절 PP1f1)의 값이다: 고정 노출 EV100, 확장 끔의 밝기 범위(cd/m²)와
// histogram 범위(log2 휘도).
constexpr float FixedExposureTestEv100 = 3.0f;
constexpr float NarrowRangeMinLuminance = 0.05f;
constexpr float NarrowRangeMaxLuminance = 4.0f;
constexpr float NarrowRangeHistogramLogMin = -8.0f;
constexpr float NarrowRangeHistogramLogMax = 4.0f;
// 커브 LUT 프레임(51.4.6절 PP1f2)의 표본 수·범위와 LUT 끔 프레임의 직전 평균 장면 휘도다.
constexpr int32 CurveLutTestSamples = 16;
constexpr double CurveLutTestMinX = -5.0;
constexpr double CurveLutTestMaxX = 15.0;
constexpr float CurveLutOffLastAverage = 0.5f;

// 처리 해상도·축소 품질(51.4.6절 PP1f3 — 렌더러 CVar render.post_processing.* 자리)이다. 기본값은
// 렌더러 기본(1/2, bilinear 하나, 넷 평균)이다.
struct Processing {
    render::PostProcessingResolution resolution = render::PostProcessingResolution::Half;
    render::BloomDownsampleMode quality = render::BloomDownsampleMode::Bilinear;
    render::BloomDownsampleMode chainQuality = render::BloomDownsampleMode::High;

    uint32 Exponent() const noexcept {
        return render::PostProcessingResolutionExponent(resolution);
    }
};
// 노출 상대 허용(GPU float log2·exp2·고정소수 2^19), histogram bucket 절대 허용, 표시 8 bit 허용,
// bloom 상대 허용과 최대값 대비 절대 허용, bloom 합 상대 허용이다.
constexpr double ExposureTolerance = 2.0e-3;
constexpr double BucketTolerance = 1.0e-4;
constexpr int DisplayTolerance = 2;
constexpr double BloomRelativeTolerance = 1.0e-2;
constexpr double BloomPeakTolerance = 1.0e-3;
constexpr double BloomEnergyTolerance = 1.0e-2;
// 노출 미터링 mask(51.4.2절 PP1b3 — 4 × 2, x 채널, half로 정확한 값)다. 어두운 왼쪽을 덜 센다.
constexpr int32 TestMaskWidth = 4;
constexpr int32 TestMaskHeight = 2;
constexpr double TestMaskValues[TestMaskWidth * TestMaskHeight] = {0.0, 0.25, 1.0, 1.0,
                                                                   0.5, 0.0,  1.0, 0.75};
// 노출 보정 커브(51.4.2절 PP1b3 — 선형 키 둘: EV −10에서 0, EV 20에서 3 → 보정 2^((EV + 10) ÷
// 10))다.
constexpr float TestCurveMinEv = -10.0f;
constexpr float TestCurveMaxEv = 20.0f;
constexpr float TestCurveMaxBias = 3.0f;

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

    if (scene.pattern == ScenePattern::Hdr) {
        const int32 centerX = scene.viewWidth / 2;
        const int32 centerY = scene.viewHeight / 2;
        const bool column = localX - centerX < HdrPatchHalf && centerX - localX < HdrPatchHalf;
        if (column && localY - centerY < HdrPatchHalf && centerY - localY < HdrPatchHalf) {
            return HdrMeterValue * scale;
        }

        const int32 illuminanceY = centerY - HdrIlluminanceRise;
        if (column && localY - illuminanceY < HdrPatchHalf &&
            illuminanceY - localY < HdrPatchHalf) {
            return HdrIlluminanceValue * scale;
        }

        const double t = static_cast<double>(localX) / scene.viewWidth;
        return platform::PlatformMath::Pow(2.0, HdrLogLow + HdrLogRange * t * t) * scale;
    }

    if (scene.pattern == ScenePattern::Window) {
        const bool window = x >= WindowMinX && x < WindowMaxX && y >= WindowMinY && y < WindowMaxY;
        if (!window) {
            return WindowRoom * scale;
        }

        return (x >= WindowStepX ? WindowStep : WindowBright) * scale;
    }

    if (scene.pattern == ScenePattern::Edges) {
        const bool stair = 3 * localY < localX;
        const bool diagonal = 4 * (localX + localY) > 3 * scene.viewWidth + 2 * scene.viewHeight;
        return (stair || diagonal ? EdgesBright : EdgesDark) * scale;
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

// Colors 장면의 색이다: 어두운 바탕, 완만한 계단, 대각선, 얇은 가로 막대, 휘도가 같고 색만 다른
// 두 사각형이다. 마지막 둘의 경계는 휘도 가장자리가 아니다.
constexpr double ColorBackground[3] = {0.02, 0.04, 0.06};
constexpr double ColorStair[3] = {0.9, 0.3, 0.1};
constexpr double ColorDiagonal[3] = {0.1, 0.5, 0.9};
constexpr double ColorBar[3] = {0.2, 0.8, 0.3};
constexpr double ColorEqualLumaA[3] = {0.6, 0.1, 0.1};
constexpr double ColorEqualLumaB[3] = {0.1, 0.24863, 0.1};
// 휘도가 같은 두 사각형의 자리(view 픽셀)다.
constexpr int32 EqualLumaMinX = 6;
constexpr int32 EqualLumaMiddleX = 12;
constexpr int32 EqualLumaMaxX = 18;
constexpr int32 EqualLumaMinY = 17;
constexpr int32 EqualLumaMaxY = 26;

double ColorSceneValue(const SceneDesc& scene, int32 x, int32 y, double scale,
                       uint32 channel) noexcept {
    const int32 localX = x - scene.viewMinX;
    const int32 localY = y - scene.viewMinY;
    if (localX < 0 || localY < 0 || localX >= scene.viewWidth || localY >= scene.viewHeight) {
        return OutsideValue;
    }

    const double* color = ColorBackground;
    if (5 * localY < localX) {
        color = ColorStair;
    } else if (localX + localY > scene.viewWidth + scene.viewHeight / 3) {
        color = ColorDiagonal;
    } else if (localY == 12 && localX >= 4 && localX < 24) {
        color = ColorBar;
    } else if (localY >= EqualLumaMinY && localY < EqualLumaMaxY && localX >= EqualLumaMinX &&
               localX < EqualLumaMaxX) {
        color = localX < EqualLumaMiddleX ? ColorEqualLumaA : ColorEqualLumaB;
    }

    return color[channel] * scale;
}

double RoundHalf(double value) noexcept {
    return static_cast<double>(platform::PlatformMath::HalfToFloat(
        platform::PlatformMath::FloatToHalf(static_cast<float>(value))));
}

// 장면 texel(half로 올라간 값 × preExposure)이다.
double SceneTexel(const SceneDesc& scene, int32 x, int32 y, double scale) noexcept {
    return RoundHalf(SceneValue(scene, x, y, scale) * PreExposure);
}

// 장면 texel의 한 채널(채널 배율을 곱한다)이다.
double SceneChannelTexel(const SceneDesc& scene, int32 x, int32 y, double scale,
                         uint32 channel) noexcept {
    if (scene.pattern == ScenePattern::Colors) {
        return RoundHalf(ColorSceneValue(scene, x, y, scale, channel) * PreExposure);
    }

    return RoundHalf(SceneValue(scene, x, y, scale) * scene.tint[channel] * PreExposure);
}

// sharpen 설정의 분모(UE r.Tonemapper.Sharpen ÷ 6 — PostTonemap.rsf PostSharpen)다.
constexpr double SharpenDivisor = 6.0;

// PostTonemap.rsf PostSharpen이다: 이웃 넷(view 사각형으로 자름)으로 색 += (합 − 4 × 색) ×
// (−mask × sharpen ÷ 6), mask = saturate(1 − 노출 배율 × max|ΔY|). 장면이 회색이라 Y = 값이다.
double SharpenedTexel(const SceneDesc& scene, int32 x, int32 y, double scale, double sharpen,
                      double exposureScale) noexcept {
    const int32 maxX = scene.viewMinX + scene.viewWidth - 1;
    const int32 maxY = scene.viewMinY + scene.viewHeight - 1;
    auto load = [&](int32 dx, int32 dy) noexcept {
        const int32 nx = x + dx < scene.viewMinX ? scene.viewMinX : (x + dx > maxX ? maxX : x + dx);
        const int32 ny = y + dy < scene.viewMinY ? scene.viewMinY : (y + dy > maxY ? maxY : y + dy);
        return SceneTexel(scene, nx, ny, scale);
    };
    const double center = load(0, 0);
    const double neighbors[4] = {load(-1, 0), load(1, 0), load(0, -1), load(0, 1)};
    double maxDelta = 0.0;
    double sum = 0.0;
    for (const double neighbor : neighbors) {
        maxDelta = math::Max(maxDelta, math::Abs(center - neighbor));
        sum += neighbor;
    }

    const double edgeMask = Saturate(1.0 - exposureScale * maxDelta);
    return center + (sum - center * 4.0) * (-edgeMask * sharpen / SharpenDivisor);
}

// half-res 장면 색 texel이다(51.4.2절 PP1b1 — 출력 픽셀 중심을 view 사각형 UV로 옮겨 사각형 안쪽
// bilinear 경계로 자른 표본 하나를 half로, PostSampleRect와 같은 식).
double HalfResTexel(const SceneDesc& scene, double scale, IntVec2 halfSize, int32 x, int32 y,
                    uint32 channel = 0) noexcept {
    const double width = static_cast<double>(scene.width);
    const double height = static_cast<double>(scene.height);
    double u = (scene.viewMinX + (x + 0.5) / halfSize.x * scene.viewWidth) / width;
    double v = (scene.viewMinY + (y + 0.5) / halfSize.y * scene.viewHeight) / height;
    u = math::Clamp(u, (scene.viewMinX + 0.5) / width,
                    (scene.viewMinX + scene.viewWidth - 0.5) / width);
    v = math::Clamp(v, (scene.viewMinY + 0.5) / height,
                    (scene.viewMinY + scene.viewHeight - 0.5) / height);
    const double px = u * width - 0.5;
    const double py = v * height - 0.5;
    const double bx = math::Floor(px);
    const double by = math::Floor(py);
    const double fx = px - bx;
    const double fy = py - by;
    const int32 x0 = ClampIndex(static_cast<int32>(bx), static_cast<int32>(scene.width) - 1);
    const int32 x1 = ClampIndex(static_cast<int32>(bx) + 1, static_cast<int32>(scene.width) - 1);
    const int32 y0 = ClampIndex(static_cast<int32>(by), static_cast<int32>(scene.height) - 1);
    const int32 y1 = ClampIndex(static_cast<int32>(by) + 1, static_cast<int32>(scene.height) - 1);
    const double top = math::Lerp(SceneChannelTexel(scene, x0, y0, scale, channel),
                                  SceneChannelTexel(scene, x1, y0, scale, channel), fx);
    const double bottom = math::Lerp(SceneChannelTexel(scene, x0, y1, scale, channel),
                                     SceneChannelTexel(scene, x1, y1, scale, channel), fx);
    return RoundHalf(math::Lerp(top, bottom, fy));
}

// CPU histogram이다(입력 half-res 장면 색 — 51.4.2절 PP1b1, GPU와 같은 quad 규칙 — 정규화 전
// 텍셀 수 단위, half-res 넓이로 나눈다).
void ReferenceHistogram(const SceneDesc& scene, double scale,
                        const render::EyeAdaptationParameters& parameters,
                        const render::ExposureMeterMask& mask,
                        double (&histogram)[render::PostHistogramBucketCount]) noexcept {
    for (double& bucket : histogram) {
        bucket = 0.0;
    }

    const IntVec2 halfSize = render::PostHalfResolutionSize(
        IntVec2(scene.viewMinX, scene.viewMinY), IntVec2(scene.viewWidth, scene.viewHeight));
    for (int32 y = 0; y < halfSize.y - 1; y += 2) {
        for (int32 x = 0; x < halfSize.x - 1; x += 2) {
            // mask는 quad 왼쪽 위 texel의 UV로 한 번 표본한다(PostHistogram.rsf).
            const double screenWeight = render::MeterMaskWeight(
                mask, static_cast<double>(x) / halfSize.x, static_cast<double>(y) / halfSize.y);
            for (int32 dy = 0; dy < 2; ++dy) {
                for (int32 dx = 0; dx < 2; ++dx) {
                    // 가중 dot(51.4.6절 PP1f2 — PostHistogram.rsf weights.xyz)이다.
                    double weighted = 0.0;
                    for (uint32 channel = 0; channel < 3; ++channel) {
                        weighted += HalfResTexel(scene, scale, halfSize, x + dx, y + dy, channel) /
                                    PreExposure * parameters.luminanceWeights[channel];
                    }

                    const double luminance = math::Max(weighted, parameters.luminanceMin);
                    render::AccumulateHistogram(luminance, screenWeight, parameters,
                                                Span<double>(histogram));
                }
            }
        }
    }

    const double area = static_cast<double>(halfSize.x) * static_cast<double>(halfSize.y);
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

// 축소 단 하나다(BloomDownsample.rsf — 51.4.6절 PP1f3): high가 아니면 사각형 표본 하나(UE
// DOWNSAMPLE_QUALITY_LOW), high면 ±1 입력 texel 넷의 평균(HIGH)이고 표본은 사각형 안쪽 bilinear
// 경계로 자른다. 넷 평균은 clampNegative면 0 아래를 자른다(GPU rgb — 알파 사슬은 자르지 않는다, UE
// DownsampleCommon).
void DownsampleStageMode(const Image& input, int32 minX, int32 minY, int32 rectWidth,
                         int32 rectHeight, bool high, Image& target,
                         bool clampNegative = true) noexcept {
    const int32 maxX = minX + rectWidth;
    const int32 maxY = minY + rectHeight;
    for (int32 y = 0; y < target.height; ++y) {
        for (int32 x = 0; x < target.width; ++x) {
            const double u = (minX + (x + 0.5) / target.width * rectWidth) / input.width;
            const double v = (minY + (y + 0.5) / target.height * rectHeight) / input.height;
            double color[3];
            for (uint32 channel = 0; channel < 3; ++channel) {
                if (!high) {
                    color[channel] = SampleRect(input, minX, minY, maxX, maxY, u, v, channel);
                } else {
                    const double du = 1.0 / input.width;
                    const double dv = 1.0 / input.height;
                    const double sum =
                        SampleRect(input, minX, minY, maxX, maxY, u - du, v - dv, channel) +
                        SampleRect(input, minX, minY, maxX, maxY, u + du, v - dv, channel) +
                        SampleRect(input, minX, minY, maxX, maxY, u - du, v + dv, channel) +
                        SampleRect(input, minX, minY, maxX, maxY, u + du, v + dv, channel);
                    color[channel] = clampNegative ? math::Max(sum * 0.25, 0.0) : sum * 0.25;
                }
            }

            for (uint32 channel = 0; channel < 3; ++channel) {
                target.At(x, y, channel) = color[channel];
            }
        }
    }

    QuantizeHalf(target);
}

// 1단(장면 view 사각형 표본 하나 — half-res 장면 색)과 2단부터(넷 평균)의 축소다.
void DownsampleStage(const Image& input, int32 minX, int32 minY, int32 rectWidth, int32 rectHeight,
                     bool first, Image& target, bool clampNegative = true) noexcept {
    DownsampleStageMode(input, minX, minY, rectWidth, rectHeight, !first, target, clampNegative);
}

// CPU half·quarter·eighth 장면 색이다(51.4.6절 PP1f3 — 장면 view 사각형 → half, 그다음 앞
// 해상도의 원점 사각형을 같은 품질로). levels[i]는 지수 i + 1이고 처리 해상도 지수까지 채운다.
bool BuildLowResImages(const SceneDesc& scene, double scale, const Processing& processing,
                       Allocator& allocator, Image (&levels)[3]) noexcept {
    Image sceneImage(allocator);
    if (!sceneImage.Reset(static_cast<int32>(scene.width), static_cast<int32>(scene.height))) {
        return false;
    }

    for (int32 y = 0; y < sceneImage.height; ++y) {
        for (int32 x = 0; x < sceneImage.width; ++x) {
            for (uint32 channel = 0; channel < 3; ++channel) {
                sceneImage.At(x, y, channel) = SceneChannelTexel(scene, x, y, scale, channel);
            }
        }
    }

    const bool high = processing.quality == render::BloomDownsampleMode::High;
    for (uint32 exponent = 1; exponent <= processing.Exponent(); ++exponent) {
        const IntVec2 size =
            render::PostDownscaledSize(IntVec2(scene.viewMinX, scene.viewMinY),
                                       IntVec2(scene.viewWidth, scene.viewHeight), exponent);
        Image& level = levels[exponent - 1];
        if (!level.Reset(size.x, size.y)) {
            return false;
        }

        if (exponent == 1) {
            DownsampleStageMode(sceneImage, scene.viewMinX, scene.viewMinY, scene.viewWidth,
                                scene.viewHeight, high, level);
        } else {
            const Image& input = levels[exponent - 2];
            DownsampleStageMode(input, 0, 0, input.width, input.height, high, level);
        }
    }

    return true;
}

// 처리 해상도 영상(CPU)의 histogram이다(51.4.6절 PP1f3 — ReferenceHistogram과 같은 quad 규칙).
void ReferenceHistogramFromImage(const Image& input,
                                 const render::EyeAdaptationParameters& parameters,
                                 const render::ExposureMeterMask& mask,
                                 double (&histogram)[render::PostHistogramBucketCount]) noexcept {
    for (double& bucket : histogram) {
        bucket = 0.0;
    }

    for (int32 y = 0; y < input.height - 1; y += 2) {
        for (int32 x = 0; x < input.width - 1; x += 2) {
            const double screenWeight = render::MeterMaskWeight(
                mask, static_cast<double>(x) / input.width, static_cast<double>(y) / input.height);
            for (int32 dy = 0; dy < 2; ++dy) {
                for (int32 dx = 0; dx < 2; ++dx) {
                    double weighted = 0.0;
                    for (uint32 channel = 0; channel < 3; ++channel) {
                        weighted += input.At(x + dx, y + dy, channel) / PreExposure *
                                    parameters.luminanceWeights[channel];
                    }

                    const double luminance = math::Max(weighted, parameters.luminanceMin);
                    render::AccumulateHistogram(luminance, screenWeight, parameters,
                                                Span<double>(histogram));
                }
            }
        }
    }

    const double area = static_cast<double>(input.width) * static_cast<double>(input.height);
    for (double& bucket : histogram) {
        bucket /= area;
    }
}

// 노출 휘도(가중 dot — 51.4.6절 PP1f2, UE CalculateEyeAdaptationLuminance의 max 앞)다.
double ExposureLuminanceOf(const double (&color)[3],
                           const render::EyeAdaptationParameters& eye) noexcept {
    return color[0] * eye.luminanceWeights[0] + color[1] * eye.luminanceWeights[1] +
           color[2] * eye.luminanceWeights[2];
}

// CPU 표시·bloom 참조의 지역 노출이다(51.4.3절 PP1c2 — grid·blurred는 GPU readback, 식은
// render::LocalExposureAt).
struct LocalExposureReference {
    explicit LocalExposureReference(Allocator& allocator) noexcept : blurred(allocator) {
    }

    // 장면 색(÷ preExposure, 회색 rgb 셋 — 채널별 값) 하나의 지역 노출이다. u·v는 view UV다.
    // fusion이 있으면 PostTonemap.rsf Fusion 식이다(51.4.4절 PP1d — 역 tone map(min(F, 1)²) ÷ 노출
    // 휘도, F는 view 픽셀의 GPU fusion 결과).
    double At(const double (&color)[3], double exposure, double u, double v) const noexcept {
        if (fusion != nullptr) {
            const double luminance =
                math::Max(ExposureLuminanceOf(color, eye) * exposure, eye.luminanceMin);
            const int32 x =
                ClampIndex(static_cast<int32>(math::Floor(u * fusion->width)), fusion->width - 1);
            const int32 y =
                ClampIndex(static_cast<int32>(math::Floor(v * fusion->height)), fusion->height - 1);
            const double tone = math::Min(fusion->At(x, y, 0), 1.0);
            const double squared[3] = {tone * tone, tone * tone, tone * tone};
            double linear[3];
            FilmToneMapInverseSrgb(squared, linear);
            return linear[0] / luminance;
        }

        return render::LocalExposureAt(color, exposure, compensation, u, v, textures, eye, local);
    }

    // exposure fusion 결과(view 크기, x — null이면 bilateral 식)다.
    const Image* fusion = nullptr;
    render::EyeAdaptationParameters eye;
    render::LocalExposureParameters local;
    render::LocalExposureTextures textures;
    double compensation = 1.0;
    Array<double> blurred;
};

// bloom setup(51.4.2절 PP1b1 — half-res texel마다): 지역 노출이 있으면 먼저 곱하고(51.4.3절 PP1c2 —
// viewport UV = texel ÷ 크기, 0.5를 더하지 않는다), threshold면 양을 곱해 half로 둔다.
void SetupStage(const Image& input, const render::BloomPlan& plan, double exposure,
                const LocalExposureReference* localExposure, Image& target) noexcept {
    for (int32 y = 0; y < target.height; ++y) {
        for (int32 x = 0; x < target.width; ++x) {
            double color[3];
            for (uint32 channel = 0; channel < 3; ++channel) {
                color[channel] = input.At(x, y, channel);
            }

            if (localExposure != nullptr) {
                const double scene[3] = {color[0] / PreExposure, color[1] / PreExposure,
                                         color[2] / PreExposure};
                const double factor =
                    localExposure->At(scene, exposure, static_cast<double>(x) / target.width,
                                      static_cast<double>(y) / target.height);
                for (double& value : color) {
                    value *= factor;
                }
            }

            double amount = 1.0;
            if (plan.threshold) {
                double luminance = 0.0;
                for (uint32 channel = 0; channel < 3; ++channel) {
                    luminance +=
                        color[channel] / PreExposure * render::PostBloomLuminanceWeights[channel];
                }

                amount = Saturate((luminance * exposure - plan.thresholdValue) *
                                  render::PostBloomThresholdSlope);
            }

            for (uint32 channel = 0; channel < 3; ++channel) {
                target.At(x, y, channel) = color[channel] * amount;
            }
        }
    }

    QuantizeHalf(target);
}

// mirror 주소 bilinear 표본이다(PostCommon.rsh PostSampleMirror — 51.4.3절 PP1c1).
double SampleMirror(const Image& image, double u, double v, uint32 channel) noexcept {
    const double px = u * image.width - 0.5;
    const double py = v * image.height - 0.5;
    const double bx = math::Floor(px);
    const double by = math::Floor(py);
    const double fx = px - bx;
    const double fy = py - by;
    const int32 x0 = render::MirrorTexelIndex(static_cast<int32>(bx), image.width);
    const int32 x1 = render::MirrorTexelIndex(static_cast<int32>(bx) + 1, image.width);
    const int32 y0 = render::MirrorTexelIndex(static_cast<int32>(by), image.height);
    const int32 y1 = render::MirrorTexelIndex(static_cast<int32>(by) + 1, image.height);
    const double top = math::Lerp(image.At(x0, y0, channel), image.At(x1, y0, channel), fx);
    const double bottom = math::Lerp(image.At(x0, y1, channel), image.At(x1, y1, channel), fx);
    return math::Lerp(top, bottom, fy);
}

// blur 한 축(가로는 offset ÷ 단 폭, 세로는 ÷ 단 높이)이다. 세로는 tint를 곱하고 앞 단을 더한다.
// mirror면 표본을 mirror 주소로 한다(지역 노출 blurred 휘도).
void BlurAxis(const Image& filter, const render::BloomKernel& kernel, bool horizontal,
              IntVec2 stageSize, const float* tint, const Image* additive, Image& target,
              bool mirror = false) noexcept {
    for (int32 y = 0; y < target.height; ++y) {
        for (int32 x = 0; x < target.width; ++x) {
            const double u = (x + 0.5) / target.width;
            const double v = (y + 0.5) / target.height;
            for (uint32 channel = 0; channel < 3; ++channel) {
                double sum = 0.0;
                for (uint32 sample = 0; sample < kernel.count; ++sample) {
                    // 가중 0인 끝 표본은 offset이 0 ÷ 0(NaN — UE Compute1DGaussianFilterKernel과
                    // 같다)이고 GPU에서는 기여가 0이다(작은 단 반경, batch543 1/4·1/8).
                    if (kernel.weights[sample] == 0.0) {
                        continue;
                    }

                    const double su = horizontal ? u + kernel.offsets[sample] / stageSize.x : u;
                    const double sv = horizontal ? v : v + kernel.offsets[sample] / stageSize.y;
                    const double sampled = mirror ? SampleMirror(filter, su, sv, channel)
                                                  : SampleBorder(filter, su, sv, channel);
                    sum += sampled * kernel.weights[sample];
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
// localExposure가 있으면 setup에 지역 노출을 곱한다(threshold가 없어도 setup을 건다 — PP1c2).
// 처리 해상도·축소 품질(51.4.6절 PP1f3)은 processing이다: 단 0은 처리 해상도 장면 색, 단 1부터는
// 사슬 품질 갈래다.
bool ReferenceBloom(const SceneDesc& scene, double scale, const render::PostSettings& settings,
                    double exposure, Allocator& allocator, Image& out,
                    const LocalExposureReference* localExposure = nullptr,
                    const Processing& processing = {}) noexcept {
    render::BloomPlan plan;
    if (!render::PlanBloom(IntVec2(scene.viewMinX, scene.viewMinY),
                           IntVec2(scene.viewWidth, scene.viewHeight), settings, plan,
                           processing.Exponent())) {
        return false;
    }

    Image levels[3] = {Image(allocator), Image(allocator), Image(allocator)};
    if (!BuildLowResImages(scene, scale, processing, allocator, levels)) {
        return false;
    }

    const bool chainHigh = processing.chainQuality == render::BloomDownsampleMode::High;
    Image chain[render::PostBloomStageCount] = {Image(allocator), Image(allocator),
                                                Image(allocator), Image(allocator),
                                                Image(allocator), Image(allocator)};
    for (uint32 stage = 0; stage < render::PostBloomStageCount; ++stage) {
        const IntVec2 size = plan.stages[stage].size;
        if (!chain[stage].Reset(size.x, size.y)) {
            return false;
        }

        if (stage == 0) {
            if (!chain[0].CopyFrom(levels[processing.Exponent() - 1])) {
                return false;
            }

            if (plan.threshold || localExposure != nullptr) {
                Image half(allocator);
                if (!half.CopyFrom(chain[0])) {
                    return false;
                }

                SetupStage(half, plan, exposure, localExposure, chain[0]);
            }
        } else {
            const Image& input = chain[stage - 1];
            DownsampleStageMode(input, 0, 0, input.width, input.height, chainHigh, chain[stage]);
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

// 기본 view 설정의 LUT 한 변이다.
constexpr uint32 LutSize = 32;

bool BuildReferenceLut(ReferenceLut& lut) noexcept {
    const uint32 size = LutSize;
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
    const int32 size = static_cast<int32>(LutSize);
    const usize base = ((static_cast<usize>(z) * size + y) * size + x) * 3;
    return lut.values[base + channel];
}

void SampleLut(const ReferenceLut& lut, const double (&uvw)[3], double (&out)[3]) noexcept {
    const int32 size = static_cast<int32>(LutSize);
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
// localExposure가 있으면 sharpen 전 장면 색으로 지역 노출 LE를 정해 장면 항과 sharpen HDR 가장자리
// 배율에 곱한다(51.4.3절 PP1c2 — bloom에는 곱하지 않는다).
void ExpectedDisplay(const ReferenceLut& lut, const SceneDesc& scene, int32 x, int32 y,
                     double scale, double exposure, const render::PostSettings& settings,
                     const Image* bloom, int (&out)[3],
                     const LocalExposureReference* localExposure = nullptr,
                     bool sharpenEdgeLocalExposure = true) noexcept {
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
    const double size = static_cast<double>(LutSize);
    // sharpen은 [0, 10]으로 자른다(UE GetSharpenSetting), 음수는 bloom을 더한 합에서 0이다.
    const double sharpen = settings.sharpen > 0.0f
                               ? math::Min(static_cast<double>(settings.sharpen),
                                           static_cast<double>(render::PostSettings::MaxSharpen))
                               : 0.0;
    double localFactor = 1.0;
    if (localExposure != nullptr) {
        const double gray = SceneTexel(scene, x, y, scale) / PreExposure;
        const double color[3] = {gray, gray, gray};
        localFactor = localExposure->At(color, exposure, u, v);
    }

    const double edgeFactor = sharpenEdgeLocalExposure ? localFactor : 1.0;
    const double texel = sharpen > 0.0 ? SharpenedTexel(scene, x, y, scale, sharpen,
                                                        exposure / PreExposure * edgeFactor)
                                       : SceneTexel(scene, x, y, scale);
    double uvw[3];
    for (uint32 channel = 0; channel < 3; ++channel) {
        const double bloomValue = bloom != nullptr ? SampleClamped(*bloom, u, v, channel) : 0.0;
        const double linear =
            math::Max(texel * localFactor + bloomValue, 0.0) / PreExposure * exposure * vignette;
        uvw[channel] = LinToLog(linear + LogToLin(0.0)) * ((size - 1.0) / size) + 0.5 / size;
    }

    double display[3];
    SampleLut(lut, uvw, display);
    for (uint32 channel = 0; channel < 3; ++channel) {
        out[channel] = EncodeSrgb8(display[channel]);
    }
}

struct FrameResult {
    explicit FrameResult(Allocator& allocator) noexcept
        : display(allocator), bloom(allocator),
          sceneChain{Image(allocator), Image(allocator), Image(allocator),
                     Image(allocator), Image(allocator), Image(allocator)},
          lastAlpha(allocator), grid(allocator), blurred(allocator), fusionExposures(allocator),
          fusionWeights(allocator), fusion(allocator), visualizeInput(allocator),
          visualizeTiles{Array<uint8>(allocator), Array<uint8>(allocator), Array<uint8>(allocator),
                         Array<uint8>(allocator), Array<uint8>(allocator), Array<uint8>(allocator)},
          visualizeOverview(allocator), hdrInput(allocator), hdrPixels(allocator),
          hdrLdr(allocator), dofInput(allocator), dofPixels(allocator),
          lowRes{Image(allocator), Image(allocator), Image(allocator)}, histogramDebug(allocator) {
    }

    bool ok = false;
    float exposure[4] = {};
    double histogram[render::PostHistogramBucketCount] = {};
    // histogram 행 수(수동·Basic 노출은 0 — 빈 histogram)다.
    uint32 histogramRows = 0;
    Array<uint8> display;
    // GPU bloom(1단 크기 RGB, 없으면 크기 0)이다.
    Image bloom;
    // GPU 장면 축소 사슬(단 0 = half-res 장면 색 — 51.4.2절 PP1b1, 사슬이 없으면 단 0만, 그것도
    // 없으면 크기 0)이다.
    Image sceneChain[render::PostSceneChainStageCount];
    // 사슬 마지막 단의 알파(행 우선 — Basic 노출이면 log 휘도 위치, 51.4.2절 PP1b2)다.
    Array<double> lastAlpha;
    // 평균 지역 노출 텍스처 x(51.4.3절 PP1c1)다.
    float averageLocalExposure = 0.0f;
    // 지역 노출 grid(RGBA32Float 타일 x × 타일 y × 32 — 없으면 비고 타일 (0, 0))다.
    Array<float> grid;
    IntVec2 gridTiles;
    // blurred log 휘도(x 채널 — 없으면 크기 0)다.
    Image blurred;
    // 노출 readback 판 값(요청한 프레임만 — boardRead)이다.
    render::ExposureReadbackValues board;
    bool boardRead = false;
    // exposure fusion 단 0 노출 셋·정규화 가중(rgb)과 결과(x), 단 수다(51.4.4절 PP1d — Fusion이
    // 아니면 크기 0·0).
    Image fusionExposures;
    Image fusionWeights;
    Image fusion;
    uint32 fusionLevels = 0;
    // 지역 노출 가시화(51.4.5절 PP1e2 — Rig::visualize일 때만): 가시화 입력 LDR(FXAA가 있으면 FXAA
    // 중간, render 크기 RGBA8), Overview 칸(칸 텍스처 크기)·칸 수·칸을 섞은 중간(render 크기)이다.
    Array<uint8> visualizeInput;
    Array<uint8> visualizeTiles[render::LocalExposureOverviewMaxTiles];
    uint32 visualizeTileCount = 0;
    Array<uint8> visualizeOverview;
    // HDR 가시화(51.4.5절 PP1e3 — Rig::visualizeHdr일 때만): PS 입력 LDR(FXAA가 있으면 FXAA 중간),
    // PS 출력 중간, 단 출력 LDR 중간(뒤에 지역 노출 가시화가 있을 때), 축소 histogram이다.
    Array<uint8> hdrInput;
    Array<uint8> hdrPixels;
    Array<uint8> hdrLdr;
    float hdrHistogram[render::PostHistogramBucketCount] = {};
    bool hdrHistogramRead = false;
    // DOF 가시화(51.5.11절 PP2f — Rig::depthOfField일 때만): PS 입력 LDR과 PS 출력 중간이다.
    // 가시화를 하지 않은 사슬이면 PS 출력이 빈다.
    Array<uint8> dofInput;
    Array<uint8> dofPixels;
    // 처리 해상도·축소 품질(RunFrame이 Rig 값을 옮긴다)과 GPU half·quarter·eighth 장면 색(있으면 —
    // 51.4.6절 PP1f3)이다. sceneChain[0]은 처리 해상도 장면 색이다.
    Processing processing;
    Image lowRes[3];
    // histogram이 센 휘도(51.4.6절 PP1f4 — 진단 출력을 켠 프레임만, 아니면 비고 크기 0)다.
    Array<float> histogramDebug;
    IntVec2 histogramDebugSize;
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
    // exposure fusion 단 수·목표 휘도 입력이다(51.4.4절 PP1d — 렌더러 CVar 자리).
    int32 fusionLevels = render::DefaultExposureFusionLevels;
    float fusionTarget = render::DefaultExposureFusionTargetLuminance;
    // 지역 노출 가시화 입력이다(51.4.5절 PP1e2 — 렌더러 show flag·CVar 자리).
    bool visualize = false;
    int32 visualizeMode = 0;
    // HDR 가시화 입력이다(51.4.5절 PP1e3 — show flag·CVar 둘·illuminance 계 자리)와 알파 반전이다.
    bool visualizeHdr = false;
    int32 hdrDebugType = 0;
    float hdrLuminanceScale = 1.0f;
    bool illuminanceMeter = false;
    bool alphaInvert = false;
    // view 노출 선택이다(51.4.6절 PP1f1 — 렌더러에서는 MakeRenderView가 CVar·ViewDesc로 채운다).
    render::EyeAdaptationOptions eyeAdaptation;
    // gamma만 사슬(UE 최소 후처리 — 렌더러 PostProcessing 끔 자리)이다.
    bool gammaOnly = false;
    // 처리 해상도·축소 품질(51.4.6절 PP1f3 — 렌더러 CVar 자리)이다.
    Processing processing;
    // illuminance 텍스처(IlluminanceValue 무늬 — 51.4.6절 PP1f4, 렌더러 illuminance pass 자리)를
    // 주는가다.
    bool illuminanceTexture = false;
    // DOF 가시화 값(51.5.11절 PP2f — null이면 끔)이다. 켜면 장면 깊이로 DofSceneDepth 무늬를 준다.
    const render::DepthOfFieldVisualization* depthOfField = nullptr;
    // 장면 깊이를 빼 사슬이 오류를 돌려주는가 보고, 장면 색 알파를 왼쪽 반에서 0으로 한다.
    bool omitSceneDepth = false;
    bool sceneAlphaMask = false;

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

// 합성 SceneColor(값 × scale × preExposure, half)를 만든다. 알파는 1이고, alphaMask면 view 사각형
// 왼쪽 반(view 폭 ÷ 2 열)이 0이다(46.4절 HO1 — 불투명이 덮은 배경 보임).
render::RenderHandle CreateScene(Rig& rig, const SceneDesc& scene, double scale,
                                 bool alphaMask = false) noexcept {
    Array<uint16> texels(rig.allocator);
    if (!texels.TryResize(static_cast<usize>(scene.width) * scene.height * 4)) {
        return render::RenderHandle{};
    }

    for (uint32 y = 0; y < scene.height; ++y) {
        for (uint32 x = 0; x < scene.width; ++x) {
            const usize base = (static_cast<usize>(y) * scene.width + x) * 4;
            for (uint32 channel = 0; channel < 3; ++channel) {
                texels[base + channel] =
                    platform::PlatformMath::FloatToHalf(static_cast<float>(SceneChannelTexel(
                        scene, static_cast<int32>(x), static_cast<int32>(y), scale, channel)));
            }

            const int32 local = static_cast<int32>(x) - scene.viewMinX;
            const bool covered = alphaMask && local >= 0 && local < scene.viewWidth / 2 &&
                                 static_cast<int32>(y) >= scene.viewMinY &&
                                 static_cast<int32>(y) < scene.viewMinY + scene.viewHeight;
            texels[base + 3] = platform::PlatformMath::FloatToHalf(covered ? 0.0f : 1.0f);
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

// 시험 미터링 mask 텍스처(RGBA16Float TestMaskWidth × TestMaskHeight, x = TestMaskValues)다.
render::RenderHandle CreateMeterMask(Rig& rig) noexcept {
    uint16 texels[TestMaskWidth * TestMaskHeight * 4] = {};
    for (int32 index = 0; index < TestMaskWidth * TestMaskHeight; ++index) {
        texels[index * 4] =
            platform::PlatformMath::FloatToHalf(static_cast<float>(TestMaskValues[index]));
        texels[index * 4 + 3] = platform::PlatformMath::FloatToHalf(1.0f);
    }

    graphics::TextureDesc desc;
    desc.width = TestMaskWidth;
    desc.height = TestMaskHeight;
    desc.format = graphics::PixelFormat::RGBA16Float;
    desc.usage = graphics::TextureUsage::Sampled;
    auto handle = rig.handles.Reserve(render::RenderResourceKind::Texture);
    auto created = rig.device.CreateTexture(
        desc, Span<const uint8>(reinterpret_cast<const uint8*>(texels), sizeof(texels)));
    if (!handle || !created || !rig.handles.BindTexture(handle.Value(), created.Value())) {
        if (created) {
            rig.device.Retire(created.Value());
        }

        return render::RenderHandle{};
    }

    return handle.Value();
}

render::ExposureMeterMask TestMeterMask() noexcept {
    render::ExposureMeterMask mask;
    mask.values = Span<const double>(TestMaskValues, TestMaskWidth * TestMaskHeight);
    mask.width = TestMaskWidth;
    mask.height = TestMaskHeight;
    return mask;
}

render::PostCurve TestBiasCurve() noexcept {
    render::PostCurve curve;
    curve.present = true;
    curve.keyCount = 2;
    curve.keys[0].time = TestCurveMinEv;
    curve.keys[0].value = 0.0f;
    curve.keys[1].time = TestCurveMaxEv;
    curve.keys[1].value = TestCurveMaxBias;
    return curve;
}

// 설정 커브의 CPU LUT 보정 배율이다(LUT를 쓰지 않으면 1 — 흰 LUT, 51.4.6절 PP1f2).
double CurveFactor(const render::PostSettings& settings, double average,
                   const render::EyeAdaptationParameters& parameters) noexcept {
    if (!parameters.curveLut) {
        return 1.0;
    }

    uint16 lut[render::ExposureCurveLutMaxSamples];
    const Span<uint16> samples(lut, parameters.curveLutSamples);
    (void)render::BakeExposureCurveLut(settings.autoExposureBiasCurve, parameters.curveLutMinX,
                                       parameters.curveLutMaxX, samples);
    return render::ExposureCurveFactor(Span<const uint16>(lut, parameters.curveLutSamples), average,
                                       parameters);
}

bool ReadBloom(Rig& rig, render::RenderHandle handle, IntVec2 size, Image& out,
               Array<double>* alpha = nullptr) noexcept {
    Array<uint16> halves(rig.allocator);
    auto texture = rig.handles.Texture(handle);
    const usize texels = static_cast<usize>(size.x) * static_cast<usize>(size.y);
    if (!texture || !halves.TryResize(texels * 4) || !out.Reset(size.x, size.y) ||
        (alpha != nullptr && !alpha->TryResize(texels)) ||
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

        if (alpha != nullptr) {
            (*alpha)[index] =
                static_cast<double>(platform::PlatformMath::HalfToFloat(halves[index * 4 + 3]));
        }
    }

    return true;
}

bool ReadRgba8(Rig& rig, render::RenderHandle handle, IntVec2 size, Array<uint8>& out) noexcept;

// illuminance 노출(51.4.6절 PP1f4) 시험 무늬다: illuminance 사각형 안 texel의 휘도(÷
// preExposure)로, 장면 색과 다른 여섯 단계(2배씩)이고 x·y에 비대칭이다.
double IlluminanceValue(int32 x, int32 y) noexcept {
    const int32 step = (x / 5 + 2 * (y / 3)) % 6;
    return 0.03125 * static_cast<double>(1u << static_cast<uint32>(step));
}

// 무늬를 담은 R32Float 텍스처(× preExposure, 사각형 밖은 큰 값)를 그래프에 올린다.
Result<render::GraphTexture> UploadIlluminance(render::RenderGraph& graph, Allocator& allocator,
                                               const SceneDesc& scene, int32 factor) noexcept {
    const IntVec2 extent = render::ExposureIlluminanceExtent(
        IntVec2(static_cast<int32>(scene.width), static_cast<int32>(scene.height)), factor);
    const render::ExposureIlluminanceRect rect =
        render::ExposureIlluminanceViewRect(IntVec2(scene.viewMinX, scene.viewMinY),
                                            IntVec2(scene.viewWidth, scene.viewHeight), factor);
    Array<float> texels(allocator);
    if (!texels.TryResize(static_cast<usize>(extent.x) * static_cast<usize>(extent.y))) {
        return Result<render::GraphTexture>::Failure(ErrorCode::OutOfMemory);
    }

    for (float& texel : texels) {
        texel = 4096.0f;
    }

    for (int32 y = 0; y < rect.size.y; ++y) {
        for (int32 x = 0; x < rect.size.x; ++x) {
            texels[static_cast<usize>(rect.min.y + y) * static_cast<usize>(extent.x) +
                   static_cast<usize>(rect.min.x + x)] =
                static_cast<float>(IlluminanceValue(x, y) * PreExposure);
        }
    }

    graphics::TextureDesc desc;
    desc.width = static_cast<uint32>(extent.x);
    desc.height = static_cast<uint32>(extent.y);
    desc.format = render::ExposureIlluminanceFormat;
    desc.usage = graphics::TextureUsage::Sampled;
    auto texture = graph.CreateTexture(desc, "PostTestIlluminance");
    if (!texture) {
        return texture;
    }

    if (auto uploaded =
            graph.UploadTexture(texture.Value(), 0,
                                Span<const uint8>(reinterpret_cast<const uint8*>(texels.Data()),
                                                  texels.Size() * sizeof(float)));
        !uploaded) {
        return Result<render::GraphTexture>::Failure(uploaded.Error());
    }

    return texture;
}

// DOF 가시화(51.5.11절 PP2f) 시험 장면의 view 깊이(cm)다. 왼쪽에서 오른쪽으로 초점 앞, 초점 구간,
// 뒤 전이 구간과 그 너머를 지나고, 아래 띠는 하늘(device Z 0)이다.
constexpr int32 DofSkyRow = 300;

double DofSceneDepth(int32 x, int32 y) noexcept {
    return 20.0 + 2.5 * x + 0.35 * y;
}

// 장면 색과 같은 extent·view 사각형의 device Z다. view 밖은 가장 가까운 깊이라 잘못 읽으면 앞쪽
// 색이 된다.
Result<render::GraphTexture>
UploadDofDepth(render::RenderGraph& graph, Allocator& allocator, const SceneDesc& scene,
               const render::DepthOfFieldVisualization& visualization) noexcept {
    Array<float> texels(allocator);
    if (!texels.TryResize(static_cast<usize>(scene.width) * scene.height)) {
        return Result<render::GraphTexture>::Failure(ErrorCode::OutOfMemory);
    }

    for (float& texel : texels) {
        texel = 1.0f;
    }

    for (int32 y = 0; y < scene.viewHeight; ++y) {
        for (int32 x = 0; x < scene.viewWidth; ++x) {
            const double deviceZ = (1.0 / DofSceneDepth(x, y) - visualization.inverseDepth.y) /
                                   visualization.inverseDepth.x;
            texels[static_cast<usize>(scene.viewMinY + y) * scene.width +
                   static_cast<usize>(scene.viewMinX + x)] =
                y >= DofSkyRow ? 0.0f : static_cast<float>(deviceZ);
        }
    }

    graphics::TextureDesc desc;
    desc.width = scene.width;
    desc.height = scene.height;
    desc.format = graphics::PixelFormat::R32Float;
    desc.usage = graphics::TextureUsage::Sampled;
    auto texture = graph.CreateTexture(desc, "PostTestSceneDepth");
    if (!texture) {
        return texture;
    }

    if (auto uploaded =
            graph.UploadTexture(texture.Value(), 0,
                                Span<const uint8>(reinterpret_cast<const uint8*>(texels.Data()),
                                                  texels.Size() * sizeof(float)));
        !uploaded) {
        return Result<render::GraphTexture>::Failure(uploaded.Error());
    }

    return texture;
}

// illuminance 노출 프레임의 histogram 입력(× preExposure)이다: 텍스처가 있으면 그 사각형의 무늬,
// 없으면 view 사각형의 전체 해상도 장면 색(UE UsePrecalculated 0)이다.
bool BuildIlluminanceImage(const SceneDesc& scene, double scale, int32 factor, bool texture,
                           Image& out) noexcept {
    const render::ExposureIlluminanceRect rect =
        render::ExposureIlluminanceViewRect(IntVec2(scene.viewMinX, scene.viewMinY),
                                            IntVec2(scene.viewWidth, scene.viewHeight), factor);
    if (!(texture ? out.Reset(rect.size.x, rect.size.y)
                  : out.Reset(scene.viewWidth, scene.viewHeight))) {
        return false;
    }

    for (int32 y = 0; y < out.height; ++y) {
        for (int32 x = 0; x < out.width; ++x) {
            for (uint32 channel = 0; channel < 3; ++channel) {
                out.At(x, y, channel) = texture
                                            ? IlluminanceValue(x, y) * PreExposure
                                            : SceneChannelTexel(scene, scene.viewMinX + x,
                                                                scene.viewMinY + y, scale, channel);
            }
        }
    }

    return true;
}

// 사슬 한 프레임: 노출·histogram·bloom·표시 색을 readback한다. 새 노출은 다음 프레임 이력이다.
// lastAverageSceneLuminance는 지역 노출 대비 커브의 평균 장면 휘도, exposureReadback이면 readback
// 판도 만들어 읽는다(51.4.3절 PP1c1).
void RunFrame(Rig& rig, const SceneDesc& scene, double scale, const render::PostSettings& settings,
              float deltaTime, bool cut, FrameResult& result, bool masked = false,
              float lastAverageSceneLuminance = 0.0f, bool exposureReadback = false,
              bool applyLocalBloom = true) noexcept {
    result.ok = false;
    const render::RenderHandle sceneHandle = CreateScene(rig, scene, scale, rig.sceneAlphaMask);
    if (sceneHandle.IsNull()) {
        Check(false, "the synthetic scene color is created");
        return;
    }

    // 미터링 mask(51.4.2절 PP1b3)는 RendererGpu처럼 장치 텍스처를 import한다.
    const render::RenderHandle maskHandle = masked ? CreateMeterMask(rig) : render::RenderHandle{};
    if (masked && maskHandle.IsNull()) {
        Check(false, "the meter mask texture is created");
        rig.Retire(sceneHandle);
        return;
    }

    render::RenderHandle exposureHandle;
    render::RenderHandle histogramHandle;
    render::RenderHandle bloomHandle;
    render::RenderHandle displayHandle;
    render::RenderHandle chainHandles[render::PostSceneChainStageCount] = {};
    // half·quarter·eighth 장면 색이다(단 0은 처리 해상도 칸을 읽는다 — 51.4.6절 PP1f3).
    render::RenderHandle lowResHandles[3] = {};
    result.processing = rig.processing;
    const uint32 processingExponent = rig.processing.Exponent();
    render::RenderHandle averageLocalHandle;
    render::RenderHandle gridHandle;
    render::RenderHandle blurredHandle;
    render::RenderHandle boardHandle;
    render::RenderHandle fusionHandles[3] = {};
    render::RenderHandle visualizeInputHandle;
    render::RenderHandle visualizeOverviewHandle;
    render::RenderHandle visualizeTileHandles[render::LocalExposureOverviewMaxTiles] = {};
    // HDR 가시화 입력 LDR, PS 출력, 단 출력 LDR, 축소 histogram이다.
    render::RenderHandle hdrHandles[4] = {};
    // DOF 가시화 PS 입력 LDR과 PS 출력이다.
    render::RenderHandle dofHandles[2] = {};
    render::RenderHandle histogramDebugHandle;
    IntVec2 chainSizes[render::PostSceneChainStageCount] = {};
    uint32 rows = 0;
    IntVec2 bloomSize;
    IntVec2 blurredSize;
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
        inputs.lastAverageSceneLuminance = lastAverageSceneLuminance;
        inputs.exposureReadback = exposureReadback;
        inputs.applyLocalExposureToBloom = applyLocalBloom;
        inputs.exposureFusionLevels = rig.fusionLevels;
        inputs.exposureFusionTargetLuminance = rig.fusionTarget;
        inputs.visualizeLocalExposure = rig.visualize;
        inputs.localExposureVisualizationMode = rig.visualizeMode;
        inputs.visualizeHdr = rig.visualizeHdr;
        inputs.eyeAdaptationVisualizeDebugType = rig.hdrDebugType;
        inputs.visualizeLuminanceScale = rig.hdrLuminanceScale;
        inputs.illuminanceMeter = rig.illuminanceMeter;
        inputs.alphaInvert = rig.alphaInvert;
        inputs.gammaOnly = rig.gammaOnly;
        inputs.eyeAdaptation = rig.eyeAdaptation;
        inputs.processingResolution = rig.processing.resolution;
        inputs.downsampleQuality = rig.processing.quality;
        inputs.downsampleChainQuality = rig.processing.chainQuality;
        inputs.outputTexture = output ? output.Value() : render::GraphTexture{};
        inputs.clear = graphics::ClearColor{0.0f, 0.0f, 0.0f, 1.0f};
        if (!rig.previousExposure.IsNull()) {
            auto previous = graph.ImportTexture(rig.previousExposure, "PostTestPrevious");
            inputs.previousExposure = previous ? previous.Value() : render::GraphTexture{};
        }

        if (masked) {
            auto mask = graph.ImportTexture(maskHandle, "PostTestMeterMask");
            Check(mask.IsOk(), "the meter mask imports");
            inputs.meterMask = mask ? mask.Value() : render::GraphTexture{};
        }

        if (rig.illuminanceTexture) {
            auto illuminance = UploadIlluminance(graph, rig.allocator, scene,
                                                 rig.eyeAdaptation.illuminance.downscaleFactor);
            Check(illuminance.IsOk(), "the illuminance texture uploads");
            inputs.exposureIlluminance = illuminance ? illuminance.Value() : render::GraphTexture{};
        }

        if (rig.depthOfField != nullptr && rig.omitSceneDepth) {
            inputs.depthOfFieldVisualization = rig.depthOfField;
        } else if (rig.depthOfField != nullptr) {
            auto depth = UploadDofDepth(graph, rig.allocator, scene, *rig.depthOfField);
            Check(depth.IsOk(), "the depth of field visualization depth uploads");
            inputs.depthOfFieldVisualization = rig.depthOfField;
            inputs.sceneDepth = depth ? depth.Value() : render::GraphTexture{};
        }

        auto chain = render::AddPostChainPasses(graph, rig.cache, rig.post, inputs);
        Check(chain.IsOk() != rig.omitSceneDepth,
              rig.omitSceneDepth
                  ? "the depth of field visualization without a scene depth is an error"
                  : "the post chain passes are added");
        if (!chain) {
            rig.Retire(sceneHandle);
            rig.Retire(maskHandle);
            return;
        }

        rows = chain.Value().histogramRows;
        result.histogramRows = rows;
        bloomSize = chain.Value().bloomSize;
        result.gridTiles = chain.Value().localExposureGridTiles;
        blurredSize = chain.Value().blurredLogLuminanceSize;
        auto exposure =
            graph.ExportTexture(chain.Value().exposure, graphics::ResourceAccess::SrvCompute);
        auto histogram =
            graph.ExportTexture(chain.Value().histogram, graphics::ResourceAccess::SrvCompute);
        auto shown = graph.ExportTexture(inputs.outputTexture);
        bool exported = exposure && histogram && shown;
        result.histogramDebugSize = IntVec2();
        if (!chain.Value().histogramDebug.IsNull()) {
            auto debug = graph.ExportTexture(chain.Value().histogramDebug,
                                             graphics::ResourceAccess::SrvCompute);
            exported = exported && debug;
            histogramDebugHandle = debug ? debug.Value() : render::RenderHandle{};
            const render::ExposureIlluminanceRect rect =
                render::ExposureIlluminanceViewRect(inputs.viewRectMin, inputs.renderSize,
                                                    rig.eyeAdaptation.illuminance.downscaleFactor);
            result.histogramDebugSize = rig.illuminanceTexture ? rect.size : inputs.renderSize;
        }

        if (!chain.Value().bloom.IsNull()) {
            auto bloom =
                graph.ExportTexture(chain.Value().bloom, graphics::ResourceAccess::SrvCompute);
            exported = exported && bloom;
            bloomHandle = bloom ? bloom.Value() : render::RenderHandle{};
        }

        // 지역 노출(51.4.3절 PP1c1): 평균 지역 노출은 늘, grid·blurred·readback 판은 있으면.
        auto averageLocal = graph.ExportTexture(chain.Value().averageLocalExposure,
                                                graphics::ResourceAccess::SrvCompute);
        exported = exported && averageLocal;
        averageLocalHandle = averageLocal ? averageLocal.Value() : render::RenderHandle{};
        const render::GraphTexture optional[] = {chain.Value().localExposureGrid,
                                                 chain.Value().blurredLogLuminance,
                                                 chain.Value().exposureReadback};
        render::RenderHandle* optionalHandles[] = {&gridHandle, &blurredHandle, &boardHandle};
        for (usize index = 0; index < 3; ++index) {
            if (optional[index].IsNull()) {
                continue;
            }

            auto handle =
                graph.ExportTexture(optional[index], graphics::ResourceAccess::SrvCompute);
            exported = exported && handle;
            *optionalHandles[index] = handle ? handle.Value() : render::RenderHandle{};
        }

        // exposure fusion(51.4.4절 PP1d): 단 0 노출·가중과 결과다(Fusion일 때만).
        result.fusionLevels = chain.Value().exposureFusionLevels;
        const render::GraphTexture fusionTextures[] = {chain.Value().exposureFusionExposures,
                                                       chain.Value().exposureFusionWeights,
                                                       chain.Value().exposureFusion};
        for (usize index = 0; index < 3; ++index) {
            if (fusionTextures[index].IsNull()) {
                continue;
            }

            auto handle =
                graph.ExportTexture(fusionTextures[index], graphics::ResourceAccess::SrvCompute);
            exported = exported && handle;
            fusionHandles[index] = handle ? handle.Value() : render::RenderHandle{};
        }

        // 지역 노출 가시화(51.4.5절 PP1e2): 가시화 입력 LDR·Overview 칸·중간이다.
        result.visualizeTileCount = 0;
        if (rig.visualize) {
            const render::GraphTexture visualizeTextures[] = {
                !chain.Value().visualizeHdrLdr.IsNull() ? chain.Value().visualizeHdrLdr
                : chain.Value().fxaaLdr.IsNull()        ? chain.Value().tonemapLdr
                                                        : chain.Value().fxaaLdr,
                chain.Value().visualizeOverview};
            render::RenderHandle* visualizeHandles[] = {&visualizeInputHandle,
                                                        &visualizeOverviewHandle};
            for (usize index = 0; index < 2; ++index) {
                if (visualizeTextures[index].IsNull()) {
                    continue;
                }

                auto handle = graph.ExportTexture(visualizeTextures[index]);
                exported = exported && handle;
                *visualizeHandles[index] = handle ? handle.Value() : render::RenderHandle{};
            }

            result.visualizeTileCount = chain.Value().visualizeTileCount;
            for (uint32 index = 0; index < result.visualizeTileCount; ++index) {
                auto handle = graph.ExportTexture(chain.Value().visualizeTiles[index]);
                exported = exported && handle;
                visualizeTileHandles[index] = handle ? handle.Value() : render::RenderHandle{};
            }
        }

        // DOF 가시화(51.5.11절 PP2f): FXAA가 꺼지므로 입력은 늘 tone map 중간이다.
        if (rig.depthOfField != nullptr && !chain.Value().visualizeDepthOfFieldPixels.IsNull()) {
            const render::GraphTexture dofTextures[] = {chain.Value().tonemapLdr,
                                                        chain.Value().visualizeDepthOfFieldPixels};
            Check(chain.Value().fxaaLdr.IsNull(),
                  "the depth of field visualization turns FXAA off");
            for (usize index = 0; index < 2; ++index) {
                auto handle = graph.ExportTexture(dofTextures[index]);
                exported = exported && handle;
                dofHandles[index] = handle ? handle.Value() : render::RenderHandle{};
            }
        }

        // HDR 가시화(51.4.5절 PP1e3): PS 입력 LDR·PS 출력·단 출력 LDR·축소 histogram이다.
        if (rig.visualizeHdr) {
            const render::GraphTexture hdrTextures[] = {
                !chain.Value().visualizeDepthOfFieldLdr.IsNull()
                    ? chain.Value().visualizeDepthOfFieldLdr
                : chain.Value().fxaaLdr.IsNull() ? chain.Value().tonemapLdr
                                                 : chain.Value().fxaaLdr,
                chain.Value().visualizeHdrPixels, chain.Value().visualizeHdrLdr,
                chain.Value().visualizeHdrHistogram};
            for (usize index = 0; index < 4; ++index) {
                // 지역 노출 가시화가 같이 켜지면 단 출력 LDR은 그 입력으로 이미 export했다(한
                // 텍스처는 한 번만 export한다) — 그 handle을 읽는다.
                if (hdrTextures[index].IsNull() ||
                    (index == 2 && rig.visualize && !visualizeInputHandle.IsNull())) {
                    continue;
                }

                auto handle = index == 3 ? graph.ExportTexture(hdrTextures[index],
                                                               graphics::ResourceAccess::SrvCompute)
                                         : graph.ExportTexture(hdrTextures[index]);
                exported = exported && handle;
                hdrHandles[index] = handle ? handle.Value() : render::RenderHandle{};
            }
        }

        // half·quarter·eighth 장면 색(51.4.6절 PP1f3 — 있으면)이다. 처리 해상도 칸이 장면 사슬 단
        // 0이다(사슬이 없어도 있으면 읽는다).
        Check(chain.Value().processingSceneColor.IsNull() ||
                  (chain.Value().processingSize ==
                   render::PostDownscaledSize(IntVec2(scene.viewMinX, scene.viewMinY),
                                              IntVec2(scene.viewWidth, scene.viewHeight),
                                              processingExponent)),
              "the post chain reports the processing resolution size");
        const render::GraphTexture lowResTextures[3] = {chain.Value().halfResSceneColor,
                                                        chain.Value().quarterResSceneColor,
                                                        chain.Value().eighthResSceneColor};
        for (uint32 index = 0; index < 3; ++index) {
            if (lowResTextures[index].IsNull()) {
                continue;
            }

            auto handle =
                graph.ExportTexture(lowResTextures[index], graphics::ResourceAccess::SrvCompute);
            exported = exported && handle;
            lowResHandles[index] = handle ? handle.Value() : render::RenderHandle{};
        }

        render::PostSceneChainSizes(IntVec2(scene.viewMinX, scene.viewMinY),
                                    IntVec2(scene.viewWidth, scene.viewHeight), chainSizes,
                                    processingExponent);
        for (uint32 stage = 1; stage < render::PostSceneChainStageCount; ++stage) {
            const render::GraphTexture texture = chain.Value().sceneChain[stage];
            if (texture.IsNull()) {
                continue;
            }

            auto stageHandle = graph.ExportTexture(texture, graphics::ResourceAccess::SrvCompute);
            exported = exported && stageHandle;
            chainHandles[stage] = stageHandle ? stageHandle.Value() : render::RenderHandle{};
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

    result.averageLocalExposure = 0.0f;
    if (result.ok) {
        auto texture = rig.handles.Texture(averageLocalHandle);
        float texel[4] = {};
        result.ok =
            texture && rig.device
                           .ReadTexture(texture.Value(), 0, 0,
                                        Span<uint8>(reinterpret_cast<uint8*>(texel), sizeof(texel)))
                           .IsOk();
        result.averageLocalExposure = texel[0];
        Check(result.ok, "the average local exposure texture reads back");
    }

    (void)result.grid.TryResize(0);
    if (result.ok && !gridHandle.IsNull()) {
        auto texture = rig.handles.Texture(gridHandle);
        const usize floats = static_cast<usize>(result.gridTiles.x) *
                             static_cast<usize>(result.gridTiles.y) *
                             render::LocalExposureGridDepth * 4;
        result.ok = texture && result.grid.TryResize(floats) &&
                    rig.device
                        .ReadTexture(texture.Value(), 0, 0,
                                     Span<uint8>(reinterpret_cast<uint8*>(result.grid.Data()),
                                                 floats * sizeof(float)))
                        .IsOk();
        Check(result.ok, "the local exposure grid reads back");
    } else {
        result.gridTiles = IntVec2(0, 0);
    }

    (void)result.blurred.Reset(0, 0);
    if (result.ok && !blurredHandle.IsNull()) {
        result.ok = ReadBloom(rig, blurredHandle, blurredSize, result.blurred);
        Check(result.ok, "the blurred log luminance reads back");
    }

    result.boardRead = false;
    if (result.ok && !boardHandle.IsNull()) {
        auto texture = rig.handles.Texture(boardHandle);
        uint8 bytes[render::ExposureReadbackBytes] = {};
        result.boardRead =
            texture &&
            rig.device.ReadTexture(texture.Value(), 0, 0, Span<uint8>(bytes, sizeof(bytes))).IsOk();
        result.board = render::DecodeExposureReadback(Span<const uint8>(bytes, sizeof(bytes)));
        Check(result.boardRead, "the exposure readback board reads back");
    }

    Image* fusionImages[3] = {&result.fusionExposures, &result.fusionWeights, &result.fusion};
    for (usize index = 0; index < 3; ++index) {
        (void)fusionImages[index]->Reset(0, 0);
        if (result.ok && !fusionHandles[index].IsNull()) {
            result.ok = ReadBloom(rig, fusionHandles[index],
                                  IntVec2(scene.viewWidth, scene.viewHeight), *fusionImages[index]);
            Check(result.ok, "the exposure fusion textures read back");
        }
    }

    (void)result.bloom.Reset(0, 0);
    if (result.ok && !bloomHandle.IsNull()) {
        result.ok = ReadBloom(rig, bloomHandle, bloomSize, result.bloom);
        Check(result.ok, "the bloom texture reads back");
    }

    for (uint32 index = 0; index < 3; ++index) {
        (void)result.lowRes[index].Reset(0, 0);
        if (result.ok && !lowResHandles[index].IsNull()) {
            const IntVec2 size =
                render::PostDownscaledSize(IntVec2(scene.viewMinX, scene.viewMinY),
                                           IntVec2(scene.viewWidth, scene.viewHeight), index + 1);
            result.ok = ReadBloom(rig, lowResHandles[index], size, result.lowRes[index]);
            Check(result.ok, "the half, quarter and eighth resolution scene colors read back");
        }
    }

    chainHandles[0] = lowResHandles[processingExponent - 1];
    (void)result.lastAlpha.TryResize(0);
    for (uint32 stage = 0; stage < render::PostSceneChainStageCount; ++stage) {
        (void)result.sceneChain[stage].Reset(0, 0);
        if (result.ok && !chainHandles[stage].IsNull()) {
            const bool last = stage + 1 == render::PostSceneChainStageCount;
            result.ok = ReadBloom(rig, chainHandles[stage], chainSizes[stage],
                                  result.sceneChain[stage], last ? &result.lastAlpha : nullptr);
            Check(result.ok, "the scene downsample chain reads back");
        }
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

    const IntVec2 visualizeRender(scene.viewWidth, scene.viewHeight);
    (void)result.visualizeInput.TryResize(0);
    (void)result.visualizeOverview.TryResize(0);
    if (result.ok && !visualizeInputHandle.IsNull()) {
        result.ok = ReadRgba8(rig, visualizeInputHandle, visualizeRender, result.visualizeInput);
        Check(result.ok, "the visualization input LDR reads back");
    }

    if (result.ok && !visualizeOverviewHandle.IsNull()) {
        result.ok =
            ReadRgba8(rig, visualizeOverviewHandle, visualizeRender, result.visualizeOverview);
        Check(result.ok, "the visualization overview reads back");
    }

    for (uint32 index = 0; index < render::LocalExposureOverviewMaxTiles; ++index) {
        (void)result.visualizeTiles[index].TryResize(0);
        if (result.ok && !visualizeTileHandles[index].IsNull()) {
            result.ok = ReadRgba8(rig, visualizeTileHandles[index],
                                  render::LocalExposureOverviewTileTextureSize(visualizeRender),
                                  result.visualizeTiles[index]);
            Check(result.ok, "the visualization overview tiles read back");
        }
    }

    Array<uint8>* hdrImages[] = {&result.hdrInput, &result.hdrPixels, &result.hdrLdr};
    for (usize index = 0; index < 3; ++index) {
        (void)hdrImages[index]->TryResize(0);
        const render::RenderHandle read =
            index == 2 && hdrHandles[index].IsNull() && rig.visualizeHdr && rig.visualize
                ? visualizeInputHandle
                : hdrHandles[index];
        if (result.ok && !read.IsNull()) {
            result.ok = ReadRgba8(rig, read, visualizeRender, *hdrImages[index]);
            Check(result.ok, "the HDR visualization LDR images read back");
        }
    }

    Array<uint8>* dofImages[] = {&result.dofInput, &result.dofPixels};
    for (usize index = 0; index < 2; ++index) {
        (void)dofImages[index]->TryResize(0);
        if (result.ok && !dofHandles[index].IsNull()) {
            result.ok = ReadRgba8(rig, dofHandles[index], visualizeRender, *dofImages[index]);
            Check(result.ok, "the depth of field visualization LDR images read back");
        }

        rig.Retire(dofHandles[index]);
    }

    result.hdrHistogramRead = false;
    if (result.ok && !hdrHandles[3].IsNull()) {
        auto texture = rig.handles.Texture(hdrHandles[3]);
        result.hdrHistogramRead =
            texture && rig.device
                           .ReadTexture(texture.Value(), 0, 0,
                                        Span<uint8>(reinterpret_cast<uint8*>(result.hdrHistogram),
                                                    sizeof(result.hdrHistogram)))
                           .IsOk();
        result.ok = result.hdrHistogramRead;
        Check(result.ok, "the reduced histogram reads back");
    }

    (void)result.histogramDebug.TryResize(0);
    if (result.ok && !histogramDebugHandle.IsNull()) {
        auto texture = rig.handles.Texture(histogramDebugHandle);
        const usize texels = static_cast<usize>(result.histogramDebugSize.x) *
                             static_cast<usize>(result.histogramDebugSize.y);
        result.ok =
            texture && result.histogramDebug.TryResize(texels) &&
            rig.device
                .ReadTexture(texture.Value(), 0, 0,
                             Span<uint8>(reinterpret_cast<uint8*>(result.histogramDebug.Data()),
                                         texels * sizeof(float)))
                .IsOk();
        Check(result.ok, "the histogram debug output reads back");
    }

    rig.Retire(histogramDebugHandle);

    for (const render::RenderHandle handle : hdrHandles) {
        rig.Retire(handle);
    }

    rig.Retire(visualizeInputHandle);
    rig.Retire(visualizeOverviewHandle);
    for (const render::RenderHandle handle : visualizeTileHandles) {
        rig.Retire(handle);
    }

    rig.Retire(sceneHandle);
    rig.Retire(maskHandle);
    rig.Retire(histogramHandle);
    rig.Retire(bloomHandle);
    // 단 0은 lowResHandles의 처리 해상도 칸이다(한 번만 놓는다).
    for (uint32 stage = 1; stage < render::PostSceneChainStageCount; ++stage) {
        rig.Retire(chainHandles[stage]);
    }

    for (const render::RenderHandle handle : lowResHandles) {
        rig.Retire(handle);
    }

    rig.Retire(displayHandle);
    rig.Retire(averageLocalHandle);
    rig.Retire(gridHandle);
    rig.Retire(blurredHandle);
    rig.Retire(boardHandle);
    for (const render::RenderHandle handle : fusionHandles) {
        rig.Retire(handle);
    }

    rig.Retire(rig.previousExposure);
    rig.previousExposure = exposureHandle;
}

// 알 수 없는 노출 방식 값이면 AddPostChainPasses가 InvalidArgument다(51.4.2절 PP1b2 — 그래프에
// pass를 더하기 전에 거부한다).
void CheckUnknownExposureMethod(Rig& rig) noexcept {
    const SceneDesc& scene = BandsScene;
    const render::RenderHandle sceneHandle = CreateScene(rig, scene, 1.0);
    if (sceneHandle.IsNull()) {
        Check(false, "the synthetic scene color is created");
        return;
    }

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
        render::PostSettings settings;
        settings.antiAliasing = render::AntiAliasingMethod::None;
        settings.exposureMethod = static_cast<render::AutoExposureMethod>(
            static_cast<uint32>(render::LastAutoExposureMethod) + 1);
        render::PostChainInputs inputs;
        inputs.sceneColor = sceneColor ? sceneColor.Value() : render::GraphTexture{};
        inputs.sceneColorExtent =
            IntVec2(static_cast<int32>(scene.width), static_cast<int32>(scene.height));
        inputs.viewRectMin = IntVec2(scene.viewMinX, scene.viewMinY);
        inputs.renderSize = IntVec2(scene.viewWidth, scene.viewHeight);
        inputs.outputRectMin = inputs.viewRectMin;
        inputs.settings = &settings;
        inputs.preExposure = PreExposure;
        inputs.deltaTime = ShortFrame;
        inputs.outputTexture = output ? output.Value() : render::GraphTexture{};
        auto chain = render::AddPostChainPasses(graph, rig.cache, rig.post, inputs);
        Check(!chain && chain.Error() == ErrorCode::InvalidArgument,
              "an unknown exposure method is rejected (InvalidArgument)");
    }

    rig.Retire(sceneHandle);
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

render::EyeAdaptationResult
HistogramStep(const FrameResult& frame, const double (&reference)[render::PostHistogramBucketCount],
              const render::EyeAdaptationParameters& parameters, double previousScale,
              float deltaTime, bool force, const render::PostSettings* settings) noexcept;

// histogram 합과 CPU 참조의 bucket 대조, 그 평균의 노출 한 걸음을 돌려준다.
// mask가 있으면 histogram 가중에 곱하고, settings에 보정 커브가 있으면 그 배율을 곱한다(51.4.2절
// PP1b3).
render::EyeAdaptationResult ExpectedStep(const FrameResult& frame, const SceneDesc& scene,
                                         double scale,
                                         const render::EyeAdaptationParameters& parameters,
                                         double previousScale, float deltaTime, bool force,
                                         const render::ExposureMeterMask& mask = {},
                                         const render::PostSettings* settings = nullptr) noexcept {
    double reference[render::PostHistogramBucketCount];
    ReferenceHistogram(scene, scale, parameters, mask, reference);
    return HistogramStep(frame, reference, parameters, previousScale, deltaTime, force, settings);
}

// 처리 해상도 프레임(51.4.6절 PP1f3)의 histogram 노출 한 걸음이다. histogram 입력은 GPU 처리
// 해상도 장면 색 readback이다(그 값 = CPU는 CheckLowRes가 본다 — 축소마다 half 반올림이 장치에
// 따라 한 ulp씩 달라 CPU 영상의 bucket 경계 몫이 10⁻⁴를 넘는다, batch543).
render::EyeAdaptationResult
ExpectedProcessingStep(const FrameResult& frame, const SceneDesc& scene, double scale,
                       const render::EyeAdaptationParameters& parameters, double previousScale,
                       float deltaTime, bool force, Allocator& allocator) noexcept {
    (void)scene;
    (void)scale;
    (void)allocator;
    double reference[render::PostHistogramBucketCount] = {};
    const Image& processing = frame.lowRes[frame.processing.Exponent() - 1];
    const bool built = processing.width > 0;
    Check(built, "the GPU processing resolution scene color is read back");
    if (built) {
        ReferenceHistogramFromImage(processing, parameters, {}, reference);
    }

    return HistogramStep(frame, reference, parameters, previousScale, deltaTime, force, nullptr);
}

// histogram 합과 CPU 참조의 bucket 대조, 그 평균의 노출 한 걸음이다.
render::EyeAdaptationResult
HistogramStep(const FrameResult& frame, const double (&reference)[render::PostHistogramBucketCount],
              const render::EyeAdaptationParameters& parameters, double previousScale,
              float deltaTime, bool force, const render::PostSettings* settings) noexcept {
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
    const double curve = settings != nullptr ? CurveFactor(*settings, average, parameters) : 1.0;
    return render::EyeAdaptationStep(average, previousScale, deltaTime, force, parameters, curve);
}

// 장면 사슬 단의 허용 차(half 두 ulp 상대 + 0 근처 절대)다 — GPU는 float, CPU는 double로 같은
// 식을 계산한 뒤 둘 다 half로 반올림한다.
constexpr double SceneChainRelativeTolerance = 2.0 / 1024.0;
constexpr double SceneChainAbsoluteTolerance = 1.0e-6;

// GPU 처리 해상도 장면 색·장면 사슬 = CPU 축소(51.4.2절 PP1b1·51.4.6절 PP1f3 — 프레임의 처리
// 해상도·축소 품질)다. chained면 사슬 6단이 다 있어야 하고, 아니면 사슬 단 1부터는 없어야 한다.
void CheckSceneChain(const FrameResult& frame, const SceneDesc& scene, double scale, bool chained,
                     Allocator& allocator, const char* what) noexcept {
    Image levels[3] = {Image(allocator), Image(allocator), Image(allocator)};
    Image expected(allocator);
    Image next(allocator);
    const uint32 exponent = frame.processing.Exponent();
    const bool chainHigh = frame.processing.chainQuality == render::BloomDownsampleMode::High;
    IntVec2 sizes[render::PostSceneChainStageCount];
    render::PostSceneChainSizes(IntVec2(scene.viewMinX, scene.viewMinY),
                                IntVec2(scene.viewWidth, scene.viewHeight), sizes, exponent);
    const bool built = BuildLowResImages(scene, scale, frame.processing, allocator, levels) &&
                       expected.CopyFrom(levels[exponent - 1]);
    Check(built, "the CPU scene downsample chain is built");
    if (!built) {
        return;
    }

    uint32 bad = 0;
    uint32 stages = 0;
    for (uint32 stage = 0; stage < render::PostSceneChainStageCount; ++stage) {
        const Image& got = frame.sceneChain[stage];
        if (stage > 0) {
            if (!next.Reset(sizes[stage].x, sizes[stage].y)) {
                Check(false, "the CPU scene downsample chain is built");
                return;
            }

            // 단 k는 GPU 단 k − 1에서 줄인다(단마다 따로 — half 반올림 차가 쌓이지 않게, batch543).
            const Image& previous =
                frame.sceneChain[stage - 1].width > 0 ? frame.sceneChain[stage - 1] : expected;
            DownsampleStageMode(previous, 0, 0, previous.width, previous.height, chainHigh, next);
            if (!expected.CopyFrom(next)) {
                Check(false, "the CPU scene downsample chain is built");
                return;
            }
        }

        if (got.width == 0) {
            continue;
        }

        ++stages;
        if (got.width != expected.width || got.height != expected.height) {
            printf("    %s stage %u: GPU %dx%d CPU %dx%d\n", what, stage, got.width, got.height,
                   expected.width, expected.height);
            ++bad;
            continue;
        }

        for (usize index = 0; index < expected.values.Size(); ++index) {
            const double want = expected.values[index];
            const double diff = math::Abs(got.values[index] - want);
            if (diff >
                SceneChainRelativeTolerance * math::Abs(want) + SceneChainAbsoluteTolerance) {
                if (bad == 0) {
                    printf("    %s stage %u value %llu: GPU %.6g CPU %.6g\n", what, stage,
                           static_cast<unsigned long long>(index), got.values[index], want);
                }

                ++bad;
            }
        }
    }

    const uint32 wanted = chained ? render::PostSceneChainStageCount : 1u;
    if (stages != wanted) {
        printf("    %s: %u stages read, %u expected\n", what, stages, wanted);
    }

    Check(bad == 0 && stages == wanted, what);
}

// GPU half·quarter·eighth 장면 색 = CPU(51.4.6절 PP1f3 — 처리 해상도 지수까지 다 있어야 하고 그
// 아래는 없어야 한다)다.
void CheckLowRes(const FrameResult& frame, const SceneDesc& scene, double scale,
                 Allocator& allocator, const char* what) noexcept {
    Image levels[3] = {Image(allocator), Image(allocator), Image(allocator)};
    const bool built = BuildLowResImages(scene, scale, frame.processing, allocator, levels);
    Check(built, "the CPU half, quarter and eighth resolution scene colors are built");
    uint32 bad = 0;
    const bool high = frame.processing.quality == render::BloomDownsampleMode::High;
    Image fromGpu(allocator);
    for (uint32 index = 0; built && index < 3; ++index) {
        const Image& got = frame.lowRes[index];
        // 1/4·1/8은 GPU 앞 단에서 줄인다(단마다 따로 — batch543, half 반올림 차가 쌓이지 않게).
        const Image& previous = index > 0 ? frame.lowRes[index - 1] : got;
        const bool chained = index > 0 && previous.width > 0 && levels[index].width > 0 &&
                             fromGpu.Reset(levels[index].width, levels[index].height);
        if (chained) {
            DownsampleStageMode(previous, 0, 0, previous.width, previous.height, high, fromGpu);
        }

        const Image& want = chained ? fromGpu : levels[index];
        if (got.width != want.width || got.height != want.height) {
            printf("    %s level %u: GPU %dx%d CPU %dx%d\n", what, index + 1, got.width, got.height,
                   want.width, want.height);
            ++bad;
            continue;
        }

        for (usize value = 0; value < want.values.Size(); ++value) {
            const double expected = want.values[value];
            if (math::Abs(got.values[value] - expected) >
                SceneChainRelativeTolerance * math::Abs(expected) + SceneChainAbsoluteTolerance) {
                if (bad == 0) {
                    printf("    %s level %u value %llu: GPU %.6g CPU %.6g\n", what, index + 1,
                           static_cast<unsigned long long>(value), got.values[value], expected);
                }

                ++bad;
            }
        }
    }

    Check(built && bad == 0, what);
}

// Basic 노출 알파의 허용 차(절대 — half 사슬 반올림 다섯 번, log 휘도 0.03 stop 안)다.
constexpr double BasicAlphaTolerance = 1.0e-3;

// CPU Basic 노출 알파 사슬(51.4.2절 PP1b2)이다: half-res 장면 색 → 사슬 단 1(넷 평균)에서 log 휘도
// 알파(half)를 만들고, 단 2부터 같은 넷 평균(DownsampleStage — 세 채널에 같은 알파)으로 줄인다.
// GPU는 단 1 색을 half로 반올림하기 전에 알파를 계산한다(차는 BasicAlphaTolerance 안). 결과는 사슬
// 마지막 단이다. 단 0은 처리 해상도 장면 색, 단 1부터는 사슬 품질 갈래다(51.4.6절 PP1f3).
bool ReferenceBasicAlpha(const SceneDesc& scene, double scale,
                         const render::EyeAdaptationParameters& parameters, Allocator& allocator,
                         Image& out, const Processing& processing = {}) noexcept {
    Image levels[3] = {Image(allocator), Image(allocator), Image(allocator)};
    Image stage(allocator);
    Image next(allocator);
    const bool chainHigh = processing.chainQuality == render::BloomDownsampleMode::High;
    IntVec2 sizes[render::PostSceneChainStageCount];
    render::PostSceneChainSizes(IntVec2(scene.viewMinX, scene.viewMinY),
                                IntVec2(scene.viewWidth, scene.viewHeight), sizes,
                                processing.Exponent());
    if (!BuildLowResImages(scene, scale, processing, allocator, levels) ||
        !stage.Reset(sizes[1].x, sizes[1].y)) {
        return false;
    }

    const Image& half = levels[processing.Exponent() - 1];
    DownsampleStageMode(half, 0, 0, half.width, half.height, chainHigh, stage);
    for (int32 y = 0; y < stage.height; ++y) {
        for (int32 x = 0; x < stage.width; ++x) {
            double luminance = 0.0;
            for (uint32 channel = 0; channel < 3; ++channel) {
                luminance +=
                    stage.At(x, y, channel) / PreExposure * parameters.luminanceWeights[channel];
            }

            const double alpha = RoundHalf(render::BasicLogLuminanceAlpha(
                math::Max(luminance, parameters.luminanceMin), parameters));
            for (uint32 channel = 0; channel < 3; ++channel) {
                stage.At(x, y, channel) = alpha;
            }
        }
    }

    for (uint32 index = 2; index < render::PostSceneChainStageCount; ++index) {
        if (!next.Reset(sizes[index].x, sizes[index].y)) {
            return false;
        }

        DownsampleStageMode(stage, 0, 0, stage.width, stage.height, chainHigh, next, false);
        if (!stage.CopyFrom(next)) {
            return false;
        }
    }

    return out.CopyFrom(stage);
}

// GPU 사슬 마지막 단 알파 = CPU 알파 사슬을 보고, GPU 알파로 낸 Basic 평균(CS와 같은 입력)의 노출
// 한 걸음을 돌려준다.
render::EyeAdaptationResult
ExpectedBasicStep(const FrameResult& frame, const SceneDesc& scene, double scale,
                  const render::EyeAdaptationParameters& parameters, double previousScale,
                  float deltaTime, bool force, Allocator& allocator,
                  const render::ExposureMeterMask& mask = {},
                  const render::PostSettings* settings = nullptr) noexcept {
    const Image& last = frame.sceneChain[render::PostSceneChainStageCount - 1];
    Image expected(allocator);
    const bool built =
        ReferenceBasicAlpha(scene, scale, parameters, allocator, expected, frame.processing);
    Check(built, "the CPU basic exposure alpha chain is built");
    const usize texels = static_cast<usize>(last.width) * static_cast<usize>(last.height);
    const bool sized = built && last.width == expected.width && last.height == expected.height &&
                       frame.lastAlpha.Size() == texels && texels != 0;
    uint32 bad = 0;
    for (usize index = 0; sized && index < texels; ++index) {
        const double want = expected.values[index * 3];
        if (math::Abs(frame.lastAlpha[index] - want) > BasicAlphaTolerance) {
            if (bad == 0) {
                printf("    basic alpha %llu: GPU %.6g CPU %.6g\n",
                       static_cast<unsigned long long>(index), frame.lastAlpha[index], want);
            }

            ++bad;
        }
    }

    Check(sized && bad == 0,
          "the last scene chain stage alpha holds the CPU log luminance (basic exposure)");
    const double average =
        sized ? render::BasicAverageLuminance(Span<const double>(frame.lastAlpha.Data(), texels),
                                              last.width, last.height, parameters, mask)
              : 0.0;
    const double curve = settings != nullptr ? CurveFactor(*settings, average, parameters) : 1.0;
    return render::EyeAdaptationStep(average, previousScale, deltaTime, force, parameters, curve);
}

// GPU bloom = CPU bloom(픽셀마다 상대·최대값 대비 허용, 합은 에너지 허용)을 보고 CPU bloom을 낸다.
void CheckBloom(const FrameResult& frame, const SceneDesc& scene, double scale,
                const render::PostSettings& settings, Allocator& allocator, Image& expected,
                const char* what, const LocalExposureReference* localExposure = nullptr) noexcept {
    const bool built = ReferenceBloom(scene, scale, settings, frame.exposure[0], allocator,
                                      expected, localExposure, frame.processing);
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

// 마무리 단(29.8절 RS6c — FXAA·spatial upscale·sharpen·양자화 dither) 시험이다. 각 단은 GPU가
// 쓴 앞 단 LDR 중간(readback)에 CPU 식을 적용해 대조한다(단마다 따로 — 앞 단 오차가 FXAA 분기를
// 흔들지 않게). CPU 식은 셰이더와 같은 float 연산이다.
//
// LDR 중간(RGBA8Unorm — 부호화 값)의 GPU readback이다.
struct LdrImage {
    int32 width = 0;
    int32 height = 0;
    const uint8* bytes = nullptr;

    float Load(int32 x, int32 y, uint32 channel) const noexcept {
        const int32 cx = ClampIndex(x, width - 1);
        const int32 cy = ClampIndex(y, height - 1);
        return static_cast<float>(bytes[(static_cast<usize>(cy) * width + cx) * 4 + channel]) /
               255.0f;
    }
};

float FinishLerp(float a, float b, float t) noexcept {
    return a + (b - a) * t;
}

float FinishSaturate(float value) noexcept {
    return value < 0.0f ? 0.0f : (value > 1.0f ? 1.0f : value);
}

float FinishAbs(float value) noexcept {
    return value < 0.0f ? -value : value;
}

float FinishMax(float a, float b) noexcept {
    return a > b ? a : b;
}

float FinishMin(float a, float b) noexcept {
    return a < b ? a : b;
}

// PostCommon.rsh PostLoadBilinear·PostSampleClamped(텍스처 안쪽 경계로 자른 bilinear)다.
float LdrSampleClamped(const LdrImage& image, float u, float v, uint32 channel) noexcept {
    const float sizeX = static_cast<float>(image.width);
    const float sizeY = static_cast<float>(image.height);
    const float cu = math::Clamp(u, 0.5f / sizeX, (sizeX - 0.5f) / sizeX);
    const float cv = math::Clamp(v, 0.5f / sizeY, (sizeY - 0.5f) / sizeY);
    const float px = cu * sizeX - 0.5f;
    const float py = cv * sizeY - 0.5f;
    const float bx = math::Floor(px);
    const float by = math::Floor(py);
    const float fx = px - bx;
    const float fy = py - by;
    const int32 x0 = static_cast<int32>(bx);
    const int32 y0 = static_cast<int32>(by);
    const float top = FinishLerp(image.Load(x0, y0, channel), image.Load(x0 + 1, y0, channel), fx);
    const float bottom =
        FinishLerp(image.Load(x0, y0 + 1, channel), image.Load(x0 + 1, y0 + 1, channel), fx);
    return FinishLerp(top, bottom, fy);
}

// PostFxaa.rsf FxaaLumaOf(Rec.601 — 부호화 rgb)다.
constexpr float FxaaLumaR = 0.299f;
constexpr float FxaaLumaG = 0.587f;
constexpr float FxaaLumaB = 0.114f;
// UE FXAA preset 29의 끝 탐색 걸음이다(PostFxaa.rsf FxaaSteps).
constexpr float FxaaSearchSteps[] = {1.0f, 1.5f, 2.0f, 2.0f, 2.0f, 2.0f,
                                     2.0f, 2.0f, 2.0f, 2.0f, 4.0f, 8.0f};

float FxaaLoadLuma(const LdrImage& image, int32 x, int32 y) noexcept {
    return image.Load(x, y, 0) * FxaaLumaR + image.Load(x, y, 1) * FxaaLumaG +
           image.Load(x, y, 2) * FxaaLumaB;
}

float FxaaSampleLuma(const LdrImage& image, float u, float v) noexcept {
    return LdrSampleClamped(image, u, v, 0) * FxaaLumaR +
           LdrSampleClamped(image, u, v, 1) * FxaaLumaG +
           LdrSampleClamped(image, u, v, 2) * FxaaLumaB;
}

// FXAA 비교의 동점 처리다. 8 bit 두 단계 장면은 끝 탐색 표본이 정확히 gradient ÷ 4 같은 동점을
// 만들고(UE FXAA도 같다), 그 비교는 장치의 float 연산 순서(FMA 등)에 따라 갈린다. 차가
// FxaaTieEpsilon 이하인 비교는 choices의 다음 비트로 정하고 count를 센다 — 시험이 갈래를 모두 펼쳐
// GPU가 그 중 하나와 같은지 본다.
constexpr float FxaaTieEpsilon = 1.0e-5f;
constexpr uint32 MaxFxaaTies = 8;

struct FxaaTies {
    uint32 choices = 0;
    uint32 count = 0;

    bool Decide(float a, float b, bool exact) noexcept {
        if (FinishAbs(a - b) > FxaaTieEpsilon) {
            return exact;
        }

        // MaxFxaaTies 뒤의 동점은 펼치지 않고 CPU 비교 결과를 그대로 쓴다.
        const bool choice = count < MaxFxaaTies ? ((choices >> count) & 1u) != 0 : exact;
        ++count;
        return choice;
    }

    bool GreaterEqual(float a, float b) noexcept {
        return Decide(a, b, a >= b);
    }

    bool Less(float a, float b) noexcept {
        return Decide(a, b, a < b);
    }
};

// PostFxaa.rsf의 CPU 식이다(texel 하나의 부호화 결과, 자르기 전).
void CpuFxaa(const LdrImage& image, int32 x, int32 y, FxaaTies& ties, float (&out)[3]) noexcept {
    const float rcpX = 1.0f / static_cast<float>(image.width);
    const float rcpY = 1.0f / static_cast<float>(image.height);
    float posMX = (static_cast<float>(x) + 0.5f) * rcpX;
    float posMY = (static_cast<float>(y) + 0.5f) * rcpY;
    const float lumaM = FxaaLoadLuma(image, x, y);
    float lumaS = FxaaLoadLuma(image, x, y + 1);
    const float lumaE = FxaaLoadLuma(image, x + 1, y);
    float lumaN = FxaaLoadLuma(image, x, y - 1);
    const float lumaW = FxaaLoadLuma(image, x - 1, y);
    const float rangeMax =
        FinishMax(FinishMax(lumaN, lumaW), FinishMax(lumaE, FinishMax(lumaS, lumaM)));
    const float rangeMin =
        FinishMin(FinishMin(lumaN, lumaW), FinishMin(lumaE, FinishMin(lumaS, lumaM)));
    const float range = rangeMax - rangeMin;
    if (!ties.GreaterEqual(range, FinishMax(render::PostFxaaEdgeThresholdMin,
                                            rangeMax * render::PostFxaaEdgeThreshold))) {
        for (uint32 channel = 0; channel < 3; ++channel) {
            out[channel] = image.Load(x, y, channel);
        }

        return;
    }

    const float lumaNW = FxaaLoadLuma(image, x - 1, y - 1);
    const float lumaSE = FxaaLoadLuma(image, x + 1, y + 1);
    const float lumaNE = FxaaLoadLuma(image, x + 1, y - 1);
    const float lumaSW = FxaaLoadLuma(image, x - 1, y + 1);
    const float lumaNS = lumaN + lumaS;
    const float lumaWE = lumaW + lumaE;
    const float subpixRcpRange = 1.0f / range;
    const float subpixNSWE = lumaNS + lumaWE;
    const float edgeHorz1 = (-2.0f * lumaM) + lumaNS;
    const float edgeVert1 = (-2.0f * lumaM) + lumaWE;
    const float lumaNESE = lumaNE + lumaSE;
    const float lumaNWNE = lumaNW + lumaNE;
    const float edgeHorz2 = (-2.0f * lumaE) + lumaNESE;
    const float edgeVert2 = (-2.0f * lumaN) + lumaNWNE;
    const float lumaNWSW = lumaNW + lumaSW;
    const float lumaSWSE = lumaSW + lumaSE;
    const float edgeHorz4 = (FinishAbs(edgeHorz1) * 2.0f) + FinishAbs(edgeHorz2);
    const float edgeVert4 = (FinishAbs(edgeVert1) * 2.0f) + FinishAbs(edgeVert2);
    const float edgeHorz3 = (-2.0f * lumaW) + lumaNWSW;
    const float edgeVert3 = (-2.0f * lumaS) + lumaSWSE;
    const float edgeHorz = FinishAbs(edgeHorz3) + edgeHorz4;
    const float edgeVert = FinishAbs(edgeVert3) + edgeVert4;
    const float subpixNWSWNESE = lumaNWSW + lumaNESE;
    float lengthSign = rcpX;
    const bool horzSpan = ties.GreaterEqual(edgeHorz, edgeVert);
    const float subpixA = subpixNSWE * 2.0f + subpixNWSWNESE;
    if (!horzSpan) {
        lumaN = lumaW;
        lumaS = lumaE;
    } else {
        lengthSign = rcpY;
    }

    const float subpixB = (subpixA * (1.0f / 12.0f)) - lumaM;
    const float gradientN = lumaN - lumaM;
    const float gradientS = lumaS - lumaM;
    float lumaNN = lumaN + lumaM;
    const float lumaSS = lumaS + lumaM;
    const bool pairN = ties.GreaterEqual(FinishAbs(gradientN), FinishAbs(gradientS));
    const float gradient = FinishMax(FinishAbs(gradientN), FinishAbs(gradientS));
    if (pairN) {
        lengthSign = -lengthSign;
    }

    const float subpixC = FinishSaturate(FinishAbs(subpixB) * subpixRcpRange);
    float posBX = posMX;
    float posBY = posMY;
    const float offX = horzSpan ? rcpX : 0.0f;
    const float offY = horzSpan ? 0.0f : rcpY;
    if (!horzSpan) {
        posBX += lengthSign * 0.5f;
    } else {
        posBY += lengthSign * 0.5f;
    }

    float posNX = posBX - offX * FxaaSearchSteps[0];
    float posNY = posBY - offY * FxaaSearchSteps[0];
    float posPX = posBX + offX * FxaaSearchSteps[0];
    float posPY = posBY + offY * FxaaSearchSteps[0];
    const float subpixD = ((-2.0f) * subpixC) + 3.0f;
    float lumaEndN = FxaaSampleLuma(image, posNX, posNY);
    const float subpixE = subpixC * subpixC;
    float lumaEndP = FxaaSampleLuma(image, posPX, posPY);
    if (!pairN) {
        lumaNN = lumaSS;
    }

    const float gradientScaled = gradient * (1.0f / 4.0f);
    const float lumaMM = lumaM - lumaNN * 0.5f;
    const float subpixF = subpixD * subpixE;
    const bool lumaMLTZero = ties.Less(lumaMM, 0.0f);
    lumaEndN -= lumaNN * 0.5f;
    lumaEndP -= lumaNN * 0.5f;
    bool doneN = ties.GreaterEqual(FinishAbs(lumaEndN), gradientScaled);
    bool doneP = ties.GreaterEqual(FinishAbs(lumaEndP), gradientScaled);
    if (!doneN) {
        posNX -= offX * FxaaSearchSteps[1];
        posNY -= offY * FxaaSearchSteps[1];
    }

    bool doneNP = (!doneN) || (!doneP);
    if (!doneP) {
        posPX += offX * FxaaSearchSteps[1];
        posPY += offY * FxaaSearchSteps[1];
    }

    constexpr usize StepCount = sizeof(FxaaSearchSteps) / sizeof(FxaaSearchSteps[0]);
    for (usize index = 2; index < StepCount && doneNP; ++index) {
        if (!doneN) {
            lumaEndN = FxaaSampleLuma(image, posNX, posNY) - lumaNN * 0.5f;
        }

        if (!doneP) {
            lumaEndP = FxaaSampleLuma(image, posPX, posPY) - lumaNN * 0.5f;
        }

        doneN = ties.GreaterEqual(FinishAbs(lumaEndN), gradientScaled);
        doneP = ties.GreaterEqual(FinishAbs(lumaEndP), gradientScaled);
        if (!doneN) {
            posNX -= offX * FxaaSearchSteps[index];
            posNY -= offY * FxaaSearchSteps[index];
        }

        doneNP = (!doneN) || (!doneP);
        if (!doneP) {
            posPX += offX * FxaaSearchSteps[index];
            posPY += offY * FxaaSearchSteps[index];
        }
    }

    const float dstN = horzSpan ? posMX - posNX : posMY - posNY;
    const float dstP = horzSpan ? posPX - posMX : posPY - posMY;
    const bool goodSpanN = ties.Less(lumaEndN, 0.0f) != lumaMLTZero;
    const float spanLength = dstP + dstN;
    const bool goodSpanP = ties.Less(lumaEndP, 0.0f) != lumaMLTZero;
    const float spanLengthRcp = 1.0f / spanLength;
    const bool directionN = ties.Less(dstN, dstP);
    const float dstMin = FinishMin(dstN, dstP);
    const bool goodSpan = directionN ? goodSpanN : goodSpanP;
    const float subpixG = subpixF * subpixF;
    const float pixelOffset = (dstMin * (-spanLengthRcp)) + 0.5f;
    const float subpixH = subpixG * render::PostFxaaSubpix;
    const float pixelOffsetGood = goodSpan ? pixelOffset : 0.0f;
    const float pixelOffsetSubpix = FinishMax(pixelOffsetGood, subpixH);
    if (!horzSpan) {
        posMX += pixelOffsetSubpix * lengthSign;
    } else {
        posMY += pixelOffsetSubpix * lengthSign;
    }

    for (uint32 channel = 0; channel < 3; ++channel) {
        out[channel] = LdrSampleClamped(image, posMX, posMY, channel);
    }
}

// PostUpscale.rsf 필터의 CPU 식이다(출력 사각형 안 local 픽셀 하나, 자르기 전, 선명화 앞).
void CpuUpscaleFilter(const LdrImage& image, const render::PostSettings& settings,
                      IntVec2 outputSize, int32 localX, int32 localY, float (&out)[3]) noexcept {
    const render::UpscaleMethod method = settings.upscaleMethod;
    const float sizeX = static_cast<float>(image.width);
    const float sizeY = static_cast<float>(image.height);
    const float u = (static_cast<float>(localX) + 0.5f) / static_cast<float>(outputSize.x);
    const float v = (static_cast<float>(localY) + 0.5f) / static_cast<float>(outputSize.y);
    if (method == render::UpscaleMethod::Nearest) {
        const int32 x = ClampIndex(static_cast<int32>(math::Floor(u * sizeX)), image.width - 1);
        const int32 y = ClampIndex(static_cast<int32>(math::Floor(v * sizeY)), image.height - 1);
        for (uint32 channel = 0; channel < 3; ++channel) {
            out[channel] = image.Load(x, y, channel);
        }

        return;
    }

    if (method == render::UpscaleMethod::Bilinear) {
        for (uint32 channel = 0; channel < 3; ++channel) {
            out[channel] = LdrSampleClamped(image, u, v, channel);
        }

        return;
    }

    if (method != render::UpscaleMethod::CatmullRom) {
        const auto load = [&](int32 x, int32 y) noexcept {
            UpscaleColor color;
            for (uint32 channel = 0; channel < 3; ++channel) {
                color.channel[channel] = double{image.Load(x, y, channel)};
            }

            return color;
        };
        const double areaRatio = static_cast<double>(image.width) * image.height /
                                 (static_cast<double>(outputSize.x) * outputSize.y);
        const UpscaleColor color =
            UpscaleFilterReference(method, load, (localX + 0.5) * image.width / outputSize.x,
                                   (localY + 0.5) * image.height / outputSize.y,
                                   settings.upscaleSoftness * (1.0 - areaRatio));
        for (uint32 channel = 0; channel < 3; ++channel) {
            out[channel] = static_cast<float>(color.channel[channel]);
        }

        return;
    }

    // UE GetBicubic2DCatmullRomSamples(5표본, 모서리 넷을 뺀 가중).
    const float rcpX = 1.0f / sizeX;
    const float rcpY = 1.0f / sizeY;
    const float pixelX = u * sizeX;
    const float pixelY = v * sizeY;
    const float baseX = math::Floor(pixelX - 0.5f) + 1.0f;
    const float baseY = math::Floor(pixelY - 0.5f) + 1.0f;
    const float fx = pixelX - baseX;
    const float fy = pixelY - baseY;
    const float fx2 = fx * fx;
    const float fy2 = fy * fy;
    const float t0x = (0.25f * fx2 - 0.0625f) * (1.125f - 0.5f * fy2);
    const float t0y = (0.25f * fy2 - 0.0625f) * (1.125f - 0.5f * fx2);
    const float w0x = t0x - 2.0f * fx * t0x;
    const float w0y = t0y - 2.0f * fy * t0y;
    const float w3x = t0x + 2.0f * fx * t0x;
    const float w3y = t0y + 2.0f * fy * t0y;
    const float centerX = (baseX - 0.5f) * rcpX;
    const float centerY = (baseY - 0.5f) * rcpY;
    const float shiftX = ((1.25f - fx2) * fx + 0.5f) * rcpX;
    const float shiftY = ((1.25f - fy2) * fy + 0.5f) * rcpY;
    for (uint32 channel = 0; channel < 3; ++channel) {
        float color = LdrSampleClamped(image, centerX - rcpX, centerY + shiftY, channel) * w0x;
        color += LdrSampleClamped(image, centerX + 2.0f * rcpX, centerY + shiftY, channel) * w3x;
        color += LdrSampleClamped(image, centerX + shiftX, centerY + shiftY, channel) *
                 (1.0f - w0x - w3x - w0y - w3y);
        color += LdrSampleClamped(image, centerX + shiftX, centerY - rcpY, channel) * w0y;
        color += LdrSampleClamped(image, centerX + shiftX, centerY + 2.0f * rcpY, channel) * w3y;
        out[channel] = color;
    }
}

// 필터와 선명화다. 선명화는 휘도(R + 2G + B)가 이웃 출력 픽셀 넷(사각형 안으로 자름)과 다른 만큼
// 세 채널을 같이 옮긴다.
void CpuUpscale(const LdrImage& image, const render::PostSettings& settings, IntVec2 outputSize,
                int32 localX, int32 localY, float (&out)[3]) noexcept {
    CpuUpscaleFilter(image, settings, outputSize, localX, localY, out);
    if (settings.upscaleSharpening <= 0.0f) {
        return;
    }

    const auto luma = [](const float (&color)[3]) noexcept {
        return color[0] + 2.0f * color[1] + color[2];
    };
    const int32 steps[4][2] = {{-1, 0}, {1, 0}, {0, -1}, {0, 1}};
    float excess = 4.0f * luma(out);
    for (const auto& step : steps) {
        float neighbor[3];
        CpuUpscaleFilter(image, settings, outputSize,
                         ClampIndex(localX + step[0], outputSize.x - 1),
                         ClampIndex(localY + step[1], outputSize.y - 1), neighbor);
        excess -= luma(neighbor);
    }

    for (float& channel : out) {
        channel += excess * settings.upscaleSharpening * 0.25f;
    }
}

// 부호화 결과를 sRGB 표시 대상에 쓴 8 bit 값이다(셰이더가 saturate 뒤 선형으로 되돌리고 view가
// 다시 부호화한다).
int FinishEncoded8(float encoded) noexcept {
    return static_cast<int>(math::Floor(FinishSaturate(encoded) * 255.0f + 0.5f));
}

// 마무리 시험 view 하나다. outputSize가 render 크기(장면 view 크기)와 다르면 upscale이다.
struct FinishView {
    const SceneDesc* scene = nullptr;
    double scale = 1.0;
    const render::PostSettings* settings = nullptr;
    IntVec2 outputMin;
    IntVec2 outputSize;
    uint32 frameIndex = 0;
    // 장면 알파 무늬(CreateScene alphaMask)와 출력 알파 반전(PostChainInputs::alphaInvert)이다
    // (46.4절 HO1).
    bool alphaMask = false;
    bool alphaInvert = false;
    // 지역 노출 가시화와 방식(51.4.5절 PP1e2)이다.
    bool visualize = false;
    int32 visualizeMode = 0;
    // HDR 가시화(51.4.5절 PP1e3)와 gamma만 사슬(UE 최소 후처리 — PostProcessing 끔)이다.
    bool visualizeHdr = false;
    bool gammaOnly = false;
};

struct FinishViewResult {
    explicit FinishViewResult(Allocator& allocator) noexcept
        : tonemapLdr(allocator), fxaaLdr(allocator), smaaLdr(allocator), smaaEdges(allocator),
          smaaWeights(allocator), visualizeLdr(allocator), visualizeHdrLdr(allocator) {
    }

    float exposure[4] = {};
    // render 크기 RGBA8 LDR 중간이다(그 단이 마지막 pass면 빈 배열).
    Array<uint8> tonemapLdr;
    Array<uint8> fxaaLdr;
    Array<uint8> smaaLdr;
    // SMAA 중간 결과(render 크기 — RG8 가장자리, RGBA8 가중)다.
    Array<uint8> smaaEdges;
    Array<uint8> smaaWeights;
    Array<uint8> visualizeLdr;
    Array<uint8> visualizeHdrLdr;
};

struct FinishResult {
    explicit FinishResult(Allocator& allocator) noexcept
        : display(allocator), first(allocator), second(allocator) {
    }

    bool ok = false;
    IntVec2 extent;
    // 출력 텍스처(extent 크기 RGBA8 sRGB 부호화)다.
    Array<uint8> display;
    FinishViewResult first;
    FinishViewResult second;
};

bool ReadImage(Rig& rig, render::RenderHandle handle, IntVec2 size, usize texelBytes,
               Array<uint8>& out) noexcept {
    auto texture = rig.handles.Texture(handle);
    return texture &&
           out.TryResize(static_cast<usize>(size.x) * static_cast<usize>(size.y) * texelBytes) &&
           rig.device.ReadTexture(texture.Value(), 0, 0, Span<uint8>(out.Data(), out.Size()))
               .IsOk();
}

bool ReadRgba8(Rig& rig, render::RenderHandle handle, IntVec2 size, Array<uint8>& out) noexcept {
    return ReadImage(rig, handle, size, 4, out);
}

// view 하나·둘(같은 출력 텍스처 — 첫 view clear, 둘째 Load)의 사슬 한 프레임이다. 노출 이력은 없다
// (바로 목표).
void RunFinishFrame(Rig& rig, Span<const FinishView> views, IntVec2 extent,
                    FinishResult& result) noexcept {
    result.ok = false;
    result.extent = extent;
    constexpr usize MaxViews = 2;
    render::RenderHandle scenes[MaxViews];
    render::RenderHandle exposures[MaxViews];
    render::RenderHandle tonemaps[MaxViews];
    render::RenderHandle fxaas[MaxViews];
    render::RenderHandle smaas[MaxViews][3];
    render::RenderHandle visualizes[MaxViews];
    render::RenderHandle hdrVisualizes[MaxViews];
    render::RenderHandle displayHandle;
    FinishViewResult* outputs[MaxViews] = {&result.first, &result.second};
    bool ok = views.Size() >= 1 && views.Size() <= MaxViews;
    for (usize index = 0; ok && index < views.Size(); ++index) {
        scenes[index] =
            CreateScene(rig, *views[index].scene, views[index].scale, views[index].alphaMask);
        ok = !scenes[index].IsNull();
    }

    Check(ok, "the finish scene colors are created");
    if (ok) {
        auto cleared = rig.arena.Reset();
        (void)cleared;
        render::RenderGraphDesc graphDesc;
        graphDesc.device = &rig.device;
        graphDesc.handles = &rig.handles;
        graphDesc.pool = &rig.pool;
        graphDesc.arena = &rig.arena;
        graphDesc.frame = ++rig.frame;
        render::RenderGraph graph(graphDesc);
        graphics::TextureDesc outputDesc;
        outputDesc.width = static_cast<uint32>(extent.x);
        outputDesc.height = static_cast<uint32>(extent.y);
        outputDesc.format = render::RendererDisplayFormat;
        outputDesc.usage = graphics::TextureUsage::RenderTarget;
        auto output = graph.CreateTexture(outputDesc, "PostFinishDisplay");
        ok = output.IsOk();
        for (usize index = 0; ok && index < views.Size(); ++index) {
            const FinishView& view = views[index];
            auto sceneColor = graph.ImportTexture(scenes[index], "PostFinishScene");
            render::PostChainInputs inputs;
            inputs.sceneColor = sceneColor ? sceneColor.Value() : render::GraphTexture{};
            inputs.sceneColorExtent = IntVec2(static_cast<int32>(view.scene->width),
                                              static_cast<int32>(view.scene->height));
            inputs.viewRectMin = IntVec2(view.scene->viewMinX, view.scene->viewMinY);
            inputs.renderSize = IntVec2(view.scene->viewWidth, view.scene->viewHeight);
            inputs.settings = view.settings;
            inputs.preExposure = PreExposure;
            inputs.deltaTime = ShortFrame;
            inputs.forceTarget = true;
            inputs.outputTexture = output.Value();
            inputs.outputRectMin = view.outputMin;
            inputs.outputSize = view.outputSize;
            inputs.frameIndex = view.frameIndex;
            inputs.clearOutput = index == 0;
            inputs.clear = graphics::ClearColor{0.0f, 0.0f, 0.0f, 1.0f};
            inputs.alphaInvert = view.alphaInvert;
            inputs.visualizeLocalExposure = view.visualize;
            inputs.localExposureVisualizationMode = view.visualizeMode;
            inputs.visualizeHdr = view.visualizeHdr;
            inputs.gammaOnly = view.gammaOnly;
            auto chain = render::AddPostChainPasses(graph, rig.cache, rig.post, inputs);
            Check(chain.IsOk(), "the finish post chain passes are added");
            ok = chain.IsOk();
            if (!ok) {
                break;
            }

            auto exposure =
                graph.ExportTexture(chain.Value().exposure, graphics::ResourceAccess::SrvCompute);
            ok = exposure.IsOk();
            exposures[index] = exposure ? exposure.Value() : render::RenderHandle{};
            if (ok && !chain.Value().tonemapLdr.IsNull()) {
                auto exported = graph.ExportTexture(chain.Value().tonemapLdr);
                ok = exported.IsOk();
                tonemaps[index] = exported ? exported.Value() : render::RenderHandle{};
            }

            if (ok && !chain.Value().fxaaLdr.IsNull()) {
                auto exported = graph.ExportTexture(chain.Value().fxaaLdr);
                ok = exported.IsOk();
                fxaas[index] = exported ? exported.Value() : render::RenderHandle{};
            }

            const render::GraphTexture smaaTextures[] = {
                chain.Value().smaaLdr, chain.Value().smaa.edges, chain.Value().smaa.weights};
            for (usize item = 0; ok && item < 3; ++item) {
                if (!smaaTextures[item].IsNull()) {
                    auto exported = graph.ExportTexture(smaaTextures[item]);
                    ok = exported.IsOk();
                    smaas[index][item] = exported ? exported.Value() : render::RenderHandle{};
                }
            }

            if (ok && !chain.Value().visualizeLdr.IsNull()) {
                auto exported = graph.ExportTexture(chain.Value().visualizeLdr);
                ok = exported.IsOk();
                visualizes[index] = exported ? exported.Value() : render::RenderHandle{};
            }

            if (ok && !chain.Value().visualizeHdrLdr.IsNull()) {
                auto exported = graph.ExportTexture(chain.Value().visualizeHdrLdr);
                ok = exported.IsOk();
                hdrVisualizes[index] = exported ? exported.Value() : render::RenderHandle{};
            }
        }

        if (ok) {
            auto shown = graph.ExportTexture(output.Value());
            ok = shown.IsOk();
            displayHandle = shown ? shown.Value() : render::RenderHandle{};
        }

        auto executed = ok ? graph.Execute() : Result<void>::Failure(ErrorCode::InvalidArgument);
        Check(executed.IsOk(), "the finish post chain graph executes");
        if (!executed) {
            printf("    graph error: %.*s\n", static_cast<int>(graph.LastError().ByteCount()),
                   graph.LastError().Data());
        }

        ok = executed.IsOk();
    }

    Check(rig.device.WaitIdle().IsOk(), "the device finishes the finish frame");
    for (usize index = 0; ok && index < views.Size(); ++index) {
        const IntVec2 renderSize(views[index].scene->viewWidth, views[index].scene->viewHeight);
        auto exposureTexture = rig.handles.Texture(exposures[index]);
        ok = exposureTexture &&
             rig.device
                 .ReadTexture(exposureTexture.Value(), 0, 0,
                              Span<uint8>(reinterpret_cast<uint8*>(outputs[index]->exposure),
                                          sizeof(outputs[index]->exposure)))
                 .IsOk();
        outputs[index]->tonemapLdr.Clear();
        outputs[index]->fxaaLdr.Clear();
        if (ok && !tonemaps[index].IsNull()) {
            ok = ReadRgba8(rig, tonemaps[index], renderSize, outputs[index]->tonemapLdr);
        }

        if (ok && !fxaas[index].IsNull()) {
            ok = ReadRgba8(rig, fxaas[index], renderSize, outputs[index]->fxaaLdr);
        }

        Array<uint8>* const smaaOutputs[] = {&outputs[index]->smaaLdr, &outputs[index]->smaaEdges,
                                             &outputs[index]->smaaWeights};
        for (usize item = 0; item < 3; ++item) {
            smaaOutputs[item]->Clear();
            if (ok && !smaas[index][item].IsNull()) {
                ok = ReadImage(rig, smaas[index][item], renderSize, item == 1 ? 2 : 4,
                               *smaaOutputs[item]);
            }
        }

        outputs[index]->visualizeLdr.Clear();
        if (ok && !visualizes[index].IsNull()) {
            ok = ReadRgba8(rig, visualizes[index], renderSize, outputs[index]->visualizeLdr);
        }

        outputs[index]->visualizeHdrLdr.Clear();
        if (ok && !hdrVisualizes[index].IsNull()) {
            ok = ReadRgba8(rig, hdrVisualizes[index], renderSize, outputs[index]->visualizeHdrLdr);
        }
    }

    if (ok) {
        ok = ReadRgba8(rig, displayHandle, extent, result.display);
    }

    Check(ok, "the finish frame textures read back");
    result.ok = ok;
    for (usize index = 0; index < MaxViews; ++index) {
        rig.Retire(scenes[index]);
        rig.Retire(exposures[index]);
        rig.Retire(tonemaps[index]);
        rig.Retire(fxaas[index]);
        for (const render::RenderHandle handle : smaas[index]) {
            rig.Retire(handle);
        }

        rig.Retire(visualizes[index]);
        rig.Retire(hdrVisualizes[index]);
    }

    rig.Retire(displayHandle);
}

// render 40×30(버퍼 48×40, view (3, 5)), 61×45(64×48, (1, 1)), 64×48(64×48, (0, 0))이다.
constexpr SceneDesc EdgesSmallScene{48, 40, 3, 5, 40, 30, ScenePattern::Edges};
constexpr SceneDesc EdgesOddScene{64, 48, 1, 1, 61, 45, ScenePattern::Edges};
constexpr SceneDesc EdgesLargeScene{64, 48, 0, 0, 64, 48, ScenePattern::Edges};
// 색 있는 장면(53.8절 FU8)이다: 작은 view와 큰 view.
constexpr SceneDesc ColorsSmallScene{48, 40, 3, 5, 40, 30, ScenePattern::Colors};
constexpr SceneDesc ColorsLargeScene{80, 64, 2, 1, 72, 56, ScenePattern::Colors};
// 출력 텍스처의 출력 사각형 둘레 여백(clear 검정이 남는지 본다)이다.
constexpr int32 FinishMargin = 3;
// dither 켬과 끔의 차 허용(표시 허용 + dither 1/255 — 29.8절 시험 (d))이다.
constexpr int DitherTolerance = DisplayTolerance + 1;
// dither 시험의 프레임 번호다(Halton 오프셋이 0이 아니게).
constexpr uint32 DitherFrameIndex = 3;

// 마무리 시험 설정이다: 수동 노출(물리 카메라 없음)·bloom 끔·vignette 끔·dither 끔·AA 없음.
render::PostSettings FinishSettings() noexcept {
    render::PostSettings settings;
    settings.exposureMethod = render::AutoExposureMethod::Manual;
    settings.applyPhysicalCameraExposure = false;
    settings.bloomIntensity = 0.0f;
    settings.vignetteIntensity = 0.0f;
    settings.quantizationDither = false;
    settings.antiAliasing = render::AntiAliasingMethod::None;
    return settings;
}

// Edges 장면 값이 노출 뒤 EdgesDark·EdgesBright가 되는 배율이다.
double FinishScale(const render::PostSettings& settings) noexcept {
    return 1.0 / render::FixedExposureScale(render::ComputeEyeAdaptationParameters(settings));
}

bool PixelNear(const uint8* actual, const int (&expected)[3], int tolerance) noexcept {
    for (uint32 channel = 0; channel < 3; ++channel) {
        const int difference = static_cast<int>(actual[channel]) - expected[channel];
        if (difference > tolerance || -difference > tolerance) {
            return false;
        }
    }

    return true;
}

// tone map LDR 중간(GPU) = CPU tone map(부호화 값 8 bit)이다.
void CheckTonemapLdr(const ReferenceLut& lut, const FinishViewResult& view, const SceneDesc& scene,
                     double scale, const render::PostSettings& settings,
                     const char* what) noexcept {
    uint32 bad = 0;
    for (int32 y = 0; y < scene.viewHeight; ++y) {
        for (int32 x = 0; x < scene.viewWidth; ++x) {
            int expected[3];
            ExpectedDisplay(lut, scene, x + scene.viewMinX, y + scene.viewMinY, scale,
                            view.exposure[0], settings, nullptr, expected);
            const uint8* actual =
                view.tonemapLdr.Data() + (static_cast<usize>(y) * scene.viewWidth + x) * 4;
            if (!PixelNear(actual, expected, DisplayTolerance)) {
                if (bad == 0) {
                    printf("    %s pixel (%d, %d): GPU (%d, %d, %d) CPU (%d, %d, %d)\n", what, x, y,
                           actual[0], actual[1], actual[2], expected[0], expected[1], expected[2]);
                }

                ++bad;
            }
        }
    }

    Check(bad == 0, what);
}

// 출력 텍스처의 사각형(min·size)이 expected(local x, y)와 같은지다.
template <class Expected>
uint32 CountRectMismatches(const FinishResult& frame, IntVec2 min, IntVec2 size,
                           const Expected& expectedOf, const char* what) noexcept {
    uint32 bad = 0;
    for (int32 y = 0; y < size.y; ++y) {
        for (int32 x = 0; x < size.x; ++x) {
            int expected[3];
            expectedOf(x, y, expected);
            const uint8* actual =
                frame.display.Data() +
                (static_cast<usize>(y + min.y) * frame.extent.x + (x + min.x)) * 4;
            if (!PixelNear(actual, expected, DisplayTolerance)) {
                if (bad == 0) {
                    printf("    %s pixel (%d, %d): GPU (%d, %d, %d) CPU (%d, %d, %d)\n", what, x, y,
                           actual[0], actual[1], actual[2], expected[0], expected[1], expected[2]);
                }

                ++bad;
            }
        }
    }

    return bad;
}

// 출력 사각형들 밖이 clear 검정인지다.
bool OutsideIsClear(const FinishResult& frame, Span<const FinishView> views) noexcept {
    for (int32 y = 0; y < frame.extent.y; ++y) {
        for (int32 x = 0; x < frame.extent.x; ++x) {
            bool inside = false;
            for (const FinishView& view : views) {
                inside = inside || (x >= view.outputMin.x && y >= view.outputMin.y &&
                                    x < view.outputMin.x + view.outputSize.x &&
                                    y < view.outputMin.y + view.outputSize.y);
            }

            const uint8* pixel =
                frame.display.Data() + (static_cast<usize>(y) * frame.extent.x + x) * 4;
            if (!inside && (pixel[0] != 0 || pixel[1] != 0 || pixel[2] != 0)) {
                printf("    outside pixel (%d, %d) is (%d, %d, %d)\n", x, y, pixel[0], pixel[1],
                       pixel[2]);
                return false;
            }
        }
    }

    return true;
}

// 알파 무늬 판정(46.4절 HO1)이다. image(extent 폭 RGBA8)의 사각형(min·size) 픽셀마다 render x
// = (local x + 0.5) × renderWidth ÷ size.x가 왼쪽 반(< renderWidth ÷ 2 — 장면 a 0)이면 0, 오른쪽
// 반이면 255다(invert면 거꾸로, opaque면 모두 255). 경계에서 margin render 픽셀 안은 필터가
// 섞으므로 보지 않는다. 틀린 픽셀 수를 돌려준다.
struct AlphaPattern {
    IntVec2 min;
    IntVec2 size;
    int32 renderWidth = 0;
    double margin = 0.0;
    bool invert = false;
    bool opaque = false;
    // 0 이상이면 모든 픽셀의 기대 a byte다(무늬 대신).
    int constant = -1;
};

uint32 CountAlphaMismatches(const Array<uint8>& image, int32 extentWidth,
                            const AlphaPattern& pattern, const char* what) noexcept {
    const double half = static_cast<double>(pattern.renderWidth / 2);
    const double ratio = static_cast<double>(pattern.renderWidth) / pattern.size.x;
    uint32 bad = 0;
    for (int32 y = 0; y < pattern.size.y; ++y) {
        for (int32 x = 0; x < pattern.size.x; ++x) {
            const double renderX = (x + 0.5) * ratio;
            if (!pattern.opaque && math::Abs(renderX - half) < pattern.margin) {
                continue;
            }

            const bool covered = renderX < half;
            const int expected = pattern.constant >= 0
                                     ? pattern.constant
                                     : (pattern.opaque || covered == pattern.invert ? 255 : 0);
            const usize index =
                (static_cast<usize>(y + pattern.min.y) * extentWidth + (x + pattern.min.x)) * 4 + 3;
            if (index >= image.Size() || image[index] != expected) {
                if (bad == 0) {
                    printf("    %s alpha (%d, %d): GPU %d expected %d\n", what, x, y,
                           index < image.Size() ? image[index] : -1, expected);
                }

                ++bad;
            }
        }
    }

    return bad;
}

// GPU 픽셀이 CPU FXAA의 동점 갈래 중 하나와 같은지다. expected는 첫 갈래(진단 출력)다.
bool FxaaMatches(const LdrImage& image, int32 x, int32 y, const uint8* actual,
                 int (&expected)[3]) noexcept {
    uint32 limit = 1;
    for (uint32 mask = 0; mask < limit; ++mask) {
        FxaaTies ties;
        ties.choices = mask;
        float color[3];
        CpuFxaa(image, x, y, ties, color);
        int candidate[3];
        for (uint32 channel = 0; channel < 3; ++channel) {
            candidate[channel] = FinishEncoded8(color[channel]);
            if (mask == 0) {
                expected[channel] = candidate[channel];
            }
        }

        if (PixelNear(actual, candidate, DisplayTolerance)) {
            return true;
        }

        const uint32 needed = 1u << (ties.count < MaxFxaaTies ? ties.count : MaxFxaaTies);
        limit = needed > limit ? needed : limit;
    }

    return false;
}

// LDR 중간 FXAA 결과(render 크기 RGBA8) = CPU FXAA(앞 단 LDR)다.
void CheckFxaaLdr(const LdrImage& input, const Array<uint8>& output, const char* what) noexcept {
    uint32 bad = 0;
    for (int32 y = 0; y < input.height; ++y) {
        for (int32 x = 0; x < input.width; ++x) {
            int expected[3];
            const uint8* actual = output.Data() + (static_cast<usize>(y) * input.width + x) * 4;
            if (!FxaaMatches(input, x, y, actual, expected)) {
                if (bad == 0) {
                    printf("    %s pixel (%d, %d): GPU (%d, %d, %d) CPU (%d, %d, %d)\n", what, x, y,
                           actual[0], actual[1], actual[2], expected[0], expected[1], expected[2]);
                }

                ++bad;
            }
        }
    }

    Check(bad == 0, what);
}

// 출력 사각형 = CPU FXAA(GPU tone map LDR 중간)다(upscale 없음).
void CheckFxaaDisplay(const FinishResult& frame, const FinishView& view,
                      const FinishViewResult& result, const char* what) noexcept {
    const LdrImage ldr{view.scene->viewWidth, view.scene->viewHeight, result.tonemapLdr.Data()};
    uint32 bad = 0;
    for (int32 y = 0; y < view.outputSize.y; ++y) {
        for (int32 x = 0; x < view.outputSize.x; ++x) {
            int expected[3];
            const uint8* actual =
                frame.display.Data() +
                (static_cast<usize>(y + view.outputMin.y) * frame.extent.x + x + view.outputMin.x) *
                    4;
            if (!FxaaMatches(ldr, x, y, actual, expected)) {
                if (bad == 0) {
                    printf("    %s pixel (%d, %d): GPU (%d, %d, %d) CPU (%d, %d, %d)\n", what, x, y,
                           actual[0], actual[1], actual[2], expected[0], expected[1], expected[2]);
                }

                ++bad;
            }
        }
    }

    Check(bad == 0, what);
}

// 출력 사각형 = CPU upscale(GPU 앞 단 LDR 중간)이다.
void CheckUpscaleDisplay(const FinishResult& frame, const FinishView& view,
                         const Array<uint8>& input, const char* what) noexcept {
    const LdrImage ldr{view.scene->viewWidth, view.scene->viewHeight, input.Data()};
    const uint32 bad = CountRectMismatches(
        frame, view.outputMin, view.outputSize,
        [&](int32 x, int32 y, int (&expected)[3]) noexcept {
            float color[3];
            CpuUpscale(ldr, *view.settings, view.outputSize, x, y, color);
            for (uint32 channel = 0; channel < 3; ++channel) {
                expected[channel] = FinishEncoded8(color[channel]);
            }
        },
        what);
    Check(bad == 0, what);
}

// SMAA 가장자리의 CPU 식이다(두 색의 차 — 휘도 차 또는 채널 차의 최댓값). 값은 장면 색 그대로다.
double SmaaSceneDelta(const SceneDesc& scene, double scale, bool luma, IntVec2 a,
                      IntVec2 b) noexcept {
    constexpr double Weights[3] = {0.2126, 0.7152, 0.0722};
    double lumaDelta = 0.0;
    double largest = 0.0;
    for (uint32 channel = 0; channel < 3; ++channel) {
        const auto load = [&](IntVec2 texel) noexcept {
            return SceneChannelTexel(
                scene, scene.viewMinX + ClampIndex(texel.x, scene.viewWidth - 1),
                scene.viewMinY + ClampIndex(texel.y, scene.viewHeight - 1), scale, channel);
        };
        const double delta = load(a) - load(b);
        lumaDelta += delta * Weights[channel];
        largest = math::Max(largest, math::Abs(delta));
    }

    return luma ? math::Abs(lumaDelta) : largest;
}

// 왼쪽(axis (1, 0))이나 위(axis (0, 1)) 가장자리다. 이웃의 가장 큰 차의 절반보다 약하면 버린다.
bool SmaaSceneEdge(const SceneDesc& scene, double scale, const render::PostSmaaSettings& settings,
                   IntVec2 at, IntVec2 axis) noexcept {
    const bool luma = settings.edgeMode == render::SmaaEdgeMode::Luma;
    const double threshold = double{render::MakeSmaaPreset(settings.quality).threshold};
    const auto delta = [&](IntVec2 a, IntVec2 b) noexcept {
        return SmaaSceneDelta(scene, scale, luma, a, b);
    };
    const IntVec2 previous = at - axis;
    const double own = delta(at, previous);
    if (own < threshold) {
        return false;
    }

    double largest = 0.0;
    const IntVec2 axes[] = {IntVec2(1, 0), IntVec2(0, 1)};
    for (const IntVec2 step : axes) {
        const IntVec2 before = at - step;
        largest = math::Max(largest, delta(at, before));
        largest = math::Max(largest, delta(at, at + step));
        largest = math::Max(largest, delta(luma ? before : at, before - step));
    }

    return 2.0 * own >= largest;
}

// SMAA 세 pass를 본다: 가장자리 = CPU(장면 색), 가중 = 참조(GPU 가장자리) ±1/255, 색 = CPU 섞기(GPU
// 가중·tone map LDR)다.
void CheckSmaa(const FinishView& view, const FinishViewResult& result, const Array<uint8>& shown,
               Span<const uint8> area, const char* what) noexcept {
    const SceneDesc& scene = *view.scene;
    const render::PostSmaaSettings& settings = view.settings->smaa;
    const IntVec2 size(scene.viewWidth, scene.viewHeight);
    const usize texels = static_cast<usize>(size.x) * static_cast<usize>(size.y);
    const bool complete = result.smaaEdges.Size() == texels * 2 &&
                          result.smaaWeights.Size() == texels * 4 &&
                          result.tonemapLdr.Size() == texels * 4 && shown.Size() == texels * 4;
    Check(complete, "the SMAA edges, weights and colors read back");
    if (!complete) {
        return;
    }

    const render::SmaaPreset preset = render::MakeSmaaPreset(settings.quality);
    const SmaaEdgeMap edges{size.x, size.y, result.smaaEdges.Data()};
    const LdrImage ldr{size.x, size.y, result.tonemapLdr.Data()};
    const auto weightAt = [&](int32 x, int32 y, uint32 channel) noexcept {
        const usize texel = static_cast<usize>(ClampIndex(y, size.y - 1)) * size.x +
                            static_cast<usize>(ClampIndex(x, size.x - 1));
        return result.smaaWeights[texel * 4 + channel] / 255.0;
    };
    uint32 edgeCount = 0;
    uint32 blendedCount = 0;
    uint32 badEdges = 0;
    uint32 badWeights = 0;
    uint32 badColors = 0;
    for (int32 y = 0; y < size.y; ++y) {
        for (int32 x = 0; x < size.x; ++x) {
            const usize texel = static_cast<usize>(y) * size.x + x;
            const bool left =
                SmaaSceneEdge(scene, view.scale, settings, IntVec2(x, y), IntVec2(1, 0));
            const bool top =
                SmaaSceneEdge(scene, view.scale, settings, IntVec2(x, y), IntVec2(0, 1));
            edgeCount += (left ? 1u : 0u) + (top ? 1u : 0u);
            const uint8* edge = result.smaaEdges.Data() + texel * 2;
            if ((edge[0] != (left ? 255 : 0) || edge[1] != (top ? 255 : 0)) && badEdges++ == 0) {
                printf("    %s edge (%d, %d): GPU (%d, %d) CPU (%d, %d)\n", what, x, y, edge[0],
                       edge[1], left ? 255 : 0, top ? 255 : 0);
            }

            double weights[4];
            SmaaReferenceWeights(edges, preset, area, x, y, weights);
            bool weightsMatch = true;
            for (uint32 channel = 0; channel < 4; ++channel) {
                const double difference =
                    weightAt(x, y, channel) - math::Min(weights[channel], 1.0);
                weightsMatch = weightsMatch && math::Abs(difference) <= 1.01 / 255.0;
            }

            if (!weightsMatch && badWeights++ == 0) {
                printf("    %s weights (%d, %d): GPU (%.4f, %.4f, %.4f, %.4f) CPU (%.4f, %.4f, "
                       "%.4f, %.4f)\n",
                       what, x, y, weightAt(x, y, 0), weightAt(x, y, 1), weightAt(x, y, 2),
                       weightAt(x, y, 3), weights[0], weights[1], weights[2], weights[3]);
            }

            // 왼쪽·위는 제 몫, 오른쪽·아래는 그 이웃이 이 화소와 섞이는 몫이다.
            const double toRight = weightAt(x + 1, y, 3);
            const double toBottom = weightAt(x, y + 1, 1);
            const double toLeft = weightAt(x, y, 2);
            const double toTop = weightAt(x, y, 0);
            const bool horizontal = math::Max(toRight, toLeft) > math::Max(toBottom, toTop);
            const double ahead = horizontal ? toRight : toBottom;
            const double behind = horizontal ? toLeft : toTop;
            const int32 stepX = horizontal ? 1 : 0;
            const int32 stepY = horizontal ? 0 : 1;
            blendedCount += ahead + behind > 0.0 ? 1u : 0u;
            int expected[3];
            for (uint32 channel = 0; channel < 3; ++channel) {
                const double center = double{ldr.Load(x, y, channel)};
                double color = center;
                if (ahead + behind > 0.0) {
                    const double next = double{ldr.Load(x + stepX, y + stepY, channel)};
                    const double previous = double{ldr.Load(x - stepX, y - stepY, channel)};
                    color = (ahead * math::Lerp(center, next, ahead) +
                             behind * math::Lerp(center, previous, behind)) /
                            (ahead + behind);
                }

                expected[channel] = FinishEncoded8(static_cast<float>(color));
            }

            const uint8* actual = shown.Data() + texel * 4;
            if (!PixelNear(actual, expected, DisplayTolerance) && badColors++ == 0) {
                printf("    %s color (%d, %d): GPU (%d, %d, %d) CPU (%d, %d, %d)\n", what, x, y,
                       actual[0], actual[1], actual[2], expected[0], expected[1], expected[2]);
            }
        }
    }

    Check(edgeCount > 0 && blendedCount > 0, "the SMAA scene has edges and blended pixels");
    Check(badEdges == 0, "the SMAA edges equal the CPU edges of the scene color");
    Check(badWeights == 0, "the SMAA weights equal the CPU reference");
    Check(badColors == 0, "the SMAA color equals the CPU blend");
}

// 표시 대상의 view 사각형만 뽑는다.
bool CopyDisplayRect(const FinishResult& frame, const FinishView& view,
                     Array<uint8>& out) noexcept {
    const usize row = static_cast<usize>(view.outputSize.x) * 4;
    if (!out.TryResize(row * static_cast<usize>(view.outputSize.y))) {
        return false;
    }

    for (int32 y = 0; y < view.outputSize.y; ++y) {
        const usize from =
            (static_cast<usize>(y + view.outputMin.y) * frame.extent.x + view.outputMin.x) * 4;
        platform::MemoryCopy(out.Data() + row * static_cast<usize>(y), frame.display.Data() + from,
                             row);
    }

    return true;
}

// 두 RGBA8 배열의 채널 차가 tolerance 안인지 보고 바뀐 픽셀 수를 돌려준다.
uint32 CompareLdr(const Array<uint8>& left, const Array<uint8>& right, int tolerance,
                  const char* what) noexcept {
    uint32 changed = 0;
    uint32 bad = 0;
    const bool sameSize = left.Size() == right.Size();
    for (usize pixel = 0; sameSize && pixel < left.Size() / 4; ++pixel) {
        bool differs = false;
        for (uint32 channel = 0; channel < 3; ++channel) {
            const int difference = static_cast<int>(left[pixel * 4 + channel]) -
                                   static_cast<int>(right[pixel * 4 + channel]);
            differs = differs || difference != 0;
            bad += (difference > tolerance || -difference > tolerance) ? 1u : 0u;
        }

        changed += differs ? 1u : 0u;
    }

    Check(sameSize && bad == 0, what);
    return changed;
}

// 두 프레임 출력의 채널 차가 tolerance 안이고, 바뀐 픽셀 수를 돌려준다.
uint32 CompareDisplays(const FinishResult& left, const FinishResult& right, int tolerance,
                       const char* what) noexcept {
    uint32 changed = 0;
    uint32 bad = 0;
    const usize pixels = static_cast<usize>(left.extent.x) * left.extent.y;
    for (usize pixel = 0; pixel < pixels && left.display.Size() == right.display.Size(); ++pixel) {
        bool differs = false;
        for (uint32 channel = 0; channel < 3; ++channel) {
            const int difference = static_cast<int>(left.display[pixel * 4 + channel]) -
                                   static_cast<int>(right.display[pixel * 4 + channel]);
            differs = differs || difference != 0;
            if (difference > tolerance || -difference > tolerance) {
                if (bad == 0) {
                    printf("    %s pixel %zu channel %u differs by %d\n", what,
                           static_cast<size_t>(pixel), channel, difference);
                }

                ++bad;
            }
        }

        changed += differs ? 1u : 0u;
    }

    Check(bad == 0 && left.display.Size() == right.display.Size(), what);
    return changed;
}

// 노출·bloom 프레임(29.3–29.7절)의 설정이다: 마무리 단은 끈다(AA 없음, dither 끔 — 표시 색이
// CPU tone map과 바로 같다).
render::PostSettings PlainSettings() noexcept {
    render::PostSettings settings;
    settings.antiAliasing = render::AntiAliasingMethod::None;
    settings.quantizationDither = false;
    return settings;
}

void CheckDisplay(const ReferenceLut& lut, const FrameResult& frame, const SceneDesc& scene,
                  double scale, const render::PostSettings& settings, const Image* bloom,
                  const char* what,
                  const LocalExposureReference* localExposure = nullptr) noexcept {
    uint32 bad = 0;
    for (int32 y = 0; y < static_cast<int32>(scene.height); ++y) {
        for (int32 x = 0; x < static_cast<int32>(scene.width); ++x) {
            int expected[3];
            ExpectedDisplay(lut, scene, x, y, scale, frame.exposure[0], settings, bloom, expected,
                            localExposure);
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

// 가장자리 배율에 LE를 곱하는 CPU와 곱하지 않는 CPU가 어느 픽셀에서 허용 두 배보다 크게 다른가다
// (sharpen 프레임 설계 확인 — 다르면 표시 Check가 LE 곱을 가려낸다).
bool SharpenSeparatesLocalExposure(const ReferenceLut& lut, const FrameResult& frame,
                                   const SceneDesc& scene, const render::PostSettings& settings,
                                   const Image* bloom,
                                   const LocalExposureReference& reference) noexcept {
    for (int32 y = 0; y < static_cast<int32>(scene.height); ++y) {
        for (int32 x = 0; x < static_cast<int32>(scene.width); ++x) {
            int sharpened[3];
            int plain[3];
            ExpectedDisplay(lut, scene, x, y, 1.0, frame.exposure[0], settings, bloom, sharpened,
                            &reference);
            ExpectedDisplay(lut, scene, x, y, 1.0, frame.exposure[0], settings, bloom, plain,
                            &reference, false);
            const int difference = sharpened[0] - plain[0];
            if (difference > 2 * DisplayTolerance || -difference > 2 * DisplayTolerance) {
                return true;
            }
        }
    }

    return false;
}

// 지역 노출 창 프레임 설정(51.4.3절 PP1c1)이다: 대비 0.5·0.8, detail 1.5, highlight threshold
// 1·세기 0.5, middle grey +0.5 stop, highlight 대비 커브(EV −10 → 1, 20 → 2 — 평균 장면 휘도가 있을
// 때).
constexpr float WindowLastAverageSceneLuminance = 0.5f;
// sharpen 프레임 값이다(51.4.3절 PP1c2).
constexpr float WindowSharpen = 2.0f;
// sharpen 프레임의 노출 보정(f-stop — 창이 포화하지 않게)이다.
constexpr float WindowSharpenExposureBias = -4.0f;
// sharpen 프레임(14b)의 detail·highlight 대비다(PP1e1 리뷰 S2-1: detail 1.5는 밑보다 밝은 창
// 픽셀의 LE를 다시 올려 LE 곱 없는 가장자리 배율과 구별되지 않는다 — detail 1·대비 0.2면 창 LE
// ≈ 0.01–0.03).
constexpr float WindowSharpenDetailStrength = 1.0f;
constexpr float WindowSharpenHighlightContrast = 0.2f;
// 수동 + 지역 노출 프레임의 노출 보정(f-stop — PP1c2 리뷰 S2)이다.
constexpr float WindowManualExposureBias = 2.0f;
// fast blur 프레임의 blurred kernel 크기(%)다(UE UIMax 100 — ClampMax 없음).
constexpr float WindowFastBlurKernelPercent = 150.0f;

render::PostSettings WindowSettings() noexcept {
    render::PostSettings settings = PlainSettings();
    settings.localExposureHighlightContrastScale = 0.5f;
    settings.localExposureShadowContrastScale = 0.8f;
    settings.localExposureDetailStrength = 1.5f;
    settings.localExposureHighlightThreshold = 1.0f;
    settings.localExposureHighlightThresholdStrength = 0.5f;
    settings.localExposureMiddleGreyBias = 0.5f;
    render::PostCurve curve;
    curve.present = true;
    curve.keyCount = 2;
    curve.keys[0].time = -10.0f;
    curve.keys[0].value = 1.0f;
    curve.keys[1].time = 20.0f;
    curve.keys[1].value = 2.0f;
    settings.localExposureHighlightContrastCurve = curve;
    return settings;
}

render::LocalExposureParameters WindowLocal(const FrameResult& frame,
                                            const render::PostSettings& settings,
                                            const render::EyeAdaptationParameters& eye,
                                            float lastAverageSceneLuminance) noexcept {
    return render::ComputeLocalExposureParameters(
        settings, eye, IntVec2(frame.sceneChain[0].width, frame.sceneChain[0].height),
        static_cast<double>(lastAverageSceneLuminance));
}

// 프레임의 GPU grid·blurred·노출 w로 지역 노출 참조를 채운다(51.4.3절 PP1c2).
bool BuildLocalExposureReference(const FrameResult& frame, const render::PostSettings& settings,
                                 float lastAverageSceneLuminance, LocalExposureReference& out,
                                 const render::EyeAdaptationOptions& options = {}) noexcept {
    out.eye = render::ComputeEyeAdaptationParameters(settings, options);
    out.local = WindowLocal(frame, settings, out.eye, lastAverageSceneLuminance);
    out.compensation = frame.exposure[3];
    const usize texels =
        static_cast<usize>(frame.blurred.width) * static_cast<usize>(frame.blurred.height);
    if (!out.blurred.TryResize(texels)) {
        return false;
    }

    for (usize index = 0; index < texels; ++index) {
        out.blurred[index] = frame.blurred.values[index * 3];
    }

    out.textures.grid = Span<const float>(frame.grid.Data(), frame.grid.Size());
    out.textures.gridTiles = frame.gridTiles;
    out.textures.blurred = Span<const double>(out.blurred.Data(), texels);
    out.textures.blurredSize = IntVec2(frame.blurred.width, frame.blurred.height);
    return out.local.enabled && frame.grid.Size() > 0;
}

// GPU grid = CPU grid(GPU 처리 해상도 texel로 — 51.4.3절 PP1c1 허용: 칸마다 n ÷ 512·n(1 + |bias|) ÷
// (512 scale) + 상대 10⁻⁵, n = 그 칸 표본 수)다. 창(휘도 windowLuminance)이 타일 minFilledTiles개
// 이상(grid 타일 수가 더 적으면 그 수)에 걸쳐 칸이 채워지는지도 본다 — 1/4 처리 해상도에서는 창이
// 타일 하나에만 들어가 호출자가 1을 준다(51.4.6절 PP1f3 리뷰). options는 프레임의 view 노출
// 선택(휘도 가중 — 51.4.6절 PP1f2)이다.
constexpr double GridRelativeTolerance = 1.0e-5;

void CheckLocalExposureGrid(const FrameResult& frame, const render::PostSettings& settings,
                            float lastAverageSceneLuminance, Allocator& allocator, const char* what,
                            const render::EyeAdaptationOptions& options = {},
                            double windowLuminance = WindowBright,
                            uint32 minFilledTiles = 2) noexcept {
    const render::EyeAdaptationParameters eye =
        render::ComputeEyeAdaptationParameters(settings, options);
    const render::LocalExposureParameters local =
        WindowLocal(frame, settings, eye, lastAverageSceneLuminance);
    const Image& half = frame.sceneChain[0];
    const IntVec2 tiles = local.gridTiles;
    const usize cells =
        static_cast<usize>(tiles.x) * static_cast<usize>(tiles.y) * render::LocalExposureGridDepth;
    Array<double> luminance(allocator);
    Array<double> expected(allocator);
    Array<uint32> counts(allocator);
    const usize texels = static_cast<usize>(half.width) * static_cast<usize>(half.height);
    bool built = half.width > 0 && luminance.TryResize(texels) && expected.TryResize(cells * 2) &&
                 counts.TryResize(cells);
    for (usize index = 0; built && index < texels; ++index) {
        double sum = 0.0;
        for (uint32 channel = 0; channel < 3; ++channel) {
            sum += half.values[index * 3 + channel] / PreExposure * eye.luminanceWeights[channel];
        }

        luminance[index] = math::Max(sum, eye.luminanceMin);
    }

    built = built && render::BuildLocalExposureGrid(Span<const double>(luminance.Data(), texels),
                                                    IntVec2(half.width, half.height), eye,
                                                    Span<double>(expected.Data(), cells * 2),
                                                    Span<uint32>(counts.Data(), cells));
    Check(built, "the CPU local exposure grid is built");
    if (!built) {
        return;
    }

    if (!(frame.gridTiles == tiles) || frame.grid.Size() != cells * 4) {
        printf("    %s: GPU grid %dx%d (%llu floats), CPU %dx%d\n", what, frame.gridTiles.x,
               frame.gridTiles.y, static_cast<unsigned long long>(frame.grid.Size()), tiles.x,
               tiles.y);
        Check(false, what);
        return;
    }

    uint32 bad = 0;
    // 창(휘도 WindowBright) bucket 둘에 가중이 있는 타일 수다(방 바탕은 모든 타일을 채우므로 세지
    // 않는다 — PP1c1 리뷰 S2).
    uint32 filledTiles = 0;
    const double windowPosition =
        Saturate(platform::PlatformMath::Log2(windowLuminance) * eye.histogramScale +
                 eye.histogramBias) *
        static_cast<double>(render::LocalExposureGridDepth - 1);
    const uint32 windowBucket = static_cast<uint32>(math::Floor(windowPosition));
    const double unit = 1.0 / render::LocalExposurePackScale;
    for (int32 tile = 0; tile < tiles.x * tiles.y; ++tile) {
        bool filled = false;
        for (uint32 bucket = 0; bucket < render::LocalExposureGridDepth; ++bucket) {
            const usize cell = static_cast<usize>(tile) +
                               static_cast<usize>(tiles.x) * static_cast<usize>(tiles.y) * bucket;
            const double n = static_cast<double>(counts[cell]);
            const double wantLog = expected[cell * 2];
            const double wantWeight = expected[cell * 2 + 1];
            const double gotLog = frame.grid[cell * 4];
            const double gotWeight = frame.grid[cell * 4 + 1];
            const double weightAllowed =
                n * unit + GridRelativeTolerance * math::Max(1.0, math::Abs(wantWeight));
            const double logAllowed =
                n * unit * (1.0 + math::Abs(eye.histogramBias)) / eye.histogramScale +
                GridRelativeTolerance * math::Max(1.0, math::Abs(wantLog));
            const bool windowCell = bucket == windowBucket || bucket == windowBucket + 1;
            filled = filled || (windowCell && wantWeight > 0.0);
            if (math::Abs(gotWeight - wantWeight) > weightAllowed ||
                math::Abs(gotLog - wantLog) > logAllowed) {
                if (bad == 0) {
                    printf("    %s tile %d bucket %u (n %u): GPU (%.6g, %.6g) CPU (%.6g, %.6g)\n",
                           what, tile, bucket, counts[cell], gotLog, gotWeight, wantLog,
                           wantWeight);
                }

                ++bad;
            }
        }

        filledTiles += filled ? 1u : 0u;
    }

    Check(bad == 0, what);
    const uint32 tileCount = static_cast<uint32>(tiles.x * tiles.y);
    Check(filledTiles >= math::Min(minFilledTiles, tileCount),
          "the window luminance fills grid cells of the expected number of tiles");
}

// 평균 지역 노출의 허용 차다(입력은 GPU 값 그대로 — float 합·exp2 오차만, PP1c1 리뷰 S3).
constexpr double AverageLocalExposureTolerance = 5.0e-4;

// blurred log 휘도의 허용 차(half 네 ulp 상대 + 2⁻¹⁰ 절대 — log 값)다. half 저장
// 셋(log·가로·세로)마다 float → half 반올림이 장치에 따라 0 쪽 자름일 수 있어 한 ulp씩
// 쌓인다(batch531 d3d12 — 창 texel 4.0에서 3 ulp, 51.4.3절 PP1c1).
constexpr double BlurredRelativeTolerance = 4.0 / 1024.0;
constexpr double BlurredAbsoluteTolerance = 1.0 / 1024.0;

// GPU blurred = CPU(GPU 장면 사슬 1/32 단(처리 해상도 지수에 따라 4·3·2 — 51.4.6절 PP1f3) → log
// 휘도 half → mirror Gaussian 가로·세로 — 51.4.3절 PP1c1)다. options는 프레임의 view 노출 선택이다.
void CheckBlurredLogLuminance(const FrameResult& frame, const render::PostSettings& settings,
                              Allocator& allocator, const char* what,
                              const render::EyeAdaptationOptions& options = {}) noexcept {
    const render::EyeAdaptationParameters eye =
        render::ComputeEyeAdaptationParameters(settings, options);
    const Image& stage =
        frame.sceneChain[render::LocalExposureBlurredStageFor(frame.processing.Exponent())];
    const IntVec2 size(stage.width, stage.height);
    Image logImage(allocator);
    Image horizontal(allocator);
    Image vertical(allocator);
    const double radius = render::BloomBlurRadius(
        size.x, static_cast<double>(settings.localExposureBlurredLuminanceKernelSizePercent));
    const IntVec2 horizontalSize = radius >= render::PostBloomFastBlurRadius
                                       ? render::BloomDownscaledExtent(size, IntVec2(2, 1))
                                       : size;
    const bool built = size.x > 0 && logImage.Reset(size.x, size.y) &&
                       horizontal.Reset(horizontalSize.x, horizontalSize.y) &&
                       vertical.Reset(size.x, size.y);
    Check(built, "the CPU blurred log luminance is built");
    if (!built) {
        return;
    }

    for (int32 y = 0; y < size.y; ++y) {
        for (int32 x = 0; x < size.x; ++x) {
            double sum = 0.0;
            for (uint32 channel = 0; channel < 3; ++channel) {
                sum += stage.At(x, y, channel) / PreExposure * eye.luminanceWeights[channel];
            }

            logImage.At(x, y, 0) =
                RoundHalf(platform::PlatformMath::Log2(math::Max(sum, eye.luminanceMin)));
        }
    }

    render::BloomKernel kernel;
    render::ComputeBloomKernel(radius, kernel);
    const float white[3] = {1.0f, 1.0f, 1.0f};
    BlurAxis(logImage, kernel, true, size, nullptr, nullptr, horizontal, true);
    BlurAxis(horizontal, kernel, false, size, white, nullptr, vertical, true);
    if (frame.blurred.width != size.x || frame.blurred.height != size.y) {
        printf("    %s: GPU %dx%d CPU %dx%d\n", what, frame.blurred.width, frame.blurred.height,
               size.x, size.y);
        Check(false, what);
        return;
    }

    uint32 bad = 0;
    for (int32 y = 0; y < size.y; ++y) {
        for (int32 x = 0; x < size.x; ++x) {
            const double want = vertical.At(x, y, 0);
            const double got = frame.blurred.At(x, y, 0);
            if (math::Abs(got - want) >
                BlurredRelativeTolerance * math::Abs(want) + BlurredAbsoluteTolerance) {
                if (bad == 0) {
                    printf("    %s texel (%d, %d): GPU %.6g CPU %.6g\n", what, x, y, got, want);
                }

                ++bad;
            }
        }
    }

    Check(bad == 0, what);
}

// exposure fusion 시험 값이다(51.4.4절 PP1d): 프레임 18a 단 수·목표 휘도, 창 장면(320 × 200)의 단
// 수, 높은 창 장면(320 × 256)의 단 수(피라미드 배열 크기), setup 허용(half 두 ulp + 2⁻¹⁴ — float
// tone map·half 저장), 결과 허용(단 수 × 2⁻¹⁰ — 경험 값: 결과 [0, 1]의 half 저장 한 번은 2⁻¹²이지만
// 굵은 단부터 올려 더하며 bilinear 확대가 오차를 옮겨 쌓인다; batch536: 단 9(높은 텍스처)에서 창
// 계단 가장자리 29 texel이 2⁻⁸을 넘고 최대 0.0049 — 9 × 2⁻¹²보다 크다. 여유를 보려고 최대 차를 늘
// 찍는다)이다.
constexpr int32 WindowFusionLevels = 3;
constexpr float WindowFusionTarget = 0.4f;
constexpr uint32 WindowFusionMipCount = 8;
constexpr uint32 WindowTallFusionMipCount = 9;
constexpr double FusionSetupUlps = 2.0;
constexpr double FusionSetupAbsoluteTolerance = 1.0 / 16384.0;
constexpr double FusionResultTolerancePerLevel = 1.0 / 1024.0;
// half 정규 수 최소값(2⁻¹⁴)과 가수 bit 수다.
constexpr double HalfMinNormal = 1.0 / 16384.0;
constexpr double HalfMantissaBits = 10.0;

double HalfUlp(double value) noexcept {
    const double magnitude = math::Max(math::Abs(value), HalfMinNormal);
    return platform::PlatformMath::Pow(2.0, math::Floor(platform::PlatformMath::Log2(magnitude)) -
                                                HalfMantissaBits);
}

bool FusionSetupNear(double actual, double expected) noexcept {
    return math::Abs(actual - expected) <=
           FusionSetupUlps * HalfUlp(expected) + FusionSetupAbsoluteTolerance;
}

render::TonemapConstants FusionFilm(const render::PostSettings& settings) noexcept {
    render::TonemapConstants constants;
    constants.film = {settings.filmSlope, settings.filmToe, settings.filmShoulder,
                      settings.filmBlackClip};
    constants.filmWhite = {settings.filmWhiteClip, 0.0f, 0.0f, 0.0f};
    return constants;
}

// UE ExposureFusionTonemap: sqrt(FilmToneMap(휘도 회색).r)이다.
double FusionTonemap(double luminance, const render::TonemapConstants& film) noexcept {
    const double grey[3] = {luminance, luminance, luminance};
    double tone[3];
    FilmToneMapAP1(grey, film, tone);
    return platform::PlatformMath::Sqrt(tone[0]);
}

// GPU setup = CPU(장면 texel × GPU 노출 ÷ preExposure → 노출 셋 tone map·정규화 가중 — 51.4.4절
// PP1d)다.
void CheckFusionSetup(const FrameResult& frame, const SceneDesc& scene, double scale,
                      const render::PostSettings& settings, double target,
                      const char* what) noexcept {
    if (frame.fusionExposures.width != scene.viewWidth ||
        frame.fusionExposures.height != scene.viewHeight ||
        frame.fusionWeights.width != scene.viewWidth ||
        frame.fusionWeights.height != scene.viewHeight) {
        printf("    %s: GPU %dx%d CPU %dx%d\n", what, frame.fusionExposures.width,
               frame.fusionExposures.height, scene.viewWidth, scene.viewHeight);
        Check(false, what);
        return;
    }

    const render::EyeAdaptationParameters eye = render::ComputeEyeAdaptationParameters(settings);
    const render::LocalExposureParameters local = WindowLocal(frame, settings, eye, 0.0f);
    const render::TonemapConstants film = FusionFilm(settings);
    const double factors[3] = {1.0, local.highlightContrast, local.shadowContrast};
    uint32 bad = 0;
    for (int32 y = 0; y < scene.viewHeight; ++y) {
        for (int32 x = 0; x < scene.viewWidth; ++x) {
            const double color = SceneTexel(scene, scene.viewMinX + x, scene.viewMinY + y, scale) /
                                 PreExposure * frame.exposure[0];
            const double luminance = math::Max(color, eye.luminanceMin);
            double tonemapped[3];
            double weights[3];
            double sum = 0.0;
            for (uint32 index = 0; index < 3; ++index) {
                tonemapped[index] = FusionTonemap(luminance * factors[index], film);
                weights[index] = render::ExposureFusionWeight(tonemapped[index], target);
                sum += weights[index];
            }

            for (uint32 index = 0; index < 3; ++index) {
                const double gotExposure = frame.fusionExposures.At(x, y, index);
                const double gotWeight = frame.fusionWeights.At(x, y, index);
                const double wantWeight = weights[index] / sum;
                if (!FusionSetupNear(gotExposure, tonemapped[index]) ||
                    !FusionSetupNear(gotWeight, wantWeight)) {
                    if (bad == 0) {
                        printf("    %s texel (%d, %d) exposure %u: GPU %.6g/%.6g CPU %.6g/%.6g\n",
                               what, x, y, index, gotExposure, gotWeight, tonemapped[index],
                               wantWeight);
                    }

                    ++bad;
                }
            }
        }
    }

    Check(bad == 0, what);
}

// exposure fusion 단 영상 묶음이다(창 장면 단 수까지).
struct FusionPyramid {
    explicit FusionPyramid(Allocator& allocator) noexcept
        : levels{Image(allocator), Image(allocator), Image(allocator),
                 Image(allocator), Image(allocator), Image(allocator),
                 Image(allocator), Image(allocator), Image(allocator)} {
    }

    Image levels[WindowTallFusionMipCount];
};

// GPU 결과 = CPU Laplacian 섞기(GPU 단 0 노출·가중에서 고품질 넷 축소로 피라미드 — half 저장,
// 굵은 단부터 안쪽 경계 clamp bilinear — 51.4.4절 PP1d)다.
void CheckFusionBlend(const FrameResult& frame, const SceneDesc& scene, Allocator& allocator,
                      const char* what) noexcept {
    const uint32 count = frame.fusionLevels;
    IntVec2 sizes[WindowTallFusionMipCount];
    FusionPyramid exposures(allocator);
    FusionPyramid weights(allocator);
    FusionPyramid results(allocator);
    bool built = count > 0 && count <= WindowTallFusionMipCount &&
                 render::ExposureFusionChainSizes(IntVec2(scene.viewMinX, scene.viewMinY),
                                                  IntVec2(scene.viewWidth, scene.viewHeight), count,
                                                  Span<IntVec2>(sizes, WindowTallFusionMipCount)) &&
                 frame.fusion.width == scene.viewWidth && frame.fusion.height == scene.viewHeight &&
                 exposures.levels[0].CopyFrom(frame.fusionExposures) &&
                 weights.levels[0].CopyFrom(frame.fusionWeights);
    for (uint32 stage = 1; built && stage < count; ++stage) {
        FusionPyramid* pyramids[2] = {&exposures, &weights};
        for (FusionPyramid* pyramid : pyramids) {
            Image& target = pyramid->levels[stage];
            built = built && target.Reset(sizes[stage].x, sizes[stage].y);
            if (built) {
                DownsampleStage(pyramid->levels[stage - 1], 0, 0, sizes[stage - 1].x,
                                sizes[stage - 1].y, false, target);
            }
        }
    }

    for (uint32 index = count; built && index > 0; --index) {
        const uint32 stage = index - 1;
        const bool laplacian = stage + 1 < count;
        Image& result = results.levels[stage];
        built = result.Reset(sizes[stage].x, sizes[stage].y);
        for (int32 y = 0; built && y < sizes[stage].y; ++y) {
            for (int32 x = 0; x < sizes[stage].x; ++x) {
                const double u = (x + 0.5) / sizes[stage].x;
                const double v = (y + 0.5) / sizes[stage].y;
                double sum = 0.0;
                for (uint32 channel = 0; channel < 3; ++channel) {
                    sum += weights.levels[stage].At(x, y, channel);
                }

                double value = laplacian ? SampleClamped(results.levels[stage + 1], u, v, 0) : 0.0;
                for (uint32 channel = 0; channel < 3; ++channel) {
                    double exposure = exposures.levels[stage].At(x, y, channel);
                    if (laplacian) {
                        exposure -= SampleClamped(exposures.levels[stage + 1], u, v, channel);
                    }

                    value += exposure * weights.levels[stage].At(x, y, channel) / sum;
                }

                result.At(x, y, 0) = RoundHalf(math::Max(value, 0.0));
            }
        }
    }

    Check(built, "the CPU exposure fusion pyramid is built");
    if (!built) {
        return;
    }

    uint32 bad = 0;
    double worst = 0.0;
    const double tolerance = FusionResultTolerancePerLevel * count;
    for (int32 y = 0; y < scene.viewHeight; ++y) {
        for (int32 x = 0; x < scene.viewWidth; ++x) {
            const double want = results.levels[0].At(x, y, 0);
            const double got = frame.fusion.At(x, y, 0);
            worst = math::Max(worst, math::Abs(got - want));
            if (math::Abs(got - want) > tolerance) {
                if (bad == 0) {
                    printf("    %s texel (%d, %d): GPU %.6g CPU %.6g\n", what, x, y, got, want);
                }

                ++bad;
            }
        }
    }

    printf("    %s: %u of %d texels outside %.6g, largest difference %.6g\n", what, bad,
           scene.viewWidth * scene.viewHeight, tolerance, worst);
    Check(bad == 0, what);
}

// readback 판 = 노출 텍스처·평균 지역 노출 텍스처(bit 동일 — 51.4.3절 PP1c1)다.
void CheckReadbackBoard(const FrameResult& frame, const char* what) noexcept {
    bool same = frame.boardRead && platform::BitCast<uint32>(frame.board.averageLocalExposure) ==
                                       platform::BitCast<uint32>(frame.averageLocalExposure);
    for (uint32 index = 0; index < 4; ++index) {
        same = same && platform::BitCast<uint32>(frame.board.exposure[index]) ==
                           platform::BitCast<uint32>(frame.exposure[index]);
    }

    Check(same, what);
}

// 지역 노출 가시화 시험(51.4.5절 PP1e2)이다: 문턱 판정 모호 폭(float GPU·double CPU log 차이보다
// 넉넉하게 — 스펙 10⁻³), grid 유효 가중 모호 폭, 8 bit 허용(float·8 bit 왕복), grid 유효 표시의
// 초록 섞기 양(UE 0.5)이다.
constexpr double VisualizeAmbiguity = 1.0e-3;
constexpr double VisualizeWeightAmbiguity = 1.0e-5;
constexpr int VisualizeTolerance = 2;
constexpr double VisualizeValidBlend = 0.5;
// 불일치를 진단과 함께 찍는 수다.
constexpr uint32 VisualizeReportedMismatches = 8;
// 모호해서 건너뛴 픽셀의 상한(비교 대상의 1%)이다.
constexpr double VisualizeMaxSkippedFraction = 0.01;

// 가시화 CPU 참조 입력이다: 장면 텍스처(× preExposure — HDR 표본), 가시화로 켠 지역 노출 참조
// (GPU grid·blurred·노출 w), 프레임(노출·fusion readback), 가시화 입력 LDR(render 크기)이다.
struct VisualizeReference {
    explicit VisualizeReference(Allocator& allocator) noexcept : hdr(allocator), local(allocator) {
    }

    Image hdr;
    LocalExposureReference local;
    const FrameResult* frame = nullptr;
    const SceneDesc* scene = nullptr;
    bool fusion = false;
};

bool BuildVisualizeReference(const FrameResult& frame, const SceneDesc& scene,
                             const render::PostSettings& settings,
                             VisualizeReference& out) noexcept {
    if (!out.hdr.Reset(static_cast<int32>(scene.width), static_cast<int32>(scene.height))) {
        return false;
    }

    for (int32 y = 0; y < out.hdr.height; ++y) {
        for (int32 x = 0; x < out.hdr.width; ++x) {
            const double texel = SceneTexel(scene, x, y, 1.0);
            for (uint32 channel = 0; channel < 3; ++channel) {
                out.hdr.At(x, y, channel) = texel;
            }
        }
    }

    LocalExposureReference& local = out.local;
    local.eye = render::ComputeEyeAdaptationParameters(settings);
    local.local = render::ComputeLocalExposureParameters(
        settings, local.eye, IntVec2(frame.sceneChain[0].width, frame.sceneChain[0].height), 0.0,
        true);
    local.compensation = frame.exposure[3];
    const usize texels =
        static_cast<usize>(frame.blurred.width) * static_cast<usize>(frame.blurred.height);
    if (!local.blurred.TryResize(texels)) {
        return false;
    }

    for (usize index = 0; index < texels; ++index) {
        local.blurred[index] = frame.blurred.values[index * 3];
    }

    local.textures.grid = Span<const float>(frame.grid.Data(), frame.grid.Size());
    local.textures.gridTiles = frame.gridTiles;
    local.textures.blurred = Span<const double>(local.blurred.Data(), texels);
    local.textures.blurredSize = IntVec2(frame.blurred.width, frame.blurred.height);
    out.frame = &frame;
    out.scene = &scene;
    out.fusion = local.local.fusion;
    const usize ldrBytes = static_cast<usize>(scene.viewWidth) * scene.viewHeight * 4;
    return frame.visualizeInput.Size() == ldrBytes &&
           (out.fusion ? frame.fusion.width == scene.viewWidth : frame.grid.Size() > 0);
}

// RGBA8 영상(폭·높이 size)의 bilinear 표본이다(PostLoadBilinear — 값 = byte ÷ 255).
double LoadBytesBilinear(const Array<uint8>& bytes, IntVec2 size, double u, double v,
                         uint32 channel) noexcept {
    const double px = u * size.x - 0.5;
    const double py = v * size.y - 0.5;
    const double bx = math::Floor(px);
    const double by = math::Floor(py);
    const double fx = px - bx;
    const double fy = py - by;
    const int32 x0 = ClampIndex(static_cast<int32>(bx), size.x - 1);
    const int32 x1 = ClampIndex(static_cast<int32>(bx) + 1, size.x - 1);
    const int32 y0 = ClampIndex(static_cast<int32>(by), size.y - 1);
    const int32 y1 = ClampIndex(static_cast<int32>(by) + 1, size.y - 1);
    auto at = [&](int32 x, int32 y) noexcept {
        return bytes[(static_cast<usize>(y) * static_cast<usize>(size.x) + x) * 4 + channel] /
               255.0;
    };

    return math::Lerp(math::Lerp(at(x0, y0), at(x1, y0), fx),
                      math::Lerp(at(x0, y1), at(x1, y1), fx), fy);
}

int VisualizeByte(double value) noexcept {
    return static_cast<int>(math::Floor(Saturate(value) * 255.0 + 0.5));
}

// 출력 사각형(min outputMin, 크기 outputSize) 기준 픽셀 (px, py)의 기대 부호화 값이다
// (VisualizeLocalExposure.rsf와 같은 식 — double). 문턱 판정이 모호하면 거짓이다.
// 불일치 진단 값이다(Bilateral — log 휘도 + log2 노출, 밑, grid (Σ log ÷ Σ 가중, Σ 가중)).
struct VisualizeDiagnostics {
    double exposedLog = 0.0;
    double base = 0.0;
    double grid[2] = {0.0, 0.0};
};

bool ExpectedVisualizePixel(const VisualizeReference& ref,
                            render::LocalExposureVisualizationMode mode, IntVec2 outputMin,
                            IntVec2 outputSize, int32 px, int32 py, double (&out)[3],
                            VisualizeDiagnostics* diagnostics = nullptr) noexcept {
    using Mode = render::LocalExposureVisualizationMode;
    const SceneDesc& scene = *ref.scene;
    const FrameResult& frame = *ref.frame;
    const render::EyeAdaptationParameters& eye = ref.local.eye;
    const render::LocalExposureParameters& local = ref.local.local;
    const double u = (px + 0.5) / outputSize.x;
    const double v = (py + 0.5) / outputSize.y;
    const double viewportU = static_cast<double>(px) / outputSize.x;
    const double viewportV = static_cast<double>(py) / outputSize.y;
    const double exposure = frame.exposure[0];
    const double logExposure = platform::PlatformMath::Log2(exposure);
    const double hdrU = (scene.viewMinX + u * scene.viewWidth) / scene.width;
    const double hdrV = (scene.viewMinY + v * scene.viewHeight) / scene.height;
    const IntVec2 ldrSize(scene.viewWidth, scene.viewHeight);
    double hdr[3];
    double ldr[3];
    for (uint32 channel = 0; channel < 3; ++channel) {
        hdr[channel] = LoadBilinear(ref.hdr, hdrU, hdrV, channel) / PreExposure;
        ldr[channel] = LoadBytesBilinear(frame.visualizeInput, ldrSize, u, v, channel);
    }

    const double hdrLuminance = ExposureLuminanceOf(hdr, eye);
    const double luminance = math::Max(hdrLuminance, eye.luminanceMin);
    const double logLuminance = platform::PlatformMath::Log2(luminance);
    const double middleGrey = platform::PlatformMath::Log2(
        render::ExposureMiddleGrey * frame.exposure[3] * local.middleGreyCompensation);
    double base = logLuminance + logExposure;
    double localExposure = 1.0;
    double detail = 0.0;
    double exposures[3] = {0.0, 0.0, 0.0};
    double weights[3] = {0.0, 0.0, 0.0};
    if (!ref.fusion) {
        base = render::SampleBaseLogLuminance(logLuminance, exposure, viewportU, viewportV,
                                              ref.local.textures, eye, local);
        localExposure = platform::PlatformMath::Pow(
            2.0, render::CalculateLogLocalExposure(logLuminance + logExposure, base, middleGrey,
                                                   local.highlightContrast, local.shadowContrast,
                                                   local.detailStrength, local));
        detail = logLuminance + logExposure - base;
        if (diagnostics != nullptr) {
            diagnostics->exposedLog = logLuminance + logExposure;
            diagnostics->base = base;
            (void)render::SampleLocalExposureGrid(logLuminance, viewportU, viewportV,
                                                  ref.local.textures, eye, local,
                                                  diagnostics->grid);
        }
    } else {
        for (uint32 channel = 0; channel < 3; ++channel) {
            exposures[channel] = SampleClamped(frame.fusionExposures, u, v, channel);
            weights[channel] = SampleClamped(frame.fusionWeights, u, v, channel);
        }

        const double exposed = math::Max(hdrLuminance * exposure, eye.luminanceMin);
        const double tone = math::Min(SampleClamped(frame.fusion, u, v, 0), 1.0);
        const double squared[3] = {tone * tone, tone * tone, tone * tone};
        double linear[3];
        FilmToneMapInverseSrgb(squared, linear);
        localExposure = linear[0] / exposed;
    }

    double centered = base - middleGrey;
    for (double& value : out) {
        value = 0.0;
    }

    switch (mode) {
    case Mode::LocalExposure: {
        const double magnitude =
            Saturate(math::Abs(platform::PlatformMath::Log2(localExposure) / 2.0));
        const bool below = localExposure <= 1.0;
        out[0] = below ? 0.0 : magnitude;
        out[1] = below ? magnitude : 0.0;
        break;
    }
    case Mode::Thresholds: {
        if (math::Abs(centered) < VisualizeAmbiguity ||
            math::Abs(centered - local.highlightThreshold) < VisualizeAmbiguity ||
            math::Abs(centered + local.shadowThreshold) < VisualizeAmbiguity) {
            return false;
        }

        const double stripe = (outputMin.x + px + 0.5 + outputMin.y + py + 0.5) /
                              render::LocalExposureVisualizeStripePeriod;
        const bool striped = stripe - math::Floor(stripe) >= 0.5;
        const bool highlight = centered > 0.0 && centered - local.highlightThreshold > 0.0;
        const bool shadow = centered <= 0.0 && centered + local.shadowThreshold < 0.0;
        for (uint32 channel = 0; channel < 3; ++channel) {
            out[channel] = ldr[channel];
        }

        if (striped && highlight) {
            out[0] = 0.0;
            out[1] = 1.0;
            out[2] = 0.0;
        } else if (striped && shadow) {
            out[0] = 1.0;
            out[1] = 0.0;
            out[2] = 0.0;
        }

        break;
    }
    case Mode::BaseLuminance: {
        if (ref.fusion) {
            break;
        }

        const double contrast = centered > 0.0 ? local.highlightContrast : local.shadowContrast;
        const double offset = centered > 0.0
                                  ? centered - math::Max(0.0, centered - local.highlightThreshold)
                                  : centered - math::Min(0.0, centered + local.shadowThreshold);
        centered -= offset;
        const double value =
            platform::PlatformMath::Pow(2.0, middleGrey + offset + centered * contrast);
        out[0] = out[1] = out[2] = value;
        break;
    }
    case Mode::DetailLuminance:
        if (!ref.fusion) {
            out[0] = out[1] = out[2] =
                platform::PlatformMath::Pow(2.0, detail * local.detailStrength);
        }

        break;
    case Mode::ValidLookup: {
        if (ref.fusion) {
            break;
        }

        double grid[2];
        if (!render::SampleLocalExposureGrid(logLuminance, viewportU, viewportV, ref.local.textures,
                                             eye, local, grid) ||
            math::Abs(grid[1] - render::LocalExposureGridMinWeight) < VisualizeWeightAmbiguity) {
            return false;
        }

        if (grid[1] < render::LocalExposureGridMinWeight) {
            out[0] = 1.0;
        } else {
            const double green[3] = {0.0, 1.0, 0.0};
            for (uint32 channel = 0; channel < 3; ++channel) {
                out[channel] = math::Lerp(ldr[channel], green[channel], VisualizeValidBlend);
            }
        }

        break;
    }
    case Mode::FusionBase:
        if (ref.fusion) {
            out[0] = out[1] = out[2] = exposures[0];
        }

        break;
    case Mode::FusionHighlights:
        if (ref.fusion) {
            out[0] = out[1] = out[2] = exposures[1];
        }

        break;
    case Mode::FusionShadows:
        if (ref.fusion) {
            out[0] = out[1] = out[2] = exposures[2];
        }

        break;
    case Mode::FusionWeights:
        if (ref.fusion) {
            out[0] = weights[2];
            out[1] = weights[1];
            out[2] = weights[0];
        }

        break;
    case Mode::Overview:
        break;
    }

    return true;
}

// 가시화 영상(RGBA8 bytes, 폭 stride, 사각형 min rectMin·크기 size)이 CPU와 같은가다. varied면 기대
// 값이 한 가지가 아님(시험이 무늬를 가려냄)도 본다.
void CheckVisualizeImage(const VisualizeReference& ref, render::LocalExposureVisualizationMode mode,
                         const Array<uint8>& bytes, int32 stride, IntVec2 rectMin, IntVec2 size,
                         bool varied, const char* what) noexcept {
    uint32 bad = 0;
    uint32 compared = 0;
    uint32 skipped = 0;
    int first[3] = {-1, -1, -1};
    bool differs = false;
    for (int32 y = 0; y < size.y; ++y) {
        for (int32 x = 0; x < size.x; ++x) {
            double value[3];
            if (!ExpectedVisualizePixel(ref, mode, rectMin, size, x, y, value)) {
                ++skipped;
                continue;
            }

            ++compared;
            const uint8* got =
                bytes.Data() +
                (static_cast<usize>(y + rectMin.y) * static_cast<usize>(stride) + x + rectMin.x) *
                    4;
            for (uint32 channel = 0; channel < 3; ++channel) {
                const int expected = VisualizeByte(value[channel]);
                first[channel] = first[channel] < 0 ? expected : first[channel];
                differs = differs || expected - first[channel] > 2 * VisualizeTolerance ||
                          first[channel] - expected > 2 * VisualizeTolerance;
                const int difference = static_cast<int>(got[channel]) - expected;
                if (difference > VisualizeTolerance || -difference > VisualizeTolerance) {
                    if (bad < VisualizeReportedMismatches) {
                        VisualizeDiagnostics diagnostics;
                        double again[3];
                        (void)ExpectedVisualizePixel(ref, mode, rectMin, size, x, y, again,
                                                     &diagnostics);
                        printf("    %s pixel (%d, %d) channel %u: GPU %d CPU %d (exposed log %.6f "
                               "base %.6f grid %.6f weight %.6g)\n",
                               what, x, y, channel, got[channel], expected, diagnostics.exposedLog,
                               diagnostics.base, diagnostics.grid[0], diagnostics.grid[1]);
                    }

                    ++bad;
                }
            }
        }
    }

    printf("    %s: %u pixels compared, %u ambiguous skipped, %u mismatches\n", what, compared,
           skipped, bad);
    const bool fewSkipped =
        static_cast<double>(skipped) <= VisualizeMaxSkippedFraction * (compared + skipped);
    Check(bad == 0 && compared > 0 && fewSkipped && (!varied || differs), what);
}

// Overview 칸을 섞은 중간 = 가시화 입력 LDR 위에 GPU 칸을 CPU 식으로 섞은 것(UE
// AddVisualizeBufferPass — 테두리 거리·색 감쇠·알파, rgb만 SourceAlpha·InverseSourceAlpha)이다.
void CheckVisualizeOverview(const FrameResult& frame, const SceneDesc& scene, bool fusion,
                            const char* what) noexcept {
    const IntVec2 renderSize(scene.viewWidth, scene.viewHeight);
    const IntVec2 tileTexture = render::LocalExposureOverviewTileTextureSize(renderSize);
    const IntVec2 tileSize = render::VisualizeBufferTileSize(renderSize);
    render::LocalExposureOverviewTile tiles[render::LocalExposureOverviewMaxTiles];
    const uint32 count =
        render::LocalExposureOverviewTiles(fusion, Span<render::LocalExposureOverviewTile>(tiles));
    uint32 bad = 0;
    for (int32 y = 0; y < renderSize.y; ++y) {
        for (int32 x = 0; x < renderSize.x; ++x) {
            const usize at = (static_cast<usize>(y) * static_cast<usize>(renderSize.x) + x) * 4;
            double color[3];
            for (uint32 channel = 0; channel < 3; ++channel) {
                color[channel] = frame.visualizeInput[at + channel] / 255.0;
            }

            for (uint32 index = 0; index < count; ++index) {
                const int32 slot = static_cast<int32>(tiles[index].index);
                const IntVec2 tileMin((slot % render::VisualizeBufferTilesPerSide) * tileSize.x,
                                      (slot / render::VisualizeBufferTilesPerSide) * tileSize.y);
                const IntVec2 local(x - tileMin.x, y - tileMin.y);
                if (local.x < 0 || local.y < 0 || local.x >= tileSize.x || local.y >= tileSize.y) {
                    continue;
                }

                double colorScale = 0.0;
                double alpha = 0.0;
                render::VisualizeBufferBlendFactors(
                    render::VisualizeBufferBorderDistance(local, tileSize), colorScale, alpha);
                for (uint32 channel = 0; channel < 3; ++channel) {
                    const double source =
                        LoadBytesBilinear(frame.visualizeTiles[index], tileTexture,
                                          (local.x + 0.5) / tileSize.x,
                                          (local.y + 0.5) / tileSize.y, channel) *
                        colorScale;
                    color[channel] = source * alpha + color[channel] * (1.0 - alpha);
                }
            }

            for (uint32 channel = 0; channel < 3; ++channel) {
                const int difference = static_cast<int>(frame.visualizeOverview[at + channel]) -
                                       VisualizeByte(color[channel]);
                if (difference > VisualizeTolerance || -difference > VisualizeTolerance) {
                    if (bad == 0) {
                        printf("    %s pixel (%d, %d) channel %u: GPU %d CPU %d\n", what, x, y,
                               channel, frame.visualizeOverview[at + channel],
                               VisualizeByte(color[channel]));
                    }

                    ++bad;
                }
            }
        }
    }

    Check(bad == 0, what);
}

// canvas 글자 시험(51.4.5절 PP1e1)이다: 입력 LDR 무늬(RGBA8Unorm CanvasSize), 표시 출력 여백.
constexpr int32 CanvasWidth = 150;
constexpr int32 CanvasHeight = 36;
constexpr int32 CanvasDisplayMargin = 3;

uint8 CanvasInputByte(int32 x, int32 y, uint32 channel) noexcept {
    switch (channel) {
    case 0:
        return static_cast<uint8>((x * 5 + y * 3) % 256);
    case 1:
        return static_cast<uint8>((x * 11) % 256);
    case 2:
        return static_cast<uint8>((y * 13) % 256);
    default:
        return static_cast<uint8>((x * 7 + y) % 256);
    }
}

// 줄 넷과 화면 밖으로 나가는 줄 둘, 분수 색·반투명 줄 하나다(겹침 — 뒤 줄이 위, 오른쪽·왼쪽 위
// 잘림, 반투명은 그림자도 같은 a — UE ModulateColor).
void FillTestCanvas(render::PostCanvasText& canvas) noexcept {
    canvas.Clear();
    (void)canvas.AddShadowedString(2, 1, StringView("Visualize HDR 1.5"), LinearColor(1, 1, 1));
    (void)canvas.AddShadowedString(10, 14, StringView("EV100 -4.25"), LinearColor(1, 1, 0));
    (void)canvas.AddShadowedString(14, 18, StringView("%&|~"), LinearColor(0, 1, 0));
    (void)canvas.AddShadowedString(140, 26, StringView("clip"), LinearColor(1, 1, 1));
    (void)canvas.AddShadowedString(-3, -2, StringView("AB"), LinearColor(0, 0, 1));
    (void)canvas.AddShadowedString(60, 26, StringView("a=0.5"),
                                   LinearColor(0.25f, 0.6f, 1.0f, 0.5f));
}

int32 CanvasGlyphCode(const render::PostCanvasText& canvas, const render::PostCanvasLine& line,
                      int32 cell) noexcept {
    return cell >= 0 && cell < static_cast<int32>(line.count)
               ? static_cast<int32>(canvas.Chars()[line.first + static_cast<uint32>(cell)])
               : ' ';
}

// PostCanvasText.rsf와 같은 식(부호화 값 — 그림자 lerp(c, 0, s·a) 다음 글자 lerp(c, 부호화 색,
// g·a), a는 [0, 1]로 자른다)이다. 글자 값이 0·1이고 색 성분이 0·1, a = 1인 줄만 닿으면 byte가 같고
// (exact), 아니면 8 bit 반올림 하나 차이를 허용한다.
// input이 있으면 시험 무늬 대신 그 RGBA8(폭 inputWidth) 입력을 읽는다(51.4.5절 PP1e2 Overview
// 이름).
void ExpectedCanvasPixel(const render::PostCanvasText& canvas, int32 x, int32 y, int (&out)[3],
                         bool& exact, const uint8* input = nullptr, int32 inputWidth = 0) noexcept {
    double color[3];
    for (uint32 channel = 0; channel < 3; ++channel) {
        color[channel] =
            (input != nullptr
                 ? input[(static_cast<usize>(y) * static_cast<usize>(inputWidth) + x) * 4 + channel]
                 : CanvasInputByte(x, y, channel)) /
            255.0;
    }

    exact = true;
    for (const render::PostCanvasLine& line : canvas.Lines()) {
        const int32 relX = x - line.x;
        const int32 relY = y - line.y;
        if (relY < 0 || relY > render::MiniFontCharacterSize || relX < 0 ||
            relX > static_cast<int32>(line.count) * render::MiniFontCharacterSize) {
            continue;
        }

        const double alpha = Saturate(line.color.a);
        const double lineColor[3] = {line.color.r, line.color.g, line.color.b};
        const int32 shadowX = relX - 1;
        const int32 shadowCell = shadowX >= 0 ? shadowX / render::MiniFontCharacterSize : -1;
        if (render::MiniFontTexel(CanvasGlyphCode(canvas, line, shadowCell),
                                  shadowX - shadowCell * render::MiniFontCharacterSize, relY - 1)) {
            exact = exact && alpha == 1.0;
            for (double& value : color) {
                value = math::Lerp(value, 0.0, alpha);
            }
        }

        const int32 cell = relX / render::MiniFontCharacterSize;
        if (render::MiniFontTexel(CanvasGlyphCode(canvas, line, cell),
                                  relX - cell * render::MiniFontCharacterSize, relY)) {
            exact = exact && alpha == 1.0;
            for (uint32 channel = 0; channel < 3; ++channel) {
                const double encoded = EncodeSrgb(lineColor[channel]);
                exact = exact && (encoded == 0.0 || encoded == 1.0);
                color[channel] = math::Lerp(color[channel], encoded, alpha);
            }
        }
    }

    for (uint32 channel = 0; channel < 3; ++channel) {
        out[channel] = static_cast<int>(math::Floor(Saturate(color[channel]) * 255.0 + 0.5));
    }
}

// canvas 글자 pass 한 번(LDR 출력 — 알파 전파·반전, 표시 출력 — 여백 clear)을 돌려 읽는다.
bool RunCanvasFrame(Rig& rig, const render::PostCanvasText& canvas, Array<uint8>& ldr,
                    Array<uint8>& display) noexcept {
    uint8 input[CanvasWidth * CanvasHeight * 4];
    for (int32 y = 0; y < CanvasHeight; ++y) {
        for (int32 x = 0; x < CanvasWidth; ++x) {
            for (uint32 channel = 0; channel < 4; ++channel) {
                input[(y * CanvasWidth + x) * 4 + static_cast<int32>(channel)] =
                    CanvasInputByte(x, y, channel);
            }
        }
    }

    auto cleared = rig.arena.Reset();
    (void)cleared;
    render::RenderGraphDesc graphDesc;
    graphDesc.device = &rig.device;
    graphDesc.handles = &rig.handles;
    graphDesc.pool = &rig.pool;
    graphDesc.arena = &rig.arena;
    graphDesc.frame = ++rig.frame;
    render::RenderGraph graph(graphDesc);
    graphics::TextureDesc inputDesc;
    inputDesc.width = static_cast<uint32>(CanvasWidth);
    inputDesc.height = static_cast<uint32>(CanvasHeight);
    inputDesc.format = render::PostLdrFormat;
    inputDesc.usage = graphics::TextureUsage::Sampled;
    auto inputTexture = graph.CreateTexture(inputDesc, "PostCanvasTestInput");
    graphics::TextureDesc ldrDesc = inputDesc;
    ldrDesc.usage = graphics::TextureUsage::RenderTarget;
    auto ldrTexture = graph.CreateTexture(ldrDesc, "PostCanvasTestLdr");
    graphics::TextureDesc displayDesc = ldrDesc;
    displayDesc.width += CanvasDisplayMargin * 2;
    displayDesc.height += CanvasDisplayMargin * 2;
    displayDesc.format = render::RendererDisplayFormat;
    auto displayTexture = graph.CreateTexture(displayDesc, "PostCanvasTestDisplay");
    auto font = render::AddMiniFontTexture(graph);
    bool ok = inputTexture && ldrTexture && displayTexture && font &&
              graph.UploadTexture(inputTexture.Value(), 0, Span<const uint8>(input, sizeof(input)))
                  .IsOk();
    render::RenderHandle ldrHandle;
    render::RenderHandle displayHandle;
    if (ok) {
        render::PostCanvasPassInputs pass;
        pass.input = inputTexture.Value();
        pass.size = IntVec2(CanvasWidth, CanvasHeight);
        pass.output = ldrTexture.Value();
        pass.miniFont = font.Value();
        pass.alphaPropagate = true;
        pass.alphaInvert = true;
        ok = render::AddPostCanvasTextPass(graph, rig.cache, rig.post, pass, canvas).IsOk();
        pass.output = displayTexture.Value();
        pass.outputMin = IntVec2(CanvasDisplayMargin, CanvasDisplayMargin);
        pass.displayOutput = true;
        pass.load = render::GraphLoadAction::Clear;
        pass.clear = graphics::ClearColor{0.0f, 0.0f, 0.0f, 1.0f};
        pass.alphaPropagate = false;
        pass.alphaInvert = false;
        ok = ok && render::AddPostCanvasTextPass(graph, rig.cache, rig.post, pass, canvas).IsOk();
        auto ldrExport = ok ? graph.ExportTexture(ldrTexture.Value())
                            : Result<render::RenderHandle>::Failure(ErrorCode::InvalidArgument);
        auto displayExport = ok ? graph.ExportTexture(displayTexture.Value())
                                : Result<render::RenderHandle>::Failure(ErrorCode::InvalidArgument);
        ok = ldrExport && displayExport;
        ldrHandle = ldrExport ? ldrExport.Value() : render::RenderHandle{};
        displayHandle = displayExport ? displayExport.Value() : render::RenderHandle{};
    }

    auto executed = ok ? graph.Execute() : Result<void>::Failure(ErrorCode::InvalidArgument);
    if (!executed) {
        printf("    canvas graph error: %.*s\n", static_cast<int>(graph.LastError().ByteCount()),
               graph.LastError().Data());
    }

    ok = executed.IsOk();
    Check(rig.device.WaitIdle().IsOk(), "the device finishes the canvas frame");
    ok = ok && ReadRgba8(rig, ldrHandle, IntVec2(CanvasWidth, CanvasHeight), ldr) &&
         ReadRgba8(
             rig, displayHandle,
             IntVec2(CanvasWidth + CanvasDisplayMargin * 2, CanvasHeight + CanvasDisplayMargin * 2),
             display);
    rig.Retire(ldrHandle);
    rig.Retire(displayHandle);
    return ok;
}

// LDR 출력 = CPU(정수 경로는 byte 동일, 분수 색·반투명 줄은 1 — 알파 = 255 − 입력 알파: 전파·반전),
// 표시 출력 = CPU(sRGB 왕복 1, 알파 255), 여백 = clear 검정이다.
void CheckCanvasText(Rig& rig, const render::PostCanvasText& canvas, Allocator& allocator,
                     const char* what) noexcept {
    Array<uint8> ldr(allocator);
    Array<uint8> display(allocator);
    const bool ran = RunCanvasFrame(rig, canvas, ldr, display);
    Check(ran, "the canvas text frame runs and reads back");
    if (!ran) {
        return;
    }

    const int32 displayWidth = CanvasWidth + CanvasDisplayMargin * 2;
    const int32 displayHeight = CanvasHeight + CanvasDisplayMargin * 2;
    uint32 badLdr = 0;
    uint32 badDisplay = 0;
    uint32 changed = 0;
    for (int32 y = 0; y < displayHeight; ++y) {
        for (int32 x = 0; x < displayWidth; ++x) {
            const int32 localX = x - CanvasDisplayMargin;
            const int32 localY = y - CanvasDisplayMargin;
            const bool inside =
                localX >= 0 && localY >= 0 && localX < CanvasWidth && localY < CanvasHeight;
            int expected[3] = {0, 0, 0};
            bool exact = true;
            if (inside) {
                ExpectedCanvasPixel(canvas, localX, localY, expected, exact);
            }

            const int ldrTolerance = exact ? 0 : 1;

            const uint8* shown = display.Data() + (static_cast<usize>(y) * displayWidth + x) * 4;
            const uint8* written =
                inside ? ldr.Data() + (static_cast<usize>(localY) * CanvasWidth + localX) * 4
                       : nullptr;
            for (uint32 channel = 0; channel < 3; ++channel) {
                const int shownDelta = shown[channel] - expected[channel];
                if (shownDelta > 1 || shownDelta < -1) {
                    if (badDisplay == 0) {
                        printf("    %s display (%d, %d) channel %u: GPU %d CPU %d\n", what, x, y,
                               channel, shown[channel], expected[channel]);
                    }

                    ++badDisplay;
                }

                const int writtenDelta =
                    written != nullptr ? written[channel] - expected[channel] : 0;
                if (writtenDelta > ldrTolerance || writtenDelta < -ldrTolerance) {
                    if (badLdr == 0) {
                        printf("    %s LDR (%d, %d) channel %u: GPU %d CPU %d\n", what, localX,
                               localY, channel, written[channel], expected[channel]);
                    }

                    ++badLdr;
                }

                if (inside && expected[channel] != CanvasInputByte(localX, localY, channel)) {
                    ++changed;
                }
            }

            if (written != nullptr && written[3] != 255 - CanvasInputByte(localX, localY, 3)) {
                if (badLdr == 0) {
                    printf("    %s LDR (%d, %d) alpha: GPU %d CPU %d\n", what, localX, localY,
                           written[3], 255 - CanvasInputByte(localX, localY, 3));
                }

                ++badLdr;
            }

            if (shown[3] != 255) {
                ++badDisplay;
            }
        }
    }

    printf("    %s: %u changed channels, LDR mismatches %u, display mismatches %u\n", what, changed,
           badLdr, badDisplay);
    Check(badLdr == 0 && badDisplay == 0, what);
    Check(canvas.Lines().Size() == 0 || changed > 0, "the canvas lines change the copied image");
}

// HDR 가시화 시험(51.4.5절 PP1e3 — VisualizeHdr.rsf와 같은 식, double)이다: 휘도 계 반폭·반높이·변,
// 숫자 자리·밀림, illuminance 계 자리·영역·변·표본 안쪽 폭, 차트 여백·아래·높이·테두리·선 반폭·숫자
// 밀림·선 시작, tone 곡선 경사, 계 숫자 색이다(셰이더 상수와 같은 값).
constexpr int32 HdrMeterRegionX = 180;
constexpr int32 HdrMeterRegionY = 42;
constexpr int32 HdrMeterSize = 10;
constexpr int32 HdrReadoutOffset = 11;
constexpr int32 HdrReadoutSecondOffset = 22;
constexpr int32 HdrReadoutAdvance = 60;
constexpr int32 HdrReadoutWideAdvance = 100;
constexpr double HdrPrintFloatLimit = 1000.0;
constexpr double HdrPrintLargeLimit = 999999.0;
constexpr uint32 HdrPrintWideDigits = 10;
constexpr uint32 HdrPrintLargeDigits = 6;
constexpr int32 HdrIlluminanceHalfSize = 10;
constexpr int32 HdrIlluminanceSampleInset = 2;
constexpr double HdrIlluminanceRegionMin = -20.0;
constexpr double HdrIlluminanceRegionMaxX = 300.0;
constexpr double HdrIlluminanceRegionMaxY = 40.0;
constexpr int32 HdrChartMargin = 64;
constexpr int32 HdrChartBottom = 32;
constexpr int32 HdrChartHeight = 128;
constexpr double HdrChartOuterBorder = 4.0;
constexpr double HdrAverageLineHalfWidth = 3.0;
constexpr double HdrExposureLineHalfWidth = 2.0;
constexpr int32 HdrChartLabelShift = 6 * 8 + 3;
// 차트 숫자 칸 폭(글자 자리 여섯 × 8 + 그림자 1)이다.
constexpr int32 HdrChartLabelCellWidth = 6 * 8 + 1;
constexpr int32 HdrBiaslessLineTop = 9;
constexpr int32 HdrExposureLineTop = 18;
constexpr double HdrToneCurveSharpness = 100.0;
constexpr double HdrMiddleGrey = 0.18;
constexpr double HdrNumberColor[3] = {0.8, 0.85, 0.85};
constexpr double HdrRec709[3] = {0.2126390059, 0.7151686788, 0.0721923154};
// 판정 모호 폭(GPU float·CPU double): 백분위 문턱·영역 경계·막대 높이 비·선 반폭, 숫자 자리(몫의
// 소수부가 정수에서 이 비율 × max(1, 몫) 안이면 GPU float 나눗셈·입력 오차로 자리가 바뀔 수
// 있다)다.
constexpr double HdrAmbiguity = 1.0e-4;
constexpr double HdrLineAmbiguity = 1.0e-3;
constexpr double HdrDigitAmbiguity = 1.0e-4;
// 차트 숫자(노출 log2)는 GPU가 쓴 노출 texel 값 그대로에서 나와(장면 평균 오차 없음) float
// log2·나눗셈 오차(약 10⁻⁷)만 남는다 — 모호 폭을 10⁻⁵로 좁힌다(batch540: Basic 노출 1.795046 +
// 0.005의 0.1 자리 몫 18.00046이 10⁻⁴ 폭에 걸려 숫자 두 줄을 건너뛰었다).
constexpr double HdrChartDigitAmbiguity = 1.0e-5;
// 허용: 8 bit 2, tone 곡선 띠(경사 100 × GPU·CPU filmic 차 2⁻¹² 상한 → 255 × 100 × 2⁻¹²
// ≈ 6.2 → 8)다.
constexpr int HdrTolerance = 2;
constexpr double HdrCurveError = 1.0 / 4096.0;
constexpr int HdrCurveTolerance = 8;
constexpr double HdrMaxSkippedFraction = 0.01;

// HDR 가시화 CPU 참조 입력이다: 장면 texel(× preExposure), 프레임(노출·축소 histogram·PS 입력 LDR),
// 노출 인자, film 상수, 사슬 입력(debug type·휘도 배율·illuminance 계), 계 평균(픽셀과 상관없다).
struct HdrReference {
    explicit HdrReference(Allocator& allocator) noexcept : hdr(allocator) {
    }

    Image hdr;
    const FrameResult* frame = nullptr;
    const SceneDesc* scene = nullptr;
    render::EyeAdaptationParameters eye;
    render::TonemapConstants film;
    int32 debugType = 0;
    double luminanceScale = 1.0;
    // illuminance 노출(51.4.6절 PP1f4)을 쓰는가와 그 텍스처(null이면 방식 2가 0)다.
    bool illuminanceExposure = false;
    const Image* illuminanceImage = nullptr;
    bool illuminance = false;
    double histogramMax = 0.0;
    double meterHdr[3] = {};
    double meterLdr[3] = {};
    double illuminanceHdr[3] = {};
    // 차트 숫자 둘(보정 없는 노출·노출)의 위치·자리가 모호하면 그 숫자 줄을 건너뛴다.
    bool biaslessAmbiguous = false;
    bool exposureAmbiguous = false;
    // 그 두 숫자의 글자 위치(px)와 값(진단 출력)이다.
    double chartPositions[2] = {};
    double chartNumbers[2] = {};
};

int32 HdrDigit(float number, double digitValue) noexcept {
    const float quotient = number / static_cast<float>(digitValue);
    return static_cast<int32>(static_cast<uint32>(quotient) % 10u) + '0';
}

// 몫 number ÷ digitValue가 정수 경계에서 가까운가다(자리 숫자가 GPU와 다를 수 있다).
bool HdrDigitNearBoundary(double number, double digitValue,
                          double ambiguity = HdrDigitAmbiguity) noexcept {
    const double quotient = number / digitValue;
    const double fraction = quotient - math::Floor(quotient);
    const double margin = ambiguity * math::Max(1.0, quotient);
    return fraction < margin || 1.0 - fraction < margin;
}

// MiniFont.rsh PrintCharacter(그림자 (1, 1) 밀림 검정 다음 글자 색)다.
void HdrPrintCharacter(int32 px, int32 py, double (&color)[3], const double (&font)[3],
                       IntVec2& cursor, int32 code) noexcept {
    const int32 relX = px - cursor.x;
    const int32 relY = py - cursor.y;
    const int32 size = render::MiniFontCharacterSize;
    if (relX >= 0 && relY >= 0 && relX < size + 1 && relY < size + 1 &&
        render::MiniFontTexel(code, relX - 1, relY - 1)) {
        color[0] = color[1] = color[2] = 0.0;
    }

    if (relX >= 0 && relY >= 0 && relX < size && relY < size &&
        render::MiniFontTexel(code, relX, relY)) {
        for (uint32 channel = 0; channel < 3; ++channel) {
            color[channel] = font[channel];
        }
    }

    cursor.x += size;
}

// PrintFloat(xxx.yyy)이다.
void HdrPrintFloat(int32 px, int32 py, double (&color)[3], const double (&font)[3], IntVec2 leftTop,
                   double number) noexcept {
    const float value = static_cast<float>(number);
    IntVec2 cursor = leftTop;
    HdrPrintCharacter(px, py, color, font, cursor, HdrDigit(value, 100.0));
    HdrPrintCharacter(px, py, color, font, cursor, HdrDigit(value, 10.0));
    HdrPrintCharacter(px, py, color, font, cursor, HdrDigit(value, 1.0));
    HdrPrintCharacter(px, py, color, font, cursor, '.');
    HdrPrintCharacter(px, py, color, font, cursor, HdrDigit(value, 0.1));
    HdrPrintCharacter(px, py, color, font, cursor, HdrDigit(value, 0.01));
    HdrPrintCharacter(px, py, color, font, cursor, HdrDigit(value, 0.001));
}

// PrintFloatNoFractionLarge·PrintFloatNoFractionDigits(정수부 digits 자리)다.
void HdrPrintDigits(int32 px, int32 py, double (&color)[3], const double (&font)[3],
                    IntVec2 leftTop, double number, uint32 digits) noexcept {
    const float value = static_cast<float>(number);
    IntVec2 cursor = leftTop;
    uint32 digitValue = 1;
    for (uint32 index = 0; index + 1 < digits; ++index) {
        digitValue *= 10u;
    }

    for (uint32 index = 0; index < digits; ++index) {
        HdrPrintCharacter(px, py, color, font, cursor,
                          HdrDigit(value, static_cast<double>(static_cast<float>(digitValue))));
        digitValue /= 10u;
    }
}

// 계 숫자(VisualizeHdrPrintReadout)다. 다음 글자 밀림을 돌려준다.
int32 HdrPrintReadout(int32 px, int32 py, double (&color)[3], const double (&font)[3],
                      IntVec2 leftTop, double number) noexcept {
    if (number < HdrPrintFloatLimit) {
        HdrPrintFloat(px, py, color, font, leftTop, number);
        return HdrReadoutAdvance;
    }

    if (number < HdrPrintLargeLimit) {
        HdrPrintDigits(px, py, color, font, leftTop, number, HdrPrintLargeDigits);
        return HdrReadoutAdvance;
    }

    HdrPrintDigits(px, py, color, font, leftTop, number, HdrPrintWideDigits);
    return HdrReadoutWideAdvance;
}

bool HdrReadoutNearBoundary(double number) noexcept {
    if (number < HdrPrintFloatLimit) {
        const double digits[] = {100.0, 10.0, 1.0, 0.1, 0.01, 0.001};
        bool near = false;
        for (const double digit : digits) {
            near = near || HdrDigitNearBoundary(number, digit);
        }

        return near;
    }

    return true;
}

// VisualizeHdrPrintSignedFloat(UE PrintSmallFloatWithSign·PrintMediumFloatWithSign)다.
void HdrPrintSigned(int32 px, int32 py, double (&color)[3], const double (&font)[3],
                    IntVec2 leftTop, double number, bool thousandths) noexcept {
    IntVec2 cursor = leftTop;
    const bool hasSign = number < 0.0;
    const float value = static_cast<float>(math::Abs(number)) + 0.005f;
    const bool greater10 = value >= 10.0f;
    const int32 size = render::MiniFontCharacterSize;
    if (hasSign && greater10) {
        HdrPrintCharacter(px, py, color, font, cursor, '-');
        HdrPrintCharacter(px, py, color, font, cursor, HdrDigit(value, 10.0));
    } else if (greater10) {
        cursor.x += size;
        HdrPrintCharacter(px, py, color, font, cursor, HdrDigit(value, 10.0));
    } else if (hasSign) {
        cursor.x += size;
        HdrPrintCharacter(px, py, color, font, cursor, '-');
    } else {
        cursor.x += 2 * size;
    }

    HdrPrintCharacter(px, py, color, font, cursor, HdrDigit(value, 1.0));
    HdrPrintCharacter(px, py, color, font, cursor, '.');
    HdrPrintCharacter(px, py, color, font, cursor, HdrDigit(value, 0.1));
    HdrPrintCharacter(px, py, color, font, cursor, HdrDigit(value, 0.01));
    if (thousandths) {
        HdrPrintCharacter(px, py, color, font, cursor, HdrDigit(value, 0.001));
    }
}

bool HdrSignedNearBoundary(double number, bool thousandths,
                           double ambiguity = HdrDigitAmbiguity) noexcept {
    const double value = math::Abs(number) + 0.005;
    bool near = math::Abs(number) < ambiguity || math::Abs(value - 10.0) < ambiguity * 10.0;
    const double digits[] = {10.0, 1.0, 0.1, 0.01, 0.001};
    for (usize index = 0; index < (thousandths ? 5u : 4u); ++index) {
        near = near || HdrDigitNearBoundary(value, digits[index], ambiguity);
    }

    return near;
}

// UE Colorize다.
void HdrColorize(double x, double (&out)[3]) noexcept {
    x = Saturate(x);
    const double heat[3] = {1.0, 0.0, 0.0};
    const double middle[3] = {0.0, 1.0, 0.0};
    const double cold[3] = {0.0, 0.0, 1.0};
    for (uint32 channel = 0; channel < 3; ++channel) {
        const double coldHeat = math::Lerp(cold[channel], heat[channel], x);
        out[channel] = math::Lerp(middle[channel], coldHeat, math::Abs(0.5 - x) * 2.0);
    }
}

double HdrPositionOf(const render::EyeAdaptationParameters& eye, double luminance) noexcept {
    return platform::PlatformMath::Log2(luminance) * eye.histogramScale + eye.histogramBias;
}

double HdrLogLuminanceAt(const render::EyeAdaptationParameters& eye, double position) noexcept {
    return (position - eye.histogramBias) / eye.histogramScale;
}

// HDR 장면 색 표본(PostLoadBilinear — view 사각형 UV, ÷ preExposure)이다.
void HdrSample(const HdrReference& ref, double u, double v, double (&out)[3]) noexcept {
    const SceneDesc& scene = *ref.scene;
    const double hdrU = (scene.viewMinX + u * scene.viewWidth) / scene.width;
    const double hdrV = (scene.viewMinY + v * scene.viewHeight) / scene.height;
    for (uint32 channel = 0; channel < 3; ++channel) {
        out[channel] = LoadBilinear(ref.hdr, hdrU, hdrV, channel) / PreExposure;
    }
}

bool BuildHdrReference(const FrameResult& frame, const SceneDesc& scene,
                       const render::PostSettings& settings, const Rig& rig,
                       HdrReference& out) noexcept {
    if (!out.hdr.Reset(static_cast<int32>(scene.width), static_cast<int32>(scene.height))) {
        return false;
    }

    for (int32 y = 0; y < out.hdr.height; ++y) {
        for (int32 x = 0; x < out.hdr.width; ++x) {
            for (uint32 channel = 0; channel < 3; ++channel) {
                out.hdr.At(x, y, channel) = SceneChannelTexel(scene, x, y, 1.0, channel);
            }
        }
    }

    out.frame = &frame;
    out.scene = &scene;
    out.eye = render::ComputeEyeAdaptationParameters(settings, rig.eyeAdaptation);
    out.film = FusionFilm(settings);
    out.debugType = rig.hdrDebugType;
    out.luminanceScale = rig.hdrLuminanceScale;
    out.illuminance = rig.illuminanceMeter;
    out.histogramMax = 0.0;
    for (const float bucket : frame.hdrHistogram) {
        out.histogramMax = math::Max(out.histogramMax, static_cast<double>(bucket));
    }

    const IntVec2 size(scene.viewWidth, scene.viewHeight);
    double count = 0.0;
    for (int32 offsetX = -HdrMeterSize; offsetX <= HdrMeterSize; ++offsetX) {
        for (int32 offsetY = -HdrMeterSize; offsetY <= HdrMeterSize; ++offsetY) {
            const double u = 0.5 + static_cast<double>(offsetX) / size.x;
            const double v = 0.5 + static_cast<double>(offsetY) / size.y;
            double hdr[3];
            HdrSample(out, u, v, hdr);
            for (uint32 channel = 0; channel < 3; ++channel) {
                out.meterHdr[channel] += hdr[channel];
                out.meterLdr[channel] += LoadBytesBilinear(frame.hdrInput, size, u, v, channel);
            }

            count += 1.0;
        }
    }

    for (uint32 channel = 0; channel < 3; ++channel) {
        out.meterHdr[channel] /= count;
        out.meterLdr[channel] /= count;
    }

    const IntVec2 center(static_cast<int32>(size.x / 2.0), static_cast<int32>(size.y / 2.0));
    const IntVec2 meterCenter(center.x, center.y - HdrIlluminanceRise);
    count = 0.0;
    const int32 first = -HdrIlluminanceHalfSize + HdrIlluminanceSampleInset;
    const int32 last = HdrIlluminanceHalfSize - HdrIlluminanceSampleInset;
    for (int32 offsetX = first; offsetX < last; ++offsetX) {
        for (int32 offsetY = first; offsetY < last; ++offsetY) {
            double hdr[3];
            HdrSample(out, static_cast<double>(meterCenter.x + offsetX) / size.x,
                      static_cast<double>(meterCenter.y + offsetY) / size.y, hdr);
            for (uint32 channel = 0; channel < 3; ++channel) {
                out.illuminanceHdr[channel] += hdr[channel];
            }

            count += 1.0;
        }
    }

    for (double& value : out.illuminanceHdr) {
        value /= count;
    }

    // 차트 숫자 위치(int(위치 − 51))와 자리다.
    const double chartWidth = static_cast<double>(size.x - HdrChartMargin * 2);
    const double exposure = frame.exposure[0];
    const double biasless = 1.0 / (exposure / frame.exposure[3]);
    const double exposureInverse = 1.0 / exposure;
    const double positions[] = {HdrPositionOf(out.eye, biasless) * chartWidth - HdrChartLabelShift,
                                HdrPositionOf(out.eye, exposureInverse) * chartWidth -
                                    HdrChartLabelShift};
    const double numbers[] = {platform::PlatformMath::Log2(biasless),
                              platform::PlatformMath::Log2(exposureInverse / out.eye.luminanceMax)};
    bool* flags[] = {&out.biaslessAmbiguous, &out.exposureAmbiguous};
    for (usize index = 0; index < 2; ++index) {
        out.chartPositions[index] = positions[index];
        out.chartNumbers[index] = numbers[index];
        const double fraction = positions[index] - math::Floor(positions[index]);
        *flags[index] = fraction < HdrLineAmbiguity || 1.0 - fraction < HdrLineAmbiguity ||
                        HdrSignedNearBoundary(numbers[index], false, HdrChartDigitAmbiguity);
    }

    return frame.hdrInput.Size() == static_cast<usize>(size.x) * size.y * 4 &&
           frame.hdrPixels.Size() == frame.hdrInput.Size() && frame.hdrHistogramRead &&
           out.histogramMax > 0.0;
}

// PS 출력 픽셀의 기대 부호화 값(rgba)과 허용이다. 판정이 모호하면 거짓이다.
bool ExpectedHdrPixel(const HdrReference& ref, int32 x, int32 y, double (&out)[4],
                      int& tolerance) noexcept {
    const SceneDesc& scene = *ref.scene;
    const FrameResult& frame = *ref.frame;
    const render::EyeAdaptationParameters& eye = ref.eye;
    const IntVec2 size(scene.viewWidth, scene.viewHeight);
    const double u = (x + 0.5) / size.x;
    const double v = (y + 0.5) / size.y;
    tolerance = HdrTolerance;
    for (uint32 channel = 0; channel < 4; ++channel) {
        out[channel] = LoadBytesBilinear(frame.hdrInput, size, u, v, channel);
    }

    double color[3] = {out[0], out[1], out[2]};
    const double exposure = frame.exposure[0];
    const double averageSceneLuminance = frame.exposure[2];
    const double resultWithoutBias = exposure / frame.exposure[3];
    const IntVec2 center(static_cast<int32>(size.x / 2.0), static_cast<int32>(size.y / 2.0));
    auto finish = [&]() noexcept {
        for (uint32 channel = 0; channel < 3; ++channel) {
            out[channel] = color[channel];
        }
    };

    // 휘도 계.
    {
        const int32 dx = x > center.x ? x - center.x : center.x - x;
        const int32 dy = y > center.y ? y - center.y : center.y - y;
        if (dx < HdrMeterRegionX && dy < HdrMeterRegionY) {
            if (dx < HdrMeterSize && dy < HdrMeterSize) {
                const bool border = dx == HdrMeterSize - 1 || dy == HdrMeterSize - 1;
                for (uint32 channel = 0; channel < 3; ++channel) {
                    color[channel] = border ? 1.0 : ref.meterLdr[channel];
                }

                out[3] = 1.0;
            }

            double luminance = 0.0;
            for (uint32 channel = 0; channel < 3; ++channel) {
                luminance += ref.meterHdr[channel] * HdrRec709[channel];
            }

            IntVec2 cursor(center.x + HdrReadoutOffset, center.y + HdrReadoutOffset);
            cursor.x += HdrPrintReadout(x, y, color, HdrNumberColor, cursor, luminance);
            HdrPrintCharacter(x, y, color, HdrNumberColor, cursor, 'N');
            HdrPrintCharacter(x, y, color, HdrNumberColor, cursor, 'I');
            HdrPrintCharacter(x, y, color, HdrNumberColor, cursor, 'T');
            cursor = IntVec2(center.x + HdrReadoutOffset, center.y + HdrReadoutSecondOffset);
            const double ev100 =
                platform::PlatformMath::Log2(luminance / HdrMiddleGrey / eye.luminanceMax);
            HdrPrintSigned(x, y, color, HdrNumberColor, cursor, ev100, true);
            cursor.x += HdrReadoutAdvance;
            const char suffix[] = "EV100";
            for (usize index = 0; index + 1 < sizeof(suffix); ++index) {
                HdrPrintCharacter(x, y, color, HdrNumberColor, cursor, suffix[index]);
            }

            finish();
            return true;
        }
    }

    // illuminance 계.
    if (ref.illuminance) {
        const IntVec2 meterCenter(center.x, center.y - HdrIlluminanceRise);
        const double dx = static_cast<double>(x - meterCenter.x);
        const double dy = static_cast<double>(y - meterCenter.y);
        if (dx > HdrIlluminanceRegionMin && dx < HdrIlluminanceRegionMaxX &&
            dy < HdrIlluminanceRegionMaxY && dy > HdrIlluminanceRegionMin) {
            const int32 absDx = static_cast<int32>(math::Abs(dx));
            const int32 absDy = static_cast<int32>(math::Abs(dy));
            if (absDx < HdrIlluminanceHalfSize && absDy < HdrIlluminanceHalfSize &&
                (absDx == HdrIlluminanceHalfSize - 1 || absDy == HdrIlluminanceHalfSize - 1)) {
                color[0] = color[1] = color[2] = 1.0;
                out[3] = 1.0;
            }

            double illuminance[3];
            double mean = 0.0;
            for (uint32 channel = 0; channel < 3; ++channel) {
                illuminance[channel] = ref.illuminanceHdr[channel] * math::Pi<double>;
                mean += illuminance[channel] * HdrRec709[channel];
            }

            IntVec2 cursor(meterCenter.x + HdrReadoutOffset, meterCenter.y + HdrReadoutOffset);
            cursor.x += HdrPrintReadout(x, y, color, HdrNumberColor, cursor, mean);
            HdrPrintCharacter(x, y, color, HdrNumberColor, cursor, 'L');
            HdrPrintCharacter(x, y, color, HdrNumberColor, cursor, 'U');
            HdrPrintCharacter(x, y, color, HdrNumberColor, cursor, 'X');
            const double channelColors[3][3] = {{1.0, 0.5, 0.5}, {0.5, 1.0, 0.5}, {0.5, 0.5, 1.0}};
            IntVec2 leftTop(meterCenter.x + HdrReadoutOffset,
                            meterCenter.y + HdrReadoutSecondOffset);
            for (uint32 channel = 0; channel < 3; ++channel) {
                if (illuminance[channel] < HdrPrintFloatLimit) {
                    HdrPrintFloat(x, y, color, channelColors[channel], leftTop,
                                  illuminance[channel]);
                } else if (illuminance[channel] < HdrPrintLargeLimit) {
                    HdrPrintDigits(x, y, color, channelColors[channel], leftTop,
                                   illuminance[channel], HdrPrintLargeDigits);
                } else {
                    HdrPrintDigits(x, y, color, HdrNumberColor, leftTop, illuminance[channel],
                                   HdrPrintWideDigits);
                }

                leftTop.x += HdrReadoutWideAdvance;
            }

            finish();
            return true;
        }
    }

    // 방식.
    if (ref.debugType == 1 || ref.debugType == 2) {
        double hdr[3];
        HdrSample(ref, u, v, hdr);
        if (ref.debugType == 1) {
            const double logLuminance =
                platform::PlatformMath::Log2((hdr[0] + hdr[1] + hdr[2]) / 3.0);
            double total = 0.0;
            double below = 0.0;
            const double last = static_cast<double>(render::PostHistogramBucketCount - 1);
            for (uint32 bucket = 0; bucket < render::PostHistogramBucketCount; ++bucket) {
                const double weight = frame.hdrHistogram[bucket];
                const double low = HdrLogLuminanceAt(eye, bucket / last);
                const double high = HdrLogLuminanceAt(eye, (bucket + 1) / last);
                below += weight * Saturate((logLuminance - low) / (high - low));
                total += weight;
            }

            const double percentile = below / total;
            if (math::Abs(percentile - eye.lowPercent) < HdrLineAmbiguity ||
                math::Abs(percentile - eye.highPercent) < HdrLineAmbiguity) {
                return false;
            }

            color[0] = color[1] = color[2] = percentile;
            if (percentile < eye.lowPercent) {
                color[0] = 0.5;
                color[1] = color[2] = 0.0;
            } else if (percentile >= eye.highPercent) {
                color[0] = color[1] = 0.0;
                color[2] = 0.5;
            }
        } else {
            double luminance =
                math::Max(ExposureLuminanceOf(hdr, eye), eye.luminanceMin) * ref.luminanceScale;
            if (ref.illuminanceExposure) {
                luminance = 0.0;
                if (const Image* image = ref.illuminanceImage; image != nullptr) {
                    luminance = image->At(static_cast<int32>(u * image->width),
                                          static_cast<int32>(v * image->height), 0) /
                                PreExposure * ref.luminanceScale;
                }
            }

            color[0] = color[1] = color[2] = luminance;
        }
    } else if (ref.debugType != 0) {
        color[0] = color[1] = color[2] = 0.0;
    }

    // histogram 차트.
    const IntVec2 leftTop(HdrChartMargin, size.y - HdrChartHeight - HdrChartBottom);
    const IntVec2 chart(size.x - HdrChartMargin * 2, HdrChartHeight);
    const double insetX = static_cast<double>(x - leftTop.x);
    const double insetY = static_cast<double>(y - leftTop.y);
    const double insetU = insetX / chart.x;
    const double insetV = insetY / chart.y;
    double borderColor[3];
    HdrColorize(insetU, borderColor);
    const IntVec2 rightBottom(leftTop.x + chart.x - 1, leftTop.y + chart.y - 1);
    const double relX =
        static_cast<double>(math::Max(0, x - rightBottom.x) + math::Max(0, leftTop.x - x));
    const double relY =
        static_cast<double>(math::Max(0, y - rightBottom.y) + math::Max(0, leftTop.y - y));
    const double distance = platform::PlatformMath::Sqrt(relX * relX + relY * relY);
    for (uint32 channel = 0; channel < 3; ++channel) {
        color[channel] =
            math::Lerp(0.0, color[channel], Saturate(distance - (HdrChartOuterBorder + 2.0)));
        color[channel] = math::Lerp(borderColor[channel], color[channel],
                                    Saturate(distance - (HdrChartOuterBorder + 1.0)));
        color[channel] = math::Lerp(0.0, color[channel], Saturate(distance - 1.0));
    }

    if (distance > 0.0) {
        finish();
        return true;
    }

    const uint32 bucket = static_cast<uint32>(insetU * render::PostHistogramBucketCount);
    const double minPosition = HdrPositionOf(eye, eye.minAverageLuminance / HdrMiddleGrey);
    const double maxPosition = HdrPositionOf(eye, eye.maxAverageLuminance / HdrMiddleGrey);
    if (math::Abs(insetU - minPosition) < HdrAmbiguity ||
        math::Abs(insetU - maxPosition) < HdrAmbiguity) {
        return false;
    }

    const double region[3] = {0.5, insetU < minPosition || insetU >= maxPosition ? 0.5 : 0.8, 0.5};
    for (uint32 channel = 0; channel < 3; ++channel) {
        color[channel] = math::Lerp(color[channel], region[channel], 0.5);
    }

    const double bar = frame.hdrHistogram[bucket] / ref.histogramMax;
    if (bar != 1.0 - insetV && math::Abs(bar - (1.0 - insetV)) < HdrAmbiguity) {
        return false;
    }

    if (bar >= 1.0 - insetV) {
        double colorized[3];
        HdrColorize(insetU, colorized);
        for (uint32 channel = 0; channel < 3; ++channel) {
            color[channel] = math::Lerp(color[channel], colorized[channel], 0.5);
        }
    }

    {
        const double luminance =
            platform::PlatformMath::Pow(2.0, HdrLogLuminanceAt(eye, insetU)) * exposure;
        const double grey[3] = {luminance, luminance, luminance};
        double tone[3];
        FilmToneMapAP1(grey, ref.film, tone);
        for (uint32 channel = 0; channel < 3; ++channel) {
            const double gap = math::Abs(tone[channel] - (1.0 - insetV));
            const double mask = Saturate(1.0 - HdrToneCurveSharpness * gap);
            if (1.0 - HdrToneCurveSharpness * (gap - HdrCurveError) > 0.0) {
                tolerance = HdrCurveTolerance;
            }

            color[channel] = math::Lerp(color[channel], 1.0, mask);
        }
    }

    {
        const double valuePx = HdrPositionOf(eye, averageSceneLuminance / HdrMiddleGrey) * chart.x;
        const double gap = math::Abs(insetX - valuePx);
        if (math::Abs(gap - HdrAverageLineHalfWidth) < HdrLineAmbiguity) {
            return false;
        }

        if (gap < HdrAverageLineHalfWidth) {
            const double blue[3] = {0.0, 0.0, 1.0};
            for (uint32 channel = 0; channel < 3; ++channel) {
                color[channel] = math::Lerp(color[channel], blue[channel], 0.5);
            }

            out[3] = math::Lerp(out[3], 0.0, 0.5);
        }
    }

    // 보정 없는 노출(보라)과 노출(흰): 숫자 다음 선이다.
    const double lineInverses[] = {1.0 / resultWithoutBias, 1.0 / exposure};
    const double lineNumbers[] = {platform::PlatformMath::Log2(lineInverses[0]),
                                  platform::PlatformMath::Log2(lineInverses[1] / eye.luminanceMax)};
    const double fontColors[2][3] = {{1.0, 0.0, 1.0}, {1.0, 1.0, 1.0}};
    const double lineColors[2][3] = {{0.5, 0.0, 0.5}, {1.0, 1.0, 1.0}};
    const int32 lineTops[] = {HdrBiaslessLineTop, HdrExposureLineTop};
    const bool ambiguous[] = {ref.biaslessAmbiguous, ref.exposureAmbiguous};
    for (usize line = 0; line < 2; ++line) {
        const double valuePx = HdrPositionOf(eye, lineInverses[line]) * chart.x;
        // 모호하면 숫자 칸(글자 6 × 8 + 그림자 1, 위치가 1 px 밀릴 수 있어 양옆 1 px 더)만
        // 건너뛴다.
        const int32 cellX = leftTop.x + static_cast<int32>(valuePx - HdrChartLabelShift);
        const bool printCell = y >= leftTop.y + 1 &&
                               y < leftTop.y + 1 + render::MiniFontCharacterSize + 1 &&
                               x >= cellX - 1 && x < cellX + HdrChartLabelCellWidth + 1;
        if (ambiguous[line] && printCell) {
            return false;
        }

        HdrPrintSigned(x, y, color, fontColors[line], IntVec2(cellX, leftTop.y + 1),
                       lineNumbers[line], false);
        const double gap = math::Abs(insetX - valuePx);
        if (math::Abs(gap - HdrExposureLineHalfWidth) < HdrLineAmbiguity) {
            return false;
        }

        if (gap < HdrExposureLineHalfWidth && y > leftTop.y + lineTops[line]) {
            for (uint32 channel = 0; channel < 3; ++channel) {
                color[channel] = lineColors[line][channel];
            }

            out[3] = 0.0;
        }
    }

    finish();
    return true;
}

// PS 출력 중간 = CPU(rgba)와 표시 = 그 중간 + 글자 줄(canvas CPU 식)을 본다. red·blue는 방식 1의
// 낮은·높은 백분율 색 픽셀 수다.
void CheckHdrFrame(const HdrReference& ref, const render::PostSettings& settings, const char* what,
                   uint32* red = nullptr, uint32* blue = nullptr) noexcept {
    const FrameResult& frame = *ref.frame;
    const SceneDesc& scene = *ref.scene;
    const IntVec2 size(scene.viewWidth, scene.viewHeight);
    uint32 bad = 0;
    uint32 compared = 0;
    uint32 skipped = 0;
    uint32 lowered = 0;
    for (int32 y = 0; y < size.y; ++y) {
        for (int32 x = 0; x < size.x; ++x) {
            double expected[4];
            int tolerance = HdrTolerance;
            if (!ExpectedHdrPixel(ref, x, y, expected, tolerance)) {
                ++skipped;
                continue;
            }

            ++compared;
            lowered += expected[3] < 1.0 ? 1u : 0u;
            if (red != nullptr && expected[0] == 0.5 && expected[1] == 0.0 && expected[2] == 0.0) {
                ++*red;
            }

            if (blue != nullptr && expected[0] == 0.0 && expected[1] == 0.0 && expected[2] == 0.5) {
                ++*blue;
            }

            const uint8* got = frame.hdrPixels.Data() +
                               (static_cast<usize>(y) * static_cast<usize>(size.x) + x) * 4;
            for (uint32 channel = 0; channel < 4; ++channel) {
                const int difference =
                    static_cast<int>(got[channel]) - VisualizeByte(expected[channel]);
                if (difference > tolerance || -difference > tolerance) {
                    if (bad < VisualizeReportedMismatches) {
                        printf("    %s pixel (%d, %d) channel %u: GPU %d CPU %d\n", what, x, y,
                               channel, got[channel], VisualizeByte(expected[channel]));
                    }

                    ++bad;
                }
            }
        }
    }

    printf("    %s: %u pixels compared, %u ambiguous skipped, %u mismatches, %u lowered alpha\n",
           what, compared, skipped, bad, lowered);
    const bool fewSkipped =
        static_cast<double>(skipped) <= HdrMaxSkippedFraction * (compared + skipped);
    Check(bad == 0 && compared > 0 && fewSkipped, what);

    // 표시 = 중간 + canvas 글자 줄(UE AddDrawCanvasPass "Overlay").
    render::VisualizeHdrLabelInputs labelInputs;
    labelInputs.settings = &settings;
    labelInputs.eye = &ref.eye;
    labelInputs.preExposure = PreExposure;
    labelInputs.illuminanceMeter = ref.illuminance;
    render::PostCanvasText labels;
    Check(render::AddVisualizeHdrLabels(labels, size, labelInputs) > 0,
          "the HDR visualization has canvas labels");
    uint32 badDisplay = 0;
    for (int32 y = 0; y < size.y; ++y) {
        for (int32 x = 0; x < size.x; ++x) {
            int expected[3];
            bool exact = true;
            ExpectedCanvasPixel(labels, x, y, expected, exact, frame.hdrPixels.Data(), size.x);
            const uint8* got =
                frame.display.Data() +
                (static_cast<usize>(y + scene.viewMinY) * scene.width + x + scene.viewMinX) * 4;
            for (uint32 channel = 0; channel < 3; ++channel) {
                const int difference = static_cast<int>(got[channel]) - expected[channel];
                if (difference > HdrTolerance || -difference > HdrTolerance) {
                    if (badDisplay == 0) {
                        printf("    %s display pixel (%d, %d) channel %u: GPU %d CPU %d\n", what, x,
                               y, channel, got[channel], expected[channel]);
                    }

                    ++badDisplay;
                }
            }
        }
    }

    Check(badDisplay == 0, "the HDR visualization display draws the labels over the PS output");
}

// 축소 histogram = 행 합(GPU 행 readback의 double 합 — float 순차 합과 상대 10⁻⁵)이다.
void CheckHdrHistogram(const FrameResult& frame, const char* what) noexcept {
    uint32 bad = 0;
    double total = 0.0;
    for (uint32 bucket = 0; bucket < render::PostHistogramBucketCount; ++bucket) {
        total += frame.histogram[bucket];
        if (!NearRelative(frame.hdrHistogram[bucket], frame.histogram[bucket], 1.0e-5)) {
            if (bad == 0) {
                printf("    %s bucket %u: reduced %.9g rows %.9g\n", what, bucket,
                       frame.hdrHistogram[bucket], frame.histogram[bucket]);
            }

            ++bad;
        }
    }

    Check(bad == 0 && frame.histogramRows > 0 && total > 0.0, what);
}

// DOF 가시화(51.5.11절 PP2f) 값이다: 초점 400, 초점 구간 100, 앞 전이 300, 뒤 전이 500(cm)이고
// device Z는 near 10·far 100000의 투영이다.
render::DepthOfFieldVisualization DofVisualization() noexcept {
    render::DepthOfFieldVisualization values;
    values.inverseDepth = Vec2(0.1f, 1.0e-5f);
    values.focalDistance = 400.0f;
    values.focalRegion = 100.0f;
    values.nearTransition = 300.0f;
    values.farTransition = 500.0f;
    values.fstop = 2.8f;
    values.fieldOfView = Vec2(90.0f, 64.0f);
    values.focalLength = 12.3f;
    values.sensorSize = Vec2(24.6f, 15.4f);
    return values;
}

// 읽은 RGBA8 이미지의 표시 사각형 픽셀이다.
const uint8* DisplayPixel(const FrameResult& frame, const SceneDesc& scene, int32 x,
                          int32 y) noexcept {
    return frame.display.Data() +
           (static_cast<usize>(y + scene.viewMinY) * scene.width + x + scene.viewMinX) * 4;
}

// PS 출력 = 전이 거리로 정한 색 × 0.9 + 입력 LDR 휘도 × 0.1, 알파 = 입력 알파다(8 bit 반올림 하나).
void CheckDofPixels(const FrameResult& frame, const SceneDesc& scene,
                    const render::DepthOfFieldVisualization& values, const char* what) noexcept {
    uint32 bad = 0;
    uint32 nearPixels = 0;
    uint32 focusPixels = 0;
    uint32 farPixels = 0;
    for (int32 y = 0; y < scene.viewHeight; ++y) {
        for (int32 x = 0; x < scene.viewWidth; ++x) {
            const usize texel = (static_cast<usize>(y) * scene.viewWidth + x) * 4;
            const uint8* input = frame.dofInput.Data() + texel;
            const uint8* got = frame.dofPixels.Data() + texel;
            const double depth = y >= DofSkyRow ? 1.0e5 : DofSceneDepth(x, y);
            double unfocused[3] = {};
            if (depth < values.focalDistance) {
                unfocused[1] = Saturate((values.focalDistance - depth) / values.nearTransition);
                ++nearPixels;
            } else {
                const double beyond = depth - values.focalDistance - values.focalRegion;
                unfocused[2] = Saturate(beyond / values.farTransition);
                focusPixels += beyond <= 0.0 ? 1u : 0u;
                farPixels += beyond >= values.farTransition ? 1u : 0u;
            }

            double luminance = 0.0;
            for (uint32 channel = 0; channel < 3; ++channel) {
                luminance += input[channel] / 255.0 * HdrRec709[channel];
            }

            for (uint32 channel = 0; channel < 4; ++channel) {
                const int expected =
                    channel == 3 ? input[3]
                                 : VisualizeByte(unfocused[channel] * 0.8 * 0.9 + luminance * 0.1);
                const int difference = static_cast<int>(got[channel]) - expected;
                const int tolerance = channel == 3 ? 0 : 1;
                if (difference > tolerance || -difference > tolerance) {
                    if (bad < VisualizeReportedMismatches) {
                        printf("    %s pixel (%d, %d) channel %u: GPU %d CPU %d\n", what, x, y,
                               channel, got[channel], expected);
                    }

                    ++bad;
                }
            }
        }
    }

    printf("    %s: %u near, %u in focus, %u fully far pixels, %u mismatches\n", what, nearPixels,
           focusPixels, farPixels, bad);
    Check(bad == 0 && nearPixels > 0 && focusPixels > 0 && farPixels > 0, what);
}

// 이미지(폭 view, 시작 texel) = PS 출력 + 글자 줄이다. invertAlpha면 알파는 뒤집힌다.
void CheckDofLabels(const FrameResult& frame, const SceneDesc& scene,
                    const render::DepthOfFieldVisualization& values, bool display, bool invertAlpha,
                    const char* what) noexcept {
    render::PostCanvasText labels;
    Check(render::AddVisualizeDepthOfFieldLabels(labels, values) > 0,
          "the depth of field visualization has canvas labels");
    uint32 bad = 0;
    uint32 labelled = 0;
    for (int32 y = 0; y < scene.viewHeight; ++y) {
        for (int32 x = 0; x < scene.viewWidth; ++x) {
            const usize texel = (static_cast<usize>(y) * scene.viewWidth + x) * 4;
            const uint8* pixels = frame.dofPixels.Data() + texel;
            const uint8* got =
                display ? DisplayPixel(frame, scene, x, y) : frame.hdrInput.Data() + texel;
            int expected[3];
            bool exact = true;
            ExpectedCanvasPixel(labels, x, y, expected, exact, frame.dofPixels.Data(),
                                scene.viewWidth);
            for (uint32 channel = 0; channel < 3; ++channel) {
                const int difference = static_cast<int>(got[channel]) - expected[channel];
                labelled += expected[channel] != pixels[channel] ? 1u : 0u;
                if (difference > HdrTolerance || -difference > HdrTolerance) {
                    if (bad == 0) {
                        printf("    %s pixel (%d, %d) channel %u: GPU %d CPU %d\n", what, x, y,
                               channel, got[channel], expected[channel]);
                    }

                    ++bad;
                }
            }

            if (invertAlpha && got[3] != 255 - pixels[3]) {
                ++bad;
            }
        }
    }

    Check(bad == 0 && labelled > 0, what);
}

// DOF 가시화 프레임들이다: 기본, FXAA 요청(꺼진다), 알파 전파·반전, HDR 가시화 앞, gamma만 사슬
// (가시화하지 않는다), 깊이 없음(오류).
void RunDofVisualization(Rig& rig, FrameResult& current) noexcept {
    const render::DepthOfFieldVisualization values = DofVisualization();
    const SceneDesc& scene = HdrScene;
    const usize imageBytes = static_cast<usize>(scene.viewWidth) * scene.viewHeight * 4;
    const render::PostSettings plain = PlainSettings();
    render::PostSettings fxaa = plain;
    fxaa.antiAliasing = render::AntiAliasingMethod::Fxaa;
    render::PostSettings alpha = plain;
    alpha.propagateAlpha = true;
    struct DofCase {
        const render::PostSettings* settings;
        bool alphaInvert;
        bool hdr;
        const char* pixels;
        const char* labels;
    };
    const DofCase cases[] = {
        {&plain, false, false, "the depth of field visualization equals the CPU reference",
         "the depth of field visualization display draws the labels over the PS output"},
        {&fxaa, false, false, "the depth of field visualization ignores a requested FXAA",
         "the display of a requested FXAA draws the labels over the PS output"},
        {&alpha, true, false, "the depth of field visualization passes the scene alpha",
         "the last depth of field visualization stage inverts the propagated alpha"},
        {&plain, false, true, "the depth of field visualization before the HDR visualization",
         "the HDR visualization reads the depth of field visualization with its labels"}};
    rig.depthOfField = &values;
    for (const DofCase& dofCase : cases) {
        rig.alphaInvert = dofCase.alphaInvert;
        rig.sceneAlphaMask = dofCase.alphaInvert;
        rig.visualizeHdr = dofCase.hdr;
        RunFrame(rig, scene, 1.0, *dofCase.settings, ShortFrame, true, current);
        const bool drawn = current.ok && current.dofInput.Size() == imageBytes &&
                           current.dofPixels.Size() == imageBytes &&
                           (!dofCase.hdr || current.hdrInput.Size() == imageBytes);
        Check(drawn, "the depth of field visualization writes its LDR intermediates");
        if (!drawn) {
            continue;
        }

        CheckDofPixels(current, scene, values, dofCase.pixels);
        CheckDofLabels(current, scene, values, !dofCase.hdr, dofCase.alphaInvert, dofCase.labels);
        if (dofCase.alphaInvert) {
            const int32 row = scene.viewHeight / 2;
            Check(DisplayPixel(current, scene, 0, row)[3] !=
                      DisplayPixel(current, scene, scene.viewWidth - 1, row)[3],
                  "the depth of field visualization alpha case has two scene alphas");
        }

        if (dofCase.hdr) {
            HdrReference reference(rig.allocator);
            const bool built = BuildHdrReference(current, scene, plain, rig, reference);
            Check(built, "the HDR visualization reference is built");
            if (built) {
                CheckHdrFrame(reference, plain,
                              "the HDR visualization over the depth of field visualization equals "
                              "the CPU reference");
            }
        }
    }

    rig.alphaInvert = false;
    rig.sceneAlphaMask = false;
    rig.visualizeHdr = false;
    rig.gammaOnly = true;
    RunFrame(rig, scene, 1.0, plain, ShortFrame, true, current);
    Check(current.ok && current.dofPixels.IsEmpty(),
          "a gamma only chain does not draw the depth of field visualization");
    rig.gammaOnly = false;
    rig.omitSceneDepth = true;
    RunFrame(rig, scene, 1.0, plain, ShortFrame, true, current);
    Check(!current.ok, "the frame without a scene depth is not drawn");
    rig.omitSceneDepth = false;
    rig.depthOfField = nullptr;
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
        Check(render::OpenPostChain(allocator, *set, rig.cache, rig.post).IsOk(),
              "the post chain opens with the engine shader set");
        const render::PostSettings settings = PlainSettings();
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
            CheckSceneChain(current, BandsScene, 1.0, true, allocator,
                            "the half resolution scene color and scene downsample chain equal "
                            "the CPU downsample");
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
        render::PostSettings manual = PlainSettings();
        manual.exposureMethod = render::AutoExposureMethod::Manual;
        manual.bloomIntensity = 0.0f;
        const render::EyeAdaptationParameters manualParameters =
            render::ComputeEyeAdaptationParameters(manual);
        // 수동 평균은 빈 histogram 값(최소 평균 ÷ 0.18 — UE BlackDummy histogram)이다.
        const double manualAverage =
            manualParameters.minAverageLuminance / render::ExposureMiddleGrey;
        RunFrame(rig, BandsScene, 1.0, manual, ShortFrame, false, current);
        if (current.ok) {
            CheckExposure(
                current,
                render::EyeAdaptationStep(manualAverage, 0.0, ShortFrame, false, manualParameters),
                "manual exposure is the fixed physical camera scale");
            Check(NearRelative(current.exposure[0], render::FixedExposureScale(manualParameters),
                               ExposureTolerance),
                  "manual exposure equals the fixed exposure scale");
            Check(current.bloom.width == 0, "a zero bloom intensity adds no bloom passes");
            Check(current.sceneChain[0].width == 0,
                  "manual exposure without bloom makes no half resolution scene color");
            CheckDisplay(lut, current, BandsScene, 1.0, manual, nullptr,
                         "the display color without bloom equals the CPU tone map");
        }

        // 프레임 5a–5d(51.4.6절 PP1f1): view 노출 선택. 고정 노출(EV100 3) cut → histogram은
        // 그대로 세고 목표는 고정 흰 점, 보정 1.
        {
            render::EyeAdaptationOptions fixed;
            fixed.fixedExposure = true;
            fixed.fixedEv100 = FixedExposureTestEv100;
            const render::EyeAdaptationParameters fixedParameters =
                render::ComputeEyeAdaptationParameters(settings, fixed);
            rig.eyeAdaptation = fixed;
            RunFrame(rig, BandsScene, 1.0, settings, ShortFrame, true, current);
            if (current.ok) {
                CheckExposure(
                    current,
                    ExpectedStep(current, BandsScene, 1.0, fixedParameters, 0.0, ShortFrame, true),
                    "fixed exposure targets the fixed EV100 white point");
                Check(NearRelative(current.exposure[0], render::FixedExposureScale(fixedParameters),
                                   ExposureTolerance) &&
                          current.exposure[3] == 1.0f,
                      "fixed exposure equals the fixed exposure scale without compensation");
            }

            // override 2(Basic) — 설정은 Histogram이어도 Basic CS 경로다.
            render::EyeAdaptationOptions overridden;
            overridden.methodOverride = render::ExposureOverrideBasic;
            render::PostSettings histogramNoBloom = PlainSettings();
            histogramNoBloom.bloomIntensity = 0.0f;
            const render::EyeAdaptationParameters overriddenParameters =
                render::ComputeEyeAdaptationParameters(histogramNoBloom, overridden);
            Check(overriddenParameters.basic, "method override 2 resolves to basic exposure");
            rig.eyeAdaptation = overridden;
            RunFrame(rig, SpotsScene, 1.0, histogramNoBloom, ShortFrame, true, current);
            if (current.ok) {
                CheckExposure(current,
                              ExpectedBasicStep(current, SpotsScene, 1.0, overriddenParameters, 0.0,
                                                ShortFrame, true, allocator),
                              "method override 2 runs the basic exposure of a histogram view");
                Check(current.histogramRows == 0, "method override 2 counts no histogram");
            }

            // 품질 0(show flag 끔) → 수동, 흰 점 1·보정 1 → 노출 1.
            render::EyeAdaptationOptions off;
            off.quality = 0;
            off.showFlag = false;
            const render::EyeAdaptationParameters offParameters =
                render::ComputeEyeAdaptationParameters(settings, off);
            rig.eyeAdaptation = off;
            RunFrame(rig, BandsScene, 1.0, settings, ShortFrame, false, current);
            if (current.ok) {
                CheckExposure(current,
                              render::EyeAdaptationStep(offParameters.minAverageLuminance /
                                                            render::ExposureMiddleGrey,
                                                        0.0, ShortFrame, false, offParameters),
                              "eye adaptation quality 0 turns auto exposure off");
                Check(NearRelative(current.exposure[0], 1.0, ExposureTolerance),
                      "auto exposure off gives exposure 1");
            }

            // 휘도 범위 확장 끔: 밝기 = 휘도, histogram 범위 = log2 휘도.
            render::EyeAdaptationOptions narrow;
            narrow.extendLuminanceRange = false;
            render::PostSettings luminance = PlainSettings();
            luminance.exposureMinEv100 = NarrowRangeMinLuminance;
            luminance.exposureMaxEv100 = NarrowRangeMaxLuminance;
            luminance.histogramLogMin = NarrowRangeHistogramLogMin;
            luminance.histogramLogMax = NarrowRangeHistogramLogMax;
            const render::EyeAdaptationParameters narrowParameters =
                render::ComputeEyeAdaptationParameters(luminance, narrow);
            rig.eyeAdaptation = narrow;
            RunFrame(rig, BandsScene, 1.0, luminance, ShortFrame, true, current);
            if (current.ok) {
                CheckExposure(
                    current,
                    ExpectedStep(current, BandsScene, 1.0, narrowParameters, 0.0, ShortFrame, true),
                    "auto exposure without the extended luminance range equals the CPU "
                    "reference");
            }

            // 프레임 5e(PP1f1 리뷰 S2-3): 고정 노출 + 보정 커브 → 커브를 쓰지 않는다(UE
            // IsCurveLUTUsed — 노출 = 고정 배율, 보정 1).
            render::PostSettings plainCurved = PlainSettings();
            plainCurved.autoExposureBiasCurve = TestBiasCurve();
            const render::EyeAdaptationParameters fixedCurvedParameters =
                render::ComputeEyeAdaptationParameters(plainCurved, fixed);
            Check(!fixedCurvedParameters.curveLut && fixedCurvedParameters.compensationCurve == 1.0,
                  "fixed exposure uses no compensation curve");
            rig.eyeAdaptation = fixed;
            RunFrame(rig, BandsScene, 1.0, plainCurved, ShortFrame, true, current);
            if (current.ok) {
                Check(NearRelative(current.exposure[0],
                                   render::FixedExposureScale(fixedCurvedParameters),
                                   ExposureTolerance) &&
                          current.exposure[3] == 1.0f,
                      "fixed exposure ignores the exposure compensation curve");
            }

            // 프레임 5f·5g(51.4.6절 PP1f2): 휘도 가중 방식 1·2 — 색 띠 장면의 histogram = 가중 dot
            // CPU 참조이고, 그 평균이 균등 가중과 다르다.
            const render::EyeAdaptationParameters uniformParameters =
                render::ComputeEyeAdaptationParameters(settings);
            double uniformHistogram[render::PostHistogramBucketCount];
            ReferenceHistogram(TintedBandsScene, 1.0, uniformParameters, {}, uniformHistogram);
            const double uniformAverage = render::HistogramAverageLuminance(
                Span<const double>(uniformHistogram), uniformParameters);
            const int32 weightedMethods[] = {render::ExposureLuminanceMethodNtsc,
                                             render::ExposureLuminanceMethodWorkingColorSpace};
            for (const int32 method : weightedMethods) {
                render::EyeAdaptationOptions weighted;
                weighted.luminanceMethod = method;
                const render::EyeAdaptationParameters weightedParameters =
                    render::ComputeEyeAdaptationParameters(settings, weighted);
                double weightedHistogram[render::PostHistogramBucketCount];
                ReferenceHistogram(TintedBandsScene, 1.0, weightedParameters, {},
                                   weightedHistogram);
                Check(!NearRelative(render::HistogramAverageLuminance(
                                        Span<const double>(weightedHistogram), weightedParameters),
                                    uniformAverage, ExposureTolerance),
                      "the luminance method changes the histogram average of the tinted scene");
                rig.eyeAdaptation = weighted;
                RunFrame(rig, TintedBandsScene, 1.0, settings, ShortFrame, true, current);
                if (current.ok) {
                    CheckExposure(current,
                                  ExpectedStep(current, TintedBandsScene, 1.0, weightedParameters,
                                               0.0, ShortFrame, true),
                                  "the luminance method weighs the histogram exposure");
                }
            }

            // 프레임 5h: Basic + 휘도 가중 방식 1 — 장면 사슬 log 휘도 알파가 가중 dot이다.
            render::EyeAdaptationOptions basicWeighted;
            basicWeighted.methodOverride = render::ExposureOverrideBasic;
            basicWeighted.luminanceMethod = render::ExposureLuminanceMethodNtsc;
            const render::EyeAdaptationParameters basicWeightedParameters =
                render::ComputeEyeAdaptationParameters(histogramNoBloom, basicWeighted);
            rig.eyeAdaptation = basicWeighted;
            RunFrame(rig, TintedSpotsScene, 1.0, histogramNoBloom, ShortFrame, true, current);
            if (current.ok) {
                CheckExposure(current,
                              ExpectedBasicStep(current, TintedSpotsScene, 1.0,
                                                basicWeightedParameters, 0.0, ShortFrame, true,
                                                allocator),
                              "the luminance method weighs the basic exposure log luminance");
            }

            // 프레임 5i: 커브 LUT 표본 16·범위 [−5, 15] — 셰이더가 파라미터 배율·치우침으로 읽는다.
            render::EyeAdaptationOptions lutLayout;
            lutLayout.curveLutSamples = CurveLutTestSamples;
            lutLayout.curveLutMinX = CurveLutTestMinX;
            lutLayout.curveLutMaxX = CurveLutTestMaxX;
            const render::EyeAdaptationParameters lutLayoutParameters =
                render::ComputeEyeAdaptationParameters(plainCurved, lutLayout);
            Check(lutLayoutParameters.curveLut && lutLayoutParameters.curveLutSamples ==
                                                      static_cast<uint32>(CurveLutTestSamples),
                  "the curve LUT frame uses 16 samples");
            rig.eyeAdaptation = lutLayout;
            RunFrame(rig, BandsScene, 1.0, plainCurved, ShortFrame, true, current);
            if (current.ok) {
                CheckExposure(current,
                              ExpectedStep(current, BandsScene, 1.0, lutLayoutParameters, 0.0,
                                           ShortFrame, true, {}, &plainCurved),
                              "the curve LUT sample count and range scale the exposure curve");
            }

            // 프레임 5j: 커브 LUT 끔 — 흰 LUT, 보정 = 설정 보정 × 직전 평균의 CPU 커브(UE
            // GetAutoExposureCompensationFromCurve).
            render::EyeAdaptationOptions lutOff;
            lutOff.curveLut = false;
            lutOff.lastAverageSceneLuminance = static_cast<double>(CurveLutOffLastAverage);
            const render::EyeAdaptationParameters lutOffParameters =
                render::ComputeEyeAdaptationParameters(plainCurved, lutOff);
            Check(!lutOffParameters.curveLut &&
                      !NearRelative(lutOffParameters.compensationCurve, 1.0, ExposureTolerance),
                  "without the curve LUT the CPU curve of the last average is not 1");
            rig.eyeAdaptation = lutOff;
            RunFrame(rig, BandsScene, 1.0, plainCurved, ShortFrame, true, current, false,
                     CurveLutOffLastAverage);
            if (current.ok) {
                CheckExposure(current,
                              ExpectedStep(current, BandsScene, 1.0, lutOffParameters, 0.0,
                                           ShortFrame, true, {}, &plainCurved),
                              "without the curve LUT the exposure applies the CPU curve");
                Check(
                    NearRelative(current.exposure[3],
                                 lutOffParameters.compensation * lutOffParameters.compensationCurve,
                                 ExposureTolerance),
                    "without the curve LUT the compensation is the settings times the CPU "
                    "curve");
            }

            rig.eyeAdaptation = render::EyeAdaptationOptions{};
        }

        // 프레임 6: 점광 장면(view offset, fast 단) cut → bloom·표시 색 대조.
        RunFrame(rig, SpotsScene, 1.0, settings, ShortFrame, true, current);
        if (current.ok) {
            CheckExposure(current,
                          ExpectedStep(current, SpotsScene, 1.0, parameters, 0.0, ShortFrame, true),
                          "the spots scene exposure is the target after a cut");
            CheckSceneChain(current, SpotsScene, 1.0, true, allocator,
                            "the spots scene downsample chain (view offset) equals the CPU");
            CheckBloom(current, SpotsScene, 1.0, settings, allocator, bloom,
                       "the bloom of the spots scene (fast stages) equals the CPU reference");
            CheckDisplay(lut, current, SpotsScene, 1.0, settings, &bloom,
                         "the spots scene display color equals the CPU tone map");
        }

        // 프레임 7: threshold — 노출 뒤 휘도 1 아래는 bloom에 들지 않는다.
        render::PostSettings threshold = PlainSettings();
        threshold.bloomThreshold = TestBloomThreshold;
        RunFrame(rig, SpotsScene, 1.0, threshold, ShortFrame, true, current);
        if (current.ok) {
            CheckSceneChain(current, SpotsScene, 1.0, false, allocator,
                            "a thresholded bloom keeps the half resolution scene color and makes "
                            "no scene chain (the bloom setup chain is its own)");
            CheckBloom(current, SpotsScene, 1.0, threshold, allocator, bloom,
                       "the thresholded bloom equals the CPU reference");
        }

        // 프레임 8: Basic 노출(51.4.2절 PP1b2)·bloom 끔, 점광 장면 cut → 장면 사슬(소비자는 Basic
        // 하나)의 마지막 단 log 휘도 평균의 목표, histogram 없음.
        render::PostSettings basic = PlainSettings();
        basic.exposureMethod = render::AutoExposureMethod::Basic;
        basic.bloomIntensity = 0.0f;
        const render::EyeAdaptationParameters basicParameters =
            render::ComputeEyeAdaptationParameters(basic);
        RunFrame(rig, SpotsScene, 1.0, basic, ShortFrame, true, current);
        if (current.ok) {
            CheckExposure(current,
                          ExpectedBasicStep(current, SpotsScene, 1.0, basicParameters, 0.0,
                                            ShortFrame, true, allocator),
                          "the basic exposure after a cut is the target of the log luminance "
                          "average");
            CheckSceneChain(current, SpotsScene, 1.0, true, allocator,
                            "basic exposure makes the scene downsample chain without bloom");
            Check(current.histogramRows == 0, "basic exposure counts no histogram");
            CheckDisplay(lut, current, SpotsScene, 1.0, basic, nullptr,
                         "the basic exposure display color equals the CPU tone map");
        }

        // 프레임 9: Basic, 1 f-stop 밝게 1/60초 → 지수 적응(이력은 프레임 8).
        const float basicExposure = current.exposure[0];
        const bool basicOk = current.ok;
        RunFrame(rig, SpotsScene, 2.0, basic, ShortFrame, false, current);
        if (basicOk && current.ok) {
            CheckExposure(current,
                          ExpectedBasicStep(current, SpotsScene, 2.0, basicParameters,
                                            basicExposure, ShortFrame, false, allocator),
                          "the basic exposure adapts from the previous frame");
            Check(current.exposure[0] < basicExposure,
                  "the brighter scene lowers the basic exposure");
        }

        // 프레임 9a(PP1b2 리뷰 S1): Basic, 점광 장면 × 0.01 cut → 바탕이 histogram bucket 0(흑
        // bucket 가중 기본 0 — 사각형·점·선만으로 평균).
        RunFrame(rig, SpotsScene, 0.01, basic, ShortFrame, true, current);
        if (current.ok) {
            // 이 프레임이 흑 bucket 경로를 지나는지 본다(PP1b3 리뷰 N4).
            bool blackTexel = false;
            for (const double alpha : current.lastAlpha) {
                blackTexel = blackTexel || alpha < 1.0 / static_cast<double>(
                                                             render::PostHistogramBucketCount - 1);
            }

            Check(blackTexel, "the black bucket frame has texels in histogram bucket 0");
            CheckExposure(current,
                          ExpectedBasicStep(current, SpotsScene, 0.01, basicParameters, 0.0,
                                            ShortFrame, true, allocator),
                          "the basic exposure ignores black bucket texels");
        }

        // 프레임 9b(PP1b2 리뷰 N6): Basic + threshold 없는 bloom → bloom이 알파에 log 휘도가 든
        // 장면 사슬을 그대로 쓴다.
        render::PostSettings basicBloom = PlainSettings();
        basicBloom.exposureMethod = render::AutoExposureMethod::Basic;
        RunFrame(rig, SpotsScene, 1.0, basicBloom, ShortFrame, true, current);
        if (current.ok) {
            CheckBloom(current, SpotsScene, 1.0, basicBloom, allocator, bloom,
                       "the bloom over the basic exposure scene chain equals the CPU reference");
        }

        // 알 수 없는 노출 방식은 view를 그리지 않는다(PP1b2 리뷰 N4).
        CheckUnknownExposureMethod(rig);

        // 프레임 10(51.4.2절 PP1b3): histogram + 미터링 mask, bloom 끔, 띠 장면 cut → quad 가중이
        // mask인 histogram의 목표. 자동 노출만이면 half-res는 있고 장면 사슬은 없다.
        render::PostSettings unbloomed = PlainSettings();
        unbloomed.bloomIntensity = 0.0f;
        const render::ExposureMeterMask meterMask = TestMeterMask();
        RunFrame(rig, BandsScene, 1.0, unbloomed, ShortFrame, true, current, true);
        if (current.ok) {
            CheckExposure(current,
                          ExpectedStep(current, BandsScene, 1.0, parameters, 0.0, ShortFrame, true,
                                       meterMask),
                          "the meter mask weighs the histogram quads");
            // mask가 평균을 실제로 바꾸는 장면인지 본다(PP1b3 리뷰 N4).
            double maskedHistogram[render::PostHistogramBucketCount];
            double plainHistogram[render::PostHistogramBucketCount];
            ReferenceHistogram(BandsScene, 1.0, parameters, meterMask, maskedHistogram);
            ReferenceHistogram(BandsScene, 1.0, parameters, {}, plainHistogram);
            Check(!NearRelative(render::HistogramAverageLuminance(
                                    Span<const double>(maskedHistogram), parameters),
                                render::HistogramAverageLuminance(
                                    Span<const double>(plainHistogram), parameters),
                                ExposureTolerance),
                  "the meter mask changes the histogram average of the frame");
            CheckSceneChain(current, BandsScene, 1.0, false, allocator,
                            "auto exposure without bloom makes the half resolution scene color "
                            "and no scene chain");
            Check(current.bloom.width == 0, "a zero bloom intensity adds no bloom passes");
        }

        // 프레임 11: Basic + 미터링 mask, cut. 창 장면이다 — 창이 mask 가중이 낮은 왼쪽
        // 열에 있어 평균이 바뀐다(점광 장면은 마지막 단 알파가 거의 고르게 0.05라 mask가 평균을
        // 바꾸지 않았다 — batch531 d3d12).
        RunFrame(rig, WindowScene, 1.0, basic, ShortFrame, true, current, true);
        if (current.ok) {
            CheckExposure(current,
                          ExpectedBasicStep(current, WindowScene, 1.0, basicParameters, 0.0,
                                            ShortFrame, true, allocator, meterMask),
                          "the meter mask weighs the basic exposure samples");
            const usize texels = current.lastAlpha.Size();
            const Image& last = current.sceneChain[render::PostSceneChainStageCount - 1];
            Check(texels != 0 &&
                      !NearRelative(render::BasicAverageLuminance(
                                        Span<const double>(current.lastAlpha.Data(), texels),
                                        last.width, last.height, basicParameters, meterMask),
                                    render::BasicAverageLuminance(
                                        Span<const double>(current.lastAlpha.Data(), texels),
                                        last.width, last.height, basicParameters),
                                    ExposureTolerance),
                  "the meter mask changes the basic exposure average of the frame");
        }

        // 프레임 12: histogram + 보정 커브, 띠 장면 cut → 보정 × 2^커브(LUT).
        // 커브 LUT 사용 여부·배치는 커브가 있는 설정의 파라미터다(51.4.6절 PP1f2).
        render::PostSettings curved = PlainSettings();
        curved.autoExposureBiasCurve = TestBiasCurve();
        const render::EyeAdaptationParameters curvedParameters =
            render::ComputeEyeAdaptationParameters(curved);
        RunFrame(rig, BandsScene, 1.0, curved, ShortFrame, true, current);
        if (current.ok) {
            CheckExposure(current,
                          ExpectedStep(current, BandsScene, 1.0, curvedParameters, 0.0, ShortFrame,
                                       true, {}, &curved),
                          "the exposure compensation curve scales the histogram exposure");
            Check(current.exposure[3] > static_cast<float>(parameters.compensation),
                  "the compensation curve raises the compensation");
        }

        // 프레임 13: Basic + 보정 커브 + mask, 점광 장면 cut. 수동 노출은 커브를 쓰지 않는다.
        render::PostSettings basicCurved = basic;
        basicCurved.autoExposureBiasCurve = TestBiasCurve();
        const render::EyeAdaptationParameters basicCurvedParameters =
            render::ComputeEyeAdaptationParameters(basicCurved);
        RunFrame(rig, SpotsScene, 1.0, basicCurved, ShortFrame, true, current, true);
        if (current.ok) {
            CheckExposure(current,
                          ExpectedBasicStep(current, SpotsScene, 1.0, basicCurvedParameters, 0.0,
                                            ShortFrame, true, allocator, meterMask, &basicCurved),
                          "the exposure compensation curve and meter mask apply to basic "
                          "exposure");
        }

        // 수동 + 커브 + mask: 커브는 빈 histogram 평균으로 곱하고(UE IsCurveLUTUsed) mask는 읽지
        // 않는다(PP1b3 리뷰 S3).
        render::PostSettings manualCurved = manual;
        manualCurved.autoExposureBiasCurve = TestBiasCurve();
        const render::EyeAdaptationParameters manualCurvedParameters =
            render::ComputeEyeAdaptationParameters(manualCurved);
        RunFrame(rig, BandsScene, 1.0, manualCurved, ShortFrame, false, current, true);
        if (current.ok) {
            CheckExposure(current,
                          render::EyeAdaptationStep(
                              manualAverage, 0.0, ShortFrame, false, manualCurvedParameters,
                              CurveFactor(manualCurved, manualAverage, manualCurvedParameters)),
                          "manual exposure applies the compensation curve at its fixed average "
                          "and ignores the meter mask");
        }

        // 지역 노출(51.4.3절 PP1c1) — 창 장면. 프레임 14: histogram 노출 + 지역 노출(커브는 평균
        // 장면 휘도 0.5로): grid·blurred·평균 지역 노출 = CPU, readback 판 = 텍스처.
        const render::PostSettings window = WindowSettings();
        const render::EyeAdaptationParameters windowEye =
            render::ComputeEyeAdaptationParameters(window);
        RunFrame(rig, WindowScene, 1.0, window, ShortFrame, true, current, false,
                 WindowLastAverageSceneLuminance, true);
        if (current.ok) {
            CheckLocalExposureGrid(current, window, WindowLastAverageSceneLuminance, allocator,
                                   "the local exposure grid equals the CPU bilateral grid");
            CheckBlurredLogLuminance(current, window, allocator,
                                     "the blurred log luminance equals the CPU mirror Gaussian");
            const render::LocalExposureParameters local =
                WindowLocal(current, window, windowEye, WindowLastAverageSceneLuminance);
            const double expected = render::AverageLocalExposureFromHistogram(
                Span<const double>(current.histogram), current.exposure[0], current.exposure[3],
                windowEye, local);
            printf("    local exposure window: average local exposure GPU %g CPU %g\n",
                   static_cast<double>(current.averageLocalExposure), expected);
            Check(
                NearRelative(current.averageLocalExposure, expected, AverageLocalExposureTolerance),
                "the histogram average local exposure equals the CPU");
            Check(!NearRelative(expected, 1.0, ExposureTolerance),
                  "the window frame average local exposure is not 1");
            CheckReadbackBoard(current,
                               "the exposure readback board carries the exposure and average "
                               "local exposure textures");
            // 표시·bloom(51.4.3절 PP1c2): LE는 GPU grid·blurred로 CPU 식, bloom은 setup에 LE.
            LocalExposureReference reference(allocator);
            const bool referenced = BuildLocalExposureReference(
                current, window, WindowLastAverageSceneLuminance, reference);
            Check(referenced, "the local exposure display reference is built");
            if (referenced) {
                CheckBloom(current, WindowScene, 1.0, window, allocator, bloom,
                           "the local exposure bloom equals the CPU setup with local exposure",
                           &reference);
                CheckDisplay(lut, current, WindowScene, 1.0, window, &bloom,
                             "the local exposure display equals the CPU tone map", &reference);
            }
        }

        // 프레임 14a: bloom 지역 노출 적용 끔 — bloom은 지역 노출 없는 CPU bloom(장면 사슬), 표시는
        // LE를 곱한 CPU.
        RunFrame(rig, WindowScene, 1.0, window, ShortFrame, true, current, false,
                 WindowLastAverageSceneLuminance, false, false);
        if (current.ok) {
            LocalExposureReference reference(allocator);
            const bool referenced = BuildLocalExposureReference(
                current, window, WindowLastAverageSceneLuminance, reference);
            Check(referenced, "the local exposure display reference is built");
            if (referenced) {
                CheckBloom(current, WindowScene, 1.0, window, allocator, bloom,
                           "bloom without applied local exposure equals the plain CPU bloom");
                CheckDisplay(lut, current, WindowScene, 1.0, window, &bloom,
                             "the local exposure display without bloom local exposure equals "
                             "the CPU tone map",
                             &reference);
            }
        }

        // 프레임 14d(51.4.6절 PP1f2): 휘도 가중 방식 2. 회색 장면은 가중 합이 1이라 결과가 같아
        // 가중이 0이 아닌지만 본다(빈 가중이면 grid가 바닥이다 — 방식 차이는 보이지 않는다). 색 창
        // 장면(리뷰 S2-2)은 grid·blurred 휘도가 Rec.709 가중 dot인지 본다(균등 가중과 0.24 stop
        // 차).
        {
            render::EyeAdaptationOptions rec709;
            rec709.luminanceMethod = render::ExposureLuminanceMethodWorkingColorSpace;
            rig.eyeAdaptation = rec709;
            RunFrame(rig, WindowScene, 1.0, window, ShortFrame, true, current, false,
                     WindowLastAverageSceneLuminance, true);
            if (current.ok) {
                CheckLocalExposureGrid(current, window, WindowLastAverageSceneLuminance, allocator,
                                       "the local exposure grid with Rec.709 luminance weights "
                                       "equals the CPU",
                                       rec709);
                LocalExposureReference reference(allocator);
                const bool referenced = BuildLocalExposureReference(
                    current, window, WindowLastAverageSceneLuminance, reference, rec709);
                Check(referenced, "the local exposure display reference is built");
                if (referenced) {
                    CheckBloom(current, WindowScene, 1.0, window, allocator, bloom,
                               "the local exposure bloom with Rec.709 luminance weights equals "
                               "the CPU",
                               &reference);
                    CheckDisplay(lut, current, WindowScene, 1.0, window, &bloom,
                                 "the local exposure display with Rec.709 luminance weights "
                                 "equals the CPU",
                                 &reference);
                }
            }

            double tintedLuminance = 0.0;
            render::EyeAdaptationParameters rec709Eye =
                render::ComputeEyeAdaptationParameters(window, rec709);
            for (uint32 channel = 0; channel < 3; ++channel) {
                tintedLuminance +=
                    TintedWindowScene.tint[channel] * rec709Eye.luminanceWeights[channel];
            }

            RunFrame(rig, TintedWindowScene, 1.0, window, ShortFrame, true, current, false,
                     WindowLastAverageSceneLuminance);
            if (current.ok) {
                CheckLocalExposureGrid(current, window, WindowLastAverageSceneLuminance, allocator,
                                       "the local exposure grid of the tinted window is the "
                                       "Rec.709 weighted luminance",
                                       rec709, WindowBright * tintedLuminance);
                CheckBlurredLogLuminance(current, window, allocator,
                                         "the blurred log luminance of the tinted window is the "
                                         "Rec.709 weighted luminance",
                                         rec709);
            }

            rig.eyeAdaptation = render::EyeAdaptationOptions{};
        }

        // 프레임 14e–14h(51.4.6절 PP1f3): 처리 해상도 1/4·1/8과 축소 품질(half 넷 평균·사슬
        // bilinear 하나). 띠 장면 histogram 노출(입력 = 처리 해상도) = CPU,
        // half·quarter·eighth·장면 사슬· bloom(지수 계획)·표시 = CPU, 점광 장면 Basic 알파 = CPU,
        // 창 장면 지역 노출 grid·blurred (1/32 단)·bloom(setup에 LE)·표시 = CPU.
        {
            struct ProcessingCase {
                Processing processing;
                const char* name;
            };
            const ProcessingCase processingCases[] = {
                {{render::PostProcessingResolution::Quarter, render::BloomDownsampleMode::Bilinear,
                  render::BloomDownsampleMode::High},
                 "quarter resolution"},
                {{render::PostProcessingResolution::Eighth, render::BloomDownsampleMode::Bilinear,
                  render::BloomDownsampleMode::High},
                 "eighth resolution"},
                {{render::PostProcessingResolution::Half, render::BloomDownsampleMode::High,
                  render::BloomDownsampleMode::Bilinear},
                 "four-sample downsample with a bilinear chain"},
                {{render::PostProcessingResolution::Quarter, render::BloomDownsampleMode::High,
                  render::BloomDownsampleMode::Bilinear},
                 "quarter resolution four-sample downsample with a bilinear chain"}};
            render::PostSettings processingBasic = PlainSettings();
            processingBasic.exposureMethod = render::AutoExposureMethod::Basic;
            processingBasic.bloomIntensity = 0.0f;
            const render::EyeAdaptationParameters processingBasicParameters =
                render::ComputeEyeAdaptationParameters(processingBasic);
            for (const ProcessingCase& processingCase : processingCases) {
                rig.processing = processingCase.processing;
                char what[192];
                RunFrame(rig, BandsScene, 1.0, settings, ShortFrame, true, current);
                if (current.ok) {
                    (void)snprintf(what, sizeof(what), "the %s histogram exposure equals the CPU",
                                   processingCase.name);
                    CheckExposure(current,
                                  ExpectedProcessingStep(current, BandsScene, 1.0, parameters, 0.0,
                                                         ShortFrame, true, allocator),
                                  what);
                    (void)snprintf(what, sizeof(what),
                                   "the %s half, quarter and eighth scene colors equal the CPU",
                                   processingCase.name);
                    CheckLowRes(current, BandsScene, 1.0, allocator, what);
                    (void)snprintf(what, sizeof(what),
                                   "the %s scene downsample chain equals the CPU",
                                   processingCase.name);
                    CheckSceneChain(current, BandsScene, 1.0, true, allocator, what);
                    (void)snprintf(what, sizeof(what), "the %s bloom equals the CPU",
                                   processingCase.name);
                    CheckBloom(current, BandsScene, 1.0, settings, allocator, bloom, what);
                    (void)snprintf(what, sizeof(what), "the %s display equals the CPU tone map",
                                   processingCase.name);
                    CheckDisplay(lut, current, BandsScene, 1.0, settings, &bloom, what);
                }

                RunFrame(rig, SpotsScene, 1.0, processingBasic, ShortFrame, true, current);
                if (current.ok) {
                    (void)snprintf(what, sizeof(what),
                                   "the %s basic exposure is the CPU log luminance target",
                                   processingCase.name);
                    CheckExposure(current,
                                  ExpectedBasicStep(current, SpotsScene, 1.0,
                                                    processingBasicParameters, 0.0, ShortFrame,
                                                    true, allocator),
                                  what);
                    (void)snprintf(what, sizeof(what),
                                   "the %s basic exposure scene chain equals the CPU",
                                   processingCase.name);
                    CheckSceneChain(current, SpotsScene, 1.0, true, allocator, what);
                }

                RunFrame(rig, WindowScene, 1.0, window, ShortFrame, true, current, false,
                         WindowLastAverageSceneLuminance);
                if (current.ok) {
                    (void)snprintf(what, sizeof(what), "the %s local exposure grid equals the CPU",
                                   processingCase.name);
                    // 창(버퍼 x 60–140)은 1/2에서 타일 둘에 걸치고 1/4(x 15–35 texel)에서는 타일
                    // 0에만 들어간다(1/8은 타일 하나).
                    const uint32 minFilledTiles = processingCase.processing.resolution ==
                                                          render::PostProcessingResolution::Half
                                                      ? 2u
                                                      : 1u;
                    CheckLocalExposureGrid(current, window, WindowLastAverageSceneLuminance,
                                           allocator, what, {}, WindowBright, minFilledTiles);
                    (void)snprintf(what, sizeof(what),
                                   "the %s blurred log luminance equals the CPU",
                                   processingCase.name);
                    CheckBlurredLogLuminance(current, window, allocator, what);
                    LocalExposureReference reference(allocator);
                    const bool referenced = BuildLocalExposureReference(
                        current, window, WindowLastAverageSceneLuminance, reference);
                    Check(referenced, "the local exposure display reference is built");
                    if (referenced) {
                        (void)snprintf(what, sizeof(what),
                                       "the %s local exposure bloom equals the CPU",
                                       processingCase.name);
                        CheckBloom(current, WindowScene, 1.0, window, allocator, bloom, what,
                                   &reference);
                        (void)snprintf(what, sizeof(what),
                                       "the %s local exposure display equals the CPU",
                                       processingCase.name);
                        CheckDisplay(lut, current, WindowScene, 1.0, window, &bloom, what,
                                     &reference);
                    }
                }
            }

            rig.processing = Processing{};
        }

        // 프레임 14i(51.4.6절 PP1f4): illuminance 노출. histogram이 illuminance 텍스처(축소 1·2·3,
        // 가중 (1, 0, 0))를 세고, 텍스처가 없으면 전체 해상도 장면 색(NTSC 가중)을 센다. 진단
        // 출력은 센 휘도다. Basic 노출은 텍스처를 읽지 않는다.
        {
            struct IlluminanceCase {
                const char* name;
                bool texture;
                bool debug;
                int32 factor;
            };
            const IlluminanceCase illuminanceCases[] = {
                {"half resolution illuminance", true, false, 2},
                {"full resolution illuminance with the debug output", true, true, 1},
                {"third resolution illuminance", true, false, 3},
                {"full resolution scene color with the debug output", false, true, 2}};
            for (const IlluminanceCase& entry : illuminanceCases) {
                render::EyeAdaptationOptions options;
                options.luminanceMethod = render::ExposureLuminanceMethodNtsc;
                options.illuminance.ignoreMaterials = true;
                options.illuminance.downscaleFactor = entry.factor;
                options.illuminance.debugOutput = entry.debug;
                options.illuminance.usePrecalculatedIlluminance = entry.texture;
                rig.eyeAdaptation = options;
                rig.illuminanceTexture = entry.texture;
                RunFrame(rig, TintedBandsScene, 1.0, settings, ShortFrame, true, current);
                Image image(allocator);
                const bool built = BuildIlluminanceImage(TintedBandsScene, 1.0, entry.factor,
                                                         entry.texture, image);
                Check(built, "the illuminance reference is built");
                if (!current.ok || !built) {
                    continue;
                }

                render::EyeAdaptationParameters weights =
                    render::ComputeEyeAdaptationParameters(settings, options);
                if (entry.texture) {
                    weights.luminanceWeights[0] = 1.0;
                    weights.luminanceWeights[1] = 0.0;
                    weights.luminanceWeights[2] = 0.0;
                }

                double reference[render::PostHistogramBucketCount] = {};
                ReferenceHistogramFromImage(image, weights, {}, reference);
                char what[160];
                (void)snprintf(what, sizeof(what),
                               "the histogram exposure of the %s equals the CPU", entry.name);
                CheckExposure(
                    current,
                    HistogramStep(current, reference, weights, 0.0, ShortFrame, true, nullptr),
                    what);
                Check(current.histogramDebug.IsEmpty() != entry.debug &&
                          (!entry.debug ||
                           current.histogramDebugSize == IntVec2(image.width, image.height)),
                      "the histogram debug output exists only when it is enabled");
                uint32 badDebug = 0;
                // 네 texel 묶음이 안 되는 끝 행·열은 세지 않는다.
                for (int32 y = 0; entry.debug && y < image.height / 2 * 2; ++y) {
                    for (int32 x = 0; x < image.width / 2 * 2; ++x) {
                        double weighted = 0.0;
                        for (uint32 channel = 0; channel < 3; ++channel) {
                            weighted += image.At(x, y, channel) / PreExposure *
                                        weights.luminanceWeights[channel];
                        }

                        const double counted =
                            current.histogramDebug[static_cast<usize>(y) *
                                                       static_cast<usize>(image.width) +
                                                   static_cast<usize>(x)];
                        badDebug += NearRelative(counted, math::Max(weighted, weights.luminanceMin),
                                                 ExposureTolerance)
                                        ? 0u
                                        : 1u;
                    }
                }

                Check(badDebug == 0, "the histogram debug output is the counted luminance");
            }

            // Basic 노출은 illuminance를 쓰지 않는다(UE IsAutoExposureUsingIlluminanceEnabled).
            render::PostSettings basicIlluminance = PlainSettings();
            basicIlluminance.exposureMethod = render::AutoExposureMethod::Basic;
            basicIlluminance.bloomIntensity = 0.0f;
            rig.eyeAdaptation = render::EyeAdaptationOptions{};
            rig.eyeAdaptation.illuminance.ignoreMaterials = true;
            rig.illuminanceTexture = true;
            RunFrame(rig, SpotsScene, 1.0, basicIlluminance, ShortFrame, true, current);
            if (current.ok) {
                CheckExposure(
                    current,
                    ExpectedBasicStep(current, SpotsScene, 1.0,
                                      render::ComputeEyeAdaptationParameters(basicIlluminance), 0.0,
                                      ShortFrame, true, allocator),
                    "basic exposure ignores the illuminance texture");
            }

            rig.eyeAdaptation = render::EyeAdaptationOptions{};
            rig.illuminanceTexture = false;
        }

        // 프레임 14b: sharpen — HDR 가장자리 배율에 LE를 곱한다(UE :475). 노출 보정 −4로 창이
        // 포화하지 않게 하고(batch533 d3d12: 기본 노출에서 창 표시가 포화해 sharpen이 byte를 바꾸지
        // 않았다), 창 계단(20 → 30)은 LE 없이는 mask 0, LE를 곱하면 mask > 0이 되게 둔다(detail
        // 1·highlight 대비 0.2 — 리뷰 S2-1).
        render::PostSettings windowSharpen = window;
        windowSharpen.sharpen = WindowSharpen;
        windowSharpen.exposureBias = WindowSharpenExposureBias;
        windowSharpen.localExposureDetailStrength = WindowSharpenDetailStrength;
        windowSharpen.localExposureHighlightContrastScale = WindowSharpenHighlightContrast;
        RunFrame(rig, WindowScene, 1.0, windowSharpen, ShortFrame, true, current, false,
                 WindowLastAverageSceneLuminance);
        if (current.ok) {
            LocalExposureReference reference(allocator);
            const bool referenced = BuildLocalExposureReference(
                current, windowSharpen, WindowLastAverageSceneLuminance, reference);
            Check(referenced, "the local exposure display reference is built");
            if (referenced) {
                CheckBloom(current, WindowScene, 1.0, windowSharpen, allocator, bloom,
                           "the sharpened frame bloom equals the CPU setup with local exposure",
                           &reference);
                CheckDisplay(lut, current, WindowScene, 1.0, windowSharpen, &bloom,
                             "the sharpened local exposure display equals the CPU tone map",
                             &reference);
            }

            // 창 계단 두 픽셀의 진단(가장자리 배율·LE·mask)과, 가장자리 배율에 LE를 곱하는 CPU와
            // 곱하지 않는 CPU가 허용보다 크게 다른지(시험 설계 확인 — 다르면 위 표시 Check가 LE
            // 곱을 가려낸다).
            const int32 stepY = (WindowMinY + WindowMaxY) / 2;
            for (int32 stepX = WindowStepX - 1; referenced && stepX <= WindowStepX; ++stepX) {
                const double u = (stepX - WindowScene.viewMinX + 0.5) / WindowScene.viewWidth;
                const double v = (stepY - WindowScene.viewMinY + 0.5) / WindowScene.viewHeight;
                const double gray = SceneTexel(WindowScene, stepX, stepY, 1.0) / PreExposure;
                const double color[3] = {gray, gray, gray};
                const double factor = reference.At(color, current.exposure[0], u, v);
                const double delta =
                    math::Abs(SceneTexel(WindowScene, WindowStepX, stepY, 1.0) -
                              SceneTexel(WindowScene, WindowStepX - 1, stepY, 1.0));
                const double edge = current.exposure[0] / PreExposure * delta;
                int sharpened[3];
                int plain[3];
                ExpectedDisplay(lut, WindowScene, stepX, stepY, 1.0, current.exposure[0],
                                windowSharpen, &bloom, sharpened, &reference);
                ExpectedDisplay(lut, WindowScene, stepX, stepY, 1.0, current.exposure[0],
                                windowSharpen, &bloom, plain, &reference, false);
                const usize base = (static_cast<usize>(stepY) * WindowScene.width + stepX) * 4;
                printf("    sharpen step (%d, %d): exposure %g LE %g edge %g mask %g (no LE %g) "
                       "CPU %d no-LE edge %d GPU %d\n",
                       stepX, stepY, static_cast<double>(current.exposure[0]), factor,
                       edge * factor, Saturate(1.0 - edge * factor), Saturate(1.0 - edge),
                       sharpened[0], plain[0], current.display[base]);
            }

            const bool cpuChanged =
                referenced && SharpenSeparatesLocalExposure(lut, current, WindowScene,
                                                            windowSharpen, &bloom, reference);
            Check(cpuChanged, "the sharpen frame separates the local exposure edge factor from "
                              "the plain edge factor beyond the display tolerance");
        }

        // 프레임 14c: threshold + 지역 노출 — setup이 LE를 먼저 곱하고 그 색으로 threshold를
        // 정한다(UE PostProcessBloom.usf:43–61, PP1c2 리뷰 S2).
        render::PostSettings windowThreshold = window;
        windowThreshold.bloomThreshold = TestBloomThreshold;
        RunFrame(rig, WindowScene, 1.0, windowThreshold, ShortFrame, true, current, false,
                 WindowLastAverageSceneLuminance);
        if (current.ok) {
            LocalExposureReference reference(allocator);
            const bool referenced = BuildLocalExposureReference(
                current, windowThreshold, WindowLastAverageSceneLuminance, reference);
            Check(referenced, "the local exposure display reference is built");
            if (referenced) {
                CheckBloom(current, WindowScene, 1.0, windowThreshold, allocator, bloom,
                           "the threshold bloom applies local exposure before the threshold",
                           &reference);
                CheckDisplay(lut, current, WindowScene, 1.0, windowThreshold, &bloom,
                             "the threshold local exposure display equals the CPU tone map",
                             &reference);
            }
        }

        // 프레임 15: Basic + 지역 노출 — 평균 지역 노출 = CPU(GPU 사슬 마지막 단 알파로).
        render::PostSettings windowBasic = window;
        windowBasic.exposureMethod = render::AutoExposureMethod::Basic;
        const render::EyeAdaptationParameters windowBasicEye =
            render::ComputeEyeAdaptationParameters(windowBasic);
        RunFrame(rig, WindowScene, 1.0, windowBasic, ShortFrame, true, current);
        if (current.ok) {
            const Image& last = current.sceneChain[render::PostSceneChainStageCount - 1];
            const render::LocalExposureParameters local =
                WindowLocal(current, windowBasic, windowBasicEye, 0.0f);
            const double expected = render::AverageLocalExposureBasic(
                Span<const double>(current.lastAlpha.Data(), current.lastAlpha.Size()), last.width,
                last.height, current.exposure[0], current.exposure[3], windowBasicEye, local);
            Check(NearRelative(current.averageLocalExposure, expected,
                               AverageLocalExposureTolerance) &&
                      !NearRelative(expected, 1.0, ExposureTolerance),
                  "the basic average local exposure equals the CPU");
            Check(current.gridTiles.x > 0, "basic exposure with local exposure builds the grid");
        }

        // 프레임 16: 수동 + 지역 노출 — grid는 있고 평균 지역 노출은 1(빈 histogram — UE).
        render::PostSettings windowManual = window;
        windowManual.exposureMethod = render::AutoExposureMethod::Manual;
        windowManual.bloomIntensity = 0.0f;
        RunFrame(rig, WindowScene, 1.0, windowManual, ShortFrame, true, current);
        if (current.ok) {
            CheckLocalExposureGrid(current, windowManual, 0.0f, allocator,
                                   "manual exposure still builds the local exposure grid");
            Check(current.averageLocalExposure == 1.0f,
                  "manual exposure has average local exposure 1 (empty histogram)");
        }

        // 프레임 16a: 수동 + 지역 노출 + 노출 보정 2 — middle grey 보정이 노출 보정을 나눠
        // 상쇄한다(UE GetLocalExposureParameters AEM_Manual, PP1c2 리뷰 S2). 표시·bloom = CPU(LE는
        // GPU 노출 w로).
        render::PostSettings windowManualBias = window;
        windowManualBias.exposureMethod = render::AutoExposureMethod::Manual;
        windowManualBias.exposureBias = WindowManualExposureBias;
        RunFrame(rig, WindowScene, 1.0, windowManualBias, ShortFrame, true, current);
        if (current.ok) {
            LocalExposureReference reference(allocator);
            const bool referenced =
                BuildLocalExposureReference(current, windowManualBias, 0.0f, reference);
            Check(referenced, "the local exposure display reference is built");
            if (referenced) {
                Check(!NearRelative(reference.local.middleGreyCompensation, 1.0, ExposureTolerance),
                      "manual exposure divides the middle grey compensation by the exposure "
                      "compensation");
                CheckBloom(current, WindowScene, 1.0, windowManualBias, allocator, bloom,
                           "the manual local exposure bloom equals the CPU setup", &reference);
                CheckDisplay(lut, current, WindowScene, 1.0, windowManualBias, &bloom,
                             "the manual local exposure display equals the CPU tone map",
                             &reference);
            }
        }

        // 프레임 17: blend 0 — grid만, blurred 없음.
        render::PostSettings windowSharp = window;
        windowSharp.localExposureBlurredLuminanceBlend = 0.0f;
        RunFrame(rig, WindowScene, 1.0, windowSharp, ShortFrame, true, current);
        if (current.ok) {
            Check(current.gridTiles.x > 0 && current.blurred.width == 0,
                  "blurred luminance blend 0 builds the grid without the blurred luminance");
        }

        // 프레임 17a: kernel 150% — 단 4 폭 10에서 반경 7.5라 fast blur(가로 폭 반, UE
        // IsFastBlurEnabled — 1080p 기본 경로)에 mirror 주소를 대조한다(PP1c1 리뷰 S2).
        render::PostSettings windowWide = window;
        windowWide.localExposureBlurredLuminanceKernelSizePercent = WindowFastBlurKernelPercent;
        RunFrame(rig, WindowScene, 1.0, windowWide, ShortFrame, true, current);
        if (current.ok) {
            const double radius = render::BloomBlurRadius(
                current.blurred.width, static_cast<double>(WindowFastBlurKernelPercent));
            Check(radius >= render::PostBloomFastBlurRadius,
                  "the wide kernel frame takes the fast blur path");
            CheckBlurredLogLuminance(current, windowWide, allocator,
                                     "the fast blurred log luminance equals the CPU mirror "
                                     "Gaussian");
        }

        // 프레임 18·18a: Fusion(51.4.4절 PP1d) — 기본(단 16 → 8, 목표 0.5)과 단 3·목표 0.4. setup =
        // CPU(GPU 노출로), 결과 = CPU 피라미드(GPU 단 0 노출·가중으로), grid 없음·평균 지역 노출 1,
        // bloom은 지역 노출 없는 CPU, 표시 = CPU(LE는 GPU fusion 결과로).
        render::PostSettings windowFusion = window;
        windowFusion.localExposureMethod = render::LocalExposureMethod::Fusion;
        // 프레임 18b(리뷰 S2): 텍스처 320 × 256·view 300 × 180 — 단 상한은 텍스처 extent로
        // 9다(view로 세면 8 — UE :421). 프레임 18c: sharpen + Fusion(가장자리 배율에 Fusion LE —
        // 14b처럼 노출 보정 −4로 창 포화를 풀고 CPU 두 갈래 판별, PP1e1 리뷰 S3-1). 프레임 18d:
        // 수동 + 노출 보정 2
        // + Fusion.
        render::PostSettings windowFusionSharpen = windowFusion;
        windowFusionSharpen.sharpen = WindowSharpen;
        windowFusionSharpen.exposureBias = WindowSharpenExposureBias;
        // highlight 대비 0.5(노출 배율 2⁻³)면 창 Fusion LE ≈ 0.28이라 LE 곱한 가장자리 배율도 1을
        // 넘는다(batch536) — 14b처럼 0.2(2^−4.8)로 둔다.
        windowFusionSharpen.localExposureHighlightContrastScale = WindowSharpenHighlightContrast;
        render::PostSettings windowFusionManual = windowFusion;
        windowFusionManual.exposureMethod = render::AutoExposureMethod::Manual;
        windowFusionManual.exposureBias = WindowManualExposureBias;
        struct FusionCase {
            int32 levels;
            float target;
            uint32 mipCount;
            const SceneDesc* scene;
            const render::PostSettings* settings;
            const char* name;
            // 휘도 가중 방식(51.4.6절 PP1f2 — 회색 장면이라 가중 합 1로 결과가 같아 setup 가중이
            // 0이 아닌지만 본다, 방식 차이는 보이지 않는다)이다.
            int32 luminanceMethod = render::ExposureLuminanceMethodUniform;
        };
        const FusionCase fusionCases[] = {
            {render::DefaultExposureFusionLevels, render::DefaultExposureFusionTargetLuminance,
             WindowFusionMipCount, &WindowScene, &windowFusion, "default"},
            {WindowFusionLevels, WindowFusionTarget, static_cast<uint32>(WindowFusionLevels),
             &WindowScene, &windowFusion, "levels 3 target 0.4"},
            {render::DefaultExposureFusionLevels, render::DefaultExposureFusionTargetLuminance,
             WindowTallFusionMipCount, &WindowTallScene, &windowFusion, "tall texture"},
            {render::DefaultExposureFusionLevels, render::DefaultExposureFusionTargetLuminance,
             WindowFusionMipCount, &WindowScene, &windowFusionSharpen, "sharpen"},
            {render::DefaultExposureFusionLevels, render::DefaultExposureFusionTargetLuminance,
             WindowFusionMipCount, &WindowScene, &windowFusionManual, "manual bias 2"},
            {render::DefaultExposureFusionLevels, render::DefaultExposureFusionTargetLuminance,
             WindowFusionMipCount, &WindowScene, &windowFusion, "Rec.709 luminance weights",
             render::ExposureLuminanceMethodWorkingColorSpace}};
        for (const FusionCase& fusionCase : fusionCases) {
            const SceneDesc& fusionScene = *fusionCase.scene;
            const render::PostSettings& fusionSettings = *fusionCase.settings;
            rig.fusionLevels = fusionCase.levels;
            rig.fusionTarget = fusionCase.target;
            rig.eyeAdaptation.luminanceMethod = fusionCase.luminanceMethod;
            RunFrame(rig, fusionScene, 1.0, fusionSettings, ShortFrame, true, current);
            if (!current.ok) {
                continue;
            }

            printf("    exposure fusion %s: levels %u\n", fusionCase.name, current.fusionLevels);
            Check(current.fusionLevels == fusionCase.mipCount,
                  "the exposure fusion pyramid has the clamped level count");
            Check(current.gridTiles.x == 0 && current.blurred.width == 0 &&
                      current.averageLocalExposure == 1.0f,
                  "Fusion has no bilateral grid and average local exposure 1");
            CheckFusionSetup(current, fusionScene, 1.0, fusionSettings,
                             static_cast<double>(fusionCase.target),
                             "the exposure fusion setup equals the CPU exposures and weights");
            CheckFusionBlend(current, fusionScene, allocator,
                             "the exposure fusion blend equals the CPU Laplacian pyramid");
            CheckBloom(current, fusionScene, 1.0, fusionSettings, allocator, bloom,
                       "Fusion bloom equals the plain CPU bloom");
            LocalExposureReference reference(allocator);
            reference.eye = render::ComputeEyeAdaptationParameters(fusionSettings);
            reference.fusion = &current.fusion;
            CheckDisplay(lut, current, fusionScene, 1.0, fusionSettings, &bloom,
                         "the exposure fusion display equals the CPU tone map", &reference);
            if (fusionCase.settings == &windowFusionSharpen) {
                Check(SharpenSeparatesLocalExposure(lut, current, fusionScene, fusionSettings,
                                                    &bloom, reference),
                      "the Fusion sharpen frame separates the local exposure edge factor from the "
                      "plain edge factor beyond the display tolerance");
            }

            // 창 안 한 픽셀의 LE가 1이 아니다(Fusion이 실제로 압축한다).
            const int32 probeX = WindowMinX + (WindowStepX - WindowMinX) / 2;
            const int32 probeY = (WindowMinY + WindowMaxY) / 2;
            const double gray = SceneTexel(fusionScene, probeX, probeY, 1.0) / PreExposure;
            const double color[3] = {gray, gray, gray};
            const double probe =
                reference.At(color, current.exposure[0],
                             (probeX - fusionScene.viewMinX + 0.5) / fusionScene.viewWidth,
                             (probeY - fusionScene.viewMinY + 0.5) / fusionScene.viewHeight);
            printf("    exposure fusion %s: window local exposure %g\n", fusionCase.name, probe);
            Check(!NearRelative(probe, 1.0, ExposureTolerance),
                  "exposure fusion changes the window local exposure");
        }

        rig.fusionLevels = render::DefaultExposureFusionLevels;
        rig.fusionTarget = render::DefaultExposureFusionTargetLuminance;
        rig.eyeAdaptation = render::EyeAdaptationOptions{};

        // 프레임 20–23: 지역 노출 가시화(51.4.5절 PP1e2). 방식마다 표시 = CPU(같은 식 — GPU
        // 노출·grid· blurred·fusion·가시화 입력 LDR, 허용 2, 문턱 모호 픽셀 건너뜀), Overview는 칸
        // = CPU, 칸 섞은 중간 = CPU 섞기, 표시 = 중간 + 이름 글자(canvas CPU 식).
        {
            using Mode = render::LocalExposureVisualizationMode;
            render::PostSettings windowFxaa = window;
            windowFxaa.antiAliasing = render::AntiAliasingMethod::Fxaa;
            const render::PostSettings plainVisualize = PlainSettings();
            struct VisualizeCase {
                const render::PostSettings* settings;
                Mode mode;
                bool varied;
                const char* name;
                const SceneDesc* scene = &WindowScene;
                // grid 무효(Σ 가중 < 0.001 — 빨강) 픽셀이 있어야 하는가다.
                bool requireInvalid = false;
                // 처리 해상도(51.4.6절 PP1f3 — grid 유효 크기가 처리 해상도를 따른다)다.
                Processing processing = {};
            };
            const VisualizeCase visualizeCases[] = {
                {&window, Mode::LocalExposure, true, "bilateral local exposure"},
                {&window, Mode::Thresholds, true, "bilateral thresholds"},
                {&window, Mode::BaseLuminance, true, "bilateral base luminance"},
                {&window, Mode::DetailLuminance, true, "bilateral detail luminance"},
                {&window, Mode::ValidLookup, true, "bilateral valid lookup"},
                // 설정이 지역 노출 끔(대비·detail 1)이어도 가시화가 켠다 — GPU가 강제로 만든 grid를
                // 읽는다(유효 표시 = LDR과 초록 반반).
                {&plainVisualize, Mode::ValidLookup, true, "forced local exposure grid lookup"},
                // Spots 장면은 half-res에서 평균되어 사라진 점의 bin이 비어 빨강이 나온다.
                {&window, Mode::ValidLookup, true, "bilateral valid lookup with empty bins",
                 &SpotsScene, true},
                {&window,
                 Mode::ValidLookup,
                 true,
                 "bilateral valid lookup at quarter resolution",
                 &WindowScene,
                 false,
                 {render::PostProcessingResolution::Quarter, render::BloomDownsampleMode::Bilinear,
                  render::BloomDownsampleMode::High}},
                {&windowFxaa, Mode::Thresholds, true, "thresholds after FXAA"},
                {&windowFusion, Mode::LocalExposure, true, "fusion local exposure"},
                {&windowFusion, Mode::Thresholds, true, "fusion thresholds"},
                {&windowFusion, Mode::FusionBase, true, "fusion base"},
                {&windowFusion, Mode::FusionShadows, true, "fusion shadows"},
                {&windowFusion, Mode::FusionHighlights, true, "fusion highlights"},
                {&windowFusion, Mode::FusionWeights, true, "fusion weights"},
                {&windowFusion, Mode::BaseLuminance, false, "fusion base luminance (black)"},
                {&window, Mode::Overview, true, "bilateral overview"},
                {&windowFusion, Mode::Overview, true, "fusion overview"},
                {&window, Mode::Overview, true, "bilateral overview of an odd view",
                 &WindowOddScene}};
            rig.visualize = true;
            for (const VisualizeCase& visualizeCase : visualizeCases) {
                const SceneDesc& visualizeScene = *visualizeCase.scene;
                const IntVec2 viewMin(visualizeScene.viewMinX, visualizeScene.viewMinY);
                const IntVec2 viewSize(visualizeScene.viewWidth, visualizeScene.viewHeight);
                rig.visualizeMode = static_cast<int32>(visualizeCase.mode);
                rig.processing = visualizeCase.processing;
                RunFrame(rig, visualizeScene, 1.0, *visualizeCase.settings, ShortFrame, true,
                         current);
                rig.processing = Processing{};
                if (!current.ok) {
                    continue;
                }

                char what[128];
                (void)snprintf(what, sizeof(what),
                               "the local exposure visualization %s equals the CPU reference",
                               visualizeCase.name);
                VisualizeReference reference(allocator);
                const bool built = BuildVisualizeReference(current, visualizeScene,
                                                           *visualizeCase.settings, reference);
                Check(built, "the local exposure visualization reference is built");
                if (!built) {
                    continue;
                }

                if (visualizeCase.requireInvalid) {
                    uint32 invalid = 0;
                    for (int32 y = 0; y < viewSize.y; ++y) {
                        for (int32 x = 0; x < viewSize.x; ++x) {
                            double value[3];
                            VisualizeDiagnostics diagnostics;
                            if (ExpectedVisualizePixel(reference, visualizeCase.mode, viewMin,
                                                       viewSize, x, y, value, &diagnostics) &&
                                diagnostics.grid[1] < render::LocalExposureGridMinWeight) {
                                ++invalid;
                            }
                        }
                    }

                    printf("    %s: %u invalid grid lookups\n", visualizeCase.name, invalid);
                    Check(invalid > 0, "the valid lookup frame has empty grid bins (red)");
                }

                if (visualizeCase.mode != Mode::Overview) {
                    CheckVisualizeImage(reference, visualizeCase.mode, current.display,
                                        static_cast<int32>(visualizeScene.width), viewMin, viewSize,
                                        visualizeCase.varied, what);
                    continue;
                }

                render::LocalExposureOverviewTile tiles[render::LocalExposureOverviewMaxTiles];
                const uint32 count = render::LocalExposureOverviewTiles(
                    reference.fusion, Span<render::LocalExposureOverviewTile>(tiles));
                const IntVec2 tileTexture = render::LocalExposureOverviewTileTextureSize(viewSize);
                Check(current.visualizeTileCount == count &&
                          current.visualizeOverview.Size() ==
                              static_cast<usize>(viewSize.x) * viewSize.y * 4,
                      "the overview tiles and intermediate are produced");
                if (current.visualizeTileCount != count) {
                    continue;
                }

                for (uint32 index = 0; index < count; ++index) {
                    CheckVisualizeImage(reference, tiles[index].mode, current.visualizeTiles[index],
                                        tileTexture.x, IntVec2(0, 0), tileTexture, true, what);
                }

                CheckVisualizeOverview(current, visualizeScene, reference.fusion,
                                       "the overview blends the tiles over the LDR like the CPU");
                render::PostCanvasText labels;
                const uint32 labelCount =
                    render::AddLocalExposureOverviewLabels(labels, viewSize, reference.local.local);
                Check(labelCount == count, "the overview labels every tile");
                uint32 bad = 0;
                for (int32 y = 0; y < viewSize.y; ++y) {
                    for (int32 x = 0; x < viewSize.x; ++x) {
                        int expected[3];
                        bool exact = true;
                        ExpectedCanvasPixel(labels, x, y, expected, exact,
                                            current.visualizeOverview.Data(), viewSize.x);
                        const uint8* got =
                            current.display.Data() +
                            (static_cast<usize>(y + viewMin.y) * visualizeScene.width + x +
                             viewMin.x) *
                                4;
                        for (uint32 channel = 0; channel < 3; ++channel) {
                            const int difference =
                                static_cast<int>(got[channel]) - expected[channel];
                            if (difference > VisualizeTolerance ||
                                -difference > VisualizeTolerance) {
                                if (bad == 0) {
                                    printf("    overview label pixel (%d, %d) channel %u: GPU %d "
                                           "CPU %d\n",
                                           x, y, channel, got[channel], expected[channel]);
                                }

                                ++bad;
                            }
                        }
                    }
                }

                Check(bad == 0, "the overview display draws the tile labels over the intermediate");
            }

            rig.visualize = false;
            rig.visualizeMode = 0;
        }

        // 프레임 24–: HDR 가시화(51.4.5절 PP1e3). PS 출력 중간 = CPU(같은 식 — GPU 노출·축소
        // histogram· PS 입력 LDR, 허용 2·tone 곡선 띠 8, 모호 픽셀 건너뜀 1% 이하), 표시 = 중간 +
        // 글자 줄(canvas CPU 식), 축소 histogram = 행 합. 방식 0·1(낮은·높은 백분율 색 둘
        // 다)·2(배율 2)·3(검정), Basic·수동 노출(histogram 강제), illuminance 계, FXAA 뒤, 지역
        // 노출 가시화 앞(그 LDR 입력 = HDR 단 출력), 알파 전파·반전.
        {
            const render::PostSettings hdrPlain = PlainSettings();
            render::PostSettings hdrBasic = hdrPlain;
            hdrBasic.exposureMethod = render::AutoExposureMethod::Basic;
            render::PostSettings hdrManual = hdrPlain;
            hdrManual.exposureMethod = render::AutoExposureMethod::Manual;
            render::PostSettings hdrManualCurved = hdrManual;
            hdrManualCurved.autoExposureBiasCurve = TestBiasCurve();
            render::PostSettings hdrFxaa = hdrPlain;
            hdrFxaa.antiAliasing = render::AntiAliasingMethod::Fxaa;
            render::PostSettings hdrAlpha = hdrPlain;
            hdrAlpha.propagateAlpha = true;
            struct HdrCase {
                const render::PostSettings* settings;
                int32 debugType;
                float luminanceScale;
                bool illuminance;
                const char* name;
                bool alphaInvert = false;
                // 미터링 mask를 묶고 노출 = 강제 histogram(mask 곱)의 CPU 노출 한 걸음인지
                // 본다(수동 노출 CS도 histogram을 읽는다 — UE PostProcessing.cpp:1449).
                bool meteredExposure = false;
                // gamma만 사슬도 가시화하고 histogram을 강제한다(51.4.5절 PP1e3 이름 있는 차이).
                bool gammaOnly = false;
                // 휘도 가중 방식과 장면(51.4.6절 PP1f2 리뷰 S2-3 — 색 장면 + 방식 2 배율 표시는
                // tone.yzw 가중 dot이다)이다.
                int32 luminanceMethod = render::ExposureLuminanceMethodUniform;
                const SceneDesc* scene = &HdrScene;
            };
            const HdrCase hdrCases[] = {
                {&hdrPlain, 0, 1.0f, false, "debug type 0"},
                {&hdrPlain, 1, 1.0f, false, "histogram percentile"},
                {&hdrPlain, 2, 2.0f, false, "luminance times 2"},
                {&hdrPlain, 3, 1.0f, false, "debug type 3 (black)"},
                {&hdrBasic, 0, 1.0f, false, "basic exposure"},
                {&hdrManual, 0, 1.0f, false, "manual exposure", false, true},
                {&hdrManualCurved, 0, 1.0f, false, "manual exposure with a curve", false, true},
                {&hdrPlain, 0, 1.0f, true, "illuminance meter"},
                {&hdrPlain, 0, 1.0f, false, "gamma only chain", false, false, true},
                {&hdrFxaa, 0, 1.0f, false, "after FXAA"},
                {&hdrAlpha, 0, 1.0f, false, "propagated inverted alpha", true},
                {&hdrPlain, 2, 2.0f, false, "NTSC weighted luminance of a tinted scene", false,
                 false, false, render::ExposureLuminanceMethodNtsc, &TintedHdrScene}};
            rig.visualizeHdr = true;
            for (const HdrCase& hdrCase : hdrCases) {
                const SceneDesc& hdrScene = *hdrCase.scene;
                rig.hdrDebugType = hdrCase.debugType;
                rig.hdrLuminanceScale = hdrCase.luminanceScale;
                rig.illuminanceMeter = hdrCase.illuminance;
                rig.alphaInvert = hdrCase.alphaInvert;
                rig.gammaOnly = hdrCase.gammaOnly;
                rig.eyeAdaptation.luminanceMethod = hdrCase.luminanceMethod;
                RunFrame(rig, hdrScene, 1.0, *hdrCase.settings, ShortFrame, true, current,
                         hdrCase.meteredExposure);
                if (!current.ok) {
                    continue;
                }

                if (hdrCase.meteredExposure) {
                    CheckExposure(
                        current,
                        ExpectedStep(current, hdrScene, 1.0,
                                     render::ComputeEyeAdaptationParameters(*hdrCase.settings), 0.0,
                                     ShortFrame, true, TestMeterMask(), hdrCase.settings),
                        "manual exposure with the HDR visualization reads the forced "
                        "masked histogram");
                }

                char what[128];
                (void)snprintf(what, sizeof(what),
                               "the HDR visualization %s equals the CPU reference", hdrCase.name);
                HdrReference reference(allocator);
                const bool built =
                    BuildHdrReference(current, hdrScene, *hdrCase.settings, rig, reference);
                Check(built, "the HDR visualization reference is built");
                if (!built) {
                    continue;
                }

                // 계 숫자는 자리 경계에서 멀어야 비교된다(장면이 고른 값).
                double luminance = 0.0;
                double illuminance = 0.0;
                for (uint32 channel = 0; channel < 3; ++channel) {
                    luminance += reference.meterHdr[channel] * HdrRec709[channel];
                    illuminance +=
                        reference.illuminanceHdr[channel] * math::Pi<double> * HdrRec709[channel];
                }

                const double ev100 = platform::PlatformMath::Log2(luminance / HdrMiddleGrey /
                                                                  reference.eye.luminanceMax);
                printf("    %s: meter %.6f NIT %.6f EV100, illuminance %.6f LUX, chart numbers "
                       "ambiguous %d %d (at %.6f %.6f px, values %.6f %.6f)\n",
                       hdrCase.name, luminance, ev100, illuminance,
                       reference.biaslessAmbiguous ? 1 : 0, reference.exposureAmbiguous ? 1 : 0,
                       reference.chartPositions[0], reference.chartPositions[1],
                       reference.chartNumbers[0], reference.chartNumbers[1]);
                Check(!HdrReadoutNearBoundary(luminance) && !HdrSignedNearBoundary(ev100, true) &&
                          (!hdrCase.illuminance || !HdrReadoutNearBoundary(illuminance)),
                      "the HDR visualization meter numbers are away from digit boundaries");
                Check(!reference.biaslessAmbiguous || !reference.exposureAmbiguous,
                      "the HDR visualization compares at least one chart number");
                CheckHdrHistogram(current, "the reduced histogram equals the row sums");
                uint32 red = 0;
                uint32 blue = 0;
                CheckHdrFrame(reference, *hdrCase.settings, what, &red, &blue);
                if (hdrCase.debugType == 1) {
                    printf("    %s: %u low and %u high percentile pixels\n", hdrCase.name, red,
                           blue);
                    Check(red > 0 && blue > 0, "the histogram percentile marks both clipped parts");
                }

                if (hdrCase.alphaInvert) {
                    uint32 badAlpha = 0;
                    uint32 lowered = 0;
                    for (int32 y = 0; y < hdrScene.viewHeight; ++y) {
                        for (int32 x = 0; x < hdrScene.viewWidth; ++x) {
                            const uint8 written =
                                current.hdrPixels[(static_cast<usize>(y) * hdrScene.viewWidth + x) *
                                                      4 +
                                                  3];
                            const uint8 shown =
                                current.display[(static_cast<usize>(y + hdrScene.viewMinY) *
                                                     hdrScene.width +
                                                 x + hdrScene.viewMinX) *
                                                    4 +
                                                3];
                            lowered += written < 255 ? 1u : 0u;
                            badAlpha += shown != 255 - written ? 1u : 0u;
                        }
                    }

                    printf("    %s: %u lowered alpha pixels, %u alpha mismatches\n", hdrCase.name,
                           lowered, badAlpha);
                    Check(lowered > 0 && badAlpha == 0,
                          "the last HDR visualization stage inverts the propagated alpha");
                }
            }

            // illuminance 노출(51.4.6절 PP1f4)의 방식 2: illuminance 텍스처(÷ preExposure)를
            // 보이고, 텍스처가 없으면 0이다.
            const bool illuminanceTextures[] = {true, false};
            for (const bool textured : illuminanceTextures) {
                rig.eyeAdaptation = render::EyeAdaptationOptions{};
                rig.eyeAdaptation.illuminance.ignoreMaterials = true;
                rig.eyeAdaptation.illuminance.usePrecalculatedIlluminance = textured;
                rig.illuminanceTexture = textured;
                rig.hdrDebugType = 2;
                rig.hdrLuminanceScale = 1.0f;
                rig.illuminanceMeter = false;
                rig.alphaInvert = false;
                rig.gammaOnly = false;
                RunFrame(rig, HdrScene, 1.0, hdrPlain, ShortFrame, true, current);
                HdrReference reference(allocator);
                Image image(allocator);
                const bool built =
                    current.ok && BuildHdrReference(current, HdrScene, hdrPlain, rig, reference) &&
                    BuildIlluminanceImage(
                        HdrScene, 1.0, rig.eyeAdaptation.illuminance.downscaleFactor, true, image);
                Check(built, "the illuminance visualization reference is built");
                if (built) {
                    reference.illuminanceExposure = true;
                    reference.illuminanceImage = textured ? &image : nullptr;
                    uint32 red = 0;
                    uint32 blue = 0;
                    CheckHdrFrame(reference, hdrPlain,
                                  textured ? "the HDR visualization shows the illuminance texture"
                                           : "the HDR visualization shows black without the "
                                             "illuminance texture",
                                  &red, &blue);
                }
            }

            rig.illuminanceTexture = false;
            // HDR 가시화 + 지역 노출 가시화(방식 5): 지역 노출 가시화의 LDR 입력 = HDR 단 출력 LDR
            // = PS 출력 + 글자 줄.
            rig.eyeAdaptation = render::EyeAdaptationOptions{};
            rig.hdrDebugType = 0;
            rig.hdrLuminanceScale = 1.0f;
            rig.illuminanceMeter = false;
            rig.alphaInvert = false;
            rig.gammaOnly = false;
            rig.visualize = true;
            rig.visualizeMode =
                static_cast<int32>(render::LocalExposureVisualizationMode::ValidLookup);
            RunFrame(rig, HdrScene, 1.0, hdrPlain, ShortFrame, true, current);
            if (current.ok) {
                const IntVec2 size(HdrScene.viewWidth, HdrScene.viewHeight);
                HdrReference reference(allocator);
                const bool built = BuildHdrReference(current, HdrScene, hdrPlain, rig, reference);
                Check(built && current.hdrLdr.Size() == current.hdrPixels.Size(),
                      "the HDR visualization writes an LDR intermediate before the local exposure "
                      "visualization");
                if (built && current.hdrLdr.Size() == current.hdrPixels.Size()) {
                    render::VisualizeHdrLabelInputs labelInputs;
                    labelInputs.settings = &hdrPlain;
                    labelInputs.eye = &reference.eye;
                    labelInputs.preExposure = PreExposure;
                    render::PostCanvasText labels;
                    (void)render::AddVisualizeHdrLabels(labels, size, labelInputs);
                    uint32 bad = 0;
                    for (int32 y = 0; y < size.y; ++y) {
                        for (int32 x = 0; x < size.x; ++x) {
                            int expected[3];
                            bool exact = true;
                            ExpectedCanvasPixel(labels, x, y, expected, exact,
                                                current.hdrPixels.Data(), size.x);
                            const uint8* got =
                                current.hdrLdr.Data() +
                                (static_cast<usize>(y) * static_cast<usize>(size.x) + x) * 4;
                            for (uint32 channel = 0; channel < 3; ++channel) {
                                const int difference =
                                    static_cast<int>(got[channel]) - expected[channel];
                                bad += difference > HdrTolerance || -difference > HdrTolerance ? 1u
                                                                                               : 0u;
                            }
                        }
                    }

                    Check(bad == 0, "the HDR visualization LDR intermediate is the PS output with "
                                    "the labels");
                    // 지역 노출 가시화가 HDR 단 출력을 읽는 증거는 아래 방식 5 표시(LDR 입력을
                    // 읽는다)다.
                    VisualizeReference visualizeReference(allocator);
                    const bool visualizeBuilt =
                        BuildVisualizeReference(current, HdrScene, hdrPlain, visualizeReference);
                    Check(visualizeBuilt, "the local exposure visualization reference is built");
                    if (visualizeBuilt) {
                        CheckVisualizeImage(
                            visualizeReference, render::LocalExposureVisualizationMode::ValidLookup,
                            current.display, static_cast<int32>(HdrScene.width),
                            IntVec2(HdrScene.viewMinX, HdrScene.viewMinY), size, true,
                            "the local exposure visualization over the HDR visualization equals "
                            "the CPU reference");
                    }
                }
            }

            rig.visualize = false;
            rig.visualizeMode = 0;
            rig.visualizeHdr = false;
        }

        RunDofVisualization(rig, current);

        // 프레임 19: 지역 노출 끔은 grid·fusion 없음·평균 지역 노출 1.
        const render::PostSettings windowOff = PlainSettings();
        RunFrame(rig, WindowScene, 1.0, windowOff, ShortFrame, true, current);
        if (current.ok) {
            Check(current.gridTiles.x == 0 && current.blurred.width == 0 &&
                      current.fusionLevels == 0 && current.fusion.width == 0 &&
                      current.averageLocalExposure == 1.0f,
                  "local exposure off has no grid, no fusion and average local exposure 1");
        }

        // 마무리 단(29.8절 RS6c) — 수동 노출·bloom·vignette 끔, Edges 장면.
        const render::PostSettings plain = FinishSettings();
        const double finishScale = FinishScale(plain);
        FinishResult finish(allocator);
        FinishResult again(allocator);

        // (a) FXAA만(upscale 없음, 표시 대상 직접): tone map LDR = CPU, 표시 = CPU FXAA, 결정성.
        render::PostSettings fxaa = plain;
        fxaa.antiAliasing = render::AntiAliasingMethod::Fxaa;
        const FinishView fxaaView{&EdgesSmallScene,
                                  finishScale,
                                  &fxaa,
                                  IntVec2(FinishMargin, FinishMargin),
                                  IntVec2(40, 30),
                                  0};
        const IntVec2 fxaaExtent(40 + FinishMargin * 2, 30 + FinishMargin * 2);
        RunFinishFrame(rig, Span<const FinishView>(&fxaaView, 1), fxaaExtent, finish);
        if (finish.ok) {
            CheckTonemapLdr(lut, finish.first, EdgesSmallScene, finishScale, fxaa,
                            "the tone map LDR intermediate equals the CPU tone map");
            CheckFxaaDisplay(finish, fxaaView, finish.first,
                             "the FXAA display equals the CPU FXAA of the tone map LDR");
            Check(OutsideIsClear(finish, Span<const FinishView>(&fxaaView, 1)),
                  "FXAA leaves the outside of the output rectangle cleared");
            RunFinishFrame(rig, Span<const FinishView>(&fxaaView, 1), fxaaExtent, again);
            Check(again.ok && again.display.Size() == finish.display.Size() &&
                      platform::MemoryEquals(again.display.Data(), finish.display.Data(),
                                             finish.display.Size()),
                  "FXAA is deterministic (the same frame twice is bit-identical)");
        }

        // (b) upscale 여섯 방식 × 확대·홀수 확대·축소, 출력 min은 8의 배수가 아니다.
        struct UpscaleCase {
            const SceneDesc* scene;
            IntVec2 outputSize;
        };
        const UpscaleCase upscaleCases[] = {{&EdgesSmallScene, IntVec2(64, 48)},
                                            {&EdgesOddScene, IntVec2(100, 73)},
                                            {&EdgesLargeScene, IntVec2(40, 30)}};
        const render::UpscaleMethod methods[] = {
            render::UpscaleMethod::Nearest,     render::UpscaleMethod::Bilinear,
            render::UpscaleMethod::Directional, render::UpscaleMethod::CatmullRom,
            render::UpscaleMethod::Lanczos,     render::UpscaleMethod::Gaussian};
        for (const render::UpscaleMethod method : methods) {
            render::PostSettings upscale = plain;
            upscale.upscaleMethod = method;
            for (const UpscaleCase& upscaleCase : upscaleCases) {
                const FinishView view{upscaleCase.scene,
                                      finishScale,
                                      &upscale,
                                      IntVec2(FinishMargin + 2, FinishMargin),
                                      upscaleCase.outputSize,
                                      0};
                const IntVec2 extent(upscaleCase.outputSize.x + FinishMargin * 2 + 2,
                                     upscaleCase.outputSize.y + FinishMargin * 2);
                RunFinishFrame(rig, Span<const FinishView>(&view, 1), extent, finish);
                if (!finish.ok) {
                    continue;
                }

                CheckTonemapLdr(lut, finish.first, *upscaleCase.scene, finishScale, upscale,
                                "the tone map LDR before upscale equals the CPU tone map");
                CheckUpscaleDisplay(finish, view, finish.first.tonemapLdr,
                                    "the upscaled display equals the CPU upscale");
                Check(OutsideIsClear(finish, Span<const FinishView>(&view, 1)),
                      "upscale leaves the outside of the output rectangle cleared");
            }
        }

        // 색 있는 장면(53.8절 FU8): 필터 여섯을 선명화 0·0.6으로, Gaussian의 softness 절반,
        // FXAA의 채널을 본다. 출력 크기는 픽셀 중심이 입력 texel의 경계에 오지 않는 것이다.
        for (const render::UpscaleMethod method : methods) {
            for (const float sharpening : {0.0f, 0.6f}) {
                render::PostSettings upscale = plain;
                upscale.upscaleMethod = method;
                upscale.upscaleSharpening = sharpening;
                upscale.upscaleSoftness = sharpening > 0.0f ? 0.5f : 1.0f;
                const FinishView view{&ColorsSmallScene, finishScale,
                                      &upscale,          IntVec2(FinishMargin, FinishMargin),
                                      IntVec2(72, 48),   0};
                const IntVec2 extent(72 + FinishMargin * 2, 48 + FinishMargin * 2);
                RunFinishFrame(rig, Span<const FinishView>(&view, 1), extent, finish);
                if (finish.ok) {
                    CheckUpscaleDisplay(finish, view, finish.first.tonemapLdr,
                                        "the upscaled colors equal the CPU upscale");
                }
            }
        }

        {
            const FinishView view{&ColorsSmallScene,
                                  finishScale,
                                  &fxaa,
                                  IntVec2(FinishMargin, FinishMargin),
                                  IntVec2(40, 30),
                                  0};
            RunFinishFrame(rig, Span<const FinishView>(&view, 1), fxaaExtent, finish);
            if (finish.ok) {
                CheckFxaaDisplay(finish, view, finish.first,
                                 "the FXAA of a colored scene equals the CPU FXAA");
            }
        }

        // SMAA(53.8절 FU8): 품질 넷 × 색·휘도를 표시 대상에 바로, 그리고 upscale 앞의 LDR 중간으로
        // 본다.
        Array<uint8> smaaArea(allocator);
        const bool smaaTable =
            smaaArea.TryResize(render::SmaaAreaBytes) &&
            render::BuildSmaaAreaTexels(Span<uint8>(smaaArea.Data(), smaaArea.Size()));
        Check(smaaTable, "the SMAA area table is built");
        Array<uint8> shown(allocator);
        for (uint32 quality = 0; smaaTable && quality <= render::LastSmaaQuality; ++quality) {
            for (const render::SmaaEdgeMode mode :
                 {render::SmaaEdgeMode::Color, render::SmaaEdgeMode::Luma}) {
                render::PostSettings smaa = plain;
                smaa.antiAliasing = render::AntiAliasingMethod::Smaa;
                smaa.smaa.quality = quality;
                smaa.smaa.edgeMode = mode;
                const FinishView view{&ColorsLargeScene,
                                      finishScale,
                                      &smaa,
                                      IntVec2(FinishMargin, FinishMargin),
                                      IntVec2(72, 56),
                                      0};
                const IntVec2 extent(72 + FinishMargin * 2, 56 + FinishMargin * 2);
                RunFinishFrame(rig, Span<const FinishView>(&view, 1), extent, finish);
                if (finish.ok && CopyDisplayRect(finish, view, shown)) {
                    CheckSmaa(view, finish.first, shown, smaaArea.View(), "the SMAA display");
                    Check(OutsideIsClear(finish, Span<const FinishView>(&view, 1)),
                          "SMAA leaves the outside of the output rectangle cleared");
                    // 휘도가 같은 두 사각형의 경계는 색으로만 가장자리다.
                    const usize middle =
                        (static_cast<usize>(EqualLumaMinY + 4) * 72 + EqualLumaMiddleX) * 2;
                    Check((finish.first.smaaEdges[middle] != 0) ==
                              (mode == render::SmaaEdgeMode::Color),
                          "only the color mode finds an edge between colors of equal luminance");
                }
            }
        }

        if (smaaTable) {
            render::PostSettings smaa = plain;
            smaa.antiAliasing = render::AntiAliasingMethod::Smaa;
            smaa.upscaleMethod = render::UpscaleMethod::Lanczos;
            FinishView view{&ColorsSmallScene,
                            finishScale,
                            &smaa,
                            IntVec2(FinishMargin, FinishMargin),
                            IntVec2(64, 48),
                            0};
            const IntVec2 extent(64 + FinishMargin * 2, 48 + FinishMargin * 2);
            RunFinishFrame(rig, Span<const FinishView>(&view, 1), extent, finish);
            if (finish.ok) {
                CheckSmaa(view, finish.first, finish.first.smaaLdr, smaaArea.View(),
                          "the SMAA LDR intermediate");
                CheckUpscaleDisplay(finish, view, finish.first.smaaLdr,
                                    "the upscale after SMAA equals the CPU upscale");
            }

            // 가시화는 중간 결과를 그대로 보인다: 가장자리(r·g), 가중, 섞는 화소의 빨강.
            smaa.upscaleMethod = render::UpscaleMethod::Nearest;
            view.outputSize = IntVec2(40, 30);
            for (const render::SmaaVisualization mode :
                 {render::SmaaVisualization::Edges, render::SmaaVisualization::Weights,
                  render::SmaaVisualization::Blended}) {
                smaa.smaa.visualization = mode;
                RunFinishFrame(rig, Span<const FinishView>(&view, 1), fxaaExtent, finish);
                if (!finish.ok || !CopyDisplayRect(finish, view, shown)) {
                    continue;
                }

                uint32 bad = 0;
                uint32 red = 0;
                for (usize texel = 0; texel < shown.Size() / 4; ++texel) {
                    const uint8* pixel = shown.Data() + texel * 4;
                    const uint8* edge = finish.first.smaaEdges.Data() + texel * 2;
                    const uint8* weight = finish.first.smaaWeights.Data() + texel * 4;
                    const int edges[3] = {edge[0], edge[1], 0};
                    const int weights[3] = {weight[0], weight[1], weight[2]};
                    const int marked[3] = {255, 0, 0};
                    if (mode == render::SmaaVisualization::Blended) {
                        red += PixelNear(pixel, marked, 0) ? 1u : 0u;
                    } else {
                        bad += PixelNear(pixel,
                                         mode == render::SmaaVisualization::Edges ? edges : weights,
                                         DisplayTolerance)
                                   ? 0u
                                   : 1u;
                    }
                }

                Check(bad == 0, "the SMAA visualization shows the edges and the weights");
                Check(mode != render::SmaaVisualization::Blended || red > 0,
                      "the SMAA visualization marks blended pixels red");
            }
        }

        // 100%에서 출력 min ≠ render min(view (3, 5) → 출력 (5, 2)): tone map이 마지막 pass로
        // 옮긴다.
        {
            const FinishView view{&EdgesSmallScene, finishScale,     &plain,
                                  IntVec2(5, 2),    IntVec2(40, 30), 0};
            const IntVec2 extent(40 + 5 + FinishMargin, 30 + 2 + FinishMargin);
            RunFinishFrame(rig, Span<const FinishView>(&view, 1), extent, finish);
            if (finish.ok) {
                const float exposure = finish.first.exposure[0];
                const uint32 bad = CountRectMismatches(
                    finish, view.outputMin, view.outputSize,
                    [&](int32 x, int32 y, int (&expected)[3]) noexcept {
                        ExpectedDisplay(lut, EdgesSmallScene, x + EdgesSmallScene.viewMinX,
                                        y + EdgesSmallScene.viewMinY, finishScale, exposure, plain,
                                        nullptr, expected);
                    },
                    "the moved tone map display equals the CPU tone map");
                Check(bad == 0,
                      "a 100 percent view with a different output min equals the CPU tone map");
                Check(OutsideIsClear(finish, Span<const FinishView>(&view, 1)),
                      "the moved view leaves the outside cleared");
            }
        }

        // (c) FXAA + Catmull-Rom + sharpen 1: 단마다 CPU 대조.
        {
            render::PostSettings combined = fxaa;
            combined.upscaleMethod = render::UpscaleMethod::CatmullRom;
            combined.sharpen = 1.0f;
            const FinishView view{&EdgesSmallScene, finishScale,
                                  &combined,        IntVec2(FinishMargin, FinishMargin),
                                  IntVec2(64, 48),  0};
            const IntVec2 extent(64 + FinishMargin * 2, 48 + FinishMargin * 2);
            RunFinishFrame(rig, Span<const FinishView>(&view, 1), extent, finish);
            if (finish.ok) {
                CheckTonemapLdr(lut, finish.first, EdgesSmallScene, finishScale, combined,
                                "the sharpened tone map LDR equals the CPU sharpen and tone map");
                const LdrImage tonemapped{40, 30, finish.first.tonemapLdr.Data()};
                CheckFxaaLdr(tonemapped, finish.first.fxaaLdr,
                             "the FXAA LDR intermediate equals the CPU FXAA");
                CheckUpscaleDisplay(finish, view, finish.first.fxaaLdr,
                                    "the FXAA, Catmull-Rom and sharpen display equals the CPU");
            }
        }

        // (d) dither 켬: tone map이 마지막 pass·FXAA가 중간인 경우 모두 끈 값 ±3, 일부 픽셀이
        // 바뀐다.
        {
            render::PostSettings dithered = plain;
            dithered.quantizationDither = true;
            const FinishView offView{&EdgesSmallScene, finishScale,
                                     &plain,           IntVec2(FinishMargin, FinishMargin),
                                     IntVec2(40, 30),  DitherFrameIndex};
            FinishView onView = offView;
            onView.settings = &dithered;
            RunFinishFrame(rig, Span<const FinishView>(&offView, 1), fxaaExtent, finish);
            RunFinishFrame(rig, Span<const FinishView>(&onView, 1), fxaaExtent, again);
            if (finish.ok && again.ok) {
                const uint32 changed = CompareDisplays(
                    finish, again, DitherTolerance,
                    "the dithered tone map stays within 3/255 of the undithered one");
                Check(changed > 0, "the quantization dither changes some pixels");
            }

            render::PostSettings middleOff = fxaa;
            middleOff.upscaleMethod = render::UpscaleMethod::Bilinear;
            render::PostSettings middleOn = middleOff;
            middleOn.quantizationDither = true;
            const FinishView middleOffView{&EdgesSmallScene, finishScale,
                                           &middleOff,       IntVec2(FinishMargin, FinishMargin),
                                           IntVec2(64, 48),  DitherFrameIndex};
            FinishView middleOnView = middleOffView;
            middleOnView.settings = &middleOn;
            const IntVec2 extent(64 + FinishMargin * 2, 48 + FinishMargin * 2);
            RunFinishFrame(rig, Span<const FinishView>(&middleOffView, 1), extent, finish);
            RunFinishFrame(rig, Span<const FinishView>(&middleOnView, 1), extent, again);
            // FXAA는 dither로 1 바뀐 휘도에서 동점 갈래가 바뀔 수 있어(위 FxaaTies) 표시 색끼리가
            // 아니라 단마다 본다: dither가 든 tone map LDR = 끈 값 ±3, FXAA LDR = CPU FXAA(그
            // 입력).
            if (finish.ok && again.ok) {
                const uint32 changed = CompareLdr(
                    finish.first.tonemapLdr, again.first.tonemapLdr, DitherTolerance,
                    "the dithered tone map LDR stays within 3/255 of the undithered one");
                Check(changed > 0, "the dither before FXAA changes some pixels");
                const LdrImage dithered{40, 30, again.first.tonemapLdr.Data()};
                CheckFxaaLdr(dithered, again.first.fxaaLdr,
                             "the FXAA of the dithered tone map equals the CPU FXAA");
            }
        }

        // (e) view 둘이 같은 출력 텍스처에 upscale(첫 view clear, 둘째 Load — 첫 사각형 보존).
        {
            render::PostSettings upscale = plain;
            const FinishView views[] = {{&EdgesSmallScene, finishScale, &upscale,
                                         IntVec2(FinishMargin, FinishMargin), IntVec2(64, 48), 0},
                                        {&EdgesOddScene, finishScale, &upscale,
                                         IntVec2(FinishMargin * 2 + 64, FinishMargin),
                                         IntVec2(100, 73), 0}};
            const IntVec2 extent(FinishMargin * 3 + 64 + 100, FinishMargin * 2 + 73);
            RunFinishFrame(rig, Span<const FinishView>(views, 2), extent, finish);
            if (finish.ok) {
                CheckUpscaleDisplay(finish, views[0], finish.first.tonemapLdr,
                                    "the first view survives the second view's upscale");
                CheckUpscaleDisplay(finish, views[1], finish.second.tonemapLdr,
                                    "the second view upscales into its own rectangle");
                Check(OutsideIsClear(finish, Span<const FinishView>(views, 2)),
                      "two views leave the outside of both rectangles cleared");
            }
        }

        // (f) 출력 알파 전파(46.4절 HO1 — UE r.PostProcessing.PropagateAlpha): 장면 view 왼쪽 반의
        // a가 0이다. 전파 끔이면 출력 a는 모두 1, 켬이면 장면 a, 반전이면 마지막 단만 1 − a다.
        // FXAA는 경계 2 render 픽셀, Catmull-Rom upscale은 3 render 픽셀 안을 섞을 수 있어 보지
        // 않는다.
        {
            constexpr double FxaaAlphaMargin = 2.0;
            constexpr double UpscaleAlphaMargin = 3.0;
            const IntVec2 renderSize(EdgesSmallScene.viewWidth, EdgesSmallScene.viewHeight);
            render::PostSettings alphaOff = plain;
            render::PostSettings alphaOn = plain;
            alphaOn.propagateAlpha = true;
            render::PostSettings alphaFxaa = alphaOn;
            alphaFxaa.antiAliasing = render::AntiAliasingMethod::Fxaa;
            struct AlphaCase {
                const render::PostSettings* settings;
                IntVec2 outputSize;
                bool invert;
                bool opaque;
                double margin;
                const char* what;
            };
            const AlphaCase alphaCases[] = {
                {&alphaOff, renderSize, false, true, 0.0,
                 "propagation off writes output alpha 1 over a scene with alpha 0"},
                {&alphaOn, renderSize, false, false, 0.0,
                 "the tone map as the last stage writes the scene alpha"},
                {&alphaOn, renderSize, true, false, 0.0,
                 "the tone map as the last stage inverts the scene alpha"},
                {&alphaFxaa, renderSize, false, false, FxaaAlphaMargin,
                 "FXAA as the last stage writes the scene alpha away from the edge"},
                {&alphaFxaa, renderSize, true, false, FxaaAlphaMargin,
                 "FXAA as the last stage inverts the scene alpha away from the edge"},
                {&alphaOn, IntVec2(64, 48), false, false, UpscaleAlphaMargin,
                 "the upscale writes the scene alpha away from the edge"},
                {&alphaOn, IntVec2(64, 48), true, false, UpscaleAlphaMargin,
                 "the upscale as the last stage inverts the scene alpha away from the edge"}};
            for (const AlphaCase& alphaCase : alphaCases) {
                FinishView view{&EdgesSmallScene,     finishScale,
                                alphaCase.settings,   IntVec2(FinishMargin, FinishMargin),
                                alphaCase.outputSize, 0};
                view.alphaMask = true;
                view.alphaInvert = alphaCase.invert;
                const IntVec2 extent(alphaCase.outputSize.x + FinishMargin * 2,
                                     alphaCase.outputSize.y + FinishMargin * 2);
                RunFinishFrame(rig, Span<const FinishView>(&view, 1), extent, finish);
                if (!finish.ok) {
                    continue;
                }

                AlphaPattern display;
                display.min = view.outputMin;
                display.size = view.outputSize;
                display.renderWidth = renderSize.x;
                display.margin = alphaCase.margin;
                display.invert = alphaCase.invert;
                display.opaque = alphaCase.opaque;
                Check(CountAlphaMismatches(finish.display, extent.x, display, alphaCase.what) == 0,
                      alphaCase.what);
                // 앞 단 LDR 중간은 장면 a 그대로다(반전은 마지막 단만).
                AlphaPattern intermediate;
                intermediate.size = renderSize;
                intermediate.renderWidth = renderSize.x;
                if (!finish.first.tonemapLdr.IsEmpty()) {
                    Check(CountAlphaMismatches(finish.first.tonemapLdr, renderSize.x, intermediate,
                                               "tone map LDR") == 0,
                          "the tone map LDR intermediate keeps the scene alpha uninverted");
                }
            }
        }

        // (g) 지역 노출 가시화(51.4.5절 PP1e2)의 upscale 입력과 알파: upscale이 있으면 가시화가 LDR
        // 중간에 쓰고 upscale이 그것을 읽는다(표시 = CPU upscale(가시화 LDR), 가시화 LDR ≠ tone map
        // LDR). 전파 + 반전에서 단일 방식이 마지막 단이면 a = 0, Overview가 마지막 단이면 a = 1 −
        // 장면 a(복사 pass 전파 → 칸 섞기 rgb만 → 이름 pass 반전)다.
        {
            using Mode = render::LocalExposureVisualizationMode;
            render::PostSettings visualizeUpscale = plain;
            visualizeUpscale.upscaleMethod = render::UpscaleMethod::Bilinear;
            FinishView view{&EdgesSmallScene,  finishScale,
                            &visualizeUpscale, IntVec2(FinishMargin, FinishMargin),
                            IntVec2(64, 48),   0};
            view.visualize = true;
            view.visualizeMode = static_cast<int32>(Mode::Thresholds);
            const IntVec2 extent(64 + FinishMargin * 2, 48 + FinishMargin * 2);
            RunFinishFrame(rig, Span<const FinishView>(&view, 1), extent, finish);
            if (finish.ok) {
                Check(!finish.first.visualizeLdr.IsEmpty(),
                      "the visualization before upscale writes an LDR intermediate");
                if (!finish.first.visualizeLdr.IsEmpty()) {
                    CheckUpscaleDisplay(finish, view, finish.first.visualizeLdr,
                                        "the upscale reads the local exposure visualization");
                    const uint32 changed =
                        CompareLdr(finish.first.tonemapLdr, finish.first.visualizeLdr, 255,
                                   "the visualization LDR has the tone map size");
                    Check(changed > 0, "the visualization LDR differs from the tone map LDR");
                }
            }

            render::PostSettings visualizeAlpha = plain;
            visualizeAlpha.propagateAlpha = true;
            const IntVec2 renderSize(EdgesSmallScene.viewWidth, EdgesSmallScene.viewHeight);
            struct VisualizeAlphaCase {
                Mode mode;
                const char* what;
            };
            const VisualizeAlphaCase alphaCases[] = {
                {Mode::Thresholds, "the inverted single mode visualization writes alpha 0"},
                {Mode::Overview, "the inverted overview writes one minus the scene alpha"}};
            for (const VisualizeAlphaCase& alphaCase : alphaCases) {
                FinishView alphaView{&EdgesSmallScene, finishScale,
                                     &visualizeAlpha,  IntVec2(FinishMargin, FinishMargin),
                                     renderSize,       0};
                alphaView.alphaMask = true;
                alphaView.alphaInvert = true;
                alphaView.visualize = true;
                alphaView.visualizeMode = static_cast<int32>(alphaCase.mode);
                const IntVec2 alphaExtent(renderSize.x + FinishMargin * 2,
                                          renderSize.y + FinishMargin * 2);
                RunFinishFrame(rig, Span<const FinishView>(&alphaView, 1), alphaExtent, finish);
                if (!finish.ok) {
                    continue;
                }

                AlphaPattern display;
                display.min = alphaView.outputMin;
                display.size = renderSize;
                display.renderWidth = renderSize.x;
                display.invert = true;
                display.constant = alphaCase.mode == Mode::Overview ? -1 : 0;
                Check(CountAlphaMismatches(finish.display, alphaExtent.x, display,
                                           alphaCase.what) == 0,
                      alphaCase.what);
                AlphaPattern intermediate;
                intermediate.size = renderSize;
                intermediate.renderWidth = renderSize.x;
                Check(CountAlphaMismatches(finish.first.tonemapLdr, renderSize.x, intermediate,
                                           "visualized tone map LDR") == 0,
                      "the tone map LDR before the visualization keeps the scene alpha");
            }
        }

        // (h) HDR 가시화(51.4.5절 PP1e3)의 upscale 입력: upscale이 있으면 HDR 가시화 단이 LDR
        // 중간(PS 출력 + 글자 줄)에 쓰고 upscale이 그것을 읽는다(표시 = CPU upscale(HDR 가시화
        // LDR), 그 LDR ≠ tone map LDR).
        {
            render::PostSettings hdrUpscale = plain;
            hdrUpscale.upscaleMethod = render::UpscaleMethod::Bilinear;
            FinishView view{&EdgesSmallScene, finishScale,
                            &hdrUpscale,      IntVec2(FinishMargin, FinishMargin),
                            IntVec2(64, 48),  0};
            view.visualizeHdr = true;
            const IntVec2 extent(64 + FinishMargin * 2, 48 + FinishMargin * 2);
            RunFinishFrame(rig, Span<const FinishView>(&view, 1), extent, finish);
            if (finish.ok) {
                Check(!finish.first.visualizeHdrLdr.IsEmpty(),
                      "the HDR visualization before upscale writes an LDR intermediate");
                if (!finish.first.visualizeHdrLdr.IsEmpty()) {
                    CheckUpscaleDisplay(finish, view, finish.first.visualizeHdrLdr,
                                        "the upscale reads the HDR visualization");
                    const uint32 changed =
                        CompareLdr(finish.first.tonemapLdr, finish.first.visualizeHdrLdr, 255,
                                   "the HDR visualization LDR has the tone map size");
                    Check(changed > 0, "the HDR visualization LDR differs from the tone map LDR");
                }
            }
        }

        // canvas 글자(51.4.5절 PP1e1): 빈 목록은 복사, 줄 다섯(겹침·잘림)은 CPU mini font 식과
        // 같다.
        {
            render::PostCanvasText canvas;
            CheckCanvasText(rig, canvas, allocator, "the empty canvas copies the LDR input");
            FillTestCanvas(canvas);
            CheckCanvasText(rig, canvas, allocator,
                            "the canvas text equals the CPU mini font shadowed strings");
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

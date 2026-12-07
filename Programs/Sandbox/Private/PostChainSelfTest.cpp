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
#include <Renderer/PostChainGpu.h>
#include <Renderer/PostExposure.h>
#include <RendererShaders/RendererShaderTypes.h>
#include <stdio.h>
#include <string.h>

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

// 합성 SceneColor다: 64×48 버퍼의 view 사각형 (1, 1)–61×45(홀수 — 마지막 열·행은 histogram에서
// 빠진다), 왼쪽 30열은 어두운 값, 나머지는 밝은 값, view 밖과 마지막 열·행은 아주 밝은 값(세면
// 평균이 크게 바뀐다).
constexpr uint32 BufferWidth = 64;
constexpr uint32 BufferHeight = 48;
constexpr int32 ViewMinX = 1;
constexpr int32 ViewMinY = 1;
constexpr int32 ViewWidth = 61;
constexpr int32 ViewHeight = 45;
constexpr int32 DarkColumns = 30;
constexpr double DarkValue = 0.5;
constexpr double BrightValue = 2.0;
constexpr double OutsideValue = 1000.0;
// preExposure 2(장면 값은 미리 곱해 둔다 — 사슬이 1 ÷ preExposure를 곱해 같은 결과).
constexpr float PreExposure = 2.0f;
// 프레임 간격(초): 지수 구간 1/60, 선형 구간 0.5.
constexpr float ShortFrame = 1.0f / 60.0f;
constexpr float LongFrame = 0.5f;
// 노출 상대 허용(GPU float log2·exp2·고정소수 2^19)과 histogram bucket 절대 허용, 표시 8 bit
// 허용이다.
constexpr double ExposureTolerance = 2.0e-3;
constexpr double BucketTolerance = 1.0e-4;
constexpr int DisplayTolerance = 2;

int32 ClampIndex(int32 value, int32 maximum) noexcept {
    return value < 0 ? 0 : (value > maximum ? maximum : value);
}

bool NearRelative(double actual, double expected, double tolerance) noexcept {
    return math::Abs(actual - expected) <= tolerance * math::Max(1.0, math::Abs(expected));
}

double SceneValue(int32 x, int32 y, double scale) noexcept {
    const int32 localX = x - ViewMinX;
    const int32 localY = y - ViewMinY;
    if (localX < 0 || localY < 0 || localX >= ViewWidth - 1 || localY >= ViewHeight - 1) {
        return OutsideValue;
    }

    return (localX < DarkColumns ? DarkValue : BrightValue) * scale;
}

double RoundHalf(double value) noexcept {
    return static_cast<double>(platform::PlatformMath::HalfToFloat(
        platform::PlatformMath::FloatToHalf(static_cast<float>(value))));
}

// CPU histogram이다(GPU와 같은 quad 규칙 — 정규화 전 텍셀 수 단위, 넓이로 나눈다).
void ReferenceHistogram(double scale, const render::EyeAdaptationParameters& parameters,
                        double (&histogram)[render::PostHistogramBucketCount]) noexcept {
    for (double& bucket : histogram) {
        bucket = 0.0;
    }

    const int32 endX = ViewMinX + ViewWidth;
    const int32 endY = ViewMinY + ViewHeight;
    for (int32 y = ViewMinY; y < endY - 1; y += 2) {
        for (int32 x = ViewMinX; x < endX - 1; x += 2) {
            for (int32 dy = 0; dy < 2; ++dy) {
                for (int32 dx = 0; dx < 2; ++dx) {
                    // 장면 텍셀은 half로 올라가 있다(값 × preExposure).
                    const double texel = RoundHalf(SceneValue(x + dx, y + dy, scale) * PreExposure);
                    const double luminance =
                        math::Max(texel / PreExposure, parameters.luminanceMin);
                    render::AccumulateHistogram(luminance, 1.0, parameters,
                                                Span<double>(histogram));
                }
            }
        }
    }

    const double area = static_cast<double>(ViewWidth) * static_cast<double>(ViewHeight);
    for (double& bucket : histogram) {
        bucket /= area;
    }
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

// 출력 픽셀 하나의 기대 8 bit 값이다(view 사각형 밖은 clear 검정).
int ExpectedDisplay(const ReferenceLut& lut, int32 x, int32 y, double scale, double exposure,
                    const render::PostSettings& settings) noexcept {
    const int32 localX = x - ViewMinX;
    const int32 localY = y - ViewMinY;
    if (localX < 0 || localY < 0 || localX >= ViewWidth || localY >= ViewHeight) {
        return 0;
    }

    const double aspect = static_cast<double>(ViewHeight) / static_cast<double>(ViewWidth);
    const double vignetteScale =
        platform::PlatformMath::Sqrt(2.0) / platform::PlatformMath::Sqrt(1.0 + aspect * aspect);
    const double screenX = (localX + 0.5) / ViewWidth * 2.0 - 1.0;
    const double screenY = (localY + 0.5) / ViewHeight * 2.0 - 1.0;
    const double vx = screenX * vignetteScale * settings.vignetteIntensity;
    const double vy = screenY * aspect * vignetteScale * settings.vignetteIntensity;
    const double cosine = 1.0 / (vx * vx + vy * vy + 1.0);
    const double vignette = settings.vignetteIntensity > 0.0f ? cosine * cosine : 1.0;
    const double texel = RoundHalf(SceneValue(x, y, scale) * PreExposure);
    const double linear = texel / PreExposure * exposure * vignette;
    const double size = static_cast<double>(render::CombineLutSize);
    const double encoded = LinToLog(linear + LogToLin(0.0));
    const double coordinate = encoded * ((size - 1.0) / size) + 0.5 / size;
    const double uvw[3] = {coordinate, coordinate, coordinate};
    double display[3];
    SampleLut(lut, uvw, display);
    return EncodeSrgb8(display[0]);
}

struct FrameResult {
    bool ok = false;
    float exposure[4] = {};
    double histogram[render::PostHistogramBucketCount] = {};
    Array<uint8>* display = nullptr;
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
render::RenderHandle CreateScene(Rig& rig, double scale) noexcept {
    Array<uint16> texels(rig.allocator);
    if (!texels.TryResize(static_cast<usize>(BufferWidth) * BufferHeight * 4)) {
        return render::RenderHandle{};
    }

    for (uint32 y = 0; y < BufferHeight; ++y) {
        for (uint32 x = 0; x < BufferWidth; ++x) {
            const float value = static_cast<float>(
                SceneValue(static_cast<int32>(x), static_cast<int32>(y), scale) * PreExposure);
            const uint16 half = platform::PlatformMath::FloatToHalf(value);
            const usize base = (static_cast<usize>(y) * BufferWidth + x) * 4;
            texels[base] = texels[base + 1] = texels[base + 2] = half;
            texels[base + 3] = platform::PlatformMath::FloatToHalf(1.0f);
        }
    }

    graphics::TextureDesc desc;
    desc.width = BufferWidth;
    desc.height = BufferHeight;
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

// 사슬 한 프레임: 노출·histogram·표시 색을 readback한다. 새 노출은 다음 프레임 이력이다.
FrameResult RunFrame(Rig& rig, double scale, const render::PostSettings& settings, float deltaTime,
                     bool cut, Array<uint8>& display) noexcept {
    FrameResult result;
    result.display = &display;
    const render::RenderHandle scene = CreateScene(rig, scale);
    if (scene.IsNull()) {
        Check(false, "the synthetic scene color is created");
        return result;
    }

    render::RenderHandle exposureHandle;
    render::RenderHandle histogramHandle;
    render::RenderHandle displayHandle;
    uint32 rows = 0;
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
        auto sceneColor = graph.ImportTexture(scene, "PostTestScene");
        graphics::TextureDesc outputDesc;
        outputDesc.width = BufferWidth;
        outputDesc.height = BufferHeight;
        outputDesc.format = render::RendererDisplayFormat;
        outputDesc.usage = graphics::TextureUsage::RenderTarget;
        auto output = graph.CreateTexture(outputDesc, "PostTestDisplay");
        render::PostChainInputs inputs;
        inputs.sceneColor = sceneColor ? sceneColor.Value() : render::GraphTexture{};
        inputs.viewRectMin = IntVec2(ViewMinX, ViewMinY);
        inputs.renderSize = IntVec2(ViewWidth, ViewHeight);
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
            rig.Retire(scene);
            return result;
        }

        rows = chain.Value().histogramRows;
        auto exposure =
            graph.ExportTexture(chain.Value().exposure, graphics::ResourceAccess::SrvCompute);
        auto histogram =
            graph.ExportTexture(chain.Value().histogram, graphics::ResourceAccess::SrvCompute);
        auto shown = graph.ExportTexture(inputs.outputTexture);
        auto executed = exposure && histogram && shown
                            ? graph.Execute()
                            : Result<void>::Failure(ErrorCode::InvalidArgument);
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

    if (result.ok) {
        auto displayTexture = rig.handles.Texture(displayHandle);
        result.ok = displayTexture &&
                    display.TryResize(static_cast<usize>(BufferWidth) * BufferHeight * 4) &&
                    rig.device
                        .ReadTexture(displayTexture.Value(), 0, 0,
                                     Span<uint8>(display.Data(), display.Size()))
                        .IsOk();
        Check(result.ok, "the display color reads back");
    }

    rig.Retire(scene);
    rig.Retire(histogramHandle);
    rig.Retire(displayHandle);
    rig.Retire(rig.previousExposure);
    rig.previousExposure = exposureHandle;
    return result;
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
render::EyeAdaptationResult ExpectedStep(const FrameResult& frame, double scale,
                                         const render::EyeAdaptationParameters& parameters,
                                         double previousScale, float deltaTime,
                                         bool force) noexcept {
    double reference[render::PostHistogramBucketCount];
    ReferenceHistogram(scale, parameters, reference);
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

void CheckDisplay(const ReferenceLut& lut, const FrameResult& frame, double scale,
                  const render::PostSettings& settings, const char* what) noexcept {
    uint32 bad = 0;
    for (int32 y = 0; y < static_cast<int32>(BufferHeight); ++y) {
        for (int32 x = 0; x < static_cast<int32>(BufferWidth); ++x) {
            const int expected = ExpectedDisplay(lut, x, y, scale, frame.exposure[0], settings);
            const usize base = (static_cast<usize>(y) * BufferWidth + x) * 4;
            for (uint32 channel = 0; channel < 3; ++channel) {
                const int actual = (*frame.display)[base + channel];
                if (actual - expected > DisplayTolerance || expected - actual > DisplayTolerance) {
                    if (bad == 0) {
                        printf("    %s pixel (%d, %d) channel %u: GPU %d CPU %d\n", what, x, y,
                               channel, actual, expected);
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
        Array<uint8> display(allocator);
        // 프레임 1: 이력 없음 → 바로 목표, 표시 색 대조.
        FrameResult first = RunFrame(rig, 1.0, settings, ShortFrame, false, display);
        if (first.ok) {
            CheckExposure(first, ExpectedStep(first, 1.0, parameters, 0.0, ShortFrame, true),
                          "the first frame exposure is the target (no history)");
            CheckDisplay(lut, first, 1.0, settings,
                         "the display color equals the CPU tone map (exposure, vignette, LUT)");
        }

        // 프레임 2: 1 f-stop 밝게, 1/60초 → 지수 구간.
        FrameResult second = RunFrame(rig, 2.0, settings, ShortFrame, false, display);
        if (first.ok && second.ok) {
            CheckExposure(
                second, ExpectedStep(second, 2.0, parameters, first.exposure[0], ShortFrame, false),
                "the exposure adapts exponentially within 1.5 stops");
            Check(second.exposure[0] < first.exposure[0] && second.exposure[0] > second.exposure[1],
                  "the brighter scene lowers the exposure without reaching the target");
        }

        // 프레임 3: 4 f-stop 더 밝게, 0.5초 → 선형 구간(내림 1 f-stop/초).
        FrameResult third = RunFrame(rig, 32.0, settings, LongFrame, false, display);
        if (second.ok && third.ok) {
            CheckExposure(
                third, ExpectedStep(third, 32.0, parameters, second.exposure[0], LongFrame, false),
                "the exposure adapts linearly beyond 1.5 stops");
        }

        // 프레임 4: cut → 바로 목표, 표시 색 대조.
        FrameResult cut = RunFrame(rig, 32.0, settings, ShortFrame, true, display);
        if (third.ok && cut.ok) {
            CheckExposure(cut,
                          ExpectedStep(cut, 32.0, parameters, third.exposure[0], ShortFrame, true),
                          "a camera cut snaps the exposure to the target");
            CheckDisplay(lut, cut, 32.0, settings, "the display color after a cut equals the CPU");
        }

        // 프레임 5: 수동 노출(물리 카메라) → 고정 배율, histogram 없음.
        render::PostSettings manual;
        manual.exposureMethod = render::AutoExposureMethod::Manual;
        const render::EyeAdaptationParameters manualParameters =
            render::ComputeEyeAdaptationParameters(manual);
        FrameResult fixed = RunFrame(rig, 1.0, manual, ShortFrame, false, display);
        if (fixed.ok) {
            render::EyeAdaptationResult expected;
            expected.exposureScale = render::FixedExposureScale(manualParameters);
            expected.targetScale = expected.exposureScale;
            expected.averageLuminance = manualParameters.minAverageLuminance;
            expected.compensation = manualParameters.compensation;
            CheckExposure(fixed, expected, "manual exposure is the fixed physical camera scale");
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

#include "TemporalSuperResolutionSelfTest.h"

#include "PostTestImages.h"
#include "SandboxShaders.h"
#include <Core/Containers/Array.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Matrix4.h>
#include <Core/Math/Vector2.h>
#include <Core/Math/Vector4.h>
#include <Platform/PlatformMath.h>
#include <Renderer/FsrUpscaler.h>
#include <Renderer/LensDistortion.h>
#include <Renderer/LensDistortionGpu.h>
#include <Renderer/PostChainGpu.h>
#include <Renderer/PostVisualizeSuperResolution.h>
#include <Renderer/RendererGpu.h>
#include <Renderer/SuperResolutionUpscaler.h>
#include <Renderer/TemporalAA.h>
#include <Renderer/TemporalSuperResolutionMath.h>
#include <Renderer/Upscaler.h>
#include <Shared/SuperResolutionLayout.h>
#include <stdio.h>

namespace sandbox {

namespace {

using namespace rocks;
using post_test::Image;

uint32 superResolutionFailures = 0;
const char* superResolutionBackend = "";

void SuperResolutionCheck(bool condition, const char* what) noexcept {
    if (!condition) {
        ++superResolutionFailures;
        printf("  [FAIL] %s: super resolution: %s\n", superResolutionBackend, what);
    }
}

// 출력 크기다. 음영 비교의 타일(26 화소)이 여러 개 들어간다.
constexpr IntVec2 OutputSize(128, 96);
constexpr IntVec2 HalfSize(64, 48);
constexpr IntVec2 TwoThirdsSize(86, 64);
constexpr IntVec2 SixTenthsSize(77, 58);
// view 사각형은 장면 텍스처의 원점이 아닌 곳에 있고, 둘레는 새어 나오면 바로 보이는 색이다.
constexpr IntVec2 ViewMin(8, 4);
constexpr int32 GarbageBorder = 6;
constexpr float GarbageColor[4] = {40.0f, 0.0f, 40.0f, 1.0f};
// 초표본 기준의 한 축 표본 수다.
constexpr int32 ReferenceSamples = 8;
constexpr float FrameSeconds = 1.0f / 60.0f;
// 분산을 재는 화면의 프레임 수와 그 가운데 재는 마지막 프레임 수다.
constexpr uint32 VarianceFrames = 72;
constexpr uint32 MeasuredFrames = 24;
// 투영이다. 깊이는 배경과 물체 둘뿐이다(cm).
constexpr double NearPlane = 10.0;
constexpr double FarPlane = 2000.0;
constexpr double BackgroundDepth = 1000.0;
constexpr double ObjectDepth = 500.0;
constexpr double ObjectSize = 28.0;
constexpr double ObjectTop = 34.0;

// 통과 문턱이다. PSNR은 톤을 누른 색(x ÷ (1 + x))에서 잰다.
constexpr double MinHalfPsnr = 24.0;
constexpr double MinTwoThirdsPsnr = 26.0;
constexpr double MinNativePsnr = 28.0;
constexpr double MinPanPsnr = 21.0;
constexpr double MinZoomPsnr = 19.0;
// field를 켜서 잃어도 되는 PSNR과, 되살린 자리의 거리가 줄어야 하는 비율이다.
constexpr double MaxFieldLoss = 0.2;
constexpr double MaxResurrectionRatio = 0.9;
// 비율이 바뀐 프레임에서 잃어도 되는 PSNR(이력이 끊기면 10 dB 넘게 떨어진다)과 평균 색 변화다.
constexpr double MaxRatioChangeLoss = 2.0;
constexpr double MaxRatioChangeAverage = 0.01;
constexpr double MaxGhostDistance = 0.04;
constexpr double MaxFlickerRatio = 0.9;
// 가는 줄: 판정을 켠 깜박임이 끈 것의 이 비율을 넘지 않고, 잃어도 되는 PSNR, 줄이 사라진 뒤 남아도
// 되는 평균 거리다.
constexpr double MaxThinVarianceRatio = 1.0;
constexpr double MaxThinLoss = 0.1;
// 줄이 처음부터 없던 화면보다 더 남는 거리다.
constexpr double MaxThinGhostDistance = 0.002;
constexpr double MaxThinFadeLoss = 0.002;
// 가는 줄의 폭과 간격(출력 화소)이다. 비율 50%에서 줄은 render 화소의 절반쯤이다.
constexpr double WireWidth = 1.1;
constexpr double WirePeriod = 9.0;
constexpr double WireSlant = 0.12;
// 렌즈 왜곡(54.8절 TS5c): 가운데를 확대하므로 문턱이 낮다. 왜곡이 바뀐 프레임은 이력 없이 처음
// 그린 것보다 이만큼 가까워야 한다.
constexpr double MinLensPsnr = 22.0;
constexpr double MinLensPanPsnr = 19.0;
constexpr double MinLensKeptGain = 2.0;
// GBuffer B.a에 쓰는 shading model이다: DefaultLit, TwoSidedFoliage.
// 가시화 색의 허용 오차다(half float 반올림의 몇 배).
constexpr double VisualizationTolerance = 2.0e-3;

constexpr float SurfaceModel = 1.0f / 255.0f;
constexpr float FoliageModel = 6.0f / 255.0f;
// 반투명을 미리 합성한 결과와 따로 준 결과의 평균 거리다.
constexpr double MaxSeparateDistance = 0.01;
// 반투명 판의 색(투과를 곱한 값)과 투과다.
constexpr double PlateColor[3] = {0.24, 0.12, 0.40};
constexpr double PlateTransmittance = 0.6;

// 식으로 정한 장면이다. 좌표는 출력 화소다.
struct Pattern {
    // 바탕 무늬를 옮긴 거리(카메라 회전)와 지난 프레임까지의 이동이다.
    double panX = 0.0;
    double panY = 0.0;
    double panStepX = 0.0;
    double panStepY = 0.0;
    // 움직이는 사각형의 왼쪽 가장자리와 이번 이동량이다. 음수면 없다.
    double objectLeft = -1.0;
    double objectStep = 0.0;
    // 화면 가운데를 중심으로 한 확대 배율과 지난 프레임의 배율이다(카메라가 다가간다).
    double zoom = 1.0;
    double previousZoom = 1.0;
    // render 화소와 거의 같은 주기의 세로줄(출력 화소)이다. 0이면 보통 무늬다.
    double gridPeriod = 0.0;
    // 바탕 앞에 선 가는 줄(잎 머티리얼)이다. 어두운 것과 밝은 것이 번갈아 온다.
    bool wires = false;
    // 반투명 판을 합성한 색이다.
    bool plate = false;
};

struct Sample {
    double color[4] = {};
    bool object = false;
    bool foliage = false;
};

double Fraction(double value) noexcept {
    return value - math::Floor(value);
}

bool InsidePlate(double x, double y) noexcept {
    return x >= 50.3 && x < 116.3 && y >= 36.3 && y < 80.3;
}

Sample ShadeOpaque(const Pattern& pattern, double x, double y) noexcept {
    Sample out;
    out.color[3] = 1.0;
    if (pattern.objectLeft >= 0.0 && x >= pattern.objectLeft &&
        x < pattern.objectLeft + ObjectSize && y >= ObjectTop && y < ObjectTop + ObjectSize) {
        out.color[0] = 2.0;
        out.color[1] = 0.2;
        out.color[2] = 0.1;
        out.object = true;
        return out;
    }

    const double wire = (x + WireSlant * y) / WirePeriod;
    if (pattern.wires && Fraction(wire) * WirePeriod < WireWidth) {
        const bool bright = Fraction(wire * 0.5) >= 0.5;
        out.color[0] = bright ? 1.6 : 0.02;
        out.color[1] = bright ? 1.5 : 0.05;
        out.color[2] = bright ? 1.2 : 0.01;
        out.object = true;
        out.foliage = true;
        return out;
    }

    const double centerX = OutputSize.x * 0.5;
    const double centerY = OutputSize.y * 0.5;
    const double u = centerX + (x - centerX) / pattern.zoom + pattern.panX;
    const double v = centerY + (y - centerY) / pattern.zoom + pattern.panY;
    if (pattern.gridPeriod > 0.0) {
        const double value = Fraction(u / pattern.gridPeriod) < 0.5 ? 0.9 : 0.1;
        for (uint32 channel = 0; channel < 3; ++channel) {
            out.color[channel] = value;
        }

        return out;
    }

    out.color[0] = 0.25 + 0.35 * Fraction(u / 256.0);
    out.color[1] = 0.30 + 0.25 * Fraction(v / 192.0);
    out.color[2] = 0.22;
    // 비스듬한 띠다(가장자리가 계단이 된다).
    if (Fraction((u + 0.35 * v) / 14.0) < 0.5) {
        for (uint32 channel = 0; channel < 3; ++channel) {
            out.color[channel] *= 0.35;
        }
    }

    // 밝은 원판이다. 알파는 여기만 0이다.
    const double fromDiscX = u - 92.0;
    const double fromDiscY = v - 28.0;
    if (fromDiscX * fromDiscX + fromDiscY * fromDiscY < 15.0 * 15.0) {
        out.color[0] = 2.5;
        out.color[1] = 2.2;
        out.color[2] = 1.6;
        out.color[3] = 0.0;
    }

    return out;
}

Sample ShadePattern(const Pattern& pattern, double x, double y) noexcept {
    Sample out = ShadeOpaque(pattern, x, y);
    if (pattern.plate && InsidePlate(x, y)) {
        for (uint32 channel = 0; channel < 3; ++channel) {
            out.color[channel] = out.color[channel] * PlateTransmittance + PlateColor[channel];
        }

        out.color[3] *= PlateTransmittance;
    }

    return out;
}

double Compress(double value) noexcept {
    return value / (1.0 + value);
}

// view → clip이다(row vector, reversed Z). 직교는 device Z가 깊이에 선형이다.
Mat4d TestProjection(bool orthographic) noexcept {
    const double aspect = static_cast<double>(OutputSize.x) / static_cast<double>(OutputSize.y);
    if (orthographic) {
        constexpr double HalfWidth = 500.0;
        return Mat4d::FromRows(Vec4d(1.0 / HalfWidth, 0.0, 0.0, 0.0),
                               Vec4d(0.0, aspect / HalfWidth, 0.0, 0.0),
                               Vec4d(0.0, 0.0, -1.0 / (FarPlane - NearPlane), 0.0),
                               Vec4d(0.0, 0.0, FarPlane / (FarPlane - NearPlane), 1.0));
    }

    return Mat4d::FromRows(Vec4d(1.0, 0.0, 0.0, 0.0), Vec4d(0.0, aspect, 0.0, 0.0),
                           Vec4d(0.0, 0.0, 0.0, 1.0), Vec4d(0.0, 0.0, NearPlane, 0.0));
}

// 카메라 기준 세계 → clip이다. 세계 좌표를 무늬를 놓은 평면의 NDC로 잡으므로 깊이와 무관하게
// ShadeOpaque의 이동·확대와 같다. NDC의 y는 위다.
Mat4d TestWorldToClip(double panX, double panY, double zoom) noexcept {
    return Mat4d::FromRows(
        Vec4d(zoom, 0.0, 0.0, 0.0), Vec4d(0.0, zoom, 0.0, 0.0), Vec4d(0.0, 0.0, 1.0, 0.0),
        Vec4d(-2.0 * zoom * panX / OutputSize.x, 2.0 * zoom * panY / OutputSize.y, 0.0, 1.0));
}

Mat4d TestClipToWorld(double panX, double panY, double zoom) noexcept {
    return Mat4d::FromRows(Vec4d(1.0 / zoom, 0.0, 0.0, 0.0), Vec4d(0.0, 1.0 / zoom, 0.0, 0.0),
                           Vec4d(0.0, 0.0, 1.0, 0.0),
                           Vec4d(2.0 * panX / OutputSize.x, -2.0 * panY / OutputSize.y, 0.0, 1.0));
}

float TestDeviceDepth(bool orthographic, double depth) noexcept {
    return static_cast<float>(orthographic ? (FarPlane - depth) / (FarPlane - NearPlane)
                                           : NearPlane / depth);
}

struct FrameDesc {
    Pattern pattern;
    IntVec2 renderSize = OutputSize;
    uint32 index = 0;
    bool reset = false;
    bool orthographic = false;
    bool propagateAlpha = false;
    // 내장 TAA로도 같은 입력을 돌린다.
    bool compareBuiltIn = false;
    // 판을 합성하지 않고 별도 반투명으로 준다(pattern.plate일 때).
    bool separatePlate = false;
    bool passthroughAlpha = false;
    render::ViewId view{SlotHandle{0, 1}};
    render::PostSuperResolutionSettings settings;
    // 렌즈 왜곡이다. 꺼진 계획이면 곧은 화면이다.
    render::LensDistortionPlan lens;
    // settings.visualizationMode의 가시화를 함께 그린다.
    bool visualize = false;
    // 이 엔진의 초해상 대신 FSR로 돌린다.
    bool fsr = false;
};

class Harness {
public:
    Harness(graphics::Device& device, Allocator& allocator, render::ShaderSet& shaders) noexcept
        : upscaler(allocator, device.Caps().limits.textureSize2D, &shaders),
          fsr(allocator, &shaders), output(allocator), builtInOutput(allocator), shown(allocator),
          device_(device), allocator_(allocator), shaders_(shaders),
          session_(device, allocator, &SuperResolutionCheck), color_(allocator), depth_(allocator),
          velocity_(allocator), translucency_(allocator), gbuffer_(allocator), retired_(allocator) {
    }

    ~Harness() {
        upscaler.ReleaseAll();
        SuperResolutionCheck(upscaler.HistoryCount() == 0, "ReleaseAll drops every history");
        fsr.ReleaseAll();
        SuperResolutionCheck(fsr.ContextCount() == 0, "ReleaseAll drops every FSR history");
        RetireReleased();
        session_.Retire(builtInHistory_);
    }

    bool Supported() const noexcept {
        return upscaler.QueryCaps(device_.Caps()).supported;
    }

    bool FsrSupported() const noexcept {
        return fsr.QueryCaps(device_.Caps()).supported;
    }

    bool Open() noexcept {
        return render::OpenPostChain(allocator_, shaders_, session_.Cache(), post_).IsOk() &&
               render::OpenLensDistortion(allocator_, shaders_,
                                          shaders::Host().SharedConstantSlots(), lens_)
                   .IsOk() &&
               lens_.IsOpen();
    }

    // 프레임 하나를 돌리고 output(과 builtInOutput)을 채운다.
    bool Run(const FrameDesc& desc) noexcept {
        if (!BuildInputs(desc)) {
            SuperResolutionCheck(false, "the frame inputs are built");
            return false;
        }

        FrameRun run{this, &desc, render::RenderHandle{}};
        post_test::Captures captures;
        const bool ok = session_.Run(&Harness::AddFrame, &run, captures);
        RetireReleased();
        session_.Retire(builtInHistory_);
        builtInHistory_ = run.builtInHistory;
        return ok;
    }

    // 프레임 하나의 pass를 모두 넣은 그래프를 실패시킨다. 아무것도 그려지지 않는다.
    bool RunFailing(const FrameDesc& desc) noexcept {
        FrameRun run{this, &desc, render::RenderHandle{}};
        const bool ok = BuildInputs(desc) && session_.RunFailing(&Harness::AddFrame, &run);
        RetireReleased();
        return ok;
    }

    render::SuperResolutionUpscaler upscaler;
    render::FsrUpscaler fsr;
    Image output;
    Image builtInOutput;
    // 가시화 그림이다.
    Image shown;

private:
    struct FrameRun {
        Harness* self = nullptr;
        const FrameDesc* desc = nullptr;
        render::RenderHandle builtInHistory;
    };

    static Vec2d JitterOf(const FrameDesc& desc) noexcept {
        const uint32 count = render::SuperResolutionSampleCount(
            static_cast<double>(desc.renderSize.x) / static_cast<double>(OutputSize.x));
        return render::TemporalJitterPixels(desc.index % count, true, true);
    }

    static IntVec2 ExtentOf(const FrameDesc& desc) noexcept {
        return ViewMin + desc.renderSize + IntVec2(GarbageBorder, GarbageBorder);
    }

    // 화소 가운데 하나만 표본한다(래스터와 같다). 바탕의 움직임은 행렬로 알 수 있어 velocity를 쓰지
    // 않고, 물체만 쓴다.
    bool BuildInputs(const FrameDesc& desc) noexcept {
        const IntVec2 extent = ExtentOf(desc);
        if (!color_.Resize(extent, true) || !depth_.Resize(extent, false) ||
            !velocity_.Resize(extent, true) || !translucency_.Resize(extent, true) ||
            !gbuffer_.Resize(extent, true)) {
            return false;
        }

        Pattern pattern = desc.pattern;
        pattern.plate = pattern.plate && !desc.separatePlate;
        const Vec2d jitter = JitterOf(desc);
        const double scaleX =
            static_cast<double>(OutputSize.x) / static_cast<double>(desc.renderSize.x);
        const double scaleY =
            static_cast<double>(OutputSize.y) / static_cast<double>(desc.renderSize.y);
        for (int32 y = 0; y < extent.y; ++y) {
            for (int32 x = 0; x < extent.x; ++x) {
                const int32 column = x - ViewMin.x;
                const int32 row = y - ViewMin.y;
                const bool inside = column >= 0 && row >= 0 && column < desc.renderSize.x &&
                                    row < desc.renderSize.y;
                // 장면이 jitter만큼 밀려 그려지므로 표본 자리는 반대로 간다.
                const double sampleX = (column + 0.5 - jitter.x) * scaleX;
                const double sampleY = (row + 0.5 - jitter.y) * scaleY;
                Sample sample;
                if (inside) {
                    sample = ShadePattern(pattern, sampleX, sampleY);
                }

                const bool covered = InsidePlate(sampleX, sampleY);

                for (uint32 channel = 0; channel < 4; ++channel) {
                    color_.Set(x, y, channel,
                               inside ? static_cast<float>(sample.color[channel])
                                      : GarbageColor[channel]);
                    velocity_.Set(x, y, channel, 0.0f);
                    gbuffer_.Set(x, y, channel, sample.foliage ? FoliageModel : SurfaceModel);
                    const double plate = channel < 3 ? PlateColor[channel] : PlateTransmittance;
                    const double nothing = channel < 3 ? 0.0 : 1.0;
                    translucency_.Set(x, y, channel,
                                      inside ? static_cast<float>(covered ? plate : nothing)
                                             : GarbageColor[channel]);
                }

                depth_.Set(x, y, 0,
                           inside ? TestDeviceDepth(desc.orthographic,
                                                    sample.object ? ObjectDepth : BackgroundDepth)
                                  : 1.0f);
                velocity_.Set(x, y, 0,
                              sample.object
                                  ? static_cast<float>(-desc.pattern.objectStep / OutputSize.x)
                                  : render::RendererVelocityNotWrittenMarker);
            }
        }

        return true;
    }

    static bool AddFrame(void* user, render::RenderGraph& graph, render::PipelineCache& cache,
                         post_test::Captures& captures) noexcept {
        FrameRun& run = *static_cast<FrameRun*>(user);
        Harness& self = *run.self;
        const FrameDesc& desc = *run.desc;
        render::UpscaleInputs inputs;
        if (!Upload(graph, self.allocator_, self.color_, "TsrTestColor", inputs.color) ||
            !Upload(graph, self.allocator_, self.depth_, "TsrTestDepth", inputs.depth) ||
            !Upload(graph, self.allocator_, self.velocity_, "TsrTestVelocity", inputs.motion)) {
            return false;
        }

        if (desc.separatePlate && !Upload(graph, self.allocator_, self.translucency_,
                                          "TsrTestTranslucency", inputs.separateTranslucency)) {
            return false;
        }

        if (desc.settings.thinGeometry &&
            !Upload(graph, self.allocator_, self.gbuffer_, "TsrTestGBuffer", inputs.gbufferB)) {
            return false;
        }

        inputs.lensDistortionShaders = &self.lens_;
        if (desc.lens.enabled) {
            auto lut = render::AddLensDistortionLutPass(graph, cache, self.shaders_, self.lens_,
                                                        desc.lens);
            if (!lut) {
                return false;
            }

            inputs.lensDistortion = desc.lens;
            inputs.lensDistortionLut = lut.Value();
        }

        inputs.passthroughTranslucencyAlpha = desc.passthroughAlpha;
        const Vec2d jitter = JitterOf(desc);
        const Pattern& pattern = desc.pattern;
        inputs.view = desc.view;
        inputs.nearPlane = static_cast<float>(NearPlane);
        inputs.tanHalfFov =
            Vec2(1.0f, static_cast<float>(OutputSize.y) / static_cast<float>(OutputSize.x));
        inputs.colorRectMin = ViewMin;
        inputs.colorExtent = ExtentOf(desc);
        inputs.renderSize = desc.renderSize;
        inputs.outputSize = OutputSize;
        inputs.jitter = Vec2(static_cast<float>(jitter.x), static_cast<float>(jitter.y));
        inputs.deltaTime = FrameSeconds;
        inputs.resetHistory = desc.reset;
        inputs.frameIndex = desc.index;
        inputs.engineShaders = &self.shaders_;
        inputs.viewToClip = TestProjection(desc.orthographic);
        inputs.superResolution = desc.settings;
        inputs.propagateAlpha = desc.propagateAlpha;
        // 지금 (x, y)에 보이는 바탕은 확대가 없으면 지난 프레임에 (x + step, y + step)에 있었다.
        inputs.translatedWorldToClip = TestWorldToClip(pattern.panX, pattern.panY, pattern.zoom);
        inputs.clipToTranslatedWorld = TestClipToWorld(pattern.panX, pattern.panY, pattern.zoom);
        inputs.clipToPrevClip =
            inputs.clipToTranslatedWorld * TestWorldToClip(pattern.panX - pattern.panStepX,
                                                           pattern.panY - pattern.panStepY,
                                                           pattern.previousZoom);
        inputs.rotationalClipToPrevClip = inputs.clipToPrevClip;
        render::GraphTexture visualization;
        inputs.visualization = desc.visualize ? &visualization : nullptr;
        render::TemporalUpscalerAdapter& adapter =
            desc.fsr ? static_cast<render::TemporalUpscalerAdapter&>(self.fsr)
                     : static_cast<render::TemporalUpscalerAdapter&>(self.upscaler);
        auto written = adapter.AddPasses(graph, cache, inputs);
        if (!written || !captures.Add(written.Value(), self.output, OutputSize, true)) {
            return false;
        }

        if (desc.visualize && (visualization.IsNull() ||
                               !captures.Add(visualization, self.shown, OutputSize, true))) {
            return false;
        }

        return !desc.compareBuiltIn || AddBuiltIn(run, graph, cache, inputs, captures);
    }

    static bool AddBuiltIn(FrameRun& run, render::RenderGraph& graph, render::PipelineCache& cache,
                           render::UpscaleInputs inputs, post_test::Captures& captures) noexcept {
        Harness& self = *run.self;
        if (!self.builtInHistory_.IsNull()) {
            auto history = graph.ImportTexture(self.builtInHistory_, "TsrTestBuiltInHistory");
            if (!history) {
                return false;
            }

            inputs.history = history.Value();
            inputs.historySize = OutputSize;
        }

        render::TemporalUpscaler builtIn(self.post_.temporal, true);
        auto written = builtIn.AddPasses(graph, cache, inputs);
        if (!written) {
            return false;
        }

        return captures.AddKept(written.Value(), self.builtInOutput, OutputSize,
                                run.builtInHistory);
    }

    void RetireReleased() noexcept {
        retired_.Clear();
        upscaler.TakeRetiredHandles(retired_);
        fsr.TakeRetiredHandles(retired_);
        for (const render::RenderHandle handle : retired_) {
            session_.Retire(handle);
        }
    }

    graphics::Device& device_;
    Allocator& allocator_;
    render::ShaderSet& shaders_;
    post_test::GraphSession session_;
    render::PostChainShaders post_;
    render::LensDistortionShaders lens_;
    Image color_;
    Image depth_;
    Image velocity_;
    Image translucency_;
    Image gbuffer_;
    Array<render::RenderHandle> retired_;
    render::RenderHandle builtInHistory_;
};

// 출력 화소를 초표본한 기준이다. 렌즈 왜곡이 있으면 표본마다 보이는 곧은 자리의 색이고, 화면 밖은
// 검정이다.
bool BuildReference(const Pattern& pattern, Image& out,
                    const render::LensDistortionPlan& lens = {}) noexcept {
    if (!out.Resize(OutputSize, true)) {
        return false;
    }

    constexpr double Weight = 1.0 / (ReferenceSamples * ReferenceSamples);
    for (int32 y = 0; y < OutputSize.y; ++y) {
        for (int32 x = 0; x < OutputSize.x; ++x) {
            double sum[4] = {};
            for (int32 index = 0; index < ReferenceSamples * ReferenceSamples; ++index) {
                double sampleX = x + (index % ReferenceSamples + 0.5) / ReferenceSamples;
                double sampleY = y + (index / ReferenceSamples + 0.5) / ReferenceSamples;
                if (lens.enabled) {
                    const render::PaniniPoint straight = render::UndistortScreenUv(
                        lens, render::PaniniPoint{sampleX / OutputSize.x, sampleY / OutputSize.y});
                    if (straight.x < 0.0 || straight.y < 0.0 || straight.x > 1.0 ||
                        straight.y > 1.0) {
                        continue;
                    }

                    sampleX = straight.x * OutputSize.x;
                    sampleY = straight.y * OutputSize.y;
                }

                const Sample sample = ShadePattern(pattern, sampleX, sampleY);
                for (uint32 channel = 0; channel < 4; ++channel) {
                    sum[channel] += sample.color[channel] * Weight;
                }
            }

            for (uint32 channel = 0; channel < 4; ++channel) {
                out.Set(x, y, channel, static_cast<float>(sum[channel]));
            }
        }
    }

    return true;
}

// 두 화소의 톤을 누른 색 거리(채널 평균)다. 유한하지 않은 값은 가장 먼 거리다.
double PixelDistance(const Image& a, const Image& b, int32 x, int32 y) noexcept {
    double sum = 0.0;
    for (uint32 channel = 0; channel < 3; ++channel) {
        const float left = a.At(x, y, channel);
        const float right = b.At(x, y, channel);
        if (!math::IsFinite(left) || !math::IsFinite(right)) {
            return 1.0;
        }

        sum += math::Abs(Compress(double{left}) - Compress(double{right}));
    }

    return sum / 3.0;
}

// a의 화소에서 b의 5 × 5 이웃 가운데 가장 닮은 화소까지의 거리다. 표본이 하나뿐인 화소는 바로 옆
// 무늬의 색일 수 있다.
double NeighborhoodDistance(const Image& a, const Image& b, int32 x, int32 y) noexcept {
    double least = 1.0;
    for (int32 dy = -2; dy <= 2; ++dy) {
        for (int32 dx = -2; dx <= 2; ++dx) {
            double sum = 0.0;
            for (uint32 channel = 0; channel < 3; ++channel) {
                const float left = a.At(x, y, channel);
                if (!math::IsFinite(left)) {
                    return 1.0;
                }

                sum += math::Abs(Compress(double{left}) -
                                 Compress(double{b.At(x + dx, y + dy, channel)}));
            }

            least = math::Min(least, sum / 3.0);
        }
    }

    return least;
}

double AverageDistance(const Image& a, const Image& b) noexcept {
    double sum = 0.0;
    for (int32 y = 0; y < OutputSize.y; ++y) {
        for (int32 x = 0; x < OutputSize.x; ++x) {
            sum += PixelDistance(a, b, x, y);
        }
    }

    return sum / (static_cast<double>(OutputSize.x) * OutputSize.y);
}

double Psnr(const Image& image, const Image& reference) noexcept {
    double sum = 0.0;
    for (int32 y = 0; y < OutputSize.y; ++y) {
        for (int32 x = 0; x < OutputSize.x; ++x) {
            for (uint32 channel = 0; channel < 3; ++channel) {
                const float value = image.At(x, y, channel);
                if (!math::IsFinite(value) || value < 0.0f) {
                    return 0.0;
                }

                sum += math::Square(Compress(double{value}) -
                                    Compress(double{reference.At(x, y, channel)}));
            }
        }
    }

    const double error = sum / (3.0 * OutputSize.x * OutputSize.y);
    return error > 0.0
               ? -10.0 * platform::PlatformMath::Log2(error) / platform::PlatformMath::Log2(10.0)
               : 99.0;
}

double AverageColor(const Image& image) noexcept {
    double sum = 0.0;
    for (int32 y = 0; y < OutputSize.y; ++y) {
        for (int32 x = 0; x < OutputSize.x; ++x) {
            for (uint32 channel = 0; channel < 3; ++channel) {
                sum += Compress(double{image.At(x, y, channel)});
            }
        }
    }

    return sum / (3.0 * OutputSize.x * OutputSize.y);
}

// 재투영 field와 되살리기를 켠다. 남긴 프레임 넷이 28프레임마다 한 바퀴 돈다.
void UseKeptFrames(render::PostSuperResolutionSettings& settings) noexcept {
    settings.reprojectionField = true;
    settings.resurrection = true;
    settings.resurrectionPersistentFrameCount = 4;
    settings.resurrectionPersistentFrameInterval = 7;
}

struct StillCase {
    const char* name;
    IntVec2 renderSize;
    float historyPercentage;
    bool orthographic;
    bool fullPrecision;
    // 재투영 field와 이력 되살리기를 켠다(54.4절).
    bool kept;
    double minPsnr;
};

// 멈춘 화면은 쌓일수록 초표본에 가까워진다.
void CheckStillFrames(Harness& harness, Allocator& allocator) noexcept {
    constexpr uint32 Frames = 64;
    const StillCase cases[] = {
        {"still 50%", HalfSize, 100.0f, false, false, false, MinHalfPsnr},
        {"still 67%", TwoThirdsSize, 100.0f, false, false, false, MinTwoThirdsPsnr},
        {"still 100%", OutputSize, 100.0f, false, false, false, MinNativePsnr},
        {"still 50% orthographic", HalfSize, 100.0f, true, false, false, MinHalfPsnr},
        {"still 67% with a 200% RGBA16Float history", TwoThirdsSize, 200.0f, false, true, false,
         MinTwoThirdsPsnr},
        {"still 50% with the field and resurrection", HalfSize, 100.0f, false, false, true,
         MinHalfPsnr},
    };
    Image reference(allocator);
    SuperResolutionCheck(BuildReference(Pattern{}, reference), "the still reference is built");
    for (const StillCase& entry : cases) {
        FrameDesc frame;
        frame.renderSize = entry.renderSize;
        frame.orthographic = entry.orthographic;
        frame.settings.historyScreenPercentage = entry.historyPercentage;
        frame.settings.historyR11G11B10 = !entry.fullPrecision;
        if (entry.kept) {
            UseKeptFrames(frame.settings);
        }

        frame.compareBuiltIn = true;
        bool ok = true;
        for (uint32 index = 0; ok && index < Frames; ++index) {
            frame.index = index;
            frame.reset = index == 0;
            ok = harness.Run(frame);
        }

        if (!ok) {
            continue;
        }

        const double psnr = Psnr(harness.output, reference);
        const double builtIn = Psnr(harness.builtInOutput, reference);
        printf("    super resolution %s: %.2f dB (built-in %.2f dB)\n", entry.name, psnr, builtIn);
        SuperResolutionCheck(psnr >= entry.minPsnr, "a still image converges to the reference");
        SuperResolutionCheck(psnr >= builtIn, "a still image is at least as close as built-in TAA");
        bool opaque = true;
        for (int32 y = 0; y < OutputSize.y; ++y) {
            for (int32 x = 0; x < OutputSize.x; ++x) {
                opaque = opaque && harness.output.At(x, y, 3) == 1.0f;
            }
        }

        SuperResolutionCheck(opaque, "the alpha is 1 when alpha is not propagated");
    }
}

// 별도로 준 반투명은 미리 합성한 장면과 같은 그림이 된다(54.3절).
void CheckSeparateTranslucency(Harness& harness, Allocator& allocator) noexcept {
    constexpr uint32 Frames = 64;
    FrameDesc frame;
    frame.renderSize = TwoThirdsSize;
    frame.pattern.plate = true;
    frame.propagateAlpha = true;
    const auto run = [&]() noexcept {
        bool ok = true;
        for (uint32 index = 0; ok && index < Frames; ++index) {
            frame.index = index;
            frame.reset = index == 0;
            ok = harness.Run(frame);
        }

        return ok;
    };
    Image reference(allocator);
    Image composed(allocator);
    if (!BuildReference(frame.pattern, reference) || !composed.Resize(OutputSize, true) || !run()) {
        SuperResolutionCheck(false, "the composed translucency frames run");
        return;
    }

    for (int32 y = 0; y < OutputSize.y; ++y) {
        for (int32 x = 0; x < OutputSize.x; ++x) {
            for (uint32 channel = 0; channel < 4; ++channel) {
                composed.Set(x, y, channel, harness.output.At(x, y, channel));
            }
        }
    }

    frame.separatePlate = true;
    if (!run()) {
        return;
    }

    double distance = 0.0;
    for (int32 y = 0; y < OutputSize.y; ++y) {
        for (int32 x = 0; x < OutputSize.x; ++x) {
            distance += PixelDistance(harness.output, composed, x, y);
        }
    }

    distance /= static_cast<double>(OutputSize.x) * OutputSize.y;
    const double psnr = Psnr(harness.output, reference);
    printf("    super resolution separate translucency: %.2f dB (composed %.2f dB), apart %.4f\n",
           psnr, Psnr(composed, reference), distance);
    SuperResolutionCheck(psnr >= MinTwoThirdsPsnr,
                         "separate translucency converges to the reference");
    SuperResolutionCheck(distance <= MaxSeparateDistance,
                         "separate translucency matches the composed scene");
    // 판 안쪽 불투명 화소의 알파다.
    constexpr IntVec2 InPlate(64, 60);
    constexpr double AlphaTolerance = 0.01;
    SuperResolutionCheck(math::Abs(harness.output.At(InPlate.x, InPlate.y, 3) -
                                   PlateTransmittance) <= AlphaTolerance,
                         "separate translucency multiplies the alpha");
    frame.passthroughAlpha = true;
    if (run()) {
        SuperResolutionCheck(harness.output.At(InPlate.x, InPlate.y, 3) == 1.0f,
                             "alpha passthrough keeps the scene alpha");
    }
}

// 카메라 회전은 velocity 없이 행렬만으로 이력을 옮긴다. 가로·세로 부호가 틀리면 흐려진다.
void CheckCameraPan(Harness& harness, Allocator& allocator) noexcept {
    constexpr uint32 Frames = 48;
    FrameDesc frame;
    frame.renderSize = TwoThirdsSize;
    frame.pattern.panStepX = 1.3;
    frame.pattern.panStepY = -0.7;
    bool ok = true;
    for (uint32 index = 0; ok && index < Frames; ++index) {
        frame.index = index;
        frame.reset = index == 0;
        frame.pattern.panX = frame.pattern.panStepX * index;
        frame.pattern.panY = 40.0 + frame.pattern.panStepY * index;
        ok = harness.Run(frame);
    }

    Image reference(allocator);
    if (!ok || !BuildReference(frame.pattern, reference)) {
        SuperResolutionCheck(false, "the panning frames run");
        return;
    }

    const double psnr = Psnr(harness.output, reference);
    printf("    super resolution camera pan: %.2f dB\n", psnr);
    SuperResolutionCheck(psnr >= MinPanPsnr, "a panning image stays close to the reference");
}

// 다가가는 카메라다. 확대되는 면은 화소마다 벡터가 달라서, field가 이력 화소 자리의 벡터를
// 바로잡는다.
double MeasureZoom(Harness& harness, Allocator& allocator, bool field) noexcept {
    constexpr uint32 StillFrames = 24;
    constexpr uint32 ZoomFrames = 16;
    constexpr double ZoomStep = 1.05;
    FrameDesc frame;
    frame.renderSize = HalfSize;
    frame.settings.reprojectionField = field;
    for (uint32 index = 0; index < StillFrames + ZoomFrames; ++index) {
        frame.index = index;
        frame.reset = index == 0;
        frame.pattern.previousZoom = frame.pattern.zoom;
        if (index >= StillFrames) {
            frame.pattern.zoom *= ZoomStep;
        }

        if (!harness.Run(frame)) {
            return -1.0;
        }
    }

    Image reference(allocator);
    return BuildReference(frame.pattern, reference) ? Psnr(harness.output, reference) : -1.0;
}

void CheckZoom(Harness& harness, Allocator& allocator) noexcept {
    const double off = MeasureZoom(harness, allocator, false);
    const double on = MeasureZoom(harness, allocator, true);
    printf("    super resolution zoom: %.2f dB, without the field %.2f dB\n", on, off);
    SuperResolutionCheck(on >= MinZoomPsnr, "a zooming image stays close to the reference");
    SuperResolutionCheck(on >= off - MaxFieldLoss, "the reprojection field does not blur a zoom");
}

// 잠깐 가렸다가 드러난 자리다. 되살리면 첫 프레임부터 오래 쌓은 색이 보인다.
double MeasureUncovered(Harness& harness, const Image& background, bool resurrection) noexcept {
    constexpr uint32 StillFrames = 64;
    constexpr uint32 CoveredFrames = 6;
    constexpr double Left = 40.0;
    FrameDesc frame;
    frame.renderSize = HalfSize;
    if (resurrection) {
        UseKeptFrames(frame.settings);
        frame.settings.reprojectionField = false;
    }

    for (uint32 index = 0; index <= StillFrames + CoveredFrames; ++index) {
        frame.index = index;
        frame.reset = index == 0;
        const bool covered = index >= StillFrames && index < StillFrames + CoveredFrames;
        frame.pattern.objectLeft = covered ? Left : -1.0;
        if (!harness.Run(frame)) {
            return -1.0;
        }
    }

    double sum = 0.0;
    int32 count = 0;
    for (int32 y = static_cast<int32>(ObjectTop) + 2;
         y < static_cast<int32>(ObjectTop + ObjectSize) - 2; ++y) {
        for (int32 x = static_cast<int32>(Left) + 2; x < static_cast<int32>(Left + ObjectSize) - 2;
             ++x) {
            sum += PixelDistance(harness.output, background, x, y);
            ++count;
        }
    }

    return sum / count;
}

void CheckResurrection(Harness& harness, Allocator& allocator) noexcept {
    Image background(allocator);
    if (!BuildReference(Pattern{}, background)) {
        SuperResolutionCheck(false, "the resurrection reference is built");
        return;
    }

    const double off = MeasureUncovered(harness, background, false);
    const double on = MeasureUncovered(harness, background, true);
    printf("    super resolution uncovered distance: %.4f, without resurrection %.4f\n", on, off);
    SuperResolutionCheck(on >= 0.0 && off > 0.0, "the uncovered frames run");
    SuperResolutionCheck(on <= off * MaxResurrectionRatio,
                         "resurrection restores what was hidden for a moment");
}

// 물체가 떠난 자리에는 잔상이 남지 않고, 새로 드러난 화소는 첫 프레임부터 바탕 색이다.
void CheckMovingObject(Harness& harness, Allocator& allocator, bool orthographic,
                       bool kept) noexcept {
    constexpr uint32 StillFrames = 24;
    constexpr uint32 MovingFrames = 14;
    constexpr uint32 SettleFrames = 8;
    constexpr double Step = 4.0;
    constexpr double StartLeft = 12.0;
    FrameDesc frame;
    frame.renderSize = TwoThirdsSize;
    frame.orthographic = orthographic;
    if (kept) {
        UseKeptFrames(frame.settings);
    }

    bool ok = true;
    for (uint32 index = 0; ok && index < StillFrames + MovingFrames; ++index) {
        const uint32 moved = index < StillFrames ? 0 : index - StillFrames + 1;
        frame.index = index;
        frame.reset = index == 0;
        frame.pattern.objectLeft = StartLeft + Step * moved;
        frame.pattern.objectStep = moved > 0 ? Step : 0.0;
        ok = harness.Run(frame);
    }

    Image background(allocator);
    Image withObject(allocator);
    if (!ok || !BuildReference(Pattern{}, background) ||
        !BuildReference(frame.pattern, withObject)) {
        SuperResolutionCheck(false, "the moving object frames run");
        return;
    }

    // 떠난 지 SettleFrames가 넘은 세로 띠의 가운데 부분이다.
    const int32 top = static_cast<int32>(ObjectTop) + 2;
    const int32 bottom = static_cast<int32>(ObjectTop + ObjectSize) - 2;
    const int32 firstLeft = static_cast<int32>(StartLeft) + 1;
    const int32 settledRight =
        static_cast<int32>(StartLeft + Step * (MovingFrames - SettleFrames)) - 1;
    double sum = 0.0;
    int32 count = 0;
    for (int32 y = top; y < bottom; ++y) {
        for (int32 x = firstLeft; x < settledRight; ++x) {
            sum += PixelDistance(harness.output, background, x, y);
            ++count;
        }
    }

    const double ghost = sum / count;
    printf("    super resolution ghost distance%s%s: %.4f\n", orthographic ? " (orthographic)" : "",
           kept ? " (field and resurrection)" : "", ghost);
    SuperResolutionCheck(ghost <= MaxGhostDistance, "a moving object leaves no trail");

    // 이번 프레임에 드러난 띠다. 물체에 닿은 화소는 가장자리가 섞이므로 뺀다.
    const int32 revealedRight = static_cast<int32>(frame.pattern.objectLeft) - 1;
    const int32 revealedLeft = static_cast<int32>(frame.pattern.objectLeft - Step);
    const int32 middle = static_cast<int32>(frame.pattern.objectLeft + ObjectSize * 0.5);
    double worstShare = 0.0;
    int32 worstX = 0;
    int32 worstY = 0;
    for (int32 y = top; y < bottom; ++y) {
        const double objectDistance = NeighborhoodDistance(withObject, background, middle, y);
        for (int32 x = revealedLeft; x < revealedRight; ++x) {
            const double share =
                NeighborhoodDistance(harness.output, background, x, y) / objectDistance;
            if (!(share <= worstShare)) {
                worstShare = share;
                worstX = x;
                worstY = y;
            }
        }
    }

    printf("    super resolution revealed pixel (%d, %d) of [%d, %d): %.3f of the object, color "
           "%.3f %.3f %.3f\n",
           worstX, worstY, revealedLeft, revealedRight, worstShare,
           static_cast<double>(harness.output.At(worstX, worstY, 0)),
           static_cast<double>(harness.output.At(worstX, worstY, 1)),
           static_cast<double>(harness.output.At(worstX, worstY, 2)));
    SuperResolutionCheck(worstShare < 0.5, "newly revealed pixels show the background at once");
    bool object = true;
    for (int32 y = top; y < bottom; ++y) {
        object = object && PixelDistance(harness.output, withObject, middle, y) < 0.02;
    }

    SuperResolutionCheck(object, "the inside of the moving object keeps its color");
}

// 멈춘 화면을 돌리고, 마지막 프레임들에서 화소마다 구한 분산의 평균을 돌려준다. 실패하면 음수다.
double MeasureVariance(Harness& harness, Allocator& allocator, FrameDesc frame) noexcept {
    const usize count = static_cast<usize>(OutputSize.x) * static_cast<usize>(OutputSize.y);
    Array<double> sums(allocator);
    Array<double> squares(allocator);
    if (!sums.TryResize(count) || !squares.TryResize(count)) {
        return -1.0;
    }

    for (usize index = 0; index < count; ++index) {
        sums[index] = 0.0;
        squares[index] = 0.0;
    }

    for (uint32 frameIndex = 0; frameIndex < VarianceFrames; ++frameIndex) {
        frame.index = frameIndex;
        frame.reset = frameIndex == 0;
        if (!harness.Run(frame)) {
            return -1.0;
        }

        if (frameIndex < VarianceFrames - MeasuredFrames) {
            continue;
        }

        for (usize index = 0; index < count; ++index) {
            const int32 x = static_cast<int32>(index % static_cast<usize>(OutputSize.x));
            const int32 y = static_cast<int32>(index / static_cast<usize>(OutputSize.x));
            const double value = Compress(double{harness.output.At(x, y, 1)});
            sums[index] += value;
            squares[index] += value * value;
        }
    }

    double variance = 0.0;
    for (usize index = 0; index < count; ++index) {
        const double mean = sums[index] / MeasuredFrames;
        variance += squares[index] / MeasuredFrames - mean * mean;
    }

    return variance / static_cast<double>(count);
}

// render 화소와 주기가 거의 같은 줄무늬는 jitter마다 통째로 밝아졌다 어두워진다.
double MeasureFlickering(Harness& harness, Allocator& allocator, bool flickering) noexcept {
    FrameDesc frame;
    frame.renderSize = HalfSize;
    frame.pattern.gridPeriod = 2.08;
    frame.settings.flickering = flickering;
    return MeasureVariance(harness, allocator, frame);
}

void CheckFlickering(Harness& harness, Allocator& allocator) noexcept {
    const double off = MeasureFlickering(harness, allocator, false);
    const double on = MeasureFlickering(harness, allocator, true);
    printf("    super resolution flicker variance: %.6f, without the measurement %.6f\n", on, off);
    SuperResolutionCheck(on >= 0.0 && off > 0.0, "the flickering frames run");
    SuperResolutionCheck(on <= off * MaxFlickerRatio, "the flicker measurement calms a fine grid");
}

// 줄을 없앤 뒤 frames프레임을 돌리고 바탕과의 거리를 돌려준다(MeasureVariance 바로 뒤). 실패하면
// 음수다.
double MeasureFade(Harness& harness, const Image& background, FrameDesc frame, uint32 first,
                   uint32 frames) noexcept {
    frame.pattern.wires = false;
    for (uint32 index = 0; index < frames; ++index) {
        // MeasureVariance가 쓴 번호 뒤로 잇는다.
        frame.index = VarianceFrames + first + index;
        if (!harness.Run(frame)) {
            return -1.0;
        }
    }

    return AverageDistance(harness.output, background);
}

// render 화소보다 가는 줄은 프레임마다 나타났다 사라진다. 판정을 켜면 덜 깜박이고 모양을 지키며,
// 줄이 없어지면 바탕만 남는다. 깜박임 판정이 줄의 진폭을 프레임마다 5%씩 잊으므로(UE와 같다)
// 그동안은 이력이 남는다. 가는 물체 판정이 그 시간을 늘리지는 않아야 한다.
void CheckThinGeometry(Harness& harness, Allocator& allocator) noexcept {
    constexpr uint32 EarlyFrames = 24;
    constexpr uint32 FadeFrames = 160;
    FrameDesc frame;
    frame.renderSize = HalfSize;
    frame.pattern.wires = true;
    Image reference(allocator);
    Image background(allocator);
    if (!BuildReference(frame.pattern, reference) || !BuildReference(Pattern{}, background)) {
        SuperResolutionCheck(false, "the thin geometry references are built");
        return;
    }

    const double offVariance = MeasureVariance(harness, allocator, frame);
    const double offPsnr = Psnr(harness.output, reference);
    const double offEarly = MeasureFade(harness, background, frame, 0, EarlyFrames);
    const double offGhost =
        MeasureFade(harness, background, frame, EarlyFrames, FadeFrames - EarlyFrames);
    frame.settings.thinGeometry = true;
    const double onVariance = MeasureVariance(harness, allocator, frame);
    const double onPsnr = Psnr(harness.output, reference);
    render::SuperResolutionHistoryState state;
    SuperResolutionCheck(
        harness.upscaler.HistoryState(render::RenderSceneId{}, frame.view, state) &&
            state.thinGeometry,
        "the stored history has a coverage texture");

    const double early = MeasureFade(harness, background, frame, 0, EarlyFrames);
    const double ghost =
        MeasureFade(harness, background, frame, EarlyFrames, FadeFrames - EarlyFrames);
    // 줄이 처음부터 없던 화면도 낮은 해상도의 오차만큼은 바탕과 다르다.
    frame.pattern.wires = false;
    const double cleanVariance = MeasureVariance(harness, allocator, frame);
    const double clean = AverageDistance(harness.output, background);
    if (onVariance < 0.0 || offVariance <= 0.0 || offEarly < 0.0 || offGhost < 0.0 || early < 0.0 ||
        ghost < 0.0 || cleanVariance < 0.0) {
        SuperResolutionCheck(false, "the thin geometry frames run");
        return;
    }

    printf("    super resolution thin geometry variance: %.6f, off %.6f; %.2f dB, off %.2f dB\n",
           onVariance, offVariance, onPsnr, offPsnr);
    printf("    super resolution wires removed for %u and %u frames: distance %.4f and %.4f, off "
           "%.4f and %.4f, never drawn %.4f, with wires %.4f\n",
           EarlyFrames, FadeFrames, early, ghost, offEarly, offGhost, clean,
           AverageDistance(reference, background));
    SuperResolutionCheck(onVariance <= offVariance * MaxThinVarianceRatio,
                         "thin geometry detection calms wires thinner than a pixel");
    SuperResolutionCheck(onPsnr >= offPsnr - MaxThinLoss,
                         "thin geometry detection keeps the shape of wires");
    SuperResolutionCheck(ghost <= clean + MaxThinGhostDistance, "removed wires leave no trail");
    SuperResolutionCheck(early <= offEarly + MaxThinFadeLoss,
                         "thin geometry detection does not keep removed wires longer");
}

// 동적 해상도로 render 크기가 바뀌어도 이력은 이어진다.
void CheckRatioChange(Harness& harness, Allocator& allocator) noexcept {
    constexpr uint32 Frames = 48;
    Image reference(allocator);
    SuperResolutionCheck(BuildReference(Pattern{}, reference), "the ratio reference is built");
    FrameDesc frame;
    frame.renderSize = HalfSize;
    double before = 0.0;
    double averageBefore = 0.0;
    for (uint32 index = 0; index <= Frames; ++index) {
        frame.index = index;
        frame.reset = index == 0;
        if (index == Frames) {
            before = Psnr(harness.output, reference);
            averageBefore = AverageColor(harness.output);
            frame.renderSize = SixTenthsSize;
        }

        if (!harness.Run(frame)) {
            return;
        }
    }

    const double after = Psnr(harness.output, reference);
    const double averageAfter = AverageColor(harness.output);
    printf("    super resolution 50%% to 60%%: %.2f dB to %.2f dB, average %.4f to %.4f\n", before,
           after, averageBefore, averageAfter);
    SuperResolutionCheck(after >= before - MaxRatioChangeLoss,
                         "a new render size keeps the history");
    SuperResolutionCheck(math::Abs(averageAfter - averageBefore) <= MaxRatioChangeAverage,
                         "a new render size keeps the average color");
    render::SuperResolutionHistoryState state;
    SuperResolutionCheck(
        harness.upscaler.HistoryState(render::RenderSceneId{}, frame.view, state) && state.valid &&
            state.guideSize == SixTenthsSize,
        "the stored history remembers the new render size");
}

// cut 프레임은 앞 이력의 흔적이 없다: 처음 보는 view와 bit까지 같다.
void CheckCut(Harness& harness, Allocator& allocator) noexcept {
    constexpr uint32 Frames = 8;
    FrameDesc frame;
    frame.renderSize = TwoThirdsSize;
    frame.pattern.objectLeft = 40.0;
    bool ok = true;
    for (uint32 index = 0; ok && index < Frames; ++index) {
        frame.index = index;
        frame.reset = index == 0;
        ok = harness.Run(frame);
    }

    frame.pattern = Pattern{};
    frame.index = Frames;
    frame.reset = true;
    ok = ok && harness.Run(frame);
    Image cut(allocator);
    if (!ok || !cut.Resize(OutputSize, true)) {
        SuperResolutionCheck(false, "the cut frames run");
        return;
    }

    for (int32 y = 0; y < OutputSize.y; ++y) {
        for (int32 x = 0; x < OutputSize.x; ++x) {
            for (uint32 channel = 0; channel < 4; ++channel) {
                cut.Set(x, y, channel, harness.output.At(x, y, channel));
            }
        }
    }

    const usize histories = harness.upscaler.HistoryCount();
    frame.view = render::ViewId{SlotHandle{1, 1}};
    frame.reset = false;
    if (!harness.Run(frame)) {
        return;
    }

    bool same = true;
    for (int32 y = 0; y < OutputSize.y; ++y) {
        for (int32 x = 0; x < OutputSize.x; ++x) {
            for (uint32 channel = 0; channel < 4; ++channel) {
                same = same && cut.At(x, y, channel) == harness.output.At(x, y, channel);
            }
        }
    }

    SuperResolutionCheck(same, "a cut frame equals the first frame of a new view");
    SuperResolutionCheck(harness.upscaler.HistoryCount() == histories + 1,
                         "every view has its own history");
    harness.upscaler.RetireView(frame.view);
    SuperResolutionCheck(harness.upscaler.HistoryCount() == histories,
                         "a retired view drops its history");
}

bool KeepOutput(const Image& output, Image& kept) noexcept {
    if (!kept.Resize(OutputSize, true)) {
        return false;
    }

    for (int32 y = 0; y < OutputSize.y; ++y) {
        for (int32 x = 0; x < OutputSize.x; ++x) {
            for (uint32 channel = 0; channel < 4; ++channel) {
                kept.Set(x, y, channel, output.At(x, y, channel));
            }
        }
    }

    return true;
}

bool SameOutput(const Image& a, const Image& b) noexcept {
    bool same = true;
    for (int32 y = 0; y < OutputSize.y; ++y) {
        for (int32 x = 0; x < OutputSize.x; ++x) {
            for (uint32 channel = 0; channel < 4; ++channel) {
                same = same && a.At(x, y, channel) == b.At(x, y, channel);
            }
        }
    }

    return same;
}

// 그래프가 통째로 실패한 프레임(다른 기능의 오류여도 같다) 뒤에도 다음 프레임이 그려진다. 실패한
// 그래프가 이력을 새로 만들었으면(벌을 처음 쓰는 프레임) 그 이력은 없는
// 것이므로 다음 프레임은 새 view의 첫 프레임과 같다. 이어 쓰던 이력이면 계속 이어 간다.
void CheckFailedGraph(Harness& harness, Allocator& allocator, bool fsr, bool kept) noexcept {
    constexpr uint32 FramesAfter = 3;
    const uint32 failures[] = {0, 1, 2, 9};
    // 이력 자리를 처음 쓰는 프레임의 수다. 이력은 두 자리를 번갈아 쓴다(FSR도 같다). 남기는
    // 프레임이 있으면 첫 프레임이 그 자리를 따로 쓴다.
    const uint32 restarts = kept ? 3 : 2;
    uint32 viewIndex = fsr ? 20 : (kept ? 40 : 60);
    for (const uint32 failing : failures) {
        FrameDesc frame;
        frame.fsr = fsr;
        frame.renderSize = TwoThirdsSize;
        frame.view = render::ViewId{SlotHandle{viewIndex, 1}};
        ++viewIndex;
        if (kept) {
            UseKeptFrames(frame.settings);
        }

        bool ok = true;
        for (uint32 index = 0; ok && index < failing; ++index) {
            frame.index = index;
            frame.reset = index == 0;
            ok = harness.Run(frame);
        }

        frame.index = failing;
        frame.reset = failing == 0;
        ok = ok && harness.RunFailing(frame);
        frame.index = failing + 1;
        frame.reset = false;
        ok = ok && harness.Run(frame);
        SuperResolutionCheck(ok, "the frame after a failed graph is drawn");
        Image after(allocator);
        if (!ok || !KeepOutput(harness.output, after)) {
            continue;
        }

        FrameDesc first = frame;
        first.view = render::ViewId{SlotHandle{viewIndex, 1}};
        ++viewIndex;
        if (!harness.Run(first)) {
            continue;
        }

        const bool same = SameOutput(after, harness.output);
        printf("    %s%s: graph %u failed, the next frame %s\n", fsr ? "FSR" : "super resolution",
               kept ? " with kept frames" : "", failing,
               same ? "starts a new history" : "continues the history");
        SuperResolutionCheck(same == (failing < restarts),
                             "only a history made by the failed graph restarts");
        for (uint32 index = 0; ok && index < FramesAfter; ++index) {
            ++frame.index;
            ok = harness.Run(frame);
        }

        SuperResolutionCheck(ok, "the frames after a failed graph keep drawing");
    }
}

// 화소가 gray × (red, green, blue)인가다. gray는 그 자리 출력의 평균이고 가시화의 색은 그 배다.
bool TintIs(const Image& shown, const Image& output, int32 x, int32 y,
            const double (&tint)[3]) noexcept {
    const double gray =
        (static_cast<double>(output.At(x, y, 0)) + output.At(x, y, 1) + output.At(x, y, 2)) / 3.0;
    bool same = true;
    for (uint32 channel = 0; channel < 3; ++channel) {
        same = same && math::Abs(shown.At(x, y, channel) - gray * tint[channel]) <=
                           VisualizationTolerance * (1.0 + gray);
    }

    return same;
}

bool RunVisualized(Harness& harness, FrameDesc frame, uint32 frames) noexcept {
    bool ok = true;
    for (uint32 index = 0; ok && index < frames; ++index) {
        frame.index = index;
        frame.reset = index == 0;
        ok = harness.Run(frame);
    }

    return ok;
}

// 가시화(54.9절 TS5d)는 출력과 이력을 바꾸지 않고, 색의 뜻이 값과 맞는다.
void CheckVisualization(Harness& harness, Allocator& allocator) noexcept {
    constexpr uint32 Frames = 24;
    constexpr double Pink[3] = {1.0, 0.1, 0.5};
    FrameDesc frame;
    frame.renderSize = TwoThirdsSize;
    frame.view = render::ViewId{SlotHandle{2, 1}};
    Image plain(allocator);
    if (!RunVisualized(harness, frame, Frames) || !plain.Resize(OutputSize, true)) {
        SuperResolutionCheck(false, "the frames without visualization run");
        return;
    }

    const auto forEachPixel = [](auto&& body) noexcept {
        for (int32 y = 0; y < OutputSize.y; ++y) {
            for (int32 x = 0; x < OutputSize.x; ++x) {
                body(x, y);
            }
        }
    };
    forEachPixel([&](int32 x, int32 y) noexcept {
        for (uint32 channel = 0; channel < 4; ++channel) {
            plain.Set(x, y, channel, harness.output.At(x, y, channel));
        }
    });

    // 쌓인 표본: 첫 프레임은 빨강 쪽, 쌓인 뒤에는 녹색 쪽이다.
    frame.view = render::ViewId{SlotHandle{3, 1}};
    frame.visualize = true;
    frame.settings.visualizationMode = SUPER_RESOLUTION_VIEW_SAMPLE_COUNT;
    double greenShare[2] = {};
    for (uint32 pass = 0; pass < 2; ++pass) {
        if (!RunVisualized(harness, frame, pass == 0 ? 1 : Frames)) {
            SuperResolutionCheck(false, "the visualized frames run");
            return;
        }

        bool mixes = true;
        double red = 0.0;
        double green = 0.0;
        forEachPixel([&](int32 x, int32 y) noexcept {
            const double gray = (static_cast<double>(harness.output.At(x, y, 0)) +
                                 harness.output.At(x, y, 1) + harness.output.At(x, y, 2)) /
                                3.0;
            const double r = harness.shown.At(x, y, 0);
            const double g = harness.shown.At(x, y, 1);
            const double limit = VisualizationTolerance * (1.0 + gray);
            // 빨강 (1, .1, .1)과 녹색 (.1, 1, .1)을 섞으면 두 채널의 합이 1.1, 파랑이 0.1이다.
            mixes = mixes && math::Abs(r + g - 1.1 * gray) <= 2.0 * limit &&
                    math::Abs(harness.shown.At(x, y, 2) - 0.1 * gray) <= limit;
            red += r;
            green += g;
        });
        SuperResolutionCheck(mixes, "the sample count view mixes red and green over the image");
        greenShare[pass] = green / math::Max(red + green, 1.0e-6);
    }

    SuperResolutionCheck(greenShare[0] < 0.5 && greenShare[1] > greenShare[0],
                         "the sample count view turns green while samples accumulate");
    bool same = true;
    forEachPixel([&](int32 x, int32 y) noexcept {
        for (uint32 channel = 0; channel < 4; ++channel) {
            same = same && plain.At(x, y, channel) == harness.output.At(x, y, channel);
        }
    });
    SuperResolutionCheck(same, "the visualization leaves the output and the history unchanged");

    // 이력이 없는 프레임의 버림과, 끈 기능은 분홍이다.
    const auto allPink = [&](int32 mode, uint32 frames) noexcept {
        frame.settings.visualizationMode = mode;
        bool pink = RunVisualized(harness, frame, frames);
        forEachPixel([&](int32 x, int32 y) noexcept {
            pink = pink && TintIs(harness.shown, harness.output, x, y, Pink);
        });
        return pink;
    };
    SuperResolutionCheck(allPink(SUPER_RESOLUTION_VIEW_REJECTION, 1),
                         "the rejection view of a cut is pink");
    frame.settings.resurrection = false;
    frame.settings.flickering = false;
    frame.settings.reprojectionField = false;
    frame.settings.thinGeometry = false;
    SuperResolutionCheck(allPink(SUPER_RESOLUTION_VIEW_RESURRECTION, 2),
                         "the resurrection view is pink while it is off");
    SuperResolutionCheck(allPink(SUPER_RESOLUTION_VIEW_FLICKERING, 2),
                         "the flickering view is pink while it is off");
    SuperResolutionCheck(allPink(SUPER_RESOLUTION_VIEW_FIELD, 2),
                         "the field view is pink while it is off");

    // Overview의 빈 칸은 출력 그대로이고, 값이 있는 칸 가운데는 다르다.
    frame.settings = render::PostSuperResolutionSettings{};
    frame.settings.visualizationMode =
        static_cast<int32>(render::SuperResolutionVisualization::Overview);
    if (!RunVisualized(harness, frame, Frames)) {
        SuperResolutionCheck(false, "the overview frames run");
        return;
    }

    int32 tiles[render::SuperResolutionOverviewTileCount];
    render::SuperResolutionOverviewTiles(render::SuperResolutionVisualization::Overview,
                                         frame.settings, tiles);
    const IntVec2 tileSize = render::VisualizeBufferTileSize(OutputSize);
    bool emptyKept = true;
    uint32 changed[render::SuperResolutionOverviewTileCount] = {};
    forEachPixel([&](int32 x, int32 y) noexcept {
        const uint32 tile = static_cast<uint32>(
            (y / tileSize.y) * render::VisualizeBufferTilesPerSide + x / tileSize.x);
        bool equal = true;
        for (uint32 channel = 0; channel < 3; ++channel) {
            equal = equal && harness.shown.At(x, y, channel) == harness.output.At(x, y, channel);
        }

        changed[tile] += equal ? 0u : 1u;
        emptyKept = emptyKept && (equal || tiles[tile] != render::SuperResolutionEmptyTile);
    });
    bool drawn = true;
    for (uint32 tile = 0; tile < render::SuperResolutionOverviewTileCount; ++tile) {
        drawn = drawn && (tiles[tile] == render::SuperResolutionEmptyTile ||
                          changed[tile] * 2 > static_cast<uint32>(tileSize.x * tileSize.y));
    }

    SuperResolutionCheck(emptyKept, "empty overview tiles show the scene");
    SuperResolutionCheck(drawn, "every used overview tile is drawn");
}

// 알파 전파는 원판 안 0과 밖 1을 정확히 지킨다.
void CheckAlpha(Harness& harness) noexcept {
    constexpr uint32 Frames = 32;
    FrameDesc frame;
    frame.renderSize = TwoThirdsSize;
    frame.propagateAlpha = true;
    bool ok = true;
    for (uint32 index = 0; ok && index < Frames; ++index) {
        frame.index = index;
        frame.reset = index == 0;
        ok = harness.Run(frame);
    }

    SuperResolutionCheck(ok && harness.output.At(92, 28, 3) == 0.0f &&
                             harness.output.At(30, 70, 3) == 1.0f,
                         "propagated alpha reaches exactly 0 and 1");
}

render::LensDistortionPlan LensPlan(float distance, float screenFit = 1.0f) noexcept {
    constexpr double TanHalfFovX = 1.5;
    render::ViewLensSettings settings;
    settings.paniniDistance = distance;
    settings.paniniScreenFit = screenFit;
    return render::MakeLensDistortionPlan(settings, TanHalfFovX,
                                          TanHalfFovX * OutputSize.y / OutputSize.x, OutputSize);
}

// 이력을 쌓을 때 함께 하는 렌즈 왜곡이다(54.8절 TS5c).
void CheckLensStill(Harness& harness, Allocator& allocator) noexcept {
    constexpr uint32 Frames = 64;
    FrameDesc frame;
    frame.renderSize = TwoThirdsSize;
    frame.lens = LensPlan(1.0f);
    bool ok = frame.lens.enabled;
    for (uint32 index = 0; ok && index < Frames; ++index) {
        frame.index = index;
        frame.reset = index == 0;
        ok = harness.Run(frame);
    }

    Image reference(allocator);
    if (!ok || !BuildReference(frame.pattern, reference, frame.lens)) {
        SuperResolutionCheck(false, "the distorted frames run");
        return;
    }

    const double psnr = Psnr(harness.output, reference);
    printf("    super resolution lens distortion: %.2f dB\n", psnr);
    SuperResolutionCheck(psnr >= MinLensPsnr, "a distorted still image converges");
}

void CheckLensPan(Harness& harness, Allocator& allocator) noexcept {
    constexpr uint32 Frames = 48;
    FrameDesc frame;
    frame.renderSize = TwoThirdsSize;
    frame.lens = LensPlan(1.0f);
    frame.pattern.panStepX = 1.3;
    frame.pattern.panStepY = -0.7;
    bool ok = true;
    for (uint32 index = 0; ok && index < Frames; ++index) {
        frame.index = index;
        frame.reset = index == 0;
        frame.pattern.panX = frame.pattern.panStepX * index;
        frame.pattern.panY = 40.0 + frame.pattern.panStepY * index;
        ok = harness.Run(frame);
    }

    Image reference(allocator);
    if (!ok || !BuildReference(frame.pattern, reference, frame.lens)) {
        SuperResolutionCheck(false, "the distorted panning frames run");
        return;
    }

    const double psnr = Psnr(harness.output, reference);
    printf("    super resolution distorted camera pan: %.2f dB\n", psnr);
    SuperResolutionCheck(psnr >= MinLensPanPsnr, "a distorted panning image stays close");
}

// 왜곡을 켜고, 계수를 바꾸고, 끈 프레임마다 앞 이력을 그 왜곡으로 읽어 잇는다.
void CheckLensChange(Harness& harness, Allocator& allocator, bool kept) noexcept {
    constexpr uint32 Frames = 32;
    const render::LensDistortionPlan plans[] = {render::LensDistortionPlan{}, LensPlan(1.0f),
                                                LensPlan(0.8f), render::LensDistortionPlan{}};
    constexpr uint32 PlanCount = 4;
    Image reference(allocator);
    double fresh[PlanCount] = {};
    FrameDesc frame;
    frame.renderSize = TwoThirdsSize;
    if (kept) {
        UseKeptFrames(frame.settings);
    }

    // 같은 번호의 프레임을 이력 없이 그린 것이다.
    for (uint32 plan = 1; plan < PlanCount; ++plan) {
        frame.index = plan * Frames;
        frame.reset = true;
        frame.lens = plans[plan];
        if (!harness.Run(frame) || !BuildReference(frame.pattern, reference, frame.lens)) {
            SuperResolutionCheck(false, "the first distorted frames run");
            return;
        }

        fresh[plan] = Psnr(harness.output, reference);
    }

    for (uint32 index = 0; index < PlanCount * Frames; ++index) {
        const uint32 plan = index / Frames;
        frame.index = index;
        frame.reset = index == 0;
        frame.lens = plans[plan];
        if (!harness.Run(frame)) {
            return;
        }

        if (plan == 0 || index % Frames != 0 ||
            !BuildReference(frame.pattern, reference, frame.lens)) {
            continue;
        }

        const double changed = Psnr(harness.output, reference);
        printf("    super resolution lens change %u: %.2f dB, without history %.2f dB\n", plan,
               changed, fresh[plan]);
        // 왜곡한 이력은 다시 표본해 흐리므로, 왜곡을 끈 프레임에서는 나빠지지 않는지만 본다.
        const double gain = plans[plan].enabled ? MinLensKeptGain : 0.0;
        SuperResolutionCheck(changed >= fresh[plan] + gain,
                             "a changed lens distortion keeps the history");
    }
}

// 끝을 맞추지 않으면 화면 밖이 보인다. 정확히 검정이고 불투명하다.
void CheckLensBorder(Harness& harness) noexcept {
    constexpr uint32 Frames = 8;
    // 화면 경계에서 이만큼(UV) 떨어진 화소만 본다.
    constexpr double Margin = 0.01;
    FrameDesc frame;
    frame.renderSize = TwoThirdsSize;
    frame.lens = LensPlan(1.0f, 0.5f);
    bool ok = true;
    for (uint32 index = 0; ok && index < Frames; ++index) {
        frame.index = index;
        frame.reset = index == 0;
        ok = harness.Run(frame);
    }

    uint32 outside = 0;
    uint32 wrong = 0;
    for (int32 y = 0; ok && y < OutputSize.y; ++y) {
        for (int32 x = 0; x < OutputSize.x; ++x) {
            const render::PaniniPoint uv = render::UndistortScreenUv(
                frame.lens,
                render::PaniniPoint{(x + 0.5) / OutputSize.x, (y + 0.5) / OutputSize.y});
            if (uv.x > -Margin && uv.y > -Margin && uv.x < 1.0 + Margin && uv.y < 1.0 + Margin) {
                continue;
            }

            ++outside;
            const float* color = harness.output.Texel(x, y);
            const bool black = color[0] == 0.0f && color[1] == 0.0f && color[2] == 0.0f;
            wrong += black && color[3] == 1.0f ? 0u : 1u;
        }
    }

    if (wrong != 0) {
        printf("    %u of %u pixels off the straight view are not black\n", wrong, outside);
    }

    SuperResolutionCheck(outside > 0 && wrong == 0, "pixels off the straight view are black");
}

} // namespace

uint32 RunTemporalSuperResolutionChecks(const char* name, graphics::Device& device,
                                        Allocator& allocator) noexcept {
    superResolutionFailures = 0;
    superResolutionBackend = name;
    render::ShaderSet* set = shaders::ActiveSet();
    if (set == nullptr) {
        SuperResolutionCheck(false, "the active engine shader set is ready");
        return superResolutionFailures;
    }

    const uint64 validationBefore = device.ValidationErrorCount();
    {
        Harness harness(device, allocator, *set);
        if (!harness.Supported()) {
            // OpenGL ES의 묶음 한도로는 돌지 않는다(54.0절 TSD4). 다른 장치는 받아야 한다.
            SuperResolutionCheck(device.Info().backend == graphics::Backend::OpenGL,
                                 "the device supports super resolution");
            printf("  [SKIP] %s: super resolution is not supported\n", name);
            return superResolutionFailures;
        }

        if (!harness.Open()) {
            SuperResolutionCheck(false, "the post chain opens for the built-in comparison");
            return superResolutionFailures;
        }

        CheckStillFrames(harness, allocator);
        CheckSeparateTranslucency(harness, allocator);
        CheckCameraPan(harness, allocator);
        CheckZoom(harness, allocator);
        CheckMovingObject(harness, allocator, false, false);
        CheckMovingObject(harness, allocator, true, false);
        CheckMovingObject(harness, allocator, false, true);
        CheckMovingObject(harness, allocator, true, true);
        CheckResurrection(harness, allocator);
        CheckFlickering(harness, allocator);
        CheckThinGeometry(harness, allocator);
        CheckRatioChange(harness, allocator);
        CheckCut(harness, allocator);
        CheckFailedGraph(harness, allocator, false, false);
        CheckFailedGraph(harness, allocator, false, true);
        if (harness.FsrSupported()) {
            CheckFailedGraph(harness, allocator, true, false);
        } else {
            printf("  [SKIP] %s: FSR is not supported\n", name);
        }

        CheckAlpha(harness);
        CheckVisualization(harness, allocator);
        CheckLensStill(harness, allocator);
        CheckLensPan(harness, allocator);
        CheckLensChange(harness, allocator, false);
        CheckLensChange(harness, allocator, true);
        CheckLensBorder(harness);
    }

    SuperResolutionCheck(device.ValidationErrorCount() == validationBefore, "no validation errors");
    return superResolutionFailures;
}

} // namespace sandbox

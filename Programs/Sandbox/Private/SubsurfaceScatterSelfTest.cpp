#include "SubsurfaceScatterSelfTest.h"

#include "SandboxShaders.h"
#include <Core/Containers/Array.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/FrameArena.h>
#include <MaterialSchema/SubsurfaceProfileSettings.h>
#include <Platform/PlatformMath.h>
#include <RenderBase/PipelineCache.h>
#include <RenderBase/RenderHandle.h>
#include <RenderBase/RenderLane.h>
#include <RenderBase/ShaderParameters.h>
#include <RenderBase/SharedConstantBindings.h>
#include <RenderData/MaterialEnums.h>
#include <RenderGraph/GraphResourcePool.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/GBufferEncoding.h>
#include <Renderer/RenderView.h>
#include <Renderer/SubsurfaceProfileAtlas.h>
#include <Renderer/SubsurfaceSeparable.h>
#include <Renderer/SubsurfaceSeparableGpu.h>
#include <Renderer/SubsurfaceTilesGpu.h>
#include <RendererShaders/RendererShaderParameters.h>
#include <RendererShaders/RendererShaderParameters.shaderparams.h>
#include <stdio.h>

#include "../../../Engine/Shaders/Shared/SubsurfaceProfileLayout.h"
#include "../../../Engine/Shaders/Shared/SubsurfaceTileLayout.h"

namespace sandbox {

namespace {

using namespace rocks;

uint32 scatterFailures = 0;
const char* scatterBackend = "";

void ScatterCheck(bool condition, const char* what) noexcept {
    if (!condition) {
        ++scatterFailures;
        printf("  [FAIL] %s subsurface scatter: %s\n", scatterBackend, what);
    }
}

// 합성 장면 크기·경계다(32.8.4절 리뷰 반영).
constexpr IntVec2 SceneSize(96, 64);
constexpr int32 EdgeX = 48;
constexpr int32 EdgeY = 32;
// 아래 띠(DefaultLit — 산란 아님)의 시작 행이다.
constexpr int32 NonProfileRow = 56;
// 밝은·어두운 쪽 색(선형)과 세로 경계 아래의 배율이다.
constexpr double BrightColor[3] = {1.0, 0.6, 0.3};
constexpr double DarkColor[3] = {0.1, 0.06, 0.03};
constexpr double LowerScale = 0.25;
// 깊이 100 cm = 1 ÷ device Z(변환 (0, 0, 1, 0))다.
constexpr float SceneDeviceZ = 0.01f;
// View 상수의 프레임 mod 8이다(FullRes 깊이 잡음).
constexpr uint32 SceneFrameIndexMod8 = 3;
// 커널 마지막 표본이 닿는 FullRes 거리(픽셀 — 정수가 아니게)다.
constexpr double TargetKernelPixels = 10.3;
// SSSScaleZ = SSSScaleX × 커널 크기 3 × 2(UE GetSubsurfaceCommonParameters)다.
constexpr double ScaleZOverX = 6.0;
// 대조 허용(4/255 + 3%)과 알파 깊이 상대 허용이다.
constexpr double ColorAbsoluteTolerance = 4.0 / 255.0;
constexpr double ColorRelativeTolerance = 0.03;
constexpr double DepthRelativeTolerance = 2.0e-3;
// footprint 깊이 폭 모호 한계(cm)다(장면 I 시험과 같다).
constexpr double FootprintDepthSpreadLimit = 20.0;
// 대조 허용을 넘게 바뀐 세로 결과 픽셀의 최소 수다(FullRes — 경계 둘 × 행·열 × 번짐 폭).
constexpr uint32 MinimumChangedPixels = 200;
// 번짐 폭 판정의 변화 문턱(반정밀 반 ulp 위 — 균일 영역은 출력이 입력과 같은 half다)과
// 허용(픽셀)이다.
constexpr double SpreadDetectThreshold = 1.0e-3;
constexpr double SpreadTolerancePixels = 1.0;
// 기대 번짐 폭의 하한(픽셀 — 척도 단언이 한두 픽셀짜리로 공허하지 않게)이다.
constexpr double MinimumExpectedSpread = 3.0;
// 번짐 폭을 재는 행(위 절반 — 세로 경계·타일 경계에서 떨어진 곳)이다.
constexpr int32 SpreadRow = 12;
constexpr double LuminanceWeights[3] = {0.2126390059, 0.7151686788, 0.0721923154};

struct ScatterRig {
    ScatterRig(graphics::Device& device, Allocator& allocator) noexcept
        : device(device), allocator(allocator), handles(allocator), pool(allocator, device),
          arena(allocator), cache(allocator, device), removals(allocator) {
    }

    graphics::Device& device;
    Allocator& allocator;
    render::RenderHandleTable handles;
    render::GraphResourcePool pool;
    rocks::FrameArena arena;
    render::PipelineCache cache;
    render::SubsurfaceTileShaders tiles;
    render::SubsurfaceSeparableShaders separable;
    Array<render::RenderHandle> removals;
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

    render::RenderHandle Create(const graphics::TextureDesc& desc,
                                Span<const uint8> bytes) noexcept {
        auto handle = handles.Reserve(render::RenderResourceKind::Texture);
        auto created = device.CreateTexture(desc, bytes);
        if (!handle || !created || !handles.BindTexture(handle.Value(), created.Value())) {
            if (created) {
                device.Retire(created.Value());
            }

            return render::RenderHandle{};
        }

        return handle.Value();
    }
};

// 합성 입력(CPU 값 — 올린 형식으로 반올림한 값)이다.
struct ScatterScene {
    explicit ScatterScene(Allocator& allocator) noexcept
        : color(allocator), deviceZ(allocator), gbufferB(allocator), gbufferD(allocator),
          atlas(allocator), atlasTexels(allocator), texels(allocator) {
    }

    Array<uint16> color;
    Array<float> deviceZ;
    Array<uint8> gbufferB;
    Array<uint8> gbufferD;
    Array<uint16> atlas;
    Array<Vec4d> atlasTexels;
    Array<render::SubsurfaceSceneTexel> texels;
};

graphics::TextureDesc SampledDesc(IntVec2 size, graphics::PixelFormat format) noexcept {
    graphics::TextureDesc desc;
    desc.width = static_cast<uint32>(size.x);
    desc.height = static_cast<uint32>(size.y);
    desc.format = format;
    desc.usage = graphics::TextureUsage::Sampled;
    return desc;
}

bool BuildScene(ScatterScene& scene) noexcept {
    const usize pixels = static_cast<usize>(SceneSize.x) * SceneSize.y;
    const usize atlasValues = render::SubsurfaceAtlasRowValues * render::SubsurfaceAtlasMinRowCount;
    if (!scene.color.TryResize(pixels * 4) || !scene.deviceZ.TryResize(pixels) ||
        !scene.gbufferB.TryResize(pixels * 4) || !scene.gbufferD.TryResize(pixels * 4) ||
        !scene.atlas.TryResize(atlasValues) || !scene.texels.TryResize(pixels) ||
        !scene.atlasTexels.TryResize(atlasValues / 4)) {
        return false;
    }

    // GBuffer B의 shading model byte(a)다.
    render::GBufferSurface profileSurface;
    profileSurface.shadingModel = static_cast<uint32>(rocks::ShadingModel::SubsurfaceProfile);
    render::GBufferSurface litSurface;
    litSurface.shadingModel = static_cast<uint32>(rocks::ShadingModel::DefaultLit);
    const render::GBufferTexels profileTexels = render::EncodeGBuffer(profileSurface, false);
    const render::GBufferTexels litTexels = render::EncodeGBuffer(litSurface, false);
    const rocks::Vec4 transform(0.0f, 0.0f, 1.0f, 0.0f);
    const double depth = render::ConvertFromDeviceZ(SceneDeviceZ, transform);
    for (int32 y = 0; y < SceneSize.y; ++y) {
        for (int32 x = 0; x < SceneSize.x; ++x) {
            const usize index = static_cast<usize>(y) * SceneSize.x + x;
            const bool profile = y < NonProfileRow;
            const double* base = x < EdgeX ? BrightColor : DarkColor;
            const double scale = y < EdgeY ? 1.0 : LowerScale;
            double rgb[3] = {};
            double luminance = 0.0;
            for (int channel = 0; channel < 3; ++channel) {
                const uint16 half = rocks::platform::PlatformMath::FloatToHalf(
                    static_cast<float>(base[channel] * scale));
                scene.color[index * 4 + channel] = half;
                rgb[channel] = rocks::platform::PlatformMath::HalfToFloat(half);
                luminance += rgb[channel] * LuminanceWeights[channel];
            }

            // 알파 = 휘도(확산 몫 1 — 반정밀 휘도가 rgb 휘도보다 작거나 같게 내림 없이 그대로).
            const uint16 alpha =
                rocks::platform::PlatformMath::FloatToHalf(static_cast<float>(luminance));
            scene.color[index * 4 + 3] = alpha;
            scene.deviceZ[index] = SceneDeviceZ;
            const render::GBufferTexels& texels = profile ? profileTexels : litTexels;
            for (int channel = 0; channel < 4; ++channel) {
                scene.gbufferB[index * 4 + channel] = texels.b[channel];
            }

            scene.gbufferD[index * 4 + 0] = 0;
            scene.gbufferD[index * 4 + 1] = 0;
            scene.gbufferD[index * 4 + 2] = 0;
            scene.gbufferD[index * 4 + 3] = profile ? 255 : 0;
            render::SubsurfaceSceneTexel& texel = scene.texels[index];
            texel.profile = profile;
            texel.color =
                Vec4d(rgb[0], rgb[1], rgb[2], rocks::platform::PlatformMath::HalfToFloat(alpha));
            texel.depth = depth;
            texel.profileEncoded = 0.0;
            texel.opacity = profile ? 1.0 : 0.0;
        }
    }

    // atlas: 기본 profile 행을 모든 행에 둔다(RGBA16Float — 반정밀 인코딩).
    const rocks::material::SubsurfaceProfileSettings settings;
    for (uint32 row = 0; row < render::SubsurfaceAtlasMinRowCount; ++row) {
        auto built = render::BuildSubsurfaceProfileRow(
            settings, render::SubsurfaceSamplingChannel::MaxMeanFreePath,
            render::SubsurfaceAtlasEncoding::Float16,
            Span<uint16>(scene.atlas.Data() + row * render::SubsurfaceAtlasRowValues,
                         render::SubsurfaceAtlasRowValues));
        if (!built) {
            return false;
        }
    }

    for (usize texel = 0; texel < scene.atlasTexels.Size(); ++texel) {
        double values[4] = {};
        for (usize channel = 0; channel < 4; ++channel) {
            values[channel] =
                rocks::platform::PlatformMath::HalfToFloat(scene.atlas[texel * 4 + channel]);
        }

        scene.atlasTexels[texel] = Vec4d(values[0], values[1], values[2], values[3]);
    }

    return true;
}

bool ReadHalfImage(ScatterRig& rig, render::RenderHandle handle, IntVec2 size,
                   Array<Vec4d>& out) noexcept {
    auto texture = rig.handles.Texture(handle);
    const usize count = static_cast<usize>(size.x) * static_cast<usize>(size.y);
    Array<uint16> halves(rig.allocator);
    if (!texture || !halves.TryResize(count * 4) || !out.TryResize(count) ||
        !rig.device
             .ReadTexture(texture.Value(), 0, 0,
                          Span<uint8>(reinterpret_cast<uint8*>(halves.Data()),
                                      halves.Size() * sizeof(uint16)))
             .IsOk()) {
        return false;
    }

    for (usize index = 0; index < count; ++index) {
        out[index] = Vec4d(rocks::platform::PlatformMath::HalfToFloat(halves[index * 4]),
                           rocks::platform::PlatformMath::HalfToFloat(halves[index * 4 + 1]),
                           rocks::platform::PlatformMath::HalfToFloat(halves[index * 4 + 2]),
                           rocks::platform::PlatformMath::HalfToFloat(halves[index * 4 + 3]));
    }

    return true;
}

bool ColorNear(const Vec4d& actual, const Vec4d& expected) noexcept {
    const double gpu[3] = {actual.x, actual.y, actual.z};
    const double cpu[3] = {expected.x, expected.y, expected.z};
    for (int channel = 0; channel < 3; ++channel) {
        if (math::Abs(gpu[channel] - cpu[channel]) >
            ColorAbsoluteTolerance + ColorRelativeTolerance * math::Abs(cpu[channel])) {
            return false;
        }
    }

    return true;
}

bool IsZero(const Vec4d& value) noexcept {
    return value.x == 0.0 && value.y == 0.0 && value.z == 0.0 && value.w == 0.0;
}

double MaxChannelChange(const Vec4d& a, const Vec4d& b) noexcept {
    return math::Max(math::Abs(a.x - b.x), math::Max(math::Abs(a.y - b.y), math::Abs(a.z - b.z)));
}

// GPU 결과 셋이다.
struct ScatterResult {
    explicit ScatterResult(Allocator& allocator) noexcept
        : setup(allocator), one(allocator), two(allocator) {
    }

    Array<Vec4d> setup;
    Array<Vec4d> one;
    Array<Vec4d> two;
};

// 한 해상도의 그래프를 돌리고 결과 셋을 읽는다.
bool RunScatterGraph(ScatterRig& rig, const ScatterScene& scene,
                     const render::SharedConstantBindings& bindings, bool halfRes, double sssScaleX,
                     IntVec2 scatterExtent, ScatterResult& result) noexcept {
    const usize pixels = static_cast<usize>(SceneSize.x) * SceneSize.y;
    render::RenderHandle inputs[5] = {
        rig.Create(SampledDesc(SceneSize, graphics::PixelFormat::RGBA16Float),
                   Span<const uint8>(reinterpret_cast<const uint8*>(scene.color.Data()),
                                     pixels * 4 * sizeof(uint16))),
        rig.Create(SampledDesc(SceneSize, graphics::PixelFormat::R32Float),
                   Span<const uint8>(reinterpret_cast<const uint8*>(scene.deviceZ.Data()),
                                     pixels * sizeof(float))),
        rig.Create(SampledDesc(SceneSize, graphics::PixelFormat::RGBA8Unorm),
                   Span<const uint8>(scene.gbufferB.Data(), pixels * 4)),
        rig.Create(SampledDesc(SceneSize, graphics::PixelFormat::RGBA8Unorm),
                   Span<const uint8>(scene.gbufferD.Data(), pixels * 4)),
        rig.Create(SampledDesc(IntVec2(static_cast<int32>(render::SubsurfaceAtlasRowValues / 4),
                                       static_cast<int32>(render::SubsurfaceAtlasMinRowCount)),
                               graphics::PixelFormat::RGBA16Float),
                   Span<const uint8>(reinterpret_cast<const uint8*>(scene.atlas.Data()),
                                     scene.atlas.Size() * sizeof(uint16)))};
    bool ok = true;
    for (const render::RenderHandle handle : inputs) {
        ok = ok && !handle.IsNull();
    }

    ScatterCheck(ok, "the synthetic inputs are created");
    render::RenderHandle exported[3] = {};
    uint32 tileFailures = 0;
    uint32 separableFailures = 0;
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
        const char* names[5] = {"ScatterTestColor", "ScatterTestDepth", "ScatterTestGBufferB",
                                "ScatterTestGBufferD", "ScatterTestAtlas"};
        render::GraphTexture imported[5] = {};
        for (uint32 index = 0; ok && index < 5; ++index) {
            auto texture = graph.ImportTexture(inputs[index], names[index]);
            ok = texture.IsOk();
            imported[index] = texture ? texture.Value() : render::GraphTexture{};
        }

        render::SubsurfaceTileInputs tiles;
        tiles.depth = imported[1];
        tiles.gbufferB = imported[2];
        tiles.gbufferD = imported[3];
        tiles.subsurfaceProfileAtlas = imported[4];
        tiles.sceneExtent = SceneSize;
        tiles.viewRectMin = IntVec2(0, 0);
        tiles.renderSize = SceneSize;
        tiles.halfRes = halfRes;
        tiles.subpixelThreshold = 1.0f;
        tiles.sssScaleX = sssScaleX;
        tiles.bindings = &bindings;
        tiles.bindFailures = &tileFailures;
        auto classified =
            ok ? render::AddSubsurfaceTilePasses(graph, rig.cache, *shaders::ActiveSet(), rig.tiles,
                                                 tiles)
               : Result<render::SubsurfaceTileOutputs>::Failure(rocks::ErrorCode::InvalidArgument);
        ok = classified.IsOk();
        render::SubsurfaceSeparableInputs separable;
        if (ok) {
            separable.sceneColor = imported[0];
            separable.depth = imported[1];
            separable.gbufferB = imported[2];
            separable.gbufferD = imported[3];
            separable.subsurfaceProfileAtlas = imported[4];
            separable.tiles = classified.Value();
            separable.sceneExtent = SceneSize;
            separable.viewRectMin = IntVec2(0, 0);
            separable.renderSize = SceneSize;
            separable.halfRes = halfRes;
            separable.sampleSet = render::DefaultSubsurfaceSampleSet;
            separable.bilinearFilter = true;
            separable.sssScaleX = sssScaleX;
            separable.sssScaleZ = sssScaleX * ScaleZOverX;
            separable.bindings = &bindings;
            separable.bindFailures = &separableFailures;
        }

        auto scattered = ok ? render::AddSubsurfaceSeparablePasses(
                                  graph, rig.cache, *shaders::ActiveSet(), rig.separable, separable)
                            : Result<render::SubsurfaceSeparableOutputs>::Failure(
                                  rocks::ErrorCode::InvalidArgument);
        ok = scattered.IsOk();
        ScatterCheck(ok, "the tile, setup and separable passes are added");
        const render::GraphTexture outputs[3] = {
            ok ? scattered.Value().setup : render::GraphTexture{},
            ok ? scattered.Value().subpassOne : render::GraphTexture{},
            ok ? scattered.Value().subpassTwo : render::GraphTexture{}};
        for (uint32 index = 0; ok && index < 3; ++index) {
            auto handle = graph.ExportTexture(outputs[index]);
            ok = handle.IsOk();
            exported[index] = handle ? handle.Value() : render::RenderHandle{};
        }

        auto executed =
            ok ? graph.Execute() : Result<void>::Failure(rocks::ErrorCode::InvalidArgument);
        ScatterCheck(executed.IsOk(), "the subsurface scatter graph executes");
        if (!executed && ok) {
            printf("    graph error: %.*s\n", static_cast<int>(graph.LastError().ByteCount()),
                   graph.LastError().Data());
        }

        ok = executed.IsOk();
    }

    ScatterCheck(rig.device.WaitIdle().IsOk(), "the device finishes the subsurface scatter frame");
    ScatterCheck(tileFailures == 0 && separableFailures == 0,
                 "the subsurface scatter passes bind their resources");
    ok = ok && ReadHalfImage(rig, exported[0], scatterExtent, result.setup) &&
         ReadHalfImage(rig, exported[1], scatterExtent, result.one) &&
         ReadHalfImage(rig, exported[2], scatterExtent, result.two);
    ScatterCheck(ok, "the subsurface scatter textures read back");
    for (const render::RenderHandle handle : exported) {
        rig.Retire(handle);
    }

    for (const render::RenderHandle handle : inputs) {
        rig.Retire(handle);
    }

    return ok;
}

// 한 해상도를 대조한다.
void CheckScatter(ScatterRig& rig, const ScatterScene& scene,
                  const render::SharedConstantBindings& bindings, bool halfRes) noexcept {
    const char* label = halfRes ? "HalfRes" : "FullRes";
    render::SubsurfaceSeparableSettings settings;
    settings.viewport =
        render::ComputeSubsurfaceViewport(IntVec2(0, 0), SceneSize, SceneSize, halfRes);
    settings.viewRectMin = IntVec2(0, 0);
    settings.renderSize = SceneSize;
    settings.halfRes = halfRes;
    settings.frameIndexMod8 = SceneFrameIndexMod8;
    settings.kernel = render::SubsurfaceKernelForSampleSet(render::DefaultSubsurfaceSampleSet);
    settings.bilinear = true;
    // 커널 마지막 표본이 FullRes TargetKernelPixels에 닿는 SSSScaleX다: 거리(UV) = a × 3 ×
    // SSSScaleX ÷ 깊이 × 1024 × (viewport ÷ extent), 픽셀 = UV × 장면 폭.
    const rocks::render::SubsurfaceAtlasView atlasForScale{
        scene.atlasTexels.View(), static_cast<uint32>(render::SubsurfaceAtlasRowValues / 4),
        render::SubsurfaceAtlasMinRowCount};
    const double lastA = atlasForScale.texels[settings.kernel.column + settings.kernel.count - 1].w;
    const double depth = scene.texels[0].depth;
    const double kernelDistance = lastA * render::SubsurfaceKernelSize;
    const double sssScaleX = TargetKernelPixels / static_cast<double>(SceneSize.x) * depth /
                             (kernelDistance * render::SubsurfaceRadiusScale);
    settings.sssScaleX = sssScaleX;
    settings.sssScaleZ = sssScaleX * ScaleZOverX;
    const IntVec2 extent = settings.viewport.extent;
    ScatterResult result(rig.allocator);
    if (!RunScatterGraph(rig, scene, bindings, halfRes, sssScaleX, extent, result)) {
        return;
    }

    render::SubsurfaceSceneView sceneView;
    sceneView.texels = scene.texels.View();
    sceneView.extent = SceneSize;
    uint32 setupMismatches = 0;
    uint32 setupCompared = 0;
    uint32 outsideNonZero = 0;
    uint32 stageMismatches[2] = {};
    uint32 stageCompared[2] = {};
    uint32 stageAmbiguous[2] = {};
    uint32 changed = 0;
    for (int32 y = 0; y < extent.y; ++y) {
        for (int32 x = 0; x < extent.x; ++x) {
            const usize index = static_cast<usize>(y) * extent.x + x;
            const Vec4d setup = render::SubsurfaceSetupPixel(sceneView, settings, IntVec2(x, y));
            if (!(setup.w > 0.0)) {
                // 산란 픽셀이 아니다: 그 타일에 산란 픽셀이 없으면 셋 다 0, 있으면 결과도 0이다.
                outsideNonZero += IsZero(result.setup[index]) && IsZero(result.one[index]) &&
                                          IsZero(result.two[index])
                                      ? 0u
                                      : 1u;
                continue;
            }

            ++setupCompared;
            const Vec4d& gpuSetup = result.setup[index];
            if (!ColorNear(gpuSetup, setup) ||
                math::Abs(gpuSetup.w - setup.w) > DepthRelativeTolerance * setup.w) {
                ++setupMismatches;
            }

            for (int stage = 0; stage < 2; ++stage) {
                const bool vertical = stage == 1;
                render::SubsurfaceImage input;
                input.texels = vertical ? result.one.View() : result.setup.View();
                input.extent = extent;
                render::SubsurfaceAtlasView atlas = atlasForScale;
                render::SubsurfaceSeparableTrace trace;
                const Vec4d expected = render::SubsurfaceSeparablePixel(
                    input, sceneView, atlas, settings, vertical, IntVec2(x, y), &trace);
                if (trace.sceneTexelBoundary || trace.footprintMaskMixed ||
                    trace.footprintDepthSpread > FootprintDepthSpreadLimit) {
                    ++stageAmbiguous[stage];
                    continue;
                }

                ++stageCompared[stage];
                const Vec4d& gpu = vertical ? result.two[index] : result.one[index];
                const bool alphaNear =
                    vertical ? gpu.w == expected.w
                             : math::Abs(gpu.w - expected.w) <= DepthRelativeTolerance * expected.w;
                if (!ColorNear(gpu, expected) || !alphaNear) {
                    if (stageMismatches[stage] < 4) {
                        printf(
                            "    %s subsurface scatter %s %s (%d, %d): GPU (%.4f %.4f %.4f %.3f) "
                            "CPU (%.4f %.4f %.4f %.3f)\n",
                            scatterBackend, label, vertical ? "vertical" : "horizontal", x, y,
                            gpu.x, gpu.y, gpu.z, gpu.w, expected.x, expected.y, expected.z,
                            expected.w);
                    }

                    ++stageMismatches[stage];
                }

                if (vertical && !ColorNear(gpu, result.setup[index])) {
                    ++changed;
                }
            }
        }
    }

    printf("    %s subsurface scatter %s: setup %u px (%u mismatches), horizontal %u compared "
           "(%u ambiguous, %u mismatches), vertical %u compared (%u ambiguous, %u mismatches), "
           "outside non-zero %u, changed beyond tolerance %u\n",
           scatterBackend, label, setupCompared, setupMismatches, stageCompared[0],
           stageAmbiguous[0], stageMismatches[0], stageCompared[1], stageAmbiguous[1],
           stageMismatches[1], outsideNonZero, changed);
    ScatterCheck(setupCompared > 0 && setupMismatches == 0, "setup matches the CPU reference");
    ScatterCheck(stageMismatches[0] == 0 && stageMismatches[1] == 0,
                 "the separable passes match the CPU reference");
    ScatterCheck(outsideNonZero == 0, "pixels without scattering stay zero");
    if (halfRes) {
        ScatterCheck(changed > 0, "the HalfRes kernel changes pixels beyond the tolerance");
        return;
    }

    ScatterCheck(changed >= MinimumChangedPixels,
                 "the FullRes kernel changes pixels beyond the tolerance");
    // 번짐 폭(척도): 가로 결과가 Setup과 SpreadDetectThreshold보다 다른 픽셀이 밝은 쪽에서
    // 경계로부터 몇 픽셀까지인가. 기대 폭은 셰이더의 픽셀 반복이 아니라 커널 표에서 직접 낸다: 표본
    // i의 거리 d(픽셀 — a × 3 × SSSScaleX ÷ 깊이 × 1024 × 장면 폭)와 크기 A(채널마다 가중 × 경계 색
    // 차 ÷ 가중 합)에서, 경계 쪽 bilinear 몫 min(1, d − k) × A가 문턱을 넘는 가장 먼 k + 1 = ⌈d −
    // 문턱 ÷ A⌉다. 기본 profile은 마지막 표본들의 가중이 0이라(측정) 닿는 거리가 커널 끝보다 짧다.
    int32 leftmost = EdgeX;
    for (int32 x = EdgeX - 1; x >= 0; --x) {
        const usize index = static_cast<usize>(SpreadRow) * extent.x + x;
        if (MaxChannelChange(result.one[index], result.setup[index]) > SpreadDetectThreshold) {
            leftmost = x;
        }
    }

    double totals[3] = {};
    for (uint32 sample = 0; sample < settings.kernel.count; ++sample) {
        const Vec4d weight = atlasForScale.texels[settings.kernel.column + sample];
        const double scale = sample == 0 ? 1.0 : 2.0;
        totals[0] += weight.x * scale;
        totals[1] += weight.y * scale;
        totals[2] += weight.z * scale;
    }

    const usize brightIndex = static_cast<usize>(SpreadRow) * SceneSize.x;
    const usize darkIndex = brightIndex + static_cast<usize>(SceneSize.x - 1);
    const Vec4d bright = scene.texels[brightIndex].color;
    const Vec4d dark = scene.texels[darkIndex].color;
    const double contrast[3] = {math::Abs(bright.x - dark.x), math::Abs(bright.y - dark.y),
                                math::Abs(bright.z - dark.z)};
    const double pixelsPerA = render::SubsurfaceKernelSize * sssScaleX / depth *
                              render::SubsurfaceRadiusScale * static_cast<double>(SceneSize.x);
    double expected = 0.0;
    for (uint32 sample = 1; sample < settings.kernel.count; ++sample) {
        const Vec4d weight = atlasForScale.texels[settings.kernel.column + sample];
        const double weights[3] = {weight.x, weight.y, weight.z};
        const double distance = weight.w * pixelsPerA;
        for (int channel = 0; channel < 3; ++channel) {
            const double amplitude = totals[channel] > 0.0
                                         ? weights[channel] * contrast[channel] / totals[channel]
                                         : 0.0;
            if (amplitude > SpreadDetectThreshold) {
                expected =
                    math::Max(expected, math::Ceil(distance - SpreadDetectThreshold / amplitude));
            }
        }
    }

    const double spread = static_cast<double>(EdgeX - leftmost);
    printf(
        "    %s subsurface scatter FullRes: horizontal spread %.0f px (expected %.0f, kernel end "
        "%.2f px)\n",
        scatterBackend, spread, expected, TargetKernelPixels);
    ScatterCheck(expected >= MinimumExpectedSpread &&
                     math::Abs(spread - expected) <= SpreadTolerancePixels,
                 "the FullRes horizontal spread matches the kernel reach");
}

} // namespace

uint32 RunSubsurfaceScatterChecks(const char* name, graphics::Device& device,
                                  Allocator& allocator) noexcept {
    scatterFailures = 0;
    scatterBackend = name;
    render::ShaderSet* set = shaders::ActiveSet();
    if (set == nullptr) {
        ScatterCheck(false, "the active engine shader set is ready");
        return scatterFailures;
    }

    const uint64 validationBefore = device.ValidationErrorCount();
    {
        ScatterRig rig(device, allocator);
        const render::SharedConstantSlotTable& slots = shaders::Host().SharedConstantSlots();
        auto tilesOpened = render::OpenSubsurfaceTiles(allocator, *set, slots, rig.tiles);
        auto separableOpened =
            tilesOpened ? render::OpenSubsurfaceSeparable(allocator, *set, slots, rig.separable)
                        : Result<void>::Failure(tilesOpened.Error());
        if (!tilesOpened && tilesOpened.Error() == rocks::ErrorCode::NotFound) {
            printf(
                "  [NOT RUN] %s subsurface scatter: the engine shader set has no Deferred types\n",
                name);
            return scatterFailures;
        }

        ScatterCheck(separableOpened.IsOk(), "the subsurface scatter shaders open");
        ScatterScene scene(allocator);
        ScatterCheck(BuildScene(scene), "the synthetic subsurface scene builds");
        render::ViewConstants viewConstants{};
        viewConstants.invDeviceZToWorldZTransform = {0.0f, 0.0f, 1.0f, 0.0f};
        viewConstants.frameIndexMod8 = SceneFrameIndexMod8;
        viewConstants.preExposure = 1.0f;
        render::ConstantBlock viewBlock(
            allocator, rocks::shader::ShaderParameterLayoutOf<render::ViewConstants>(),
            render::ConstantBlockLifetime::PerFrame);
        render::SharedConstantBindings bindings(slots);
        const bool bound =
            viewBlock.Initialize().IsOk() && viewBlock.SetStruct(viewConstants).IsOk() &&
            viewBlock.Commit(device).IsOk() && bindings.Bind("View", &viewBlock).IsOk();
        ScatterCheck(bound, "the subsurface scatter view constants are bound");
        if (separableOpened && bound && !scene.texels.IsEmpty()) {
            CheckScatter(rig, scene, bindings, false);
            CheckScatter(rig, scene, bindings, true);
        }

        ScatterCheck(device.WaitIdle().IsOk(),
                     "the device idles after the subsurface scatter test");
        for (const render::RenderHandle handle : rig.removals) {
            ScatterCheck(rig.handles.Remove(handle).IsOk(),
                         "retired subsurface scatter handles are removed");
        }
    }

    ScatterCheck(device.ValidationErrorCount() == validationBefore,
                 "the subsurface scatter test leaves no validation errors");
    printf("  [%s] %s subsurface scatter\n", scatterFailures == 0 ? "PASS" : "FAIL", name);
    return scatterFailures;
}

} // namespace sandbox

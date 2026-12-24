#include "SubsurfaceScatterSelfTest.h"

#include "GBufferDTestDesc.h"
#include "SandboxShaders.h"
#include <Core/Containers/Array.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/FrameArena.h>
#include <Core/Memory/SystemAllocator.h>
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
#include <Renderer/SubsurfaceBurley.h>
#include <Renderer/SubsurfaceBurleyGpu.h>
#include <Renderer/SubsurfaceProfileAtlas.h>
#include <Renderer/SubsurfaceRecombineGpu.h>
#include <Renderer/SubsurfaceSeparable.h>
#include <Renderer/SubsurfaceSeparableGpu.h>
#include <Renderer/SubsurfaceTilesGpu.h>
#include <RendererShaders/RendererShaderParameters.h>
#include <RendererShaders/RendererShaderParameters.shaderparams.h>
#include <stdio.h>

#include "../../../Engine/Shaders/Shared/SubsurfaceBurleyLayout.h"
#include "../../../Engine/Shaders/Shared/SubsurfaceProfileLayout.h"
#include "../../../Engine/Shaders/Shared/SubsurfaceSeparableLayout.h"
#include "../../../Engine/Shaders/Shared/SubsurfaceTileLayout.h"
#include "../../../Engine/Shaders/Shared/VelocityLayout.h"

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

// 합성 장면 크기·경계다(32.8.4절 리뷰 반영). HalfRes 재합성 장면은 홀수 extent다(32.8.5절 — CPU와
// GPU의 UV 사상이 홀수에서만 갈린다).
constexpr IntVec2 SceneSize(96, 64);
constexpr IntVec2 OddSceneSize(95, 63);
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
// HalfRes 재합성 장면의 깊이 경사 띠(행 범위, 깊이 최소·최대 cm — PixelSizeRadius가 4–5를 지나게)와
// opacity 경사 띠(행 범위, opacity 최대 — opacity × 10 < 1 몫)다(32.8.5절 리뷰 반영).
constexpr int32 DepthRampFirstRow = 16;
constexpr int32 DepthRampEndRow = 32;
constexpr double DepthRampNear = 100.0;
constexpr double DepthRampFar = 400.0;
constexpr int32 OpacityRampFirstRow = 40;
constexpr int32 OpacityRampEndRow = NonProfileRow;
constexpr double OpacityRampMax = 0.2;
// GPU 타일 목록으로 표시한 산란 extent 픽셀 종류다(32.8.4절): passthrough 타일은 Setup을 쓰지 않고
// SubpassTwo에 setup 값과 알파 mask를 바로 쓴다. 분류 문턱은 기본 1(UE)이고, HalfRes 경사 장면의
// opacity 띠는 낮은 opacity라 중심 CDF가 1이어서 passthrough 타일이 된다(측정 120 픽셀).
// passthrough 대조 픽셀의 HalfRes 최소 수다(그 경로를 거쳐 재합성까지 가는 것을 본다).
constexpr uint8 ScatterPixelOutsideTiles = 0;
constexpr uint8 ScatterPixelNonPassthrough = 1;
constexpr uint8 ScatterPixelPassthrough = 2;
constexpr uint32 MinimumPassthroughPixels = 64;
// 저장 base color(GBuffer C byte)다.
constexpr uint8 StoredBaseColorBytes[3] = {204, 153, 102};
// LerpFactor 척도 단언: 0.05 < LerpFactor < 0.95인 픽셀과 opacity 몫 < 1인 픽셀의 최소 수, 재합성이
// Bypass와 허용보다 크게 다른 픽셀의 최소 수다.
constexpr double PartialLerpLow = 0.05;
constexpr double PartialLerpHigh = 0.95;
constexpr uint32 MinimumPartialLerpPixels = 64;
constexpr uint32 MinimumRecombineChangedPixels = 64;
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
    render::SubsurfaceRecombineShaders recombine;
    render::SubsurfaceBurleyShaders burley;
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
        : color(allocator), deviceZ(allocator), gbufferB(allocator), gbufferC(allocator),
          gbufferD(allocator), atlas(allocator), atlasZeroTint(allocator), atlasTexels(allocator),
          texels(allocator) {
    }

    IntVec2 size = SceneSize;
    Array<uint16> color;
    Array<float> deviceZ;
    Array<uint8> gbufferB;
    Array<uint8> gbufferC;
    Array<uint8> gbufferD;
    Array<uint16> atlas;
    // Tint 열(0)을 0으로 바꾼 atlas다(Tint 0 = Bypass bit 단언 — 32.8.5절).
    Array<uint16> atlasZeroTint;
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

// ramps가 참이면 깊이·opacity 경사 띠를 넣는다(HalfRes 재합성 장면 — 32.8.5절).
bool BuildScene(ScatterScene& scene, IntVec2 size, bool ramps) noexcept {
    scene.size = size;
    const usize pixels = static_cast<usize>(size.x) * size.y;
    const usize atlasValues = render::SubsurfaceAtlasRowValues * render::SubsurfaceAtlasMinRowCount;
    if (!scene.color.TryResize(pixels * 4) || !scene.deviceZ.TryResize(pixels) ||
        !scene.gbufferB.TryResize(pixels * 4) || !scene.gbufferC.TryResize(pixels * 4) ||
        !scene.gbufferD.TryResize(pixels * 4) || !scene.atlas.TryResize(atlasValues) ||
        !scene.atlasZeroTint.TryResize(atlasValues) || !scene.texels.TryResize(pixels) ||
        !scene.atlasTexels.TryResize(atlasValues / 4)) {
        return false;
    }

    // GBuffer B의 shading model byte(a)다.
    render::GBufferSurface profileSurface;
    profileSurface.shadingModel = static_cast<uint32>(rocks::ShadingModel::SubsurfaceProfile);
    render::GBufferSurface litSurface;
    litSurface.shadingModel = static_cast<uint32>(rocks::ShadingModel::DefaultLit);
    const render::GBufferTexels profileTexels = render::EncodeGBuffer(profileSurface, {});
    const render::GBufferTexels litTexels = render::EncodeGBuffer(litSurface, {});
    const rocks::Vec4 transform(0.0f, 0.0f, 1.0f, 0.0f);
    for (int32 y = 0; y < size.y; ++y) {
        for (int32 x = 0; x < size.x; ++x) {
            const usize index = static_cast<usize>(y) * size.x + x;
            const bool profile = y < NonProfileRow;
            const double ramp = static_cast<double>(x) / static_cast<double>(size.x - 1);
            float deviceZ = SceneDeviceZ;
            if (ramps && y >= DepthRampFirstRow && y < DepthRampEndRow) {
                deviceZ = static_cast<float>(
                    1.0 / (DepthRampNear + (DepthRampFar - DepthRampNear) * ramp));
            }

            uint8 opacityByte = profile ? 255 : 0;
            if (ramps && profile && y >= OpacityRampFirstRow && y < OpacityRampEndRow) {
                opacityByte = static_cast<uint8>(math::Round(OpacityRampMax * ramp * 255.0));
            }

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
            scene.deviceZ[index] = deviceZ;
            const render::GBufferTexels& texels = profile ? profileTexels : litTexels;
            for (int channel = 0; channel < 4; ++channel) {
                scene.gbufferB[index * 4 + channel] = texels.b[channel];
                scene.gbufferC[index * 4 + channel] =
                    channel < 3 ? StoredBaseColorBytes[channel] : 0;
            }

            scene.gbufferD[index * 4 + 0] = 0;
            scene.gbufferD[index * 4 + 1] = 0;
            scene.gbufferD[index * 4 + 2] = 0;
            scene.gbufferD[index * 4 + 3] = opacityByte;
            render::SubsurfaceSceneTexel& texel = scene.texels[index];
            texel.profile = profile;
            texel.color =
                Vec4d(rgb[0], rgb[1], rgb[2], rocks::platform::PlatformMath::HalfToFloat(alpha));
            texel.depth = render::ConvertFromDeviceZ(deviceZ, transform);
            texel.profileEncoded = 0.0;
            texel.opacity = static_cast<double>(opacityByte) / 255.0;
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

    for (usize value = 0; value < scene.atlas.Size(); ++value) {
        const usize column = (value / 4) % (render::SubsurfaceAtlasRowValues / 4);
        const usize channel = value % 4;
        const bool tint = column == render::SubsurfaceTintScaleColumn && channel < 3;
        scene.atlasZeroTint[value] = tint ? uint16{0} : scene.atlas[value];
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

// GPU 결과 셋과 재합성 결과(장면 extent)다.
struct ScatterResult {
    explicit ScatterResult(Allocator& allocator) noexcept
        : setup(allocator), one(allocator), two(allocator), recombined(allocator),
          kinds(allocator) {
    }

    Array<Vec4d> setup;
    Array<Vec4d> one;
    Array<Vec4d> two;
    Array<Vec4d> recombined;
    // 산란 extent 픽셀의 GPU 타일 종류(ScatterPixel*)다.
    Array<uint8> kinds;
};

// GPU 타일 목록(AllNonPassthrough·Passthrough)과 개수를 읽어 산란 extent 픽셀마다 종류를 표시한다.
bool ReadTileKinds(ScatterRig& rig, render::RenderHandle listsHandle,
                   render::RenderHandle countsHandle, IntVec2 tileDimension,
                   const render::SubsurfaceViewport& viewport, Array<uint8>& out) noexcept {
    const usize tileCount = static_cast<usize>(tileDimension.x) * tileDimension.y;
    Array<uint32> lists(rig.allocator);
    Array<uint32> counts(rig.allocator);
    auto listsBuffer = rig.handles.Buffer(listsHandle);
    auto countsBuffer = rig.handles.Buffer(countsHandle);
    const usize pixels = static_cast<usize>(viewport.extent.x) * viewport.extent.y;
    if (tileCount == 0 || !listsBuffer || !countsBuffer ||
        !lists.TryResize(tileCount * render::SubsurfaceTileTypeCount) ||
        !counts.TryResize(render::SubsurfaceTileTypeCount) || !out.TryResize(pixels) ||
        !rig.device
             .ReadBuffer(
                 listsBuffer.Value(), 0,
                 Span<uint8>(reinterpret_cast<uint8*>(lists.Data()), lists.Size() * sizeof(uint32)))
             .IsOk() ||
        !rig.device
             .ReadBuffer(countsBuffer.Value(), 0,
                         Span<uint8>(reinterpret_cast<uint8*>(counts.Data()),
                                     counts.Size() * sizeof(uint32)))
             .IsOk()) {
        return false;
    }

    for (usize index = 0; index < pixels; ++index) {
        out[index] = ScatterPixelOutsideTiles;
    }

    const uint32 types[2] = {render::SubsurfaceTileTypeAllNonPassthrough,
                             render::SubsurfaceTileTypePassthrough};
    const uint8 marks[2] = {ScatterPixelNonPassthrough, ScatterPixelPassthrough};
    const int32 tileSize = static_cast<int32>(render::SubsurfaceTileSize);
    for (uint32 type = 0; type < 2; ++type) {
        if (counts[types[type]] > tileCount) {
            return false;
        }

        for (uint32 entry = 0; entry < counts[types[type]]; ++entry) {
            const uint32 packed = lists[types[type] * tileCount + entry];
            const int32 tileX = static_cast<int32>(packed & render::SubsurfaceTileCoordMask);
            const int32 tileY = static_cast<int32>((packed >> render::SubsurfaceTileCoordBits) &
                                                   render::SubsurfaceTileCoordMask);
            for (int32 local = 0; local < tileSize * tileSize; ++local) {
                const int32 x = viewport.rectMin.x + tileX * tileSize + local % tileSize;
                const int32 y = viewport.rectMin.y + tileY * tileSize + local / tileSize;
                if (x < viewport.rectMin.x + viewport.rectSize.x &&
                    y < viewport.rectMin.y + viewport.rectSize.y) {
                    out[static_cast<usize>(y) * viewport.extent.x + x] = marks[type];
                }
            }
        }
    }

    return true;
}

// 그래프 한 번의 재합성 선택이다: 모드(SubsurfaceRecombineMode*)와 Tint 0 atlas를 쓰는가.
struct RecombineChoice {
    uint32 mode = render::SubsurfaceRecombineModeFullRes;
    bool zeroTint = false;
};

// 한 해상도의 그래프를 돌리고 결과 셋을 읽는다.
bool RunScatterGraph(ScatterRig& rig, const ScatterScene& scene,
                     const render::SharedConstantBindings& bindings, bool halfRes, double sssScaleX,
                     IntVec2 scatterExtent, RecombineChoice choice,
                     ScatterResult& result) noexcept {
    const IntVec2 size = scene.size;
    const usize pixels = static_cast<usize>(size.x) * size.y;
    const Array<uint16>& atlas = choice.zeroTint ? scene.atlasZeroTint : scene.atlas;
    render::RenderHandle inputs[6] = {
        rig.Create(SampledDesc(size, graphics::PixelFormat::RGBA16Float),
                   Span<const uint8>(reinterpret_cast<const uint8*>(scene.color.Data()),
                                     pixels * 4 * sizeof(uint16))),
        rig.Create(SampledDesc(size, graphics::PixelFormat::R32Float),
                   Span<const uint8>(reinterpret_cast<const uint8*>(scene.deviceZ.Data()),
                                     pixels * sizeof(float))),
        rig.Create(SampledDesc(size, graphics::PixelFormat::RGBA8Unorm),
                   Span<const uint8>(scene.gbufferB.Data(), pixels * 4)),
        rig.Create(sandbox::GBufferDTestDesc(SampledDesc(size, graphics::PixelFormat::RGBA8Unorm)),
                   Span<const uint8>(scene.gbufferD.Data(), pixels * 4)),
        rig.Create(SampledDesc(IntVec2(static_cast<int32>(render::SubsurfaceAtlasRowValues / 4),
                                       static_cast<int32>(render::SubsurfaceAtlasMinRowCount)),
                               graphics::PixelFormat::RGBA16Float),
                   Span<const uint8>(reinterpret_cast<const uint8*>(atlas.Data()),
                                     atlas.Size() * sizeof(uint16))),
        rig.Create(SampledDesc(size, graphics::PixelFormat::RGBA8Unorm),
                   Span<const uint8>(scene.gbufferC.Data(), pixels * 4))};
    bool ok = true;
    for (const render::RenderHandle handle : inputs) {
        ok = ok && !handle.IsNull();
    }

    ScatterCheck(ok, "the synthetic inputs are created");
    render::RenderHandle exported[4] = {};
    render::RenderHandle tileExported[2] = {};
    IntVec2 tileDimension;
    render::SubsurfaceViewport tileViewport;
    uint32 tileFailures = 0;
    uint32 separableFailures = 0;
    uint32 recombineFailures = 0;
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
        const char* names[6] = {"ScatterTestColor",    "ScatterTestDepth", "ScatterTestGBufferB",
                                "ScatterTestGBufferD", "ScatterTestAtlas", "ScatterTestGBufferC"};
        render::GraphTexture imported[6] = {};
        for (uint32 index = 0; ok && index < 6; ++index) {
            auto texture = graph.ImportTexture(inputs[index], names[index]);
            ok = texture.IsOk();
            imported[index] = texture ? texture.Value() : render::GraphTexture{};
        }

        render::SubsurfaceTileInputs tiles;
        tiles.depth = imported[1];
        tiles.gbufferB = imported[2];
        tiles.gbufferD = imported[3];
        tiles.subsurfaceProfileAtlas = imported[4];
        tiles.sceneExtent = size;
        tiles.viewRectMin = IntVec2(0, 0);
        tiles.renderSize = size;
        tiles.halfRes = halfRes;
        tiles.subpixelThreshold = render::DefaultSubsurfaceSubpixelThreshold;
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
            separable.sceneExtent = size;
            separable.viewRectMin = IntVec2(0, 0);
            separable.renderSize = size;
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
        // 재합성(32.8.5절 RS9b3c)이 SubpassTwo를 읽는다.
        render::SubsurfaceRecombineInputs recombine;
        if (ok) {
            recombine.sceneColor = imported[0];
            recombine.gbufferB = imported[2];
            recombine.gbufferC = imported[5];
            recombine.gbufferD = imported[3];
            recombine.depth = imported[1];
            recombine.subsurfaceProfileAtlas = imported[4];
            recombine.mode = choice.mode;
            recombine.scatter = scattered.Value().subpassTwo;
            recombine.scatterViewport = classified.Value().viewport;
            recombine.sssScaleX = sssScaleX;
            recombine.extent = size;
            recombine.viewRectMin = IntVec2(0, 0);
            recombine.renderSize = size;
            recombine.bindings = &bindings;
            recombine.bindFailures = &recombineFailures;
        }

        auto recombined =
            ok ? render::AddSubsurfaceRecombinePass(graph, rig.cache, *shaders::ActiveSet(),
                                                    rig.recombine, recombine)
               : Result<render::GraphTexture>::Failure(rocks::ErrorCode::InvalidArgument);
        ok = recombined.IsOk();
        ScatterCheck(ok, "the subsurface recombine pass is added");
        const render::GraphTexture outputs[4] = {
            ok ? scattered.Value().setup : render::GraphTexture{},
            ok ? scattered.Value().subpassOne : render::GraphTexture{},
            ok ? scattered.Value().subpassTwo : render::GraphTexture{},
            ok ? recombined.Value() : render::GraphTexture{}};
        for (uint32 index = 0; ok && index < 4; ++index) {
            auto handle = graph.ExportTexture(outputs[index]);
            ok = handle.IsOk();
            exported[index] = handle ? handle.Value() : render::RenderHandle{};
        }

        // 타일 목록·개수(passthrough 타일 표시)다.
        const render::GraphBuffer tileBuffers[2] = {
            ok ? classified.Value().lists : render::GraphBuffer{},
            ok ? classified.Value().counts : render::GraphBuffer{}};
        for (uint32 index = 0; ok && index < 2; ++index) {
            auto handle =
                graph.ExportBuffer(tileBuffers[index], graphics::ResourceAccess::SrvCompute);
            ok = handle.IsOk();
            tileExported[index] = handle ? handle.Value() : render::RenderHandle{};
        }

        if (ok) {
            tileDimension = classified.Value().tileDimension;
            tileViewport = classified.Value().viewport;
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
    ScatterCheck(tileFailures == 0 && separableFailures == 0 && recombineFailures == 0,
                 "the subsurface scatter passes bind their resources");
    ok = ok && ReadHalfImage(rig, exported[0], scatterExtent, result.setup) &&
         ReadHalfImage(rig, exported[1], scatterExtent, result.one) &&
         ReadHalfImage(rig, exported[2], scatterExtent, result.two) &&
         ReadHalfImage(rig, exported[3], size, result.recombined) &&
         ReadTileKinds(rig, tileExported[0], tileExported[1], tileDimension, tileViewport,
                       result.kinds);
    ScatterCheck(ok, "the subsurface scatter textures and tile lists read back");
    for (const render::RenderHandle handle : exported) {
        rig.Retire(handle);
    }

    for (const render::RenderHandle handle : tileExported) {
        rig.Retire(handle);
    }

    for (const render::RenderHandle handle : inputs) {
        rig.Retire(handle);
    }

    return ok;
}

// 재합성 대조(32.8.5절 RS9b3c): GPU SubpassTwo readback·입력·GBuffer·깊이·atlas로 낸 CPU 재합성과
// 같고(4/255 + 3%), profile이 아닌 픽셀은 입력 그대로, profile 픽셀 알파는 0이다. HalfRes는
// SubpassTwo bilinear 2×2 footprint 알파가 섞이면 모호다(재정규화가 가중 8비트 오차를 키운다).
void CheckRecombine(const ScatterScene& scene, const render::SubsurfaceSeparableSettings& settings,
                    const render::SubsurfaceAtlasView& atlas, const ScatterResult& result,
                    const char* label) noexcept {
    const IntVec2 size = scene.size;
    const IntVec2 extent = settings.viewport.extent;
    const Vec4d range = render::SubsurfaceInputBilinearRange(settings.viewport);
    render::SubsurfaceImage scatter;
    scatter.texels = result.two.View();
    scatter.extent = extent;
    uint32 compared = 0;
    uint32 mismatches = 0;
    uint32 ambiguous = 0;
    uint32 passthroughMismatches = 0;
    uint32 changed = 0;
    uint32 partialLerp = 0;
    uint32 opacityScaled = 0;
    for (int32 y = 0; y < size.y; ++y) {
        for (int32 x = 0; x < size.x; ++x) {
            const usize index = static_cast<usize>(y) * size.x + x;
            const render::SubsurfaceSceneTexel& texel = scene.texels[index];
            const Vec4d& gpu = result.recombined[index];
            if (!texel.profile) {
                const Vec4d& input = texel.color;
                passthroughMismatches +=
                    gpu.x == input.x && gpu.y == input.y && gpu.z == input.z && gpu.w == input.w
                        ? 0u
                        : 1u;
                continue;
            }

            const Vec2d uv((x + 0.5) / size.x, (y + 0.5) / size.y);
            const Vec2d clamped(math::Clamp(uv.x, range.x, range.z),
                                math::Clamp(uv.y, range.y, range.w));
            if (settings.halfRes) {
                const double fx = clamped.x * extent.x - 0.5;
                const double fy = clamped.y * extent.y - 0.5;
                const int32 x0 = static_cast<int32>(math::Floor(fx));
                const int32 y0 = static_cast<int32>(math::Floor(fy));
                bool mixed = false;
                double first = -1.0;
                for (int32 corner = 0; corner < 4; ++corner) {
                    const int32 tx = math::Clamp(x0 + (corner & 1), 0, extent.x - 1);
                    const int32 ty = math::Clamp(y0 + (corner >> 1), 0, extent.y - 1);
                    const double alpha = result.two[static_cast<usize>(ty) * extent.x + tx].w;
                    mixed = mixed || (first >= 0.0 && alpha != first);
                    first = alpha;
                }

                if (mixed) {
                    ++ambiguous;
                    continue;
                }
            }

            const render::SubsurfaceRecombineProfile profile =
                render::SubsurfaceRecombineProfileOf(atlas, texel.profileEncoded);
            const double lerp =
                settings.halfRes ? render::SubsurfaceFullResLerp(profile.radiusScale, texel.opacity,
                                                                 settings.sssScaleX, texel.depth,
                                                                 static_cast<double>(extent.x))
                                 : 1.0;
            const Vec3d base(StoredBaseColorBytes[0] / 255.0, StoredBaseColorBytes[1] / 255.0,
                             StoredBaseColorBytes[2] / 255.0);
            const Vec4d sample = render::SampleSubsurfaceImage(scatter, clamped, true);
            const Vec3d expected =
                render::SubsurfaceRecombineColor(texel.color, base, sample, profile.tint, lerp);
            const Vec3d bypass =
                render::SubsurfaceRecombineColor(texel.color, base, sample, profile.tint, 0.0);
            ++compared;
            const Vec4d expected4(expected.x, expected.y, expected.z, 0.0);
            const bool near = ColorNear(gpu, expected4) && gpu.w == 0.0;
            if (!near) {
                if (mismatches < 4) {
                    printf("    %s subsurface recombine %s (%d, %d): GPU (%.4f %.4f %.4f %.3f) CPU "
                           "(%.4f %.4f %.4f), lerp %.3f\n",
                           scatterBackend, label, x, y, gpu.x, gpu.y, gpu.z, gpu.w, expected.x,
                           expected.y, expected.z, lerp);
                }

                ++mismatches;
                continue;
            }

            const Vec4d bypass4(bypass.x, bypass.y, bypass.z, 0.0);
            changed += ColorNear(expected4, bypass4) ? 0u : 1u;
            partialLerp += lerp > PartialLerpLow && lerp < PartialLerpHigh ? 1u : 0u;
            opacityScaled +=
                texel.opacity * render::SubsurfaceFullResLerpOpacityScale < 1.0 && lerp > 0.0 ? 1u
                                                                                              : 0u;
        }
    }

    printf("    %s subsurface recombine %s: %u compared (%u ambiguous, %u mismatches), "
           "non-profile copy mismatches %u, changed from Bypass %u, partial lerp %u, opacity "
           "scaled %u\n",
           scatterBackend, label, compared, ambiguous, mismatches, passthroughMismatches, changed,
           partialLerp, opacityScaled);
    ScatterCheck(compared > 0 && mismatches == 0, "the recombine matches the CPU reference");
    ScatterCheck(passthroughMismatches == 0, "the recombine copies non-profile pixels");
    ScatterCheck(changed >= MinimumRecombineChangedPixels,
                 "the recombine changes pixels from Bypass beyond the tolerance");
    if (settings.halfRes) {
        ScatterCheck(partialLerp >= MinimumPartialLerpPixels &&
                         opacityScaled >= MinimumPartialLerpPixels,
                     "the HalfRes recombine covers partial lerp and opacity scaling");
    }
}

// Tint 0 atlas의 재합성이 Bypass 모드 재합성과 모든 픽셀에서 bit 같다(32.8.5절).
void CheckZeroTintMatchesBypass(ScatterRig& rig, const ScatterScene& scene,
                                const render::SharedConstantBindings& bindings, bool halfRes,
                                double sssScaleX, IntVec2 scatterExtent,
                                const ScatterResult& scattered) noexcept {
    ScatterResult zeroTint(rig.allocator);
    ScatterResult bypass(rig.allocator);
    RecombineChoice zeroChoice;
    zeroChoice.mode =
        halfRes ? render::SubsurfaceRecombineModeHalfRes : render::SubsurfaceRecombineModeFullRes;
    zeroChoice.zeroTint = true;
    RecombineChoice bypassChoice;
    bypassChoice.mode = render::SubsurfaceRecombineModeBypass;
    if (!RunScatterGraph(rig, scene, bindings, halfRes, sssScaleX, scatterExtent, zeroChoice,
                         zeroTint) ||
        !RunScatterGraph(rig, scene, bindings, halfRes, sssScaleX, scatterExtent, bypassChoice,
                         bypass)) {
        return;
    }

    uint32 different = 0;
    uint32 scatteredDifferent = 0;
    for (usize index = 0; index < bypass.recombined.Size(); ++index) {
        const Vec4d& a = zeroTint.recombined[index];
        const Vec4d& b = bypass.recombined[index];
        const Vec4d& c = scattered.recombined[index];
        different += a.x == b.x && a.y == b.y && a.z == b.z && a.w == b.w ? 0u : 1u;
        scatteredDifferent += c.x == b.x && c.y == b.y && c.z == b.z ? 0u : 1u;
    }

    printf("    %s subsurface recombine %s: Tint 0 differs from Bypass in %u px (scattering "
           "differs in %u px)\n",
           scatterBackend, halfRes ? "HalfRes" : "FullRes", different, scatteredDifferent);
    ScatterCheck(different == 0 && scatteredDifferent > 0,
                 "the recombine with Tint 0 is bit-identical to Bypass");
}

// 한 해상도를 대조한다.
void CheckScatter(ScatterRig& rig, const ScatterScene& scene,
                  const render::SharedConstantBindings& bindings, bool halfRes) noexcept {
    const char* label = halfRes ? "HalfRes" : "FullRes";
    render::SubsurfaceSeparableSettings settings;
    const IntVec2 size = scene.size;
    settings.viewport = render::ComputeSubsurfaceViewport(IntVec2(0, 0), size, size, halfRes);
    settings.viewRectMin = IntVec2(0, 0);
    settings.renderSize = size;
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
    const double sssScaleX = TargetKernelPixels / static_cast<double>(size.x) * depth /
                             (kernelDistance * render::SubsurfaceRadiusScale);
    settings.sssScaleX = sssScaleX;
    settings.sssScaleZ = sssScaleX * ScaleZOverX;
    const IntVec2 extent = settings.viewport.extent;
    ScatterResult result(rig.allocator);
    RecombineChoice choice;
    choice.mode =
        halfRes ? render::SubsurfaceRecombineModeHalfRes : render::SubsurfaceRecombineModeFullRes;
    if (!RunScatterGraph(rig, scene, bindings, halfRes, sssScaleX, extent, choice, result)) {
        return;
    }

    render::SubsurfaceSceneView sceneView;
    sceneView.texels = scene.texels.View();
    sceneView.extent = size;
    uint32 setupMismatches = 0;
    uint32 setupCompared = 0;
    uint32 outsideNonZero = 0;
    uint32 passthroughCompared = 0;
    uint32 passthroughMismatches = 0;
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

            const uint8 kind = result.kinds[index];
            if (kind == ScatterPixelPassthrough) {
                // passthrough 타일: Setup·SubpassOne은 지운 0, SubpassTwo는 setup 값에 알파 mask
                // 1이다 (분리형을 돌지 않는다 — 32.8.4절).
                ++passthroughCompared;
                const Vec4d expected(setup.x, setup.y, setup.z, 1.0);
                const Vec4d& gpu = result.two[index];
                if (!IsZero(result.setup[index]) || !IsZero(result.one[index]) ||
                    !ColorNear(gpu, expected) || gpu.w != expected.w) {
                    if (passthroughMismatches < 4) {
                        printf("    %s subsurface scatter %s passthrough (%d, %d): GPU (%.4f %.4f "
                               "%.4f %.3f) CPU (%.4f %.4f %.4f %.3f)\n",
                               scatterBackend, label, x, y, gpu.x, gpu.y, gpu.z, gpu.w, expected.x,
                               expected.y, expected.z, expected.w);
                    }

                    ++passthroughMismatches;
                }

                continue;
            }

            // 산란 픽셀은 늘 어느 타일에 든다.
            if (kind != ScatterPixelNonPassthrough) {
                ++setupMismatches;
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

    printf(
        "    %s subsurface scatter %s: setup %u px (%u mismatches), passthrough %u px (%u "
        "mismatches), horizontal %u compared (%u ambiguous, %u mismatches), vertical %u compared "
        "(%u ambiguous, %u mismatches), outside non-zero %u, changed beyond tolerance %u\n",
        scatterBackend, label, setupCompared, setupMismatches, passthroughCompared,
        passthroughMismatches, stageCompared[0], stageAmbiguous[0], stageMismatches[0],
        stageCompared[1], stageAmbiguous[1], stageMismatches[1], outsideNonZero, changed);
    ScatterCheck(setupCompared > 0 && setupMismatches == 0, "setup matches the CPU reference");
    ScatterCheck(passthroughMismatches == 0,
                 "passthrough tiles write the setup value with a mask alpha to SubpassTwo only");
    ScatterCheck(stageMismatches[0] == 0 && stageMismatches[1] == 0,
                 "the separable passes match the CPU reference");
    ScatterCheck(outsideNonZero == 0, "pixels without scattering stay zero");
    CheckRecombine(scene, settings, atlasForScale, result, label);
    CheckZeroTintMatchesBypass(rig, scene, bindings, halfRes, sssScaleX, extent, result);
    if (halfRes) {
        ScatterCheck(changed > 0, "the HalfRes kernel changes pixels beyond the tolerance");
        ScatterCheck(passthroughCompared >= MinimumPassthroughPixels,
                     "the HalfRes low opacity band classifies passthrough tiles");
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

    const usize brightIndex = static_cast<usize>(SpreadRow) * size.x;
    const usize darkIndex = brightIndex + static_cast<usize>(size.x - 1);
    const Vec4d bright = scene.texels[brightIndex].color;
    const Vec4d dark = scene.texels[darkIndex].color;
    const double contrast[3] = {math::Abs(bright.x - dark.x), math::Abs(bright.y - dark.y),
                                math::Abs(bright.z - dark.z)};
    const double pixelsPerA = render::SubsurfaceKernelSize * sssScaleX / depth *
                              render::SubsurfaceRadiusScale * static_cast<double>(size.x);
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

// ---- Burley AFIS(Docs/Design/Renderer 32.9.4절 RS9b4a) ----
//
// 장면은 BuildScene(고른 장면)에 띠를 더한다: 행 44–55는 profile 행 1(구현 Separable — 타일 행 5는
// Burley·Separable이 섞인다), 행 0–43은 기본 profile(Burley)이다. GBuffer A는 모두 (0, 0, 1) 근처
// 법선이다. SSSScaleX는 표본용 DMFP가 BurleyTargetPixels 픽셀이 되게 고른다(Burley 표본이 여러
// 픽셀에 걸친다).

constexpr int32 SeparableBandFirstRow = 44;
constexpr uint8 SeparableProfileByte = 1;
constexpr double BurleyTargetPixels = 2.0;
constexpr uint32 BurleyMinimumCompared = 200;
constexpr uint32 BurleyMinimumChanged = 64;
constexpr uint32 BurleyMinimumMipPixels = 64;
constexpr uint32 BurleyMinimumSeparablePixels = 16;
constexpr uint32 BurleyNoMipsTileCount = 1u << 30;
constexpr uint32 BurleyStateFrame = 5;
constexpr uint32 BurleyScaleSamples = 64;
constexpr double HistoryRelativeTolerance = 1.0e-3;
constexpr double HistoryAbsoluteTolerance = 1.0e-4;
constexpr double MipRelativeTolerance = 2.0e-3;
constexpr double MipAbsoluteTolerance = 1.0e-4;
// 재투영 프레임(32.9.5절 RS9b4b1): 비공허 문턱(FullRes 픽셀 — HalfRes는 ¼), 카메라 이동(이전 clip
// x·y 평행 이동 — 오른쪽·아래 끝이 OffScreen), velocity 띠(장면 행)와 그 (이전 − 현재) viewport UV,
// jitter(산란 픽셀)다. 표본 수가 8을 넘는 픽셀은 계단 경계 근처뿐이다(FullRes 측정 51 — 문턱은 그
// 아래).
constexpr uint32 BurleyMinimumAdaptivePixels = 32;
constexpr uint32 BurleyMinimumOffScreenPixels = 16;
constexpr uint32 BurleyMinimumMovedPixels = 64;
constexpr uint32 BurleyMinimumVelocityPixels = 16;
constexpr double BurleyCameraShift[2] = {0.25, -0.125};
constexpr int32 BurleyVelocityFirstRow = 8;
constexpr int32 BurleyVelocityEndRow = 16;
constexpr double BurleyVelocityUv[2] = {-0.0625, 0.03125};
constexpr float BurleyJitterPixels[2] = {0.3f, -0.2f};
// 척도 단언: 행 평균 단면의 번짐 폭(가까운 쪽 끝 값과 1% 넘게 다른 가장 먼 거리)이 Burley CDF 99%
// 반경(픽셀 — 표본열과 다른 해석 계산)의 [하한, 상한] 배 ± 1픽셀 안이다.
constexpr double ScaleSpreadFraction = 0.01;
constexpr double ScaleCdfQuantile = 0.99;
constexpr double ScaleLowerRatio = 0.4;
constexpr double ScaleUpperRatio = 1.5;
constexpr int32 ScaleFirstRow = 4;
constexpr int32 ScaleEndRow = 24;
constexpr uint8 NormalByteXY = 128;
constexpr uint8 NormalByteZ = 255;

struct BurleyVariant {
    const char* label = "";
    bool halfRes = false;
    bool profileIdCache = true;
    bool mips = true;
    float subpixelThreshold = 1.0f;
    uint32 numSamplesOverride = 0;
};

struct BurleyResult {
    explicit BurleyResult(Allocator& allocator) noexcept
        : one(allocator), two(allocator), history(allocator), lists(allocator), counts(allocator),
          dispatch(allocator), typeFlags(allocator), profileIds(allocator),
          mips{Array<Vec4d>(allocator), Array<Vec4d>(allocator), Array<Vec4d>(allocator),
               Array<Vec4d>(allocator), Array<Vec4d>(allocator), Array<Vec4d>(allocator)} {
    }

    Array<Vec4d> one;
    Array<Vec4d> two;
    Array<Vec4d> history;
    Array<uint32> lists;
    Array<uint32> counts;
    Array<uint32> dispatch;
    Array<uint32> typeFlags;
    Array<uint32> profileIds;
    Array<Vec4d> mips[render::SubsurfaceBurleySetupMipLimit];
    uint32 mipCount = 0;
    IntVec2 tileDimension;
    render::SubsurfaceViewport viewport;
};

// 재투영 프레임 입력이다(32.9.5절 RS9b4b1): 직전 GPU history(historyExtent — null이면 없음),
// velocity(장면 크기 — null이면 없음), clipToPrevClip, jitter(산란 UV)다.
struct BurleyFrame {
    const char* label = "first";
    const Array<Vec4d>* history = nullptr;
    IntVec2 historyExtent;
    const Array<Vec4d>* velocity = nullptr;
    Mat4d clipToPrevClip = Mat4d::Identity();
    Vec2 jitterUv;
};

// 재투영 통계다(대조한 PassOne 픽셀만): 표본 수가 8이 아님, OffScreen, history texel이 자기
// texel과 다름, velocity를 씀, history 쪽 모호다.
struct BurleyHistoryStats {
    uint32 adaptive = 0;
    uint32 offScreen = 0;
    uint32 moved = 0;
    uint32 velocity = 0;
    uint32 ambiguous = 0;
};

// Vec4d texel을 RGBA16Float 텍스처로 올린다(readback 값은 half라 그대로 돌아간다).
render::RenderHandle CreateBurleyHalfTexture(ScatterRig& rig, const Array<Vec4d>& texels,
                                             IntVec2 size) noexcept {
    Array<uint16> halves(rig.allocator);
    if (!halves.TryResize(texels.Size() * 4)) {
        return render::RenderHandle{};
    }

    for (usize index = 0; index < texels.Size(); ++index) {
        const double channels[4] = {texels[index].x, texels[index].y, texels[index].z,
                                    texels[index].w};
        for (usize channel = 0; channel < 4; ++channel) {
            halves[index * 4 + channel] =
                rocks::platform::PlatformMath::FloatToHalf(static_cast<float>(channels[channel]));
        }
    }

    return rig.Create(SampledDesc(size, graphics::PixelFormat::RGBA16Float),
                      Span<const uint8>(reinterpret_cast<const uint8*>(halves.Data()),
                                        halves.Size() * sizeof(uint16)));
}

// 띠 둘과 GBuffer A를 더한다(BuildScene 뒤).
bool AddBurleyBands(ScatterScene& scene, Array<uint8>& gbufferA) noexcept {
    const usize pixels = static_cast<usize>(scene.size.x) * scene.size.y;
    if (!gbufferA.TryResize(pixels * 4)) {
        return false;
    }

    const double nxy = static_cast<double>(NormalByteXY) / 255.0 * 2.0 - 1.0;
    const double nz = static_cast<double>(NormalByteZ) / 255.0 * 2.0 - 1.0;
    const double length = math::Sqrt(nxy * nxy * 2.0 + nz * nz);
    for (usize index = 0; index < pixels; ++index) {
        gbufferA[index * 4 + 0] = NormalByteXY;
        gbufferA[index * 4 + 1] = NormalByteXY;
        gbufferA[index * 4 + 2] = NormalByteZ;
        gbufferA[index * 4 + 3] = 0;
        scene.texels[index].normal = Vec3d(nxy / length, nxy / length, nz / length);
        const int32 y = static_cast<int32>(index / static_cast<usize>(scene.size.x));
        if (y >= SeparableBandFirstRow && y < NonProfileRow) {
            scene.gbufferD[index * 4] = SeparableProfileByte;
            scene.texels[index].profileEncoded = static_cast<double>(SeparableProfileByte) / 255.0;
        }
    }

    // atlas 행 1을 Separable 구현(열 4 a = 1)으로 바꾼다.
    const usize column = render::SubsurfaceBoundaryColorBleedColumn;
    const usize rowTexels = render::SubsurfaceAtlasRowValues / 4;
    const usize value = (rowTexels * SeparableProfileByte + column) * 4 + 3;
    scene.atlas[value] = rocks::platform::PlatformMath::FloatToHalf(1.0f);
    scene.atlasTexels[rowTexels * SeparableProfileByte + column].w = 1.0;
    return true;
}

bool ReadUints(ScatterRig& rig, render::RenderHandle handle, usize count,
               Array<uint32>& out) noexcept {
    auto buffer = rig.handles.Buffer(handle);
    return buffer && out.TryResize(count) &&
           rig.device
               .ReadBuffer(
                   buffer.Value(), 0,
                   Span<uint8>(reinterpret_cast<uint8*>(out.Data()), count * sizeof(uint32)))
               .IsOk();
}

bool ReadHalfMip(ScatterRig& rig, render::RenderHandle handle, uint32 mip, IntVec2 size,
                 Array<Vec4d>& out) noexcept {
    auto texture = rig.handles.Texture(handle);
    const usize count = static_cast<usize>(size.x) * static_cast<usize>(size.y);
    Array<uint16> halves(rig.allocator);
    if (!texture || !halves.TryResize(count * 4) || !out.TryResize(count) ||
        !rig.device
             .ReadTexture(texture.Value(), mip, 0,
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

bool ReadUintTexture(ScatterRig& rig, render::RenderHandle handle, IntVec2 size,
                     Array<uint32>& out) noexcept {
    auto texture = rig.handles.Texture(handle);
    const usize count = static_cast<usize>(size.x) * static_cast<usize>(size.y);
    return texture && out.TryResize(count) &&
           rig.device
               .ReadTexture(
                   texture.Value(), 0, 0,
                   Span<uint8>(reinterpret_cast<uint8*>(out.Data()), count * sizeof(uint32)))
               .IsOk();
}

// Burley 갈래 그래프 한 번을 돌리고 결과를 읽는다.
bool RunBurleyGraph(ScatterRig& rig, const ScatterScene& scene, const Array<uint8>& gbufferA,
                    const render::SharedConstantBindings& bindings, const BurleyVariant& variant,
                    double sssScaleX, const BurleyFrame& frame, BurleyResult& result) noexcept {
    const IntVec2 size = scene.size;
    const usize pixels = static_cast<usize>(size.x) * size.y;
    render::RenderHandle inputs[6] = {
        rig.Create(SampledDesc(size, graphics::PixelFormat::RGBA16Float),
                   Span<const uint8>(reinterpret_cast<const uint8*>(scene.color.Data()),
                                     pixels * 4 * sizeof(uint16))),
        rig.Create(SampledDesc(size, graphics::PixelFormat::R32Float),
                   Span<const uint8>(reinterpret_cast<const uint8*>(scene.deviceZ.Data()),
                                     pixels * sizeof(float))),
        rig.Create(SampledDesc(size, graphics::PixelFormat::RGBA8Unorm),
                   Span<const uint8>(scene.gbufferB.Data(), pixels * 4)),
        rig.Create(sandbox::GBufferDTestDesc(SampledDesc(size, graphics::PixelFormat::RGBA8Unorm)),
                   Span<const uint8>(scene.gbufferD.Data(), pixels * 4)),
        rig.Create(SampledDesc(IntVec2(static_cast<int32>(render::SubsurfaceAtlasRowValues / 4),
                                       static_cast<int32>(render::SubsurfaceAtlasMinRowCount)),
                               graphics::PixelFormat::RGBA16Float),
                   Span<const uint8>(reinterpret_cast<const uint8*>(scene.atlas.Data()),
                                     scene.atlas.Size() * sizeof(uint16))),
        rig.Create(SampledDesc(size, graphics::PixelFormat::RGBA8Unorm),
                   Span<const uint8>(gbufferA.Data(), pixels * 4))};
    bool ok = true;
    for (const render::RenderHandle handle : inputs) {
        ok = ok && !handle.IsNull();
    }

    // 재투영 입력(32.9.5절 RS9b4b1): 직전 history와 velocity다.
    render::RenderHandle frameInputs[2] = {};
    if (ok && frame.history != nullptr) {
        frameInputs[0] = CreateBurleyHalfTexture(rig, *frame.history, frame.historyExtent);
        ok = !frameInputs[0].IsNull();
    }

    if (ok && frame.velocity != nullptr) {
        frameInputs[1] = CreateBurleyHalfTexture(rig, *frame.velocity, size);
        ok = !frameInputs[1].IsNull();
    }

    ScatterCheck(ok, "the Burley synthetic inputs are created");
    render::RenderHandle textures[5] = {};
    render::RenderHandle buffers[4] = {};
    uint32 failures[3] = {};
    if (ok) {
        (void)rig.arena.Reset();
        render::RenderGraphDesc graphDesc;
        graphDesc.device = &rig.device;
        graphDesc.handles = &rig.handles;
        graphDesc.pool = &rig.pool;
        graphDesc.arena = &rig.arena;
        graphDesc.frame = ++rig.frame;
        render::RenderGraph graph(graphDesc);
        const char* names[6] = {"BurleyTestColor",    "BurleyTestDepth", "BurleyTestGBufferB",
                                "BurleyTestGBufferD", "BurleyTestAtlas", "BurleyTestGBufferA"};
        render::GraphTexture imported[6] = {};
        for (uint32 index = 0; ok && index < 6; ++index) {
            auto texture = graph.ImportTexture(inputs[index], names[index]);
            ok = texture.IsOk();
            imported[index] = texture ? texture.Value() : render::GraphTexture{};
        }

        render::SubsurfaceTileInputs tiles;
        tiles.depth = imported[1];
        tiles.gbufferB = imported[2];
        tiles.gbufferD = imported[3];
        tiles.subsurfaceProfileAtlas = imported[4];
        tiles.sceneExtent = size;
        tiles.renderSize = size;
        tiles.halfRes = variant.halfRes;
        tiles.subpixelThreshold = variant.subpixelThreshold;
        tiles.sssScaleX = sssScaleX;
        tiles.bindings = &bindings;
        tiles.bindFailures = &failures[0];
        auto classified =
            ok ? render::AddSubsurfaceTilePasses(graph, rig.cache, *shaders::ActiveSet(), rig.tiles,
                                                 tiles)
               : Result<render::SubsurfaceTileOutputs>::Failure(rocks::ErrorCode::InvalidArgument);
        ok = classified.IsOk();
        render::SubsurfaceBurleyPassInputs burley;
        if (ok) {
            render::SubsurfaceSeparableInputs& separable = burley.separable;
            separable.sceneColor = imported[0];
            separable.depth = imported[1];
            separable.gbufferB = imported[2];
            separable.gbufferD = imported[3];
            separable.subsurfaceProfileAtlas = imported[4];
            separable.tiles = classified.Value();
            separable.sceneExtent = size;
            separable.renderSize = size;
            separable.halfRes = variant.halfRes;
            separable.sampleSet = render::DefaultSubsurfaceSampleSet;
            separable.bilinearFilter = true;
            separable.sssScaleX = sssScaleX;
            separable.sssScaleZ = sssScaleX * ScaleZOverX;
            separable.bindings = &bindings;
            separable.bindFailures = &failures[1];
            burley.gbufferA = imported[5];
            burley.numSamplesOverride = variant.numSamplesOverride;
            burley.minMipsTileCount = variant.mips ? 0u : BurleyNoMipsTileCount;
            burley.profileIdCache = variant.profileIdCache;
            burley.bilateralNormal = true;
            burley.clipToPrevClip = frame.clipToPrevClip;
            burley.jitterUv = frame.jitterUv;
            const char* frameNames[2] = {"BurleyTestHistory", "BurleyTestVelocity"};
            render::GraphTexture* frameTargets[2] = {&burley.history, &burley.velocity};
            for (uint32 index = 0; ok && index < 2; ++index) {
                if (!frameInputs[index].IsNull()) {
                    auto texture = graph.ImportTexture(frameInputs[index], frameNames[index]);
                    ok = texture.IsOk();
                    *frameTargets[index] = texture ? texture.Value() : render::GraphTexture{};
                }
            }
        }

        auto scattered =
            ok ? render::AddSubsurfaceBurleyPasses(graph, rig.cache, *shaders::ActiveSet(),
                                                   rig.tiles, rig.separable, rig.burley, burley)
               : Result<render::SubsurfaceBurleyOutputs>::Failure(
                     rocks::ErrorCode::InvalidArgument);
        ok = scattered.IsOk();
        ScatterCheck(ok, "the Burley passes are added");
        if (ok) {
            const render::GraphTexture outputs[5] = {
                scattered.Value().scattered.setup, scattered.Value().scattered.subpassOne,
                scattered.Value().scattered.subpassTwo, scattered.Value().history,
                scattered.Value().profileIds};
            for (uint32 index = 0; ok && index < 5; ++index) {
                auto handle = graph.ExportTexture(outputs[index]);
                ok = handle.IsOk();
                textures[index] = handle ? handle.Value() : render::RenderHandle{};
            }

            const render::GraphBuffer exportedBuffers[4] = {
                classified.Value().lists, classified.Value().counts, classified.Value().dispatch,
                scattered.Value().scattered.tileTypeFlags};
            for (uint32 index = 0; ok && index < 4; ++index) {
                auto handle = graph.ExportBuffer(exportedBuffers[index],
                                                 graphics::ResourceAccess::SrvCompute);
                ok = handle.IsOk();
                buffers[index] = handle ? handle.Value() : render::RenderHandle{};
            }

            result.mipCount = scattered.Value().setupMipCount;
            result.tileDimension = classified.Value().tileDimension;
            result.viewport = classified.Value().viewport;
        }

        auto executed =
            ok ? graph.Execute() : Result<void>::Failure(rocks::ErrorCode::InvalidArgument);
        ScatterCheck(executed.IsOk(), "the Burley graph executes");
        if (!executed && ok) {
            printf("    graph error: %.*s\n", static_cast<int>(graph.LastError().ByteCount()),
                   graph.LastError().Data());
        }

        ok = executed.IsOk();
    }

    ScatterCheck(rig.device.WaitIdle().IsOk(), "the device finishes the Burley frame");
    ScatterCheck(failures[0] == 0 && failures[1] == 0, "the Burley passes bind their resources");
    const IntVec2 extent = result.viewport.extent;
    const usize tileCount = static_cast<usize>(result.tileDimension.x) * result.tileDimension.y;
    ok = ok && ReadHalfImage(rig, textures[1], extent, result.one) &&
         ReadHalfImage(rig, textures[2], extent, result.two) &&
         ReadHalfImage(rig, textures[3], extent, result.history) &&
         ReadUintTexture(rig, textures[4], variant.profileIdCache ? extent : IntVec2(1, 1),
                         result.profileIds) &&
         ReadUints(rig, buffers[0], tileCount * render::SubsurfaceTileTypeCount, result.lists) &&
         ReadUints(rig, buffers[1], render::SubsurfaceTileTypeCount, result.counts) &&
         ReadUints(rig, buffers[2],
                   render::SubsurfaceTileTypeCount * render::SubsurfaceTileDispatchUints,
                   result.dispatch) &&
         ReadUints(rig, buffers[3], tileCount, result.typeFlags);
    for (uint32 mip = 0; ok && mip < result.mipCount; ++mip) {
        ok = ReadHalfMip(rig, textures[0], mip, render::SubsurfaceBurleyMipExtent(extent, mip),
                         result.mips[mip]);
    }

    ScatterCheck(ok, "the Burley textures and tile lists read back");
    for (const render::RenderHandle handle : textures) {
        rig.Retire(handle);
    }

    for (const render::RenderHandle handle : buffers) {
        rig.Retire(handle);
    }

    for (const render::RenderHandle handle : inputs) {
        rig.Retire(handle);
    }

    for (const render::RenderHandle handle : frameInputs) {
        if (!handle.IsNull()) {
            rig.Retire(handle);
        }
    }

    return ok;
}

bool NearRelative(double actual, double expected, double relative, double absolute) noexcept {
    return math::Abs(actual - expected) <= absolute + relative * math::Abs(expected);
}

// 산란 extent 픽셀마다 그 픽셀을 품은 타일이 종류 목록 kind에 있는가다.
bool BurleyTileMark(const BurleyResult& result, uint32 kind, Array<uint8>& out) noexcept {
    const IntVec2 extent = result.viewport.extent;
    const usize tileCount = static_cast<usize>(result.tileDimension.x) * result.tileDimension.y;
    if (!out.TryResize(static_cast<usize>(extent.x) * extent.y)) {
        return false;
    }

    for (uint8& mark : out) {
        mark = 0;
    }

    const int32 side = static_cast<int32>(render::SubsurfaceTileSize);
    for (uint32 entry = 0; entry < result.counts[kind] && entry < tileCount; ++entry) {
        const uint32 packed = result.lists[kind * tileCount + entry];
        const int32 tileX = static_cast<int32>(packed & render::SubsurfaceTileCoordMask);
        const int32 tileY = static_cast<int32>((packed >> render::SubsurfaceTileCoordBits) &
                                               render::SubsurfaceTileCoordMask);
        for (int32 local = 0; local < side * side; ++local) {
            const int32 x = result.viewport.rectMin.x + tileX * side + local % side;
            const int32 y = result.viewport.rectMin.y + tileY * side + local / side;
            if (x < extent.x && y < extent.y) {
                out[static_cast<usize>(y) * extent.x + x] = 1;
            }
        }
    }

    return true;
}

// 한 판의 GPU 결과를 CPU 기준과 대조한다(32.9.4절). trace 통계를 돌려준다.
struct BurleyStats {
    uint32 compared = 0;
    uint32 ambiguous = 0;
    uint32 changed = 0;
    uint32 mipPixels = 0;
    uint32 separable = 0;
};

BurleyStats CheckBurleyResult(const ScatterScene& scene, const BurleyVariant& variant,
                              double sssScaleX, const BurleyResult& result,
                              const BurleyFrame& frame, BurleyHistoryStats& historyStats) noexcept {
    BurleyStats stats;
    char what[160];
    const IntVec2 size = scene.size;
    const render::SubsurfaceViewport& viewport = result.viewport;
    const IntVec2 extent = viewport.extent;
    const usize tileCount = static_cast<usize>(result.tileDimension.x) * result.tileDimension.y;
    render::SubsurfaceSceneView sceneView{scene.texels.View(), size};
    const render::SubsurfaceAtlasView atlas{
        scene.atlasTexels.View(), static_cast<uint32>(render::SubsurfaceAtlasRowValues / 4),
        render::SubsurfaceAtlasMinRowCount};
    render::SubsurfaceSeparableSettings settings;
    settings.viewport = viewport;
    settings.renderSize = size;
    settings.halfRes = variant.halfRes;
    settings.frameIndexMod8 = SceneFrameIndexMod8;
    settings.kernel = render::SubsurfaceKernelForSampleSet(render::DefaultSubsurfaceSampleSet);
    settings.bilinear = true;
    settings.sssScaleX = sssScaleX;
    settings.sssScaleZ = sssScaleX * ScaleZOverX;

    // 1. 종류 표지(AllNonPassthrough 타일)·profile id cache·종류 목록이다.
    uint32 flagMismatches = 0;
    uint32 cacheMismatches = 0;
    const int32 side = static_cast<int32>(render::SubsurfaceTileSize);
    for (uint32 kind = render::SubsurfaceTileTypePassthrough;
         kind <= render::SubsurfaceTileTypeAllNonPassthrough; ++kind) {
        for (uint32 entry = 0; entry < result.counts[kind] && entry < tileCount; ++entry) {
            const uint32 packed = result.lists[kind * tileCount + entry];
            const int32 tileX = static_cast<int32>(packed & render::SubsurfaceTileCoordMask);
            const int32 tileY = static_cast<int32>((packed >> render::SubsurfaceTileCoordBits) &
                                                   render::SubsurfaceTileCoordMask);
            uint32 flags = 0;
            for (int32 local = 0; local < side * side; ++local) {
                const IntVec2 pos(viewport.rectMin.x + tileX * side + local % side,
                                  viewport.rectMin.y + tileY * side + local / side);
                const auto pixel = render::SubsurfaceBurleySetupPixel(
                    sceneView, atlas, settings, kind == render::SubsurfaceTileTypePassthrough, pos);
                flags |= pixel.type;
                if (variant.profileIdCache && pos.x < extent.x && pos.y < extent.y &&
                    (pixel.type & render::SubsurfacePixelTypeInViewportBit) != 0u &&
                    result.profileIds[static_cast<usize>(pos.y) * extent.x + pos.x] !=
                        pixel.profileId) {
                    ++cacheMismatches;
                }
            }

            const uint32 gpuFlags =
                result.typeFlags[static_cast<usize>(tileY) * result.tileDimension.x + tileX];
            if (kind == render::SubsurfaceTileTypeAllNonPassthrough && gpuFlags != flags) {
                if (flagMismatches == 0) {
                    printf(
                        "    %s Burley %s first tile type mismatch at (%d, %d): GPU %u, CPU %u\n",
                        scatterBackend, variant.label, tileX, tileY, gpuFlags, flags);
                }

                ++flagMismatches;
            }
        }
    }

    snprintf(what, sizeof(what),
             "Burley %s tile type flags and profile id cache match the CPU (%u, %u off)",
             variant.label, flagMismatches, cacheMismatches);
    ScatterCheck(flagMismatches == 0 && cacheMismatches == 0, what);
    rocks::SystemAllocator listAllocator;
    render::SubsurfaceTileLists cpuLists(listAllocator);
    bool listsMatch = cpuLists.lists.TryResize(result.lists.Size()).IsOk();
    for (usize index = 0; listsMatch && index < result.lists.Size(); ++index) {
        cpuLists.lists[index] = result.lists[index];
    }

    for (uint32 kind = 0; listsMatch && kind < render::SubsurfaceTileTypeCount; ++kind) {
        cpuLists.counts[kind] = result.counts[kind];
    }

    listsMatch = listsMatch && render::BuildSubsurfaceTileTypeLists(result.typeFlags.View(),
                                                                    result.tileDimension, cpuLists)
                                   .IsOk();
    for (uint32 kind = render::SubsurfaceTileTypeAfis;
         listsMatch && kind <= render::SubsurfaceTileTypeSeparable; ++kind) {
        listsMatch =
            cpuLists.counts[kind] == result.counts[kind] &&
            result.dispatch[kind * render::SubsurfaceTileDispatchUints] == result.counts[kind];
        for (uint32 entry = 0; listsMatch && entry < result.counts[kind]; ++entry) {
            listsMatch =
                cpuLists.lists[kind * tileCount + entry] == result.lists[kind * tileCount + entry];
        }
    }

    snprintf(what, sizeof(what), "Burley %s AFIS (%u) and SEPARABLE (%u) lists match the CPU",
             variant.label, result.counts[render::SubsurfaceTileTypeAfis],
             result.counts[render::SubsurfaceTileTypeSeparable]);
    ScatterCheck(listsMatch && result.counts[render::SubsurfaceTileTypeAfis] > 0, what);

    // 2. mip(앞 mip의 GPU 값에서 — 단계 분리)이다.
    uint32 mipMismatches = 0;
    for (uint32 mip = 1; mip < result.mipCount; ++mip) {
        const IntVec2 source = render::SubsurfaceBurleyMipExtent(extent, mip - 1u);
        const IntVec2 destination = render::SubsurfaceBurleyMipExtent(extent, mip);
        const render::SubsurfaceImage sourceImage{result.mips[mip - 1].View(), source};
        for (int32 y = 0; y < destination.y; ++y) {
            for (int32 x = 0; x < destination.x; ++x) {
                const Vec4d cpu =
                    render::SubsurfaceBurleyMipTexel(sourceImage, destination, IntVec2(x, y));
                const Vec4d gpu = result.mips[mip][static_cast<usize>(y) * destination.x + x];
                const double c[4] = {cpu.x, cpu.y, cpu.z, cpu.w};
                const double g[4] = {gpu.x, gpu.y, gpu.z, gpu.w};
                for (int32 channel = 0; channel < 4; ++channel) {
                    mipMismatches += NearRelative(g[channel], c[channel], MipRelativeTolerance,
                                                  MipAbsoluteTolerance)
                                         ? 0u
                                         : 1u;
                }
            }
        }
    }

    snprintf(what, sizeof(what), "Burley %s setup mips (%u) match the CPU bilinear (%u off)",
             variant.label, result.mipCount, mipMismatches);
    ScatterCheck(result.mipCount == render::SubsurfaceBurleySetupMipCount(extent) &&
                     mipMismatches == 0,
                 what);

    // 3. PassOne·PassTwo·분리형 픽셀이다.
    Array<uint8> afis(listAllocator);
    Array<uint8> separableTiles(listAllocator);
    if (!BurleyTileMark(result, render::SubsurfaceTileTypeAfis, afis) ||
        !BurleyTileMark(result, render::SubsurfaceTileTypeSeparable, separableTiles)) {
        ScatterCheck(false, "the Burley tile marks are built");
        return stats;
    }

    render::SubsurfaceImage mipImages[render::SubsurfaceBurleySetupMipLimit];
    for (uint32 mip = 0; mip < result.mipCount; ++mip) {
        mipImages[mip] = render::SubsurfaceImage{result.mips[mip].View(),
                                                 render::SubsurfaceBurleyMipExtent(extent, mip)};
    }

    render::SubsurfaceBurleyInputs inputs;
    inputs.setupMips = Span<const render::SubsurfaceImage>(mipImages, result.mipCount);
    inputs.profileIds = result.profileIds.View();
    inputs.scene = sceneView;
    inputs.atlas = atlas;
    render::SubsurfaceBurleySettings burley;
    burley.viewport = viewport;
    burley.halfRes = variant.halfRes;
    burley.sssScaleX = static_cast<float>(sssScaleX);
    burley.frameNumber = BurleyStateFrame;
    burley.numSamples =
        render::SubsurfaceBurleySampleCount(Vec4d(), variant.halfRes, variant.numSamplesOverride);
    // 재투영 입력(32.9.5절 RS9b4b1 — 셰이더 상수와 같은 float 열)이다.
    render::SubsurfaceBurleyHistoryInputs historyInputs;
    if (frame.history != nullptr) {
        historyInputs.history = render::SubsurfaceImage{frame.history->View(), frame.historyExtent};
    }

    historyInputs.deviceZ = scene.deviceZ.View();
    if (frame.velocity != nullptr) {
        historyInputs.velocity = frame.velocity->View();
    }

    historyInputs.sceneExtent = size;
    Vec4* const columns[3] = {&historyInputs.prevClipX, &historyInputs.prevClipY,
                              &historyInputs.prevClipW};
    const int32 columnIndices[3] = {0, 1, 3};
    for (int32 column = 0; column < 3; ++column) {
        const int32 source = columnIndices[column];
        *columns[column] = Vec4(static_cast<float>(frame.clipToPrevClip.At(0, source)),
                                static_cast<float>(frame.clipToPrevClip.At(1, source)),
                                static_cast<float>(frame.clipToPrevClip.At(2, source)),
                                static_cast<float>(frame.clipToPrevClip.At(3, source)));
    }

    const render::SubsurfaceImage setupImage{result.mips[0].View(), extent};
    burley.useMips = variant.mips;
    burley.profileIdCache = variant.profileIdCache;
    burley.bilateralNormal = true;
    const Vec4d range = render::SubsurfaceInputBilinearRange(viewport);
    uint32 oneMismatches = 0;
    uint32 twoMismatches = 0;
    uint32 historyMismatches = 0;
    uint32 separableMismatches = 0;
    for (int32 y = 0; y < extent.y; ++y) {
        for (int32 x = 0; x < extent.x; ++x) {
            const usize index = static_cast<usize>(y) * extent.x + x;
            if (afis[index] == 0 && separableTiles[index] == 0) {
                continue;
            }

            const Vec2d uv((x + 0.5) / extent.x, (y + 0.5) / extent.y);
            const render::SubsurfaceSceneTexel& center =
                scene.texels[static_cast<usize>(
                                 math::Clamp(static_cast<int32>(uv.y * size.y), 0, size.y - 1)) *
                                 size.x +
                             static_cast<usize>(
                                 math::Clamp(static_cast<int32>(uv.x * size.x), 0, size.x - 1))];
            const bool burleyCenter = render::SubsurfaceProfileUsesBurley(
                atlas, render::SubsurfaceProfileNumberOf(center.profileEncoded));
            if (separableTiles[index] != 0 && !burleyCenter) {
                // 분리형 가로가 덮었다(UE pass 순서) — RS9b3b CPU 분리형과 대조한다.
                render::SubsurfaceSeparableTrace trace;
                const Vec4d cpu = render::SubsurfaceSeparablePixel(
                    setupImage, sceneView, atlas, settings, false, IntVec2(x, y), &trace);
                if (!trace.sceneTexelBoundary && !trace.footprintMaskMixed &&
                    trace.footprintDepthSpread <= FootprintDepthSpreadLimit && cpu.w > 0.0) {
                    ++stats.separable;
                    separableMismatches += ColorNear(result.one[index], cpu) ? 0u : 1u;
                }

                continue;
            }

            if (afis[index] == 0) {
                continue;
            }

            // 표본 수는 재투영한 history에서 정한다(32.9.5절). 자르기 전 값이 정수 경계거나 history
            // 조회가 경계면 모호다.
            const render::SubsurfaceBurleyHistoryState state =
                render::SubsurfaceBurleyHistoryOf(historyInputs, viewport, IntVec2(x, y));
            burley.numSamples = render::SubsurfaceBurleySampleCount(state.history, variant.halfRes,
                                                                    variant.numSamplesOverride);
            const float countValue =
                render::SubsurfaceBurleySampleCountValue(state.history, variant.halfRes);
            const bool countBoundary =
                variant.numSamplesOverride == 0 &&
                countValue > static_cast<float>(render::SubsurfaceBurleyMinSamples) &&
                math::Abs(countValue - math::Floor(countValue + 0.5f)) <
                    static_cast<float>(render::SubsurfaceSceneTexelBoundaryEpsilon);
            const bool historyAmbiguous =
                state.offScreenBoundary || state.texelBoundary || state.sceneTexelBoundary;
            render::SubsurfaceBurleyTrace trace;
            const Vec4d cpu = render::SubsurfaceBurleyPixel(inputs, burley, IntVec2(x, y), &trace);
            if (countBoundary || historyAmbiguous) {
                ++historyStats.ambiguous;
            }

            if (trace.texelBoundary || trace.mipBoundary || trace.sceneTexelBoundary ||
                countBoundary || historyAmbiguous) {
                ++stats.ambiguous;
            } else if (cpu.w > 0.0) {
                historyStats.adaptive +=
                    burley.numSamples != render::SubsurfaceBurleyMinSamples ? 1u : 0u;
                historyStats.offScreen += state.offScreen ? 1u : 0u;
                historyStats.moved +=
                    !state.offScreen && !(state.historyTexel == IntVec2(x, y)) ? 1u : 0u;
                historyStats.velocity += state.velocityUsed ? 1u : 0u;
                ++stats.compared;
                const Vec4d gpu = result.one[index];
                const bool match = ColorNear(gpu, cpu) && gpu.w == cpu.w;
                if (!match && oneMismatches == 0) {
                    printf("    %s Burley %s first PassOne mismatch at (%d, %d): GPU (%.5f %.5f "
                           "%.5f %.1f) "
                           "CPU (%.5f %.5f %.5f %.1f) setup (%.5f %.5f %.5f %.3f)\n",
                           scatterBackend, variant.label, x, y, gpu.x, gpu.y, gpu.z, gpu.w, cpu.x,
                           cpu.y, cpu.z, cpu.w, result.mips[0][index].x, result.mips[0][index].y,
                           result.mips[0][index].z, result.mips[0][index].w);
                    printf(
                        "      weighting (%g %g %g) max weight (%g %g %g) max mip %u boundary %g\n",
                        trace.weighting[0], trace.weighting[1], trace.weighting[2],
                        trace.maxWeight[0], trace.maxWeight[1], trace.maxWeight[2], trace.maxMip,
                        trace.minBoundaryDistance);
                }

                oneMismatches += match ? 0u : 1u;
                stats.changed += MaxChannelChange(gpu, result.mips[0][index]) >
                                         ColorAbsoluteTolerance +
                                             ColorRelativeTolerance * result.mips[0][index].x
                                     ? 1u
                                     : 0u;
                stats.mipPixels += trace.maxMip > 0 ? 1u : 0u;
            }

            // PassTwo: profile 번호(자른 UV)가 Burley면 (SubpassOne rgb, 1)과 CPU history다.
            const Vec2d clamped(math::Clamp(uv.x, range.x, range.z),
                                math::Clamp(uv.y, range.y, range.w));
            const render::SubsurfaceSceneTexel& profileTexel =
                scene.texels[static_cast<usize>(math::Clamp(static_cast<int32>(clamped.y * size.y),
                                                            0, size.y - 1)) *
                                 size.x +
                             static_cast<usize>(math::Clamp(static_cast<int32>(clamped.x * size.x),
                                                            0, size.x - 1))];
            if (!historyAmbiguous &&
                render::SubsurfaceProfileUsesBurley(
                    atlas, render::SubsurfaceProfileNumberOf(profileTexel.profileEncoded))) {
                const Vec4d one = result.one[index];
                const Vec4d two = result.two[index];
                twoMismatches +=
                    two.x == one.x && two.y == one.y && two.z == one.z && two.w == 1.0 ? 0u : 1u;
                // control variate = jitter를 뺀 UV의 Setup bilinear(UE BufferUVJitterRemoved)다.
                const Vec2d jittered(math::Clamp(uv.x - frame.jitterUv.x, range.x, range.z),
                                     math::Clamp(uv.y - frame.jitterUv.y, range.y, range.w));
                const Vec4d control = render::SampleSubsurfaceImage(setupImage, jittered, true);
                const Vec4d history = render::SubsurfaceBurleyVarianceHistory(
                    one, control, state.history, state.offScreen, variant.halfRes);
                const Vec4d gpu = result.history[index];
                const double h[4] = {history.x, history.y, history.z, history.w};
                const double g[4] = {gpu.x, gpu.y, gpu.z, gpu.w};
                for (int32 channel = 0; channel < 4; ++channel) {
                    historyMismatches +=
                        NearRelative(g[channel], h[channel], HistoryRelativeTolerance,
                                     HistoryAbsoluteTolerance)
                            ? 0u
                            : 1u;
                }
            }
        }
    }

    snprintf(what, sizeof(what),
             "Burley %s %s PassOne matches the CPU sample sequence (%u compared, %u off, %u "
             "ambiguous)",
             variant.label, frame.label, stats.compared, oneMismatches, stats.ambiguous);
    ScatterCheck(oneMismatches == 0 && stats.compared >= BurleyMinimumCompared, what);
    snprintf(what, sizeof(what),
             "Burley %s %s PassTwo writes the Burley color and quality history (%u, %u off)",
             variant.label, frame.label, twoMismatches, historyMismatches);
    ScatterCheck(twoMismatches == 0 && historyMismatches == 0, what);
    snprintf(what, sizeof(what),
             "Burley %s separable pixels match the CPU separable filter (%u compared, %u off)",
             variant.label, stats.separable, separableMismatches);
    ScatterCheck(separableMismatches == 0, what);
    return stats;
}

// Burley CDF 99% 반경(mm — 해석 bisection, 표본열 코드와 다른 계산)이다. d = DMFP ÷ S다.
double BurleyCdfRadius(double d, double quantile) noexcept {
    double low = 0.0;
    double high = d * 100.0;
    for (int32 step = 0; step < 100; ++step) {
        const double middle = 0.5 * (low + high);
        const double cdf = 1.0 - 0.25 * rocks::platform::PlatformMath::Exp(-middle / d) -
                           0.75 * rocks::platform::PlatformMath::Exp(-middle / (3.0 * d));
        (cdf < quantile ? low : high) = middle;
    }

    return 0.5 * (low + high);
}

// 재투영 프레임 둘이다(32.9.5절 RS9b4b1): 정지(첫 프레임 GPU history) → 카메라 이동·velocity 띠·
// jitter(정지 프레임 GPU history). 프레임마다 직전 GPU history를 입력으로 CPU와 대조한다(단계
// 분리).
bool CheckBurleyHistoryFrames(ScatterRig& rig, const ScatterScene& scene,
                              const Array<uint8>& gbufferA,
                              const render::SharedConstantBindings& bindings,
                              const BurleyVariant& variant, double sssScaleX,
                              const BurleyResult& first) noexcept {
    // HalfRes는 픽셀이 ¼이다.
    const uint32 divisor = variant.halfRes ? 4u : 1u;
    char what[192];
    BurleyFrame still;
    still.label = "still";
    still.history = &first.history;
    still.historyExtent = first.viewport.extent;
    BurleyResult second(rig.allocator);
    if (!RunBurleyGraph(rig, scene, gbufferA, bindings, variant, sssScaleX, still, second)) {
        return false;
    }

    BurleyHistoryStats stillStats;
    (void)CheckBurleyResult(scene, variant, sssScaleX, second, still, stillStats);
    snprintf(what, sizeof(what),
             "Burley %s still frame adapts the sample count from the history (%u adaptive, %u "
             "history ambiguous)",
             variant.label, stillStats.adaptive, stillStats.ambiguous);
    ScatterCheck(stillStats.adaptive >= BurleyMinimumAdaptivePixels / divisor &&
                     stillStats.offScreen == 0,
                 what);

    // velocity 띠: 장면 행 [BurleyVelocityFirstRow, BurleyVelocityEndRow)에 (이전 − 현재) viewport
    // UV, 나머지는 쓰지 않음 표지다.
    Array<Vec4d> velocity(rig.allocator);
    const usize pixels = static_cast<usize>(scene.size.x) * scene.size.y;
    if (!velocity.TryResize(pixels)) {
        ScatterCheck(false, "the Burley velocity band is built");
        return false;
    }

    for (usize index = 0; index < pixels; ++index) {
        const int32 y = static_cast<int32>(index / static_cast<usize>(scene.size.x));
        velocity[index] = y >= BurleyVelocityFirstRow && y < BurleyVelocityEndRow
                              ? Vec4d(BurleyVelocityUv[0], BurleyVelocityUv[1], 0.0, 0.0)
                              : Vec4d(render::VelocityNotWrittenMarker, 0.0, 0.0, 0.0);
    }

    BurleyFrame moving;
    moving.label = "moving";
    moving.history = &second.history;
    moving.historyExtent = second.viewport.extent;
    moving.velocity = &velocity;
    moving.clipToPrevClip.At(3, 0) = BurleyCameraShift[0];
    moving.clipToPrevClip.At(3, 1) = BurleyCameraShift[1];
    const IntVec2 extent = second.viewport.extent;
    moving.jitterUv = Vec2(BurleyJitterPixels[0] / static_cast<float>(extent.x),
                           BurleyJitterPixels[1] / static_cast<float>(extent.y));
    BurleyResult third(rig.allocator);
    if (!RunBurleyGraph(rig, scene, gbufferA, bindings, variant, sssScaleX, moving, third)) {
        return false;
    }

    BurleyHistoryStats movingStats;
    (void)CheckBurleyResult(scene, variant, sssScaleX, third, moving, movingStats);
    snprintf(what, sizeof(what),
             "Burley %s moving frame reprojects the history (%u off screen, %u moved, %u from "
             "velocity, %u history ambiguous)",
             variant.label, movingStats.offScreen, movingStats.moved, movingStats.velocity,
             movingStats.ambiguous);
    ScatterCheck(movingStats.offScreen >= BurleyMinimumOffScreenPixels / divisor &&
                     movingStats.moved >= BurleyMinimumMovedPixels / divisor &&
                     movingStats.velocity >= BurleyMinimumVelocityPixels / divisor,
                 what);
    return true;
}

void CheckBurley(ScatterRig& rig, const render::SharedConstantBindings& bindings) noexcept {
    ScatterScene scene(rig.allocator);
    Array<uint8> gbufferA(rig.allocator);
    if (!BuildScene(scene, SceneSize, false) || !AddBurleyBands(scene, gbufferA)) {
        ScatterCheck(false, "the Burley synthetic scene builds");
        return;
    }

    // 표본용 DMFP(atlas 행 0 열 2 a ÷ 인코딩, mm)와 world unit scale(열 0 a ÷ 0.02 × 10, mm)로
    // DMFP가 FullRes BurleyTargetPixels 픽셀이 되는 SSSScaleX다(UE BurleyScale은 mm당 UV —
    // 픽셀 = wus × SSSScaleX ÷ 깊이 × 0.3 × viewport 폭 × 반경).
    const double dmfp = scene.atlasTexels[render::SubsurfaceDiffuseMeanFreePathColumn].w /
                        render::SubsurfaceDiffuseMeanFreePathEncode;
    const double worldUnitScale = scene.atlasTexels[render::SubsurfaceTintScaleColumn].w /
                                  render::SubsurfaceWorldUnitScaleEncode *
                                  render::SubsurfaceBurleyCmToMm;
    const double depth = scene.texels[0].depth;
    const double pixelsPerMmScale =
        worldUnitScale / depth * (render::SubsurfaceKernelSize / render::SubsurfaceBurleyCmToMm) *
        static_cast<double>(SceneSize.x);
    const double sssScaleX = BurleyTargetPixels / (dmfp * pixelsPerMmScale);

    const BurleyVariant variants[] = {
        {"FullRes", false, true, true, 1.0f, 0},
        {"HalfRes", true, true, true, 1.0f, 0},
        {"FullRes no cache", false, false, false, 2.0f, 0},
        {"FullRes cache", false, true, false, 2.0f, 0},
    };
    BurleyResult noCache(rig.allocator);
    BurleyResult withCache(rig.allocator);
    for (const BurleyVariant& variant : variants) {
        BurleyResult result(rig.allocator);
        const BurleyFrame first;
        if (!RunBurleyGraph(rig, scene, gbufferA, bindings, variant, sssScaleX, first, result)) {
            return;
        }

        BurleyHistoryStats firstHistory;
        const BurleyStats stats =
            CheckBurleyResult(scene, variant, sssScaleX, result, first, firstHistory);
        char what[160];
        if (variant.mips) {
            snprintf(what, sizeof(what),
                     "Burley %s scatters across pixels (%u changed) and reads the radiance mips "
                     "(%u pixels)",
                     variant.label, stats.changed, stats.mipPixels);
            // HalfRes는 픽셀이 ¼이다.
            const uint32 minimumChanged = BurleyMinimumChanged / (variant.halfRes ? 4u : 1u);
            ScatterCheck(
                stats.changed >= minimumChanged && stats.mipPixels >= BurleyMinimumMipPixels, what);
            snprintf(what, sizeof(what), "Burley %s compares separable pixels in mixed tiles (%u)",
                     variant.label, stats.separable);
            ScatterCheck(stats.separable >= BurleyMinimumSeparablePixels, what);
            if (!CheckBurleyHistoryFrames(rig, scene, gbufferA, bindings, variant, sssScaleX,
                                          result)) {
                return;
            }
        }

        BurleyResult* keep = !variant.profileIdCache ? &noCache
                             : !variant.mips         ? &withCache
                                                     : nullptr;
        if (keep != nullptr) {
            (void)keep->one.TryResize(result.one.Size());
            (void)keep->two.TryResize(result.two.Size());
            for (usize index = 0; index < result.one.Size(); ++index) {
                keep->one[index] = result.one[index];
                keep->two[index] = result.two[index];
            }
        }
    }

    // profile id cache 켬·끔: FullRes·passthrough 없음·mip 안 씀에서 bit 같다(32.9.3절).
    bool sameCache = !noCache.one.IsEmpty() && noCache.one.Size() == withCache.one.Size();
    for (usize index = 0; sameCache && index < noCache.one.Size(); ++index) {
        sameCache = noCache.one[index] == withCache.one[index] &&
                    noCache.two[index] == withCache.two[index];
    }

    ScatterCheck(sameCache, "Burley results are the same with and without the profile id cache");

    // 척도(독립 단언): 표본 64·mip 안 씀 FullRes의 위쪽 밝음·어두움 세로 경계(x = 48) 행 평균
    // 단면의 번짐 폭이 Burley CDF 99% 반경(픽셀)과 맞는다.
    BurleyVariant scaleVariant{"FullRes scale", false, true, false, 2.0f, BurleyScaleSamples};
    BurleyResult scaleResult(rig.allocator);
    if (!RunBurleyGraph(rig, scene, gbufferA, bindings, scaleVariant, sssScaleX, BurleyFrame{},
                        scaleResult)) {
        return;
    }

    const double albedo = scene.atlasTexels[render::SubsurfaceSurfaceAlbedoColumn].w;
    const double value = albedo - 0.33;
    const double scaling = 3.5 + 100.0 * value * value * value * value;
    const double radiusPixels =
        BurleyCdfRadius(dmfp / scaling, ScaleCdfQuantile) * pixelsPerMmScale * sssScaleX;
    double average[SceneSize.x] = {};
    for (int32 x = 0; x < SceneSize.x; ++x) {
        for (int32 y = ScaleFirstRow; y < ScaleEndRow; ++y) {
            average[x] += scaleResult.one[static_cast<usize>(y) * SceneSize.x + x].y;
        }

        average[x] /= static_cast<double>(ScaleEndRow - ScaleFirstRow);
    }

    const double bright = average[0];
    const double dark = average[SceneSize.x - 1];
    const double threshold = ScaleSpreadFraction * (bright - dark);
    double spread = 0.0;
    for (int32 x = 0; x < SceneSize.x; ++x) {
        const bool left = x < EdgeX;
        const double distance = left ? EdgeX - x - 0.5 : x - EdgeX + 0.5;
        if (math::Abs(average[x] - (left ? bright : dark)) > threshold) {
            spread = math::Max(spread, distance);
        }
    }

    char what[160];
    snprintf(what, sizeof(what), "Burley spread %.2f px matches the CDF %.0f%% radius %.2f px",
             spread, ScaleCdfQuantile * 100.0, radiusPixels);
    ScatterCheck(spread >= ScaleLowerRatio * radiusPixels - 1.0 &&
                     spread <= ScaleUpperRatio * radiusPixels + 1.0,
                 what);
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
        auto recombineOpened =
            separableOpened ? render::OpenSubsurfaceRecombine(allocator, *set, slots, rig.recombine)
                            : Result<void>::Failure(separableOpened.Error());
        auto burleyOpened = recombineOpened
                                ? render::OpenSubsurfaceBurley(allocator, *set, slots, rig.burley)
                                : Result<void>::Failure(recombineOpened.Error());
        if (!tilesOpened && tilesOpened.Error() == rocks::ErrorCode::NotFound) {
            printf(
                "  [NOT RUN] %s subsurface scatter: the engine shader set has no Deferred types\n",
                name);
            return scatterFailures;
        }

        ScatterCheck(separableOpened.IsOk() && recombineOpened.IsOk() && burleyOpened.IsOk(),
                     "the subsurface scatter shaders open");
        // FullRes는 고른 장면(번짐 폭 척도), HalfRes는 홀수 extent·깊이·opacity 경사
        // 장면이다(32.8.5절).
        ScatterScene scene(allocator);
        ScatterScene rampScene(allocator);
        ScatterCheck(BuildScene(scene, SceneSize, false) &&
                         BuildScene(rampScene, OddSceneSize, true),
                     "the synthetic subsurface scenes build");
        render::ViewConstants viewConstants{};
        viewConstants.invDeviceZToWorldZTransform = {0.0f, 0.0f, 1.0f, 0.0f};
        viewConstants.frameIndexMod8 = SceneFrameIndexMod8;
        viewConstants.stateFrameIndex = BurleyStateFrame;
        viewConstants.preExposure = 1.0f;
        render::ConstantBlock viewBlock(
            allocator, rocks::shader::ShaderParameterLayoutOf<render::ViewConstants>(),
            render::ConstantBlockLifetime::PerFrame);
        render::SharedConstantBindings bindings(slots);
        const bool bound =
            viewBlock.Initialize().IsOk() && viewBlock.SetStruct(viewConstants).IsOk() &&
            viewBlock.Commit(device).IsOk() && bindings.Bind("View", &viewBlock).IsOk();
        ScatterCheck(bound, "the subsurface scatter view constants are bound");
        if (recombineOpened && bound && !scene.texels.IsEmpty() && !rampScene.texels.IsEmpty()) {
            CheckScatter(rig, scene, bindings, false);
            CheckScatter(rig, rampScene, bindings, true);
            if (burleyOpened) {
                CheckBurley(rig, bindings);
            }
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

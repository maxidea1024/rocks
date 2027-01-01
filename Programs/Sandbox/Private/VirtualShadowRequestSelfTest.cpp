#include "VirtualShadowRequestSelfTest.h"
#include "VirtualShadowTestSettings.h"

#include "SandboxShaders.h"
#include "VirtualShadowRequestExpectation.h"

#include <Core/Containers/Array.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/RandomStream.h>
#include <Core/Math/Vector4.h>
#include <Core/Memory/FrameArena.h>
#include <Platform/PlatformMath.h>
#include <RenderBase/PipelineCache.h>
#include <RenderBase/RenderHandle.h>
#include <RenderBase/ShaderSet.h>
#include <RenderBase/SharedConstantBindings.h>
#include <RenderData/MaterialEnums.h>
#include <RenderGraph/GraphResourcePool.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/GBufferEncoding.h>
#include <Renderer/LightGrid.h>
#include <Renderer/LightGridGpu.h>
#include <Renderer/PolyteGpu.h>
#include <Renderer/RenderView.h>
#include <Renderer/RendererGpu.h>
#include <Renderer/SceneGpuFrame.h>
#include <Renderer/VirtualShadowScreen.h>
#include <Renderer/VirtualShadowDetail.h>
#include <Renderer/VirtualShadowMapList.h>
#include <Renderer/VirtualShadowPagesGpu.h>
#include <Renderer/VirtualShadowRequestGpu.h>
#include <Renderer/VirtualShadowSettings.h>
#include <RendererShaders/RendererShaderParameters.h>
#include <RendererShaders/RendererShaderParameters.shaderparams.h>
#include <Shared/VirtualShadowPageLayout.h>
#include <stdio.h>

namespace rocks::virtual_shadow_request_self_test {

using namespace render::virtual_shadow_layout;
using render::RenderLightKind;
using ::sandbox::VirtualShadowRequestExpectation;
using ::sandbox::VirtualShadowRequestLight;
using ::sandbox::VirtualShadowRequestPixel;

TraceScopeName FlagsCopyPass("SelfTest.VirtualShadowMarkedCells");

// view 사각형은 텍스처의 구석이 아니고 크기가 홀수다.
constexpr IntVec2 ViewMin(6, 3);
constexpr IntVec2 ViewSize(47, 35);
constexpr IntVec2 SceneExtent(56, 40);
constexpr uint32 ScenePixels = 56 * 40;
constexpr uint32 RequestStride = 2;
// 여러 겹 화소의 표지다(Deferred/GBufferShadingModel.rsh GBufferLayeredPixelBit).
constexpr uint32 LayeredPixelBit = 0x10;
constexpr uint32 PoolPages = render::VirtualShadowMinPages;
constexpr uint32 Rounds = 16;
constexpr uint32 MaxPageAge = 1000;
constexpr double OrthoFar = 20000.0;

// 광원의 차례다. light grid의 목록에서 Unlisted는 뺀다.
enum LightIndex : uint32 {
    Sun,
    WideSun,
    Bulb,
    Beam,
    Panel,
    // 광선 추적 그림자처럼 거친 페이지만 둔다.
    RayTraced,
    // 그림자 atlas를 쓰는 광원과 다른 채널만 비추는 광원이다.
    AtlasOnly,
    OtherChannel,
    Unlisted,
    LightCount
};
constexpr uint32 DirectionalCount = Bulb;
constexpr uint32 LocalCount = LightCount - DirectionalCount;

struct SceneTexels {
    float depth[ScenePixels] = {};
    float water[ScenePixels] = {};
    uint32 gbufferA[ScenePixels] = {};
    uint8 gbufferB[ScenePixels * 4] = {};
};

class RequestTest {
public:
    RequestTest(const char* name, graphics::Device& device, Allocator& allocator,
                render::ShaderSet& shaders) noexcept
        : name_(name), device_(device), allocator_(allocator), shaders_(shaders),
          handles_(allocator), pool_(allocator, device), arena_(allocator),
          cache_(allocator, device), retired_(allocator), maps_(allocator), pages_(allocator),
          viewBlock_(allocator, shader::ShaderParameterLayoutOf<render::ViewConstants>(),
                     render::ConstantBlockLifetime::PerFrame),
          bindings_(::sandbox::shaders::Host().SharedConstantSlots()), expected_(allocator),
          words_(allocator) {
    }

    bool Open() noexcept;
    void RunRound() noexcept;
    void Close() noexcept;

    bool Check(bool condition, const char* what) noexcept;

    uint32 Failures() const noexcept {
        return failures_;
    }

private:
    float Next(float low, float high) noexcept {
        return random_.NextFloatInRange(low, high);
    }

    Vec3d NextDirection() noexcept;
    render::RenderLightDesc NextLocalLight(RenderLightKind kind) noexcept;
    bool BuildView() noexcept;
    void BuildLights() noexcept;
    bool BuildMaps() noexcept;
    // 광선 장면이 준비되지 않은 프레임을 흉내 내는 판이다.
    bool IncludesCoarseOnly() const noexcept {
        return round_ % 4 == 1;
    }

    // 물이 있는 판이다. 있으면 물 표면을 반쯤 깔고, 그 절반쯤은 장면에 가려진다.
    bool HasWater() const noexcept {
        return round_ % 2 == 1;
    }

    float NextDepth() noexcept;
    void BuildScene() noexcept;
    VirtualShadowRequestPixel PixelAt(IntVec2 pixel, float depth) const noexcept;
    void Expect(const VirtualShadowRequestPixel& wanted) noexcept;
    void ExpectPixel(IntVec2 pixel, const render::GBufferTexels& texels, float depth) noexcept;
    void ExpectWater(IntVec2 pixel, float depth) noexcept;
    bool CommitView() noexcept;
    bool AddRequest(render::RenderGraph& graph,
                    const render::VirtualShadowPageBuffers& pages) noexcept;
    // 플래그 버퍼의 지금 내용을 새 버퍼에 복사한다.
    bool CopyFlags(render::RenderGraph& graph, render::GraphBuffer flags,
                   render::GraphBuffer& out) noexcept;
    bool Record() noexcept;
    bool ReadWords(render::RenderHandle handle, usize count) noexcept;
    void CheckDifference(const VirtualShadowRequestExpectation::Difference& difference,
                         const char* what) noexcept;
    void Compare() noexcept;
    void Retire(render::RenderHandle& handle) noexcept;
    void RetireAll() noexcept;

    const char* name_;
    graphics::Device& device_;
    Allocator& allocator_;
    render::ShaderSet& shaders_;
    render::RenderHandleTable handles_;
    render::GraphResourcePool pool_;
    FrameArena arena_;
    render::PipelineCache cache_;
    Array<render::RenderHandle> retired_;
    render::LightGridPipelines scans_;
    render::VirtualShadowMapList maps_;
    render::VirtualShadowPagesGpu pages_;
    render::VirtualShadowRequestShaders request_;
    render::ConstantBlock viewBlock_;
    render::SharedConstantBindings bindings_;
    VirtualShadowRequestExpectation expected_;
    RandomStream random_{5813};
    render::RenderView view_;
    VirtualShadowRequestLight lights_[LightCount];
    SceneTexels scene_;
    Array<uint32> words_;
    render::RenderHandle requests_;
    render::RenderHandle flags_;
    render::RenderHandle state_;
    render::VirtualShadowScreen screen_;
    bool copied_ = false;
    uint32 round_ = 0;
    uint32 failures_ = 0;
    // 모든 판의 합이다. 시험이 빈 채로 통과하지 않게 한다.
    uint32 pageTotal_ = 0;
    uint32 maskTotal_ = 0;
    uint32 orthographicRounds_ = 0;
    uint32 waterPixels_ = 0;
    uint32 hiddenWaterPixels_ = 0;
};

bool RequestTest::Check(bool condition, const char* what) noexcept {
    if (!condition) {
        ++failures_;
        printf("  [FAIL] %s virtual shadow requests, round %u: %s\n", name_, round_, what);
    }

    return condition;
}

bool RequestTest::Open() noexcept {
    return Check(render::PrepareLightGridPipelines(shaders_, cache_, scans_).IsOk(),
                 "the scan pipelines are created") &&
           Check(pages_.Open(shaders_).IsOk(), "the page shaders open") &&
           Check(render::OpenVirtualShadowRequest(allocator_, shaders_,
                                                  ::sandbox::shaders::Host().SharedConstantSlots(),
                                                  request_)
                     .IsOk(),
                 "the request shader opens") &&
           Check(viewBlock_.Initialize().IsOk() && bindings_.Bind("View", &viewBlock_).IsOk(),
                 "the view constants are bound");
}

Vec3d RequestTest::NextDirection() noexcept {
    for (;;) {
        const Vec3d candidate(Next(-1.0f, 1.0f), Next(-1.0f, 1.0f), Next(-1.0f, 1.0f));
        const double length = candidate.Length();
        if (length > 0.05 && length <= 1.0) {
            return candidate * (1.0 / length);
        }
    }
}

render::RenderLightDesc RequestTest::NextLocalLight(RenderLightKind kind) noexcept {
    render::RenderLightDesc light;
    light.kind = kind;
    light.position = view_.cameraLocation +
                     render::ViewForwardOf(view_) * static_cast<double>(Next(100.0f, 3000.0f)) +
                     NextDirection() * static_cast<double>(Next(0.0f, 1500.0f));
    light.attenuationRadius = Next(1000.0f, 6000.0f);
    light.direction = NextDirection();
    Vec3d side = Cross(light.direction, NextDirection());
    while (side.Length() < 0.05) {
        side = Cross(light.direction, NextDirection());
    }

    light.tangent = side * (1.0 / side.Length());
    light.sourceRadius = Next(0.0f, 60.0f);
    light.castShadows = true;
    light.transmission = random_.NextUInt32Below(2) == 0;
    if (kind == RenderLightKind::Spot) {
        light.cosOuterCone = Next(0.1f, 0.9f);
    } else if (kind == RenderLightKind::Rect) {
        light.sourceLength = Next(0.0f, 60.0f);
    }

    return light;
}

bool RequestTest::BuildView() noexcept {
    render::ViewDesc desc;
    desc.id = render::ViewId{SlotHandle{0, 1}};
    desc.cameraLocation = NextDirection() * static_cast<double>(Next(0.0f, 2.0e6f));
    desc.cameraRotation = Rotator<double>(Next(-80.0f, 80.0f), Next(-180.0f, 180.0f), 0.0);
    desc.renderSize = ViewSize;
    desc.bufferSize = SceneExtent;
    desc.viewRectMin = ViewMin;
    if (round_ % 3 == 0) {
        desc.projection = render::ViewProjection::Orthographic;
        desc.orthoWidth = Next(500.0f, 8000.0f);
        desc.orthoFarPlane = OrthoFar;
        ++orthographicRounds_;
    } else {
        desc.horizontalFov = Next(0.4f, 2.2f);
        desc.nearPlane = 10.0;
    }

    auto view = render::MakeRenderView(desc);
    if (!Check(view.IsOk(), "the view is made")) {
        return false;
    }

    view_ = view.Value();
    screen_ = render::VirtualShadowScreenOf(view_, sandbox::PlainVirtualShadowSettings());
    return true;
}

void RequestTest::BuildLights() noexcept {
    for (VirtualShadowRequestLight& light : lights_) {
        light = VirtualShadowRequestLight{};
    }

    for (uint32 index = 0; index < DirectionalCount; ++index) {
        render::RenderLightDesc& light = lights_[index].desc;
        light = NextLocalLight(RenderLightKind::Point);
        light.kind = RenderLightKind::Directional;
        // 방향광의 sourceRadius는 각반지름의 sin이다. 넓은 해는 받는 곳 mask를 쓰지 않는다.
        light.sourceRadius = index == Sun ? Next(0.0f, 0.02f) : 0.05f;
    }

    lights_[Bulb].desc = NextLocalLight(RenderLightKind::Point);
    lights_[Beam].desc = NextLocalLight(RenderLightKind::Spot);
    lights_[Panel].desc = NextLocalLight(RenderLightKind::Rect);
    lights_[RayTraced].desc = NextLocalLight(RenderLightKind::Point);
    lights_[AtlasOnly].desc = NextLocalLight(RenderLightKind::Spot);
    lights_[OtherChannel].desc = NextLocalLight(RenderLightKind::Spot);
    lights_[OtherChannel].desc.lightingChannels = 2;
    lights_[Unlisted].desc = NextLocalLight(RenderLightKind::Spot);
    for (uint32 index = 0; index < LightCount; ++index) {
        // 목록에 없는 광원은 목록이 넘친 판에만 읽는다.
        lights_[index].shadowed =
            index != AtlasOnly && index != OtherChannel && (index != Unlisted || round_ % 2 == 0);
    }
}

bool RequestTest::BuildMaps() noexcept {
    maps_.Begin(sandbox::PlainVirtualShadowSettings());
    bool ok = true;
    const auto finish = [&](uint32 index, Result<uint32> added, double bias) noexcept {
        ok = ok && added.IsOk();
        if (ok) {
            maps_.SetDetailBias(added.Value(), bias);
            lights_[index].firstMap = added.Value();
        }
    };
    for (uint32 index = DirectionalCount; index < LightCount; ++index) {
        if (index == AtlasOnly) {
            continue;
        }

        const render::RenderLightDesc& light = lights_[index].desc;
        const double bias = Next(-2.0f, 2.0f);
        const double finest = render::VirtualShadowFinestMip(view_, light, bias);
        const double distance = (light.position - view_.cameraLocation).Length();
        finish(index, maps_.AddLocalLight(index, light, finest, distance), bias);
        if (ok && index == RayTraced) {
            maps_.SetCoarseOnly(lights_[index].firstMap);
        }
    }

    for (uint32 index = 0; index < DirectionalCount; ++index) {
        const double setting = Next(-4.0f, 2.0f);
        const double screen = render::VirtualShadowScreenBias(view_);
        const double bias = view_.projection == render::ViewProjection::Orthographic
                                ? setting + screen
                                : render::VirtualShadowClipmapBias(setting, screen, 0.0);
        finish(index, maps_.AddClipmap(index, 0, 1, lights_[index].desc, view_.cameraLocation),
               bias);
    }

    ok = ok && maps_.Finish().IsOk();
    // 지금까지 firstMap에는 목록의 번호가 들어 있다.
    for (uint32 index = 0; ok && index < LightCount; ++index) {
        const uint32 light = lights_[index].firstMap;
        lights_[index].firstMap = index == AtlasOnly ? 0 : maps_.FirstMap(light);
        lights_[index].firstReadMap = index == AtlasOnly ? 0 : maps_.FirstReadMap(light);
    }

    return Check(ok, "the map list is built");
}

// 화면의 자리와 깊이에서 정해지는 값이다. 법선과 모델은 부르는 쪽이 채운다.
VirtualShadowRequestPixel RequestTest::PixelAt(IntVec2 pixel, float depth) const noexcept {
    // GPU가 읽는 값에서 double로 되돌린다.
    const double x = (pixel.x + 0.5) / ViewSize.x * 2.0 - 1.0;
    const double y = 1.0 - (pixel.y + 0.5) / ViewSize.y * 2.0;
    const Vec4d point =
        view_.clipToTranslatedWorld.TransformVector4(Vec4d(x, y, static_cast<double>(depth), 1.0));
    VirtualShadowRequestPixel wanted;
    wanted.position = Vec3d(point.x, point.y, point.z) * (1.0 / point.w);
    wanted.pixelSize =
        render::VirtualShadowPixelSize(view_, Dot(wanted.position, render::ViewForwardOf(view_)));
    const IntVec2 thread(pixel.x / static_cast<int32>(RequestStride),
                         pixel.y / static_cast<int32>(RequestStride));
    wanted.representative = pixel.x % static_cast<int32>(RequestStride) == 0 &&
                            pixel.y % static_cast<int32>(RequestStride) == 0;
    wanted.side = Vec2d((thread.x & 1) * 2.0 - 1.0, (thread.y & 1) * 2.0 - 1.0);
    return wanted;
}

void RequestTest::Expect(const VirtualShadowRequestPixel& wanted) noexcept {
    for (const VirtualShadowRequestLight& light : lights_) {
        expected_.Add(wanted, light);
    }
}

void RequestTest::ExpectPixel(IntVec2 pixel, const render::GBufferTexels& texels,
                              float depth) noexcept {
    const auto channel = [&texels](uint32 shift) noexcept {
        return ((texels.a >> shift) & 1023u) / 1023.0 * 2.0 - 1.0;
    };
    const Vec3d normal(channel(0), channel(10), channel(20));
    VirtualShadowRequestPixel wanted = PixelAt(pixel, depth);
    wanted.normal = normal * (1.0 / normal.Length());
    wanted.shadingModel = texels.b[3] & render::GBufferShadingModelMask;
    wanted.layered = (texels.b[3] & LayeredPixelBit) != 0;
    Expect(wanted);
}

void RequestTest::ExpectWater(IntVec2 pixel, float depth) noexcept {
    VirtualShadowRequestPixel wanted = PixelAt(pixel, depth);
    wanted.normal = Vec3d(0.0, 0.0, 1.0);
    wanted.shadingModel = static_cast<uint32>(ShadingModel::SingleLayerWater);
    wanted.water = true;
    Expect(wanted);
}

// 멀수록 드물지 않게 거리를 로그로 고른 깊이다.
float RequestTest::NextDepth() noexcept {
    const double distance =
        platform::PlatformMath::Pow(2.0, static_cast<double>(Next(3.4f, 14.2f)));
    return static_cast<float>(view_.projection == render::ViewProjection::Orthographic
                                  ? 1.0 - distance / OrthoFar
                                  : view_.nearPlane / distance);
}

void RequestTest::BuildScene() noexcept {
    constexpr ShadingModel Models[] = {
        ShadingModel::DefaultLit, ShadingModel::DefaultLit,        ShadingModel::DefaultLit,
        ShadingModel::Cloth,      ShadingModel::SubsurfaceProfile, ShadingModel::Subsurface,
        ShadingModel::ClearCoat,  ShadingModel::TwoSidedFoliage,   ShadingModel::Unlit};
    scene_ = SceneTexels{};
    for (int32 y = 0; y < SceneExtent.y; ++y) {
        for (int32 x = 0; x < SceneExtent.x; ++x) {
            const IntVec2 pixel(x - ViewMin.x, y - ViewMin.y);
            const usize index = static_cast<usize>(y * SceneExtent.x + x);
            const bool sky = random_.NextUInt32Below(12) == 0;
            const float depth = sky ? 0.0f : NextDepth();
            // 물이 없는 판에도 물의 깊이를 채운다. 그 텍스처는 묶지 않는다.
            const float water = random_.NextUInt32Below(2) == 0 ? 0.0f : NextDepth();
            const Vec3d normal = NextDirection();
            render::GBufferSurface surface;
            surface.normal = Vec3(static_cast<float>(normal.x), static_cast<float>(normal.y),
                                  static_cast<float>(normal.z));
            surface.shadingModel = static_cast<uint32>(Models[random_.NextUInt32Below(9)]);
            render::GBufferTexels texels = render::EncodeGBuffer(surface, {});
            if (random_.NextUInt32Below(8) == 0) {
                texels.b[3] |= static_cast<uint8>(LayeredPixelBit);
            }

            scene_.depth[index] = depth;
            scene_.water[index] = water;
            scene_.gbufferA[index] = texels.a;
            for (uint32 channel = 0; channel < 4; ++channel) {
                scene_.gbufferB[index * 4 + channel] = texels.b[channel];
            }

            // 사각형 밖도 채워, 셰이더가 다른 화소를 읽으면 드러나게 한다.
            const bool inside =
                pixel.x >= 0 && pixel.y >= 0 && pixel.x < ViewSize.x && pixel.y < ViewSize.y;
            if (inside && !sky) {
                ExpectPixel(pixel, texels, depth);
            }

            // 하늘과 빛을 받지 않는 화소 위의 물도 요청한다.
            if (inside && HasWater() && water > 0.0f) {
                const bool hidden = water < depth;
                waterPixels_ += hidden ? 0u : 1u;
                hiddenWaterPixels_ += hidden ? 1u : 0u;
                if (!hidden) {
                    ExpectWater(pixel, water);
                }
            }
        }
    }
}

bool RequestTest::CommitView() noexcept {
    render::ViewConstants constants{};
    render::FillViewConstants(view_, view_, round_, constants);
    constants.forwardLightCounts.x = DirectionalCount;
    constants.forwardLightCounts.y = LocalCount;
    constants.forwardLightCounts.z = 64;
    constants.lightGridSize.x = 1;
    constants.lightGridSize.y = 1;
    constants.lightGridSize.z = 1;
    constants.reflectionCaptureParameters.y = 0;
    return Check(viewBlock_.SetStruct(constants).IsOk() && viewBlock_.Commit(device_).IsOk(),
                 "the view constants are committed");
}

template <typename T>
Result<render::GraphBufferView> UploadTable(render::RenderGraph& graph, Span<const T> values,
                                            graphics::PixelFormat format,
                                            const char* name) noexcept {
    graphics::BufferDesc desc;
    desc.size = values.Size() * sizeof(T);
    desc.usage = graphics::BufferUsage::ShaderRead;
    auto buffer = graph.CreateBuffer(desc, name);
    if (!buffer) {
        return Result<render::GraphBufferView>::Failure(buffer.Error());
    }

    const Span<const uint8> bytes(reinterpret_cast<const uint8*>(values.Data()), desc.size);
    if (auto uploaded = graph.UploadBuffer(buffer.Value(), bytes); !uploaded) {
        return Result<render::GraphBufferView>::Failure(uploaded.Error());
    }

    graphics::BufferViewDesc view;
    view.format = format;
    return graph.CreateBufferView(buffer.Value(), view);
}

Result<render::GraphTexture> UploadScene(render::RenderGraph& graph, graphics::PixelFormat format,
                                         const void* texels, const char* name) noexcept {
    graphics::TextureDesc desc;
    desc.width = static_cast<uint32>(SceneExtent.x);
    desc.height = static_cast<uint32>(SceneExtent.y);
    desc.format = format;
    desc.usage = graphics::TextureUsage::Sampled;
    auto texture = graph.CreateTexture(desc, name);
    if (!texture) {
        return texture;
    }

    // 세 형식이 모두 화소마다 4 byte다.
    const Span<const uint8> bytes(static_cast<const uint8*>(texels),
                                  usize{ScenePixels} * sizeof(uint32));
    if (auto uploaded = graph.UploadTexture(texture.Value(), 0, bytes); !uploaded) {
        return Result<render::GraphTexture>::Failure(uploaded.Error());
    }

    return texture;
}

bool RequestTest::AddRequest(render::RenderGraph& graph,
                             const render::VirtualShadowPageBuffers& pages) noexcept {
    shader::ShaderFloat4 lightData[LightCount * render::ForwardLightFloat4Count];
    for (uint32 index = 0; index < LightCount; ++index) {
        shader::ShaderFloat4* const cells = lightData + index * render::ForwardLightFloat4Count;
        render::PackForwardLightData(lights_[index].desc, view_.cameraLocation, cells, true);
        // atlas를 쓰는 광원의 칸은 view의 수다.
        cells[render::ForwardLightShadowRow].y =
            index == AtlasOnly
                ? 1.0f
                : render::ForwardLightVirtualShadowValue(lights_[index].firstReadMap);
    }

    // 셀 하나의 머리(시작, 수)와 목록이다. 짝수 판은 목록이 넘친 셀이라 모든 local 광원을 읽는다.
    constexpr uint32 Overflow = 0x80000000u;
    uint32 grid[2 + LocalCount] = {0, round_ % 2 == 0 ? Overflow : LocalCount - 1};
    for (uint32 index = 0; index < LocalCount; ++index) {
        grid[2 + index] = index;
    }

    static_assert(Unlisted == LightCount - 1, "the list leaves out the last light");
    auto lights = UploadTable(
        graph,
        Span<const shader::ShaderFloat4>(lightData, sizeof(lightData) / sizeof(lightData[0])),
        graphics::PixelFormat::RGBA32Float, "RequestTestLights");
    auto lightGrid = UploadTable(graph, Span<const uint32>(grid, 2 + LocalCount),
                                 graphics::PixelFormat::R32Uint, "RequestTestLightGrid");
    auto depth =
        UploadScene(graph, graphics::PixelFormat::R32Float, scene_.depth, "RequestTestDepth");
    auto gbufferA =
        UploadScene(graph, render::RendererGBufferAFormat, scene_.gbufferA, "RequestTestGBufferA");
    auto gbufferB =
        UploadScene(graph, render::RendererGBufferBFormat, scene_.gbufferB, "RequestTestGBufferB");
    auto water =
        UploadScene(graph, graphics::PixelFormat::R32Float, scene_.water, "RequestTestWater");
    if (!lights || !lightGrid || !depth || !gbufferA || !gbufferB || !water) {
        return false;
    }

    render::VirtualShadowRequestInputs inputs;
    inputs.pages = pages;
    inputs.bindings = &bindings_;
    inputs.lightData = lights.Value();
    inputs.lightGrid = lightGrid.Value();
    inputs.depth = depth.Value();
    inputs.gbufferA = gbufferA.Value();
    inputs.gbufferB = gbufferB.Value();
    inputs.waterDepth = HasWater() ? water.Value() : render::GraphTexture{};
    inputs.renderSize = ViewSize;
    inputs.includeCoarseOnly = IncludesCoarseOnly();
    return render::AddVirtualShadowRequestPass(graph, cache_, shaders_, request_, inputs).IsOk();
}

bool RequestTest::CopyFlags(render::RenderGraph& graph, render::GraphBuffer flags,
                            render::GraphBuffer& out) noexcept {
    graphics::BufferDesc desc;
    desc.size = usize{maps_.FlagWords()} * sizeof(uint32);
    desc.usage = graphics::BufferUsage::ShaderRead;
    auto copy = graph.CreateBuffer(desc, "SelfTest.MarkedCells");
    if (!copy) {
        return false;
    }

    out = copy.Value();
    const render::GraphBuffer target = out;
    const uint64 bytes = desc.size;
    copied_ = false;
    bool* const copied = &copied_;
    render::GraphPassAccesses accesses(graph);
    accesses.Buffer(flags, graphics::ResourceAccess::CopySource)
        .Buffer(target, graphics::ResourceAccess::CopyDestination);
    return graph
        .AddPass(FlagsCopyPass, render::GraphPassKind::Copy, render::GraphPassFlags::None, accesses,
                 [flags, target, bytes, copied](render::GraphPassContext& pass) noexcept {
                     *copied = pass.Commands()
                                   .CopyBuffer(pass.Buffer(target), 0, pass.Buffer(flags), 0, bytes)
                                   .IsOk();
                 })
        .IsOk();
}

bool RequestTest::Record() noexcept {
    render::RenderGraphDesc graphDesc;
    graphDesc.device = &device_;
    graphDesc.handles = &handles_;
    graphDesc.pool = &pool_;
    graphDesc.arena = &arena_;
    graphDesc.frame = round_;
    render::RenderGraph graph(graphDesc);
    const render::SceneGpuFrame frame{device_, handles_, graph, cache_, shaders_, retired_, round_};
    pages_.RequestReadback(frame);
    render::VirtualShadowPagesInputs inputs;
    inputs.maps = &maps_;
    inputs.viewCount = 1;
    inputs.poolPages = PoolPages;
    inputs.maxPageAge = MaxPageAge;
    inputs.frame = round_;
    inputs.scans = &scans_;
    if (!Check(pages_.BeginFrame(frame, inputs).IsOk(), "the frame begins")) {
        return false;
    }

    auto buffers = pages_.BeginView(frame, 0, screen_);
    if (!Check(buffers.IsOk(), "the view begins") ||
        !Check(AddRequest(graph, buffers.Value()), "the request pass is added")) {
        return false;
    }

    const auto exportBuffer = [&graph](render::GraphBuffer buffer,
                                       render::RenderHandle& out) noexcept {
        auto exported = graph.ExportBuffer(buffer, graphics::ResourceAccess::CopySource);
        out = exported ? exported.Value() : render::RenderHandle{};
        return exported.IsOk();
    };
    // FinishView는 없는 페이지의 칸을 성긴 맵으로 옮긴다. 화소가 켠 칸만 보도록 먼저 복사해 둔다.
    render::GraphBuffer marked;
    const bool ended = CopyFlags(graph, buffers.Value().flags, marked) &&
                       pages_.FinishView(frame, {}, {}).IsOk() &&
                       exportBuffer(buffers.Value().requests, requests_) &&
                       exportBuffer(marked, flags_) && exportBuffer(pages_.State(), state_) &&
                       pages_.EndFrame(frame).IsOk();
    if (!Check(ended, "the page passes are recorded")) {
        return false;
    }

    const auto executed = graph.Execute();
    if (!executed) {
        printf("    graph error: %.*s\n", static_cast<int>(graph.LastError().ByteCount()),
               graph.LastError().Data());
    }

    return Check(executed.IsOk() && device_.WaitIdle().IsOk(), "the graph executes") &&
           Check(copied_, "the marked cells are copied");
}

bool RequestTest::ReadWords(render::RenderHandle handle, usize count) noexcept {
    auto buffer = handles_.Buffer(handle);
    return Check(buffer.IsOk() && words_.TryResize(count).IsOk() &&
                     device_
                         .ReadBuffer(buffer.Value(), 0,
                                     Span<uint8>(reinterpret_cast<uint8*>(words_.Data()),
                                                 count * sizeof(uint32)))
                         .IsOk(),
                 "a result reads back");
}

void RequestTest::CheckDifference(const VirtualShadowRequestExpectation::Difference& difference,
                                  const char* what) noexcept {
    // 어느 쪽이어도 되는 것이 많으면 시험이 틀린 요청을 놓친다.
    constexpr uint32 UncertainShare = 10;
    const bool same = difference.missing == 0 && difference.unexpected == 0 &&
                      difference.uncertain * UncertainShare <= difference.marked;
    if (!same) {
        printf("    %u marked, %u missing, %u unexpected, %u uncertain\n", difference.marked,
               difference.missing, difference.unexpected, difference.uncertain);
    }

    (void)Check(same, what);
}

void RequestTest::Compare() noexcept {
    if (!ReadWords(requests_, expected_.Cells())) {
        return;
    }

    const VirtualShadowRequestExpectation::Difference pages =
        expected_.CompareRequests(words_.View());
    CheckDifference(pages, "the requested pages match the pixels");
    pageTotal_ += pages.marked;
    if (ReadWords(flags_, maps_.FlagWords())) {
        const VirtualShadowRequestExpectation::Difference mask =
            expected_.CompareMask(words_.View());
        CheckDifference(mask, "the receiver mask matches the pixels");
        maskTotal_ += mask.marked;
    }

    // 지난 페이지를 옮길 수 없는 목록이므로 요청이 모두 새 요청이다.
    if (ReadWords(state_, VirtualShadowStateWords)) {
        const uint32 wanted = words_[VirtualShadowStateNew];
        const uint32 failed = words_[VirtualShadowStateFailed];
        const uint32 overflow = pages.marked > PoolPages ? pages.marked - PoolPages : 0;
        if (wanted != pages.marked || failed != overflow) {
            printf("    %u new requests and %u failures for %u marked pages\n", wanted, failed,
                   pages.marked);
        }

        (void)Check(wanted == pages.marked && failed == overflow,
                    "each requested page asks the pool once");
    }
}

void RequestTest::RunRound() noexcept {
    ++round_;
    pages_.Collect(device_);
    bool ok = BuildView();
    if (ok) {
        BuildLights();
        // 앞의 목록은 GPU가 보지 못한다. 그래서 지난 판의 페이지가 하나도 남지 않는다.
        ok = BuildMaps() && BuildMaps();
    }

    ok = ok && Check(expected_.Begin(maps_, screen_, IncludesCoarseOnly()).IsOk(),
                     "the expected requests allocate");
    if (ok) {
        BuildScene();
        if (CommitView() && Record()) {
            Compare();
        }
    }

    Retire(requests_);
    Retire(flags_);
    Retire(state_);
    RetireAll();
    (void)Check(arena_.Reset().IsOk(), "the arena resets");
}

void RequestTest::Retire(render::RenderHandle& handle) noexcept {
    if (!handle.IsNull()) {
        (void)Check(retired_.TryPushBack(handle).IsOk(), "the handle is retired");
        handle = render::RenderHandle{};
    }
}

void RequestTest::RetireAll() noexcept {
    for (const render::RenderHandle handle : retired_) {
        auto begun = handles_.BeginRetire(handle);
        if (begun) {
            render::ReleaseRetiredResource(device_, handle, begun.Value());
            (void)handles_.Remove(handle);
        }
    }

    retired_.Clear();
}

void RequestTest::Close() noexcept {
    (void)Check(pageTotal_ > Rounds * 100 && maskTotal_ > Rounds * 1000 && orthographicRounds_ > 0,
                "the scenes request enough pages");
    (void)Check(waterPixels_ > Rounds * 20 && hiddenWaterPixels_ > Rounds * 10,
                "the scenes have visible and hidden water");
    (void)Check(device_.WaitIdle().IsOk(), "the device finishes the frames");
    pages_.Release(device_, retired_);
    RetireAll();
    (void)Check(handles_.Count() == 0, "the handle table is empty at the end");
    printf("    %u pages and %u mask cells were requested in %u rounds\n", pageTotal_, maskTotal_,
           round_);
}

uint32 RunChecks(const char* name, graphics::Device& device, Allocator& allocator) noexcept {
    // 셰이더가 같은 장치에서만 컴파일된다(VirtualShadowShaderTypeDescs.h).
    if (!render::PolyteCapsOf(device).supported) {
        printf("  [NOT RUN] %s virtual shadow requests: the device has no virtual shadows\n", name);
        return 0;
    }

    render::ShaderSet* const set = ::sandbox::shaders::ActiveSet();
    if (set == nullptr) {
        printf("  [FAIL] %s virtual shadow requests: the engine shader set is not ready\n", name);
        return 1;
    }

    const uint64 validationBefore = device.ValidationErrorCount();
    RequestTest test(name, device, allocator, *set);
    if (test.Open()) {
        for (uint32 round = 0; round < Rounds; ++round) {
            test.RunRound();
        }

        test.Close();
    }

    (void)test.Check(device.ValidationErrorCount() == validationBefore, "no validation errors");
    return test.Failures();
}

} // namespace rocks::virtual_shadow_request_self_test

namespace sandbox {

rocks::uint32 RunVirtualShadowRequestChecks(const char* name, rocks::graphics::Device& device,
                                            rocks::Allocator& allocator) noexcept {
    return rocks::virtual_shadow_request_self_test::RunChecks(name, device, allocator);
}

} // namespace sandbox

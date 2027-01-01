#include "ScreenRenderer.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Graphics/ShaderBindings.h>
#include <RenderBase/FullscreenPass.h>
#include <RenderBase/PipelineCreationFrame.h>
#include <RenderBase/PipelineStatePresets.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/DisplayOutput.h>
#include <Renderer/PolyteGpu.h>

namespace sandbox::screen {

namespace {

inline constexpr LogCategory LogSandboxScreen{"Sandbox.Screen"};

// 장면 색·깊이 형식이다(18.5절 1항).
constexpr graphics::PixelFormat SceneColorFormat = graphics::PixelFormat::RGBA16Float;
constexpr graphics::PixelFormat SceneDepthFormat = graphics::PixelFormat::D32Float;
// 장면이 스왑체인에 그리는 view 형식이다(선형 값 — 장치가 부호화한다).
constexpr graphics::PixelFormat OutputFormat = graphics::PixelFormat::RGBA8UnormSrgb;
// UI가 스왑체인에 그리는 형식이자 capture 텍스처 형식이다. UI는 부호화된 값끼리 섞으므로(UE Slate —
// UiToolkit 53.8절) 백버퍼를 byte 그대로 본다.
constexpr graphics::PixelFormat UiOutputFormat = graphics::PixelFormat::RGBA8Unorm;
constexpr usize OutputBytesPerPixel = 4;

// 메시 파이프라인 번호다.
constexpr uint32 BackFaceMesh = 0;
constexpr uint32 FrontFaceMesh = 1;

TraceScopeName BasePassName("Sandbox.BasePass");
TraceScopeName TonemapName("Sandbox.Tonemap");
TraceScopeName ScreenCaptureName("Sandbox.ScreenCapture");
TraceScopeName InspectorName("Sandbox.TextureInspector");

// 차원·성분 계열마다 셰이더 타입·텍스처 이름·대체 텍스처 모양이다(InspectorKindCount 칸).
struct InspectorKind {
    graphics::TextureDimension dimension;
    InspectorComponent component;
    shader::ShaderTypeName type;
    const char* texture;
    shader::ShaderResourceShape shape;
};

constexpr InspectorKind InspectorKinds[InspectorKindCount] = {
    {graphics::TextureDimension::Texture2D, InspectorComponent::Float,
     render::TextureInspector2DPixelType, render::TextureInspector2DSourceName,
     shader::ShaderResourceShape::Texture2D},
    {graphics::TextureDimension::Texture2DArray, InspectorComponent::Float,
     render::TextureInspector2DArrayPixelType, render::TextureInspector2DArraySourceName,
     shader::ShaderResourceShape::Texture2DArray},
    {graphics::TextureDimension::TextureCube, InspectorComponent::Float,
     render::TextureInspectorCubePixelType, render::TextureInspectorCubeSourceName,
     shader::ShaderResourceShape::TextureCube},
    {graphics::TextureDimension::TextureCubeArray, InspectorComponent::Float,
     render::TextureInspectorCubeArrayPixelType, render::TextureInspectorCubeArraySourceName,
     shader::ShaderResourceShape::TextureCubeArray},
    {graphics::TextureDimension::Texture3D, InspectorComponent::Float,
     render::TextureInspectorVolumePixelType, render::TextureInspectorVolumeSourceName,
     shader::ShaderResourceShape::Texture3D},
    {graphics::TextureDimension::Texture2D, InspectorComponent::Uint,
     render::TextureInspector2DUintPixelType, render::TextureInspector2DUintSourceName,
     shader::ShaderResourceShape::Texture2D},
    {graphics::TextureDimension::Texture2DArray, InspectorComponent::Uint,
     render::TextureInspector2DArrayUintPixelType, render::TextureInspector2DArrayUintSourceName,
     shader::ShaderResourceShape::Texture2DArray},
    {graphics::TextureDimension::Texture3D, InspectorComponent::Uint,
     render::TextureInspectorVolumeUintPixelType, render::TextureInspectorVolumeUintSourceName,
     shader::ShaderResourceShape::Texture3D},
    {graphics::TextureDimension::Texture2D, InspectorComponent::Int,
     render::TextureInspector2DIntPixelType, render::TextureInspector2DIntSourceName,
     shader::ShaderResourceShape::Texture2D},
    {graphics::TextureDimension::Texture2DArray, InspectorComponent::Int,
     render::TextureInspector2DArrayIntPixelType, render::TextureInspector2DArrayIntSourceName,
     shader::ShaderResourceShape::Texture2DArray},
    {graphics::TextureDimension::Texture3D, InspectorComponent::Int,
     render::TextureInspectorVolumeIntPixelType, render::TextureInspectorVolumeIntSourceName,
     shader::ShaderResourceShape::Texture3D}};

// 2D float 칸이다(CPU Availability·대체 없음의 검정 표시).
constexpr uint32 InspectorKind2D = 0;
constexpr uint32 NoInspectorKind = InspectorKindCount;

uint32 FindInspectorKind(graphics::TextureDimension dimension,
                         InspectorComponent component) noexcept {
    for (uint32 index = 0; index < InspectorKindCount; ++index) {
        if (InspectorKinds[index].dimension == dimension &&
            InspectorKinds[index].component == component) {
            return index;
        }
    }

    return NoInspectorKind;
}

shader::ShaderComponentType ShaderComponentOf(InspectorComponent component) noexcept {
    switch (component) {
    case InspectorComponent::Float:
        return shader::ShaderComponentType::Float;
    case InspectorComponent::Uint:
        return shader::ShaderComponentType::Uint;
    case InspectorComponent::Int:
        return shader::ShaderComponentType::Int;
    }

    return shader::ShaderComponentType::Float;
}

// lane이 장치 handle로 푼 그리기 항목이다(그 프레임 arena에 둔다).
struct ResolvedItem {
    render::BuiltinMeshConstants constants;
    graphics::PipelineHandle pipeline;
    graphics::TextureHandle texture;
    const render::BuiltinMeshBuffers* mesh = nullptr;
};

Span<const uint8> Bytes(const void* data, usize size) noexcept {
    return Span<const uint8>(static_cast<const uint8*>(data), size);
}

// 렌더러 기술이다. 시작 설정(light grid·primitive alpha holdout·반사 capture 크기)은 호스트가
// 준다(Renderer 53.1절 FU1).
render::RendererDesc MakeRendererDesc(WorkerScheduler& scheduler,
                                      const render::RendererStartupSettings& startup) noexcept {
    render::RendererDesc desc{&scheduler, ScreenFrameSlots};
    render::RendererGpuDesc gpuDesc;
    render::ApplyRendererStartupSettings(startup, desc, gpuDesc);
    return desc;
}

// 렌더러 GPU desc다: 머티리얼 noise 시스템 텍스처는 내장 팩에서 온다(Renderer 21.13절 — 팩은
// resources가 갖고 렌더러보다 먼저 생기고 늦게 사라진다).
render::RendererGpuDesc
MakeRendererGpuDesc(render::EngineRenderResources& resources,
                    const render::RendererStartupSettings& startup,
                    const render::TemporalUpscalerRegistry* upscalers,
                    const render::PathTracingDenoiserRegistry* denoisers) noexcept {
    render::RendererDesc rendererDesc;
    render::RendererGpuDesc desc;
    render::ApplyRendererStartupSettings(startup, rendererDesc, desc);
    desc.builtinResources = &resources.Builtins();
    desc.temporalUpscalers = upscalers;
    desc.pathTracingDenoisers = denoisers;
    return desc;
}

} // namespace

ScreenRenderer::ScreenRenderer(Allocator& allocator, const render::EngineShaderHost& host,
                               const render::RendererStartupSettings& startup,
                               const render::TemporalUpscalerRegistry* upscalers,
                               const render::PathTracingDenoiserRegistry* denoisers) noexcept
    : allocator_(allocator), host_(host), resources_(allocator), ui_(allocator),
      gpuTimes_(allocator), captured_(allocator), generatedPixels_(allocator),
      scheduler_(allocator),
      scenes_(allocator, MakeRendererDesc(scheduler_, startup),
              MakeRendererGpuDesc(resources_, startup, upscalers, denoisers)),
      sceneRetired_(allocator), sceneOutputs_(allocator), generation_(allocator) {
    // capture 자리는 미리 만든다(lane이 자리를 늘리지 않는다 — 할당 실패면 자리가 적을 뿐이다).
    if (captured_.TryReserve(MaxCaptureSlots)) {
        for (uint32 slot = 0; slot < MaxCaptureSlots; ++slot) {
            (void)captured_.TryPushBack(Array<uint8>(allocator));
        }
    }
}

uint32 InspectorLayerCount(const InspectorTexture& texture, uint32 mip) noexcept {
    switch (texture.dimension) {
    case graphics::TextureDimension::Texture2DArray:
    case graphics::TextureDimension::TextureCubeArray:
        return texture.layers;
    case graphics::TextureDimension::Texture3D:
        return graphics::MipExtent(texture.depth, mip);
    default:
        return 1;
    }
}

ScreenRenderer::~ScreenRenderer() noexcept = default;

namespace {

// 화면에 나올 view의 표시 색 형식이다. 화면 view가 없으면 SDR이다.
graphics::PixelFormat ViewOutputFormat(const ScreenPacket& packet) noexcept {
    for (const render::RendererFramePacket& scene : packet.scenes) {
        for (const render::ViewDesc& view : scene.views) {
            if (view.outputTarget.IsNull()) {
                return render::DisplayOutputFormat(view.displayOutput);
            }
        }
    }

    return OutputFormat;
}

// layout의 PS 텍스처 slot이다(없으면 SetTexture가 무시하는 범위 밖 slot).
uint32 TextureSlotOf(const shader::ShaderBindingLayout* layout, StringView name) noexcept {
    auto slot = layout != nullptr ? graphics::FindTextureSlot(*layout, name)
                                  : Result<uint32>::Failure(ErrorCode::NotFound);
    return slot ? slot.Value() : graphics::MaxResourceSlots;
}

} // namespace

void ScreenTarget::Declare(render::GraphPassAccesses& accesses,
                           const graphics::ClearColor& clear) const noexcept {
    if (IsLayer()) {
        accesses.RenderTarget(layer, render::GraphLoadAction::Clear, clear);
    } else {
        accesses.SwapChainTarget(swapChain, render::GraphLoadAction::Clear, clear);
    }
}

Result<void> ScreenRenderer::PrepareRequests() noexcept {
    render::ShaderSet* set = resources_.Shaders();
    const render::BuiltinShaderEntries& entries = resources_.Builtins().ShaderEntries();
    for (uint32 index = 0; index < 2; ++index) {
        render::GraphicsPipelineRequest& request = meshRequests_[index];
        request.set = set;
        request.vertexEntry = entries.meshVertex;
        request.pixelEntry = entries.meshPixel;
        request.state.layout = render::BuiltinVertexLayout();
        request.state.colorFormats[0] = SceneColorFormat;
        request.state.depthFormat = SceneDepthFormat;
        request.state.raster =
            index == BackFaceMesh ? render::BackFaceCull() : render::FrontFaceCull();
        request.state.depthStencil = render::DepthReadWrite();
        request.state.drawConstantBytes = sizeof(render::BuiltinMeshConstants);
    }

    meshTextureSlot_ =
        TextureSlotOf(set->BindingLayout(entries.meshPixel), render::BuiltinMeshAlbedoName);

    auto tonemap = set->FindEntry(render::TonemapPixelType.hash);
    if (!tonemap) {
        return Result<void>::Failure(tonemap.Error());
    }

    auto request = render::FullscreenPipelineRequest(*set, tonemap.Value(), OutputFormat);
    if (!request) {
        return Result<void>::Failure(request.Error());
    }

    tonemapRequest_ = request.Value();
    tonemapTextureSlot_ =
        TextureSlotOf(set->BindingLayout(tonemap.Value()), render::TonemapSceneColorName);
    tonemapRequest_.state.drawConstantBytes = sizeof(render::TonemapConstants);
    for (uint32 view = 0; view < InspectorKindCount; ++view) {
        auto entry = set->FindEntry(InspectorKinds[view].type.hash);
        if (!entry) {
            return Result<void>::Failure(entry.Error());
        }

        auto inspector = render::FullscreenPipelineRequest(*set, entry.Value(), OutputFormat);
        if (!inspector) {
            return Result<void>::Failure(inspector.Error());
        }

        inspectorRequests_[view] = inspector.Value();
        inspectorTextureSlots_[view] =
            TextureSlotOf(set->BindingLayout(entry.Value()), InspectorKinds[view].texture);
        inspectorRequests_[view].state.drawConstantBytes =
            sizeof(render::TextureInspectorConstants);
    }

    return Result<void>::Success();
}

Result<void> ScreenRenderer::OnLaneStart(render::RenderLaneContext& context) noexcept {
    graphics::Device& device = context.Device();
    // 시작 순서(5.5절·18.5절 9항): 엔진 셰이더 집합·내장 자원 팩 → 렌더러 자원 → UI 렌더러. 창
    // 스왑체인은 이 뒤 게임 lane의 UI 창 표면 작업이 만든다.
    if (auto opened = resources_.Open(device, host_); !opened) {
        return opened;
    }

    opened_ = true;
    auto cache = UniquePtr<render::PipelineCache>::TryMake(allocator_, allocator_, device);
    if (!cache) {
        return Result<void>::Failure(cache.Error());
    }

    cache_ = Move(cache.Value());
    auto pool = UniquePtr<render::GraphResourcePool>::TryMake(allocator_, allocator_, device);
    if (!pool) {
        return Result<void>::Failure(pool.Error());
    }

    pool_ = Move(pool.Value());
    if (auto prepared = PrepareRequests(); !prepared) {
        return prepared;
    }

    // Renderer 장면 도우미(RS0b4d — Project 머티리얼 집합이 있으면 base pass)다. 열지 못하면 내장
    // 장면만 그린다(원인 Warning).
    // 머티리얼 묶음 공급 상태는 호스트 공급자에 묻는다(MaterialSystem 11.6절 MDS-3 세부).
    render::RendererGpuMaterialHooks hooks;
    hooks.provider = resources_.Provider();
    if (auto scenes = scenes_.Open(device, context.Handles(), *resources_.Shaders(),
                                   resources_.ProjectShaders(), host_.SharedConstantSlots(), hooks);
        !scenes) {
        Log::Warning(LogSandboxScreen,
                     "Renderer scenes are not available; the built-in scene is drawn: {Error}",
                     ErrorCodeName(scenes.Error()));
    } else {
        const render::TemporalUpscalerAvailability& upscalers = scenes_.UpscalerAvailability();
        uint32 support = 0;
        for (uint32 method = 0; method < render::TemporalUpscalerMethodCount; ++method) {
            support |= (upscalers.methods[method].registered ? 1u : 0u) << (2 * method);
            support |= (upscalers.methods[method].supported ? 2u : 0u) << (2 * method);
            upscalerVersions_[method] = upscalers.methods[method].version;
        }

        upscalerSupport_.Store<platform::MemoryOrder::Release>(support);
        const render::IndirectLightingCaps lighting = scenes_.IndirectLightingSupport(device);
        const render::RaySceneCaps rays = scenes_.RayTracingSupport(device);
        const bool generates =
            render::FrameGeneration::QueryCaps(device.Caps(), *resources_.Shaders()) ==
            render::FrameGenerationSupport::Supported;
        const auto bit = [](ScreenFeature feature, bool on) noexcept {
            return (on ? 1u : 0u) << static_cast<uint32>(feature);
        };
        features_.Store<platform::MemoryOrder::Release>(
            bit(ScreenFeature::Radia, lighting.radiaDevice) |
            bit(ScreenFeature::MeshDistanceFields, lighting.meshDistanceFields) |
            bit(ScreenFeature::Polyte, render::PolyteCapsOf(device).supported) |
            bit(ScreenFeature::RayTracing, rays.supported) |
            bit(ScreenFeature::RayHitMaterials, rays.hitMaterials) |
            bit(ScreenFeature::PathTracing, rays.pathTracing) |
            bit(ScreenFeature::FrameGeneration, generates));
    }

    // 자기 그래프에 UI pass를 더하므로 집합 판으로 열고 교체는 프레임 처음에 스스로
    // 받는다(UiToolkit 18.4절).
    if (auto opened = ui_.Open(device, *resources_.Shaders(), UiOutputFormat); !opened) {
        // 파이프라인 생성 실패(셰이더 컴파일·link 로그)는 장치의 마지막 오류에 남는다.
        Log::Error(LogSandboxScreen, "The UI renderer could not be opened: {Error} ({Device})",
                   ErrorCodeName(opened.Error()), device.LastError());
        return opened;
    }

    return Result<void>::Success();
}

ScreenUpscalerSupport ScreenRenderer::UpscalerSupport(uint32 method) const noexcept {
    if (method >= render::TemporalUpscalerMethodCount) {
        return ScreenUpscalerSupport::Missing;
    }

    const uint32 bits = upscalerSupport_.Load<platform::MemoryOrder::Acquire>() >> (2 * method);
    if ((bits & 1u) == 0) {
        return ScreenUpscalerSupport::Missing;
    }

    return (bits & 2u) != 0 ? ScreenUpscalerSupport::Supported : ScreenUpscalerSupport::Unsupported;
}

render::UpscalerVersion ScreenRenderer::UpscalerVersionOf(uint32 method) const noexcept {
    return UpscalerSupport(method) == ScreenUpscalerSupport::Missing ? render::UpscalerVersion{}
                                                                     : upscalerVersions_[method];
}

bool ScreenRenderer::Supports(ScreenFeature feature) const noexcept {
    const uint32 bits = features_.Load<platform::MemoryOrder::Acquire>();
    return ((bits >> static_cast<uint32>(feature)) & 1u) != 0;
}

void ScreenRenderer::OnLaneStop(render::RenderLaneContext& context) noexcept {
    graphics::Device& device = context.Device();
    // 종료 4·5단계(5.5절·18.5절 9항): 파이프라인 캐시 비우기 → 그래프 풀 → UI 렌더러(UI
    // 파이프라인·창 표면 스왑체인 Retire, 셰이더 집합 lease 놓기) → 엔진 렌더 자원.
    if (cache_) {
        cache_->Clear();
        cache_.Reset();
    }

    CloseFrameGeneration(context);
    if (scenes_.IsOpen()) {
        scenes_.Close(device, sceneRetired_);
        RetireSceneHandles(context);
    }

    if (pool_) {
        pool_->Clear();
        pool_.Reset();
    }

    ui_.Close(device);
    resources_.Retire(device);
}

bool ScreenRenderer::ApplyShaderSwap(render::RenderFrameContext& context) noexcept {
    // 감시 재컴파일의 셰이더 교체(ShaderSystem 16.3절 SSD76): 프레임 경계에서 새 집합으로 바꾸면
    // 옛 집합의 파이프라인은 캐시에서 회수되었으므로 요청(집합·항목)을 다시 만든다.
    const bool swapped = resources_.ApplyShaderUpdates(cache_.Get());
    // 엔진 집합이 바뀌었으면 장면 renderer도 새 집합으로 옮긴다(Renderer 23.10절 RS0b6 — 실패는
    // RendererGpu가 Error로 남기고 지금 집합을 유지한다).
    if (swapped && scenes_.IsOpen()) {
        if (render::ShaderSet* engine = resources_.Shaders()) {
            (void)scenes_.SetEngineShaders(*cache_, *engine);
        }
    }

    // Project 집합 교체(MaterialSystem 11.6절 MDS-3 세부)도 따른다(같은 집합이면 아무 일도 하지
    // 않는다 — 실패는 RendererLaneScenes가 Error로 남기고 지금 집합으로 그린다).
    if (scenes_.IsOpen()) {
        (void)scenes_.SetProjectShaders(*cache_, resources_.ProjectShaders());
    }

    if (!swapped) {
        return true;
    }

    if (auto prepared = PrepareRequests(); !prepared) {
        ++stats_.graphFailures;
        Log::Error(LogSandboxScreen,
                   "The screen pipelines could not be prepared after a shader swap: {Error}",
                   ErrorCodeName(prepared.Error()));
        context.ReportFailure(prepared.Error());
        return false;
    }

    // UI 파이프라인은 캐시를 거치지 않는다. 다시 만들지 못하면 lease로 붙잡은 옛 집합의
    // 파이프라인으로 계속 그린다(계획 14.1절 "hot reload 실패 시 이전 검증 버전 유지"). 교체마다 한
    // 번 시도한다.
    if (auto reloaded = ui_.ReloadShaders(context.Device(), *resources_.Shaders()); !reloaded) {
        Log::Error(LogSandboxScreen,
                   "The UI pipelines could not be rebuilt after a shader swap; the previous "
                   "shaders stay in use: {Error}",
                   ErrorCodeName(reloaded.Error()));
    }

    return true;
}

// 그래프를 실행하고 capture를 읽는다(그래프 실패는 lane 실패로 남긴다).
bool ScreenRenderer::AddRendererScenes(render::RenderFrameContext& context,
                                       render::RenderGraph& graph, const ScreenTarget& target,
                                       graphics::PixelFormat format,
                                       const ScreenPacket& packet) noexcept {
    if (!scenes_.IsOpen() || (packet.scenes.IsEmpty() && packet.removedScenes.IsEmpty())) {
        return false;
    }

    // 렌더러 후처리 사슬이 대상에 바로 쓴다(Renderer 29.2절 RS6a — 첫 view가 지운다).
    // 층에 그리는 창은 층만 준다. 스왑체인은 UI가 층을 합칠 때 쓴다(51.8.17절).
    render::RendererDisplayTarget display;
    if (target.IsLayer()) {
        display.texture = target.layer;
    } else {
        display.swapChain = target.swapChain;
    }

    display.format = format;
    display.clear = packet.clear;
    display.size = IntVec2(static_cast<int32>(width_), static_cast<int32>(height_));
    scenes_.SetSubsurfaceSamplingChannel(packet.subsurfaceSamplingChannel);
    scenes_.SetMaxAnisotropy(packet.maxAnisotropy);
    scenes_.SetSparseVolumeTexturesEnabled(packet.sparseVolumeTextures);
    scenes_.SetSparseVolumeTextureStreamingSettings(packet.sparseVolumeTextureStreaming);
    scenes_.SetTerrainSettings(packet.terrain);
    scenes_.SetPostChainSettings(packet.postChain);
    scenes_.SetVolumetricCloudSettings(packet.volumetricCloud);
    scenes_.SetSystemSettings(packet.system);
    pool_->SetTransientAliasing(packet.system.transientAliasing);
    if (auto recorded = scenes_.Record(context.Device(), context.Handles(), graph, *cache_,
                                       context.FrameNumber(), packet.scenes, packet.removedScenes,
                                       sceneOutputs_, sceneRetired_, &display);
        !recorded && !scenesWarned_) {
        scenesWarned_ = true;
        Log::Warning(LogSandboxScreen, "A renderer scene could not be recorded: {Error}",
                     ErrorCodeName(recorded.Error()));
    }

    frameTerrainRows_ = {};
    for (const render::RendererSceneOutput& output : sceneOutputs_) {
        if (output.displayed) {
            ++stats_.rendererSceneFrames;
            ScreenTerrainRows& rows = frameTerrainRows_;
            for (const render::RenderViewResult& view : scenes_.GetRenderer().Views()) {
                rows.waiting += view.terrainWaiting + view.terrainDisplaysWaiting;
                // 반사 capture의 면은 늘 Forward+라 지형을 heightmap으로 그린다.
                if (!view.reflectionCapture) {
                    rows.heightmap += static_cast<uint32>(view.visibleTerrain.Size());
                    rows.polyte += view.terrainPolyteRows;
                }
            }

            if (rows.waiting == 0) {
                lastCompleteTerrainFrame_.Store<platform::MemoryOrder::Relaxed>(packet.number);
            }

            if (rows.waiting == 0 && rows.heightmap + rows.polyte != 0) {
                lastDrawnTerrainFrame_.Store<platform::MemoryOrder::Relaxed>(packet.number);
            }

            return true;
        }
    }

    return false;
}

bool ScreenRenderer::AddTonemapPass(render::RenderGraph& graph, render::GraphTexture sceneColor,
                                    const ScreenTarget& target,
                                    const ScreenPacket& packet) noexcept {
    const render::TonemapConstants tonemap = packet.tonemap;
    auto bindTonemap = [sceneColor, tonemap,
                        slot = tonemapTextureSlot_](render::GraphPassContext& pass) noexcept {
        pass.Commands().SetTexture(graphics::ShaderStage::Pixel, slot, pass.Texture(sceneColor));
        (void)pass.Commands().SetDrawConstants(Bytes(&tonemap, sizeof(tonemap)));
    };
    render::GraphPassAccesses present(graph);
    present.Texture(sceneColor, graphics::ResourceAccess::SrvGraphics);
    target.Declare(present, packet.clear);
    // 이 pass가 대상의 첫 pass다(뒤 UI·capture pass는 Load).
    if (!graph.AddFullscreenPass(TonemapName, render::GraphPassFlags::None, present, *cache_,
                                 tonemapRequest_, bindTonemap)) {
        ++stats_.graphFailures;
        return false;
    }

    return true;
}

void ScreenRenderer::RetireSceneHandles(render::RenderLaneContext& context) noexcept {
    for (const render::RenderHandle handle : sceneRetired_) {
        (void)context.Lane().Retire(handle);
    }

    sceneRetired_.Clear();
}

bool ScreenRenderer::ReadCapture(graphics::Device& device, graphics::TextureHandle texture,
                                 Array<uint8>& pixels) noexcept {
    const usize bytes = static_cast<usize>(width_) * height_ * OutputBytesPerPixel;
    const Result<void> read = pixels.TryResize(bytes)
                                  ? device.ReadPixels(texture, pixels.View())
                                  : Result<void>::Failure(ErrorCode::OutOfMemory);
    if (!read) {
        // 앞 프레임의 화면이 남아 있으면 그것이 capture로 저장되므로 실패를 드러낸다.
        Log::Error(LogSandboxScreen, "The screen capture could not be read back: {Error}",
                   ErrorCodeName(read.Error()));
    }

    return read.IsOk();
}

bool ScreenRenderer::FinishFrame(render::RenderFrameContext& context, render::RenderGraph& graph,
                                 const ScreenCaptures& captures, uint32 slot,
                                 Span<const render::RendererFramePacket> scenes) noexcept {
    graphics::Device& device = context.Device();
    const uint64 presentsBefore = device.PresentCount();
    auto executed = graph.Execute();
    if (!executed) {
        // 장치의 진단 문자열은 다음 실패까지만 남으므로 뒤 정리보다 먼저 적는다.
        Log::Error(LogSandboxScreen, "The screen frame graph failed: {Error} ({Detail}; {Device})",
                   ErrorCodeName(executed.Error()), graph.LastError(), device.LastError());
    }

    // 장면 프레임 닫기(SVT 소스·편집 picking 결과 — Renderer 49.4절 SP-RN2a)는 그래프 실행 뒤,
    // 회수 전이다(장면이 열리지 않았어도 — 요청마다 결과 하나).
    scenes_.FinishFrame(context.Lane(), executed.IsOk(), scenes, sceneRetired_);

    if (!executed) {
        ++stats_.graphFailures;
        context.ReportFailure(executed.Error());
        return false;
    }

    ScreenTerrainShadowDraws terrainShadows;
    for (const render::TerrainDrawRecord& draw : scenes_.LastFrameTerrainDraws()) {
        if (draw.pass == render::MeshPass::ShadowDepth ||
            draw.pass == render::MeshPass::ShadowMaterial) {
            ++(draw.shadowCache ? terrainShadows.cache : terrainShadows.atlas);
        }
    }

    terrainShadowCacheDraws_ += terrainShadows.cache;
    terrainShadows.cacheTotal = terrainShadowCacheDraws_;
    ++stats_.framesRendered;
    stats_.presents += graph.Stats().presents;
    stats_.devicePresents += device.PresentCount() - presentsBefore;
    if (!captures.generated.IsNull()) {
        (void)ReadCapture(device, captures.generated, generatedPixels_);
    } else if (!captures.rendered.IsNull()) {
        // 앞 갈무리의 생성 프레임을 이번 그린 프레임의 짝으로 내지 않는다.
        generatedPixels_.Clear();
    }

    if (!captures.rendered.IsNull() && slot < captured_.Size()) {
        Array<uint8>& pixels = captured_[slot];
        if (ReadCapture(device, captures.rendered, pixels)) {
            captureWidth_ = width_;
            captureHeight_ = height_;
            capturedTerrainShadows_[slot] = terrainShadows;
            capturedVolumeLightmaps_[slot] = scenes.IsEmpty()
                                                 ? render::VolumeLightmapStats{}
                                                 : scenes_.VolumeLightmapStatsOf(scenes[0].scene);
            capturedTerrainRows_[slot] = frameTerrainRows_;
            ++stats_.captures;
            WriteVideoFrame(pixels);
        }
    }

    return true;
}

Result<void> ScreenRenderer::OpenVideo(const char* path) noexcept {
    return video_.Open(path, platform::FileOpenMode::CreateAlways)
               ? Result<void>::Success()
               : Result<void>::Failure(ErrorCode::InvalidArgument);
}

void ScreenRenderer::WriteVideoFrame(const Array<uint8>& pixels) noexcept {
    if (!video_.IsOpen() || videoFailed_) {
        return;
    }

    if (videoFrames_ == 0) {
        videoWidth_ = width_;
        videoHeight_ = height_;
    }

    // 인코더는 프레임 크기 하나만 안다.
    const bool sameSize = videoWidth_ == width_ && videoHeight_ == height_;
    if (!sameSize || !video_.WriteAll(pixels.Data(), pixels.Size()).status) {
        videoFailed_ = true;
        Log::Error(LogSandboxScreen,
                   "Video frame {Frame} could not be written ({Width}x{Height}, same size {Same})",
                   videoFrames_, width_, height_, sameSize);
        return;
    }

    ++videoFrames_;
}

// 텍스처 표시 view를 그린다(장면 대신 — 18.5절 6항).
bool ScreenRenderer::AddInspectorPass(render::RenderFrameContext& context,
                                      render::RenderGraph& graph, const ScreenTarget& output,
                                      const ScreenPacket& packet) noexcept {
    const InspectorTexture& target = packet.inspector;
    render::BuiltinResources& builtins = resources_.Builtins();
    const graphics::TextureHandle black = builtins.Texture(render::BuiltinTexture::Black2D);
    uint32 kind = FindInspectorKind(target.dimension, target.component);
    graphics::TextureHandle texture;
    bool fallback = false;
    if (target.cpuPlaceholder || kind == NoInspectorKind) {
        // CPU Availability(6.5절)와 표시 엔트리가 없는 조합(정수 cube 계열)은 검정 2D다.
        kind = InspectorKind2D;
        texture = black;
        fallback = !target.cpuPlaceholder;
    } else {
        auto typed = builtins.FallbackTexture(InspectorKinds[kind].shape,
                                              ShaderComponentOf(target.component));
        auto ready = context.Handles().Texture(target.handle);
        if (ready) {
            texture = ready.Value();
        } else if (typed) {
            // Pending·Failed는 typed 대체다(6.2절 — 계수는 ResolveTexture가 올린다).
            auto resolved =
                builtins.ResolveTexture(context.Handles(), target.handle, typed.Value());
            texture = resolved ? resolved.Value() : typed.Value();
            fallback = true;
        } else {
            // 맞는 typed 대체가 없는 조합(정수 2D 배열·volume)은 검정 2D다.
            kind = InspectorKind2D;
            texture = black;
            fallback = true;
        }
    }

    if (fallback) {
        ++stats_.inspectorFallbacks;
    }

    const uint32 mip = texture == black ? 0u : packet.inspectorMip;
    render::TextureInspectorConstants constants;
    constants.exposure[0] = packet.tonemap.exposure[0];
    constants.selection[0] = static_cast<float>(mip);
    constants.selection[1] = static_cast<float>(packet.inspectorLayer);
    constants.selection[2] = static_cast<float>(graphics::MipExtent(target.depth, mip));
    constants.selection[3] = static_cast<float>(
        texture == black ? render::TextureInspectorDisplay::Ldr : target.display);
    const graphics::ChannelSwizzle swizzle =
        texture == black ? graphics::ChannelSwizzle{} : target.swizzle;
    for (uint32 channel = 0; channel < 4; ++channel) {
        constants.swizzle[channel] = static_cast<float>(swizzle.Channel(channel));
    }

    constants.integer[0] = target.integerScale;
    constants.integer[1] = static_cast<float>(graphics::MipExtent(target.width, mip));
    constants.integer[2] = static_cast<float>(graphics::MipExtent(target.height, mip));
    const uint32 slot = inspectorTextureSlots_[kind];
    auto bind = [texture, constants, slot](render::GraphPassContext& pass) noexcept {
        pass.Commands().SetTexture(graphics::ShaderStage::Pixel, slot, texture);
        (void)pass.Commands().SetDrawConstants(Bytes(&constants, sizeof(constants)));
    };
    render::GraphPassAccesses present(graph);
    output.Declare(present, packet.clear);
    // 이 pass가 대상의 첫 pass다. 빠지면 뒤 Load pass(UI·capture)가 모두 거부되므로 여기서
    // 끝낸다.
    if (!graph.AddFullscreenPass(InspectorName, render::GraphPassFlags::None, present, *cache_,
                                 inspectorRequests_[kind], bind)) {
        ++stats_.graphFailures;
        return false;
    }

    return true;
}

bool ScreenRenderer::AddScenePasses(render::RenderFrameContext& context, render::RenderGraph& graph,
                                    const ScreenTarget& target,
                                    const ScreenPacket& packet) noexcept {
    render::BuiltinResources& builtins = resources_.Builtins();
    // 메시 파이프라인은 소유 스레드(이 자리)에서 만든다(그래프 기록 함수는 장치 생성을 하지
    // 않는다).
    graphics::PipelineHandle pipelines[2];
    for (uint32 index = 0; index < 2; ++index) {
        auto pipeline = cache_->FindOrCreate(meshRequests_[index]);
        if (!pipeline) {
            ++stats_.graphFailures;
            context.ReportFailure(pipeline.Error());
            return false;
        }

        pipelines[index] = pipeline.Value();
    }

    auto fallback = builtins.FallbackTexture(shader::ShaderResourceShape::Texture2D,
                                             shader::ShaderComponentType::Float);
    auto resolved = context.Arena().TryNewArray<ResolvedItem>(packet.items.Size());
    if (!fallback || !resolved) {
        ++stats_.graphFailures;
        return false;
    }

    for (usize index = 0; index < packet.items.Size(); ++index) {
        const ScreenItem& item = packet.items[index];
        ResolvedItem& out = resolved.Value()[index];
        out.constants = item.constants;
        out.pipeline = pipelines[item.reverseCull ? FrontFaceMesh : BackFaceMesh];
        out.mesh = &builtins.Mesh(item.mesh);
        out.texture = builtins.Texture(item.builtin);
        if (!item.texture.IsNull()) {
            auto texture =
                builtins.ResolveTexture(context.Handles(), item.texture, fallback.Value());
            out.texture = texture ? texture.Value() : fallback.Value();
        }
    }

    const Span<const ResolvedItem> items(resolved.Value().Data(), resolved.Value().Size());
    graphics::TextureDesc colorDesc;
    colorDesc.width = width_;
    colorDesc.height = height_;
    colorDesc.format = SceneColorFormat;
    colorDesc.usage = graphics::TextureUsage::RenderTarget;
    colorDesc.sampler.filter = graphics::Filter::Point;
    colorDesc.sampler.addressU = graphics::AddressMode::Clamp;
    colorDesc.sampler.addressV = graphics::AddressMode::Clamp;
    graphics::TextureDesc depthDesc;
    depthDesc.width = width_;
    depthDesc.height = height_;
    depthDesc.format = SceneDepthFormat;
    depthDesc.usage = graphics::TextureUsage::DepthStencil;
    auto color = graph.CreateTexture(colorDesc, "SceneColor");
    auto depth = graph.CreateTexture(depthDesc, "SceneDepth");
    if (!color || !depth) {
        ++stats_.graphFailures;
        return false;
    }

    const render::GraphTexture sceneColor = color.Value();
    render::GraphDepthTarget depthTarget;
    depthTarget.texture = depth.Value();
    render::GraphPassAccesses base(graph);
    base.RenderTarget(sceneColor, render::GraphLoadAction::Clear, packet.clear)
        .DepthTarget(depthTarget);
    (void)graph.AddPass(
        BasePassName, render::GraphPassKind::Raster, render::GraphPassFlags::None, base,
        [items, meshSlot = meshTextureSlot_](render::GraphPassContext& pass) noexcept {
            graphics::CommandContext& commands = pass.Commands();
            for (const ResolvedItem& item : items) {
                commands.SetPipeline(item.pipeline);
                (void)commands.SetDrawConstants(Bytes(&item.constants, sizeof(item.constants)));
                commands.SetTexture(graphics::ShaderStage::Pixel, meshSlot, item.texture);
                const graphics::VertexBufferBinding vertices[] = {{item.mesh->vertices, 0}};
                commands.SetVertexBuffers(0, vertices);
                commands.SetIndexBuffer(item.mesh->indices, item.mesh->indexFormat);
                commands.DrawIndexed(item.mesh->indexCount);
            }
        });
    return AddTonemapPass(graph, sceneColor, target, packet);
}

bool ScreenRenderer::AddScene(render::RenderFrameContext& context, render::RenderGraph& graph,
                              bool needsLayer, const ScreenPacket& packet,
                              ScreenTarget& target) noexcept {
    sceneOutputs_.Clear();
    // 장면 층을 만든다. 층이 필요 없으면 target은 스왑체인 그대로다.
    const auto openTarget = [&](graphics::PixelFormat format) noexcept {
        target.layer = {};
        if (!needsLayer && format == OutputFormat) {
            return true;
        }

        graphics::TextureDesc desc;
        desc.width = width_;
        desc.height = height_;
        desc.format = format;
        desc.usage = graphics::TextureUsage::RenderTarget;
        desc.sampler.filter = graphics::Filter::Point;
        desc.sampler.addressU = graphics::AddressMode::Clamp;
        desc.sampler.addressV = graphics::AddressMode::Clamp;
        auto created = graph.CreateTexture(desc, "ScreenSceneLayer");
        if (!created) {
            ++stats_.graphFailures;
            return false;
        }

        target.layer = created.Value();
        target.layerFormat = format;
        return true;
    };
    if (packet.inspecting) {
        return openTarget(OutputFormat) && AddInspectorPass(context, graph, target, packet);
    }

    const graphics::PixelFormat format = ViewOutputFormat(packet);
    if (!openTarget(format)) {
        return false;
    }

    // Renderer 장면이 없으면 target은 비어 있다. 내장 장면은 SDR 형식으로 그린다.
    return AddRendererScenes(context, graph, target, format, packet) ||
           (openTarget(OutputFormat) && AddScenePasses(context, graph, target, packet));
}

usize ScreenRenderer::AddUiPasses(render::RenderFrameContext& context, render::RenderGraph& graph,
                                  ScreenPacket& packet, ui::UiWindowLayers* layers) noexcept {
    bool added = false;
    usize failed = 0;
    for (ui::UiFrameTarget& target : packet.ui.Targets()) {
        // 앞 pass(tone map·텍스처 표시)가 그린 백버퍼에 이어 그린다. 다른 창 대상은 이 그래프의
        // 스왑체인이 아니다. 그래프에 기록하기 전의 실패(창 불일치·모르는 창·크기 불일치)는 UI만
        // 뺀다. 그래프가 거부한 pass 선언은 그래프 오류로 남아 프레임 Execute가 실패한다.
        auto result =
            target.window == packet.window
                ? ui_.AddPasses(graph, context, target, render::GraphLoadAction::Load, layers)
                : Result<void>::Failure(ErrorCode::InvalidArgument);
        if (!result) {
            ++stats_.uiFailures;
            ++failed;
            if (!uiWarned_) {
                uiWarned_ = true;
                Log::Warning(LogSandboxScreen,
                             "The UI overlay was left out of a screen frame: {Error} ({Detail})",
                             ErrorCodeName(result.Error()), graph.LastError());
            }

            continue;
        }

        added = true;
    }

    if (added) {
        ++stats_.uiFrames;
    }

    return failed;
}

graphics::TextureHandle ScreenRenderer::CaptureTexture(render::RenderFrameContext& context,
                                                       render::RenderHandle handle) const noexcept {
    if (handle.IsNull() || captureTargetWidth_ != width_ || captureTargetHeight_ != height_) {
        return {};
    }

    auto texture = context.Handles().Texture(handle);
    return texture ? texture.Value() : graphics::TextureHandle{};
}

bool ScreenRenderer::AddLayerComposite(render::RenderFrameContext& context,
                                       render::RenderGraph& graph, ui::UiWindowLayers& layers,
                                       const ScreenPacket& packet,
                                       ScreenCaptures& captures) noexcept {
    const auto import = [&](render::RenderHandle handle, const char* name,
                            render::GraphTexture& layer,
                            graphics::TextureHandle& capture) noexcept {
        capture = CaptureTexture(context, handle);
        if (capture.IsNull()) {
            return true;
        }

        auto imported = graph.ImportTexture(handle, name);
        if (!imported || !graph.ExportTexture(imported.Value())) {
            ++stats_.graphFailures;
            return false;
        }

        layer = imported.Value();
        return true;
    };
    if (!import(packet.capture, "ScreenCapture", layers.capture, captures.rendered) ||
        (!layers.generated.IsNull() && !import(packet.generatedCapture, "ScreenGeneratedCapture",
                                               layers.generatedCapture, captures.generated))) {
        return false;
    }

    if (auto added = ui_.AddWindowComposite(graph, context.Device(), packet.window, layers);
        !added) {
        ++stats_.graphFailures;
        if (!compositeWarned_) {
            compositeWarned_ = true;
            Log::Error(LogSandboxScreen,
                       "The scene and UI layers of the window could not be composited: {Error}; "
                       "later failures are only counted",
                       ErrorCodeName(added.Error()));
        }

        return false;
    }

    return true;
}

graphics::TextureHandle ScreenRenderer::AddCapturePass(render::RenderFrameContext& context,
                                                       render::RenderGraph& graph,
                                                       graphics::SwapChainHandle swapChain,
                                                       const ScreenPacket& packet) noexcept {
    const graphics::TextureHandle capture = CaptureTexture(context, packet.capture);
    if (capture.IsNull()) {
        return {};
    }

    // 창에 보일 byte(UI 포함, 방향 포함)를 그대로 복사한다. capture 텍스처는 같은 pass 안 복사라
    // 그래프에 선언하지 않는다(UiToolkit 18.4절 캡처 규칙 1) — 그래프가 볼 수 없는 부작용이다.
    render::GraphPassAccesses accesses(graph);
    accesses.SwapChainTarget(swapChain, render::GraphLoadAction::Load, {},
                             graphics::SwapChainEncoding::Raw);
    auto added = graph.AddPass(ScreenCaptureName, render::GraphPassKind::Raster,
                               render::GraphPassFlags::HasSideEffects, accesses,
                               [capture](render::GraphPassContext& pass) noexcept {
                                   (void)pass.Commands().CopyPassTarget(capture);
                               });
    return added ? capture : graphics::TextureHandle{};
}

bool ScreenRenderer::SelectWindowOutput(render::RenderFrameContext& context,
                                        const ScreenPacket& packet,
                                        graphics::SwapChainColorSpace& colorSpace) noexcept {
    graphics::Device& device = context.Device();
    const auto fail = [&](const char* what, ErrorCode error) noexcept {
        ++stats_.graphFailures;
        Log::Error(LogSandboxScreen, "{What} could not be selected: {Error}", what,
                   ErrorCodeName(error));
        context.ReportFailure(error);
        return false;
    };
    // 표시 방식을 바꾸면 스왑체인이 새로 생기므로 색 공간보다 먼저 정한다.
    auto mode =
        ui_.SetWindowPresentMode(packet.window, device,
                                 generation_.SelectPresentMode(device.Caps(), *resources_.Shaders(),
                                                               packet.frameGeneration));
    if (!mode) {
        return fail("The window presentation", mode.Error());
    }

    presentMode_ = mode.Value();
    paced_.Store<platform::MemoryOrder::Relaxed>(presentMode_ ==
                                                 graphics::SwapChainPresentMode::Paced);
    if (presentMode_ == graphics::SwapChainPresentMode::Direct) {
        // SDR 창은 장면 층 없이 그려 AddGeneratedScene에 이르지 않는다.
        generation_.ReleaseHistory();
    }

    // 창이 놓인 화면에 맞춰 스왑체인의 색 공간을 정한다(Renderer 51.8.17절).
    auto selected = ui_.UpdateWindowOutput(packet.window, device);
    if (!selected) {
        return fail("The window output", selected.Error());
    }

    colorSpace = selected.Value();
    return true;
}

bool ScreenRenderer::AddGeneratedScene(render::RenderGraph& graph, const ScreenTarget& target,
                                       graphics::SwapChainColorSpace colorSpace,
                                       const ScreenPacket& packet,
                                       ui::UiWindowLayers& layers) noexcept {
    render::FrameGenerationInputs inputs;
    inputs.settings = packet.frameGeneration;
    inputs.presentMode = presentMode_;
    inputs.sceneLayer = target.layer;
    inputs.sceneLayerFormat = target.layerFormat;
    inputs.windowSize = IntVec2(static_cast<int32>(width_), static_cast<int32>(height_));
    inputs.colorSpace = colorSpace;
    inputs.sceneOutputs = sceneOutputs_.View();
    if (scenes_.IsOpen()) {
        inputs.views = scenes_.GetRenderer().Views();
    }

    inputs.engineShaders = resources_.Shaders();
    auto generated = generation_.AddPasses(graph, *cache_, inputs);
    if (!generated) {
        ++stats_.graphFailures;
        return false;
    }

    layers.generated = generated.Value().color;
    return true;
}

bool ScreenRenderer::FinishWindow(render::RenderFrameContext& context, ScreenPacket& packet,
                                  graphics::SwapChainHandle swapChain, bool executed) noexcept {
    graphics::Device& device = context.Device();
    auto finished = ui_.FinishWindowFrame(packet.window, device, executed, Move(packet.ticket));
    generation_.FinishFrame(executed);
    generation_.TakeRetiredHandles(sceneRetired_);
    if (!finished) {
        ++stats_.graphFailures;
        Log::Error(LogSandboxScreen, "A finished frame could not be shown: {Error} ({Device})",
                   ErrorCodeName(finished.Error()), device.LastError());
        context.ReportFailure(finished.Error());
        return false;
    }

    if (!executed) {
        return true;
    }

    stats_.pacedFrames += presentMode_ == graphics::SwapChainPresentMode::Paced ? 1u : 0u;
    generatedFrames_.Store<platform::MemoryOrder::Relaxed>(generation_.Statistics().generated);
    // 재지 못하는 backend는 Unsupported다.
    if (auto shown = device.GetPresentStatistics(swapChain)) {
        render::TraceWindowPresentStatistics(shown.Value());
    }

    return true;
}

void ScreenRenderer::CloseFrameGeneration(render::RenderLaneContext& context) noexcept {
    generation_.Close();
    generation_.TakeRetiredHandles(sceneRetired_);
    RetireSceneHandles(context);
}

void ScreenRenderer::DropSceneFrame(render::RenderLaneContext& context,
                                    const ScreenPacket& packet) noexcept {
    scenes_.FinishFrame(context.Lane(), false, packet.scenes, sceneRetired_);
    RetireSceneHandles(context);
    // 이 프레임의 UI도 그리지 못했다. 게임 lane이 보관 표면을 다시 그린다.
    ui_.NoteDroppedTargets(packet.ui.Targets().Size() + packet.surfaces.Targets().Size());
}

void RenderScreen(render::RenderFrameContext& context, ScreenPacket& packet) noexcept {
    auto& renderer = *static_cast<ScreenRenderer*>(context.Processor());
    render::PipelineCreationLog& pipelineLog = renderer.resources_.PipelineLog();
    render::PipelineCreationFrame pipelineFrame(&pipelineLog, context.FrameNumber());
    pipelineLog.ApplySettings(packet.system.pipelineCreation);
    const graphics::SwapChainHandle swapChain = renderer.ui_.WindowSwapChain(packet.window);
    if (swapChain.IsNull() || !renderer.resources_.IsReady() || packet.width == 0 ||
        packet.height == 0) {
        ++renderer.stats_.framesSkipped;
        renderer.DropSceneFrame(context, packet);
        return;
    }

    if (!renderer.ApplyShaderSwap(context)) {
        renderer.DropSceneFrame(context, packet);
        return;
    }

    // 장면 머티리얼은 월드 위젯의 타깃을 그래프 밖 자원으로 읽는다. 표면은 그래프가 끝나야 읽기
    // 상태가 되므로 장면 그래프를 만들기 전에 따로 그려 실행한다. 실패는 Render가 센다.
    if (!packet.surfaces.Targets().IsEmpty()) {
        renderer.ui_.Render(context, packet.surfaces);
        packet.surfaces = ui::UiFramePacket{};
    }

    // UI pass가 Load라 앞 pass가 그린 백버퍼 크기를 바꿀 수 없다. 장면 pass를 선언하기 전에 창
    // 크기로 맞춘다(같으면 무동작 — 게임 lane의 크기 변경 작업이 실패했으면 다시 시도한다).
    if (auto resized = renderer.ui_.ResizeWindowSurface(packet.window, packet.width, packet.height,
                                                        context.Device());
        !resized) {
        ++renderer.stats_.graphFailures;
        Log::Error(LogSandboxScreen,
                   "The swap chain could not be resized to {Width}x{Height}: {Error}", packet.width,
                   packet.height, ErrorCodeName(resized.Error()));
        context.ReportFailure(resized.Error());
        renderer.DropSceneFrame(context, packet);
        return;
    }

    auto colorSpace = graphics::SwapChainColorSpace::Srgb;
    if (!renderer.SelectWindowOutput(context, packet, colorSpace)) {
        renderer.DropSceneFrame(context, packet);
        return;
    }

    renderer.width_ = packet.width;
    renderer.height_ = packet.height;
    render::RenderGraph graph(
        render::MakeRenderGraphDesc(context, *renderer.pool_, &renderer.gpuTimes_));
    ScreenTarget target{swapChain, {}};
    const bool needsLayer = colorSpace != graphics::SwapChainColorSpace::Srgb ||
                            renderer.presentMode_ == graphics::SwapChainPresentMode::Paced;
    bool added = renderer.AddScene(context, graph, needsLayer, packet, target);
    ScreenCaptures captures;
    usize uiFailed = 0;
    if (added && target.IsLayer()) {
        ui::UiWindowLayers layers;
        layers.scene = target.layer;
        uiFailed = renderer.AddUiPasses(context, graph, packet, &layers);
        added = renderer.AddGeneratedScene(graph, target, colorSpace, packet, layers) &&
                renderer.AddLayerComposite(context, graph, layers, packet, captures);
    } else if (added) {
        uiFailed = renderer.AddUiPasses(context, graph, packet, nullptr);
        captures.rendered = renderer.AddCapturePass(context, graph, swapChain, packet);
    }

    if (!added) {
        // 그래프 없이 끝나는 프레임도 장면 프레임을 닫는다(SVT 소스·picking 거부 결과).
        (void)renderer.FinishWindow(context, packet, swapChain, false);
        renderer.DropSceneFrame(context, packet);
        return;
    }

    if (auto timed =
            renderer.ui_.SetWindowInputTime(packet.window, context.Device(), packet.inputTime);
        !timed) {
        // 재지 못할 뿐 프레임은 그린다.
        Log::Debug(LogSandboxScreen, "The input time could not be recorded: {Error}",
                   ErrorCodeName(timed.Error()));
    }

    const bool executed =
        renderer.FinishFrame(context, graph, captures, packet.captureSlot, packet.scenes);
    const bool finished = renderer.FinishWindow(context, packet, swapChain, executed) && executed;
    // 장면 도우미의 handle(직전 HZB 등)은 이 그래프가 실행된 뒤 회수한다.
    renderer.RetireSceneHandles(context);
    // 그래프가 실패하면 더한 대상도 모두 버려진다.
    if (const usize dropped = finished ? uiFailed : packet.ui.Targets().Size(); dropped != 0) {
        renderer.ui_.NoteDroppedTargets(dropped);
    }

    if (finished && packet.inspecting) {
        ++renderer.stats_.inspectorFrames;
    }
}

void WaitSurfaceRelease(render::RenderLaneContext& context, SurfaceReleaseWait&) noexcept {
    // 표면을 돌려주기 전에 그 표면을 쓰는 GPU 일과 회수를 끝낸다(5.3절 예외 1 — 스왑체인은 앞선 창
    // 표면 파괴 작업이 Retire했다).
    (void)context.Device().WaitIdle();
}

void CloseScenesOnLane(render::RenderLaneContext& context, ScenesClose&) noexcept {
    auto& renderer = *static_cast<ScreenRenderer*>(context.Processor());
    renderer.CloseFrameGeneration(context);
    if (renderer.scenes_.IsOpen()) {
        renderer.scenes_.Close(context.Device(), renderer.sceneRetired_);
        renderer.RetireSceneHandles(context);
    }
}

void CreateCapture(render::RenderLaneContext& context, CaptureCreate& value) noexcept {
    auto& renderer = *static_cast<ScreenRenderer*>(context.Processor());
    graphics::TextureDesc desc;
    desc.width = value.width;
    desc.height = value.height;
    desc.format = UiOutputFormat;
    desc.usage = graphics::TextureUsage::RenderTarget;
    auto created = context.Device().CreateTexture(desc, {});
    render::RenderNotice notice;
    notice.handle = value.handle;
    if (!created) {
        (void)context.Handles().MarkFailed(value.handle, created.Error());
        notice.kind = render::RenderNoticeKind::ResourceFailed;
        notice.error = created.Error();
    } else if (!context.Handles().BindTexture(value.handle, created.Value())) {
        context.Device().Retire(created.Value());
        return;
    } else {
        renderer.captureTargetWidth_ = value.width;
        renderer.captureTargetHeight_ = value.height;
        notice.kind = render::RenderNoticeKind::ResourceReady;
    }

    context.Notify(notice);
}

} // namespace sandbox::screen

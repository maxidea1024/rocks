#include <Renderer/SkyLightGpu.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Graphics/Device.h>
#include <Platform/Atomics.h>
#include <RenderBase/ComputeDispatch.h>
#include <RenderBase/EngineShaderTypes.h>
#include <RenderBase/FullscreenPass.h>
#include <RenderBase/PipelineStatePresets.h>
#include <Renderer/RendererLog.h>
#include <Renderer/SkyAtmosphereGpu.h>
#include <RenderData/RenderLightDesc.h>
#include <Renderer/SkyLight.h>
#include <Renderer/VolumetricCloudGpu.h>
#include <RendererShaders/RendererShaderParameters.h>
#include <RendererShaders/RendererShaderParameters.shaderparams.h>
#include <RendererShaders/RendererShaderTypes.h>

// sky light capture pass다(Docs/Design/Renderer 30.2절 RS7a1).
namespace rocks::render {

namespace {

TraceScopeName SkyCapturePassName("Renderer.SkyLightCapture");
TraceScopeName SkyDownsamplePassName("Renderer.SkyLightDownsample");
TraceScopeName SkyFilterPassName("Renderer.SkyLightFilter");
TraceScopeName SkyIrradiancePassName("Renderer.SkyLightIrradiance");
TraceScopeName ReflectionFacePassName("Renderer.ReflectionCaptureFace");
TraceScopeName ReflectionFilterPassName("Renderer.ReflectionCaptureFilter");
TraceScopeName ReflectionCopyPassName("Renderer.ReflectionCaptureCopy");
TraceScopeName ReflectionBrightnessPassName("Renderer.ReflectionCaptureBrightness");
TraceScopeName SkyIrradianceRowsPassName("Renderer.SkyLightIrradianceRows");
TraceScopeName SkyIrradianceUploadPassName("Renderer.SkyLightIrradianceUpload");
TraceScopeName SkyCubemapCopyPassName("Renderer.SkyLightCubemapCopy");
TraceScopeName SkyCloudComposePassName("Renderer.SkyLightCloudCompose");

// CS 번호(SkyLightShaders 배열 순)다.
constexpr uint32 SkyCaptureIndex = 0;
constexpr uint32 SkyDownsampleIndex = 1;
constexpr uint32 SkyFilterIndex = 2;
constexpr uint32 SkyIrradianceIndex = 3;
constexpr uint32 ReflectionFaceIndex = 4;
constexpr uint32 ReflectionCopyIndex = 5;
constexpr uint32 SkyCubemapCopyIndex = 6;
constexpr uint32 ReflectionBrightnessIndex = 7;
// 이 CS만 엔진 집합에 없어도 열린다(30.6.12절).
constexpr uint32 SkyIrradianceRowsIndex = 8;

constexpr shader::ShaderTypeName SkyLightTypes[SkyLightShaders::Count] = {
    SkyCaptureComputeType,
    SkyCubeDownsampleComputeType,
    SkyCubeFilterComputeType,
    SkyIrradianceComputeType,
    ReflectionCaptureFaceComputeType,
    ReflectionCaptureCopyComputeType,
    SkyCubemapCopyComputeType,
    ReflectionCaptureBrightnessComputeType,
    SkyIrradianceRowsComputeType};

// capture CS가 읽는 구름 그림자 표본 buffer의 binding 자리(44.5d절 VC4b5b)다.
constexpr uint32 SkyCaptureCloudShadowSamplingSlot = 0;

// CS마다 쓰기 텍스처의 이름이다. 평균 밝기 CS와 조도 행 CS는 버퍼에 쓰므로 비어 있다.
constexpr const char* SkyLightTargets[SkyLightShaders::Count] = {SkyCaptureTargetName,
                                                                 SkyCubeTargetName,
                                                                 SkyCubeTargetName,
                                                                 SkyIrradianceTargetName,
                                                                 SkyCaptureTargetName,
                                                                 SkyCubeTargetName,
                                                                 SkyCaptureTargetName,
                                                                 "",
                                                                 ""};

graphics::PipelineBindingNames SkyLightBindingNames(uint32 index) noexcept {
    graphics::PipelineBindingNames names;
    if (index == ReflectionBrightnessIndex) {
        names.writableBuffers[0] = "reflectionBrightnessTarget";
        return names;
    }

    if (index == SkyIrradianceRowsIndex) {
        names.writableBuffers[0] = "irradianceRowsTarget";
        return names;
    }

    names.writableTextures[0] = SkyLightTargets[index];
    if (index == SkyCaptureIndex) {
        names.bufferViews[SkyCaptureCloudShadowSamplingSlot] = "cloudShadowSamplingData";
    }

    return names;
}

// clamp 샘플러다(sky light는 UE SF_Point — 축소·필터·SH 원본, 반사 capture는 축소 bilinear·필터
// trilinear).
graphics::SamplerDesc SkyClampSampler(graphics::Filter filter) noexcept {
    graphics::SamplerDesc sampler;
    sampler.filter = filter;
    sampler.addressU = graphics::AddressMode::Clamp;
    sampler.addressV = graphics::AddressMode::Clamp;
    sampler.addressW = graphics::AddressMode::Clamp;
    return sampler;
}

graphics::SamplerDesc SkyPointSampler() noexcept {
    graphics::SamplerDesc sampler;
    sampler.filter = graphics::Filter::Point;
    sampler.addressU = graphics::AddressMode::Clamp;
    sampler.addressV = graphics::AddressMode::Clamp;
    sampler.addressW = graphics::AddressMode::Clamp;
    return sampler;
}

// pass 람다가 값으로 잡는 기록이다.
struct SkyLightRecord {
    explicit SkyLightRecord(const SharedConstantBindings& source) noexcept : bindings(source) {
    }

    SharedConstantBindings bindings;
    SharedConstantSlotMap slotMap;
    const ShaderResourceMap* resourceMap = nullptr;
    const void* parameters = nullptr;
    graphics::PipelineHandle pipeline;
    ComputeGroupCount groups;
    SkyLightPassConstants constants{};
    // 원본이 mip 범위 view면 그 desc(기준 mip은 기록 때 장치 능력으로 정한다 —
    // TextureViewBaseMip)다.
    graphics::TextureViewDesc sourceDesc;
    bool sourceRange = false;
    // 쓰기 view가 층 일부면 그 desc(기준 slice는 기록 때 장치 능력으로 정한다 —
    // TextureViewBaseSlice, 30.3절 RS-T21 해결)다.
    graphics::TextureViewDesc targetDesc;
    bool targetRange = false;
    const char* what = "";
    uint32* failures = nullptr;
};

// 묶고 dispatch한다. 묶기 실패는 그래프마다 Error 한 번이고 그 pass는 아무것도 하지 않는다.
void ExecuteSkyLight(GraphPassContext& pass, const SkyLightRecord& record) noexcept {
    graphics::CommandContext& commands = pass.Commands();
    commands.SetPipeline(record.pipeline);
    SkyLightPassConstants constants = record.constants;
    if (record.sourceRange) {
        constants.mip.w =
            graphics::TextureViewBaseMip(pass.Device().Caps().features, record.sourceDesc);
    }

    if (record.targetRange) {
        constants.target.x =
            graphics::TextureViewBaseSlice(pass.Device().Caps().features, record.targetDesc);
    }

    const bool bound = record.bindings.Apply(commands, record.slotMap) &&
                       pass.SetParameters(*record.resourceMap, record.parameters) &&
                       commands.SetDrawConstants(graphics::DrawConstantBytes(constants));
    if (!bound) {
        if (platform::AtomicFetchAdd(record.failures, 1u) == 0) {
            Log::Error(LogRenderer,
                       "Renderer sky light {Pass} could not bind its constants or resources; the "
                       "pass does nothing",
                       record.what);
        }

        return;
    }

    commands.Dispatch(record.groups.x, record.groups.y, record.groups.z);
}

Result<graphics::PipelineHandle> SkyLightPipeline(PipelineCache& cache, ShaderSet& shaders,
                                                  const SkyLightShaders& opened, uint32 index,
                                                  const char* what) noexcept {
    ComputePipelineRequest request;
    request.set = &shaders;
    request.computeEntry = opened.entries[index];
    request.state.bindings = SkyLightBindingNames(index);
    request.state.drawConstantBytes = sizeof(SkyLightPassConstants);
    auto pipeline = cache.FindOrCreate(request);
    if (!pipeline) {
        Log::Error(LogRenderer, "Renderer sky light {Pass} pipeline could not be created: {Error}",
                   what, ErrorCodeName(pipeline.Error()));
    }

    return pipeline;
}

// cube 쓰기 view(mip 하나, 6면 — 2D 배열)다.
Result<GraphTextureView> SkyCubeWriteView(RenderGraph& graph, GraphTexture cube,
                                          uint32 mip) noexcept {
    graphics::TextureViewDesc desc;
    desc.firstMip = mip;
    desc.mipCount = 1;
    desc.access = graphics::ViewAccess::ReadWrite;
    return graph.CreateTextureView(cube, desc);
}

// 한 pass의 기록·파라미터를 만들고 넣는다.
Result<void> AddSkyLightPass(RenderGraph& graph, const SkyLightShaders& opened, uint32 index,
                             graphics::PipelineHandle pipeline, GraphPassAccesses& accesses,
                             SkyLightParameters* parameters, const SkyLightRecord& base,
                             TraceScopeName& name) noexcept {
    auto failures = graph.Arena().TryNew<uint32>(0u);
    if (!failures) {
        return Result<void>::Failure(failures.Error());
    }

    SkyLightRecord record = base;
    record.slotMap = opened.slotMaps[index];
    record.resourceMap = opened.resources[index].Get();
    record.parameters = parameters;
    record.pipeline = pipeline;
    record.failures = failures.Value();
    auto added =
        graph.AddPass(name, GraphPassKind::Compute, GraphPassFlags::None, accesses,
                      [record](GraphPassContext& pass) noexcept { ExecuteSkyLight(pass, record); });
    return added ? Result<void>::Success() : Result<void>::Failure(added.Error());
}

// 구름 합성 pass 람다가 값으로 잡는 기록이다(44.5f절 VC6d1).
struct SkyCloudComposeRecord {
    explicit SkyCloudComposeRecord(const SharedConstantBindings& source) noexcept
        : bindings(source) {
    }

    SharedConstantBindings bindings;
    SharedConstantSlotMap slotMap;
    const ShaderResourceMap* resourceMap = nullptr;
    const SkyCloudComposeParameters* parameters = nullptr;
    graphics::PipelineHandle pipeline;
    SkyLightPassConstants constants{};
    uint32 size = 0;
    uint32* failures = nullptr;
};

void ExecuteSkyCloudCompose(GraphPassContext& pass, const SkyCloudComposeRecord& record) noexcept {
    graphics::CommandContext& commands = pass.Commands();
    commands.SetPipeline(record.pipeline);
    const float size = static_cast<float>(record.size);
    commands.SetViewport(graphics::Viewport{0.0f, 0.0f, size, size, 0.0f, 1.0f});
    commands.SetScissor(graphics::ScissorRect{0, 0, record.size, record.size});
    const bool bound = record.bindings.Apply(commands, record.slotMap) &&
                       pass.SetParameters(*record.resourceMap, record.parameters) &&
                       commands.SetDrawConstants(graphics::DrawConstantBytes(record.constants));
    if (!bound) {
        if (platform::AtomicFetchAdd(record.failures, 1u) == 0) {
            Log::Error(LogRenderer, "Renderer sky light cloud compose could not bind its constants "
                                    "or resources; the pass draws nothing");
        }

        return;
    }

    DrawFullscreenTriangle(commands);
}

// 구름이 없는 face의 자리(1×1 (0, 0, 0, 1) — UE BlackAlphaOneDummy)다.
Result<GraphTexture> CreateSkyCloudNoneTexture(RenderGraph& graph) noexcept {
    graphics::TextureDesc desc;
    desc.width = 1;
    desc.height = 1;
    desc.format = SkyLightCubeFormat;
    desc.usage = graphics::TextureUsage::Sampled;
    auto texture = graph.CreateTexture(desc, "SkyLightCloudNone");
    if (!texture) {
        return texture;
    }

    // half 1.0(0x3C00)이 알파다.
    const uint16 none[4] = {0u, 0u, 0u, 0x3C00u};
    if (auto uploaded = graph.UploadTexture(
            texture.Value(), 0,
            Span<const uint8>(reinterpret_cast<const uint8*>(none), sizeof(none)));
        !uploaded) {
        return Result<GraphTexture>::Failure(uploaded.Error());
    }

    return texture;
}

// 단계 입력 크기 검사다(2의 거듭제곱, [16, 1024]). 위반은 Log Error와 거짓이다.
bool ValidSkyCubeSize(uint32 size, const char* what) noexcept {
    if (size < MinSkyLightCubemapResolution || size > MaxSkyLightCubemapResolution ||
        (size & (size - 1)) != 0) {
        Log::Error(LogRenderer,
                   "Renderer sky light {Pass} got cube size {Size} (needs a power of two in 16 to "
                   "1024); the sky light is not captured",
                   what, size);
        return false;
    }

    return true;
}

// 그래프 자원 실패를 남긴다(어느 단계의 무엇인지).
template <typename T>
Result<T> SkyGraphFailure(const char* what, ErrorCode error) noexcept {
    Log::Error(LogRenderer,
               "Renderer sky light {Pass} could not create its graph resources: {Error}", what,
               ErrorCodeName(error));
    return Result<T>::Failure(error);
}

// capture cube(mip 사슬, Storage)를 만든다.
Result<GraphTexture> CreateSkyCaptureCube(RenderGraph& graph, uint32 size) noexcept {
    graphics::TextureDesc desc;
    desc.dimension = graphics::TextureDimension::TextureCube;
    desc.width = size;
    desc.height = size;
    desc.mipLevels = SkyLightCubeMipCount(size);
    desc.format = SkyLightCubeFormat;
    // 구름 합성 PS(44.5f절 VC6d1)가 face에 그린다.
    desc.usage = graphics::TextureUsage::RenderTarget | graphics::TextureUsage::Storage;
    return graph.CreateTexture(desc, "SkyLightCaptureCube");
}

} // namespace

uint32 ResolveSkyLightCubemapResolution(uint32 requested, bool& clamped) noexcept {
    clamped = false;
    uint32 size = requested == 0 ? DefaultSkyLightCubemapResolution : requested;
    uint32 power = 1;
    while (power < size && power < MaxSkyLightCubemapResolution) {
        power <<= 1;
    }

    if (size > MaxSkyLightCubemapResolution || power < MinSkyLightCubemapResolution) {
        clamped = true;
    }

    if (power < MinSkyLightCubemapResolution) {
        power = MinSkyLightCubemapResolution;
    }

    return power;
}

graphics::SamplerDesc SkyLightCubeSampler() noexcept {
    graphics::SamplerDesc sampler;
    sampler.filter = graphics::Filter::Trilinear;
    sampler.addressU = graphics::AddressMode::Clamp;
    sampler.addressV = graphics::AddressMode::Clamp;
    sampler.addressW = graphics::AddressMode::Clamp;
    return sampler;
}

graphics::TextureDesc SkyLightConvolvedCubeDesc(uint32 size) noexcept {
    graphics::TextureDesc desc;
    desc.dimension = graphics::TextureDimension::TextureCube;
    desc.width = size;
    desc.height = size;
    desc.mipLevels = SkyLightCubeMipCount(size);
    desc.format = SkyLightCubeFormat;
    desc.usage = graphics::TextureUsage::Storage;
    return desc;
}

GraphImportOptions SkyLightCubeImportOptions(uint32 size) noexcept {
    const graphics::TextureDesc desc = SkyLightConvolvedCubeDesc(size);
    GraphImportOptions options;
    options.mipLevels = desc.mipLevels;
    options.slices = graphics::TextureSliceCount(desc);
    return options;
}

uint32 SkyLightCubeMipCount(uint32 size) noexcept {
    uint32 count = 1;
    while ((1u << (count - 1)) < size) {
        ++count;
    }

    return count;
}

Result<void> OpenSkyLight(Allocator& allocator, ShaderSet& shaders,
                          const SharedConstantSlotTable& slots, SkyLightShaders& out) noexcept {
    const char* reason = nullptr;
    for (uint32 index = 0; index < SkyLightShaders::Count; ++index) {
        auto entry = shaders.FindEntry(SkyLightTypes[index].hash, shader::NoVertexInputType);
        if (!entry && index == SkyIrradianceRowsIndex) {
            Log::Error(LogRenderer,
                       "Renderer sky light has no {Type} in the engine shader set (recook the "
                       "engine shaders); surfaces with baked lighting get no sky light in the "
                       "forward passes: {Error}",
                       SkyLightTypes[index].name, ErrorCodeName(entry.Error()));
            continue;
        }

        if (!entry) {
            Log::Error(LogRenderer,
                       "Renderer sky light needs {Type} in the engine shader set (recook the "
                       "engine shaders): {Error}",
                       SkyLightTypes[index].name, ErrorCodeName(entry.Error()));
            return Result<void>::Failure(entry.Error());
        }

        const shader::ShaderBindingLayout* stages[] = {shaders.BindingLayout(entry.Value())};
        auto slotMap = SharedConstantSlotMap::Build(slots, stages, &reason);
        if (!slotMap) {
            Log::Error(LogRenderer,
                       "Renderer sky light {Type} shared constant map failed: {Reason}",
                       SkyLightTypes[index].name, reason != nullptr ? reason : "no reason");
            return Result<void>::Failure(slotMap.Error());
        }

        auto resourceMap = ShaderResourceMap::Build(
            allocator, shader::ShaderParameterLayoutOf<SkyLightParameters>(), stages,
            SkyLightBindingNames(index), &reason);
        if (!resourceMap) {
            Log::Error(LogRenderer, "Renderer sky light {Type} resource map failed: {Reason}",
                       SkyLightTypes[index].name, reason != nullptr ? reason : "no reason");
            return Result<void>::Failure(resourceMap.Error());
        }

        auto owned = UniquePtr<ShaderResourceMap>::TryMake(allocator, Move(resourceMap.Value()));
        if (!owned) {
            return Result<void>::Failure(owned.Error());
        }

        out.entries[index] = entry.Value();
        out.slotMaps[index] = slotMap.Value();
        out.resources[index] = Move(owned.Value());
    }

    // 실시간 capture 구름 합성 PS(44.5f절 VC6d1)다.
    auto vertex = shaders.FindEntry(FullscreenTriangleVertexType.hash, shader::NoVertexInputType);
    auto pixel = shaders.FindEntry(SkyCloudComposePixelType.hash, shader::NoVertexInputType);
    if (!vertex || !pixel) {
        Log::Error(LogRenderer,
                   "Renderer sky light needs FullscreenTriangleVertex and {Type} in the engine "
                   "shader set (recook the engine shaders): {Error}",
                   SkyCloudComposePixelType.name,
                   ErrorCodeName(!vertex ? vertex.Error() : pixel.Error()));
        return Result<void>::Failure(!vertex ? vertex.Error() : pixel.Error());
    }

    return OpenFullscreenPixelShader(allocator, shaders, slots, vertex.Value(), pixel.Value(),
                                     shader::ShaderParameterLayoutOf<SkyCloudComposeParameters>(),
                                     graphics::PipelineBindingNames{}, "sky light cloud compose",
                                     out.cloudCompose);
}

Result<GraphTexture> AddSkyCapturePass(RenderGraph& graph, PipelineCache& cache, ShaderSet& shaders,
                                       const SkyLightShaders& opened,
                                       const SkyLightCaptureInputs& inputs) noexcept {
    if (inputs.bindings == nullptr || inputs.size < MinSkyLightCubemapResolution ||
        inputs.size > MaxSkyLightCubemapResolution || (inputs.size & (inputs.size - 1)) != 0 ||
        !(inputs.exposure > 0.0f) || inputs.faceCount == 0 ||
        inputs.firstFace + inputs.faceCount > CubeFaceCount) {
        Log::Error(LogRenderer,
                   "Renderer sky light capture inputs are invalid (bindings, cube size {Size}, "
                   "exposure or faces {First}+{Count}); the sky light is not captured",
                   inputs.size, inputs.firstFace, inputs.faceCount);
        return Result<GraphTexture>::Failure(ErrorCode::InvalidArgument);
    }

    if (inputs.cloudShadow.maps[0].IsNull() || inputs.cloudShadow.maps[1].IsNull() ||
        inputs.cloudShadow.skyAo.IsNull() || inputs.cloudShadow.sampling.IsNull()) {
        Log::Error(LogRenderer, "Renderer sky light capture needs both cloud shadow maps and the "
                                "cloud sky AO map (black when absent) and the cloud shadow "
                                "sampling buffer; the sky light is not captured");
        return Result<GraphTexture>::Failure(ErrorCode::InvalidArgument);
    }

    auto pipeline = SkyLightPipeline(cache, shaders, opened, SkyCaptureIndex, "capture");
    if (!pipeline) {
        return Result<GraphTexture>::Failure(pipeline.Error());
    }

    auto capture = inputs.captureTarget.IsNull()
                       ? CreateSkyCaptureCube(graph, inputs.size)
                       : Result<GraphTexture>::Success(inputs.captureTarget);
    if (!capture) {
        return capture;
    }

    GraphTexture transmittance = inputs.transmittanceLut;
    GraphTexture multiScattering = inputs.multiScatteringLut;
    GraphTexture distantSkyLight = inputs.distantSkyLightLut;
    if (transmittance.IsNull() || multiScattering.IsNull() || distantSkyLight.IsNull()) {
        auto black = CreateSkyAtmosphereBlackLut(graph, "SkyLightBlackLut");
        if (!black) {
            return black;
        }

        transmittance = transmittance.IsNull() ? black.Value() : transmittance;
        multiScattering = multiScattering.IsNull() ? black.Value() : multiScattering;
        distantSkyLight = distantSkyLight.IsNull() ? black.Value() : distantSkyLight;
    }

    auto write = SkyCubeWriteView(graph, capture.Value(), 0);
    SkyLightParameters* parameters = graph.AllocateParameters<SkyLightParameters>();
    if (!write || parameters == nullptr) {
        return Result<GraphTexture>::Failure(!write ? write.Error() : ErrorCode::OutOfMemory);
    }

    parameters->transmittanceLut.texture = transmittance;
    parameters->multiScatteringLut.texture = multiScattering;
    parameters->skyDistantLightLut.texture = distantSkyLight;
    parameters->captureTarget.view = write.Value();
    FillCloudShadowMapResources(inputs.cloudShadow.maps, parameters->cloudShadowMaps);
    FillCloudSkyAoMapResource(inputs.cloudShadow.skyAo, parameters->cloudSkyAoMap);
    parameters->cloudShadowSamplingData.view = inputs.cloudShadow.sampling;
    GraphPassAccesses accesses(graph);
    AddCloudShadowMapAccesses(inputs.cloudShadow.maps, graphics::ResourceAccess::SrvCompute,
                              accesses);
    AddCloudSkyAoMapAccess(inputs.cloudShadow.maps, inputs.cloudShadow.skyAo,
                           graphics::ResourceAccess::SrvCompute, accesses);
    accesses.BufferView(inputs.cloudShadow.sampling, graphics::ResourceAccess::SrvCompute);
    accesses.Texture(transmittance, graphics::ResourceAccess::SrvCompute);
    if (!(multiScattering == transmittance)) {
        accesses.Texture(multiScattering, graphics::ResourceAccess::SrvCompute);
    }

    if (!(distantSkyLight == transmittance) && !(distantSkyLight == multiScattering)) {
        accesses.Texture(distantSkyLight, graphics::ResourceAccess::SrvCompute);
    }

    accesses.TextureView(write.Value(), graphics::ResourceAccess::UavCompute);
    SkyLightRecord record(*inputs.bindings);
    record.what = "capture";
    record.constants.capture = {static_cast<float>(inputs.size), inputs.exposure,
                                inputs.fog ? 1.0f : 0.0f, inputs.atmosphere ? 1.0f : 0.0f};
    record.constants.lowerHemisphere = {inputs.lowerHemisphere.x, inputs.lowerHemisphere.y,
                                        inputs.lowerHemisphere.z, inputs.lowerHemisphere.w};
    record.constants.target = {0u, inputs.firstFace, 0u, 0u};
    record.groups = GroupCountFor(inputs.size, inputs.size, SkyLightGroupSide, SkyLightGroupSide);
    record.groups.z = inputs.faceCount;
    if (auto added = AddSkyLightPass(graph, opened, SkyCaptureIndex, pipeline.Value(), accesses,
                                     parameters, record, SkyCapturePassName);
        !added) {
        return Result<GraphTexture>::Failure(added.Error());
    }

    return capture;
}

Result<void> AddSkyCloudComposePass(RenderGraph& graph, PipelineCache& cache, ShaderSet& shaders,
                                    const SkyLightShaders& opened,
                                    const SkyCloudComposeInputs& inputs) noexcept {
    if (inputs.bindings == nullptr || inputs.capture.IsNull() || inputs.face >= CubeFaceCount ||
        !opened.cloudCompose.IsOpen() || !(inputs.exposure > 0.0f)) {
        Log::Error(LogRenderer,
                   "Renderer sky light cloud compose inputs are invalid (bindings, capture cube, "
                   "face {Face}, exposure or shader); the face is not composed",
                   inputs.face);
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (!ValidSkyCubeSize(inputs.size, "cloud compose")) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const bool cloud = !inputs.cloud.IsNull();
    if (!cloud && inputs.lowerHemisphere.w < 0.0f) {
        return Result<void>::Success();
    }

    auto request =
        FullscreenPipelineRequest(shaders, opened.cloudCompose.entry, SkyLightCubeFormat);
    if (!request) {
        return Result<void>::Failure(request.Error());
    }

    // dst.rgb = out.rgb + dst.rgb × out.a(UE ApplyLowerHemisphereColor — CW_RGB, BF_One·
    // BF_SourceAlpha)다.
    GraphicsPipelineRequest pipeline = request.Value();
    pipeline.state.drawConstantBytes = sizeof(SkyLightPassConstants);
    graphics::ColorTargetBlend blend;
    blend.enable = true;
    blend.sourceColor = graphics::BlendFactor::One;
    blend.destinationColor = graphics::BlendFactor::SourceAlpha;
    blend.sourceAlpha = graphics::BlendFactor::Zero;
    blend.destinationAlpha = graphics::BlendFactor::One;
    blend.writeMask = graphics::ColorWriteMask::Red | graphics::ColorWriteMask::Green |
                      graphics::ColorWriteMask::Blue;
    SetBlend(pipeline.state, blend);
    auto handle = cache.FindOrCreate(pipeline);
    if (!handle) {
        Log::Error(LogRenderer,
                   "Renderer sky light cloud compose pipeline could not be created: {Error}",
                   ErrorCodeName(handle.Error()));
        return Result<void>::Failure(handle.Error());
    }

    GraphTexture source = inputs.cloud;
    if (!cloud) {
        auto none = CreateSkyCloudNoneTexture(graph);
        if (!none) {
            return SkyGraphFailure<void>("cloud compose", none.Error());
        }

        source = none.Value();
    }

    auto* parameters = graph.AllocateParameters<SkyCloudComposeParameters>();
    auto failures = graph.Arena().TryNew<uint32>(0u);
    if (parameters == nullptr || !failures) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    parameters->skyCloudColor.texture = source;
    parameters->skyCloudColor.sampler =
        SamplerOverride::Of(SkyClampSampler(graphics::Filter::Bilinear));
    GraphColorTarget color;
    color.texture = inputs.capture;
    color.load = GraphLoadAction::Load;
    color.mipLevel = 0;
    color.slice = inputs.face;
    GraphPassAccesses accesses(graph);
    accesses.ColorTarget(color).Texture(source, graphics::ResourceAccess::SrvGraphics);
    SkyCloudComposeRecord record(*inputs.bindings);
    record.slotMap = opened.cloudCompose.slotMap;
    record.resourceMap = opened.cloudCompose.resourceMap.Get();
    record.parameters = parameters;
    record.pipeline = handle.Value();
    record.constants.capture = {static_cast<float>(inputs.size), inputs.exposure, 0.0f, 0.0f};
    record.constants.lowerHemisphere = {inputs.lowerHemisphere.x, inputs.lowerHemisphere.y,
                                        inputs.lowerHemisphere.z, inputs.lowerHemisphere.w};
    record.constants.reflection = {static_cast<float>(inputs.face), cloud ? 1.0f : 0.0f, 0.0f,
                                   0.0f};
    record.size = inputs.size;
    record.failures = failures.Value();
    auto added = graph.AddPass(
        SkyCloudComposePassName, GraphPassKind::Raster, GraphPassFlags::None, accesses,
        [record](GraphPassContext& pass) noexcept { ExecuteSkyCloudCompose(pass, record); });
    return added ? Result<void>::Success() : Result<void>::Failure(added.Error());
}

Result<GraphTexture> AddSkyCubemapCopyPass(RenderGraph& graph, PipelineCache& cache,
                                           ShaderSet& shaders, const SkyLightShaders& opened,
                                           const SkyLightCaptureInputs& inputs) noexcept {
    if (inputs.bindings == nullptr || inputs.specifiedCubemap.IsNull()) {
        Log::Error(LogRenderer, "Renderer sky light cubemap copy inputs are invalid (bindings or "
                                "source cubemap); the sky light is not captured");
        return Result<GraphTexture>::Failure(ErrorCode::InvalidArgument);
    }

    if (!ValidSkyCubeSize(inputs.size, "cubemap copy")) {
        return Result<GraphTexture>::Failure(ErrorCode::InvalidArgument);
    }

    auto pipeline = SkyLightPipeline(cache, shaders, opened, SkyCubemapCopyIndex, "cubemap copy");
    if (!pipeline) {
        return Result<GraphTexture>::Failure(pipeline.Error());
    }

    auto capture = CreateSkyCaptureCube(graph, inputs.size);
    if (!capture) {
        return capture;
    }

    // 원본 mip 0만 표본한다(UE TextureCubeSampleLevel(…, 0) — 축소 mip은 capture가 다시 만든다).
    graphics::TextureViewDesc sourceDesc;
    sourceDesc.firstMip = 0;
    sourceDesc.mipCount = 1;
    auto source = graph.CreateTextureView(inputs.specifiedCubemap, sourceDesc);
    auto write = SkyCubeWriteView(graph, capture.Value(), 0);
    SkyLightParameters* parameters = graph.AllocateParameters<SkyLightParameters>();
    if (!source || !write || parameters == nullptr) {
        return SkyGraphFailure<GraphTexture>("cubemap copy", !source  ? source.Error()
                                                             : !write ? write.Error()
                                                                      : ErrorCode::OutOfMemory);
    }

    // UE SF_Bilinear clamp다(CopyCubemapToScratchCubemapInner).
    parameters->cubeSource.view = source.Value();
    parameters->cubeSource.sampler =
        SamplerOverride::Of(SkyClampSampler(graphics::Filter::Bilinear));
    parameters->captureTarget.view = write.Value();
    GraphPassAccesses accesses(graph);
    accesses.TextureView(source.Value(), graphics::ResourceAccess::SrvCompute)
        .TextureView(write.Value(), graphics::ResourceAccess::UavCompute);
    const double radians = math::DegreesToRadians(static_cast<double>(inputs.sourceCubemapAngle));
    SkyLightRecord record(*inputs.bindings);
    record.what = "cubemap copy";
    record.constants.capture = {static_cast<float>(inputs.size), 1.0f, 0.0f, 0.0f};
    record.constants.lowerHemisphere = {inputs.lowerHemisphere.x, inputs.lowerHemisphere.y,
                                        inputs.lowerHemisphere.z, inputs.lowerHemisphere.w};
    record.constants.sourceRotation = {static_cast<float>(math::Sin(radians)),
                                       static_cast<float>(math::Cos(radians)), 0.0f, 0.0f};
    record.sourceDesc = sourceDesc;
    record.sourceRange = true;
    record.groups = GroupCountFor(inputs.size, inputs.size, SkyLightGroupSide, SkyLightGroupSide);
    record.groups.z = CubeFaceCount;
    if (auto added = AddSkyLightPass(graph, opened, SkyCubemapCopyIndex, pipeline.Value(), accesses,
                                     parameters, record, SkyCubemapCopyPassName);
        !added) {
        return Result<GraphTexture>::Failure(added.Error());
    }

    return capture;
}

Result<GraphTexture> ImportSkyLightSpecifiedCubemap(const graphics::Device& device,
                                                    RenderHandleTable& handles, RenderGraph& graph,
                                                    RenderTextureRef cubemap,
                                                    uint32 mips) noexcept {
    if (cubemap.IsNull() || mips == 0) {
        Log::Error(LogRenderer,
                   "Renderer got a specified sky cubemap without a texture or mips ({Mips}); the "
                   "sky light is not captured",
                   mips);
        return Result<GraphTexture>::Failure(ErrorCode::InvalidArgument);
    }

    const RenderHandle handle{cubemap.slot};
    if (auto texture = handles.Texture(handle); texture) {
        const auto shape = device.GetTextureSubresources(texture.Value());
        if (shape && (shape.Value().mipLevels != mips || shape.Value().slices != CubeFaceCount)) {
            Log::Error(LogRenderer,
                       "Renderer got a specified sky cubemap declared with {Mips} mips x {Faces} "
                       "faces but the texture has {TextureMips} x {TextureFaces}; the cubemap is "
                       "not captured",
                       mips, CubeFaceCount, shape.Value().mipLevels, shape.Value().slices);
            return Result<GraphTexture>::Failure(ErrorCode::InvalidArgument);
        }
    }

    GraphImportOptions options;
    options.mipLevels = mips;
    options.slices = CubeFaceCount;
    return graph.ImportTexture(handle, "SkyLightSpecifiedCubemap", options);
}

Result<void> AddSkyCubeDownsamplePasses(RenderGraph& graph, PipelineCache& cache,
                                        ShaderSet& shaders, const SkyLightShaders& opened,
                                        const SharedConstantBindings& bindings,
                                        GraphTexture capture, uint32 size,
                                        graphics::Filter sourceFilter) noexcept {
    if (!ValidSkyCubeSize(size, "downsample")) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto pipeline = SkyLightPipeline(cache, shaders, opened, SkyDownsampleIndex, "downsample");
    if (!pipeline) {
        return Result<void>::Failure(pipeline.Error());
    }

    const uint32 mipCount = SkyLightCubeMipCount(size);
    for (uint32 mip = 1; mip < mipCount; ++mip) {
        graphics::TextureViewDesc sourceDesc;
        sourceDesc.firstMip = mip - 1;
        sourceDesc.mipCount = 1;
        auto source = graph.CreateTextureView(capture, sourceDesc);
        auto write = SkyCubeWriteView(graph, capture, mip);
        SkyLightParameters* parameters = graph.AllocateParameters<SkyLightParameters>();
        if (!source || !write || parameters == nullptr) {
            return SkyGraphFailure<void>("downsample", !source  ? source.Error()
                                                       : !write ? write.Error()
                                                                : ErrorCode::OutOfMemory);
        }

        parameters->cubeSource.view = source.Value();
        parameters->cubeSource.sampler = SamplerOverride::Of(SkyClampSampler(sourceFilter));
        parameters->cubeTarget.view = write.Value();
        GraphPassAccesses accesses(graph);
        accesses.TextureView(source.Value(), graphics::ResourceAccess::SrvCompute)
            .TextureView(write.Value(), graphics::ResourceAccess::UavCompute);
        const uint32 mipSize = size >> mip;
        SkyLightRecord record(bindings);
        record.what = "downsample";
        record.constants.mip = {mip, mipCount, mipSize, 0u};
        record.sourceDesc = sourceDesc;
        record.sourceRange = true;
        record.groups = GroupCountFor(mipSize, mipSize, SkyLightGroupSide, SkyLightGroupSide);
        record.groups.z = CubeFaceCount;
        if (auto added = AddSkyLightPass(graph, opened, SkyDownsampleIndex, pipeline.Value(),
                                         accesses, parameters, record, SkyDownsamplePassName);
            !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<GraphTexture> AddSkyCubeFilterPasses(RenderGraph& graph, PipelineCache& cache,
                                            ShaderSet& shaders, const SkyLightShaders& opened,
                                            const SharedConstantBindings& bindings,
                                            GraphTexture capture, uint32 size) noexcept {
    if (!ValidSkyCubeSize(size, "filter")) {
        return Result<GraphTexture>::Failure(ErrorCode::InvalidArgument);
    }

    auto pipeline = SkyLightPipeline(cache, shaders, opened, SkyFilterIndex, "filter");
    if (!pipeline) {
        return Result<GraphTexture>::Failure(pipeline.Error());
    }

    const graphics::TextureDesc desc = SkyLightConvolvedCubeDesc(size);
    auto convolved = graph.CreateTexture(desc, "SkyLightConvolvedCube");
    if (!convolved) {
        return SkyGraphFailure<GraphTexture>("filter", convolved.Error());
    }

    if (auto filtered =
            AddSkyCubeFilterRange(graph, cache, shaders, opened, bindings, capture,
                                  convolved.Value(), size, 0, desc.mipLevels, 0, CubeFaceCount);
        !filtered) {
        return Result<GraphTexture>::Failure(filtered.Error());
    }

    return convolved;
}

Result<void> AddSkyCubeFilterRange(RenderGraph& graph, PipelineCache& cache, ShaderSet& shaders,
                                   const SkyLightShaders& opened,
                                   const SharedConstantBindings& bindings, GraphTexture capture,
                                   GraphTexture convolved, uint32 size, uint32 firstMip,
                                   uint32 mipCount, uint32 firstFace, uint32 faceCount) noexcept {
    if (!ValidSkyCubeSize(size, "filter")) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const uint32 cubeMips = SkyLightCubeMipCount(size);
    if (mipCount == 0 || firstMip + mipCount > cubeMips || faceCount == 0 ||
        firstFace + faceCount > CubeFaceCount) {
        Log::Error(LogRenderer,
                   "Renderer sky light filter range is invalid (mips {FirstMip}+{MipCount} of "
                   "{CubeMips}, faces {FirstFace}+{FaceCount}); the sky light is not filtered",
                   firstMip, mipCount, cubeMips, firstFace, faceCount);
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto pipeline = SkyLightPipeline(cache, shaders, opened, SkyFilterIndex, "filter");
    if (!pipeline) {
        return Result<void>::Failure(pipeline.Error());
    }

    auto source = graph.CreateTextureView(capture, graphics::TextureViewDesc{});
    if (!source) {
        return SkyGraphFailure<void>("filter", source.Error());
    }

    for (uint32 mip = firstMip; mip < firstMip + mipCount; ++mip) {
        auto write = SkyCubeWriteView(graph, convolved, mip);
        SkyLightParameters* parameters = graph.AllocateParameters<SkyLightParameters>();
        if (!write || parameters == nullptr) {
            return SkyGraphFailure<void>("filter", !write ? write.Error() : ErrorCode::OutOfMemory);
        }

        parameters->cubeSource.view = source.Value();
        parameters->cubeSource.sampler = SamplerOverride::Of(SkyPointSampler());
        parameters->cubeTarget.view = write.Value();
        GraphPassAccesses accesses(graph);
        accesses.TextureView(source.Value(), graphics::ResourceAccess::SrvCompute)
            .TextureView(write.Value(), graphics::ResourceAccess::UavCompute);
        const uint32 mipSize = size >> mip;
        SkyLightRecord record(bindings);
        record.what = "filter";
        record.constants.mip = {mip, cubeMips, mipSize, 0u};
        record.constants.target = {0u, firstFace, 0u, 0u};
        record.groups = GroupCountFor(mipSize, mipSize, SkyLightGroupSide, SkyLightGroupSide);
        record.groups.z = faceCount;
        if (auto added = AddSkyLightPass(graph, opened, SkyFilterIndex, pipeline.Value(), accesses,
                                         parameters, record, SkyFilterPassName);
            !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<GraphTexture> AddSkyIrradiancePass(RenderGraph& graph, PipelineCache& cache,
                                          ShaderSet& shaders, const SkyLightShaders& opened,
                                          const SharedConstantBindings& bindings,
                                          GraphTexture convolved, uint32 size) noexcept {
    if (!ValidSkyCubeSize(size, "irradiance")) {
        return Result<GraphTexture>::Failure(ErrorCode::InvalidArgument);
    }

    auto pipeline = SkyLightPipeline(cache, shaders, opened, SkyIrradianceIndex, "irradiance");
    if (!pipeline) {
        return Result<GraphTexture>::Failure(pipeline.Error());
    }

    graphics::TextureDesc desc;
    desc.width = SkyIrradianceElementCount;
    desc.height = 1;
    desc.format = SkyIrradianceFormat;
    desc.usage = graphics::TextureUsage::Storage;
    auto irradiance = graph.CreateTexture(desc, "SkyLightIrradiance");
    if (!irradiance) {
        return SkyGraphFailure<GraphTexture>("irradiance", irradiance.Error());
    }

    graphics::TextureViewDesc writeDesc;
    writeDesc.access = graphics::ViewAccess::ReadWrite;
    auto write = graph.CreateTextureView(irradiance.Value(), writeDesc);
    auto source = graph.CreateTextureView(convolved, graphics::TextureViewDesc{});
    SkyLightParameters* parameters = graph.AllocateParameters<SkyLightParameters>();
    if (!write || !source || parameters == nullptr) {
        return SkyGraphFailure<GraphTexture>("irradiance", !write    ? write.Error()
                                                           : !source ? source.Error()
                                                                     : ErrorCode::OutOfMemory);
    }

    parameters->cubeSource.view = source.Value();
    parameters->cubeSource.sampler = SamplerOverride::Of(SkyPointSampler());
    parameters->irradianceTarget.view = write.Value();
    GraphPassAccesses accesses(graph);
    accesses.TextureView(source.Value(), graphics::ResourceAccess::SrvCompute)
        .TextureView(write.Value(), graphics::ResourceAccess::UavCompute);
    SkyLightRecord record(bindings);
    record.what = "irradiance";
    // UE: 16×16 face mip(log₂N − 4)을 읽는다(RTC:1170).
    const uint32 mipCount = SkyLightCubeMipCount(size);
    record.constants.mip = {mipCount - 1 - SkyIrradianceSourceSizeLog2, mipCount, 0u, 0u};
    record.groups = ComputeGroupCount{1, 1, 1};
    if (auto added = AddSkyLightPass(graph, opened, SkyIrradianceIndex, pipeline.Value(), accesses,
                                     parameters, record, SkyIrradiancePassName);
        !added) {
        return Result<GraphTexture>::Failure(added.Error());
    }

    return irradiance;
}

Result<SkyLightCaptureOutputs>
AddSkyLightCapturePasses(RenderGraph& graph, PipelineCache& cache, ShaderSet& shaders,
                         const SkyLightShaders& opened,
                         const SkyLightCaptureInputs& inputs) noexcept {
    // 지정 cube면 원본 복사가 mip 0을 채운다(30.3절 RS7b5b — 이후 단계는 같다).
    auto capture = inputs.specifiedCubemap.IsNull()
                       ? AddSkyCapturePass(graph, cache, shaders, opened, inputs)
                       : AddSkyCubemapCopyPass(graph, cache, shaders, opened, inputs);
    if (!capture) {
        return Result<SkyLightCaptureOutputs>::Failure(capture.Error());
    }

    // capture CS 뒤 아래 반구는 합성 PS가 덮는다(44.5f절 VC6d1 — UE ApplyLowerHemisphereColor,
    // 구름 없음). 덮지 않으면(w 음수) pass가 없다.
    if (inputs.specifiedCubemap.IsNull() && inputs.lowerHemisphere.w >= 0.0f) {
        for (uint32 face = 0; face < CubeFaceCount; ++face) {
            SkyCloudComposeInputs compose;
            compose.bindings = inputs.bindings;
            compose.capture = capture.Value();
            compose.face = face;
            compose.size = inputs.size;
            compose.exposure = inputs.exposure;
            compose.lowerHemisphere = inputs.lowerHemisphere;
            if (auto composed = AddSkyCloudComposePass(graph, cache, shaders, opened, compose);
                !composed) {
                return Result<SkyLightCaptureOutputs>::Failure(composed.Error());
            }
        }
    }

    return AddSkyLightFilterPasses(graph, cache, shaders, opened, *inputs.bindings, capture.Value(),
                                   inputs.size);
}

Result<GraphTexture> CreateSkyLightCaptureCube(RenderGraph& graph, uint32 size) noexcept {
    if (!ValidSkyCubeSize(size, "sky light scene capture")) {
        return Result<GraphTexture>::Failure(ErrorCode::InvalidArgument);
    }

    auto cube = CreateSkyCaptureCube(graph, size);
    if (!cube) {
        return SkyGraphFailure<GraphTexture>("sky light scene capture", cube.Error());
    }

    return cube;
}

Result<SkyLightCaptureOutputs> AddSkyLightFilterPasses(RenderGraph& graph, PipelineCache& cache,
                                                       ShaderSet& shaders,
                                                       const SkyLightShaders& opened,
                                                       const SharedConstantBindings& bindings,
                                                       GraphTexture capture, uint32 size) noexcept {
    if (auto downsampled =
            AddSkyCubeDownsamplePasses(graph, cache, shaders, opened, bindings, capture, size);
        !downsampled) {
        return Result<SkyLightCaptureOutputs>::Failure(downsampled.Error());
    }

    auto convolved = AddSkyCubeFilterPasses(graph, cache, shaders, opened, bindings, capture, size);
    if (!convolved) {
        return Result<SkyLightCaptureOutputs>::Failure(convolved.Error());
    }

    auto irradiance =
        AddSkyIrradiancePass(graph, cache, shaders, opened, bindings, convolved.Value(), size);
    if (!irradiance) {
        return Result<SkyLightCaptureOutputs>::Failure(irradiance.Error());
    }

    return Result<SkyLightCaptureOutputs>::Success(
        SkyLightCaptureOutputs{capture, convolved.Value(), irradiance.Value()});
}

Result<GraphTexture> CreateReflectionCaptureBlackArray(RenderGraph& graph) noexcept {
    graphics::TextureDesc desc;
    desc.dimension = graphics::TextureDimension::TextureCubeArray;
    desc.width = 1;
    desc.height = 1;
    desc.arraySize = 1;
    desc.format = SkyLightCubeFormat;
    desc.usage = graphics::TextureUsage::Sampled;
    auto texture = graph.CreateTexture(desc, "ReflectionCaptureBlackArray");
    if (!texture) {
        return SkyGraphFailure<GraphTexture>("reflection black array", texture.Error());
    }

    const uint16 black[CubeFaceCount * 4] = {};
    if (auto uploaded = graph.UploadTexture(
            texture.Value(), 0,
            Span<const uint8>(reinterpret_cast<const uint8*>(black), sizeof(black)));
        !uploaded) {
        return SkyGraphFailure<GraphTexture>("reflection black array", uploaded.Error());
    }

    return texture;
}

Result<GraphTexture> CreateReflectionCaptureScratch(RenderGraph& graph, uint32 size) noexcept {
    if (!ValidSkyCubeSize(size, "reflection capture")) {
        return Result<GraphTexture>::Failure(ErrorCode::InvalidArgument);
    }

    graphics::TextureDesc desc;
    desc.dimension = graphics::TextureDimension::TextureCube;
    desc.width = size;
    desc.height = size;
    desc.mipLevels = SkyLightCubeMipCount(size);
    desc.format = SkyLightCubeFormat;
    desc.usage = graphics::TextureUsage::Storage;
    auto scratch = graph.CreateTexture(desc, "ReflectionCaptureCube");
    if (!scratch) {
        return SkyGraphFailure<GraphTexture>("reflection capture", scratch.Error());
    }

    return scratch;
}

graphics::TextureDesc ReflectionCaptureArrayDesc(uint32 size, uint32 cubes) noexcept {
    graphics::TextureDesc desc;
    desc.dimension = graphics::TextureDimension::TextureCubeArray;
    desc.width = size;
    desc.height = size;
    desc.arraySize = cubes;
    desc.mipLevels = SkyLightCubeMipCount(size);
    desc.format = SkyLightCubeFormat;
    desc.usage = graphics::TextureUsage::Storage;
    return desc;
}

GraphImportOptions ReflectionCaptureArrayImportOptions(uint32 size, uint32 cubes) noexcept {
    const graphics::TextureDesc desc = ReflectionCaptureArrayDesc(size, cubes);
    GraphImportOptions options;
    options.mipLevels = desc.mipLevels;
    options.slices = graphics::TextureSliceCount(desc);
    return options;
}

void SetReflectionCaptureDepth(const Mat4d& viewToClip,
                               ReflectionCaptureFaceInputs& inputs) noexcept {
    // clip z = z · P22 + P32, w = z라서 device = P22 + P32 ÷ z다.
    inputs.depthScale = static_cast<float>(viewToClip.At(3, 2));
    inputs.depthOffset = static_cast<float>(-viewToClip.At(2, 2));
}

Result<void> AddReflectionCaptureFacePass(RenderGraph& graph, PipelineCache& cache,
                                          ShaderSet& shaders, const SkyLightShaders& opened,
                                          const ReflectionCaptureFaceInputs& inputs) noexcept {
    if (inputs.bindings == nullptr || inputs.face >= CubeFaceCount ||
        !ValidSkyCubeSize(inputs.size, "reflection capture face")) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto pipeline =
        SkyLightPipeline(cache, shaders, opened, ReflectionFaceIndex, "reflection face");
    if (!pipeline) {
        return Result<void>::Failure(pipeline.Error());
    }

    auto write = SkyCubeWriteView(graph, inputs.scratch, 0);
    SkyLightParameters* parameters = graph.AllocateParameters<SkyLightParameters>();
    if (!write || parameters == nullptr) {
        return SkyGraphFailure<void>("reflection face",
                                     !write ? write.Error() : ErrorCode::OutOfMemory);
    }

    parameters->captureSceneColor.texture = inputs.sceneColor;
    parameters->captureSceneDepth.texture = inputs.sceneDepth;
    parameters->captureTarget.view = write.Value();
    GraphPassAccesses accesses(graph);
    accesses.Texture(inputs.sceneColor, graphics::ResourceAccess::SrvCompute)
        .Texture(inputs.sceneDepth, graphics::ResourceAccess::SrvCompute)
        .TextureView(write.Value(), graphics::ResourceAccess::UavCompute);
    SkyLightRecord record(*inputs.bindings);
    record.what = "reflection face";
    record.constants.capture = {static_cast<float>(inputs.size), 1.0f, inputs.depthOffset, 0.0f};
    record.constants.reflection = {static_cast<float>(inputs.face), inputs.depthScale,
                                   inputs.skyLightPresent ? 1.0f : 0.0f,
                                   inputs.skyDistanceThreshold};
    record.constants.lowerHemisphere = {inputs.lowerHemisphere.x, inputs.lowerHemisphere.y,
                                        inputs.lowerHemisphere.z, inputs.lowerHemisphere.w};
    record.groups = GroupCountFor(inputs.size, inputs.size, SkyLightGroupSide, SkyLightGroupSide);
    return AddSkyLightPass(graph, opened, ReflectionFaceIndex, pipeline.Value(), accesses,
                           parameters, record, ReflectionFacePassName);
}

Result<void> AddReflectionCaptureFilterPasses(RenderGraph& graph, PipelineCache& cache,
                                              ShaderSet& shaders, const SkyLightShaders& opened,
                                              const SharedConstantBindings& bindings,
                                              GraphTexture scratch, uint32 size,
                                              GraphTexture cubeArray, uint32 slot) noexcept {
    if (!ValidSkyCubeSize(size, "reflection filter")) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto pipeline = SkyLightPipeline(cache, shaders, opened, SkyFilterIndex, "reflection filter");
    if (!pipeline) {
        return Result<void>::Failure(pipeline.Error());
    }

    const uint32 mipCount = SkyLightCubeMipCount(size);
    auto source = graph.CreateTextureView(scratch, graphics::TextureViewDesc{});
    if (!source) {
        return SkyGraphFailure<void>("reflection filter", source.Error());
    }

    for (uint32 mip = 0; mip < mipCount; ++mip) {
        // 대상은 cube array의 slot 층 6개(2D 배열 view — 필터 CS의 cubeTarget)다.
        graphics::TextureViewDesc writeDesc;
        writeDesc.firstMip = mip;
        writeDesc.mipCount = 1;
        writeDesc.firstSlice = slot * CubeFaceCount;
        writeDesc.sliceCount = CubeFaceCount;
        writeDesc.access = graphics::ViewAccess::ReadWrite;
        writeDesc.dimension = graphics::TextureViewDimension::Texture2DArray;
        auto write = graph.CreateTextureView(cubeArray, writeDesc);
        SkyLightParameters* parameters = graph.AllocateParameters<SkyLightParameters>();
        if (!write || parameters == nullptr) {
            return SkyGraphFailure<void>("reflection filter",
                                         !write ? write.Error() : ErrorCode::OutOfMemory);
        }

        parameters->cubeSource.view = source.Value();
        parameters->cubeSource.sampler =
            SamplerOverride::Of(SkyClampSampler(graphics::Filter::Trilinear));
        parameters->cubeTarget.view = write.Value();
        GraphPassAccesses accesses(graph);
        accesses.TextureView(source.Value(), graphics::ResourceAccess::SrvCompute)
            .TextureView(write.Value(), graphics::ResourceAccess::UavCompute);
        const uint32 mipSize = size >> mip;
        SkyLightRecord record(bindings);
        record.what = "reflection filter";
        record.constants.mip = {mip, mipCount, mipSize, 0u};
        record.targetDesc = writeDesc;
        record.targetRange = true;
        record.groups = GroupCountFor(mipSize, mipSize, SkyLightGroupSide, SkyLightGroupSide);
        record.groups.z = CubeFaceCount;
        if (auto added = AddSkyLightPass(graph, opened, SkyFilterIndex, pipeline.Value(), accesses,
                                         parameters, record, ReflectionFilterPassName);
            !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> AddReflectionCaptureBrightnessPass(RenderGraph& graph, PipelineCache& cache,
                                                ShaderSet& shaders, const SkyLightShaders& opened,
                                                const SharedConstantBindings& bindings,
                                                GraphTexture cube, uint32 size,
                                                GraphBuffer brightness, uint32 slot) noexcept {
    if (!ValidSkyCubeSize(size, "reflection brightness")) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto pipeline = SkyLightPipeline(cache, shaders, opened, ReflectionBrightnessIndex,
                                     "reflection brightness");
    if (!pipeline) {
        return Result<void>::Failure(pipeline.Error());
    }

    graphics::BufferViewDesc writeDesc;
    writeDesc.format = graphics::PixelFormat::R32Uint;
    writeDesc.access = graphics::ViewAccess::ReadWrite;
    auto source = graph.CreateTextureView(cube, graphics::TextureViewDesc{});
    auto write = graph.CreateBufferView(brightness, writeDesc);
    SkyLightParameters* parameters = graph.AllocateParameters<SkyLightParameters>();
    if (!source || !write || parameters == nullptr) {
        return SkyGraphFailure<void>("reflection brightness", !source  ? source.Error()
                                                              : !write ? write.Error()
                                                                       : ErrorCode::OutOfMemory);
    }

    parameters->cubeSource.view = source.Value();
    parameters->cubeSource.sampler = SamplerOverride::Of(SkyClampSampler(graphics::Filter::Point));
    parameters->reflectionBrightnessTarget.view = write.Value();
    GraphPassAccesses accesses(graph);
    accesses.TextureView(source.Value(), graphics::ResourceAccess::SrvCompute)
        .BufferView(write.Value(), graphics::ResourceAccess::UavCompute);
    SkyLightRecord record(bindings);
    record.what = "reflection brightness";
    record.constants.mip = {slot, SkyLightCubeMipCount(size), 0u, 0u};
    record.groups.x = 1;
    record.groups.y = 1;
    record.groups.z = 1;
    return AddSkyLightPass(graph, opened, ReflectionBrightnessIndex, pipeline.Value(), accesses,
                           parameters, record, ReflectionBrightnessPassName);
}

Result<GraphBuffer> AddSkyIrradianceRowsPass(RenderGraph& graph, PipelineCache& cache,
                                             ShaderSet& shaders, const SkyLightShaders& opened,
                                             const SharedConstantBindings& bindings,
                                             GraphTexture irradiance) noexcept {
    if (!opened.resources[SkyIrradianceRowsIndex]) {
        return Result<GraphBuffer>::Success(GraphBuffer{});
    }

    auto pipeline =
        SkyLightPipeline(cache, shaders, opened, SkyIrradianceRowsIndex, "irradiance rows");
    if (!pipeline) {
        return Result<GraphBuffer>::Failure(pipeline.Error());
    }

    graphics::BufferDesc desc;
    desc.size = uint64{SkyIrradianceElementCount} * sizeof(shader::ShaderFloat4);
    desc.usage = graphics::BufferUsage::ShaderRead | graphics::BufferUsage::ShaderWrite;
    auto rows = graph.CreateBuffer(desc, "SkyLightIrradianceRows");
    if (!rows) {
        return SkyGraphFailure<GraphBuffer>("irradiance rows", rows.Error());
    }

    graphics::BufferViewDesc writeDesc;
    writeDesc.format = graphics::PixelFormat::R32Uint;
    writeDesc.access = graphics::ViewAccess::ReadWrite;
    auto write = graph.CreateBufferView(rows.Value(), writeDesc);
    SkyLightParameters* parameters = graph.AllocateParameters<SkyLightParameters>();
    if (!write || parameters == nullptr) {
        return SkyGraphFailure<GraphBuffer>("irradiance rows",
                                            !write ? write.Error() : ErrorCode::OutOfMemory);
    }

    parameters->irradianceSource.texture = irradiance;
    parameters->irradianceRowsTarget.view = write.Value();
    GraphPassAccesses accesses(graph);
    accesses.Texture(irradiance, graphics::ResourceAccess::SrvCompute)
        .BufferView(write.Value(), graphics::ResourceAccess::UavCompute);
    SkyLightRecord record(bindings);
    record.what = "irradiance rows";
    record.groups.x = 1;
    record.groups.y = 1;
    record.groups.z = 1;
    if (auto added = AddSkyLightPass(graph, opened, SkyIrradianceRowsIndex, pipeline.Value(),
                                     accesses, parameters, record, SkyIrradianceRowsPassName);
        !added) {
        return Result<GraphBuffer>::Failure(added.Error());
    }

    return rows;
}

Result<void> AddSkyIrradianceUploadPass(RenderGraph& graph, GraphBuffer rows,
                                        const ViewLightGrid& grid, GraphBuffer lightData) noexcept {
    if (rows.IsNull()) {
        return Result<void>::Success();
    }

    const uint64 targetOffset = uint64{grid.skyIrradianceStart} * sizeof(shader::ShaderFloat4);
    GraphPassAccesses accesses(graph);
    accesses.Buffer(rows, graphics::ResourceAccess::CopySource)
        .Buffer(lightData, graphics::ResourceAccess::CopyDestination);
    auto added = graph.AddPass(
        SkyIrradianceUploadPassName, GraphPassKind::Copy, GraphPassFlags::None, accesses,
        [rows, lightData, targetOffset](GraphPassContext& pass) noexcept {
            constexpr uint64 RowBytes =
                uint64{SkyIrradianceElementCount} * sizeof(shader::ShaderFloat4);
            auto copied = pass.Commands().CopyBuffer(pass.Buffer(lightData), targetOffset,
                                                     pass.Buffer(rows), 0, RowBytes);
            if (!copied) {
                Log::Error(LogRenderer,
                           "Sky light irradiance could not be copied; surfaces with baked lighting "
                           "get no sky light in the forward passes: {Error}",
                           ErrorCodeName(copied.Error()));
            }
        });
    return added ? Result<void>::Success() : Result<void>::Failure(added.Error());
}

Result<void> AddReflectionCaptureCubemapPasses(RenderGraph& graph, PipelineCache& cache,
                                               ShaderSet& shaders, const SkyLightShaders& opened,
                                               const SharedConstantBindings& bindings,
                                               GraphTexture cubemap, float angleDegrees,
                                               uint32 size, GraphTexture cubeArray,
                                               GraphBuffer brightness, uint32 slot) noexcept {
    // 아래 반구 비율은 기본값(음수 — 덮지 않음)이다.
    SkyLightCaptureInputs inputs;
    inputs.bindings = &bindings;
    inputs.size = size;
    inputs.exposure = 1.0f;
    inputs.atmosphere = false;
    inputs.specifiedCubemap = cubemap;
    inputs.sourceCubemapAngle = angleDegrees;
    auto scratch = AddSkyCubemapCopyPass(graph, cache, shaders, opened, inputs);
    if (!scratch) {
        return Result<void>::Failure(scratch.Error());
    }

    if (auto downsampled =
            AddSkyCubeDownsamplePasses(graph, cache, shaders, opened, bindings, scratch.Value(),
                                       size, graphics::Filter::Bilinear);
        !downsampled) {
        return downsampled;
    }

    if (auto measured = AddReflectionCaptureBrightnessPass(graph, cache, shaders, opened, bindings,
                                                           scratch.Value(), size, brightness, slot);
        !measured) {
        return measured;
    }

    return AddReflectionCaptureFilterPasses(graph, cache, shaders, opened, bindings,
                                            scratch.Value(), size, cubeArray, slot);
}

Result<void> AddReflectionCaptureClearPasses(RenderGraph& graph, PipelineCache& cache,
                                             ShaderSet& shaders, const SkyLightShaders& opened,
                                             const SharedConstantBindings& bindings, uint32 size,
                                             GraphTexture cubeArray, uint32 slot) noexcept {
    // 필터의 표본은 모두 SampleLevel이라 1×1 mip 하나 cube는 어느 방향·lod에서도 0이다.
    graphics::TextureDesc desc;
    desc.dimension = graphics::TextureDimension::TextureCube;
    desc.width = 1;
    desc.height = 1;
    desc.format = SkyLightCubeFormat;
    desc.usage = graphics::TextureUsage::Sampled;
    auto black = graph.CreateTexture(desc, "ReflectionCaptureClearCube");
    if (!black) {
        return SkyGraphFailure<void>("reflection clear", black.Error());
    }

    const uint16 zeros[CubeFaceCount * 4] = {};
    if (auto uploaded = graph.UploadTexture(
            black.Value(), 0,
            Span<const uint8>(reinterpret_cast<const uint8*>(zeros), sizeof(zeros)));
        !uploaded) {
        return SkyGraphFailure<void>("reflection clear", uploaded.Error());
    }

    return AddReflectionCaptureFilterPasses(graph, cache, shaders, opened, bindings, black.Value(),
                                            size, cubeArray, slot);
}

Result<void> AddReflectionCaptureArrayCopyPasses(RenderGraph& graph, PipelineCache& cache,
                                                 ShaderSet& shaders, const SkyLightShaders& opened,
                                                 const SharedConstantBindings& bindings,
                                                 GraphTexture source, GraphTexture target,
                                                 uint32 cubes, uint32 size) noexcept {
    if (cubes == 0 || !ValidSkyCubeSize(size, "reflection copy")) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto pipeline =
        SkyLightPipeline(cache, shaders, opened, ReflectionCopyIndex, "reflection copy");
    if (!pipeline) {
        return Result<void>::Failure(pipeline.Error());
    }

    const uint32 mipCount = SkyLightCubeMipCount(size);
    for (uint32 mip = 0; mip < mipCount; ++mip) {
        // 원본은 옛 cube array의 mip 하나를 cube array 그대로 읽는다(point 표본). 대상은 새 배열의
        // 앞 cube들 층(면 단위 2D 배열 쓰기 view)이다.
        graphics::TextureViewDesc readDesc;
        readDesc.firstMip = mip;
        readDesc.mipCount = 1;
        graphics::TextureViewDesc writeDesc;
        writeDesc.firstMip = mip;
        writeDesc.mipCount = 1;
        writeDesc.firstSlice = 0;
        writeDesc.sliceCount = cubes * CubeFaceCount;
        writeDesc.dimension = graphics::TextureViewDimension::Texture2DArray;
        writeDesc.access = graphics::ViewAccess::ReadWrite;
        auto read = graph.CreateTextureView(source, readDesc);
        auto write = graph.CreateTextureView(target, writeDesc);
        SkyLightParameters* parameters = graph.AllocateParameters<SkyLightParameters>();
        if (!read || !write || parameters == nullptr) {
            return SkyGraphFailure<void>("reflection copy", !read    ? read.Error()
                                                            : !write ? write.Error()
                                                                     : ErrorCode::OutOfMemory);
        }

        parameters->copySource.view = read.Value();
        parameters->copySource.sampler =
            SamplerOverride::Of(SkyClampSampler(graphics::Filter::Point));
        parameters->cubeTarget.view = write.Value();
        GraphPassAccesses accesses(graph);
        accesses.TextureView(read.Value(), graphics::ResourceAccess::SrvCompute)
            .TextureView(write.Value(), graphics::ResourceAccess::UavCompute);
        const uint32 mipSize = size >> mip;
        SkyLightRecord record(bindings);
        record.what = "reflection copy";
        record.constants.mip = {mip, mipCount, mipSize, 0u};
        record.sourceDesc = readDesc;
        record.sourceRange = true;
        record.targetDesc = writeDesc;
        record.targetRange = true;
        record.groups = GroupCountFor(mipSize, mipSize, SkyLightGroupSide, SkyLightGroupSide);
        record.groups.z = cubes * CubeFaceCount;
        if (auto added = AddSkyLightPass(graph, opened, ReflectionCopyIndex, pipeline.Value(),
                                         accesses, parameters, record, ReflectionCopyPassName);
            !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::render

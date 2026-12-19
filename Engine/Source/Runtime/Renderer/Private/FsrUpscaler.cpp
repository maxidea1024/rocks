#include <Renderer/FsrUpscaler.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Platform/Atomics.h>
#include <Platform/Memory.h>
#include <RenderBase/ClearResources.h>
#include <RenderBase/ComputeDispatch.h>
#include <RenderGraph/GraphParameterCollector.h>
#include <Renderer/PostChainGpu.h>
#include <Renderer/RenderView.h>
#include <Renderer/RendererGpu.h>
#include <Renderer/RendererLog.h>
#include <Renderer/ViewResolution.h>
#include <RendererShaders/FsrShaderParameters.h>
#include <RendererShaders/FsrShaderParameters.shaderparams.h>
#include <RendererShaders/FsrShaderTypes.h>

// FSR 3.1 host다(Docs/Design/Renderer 50.6절 UP2c — FFX ffx_fsr3upscaler.cpp fsr3upscalerDispatch를
// Rocks 렌더 그래프로 다시 쓴 것).
namespace rocks::render {

namespace {

TraceScopeName FsrPrepareMotionPassName("Renderer.FsrPrepareMotion");
TraceScopeName FsrPrepareInputsPassName("Renderer.FsrPrepareInputs");
TraceScopeName FsrLumaPyramidPassName("Renderer.FsrLumaPyramid");
TraceScopeName FsrShadingChangePyramidPassName("Renderer.FsrShadingChangePyramid");
TraceScopeName FsrShadingChangePassName("Renderer.FsrShadingChange");
TraceScopeName FsrPrepareReactivityPassName("Renderer.FsrPrepareReactivity");
TraceScopeName FsrLumaInstabilityPassName("Renderer.FsrLumaInstability");
TraceScopeName FsrAccumulatePassName("Renderer.FsrAccumulate");
TraceScopeName FsrRcasPassName("Renderer.FsrRcas");
TraceScopeName FsrGenerateReactivePassName("Renderer.FsrGenerateReactive");
TraceScopeName FsrClearPassName("Renderer.FsrClear");

// FFX 품질 모드 범위다(Ultra Performance 1/3 — Native AA 1). render 크기는 비율을 반올림한 값이라
// 축마다 1픽셀 모자랄 수 있다(FsrMinFractionDivisor — 출력 ÷ render의 최대).
constexpr float FsrMinFraction = 1.0f / 3.0f;
constexpr float FsrMaxFraction = 1.0f;
constexpr int32 FsrMinFractionDivisor = 3;

// 내부 자원 형식이다(FFX getInternalResourceDescriptions — LUT는 R16Snorm 대신 RG16Snorm의 R).
constexpr graphics::PixelFormat FsrAccumulationFormat = graphics::PixelFormat::R8Unorm;
constexpr graphics::PixelFormat FsrLumaFormat = graphics::PixelFormat::R16Float;
constexpr graphics::PixelFormat FsrLumaHistoryFormat = graphics::PixelFormat::RGBA16Float;
constexpr graphics::PixelFormat FsrUpscaledFormat = graphics::PixelFormat::RGBA16Float;
constexpr graphics::PixelFormat FsrFrameInfoFormat = graphics::PixelFormat::RGBA32Float;
constexpr graphics::PixelFormat FsrDilatedDepthFormat = graphics::PixelFormat::R32Float;
constexpr graphics::PixelFormat FsrMotionFormat = graphics::PixelFormat::RG16Float;
constexpr graphics::PixelFormat FsrReconstructedDepthFormat = graphics::PixelFormat::R32Uint;
constexpr graphics::PixelFormat FsrHalfFormat = graphics::PixelFormat::R16Float;
constexpr graphics::PixelFormat FsrSpdMipsFormat = graphics::PixelFormat::RG16Float;
constexpr graphics::PixelFormat FsrAtomicFormat = graphics::PixelFormat::R32Uint;
constexpr graphics::PixelFormat FsrMaskFormat = graphics::PixelFormat::R8Unorm;
constexpr graphics::PixelFormat FsrReactiveMasksFormat = graphics::PixelFormat::RGBA8Unorm;
constexpr graphics::PixelFormat FsrLanczosLutFormat = graphics::PixelFormat::RG16Snorm;
static_assert(RendererSceneColorFormat == FsrUpscaledFormat,
              "FSR writes the upscaled scene color as RGBA16Float (FsrUpscaledOutputTarget)");

// spd mip 사슬에서 셰이더가 UAV로 쓰는 마지막 mip이다(FFX SpdStore — mip 5까지).
constexpr uint32 FsrSpdStoredMips = 6;
constexpr uint32 FsrSpdLumaMip = 5;
// 한 지우기 pass가 지우는 view의 최대 수다(오래 사는 아홉, 매 프레임 넷, spd mip 사슬 최대 열둘).
constexpr uint32 FsrMaxClears = 32;
// 루트 상수 byte의 최대다(motion 준비 — 가장 큰 루트 구조체).
constexpr uint32 FsrMaxRootBytes = sizeof(FsrPrepareMotionConstants);
// reactive 생성 값이다(FFX 예제 기본 — scale 1, threshold 0.2, binary 0.9, tonemap·threshold·
// 성분 max 표지, ffx_fsr3upscaler_resources.h FFX_FSR3UPSCALER_AUTOREACTIVEFLAGS_*).
constexpr float FsrAutoReactiveScale = 1.0f;
constexpr float FsrAutoReactiveThreshold = 0.2f;
constexpr float FsrAutoReactiveBinaryValue = 0.9f;
constexpr uint32 FsrAutoReactiveApplyTonemap = 1;
constexpr uint32 FsrAutoReactiveApplyThreshold = 4;
constexpr uint32 FsrAutoReactiveUseComponentsMax = 8;
constexpr uint32 FsrAutoReactiveFlags =
    FsrAutoReactiveApplyTonemap | FsrAutoReactiveApplyThreshold | FsrAutoReactiveUseComponentsMax;
// frame info 초기값(FFX — 노출 −1, 직전 노출 1)이다.
constexpr float FsrFrameInfoInitialExposure = -1.0f;
constexpr float FsrFrameInfoInitialPreviousExposure = 1.0f;

// 오래 사는 자원의 그래프 이름이다(정적 수명).
const char* const FsrPersistentNames[FsrPersistentTextureCount] = {
    "FsrAccumulation0",
    "FsrAccumulation1",
    "FsrLuma0",
    "FsrLuma1",
    "FsrLumaHistory0",
    "FsrLumaHistory1",
    "FsrInternalUpscaled0",
    "FsrInternalUpscaled1",
    "FsrFrameInfo",
};

// pass 하나의 고정 정보다.
struct FsrPassInfo {
    const shader::ShaderTypeName* type = nullptr;
    uint32 permutation = 0;
    const shader::ShaderParameterLayout* layout = nullptr;
    // 루트 상수 구조체 byte(없으면 0)다.
    uint32 rootBytes = 0;
    TraceScopeName* name = nullptr;
    const char* what = "";
};

FsrPassInfo FsrPassInfoOf(FsrPass pass) noexcept {
    FsrPassInfo info;
    switch (pass) {
    case FsrPass::PrepareMotion:
        info = {&FsrPrepareMotionComputeType,
                0,
                &shader::ShaderParameterLayoutOf<FsrPrepareMotionParameters>(),
                sizeof(FsrPrepareMotionConstants),
                &FsrPrepareMotionPassName,
                "prepare motion"};
        break;
    case FsrPass::PrepareInputs:
        info = {&FsrPrepareInputsComputeType,
                0,
                &shader::ShaderParameterLayoutOf<FsrPrepareInputsParameters>(),
                0,
                &FsrPrepareInputsPassName,
                "prepare inputs"};
        break;
    case FsrPass::LumaPyramid:
        info = {&FsrLumaPyramidComputeType,
                0,
                &shader::ShaderParameterLayoutOf<FsrLumaPyramidParameters>(),
                sizeof(FsrSpdConstants),
                &FsrLumaPyramidPassName,
                "luma pyramid"};
        break;
    case FsrPass::ShadingChangePyramid:
        info = {&FsrShadingChangePyramidComputeType,
                0,
                &shader::ShaderParameterLayoutOf<FsrShadingChangePyramidParameters>(),
                sizeof(FsrSpdConstants),
                &FsrShadingChangePyramidPassName,
                "shading change pyramid"};
        break;
    case FsrPass::ShadingChange:
        info = {&FsrShadingChangeComputeType,
                0,
                &shader::ShaderParameterLayoutOf<FsrShadingChangeParameters>(),
                0,
                &FsrShadingChangePassName,
                "shading change"};
        break;
    case FsrPass::PrepareReactivity:
        info = {&FsrPrepareReactivityComputeType,
                0,
                &shader::ShaderParameterLayoutOf<FsrPrepareReactivityParameters>(),
                0,
                &FsrPrepareReactivityPassName,
                "prepare reactivity"};
        break;
    case FsrPass::LumaInstability:
        info = {&FsrLumaInstabilityComputeType,
                0,
                &shader::ShaderParameterLayoutOf<FsrLumaInstabilityParameters>(),
                0,
                &FsrLumaInstabilityPassName,
                "luma instability"};
        break;
    case FsrPass::Accumulate:
        info = {&FsrAccumulateComputeType,
                0,
                &shader::ShaderParameterLayoutOf<FsrAccumulateParameters>(),
                0,
                &FsrAccumulatePassName,
                "accumulate"};
        break;
    case FsrPass::AccumulateSharpen:
        info = {&FsrAccumulateComputeType,
                FsrApplySharpeningPermutation,
                &shader::ShaderParameterLayoutOf<FsrAccumulateParameters>(),
                0,
                &FsrAccumulatePassName,
                "accumulate (sharpen)"};
        break;
    case FsrPass::Rcas:
        info = {&FsrRcasComputeType,
                0,
                &shader::ShaderParameterLayoutOf<FsrRcasParameters>(),
                sizeof(FsrRcasConstants),
                &FsrRcasPassName,
                "RCAS"};
        break;
    case FsrPass::GenerateReactive:
        info = {&FsrGenerateReactiveComputeType,
                0,
                &shader::ShaderParameterLayoutOf<FsrGenerateReactiveParameters>(),
                sizeof(FsrGenerateReactiveConstants),
                &FsrGenerateReactivePassName,
                "generate reactive"};
        break;
    }

    return info;
}

// pass의 쓰기 텍스처 이름(slot 순서)이다. sharpen 판 accumulate는 출력을 쓰지 않는다(RCAS가 쓴다).
graphics::PipelineBindingNames FsrBindingNames(FsrPass pass) noexcept {
    graphics::PipelineBindingNames names;
    switch (pass) {
    case FsrPass::PrepareMotion:
        names.writableTextures[0] = "fsrMotionTarget";
        break;
    case FsrPass::PrepareInputs:
        names.writableTextures[0] = "fsrDilatedMotionVectorsTarget";
        names.writableTextures[1] = "fsrDilatedDepthTarget";
        names.writableTextures[2] = "fsrReconstructedPreviousNearestDepthTarget";
        names.writableTextures[3] = "fsrFarthestDepthTarget";
        names.writableTextures[4] = "fsrCurrentLumaTarget";
        break;
    case FsrPass::LumaPyramid:
        names.writableTextures[0] = "fsrSpdGlobalAtomicTarget";
        names.writableTextures[1] = "fsrFrameInfoTarget";
        names.writableTextures[2] = "fsrSpdMip5Target";
        names.writableTextures[3] = "fsrFarthestDepthMip1Target";
        break;
    case FsrPass::ShadingChangePyramid:
        names.writableTextures[0] = "fsrSpdGlobalAtomicTarget";
        names.writableTextures[1] = "fsrSpdMip0Target";
        names.writableTextures[2] = "fsrSpdMip1Target";
        names.writableTextures[3] = "fsrSpdMip2Target";
        names.writableTextures[4] = "fsrSpdMip3Target";
        names.writableTextures[5] = "fsrSpdMip4Target";
        names.writableTextures[6] = "fsrSpdMip5Target";
        break;
    case FsrPass::ShadingChange:
        names.writableTextures[0] = "fsrShadingChangeTarget";
        break;
    case FsrPass::PrepareReactivity:
        names.writableTextures[0] = "fsrDilatedReactiveMasksTarget";
        names.writableTextures[1] = "fsrNewLocksTarget";
        names.writableTextures[2] = "fsrAccumulationTarget";
        break;
    case FsrPass::LumaInstability:
        names.writableTextures[0] = "fsrLumaHistoryTarget";
        names.writableTextures[1] = "fsrLumaInstabilityTarget";
        break;
    case FsrPass::Accumulate:
        names.writableTextures[0] = "fsrInternalUpscaledTarget";
        names.writableTextures[1] = "fsrNewLocksTarget";
        names.writableTextures[2] = "fsrUpscaledOutputTarget";
        break;
    case FsrPass::AccumulateSharpen:
        names.writableTextures[0] = "fsrInternalUpscaledTarget";
        names.writableTextures[1] = "fsrNewLocksTarget";
        break;
    case FsrPass::Rcas:
        names.writableTextures[0] = "fsrUpscaledOutputTarget";
        break;
    case FsrPass::GenerateReactive:
        names.writableTextures[0] = "fsrAutoReactiveTarget";
        break;
    }

    return names;
}

// 단계 layout이 FSR 공통 cbuffer를 선언했는가다(쓰지 않는 cbuffer는 컴파일러가 지운다 — RCAS 등).
bool FsrDeclaresUpscalerConstants(const shader::ShaderBindingLayout& layout) noexcept {
    const uint64 id = shader::ShaderParameterLayoutOf<FsrUpscalerConstants>().structId;
    for (const shader::ShaderBindingResource& resource : layout.resources) {
        if (resource.kind == shader::ShaderResourceKind::ConstantBuffer &&
            resource.structId == id) {
            return true;
        }
    }

    return false;
}

// FFX 셰이더의 bilinear clamp 표본(s_LinearClamp 자리)이다.
graphics::SamplerDesc FsrLinearClampSampler() noexcept {
    graphics::SamplerDesc sampler;
    sampler.filter = graphics::Filter::Bilinear;
    sampler.addressU = graphics::AddressMode::Clamp;
    sampler.addressV = graphics::AddressMode::Clamp;
    sampler.addressW = graphics::AddressMode::Clamp;
    return sampler;
}

template <typename Descriptor>
void FsrRead(GraphTextureParameter<Descriptor>& out, GraphTexture texture) noexcept {
    out.texture = texture;
    out.sampler = SamplerOverride::Of(FsrLinearClampSampler());
}

uint32 FsrHalf(int32 size) noexcept {
    return math::Max(static_cast<uint32>(size) / 2, 1u);
}

Result<GraphTexture> CreateFsrTexture(RenderGraph& graph, uint32 width, uint32 height,
                                      graphics::PixelFormat format, const char* name,
                                      uint32 mipLevels = 1) noexcept {
    graphics::TextureDesc desc;
    desc.width = width;
    desc.height = height;
    desc.format = format;
    desc.usage = graphics::TextureUsage::Storage;
    desc.mipLevels = mipLevels;
    desc.sampler = FsrLinearClampSampler();
    return graph.CreateTexture(desc, name);
}

// CPU 값으로 채운 1 mip 샘플 텍스처다(LUT·기본 노출).
Result<GraphTexture> CreateFsrConstantTexture(RenderGraph& graph, uint32 width,
                                              graphics::PixelFormat format,
                                              Span<const uint8> pixels, const char* name) noexcept {
    graphics::TextureDesc desc;
    desc.width = width;
    desc.height = 1;
    desc.format = format;
    desc.usage = graphics::TextureUsage::Sampled;
    desc.sampler = FsrLinearClampSampler();
    auto texture = graph.CreateTexture(desc, name);
    if (!texture) {
        return texture;
    }

    if (auto uploaded = graph.UploadTexture(texture.Value(), 0, pixels); !uploaded) {
        return Result<GraphTexture>::Failure(uploaded.Error());
    }

    return texture;
}

Result<GraphTextureView> FsrWriteView(RenderGraph& graph, GraphTexture texture,
                                      uint32 mip = 0) noexcept {
    graphics::TextureViewDesc desc;
    desc.access = graphics::ViewAccess::ReadWrite;
    desc.firstMip = mip;
    desc.mipCount = 1;
    return graph.CreateTextureView(texture, desc);
}

// 지우기 하나다.
struct FsrClear {
    GraphTextureView view;
    ClearValue value;
    WritableTextureRegion region;
};

// 한 pass로 모은 지우기 목록이다(프레임 arena).
struct FsrClearList {
    FsrClear clears[FsrMaxClears];
    uint32 count = 0;
    uint32 failures = 0;
};

Result<void> AddFsrClear(RenderGraph& graph, FsrClearList& list, GraphTexture texture, uint32 width,
                         uint32 height, const ClearValue& value, uint32 mip = 0) noexcept {
    if (list.count >= FsrMaxClears) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto view = FsrWriteView(graph, texture, mip);
    if (!view) {
        return Result<void>::Failure(view.Error());
    }

    FsrClear& clear = list.clears[list.count++];
    clear.view = view.Value();
    clear.value = value;
    clear.region.width = math::Max(width >> mip, 1u);
    clear.region.height = math::Max(height >> mip, 1u);
    return Result<void>::Success();
}

Result<void> AddFsrClearPass(RenderGraph& graph, PipelineCache& cache, ShaderSet& shaders,
                             FsrClearList* list) noexcept {
    GraphPassAccesses accesses(graph);
    for (uint32 index = 0; index < list->count; ++index) {
        accesses.TextureView(list->clears[index].view, graphics::ResourceAccess::UavCompute);
    }

    ShaderSet* set = &shaders;
    PipelineCache* pipelines = &cache;
    auto added = graph.AddPass(
        FsrClearPassName, GraphPassKind::Compute, GraphPassFlags::None, accesses,
        [set, pipelines, list](GraphPassContext& pass) noexcept {
            for (uint32 index = 0; index < list->count; ++index) {
                const FsrClear& clear = list->clears[index];
                auto cleared =
                    ClearWritableTexture(pass.Device(), pass.Commands(), *set, *pipelines,
                                         pass.View(clear.view), clear.value, clear.region);
                if (!cleared && platform::AtomicFetchAdd(&list->failures, 1u) == 0) {
                    Log::Error(LogRenderer,
                               "Renderer FSR could not clear its history or work textures "
                               "({Error}); this frame's upscale is undefined",
                               ErrorCodeName(cleared.Error()));
                }
            }
        });
    return added ? Result<void>::Success() : Result<void>::Failure(added.Error());
}

// pass 람다가 값으로 잡는 기록이다.
struct FsrPassRecord {
    const ShaderResourceMap* resourceMap = nullptr;
    const void* parameters = nullptr;
    const ShaderBindingMap* constantMap = nullptr;
    GraphConstantBuffer constants;
    graphics::PipelineHandle pipeline;
    uint8 root[FsrMaxRootBytes] = {};
    uint32 rootBytes = 0;
    ComputeGroupCount groups;
    const char* what = "";
    uint32* failures = nullptr;
};

} // namespace

FsrUpscaler::FsrUpscaler(Allocator& allocator) noexcept
    : allocator_(&allocator), contexts_(allocator), pendingRetire_(allocator) {
}

FsrUpscaler::~FsrUpscaler() = default;

TemporalUpscalerMethod FsrUpscaler::Method() const noexcept {
    return TemporalUpscalerMethod::Fsr;
}

UpscalerCaps FsrUpscaler::QueryCaps(const graphics::DeviceCaps& caps) const noexcept {
    const graphics::DeviceFeatures& features = caps.features;
    UpscalerCaps out;
    out.supported = features.computeShaders && features.storageImageExtendedFormats &&
                    features.typedUavLoadAdditionalFormats && features.textureViewRanges;
    out.kind = UpscalerKind::Temporal;
    out.needsDepth = true;
    out.needsMotion = true;
    out.needsJitter = true;
    out.needsExposure = true;
    out.hdrInput = true;
    out.internalSharpen = true;
    // FSR은 알파를 다루지 않고(출력 알파 1) 깊이 변환이 원근 전제다(50.6절 UP2c).
    out.propagatesAlpha = false;
    out.orthographic = false;
    // reactive 생성이 반투명 앞 장면 색을 읽는다(50.6절 UP2d).
    out.needsPreTranslucencyColor = true;
    out.minFraction = FsrMinFraction;
    out.maxFraction = FsrMaxFraction;
    return out;
}

Result<UpscalePlan> FsrUpscaler::Configure(const UpscaleConfig& config) const noexcept {
    ScaledViewRect rect;
    if (!(config.fraction >= FsrMinFraction && config.fraction <= FsrMaxFraction) ||
        !ScaleViewRect(IntVec2(0, 0), config.outputSize, config.fraction, rect)) {
        Log::Error(LogRenderer,
                   "Renderer FSR needs an output size and a fraction in [1/3, 1] (fraction "
                   "{Fraction})",
                   config.fraction);
        return Result<UpscalePlan>::Failure(ErrorCode::InvalidArgument);
    }

    // 내장 TAAU와 같은 반올림이다(view 사각형 비율 — ScaleViewRect).
    UpscalePlan plan;
    plan.renderSize = rect.size;
    plan.fraction = config.fraction;
    return Result<UpscalePlan>::Success(plan);
}

Result<void> FsrUpscaler::OpenShaders(ShaderSet& set) noexcept {
    Shaders opened;
    opened.set = &set;
    opened.epoch = set.Epoch();
    for (uint32 index = 0; index < FsrPassCount; ++index) {
        const FsrPass pass = static_cast<FsrPass>(index);
        const FsrPassInfo info = FsrPassInfoOf(pass);
        auto entry = set.FindEntry(info.type->hash, shader::NoVertexInputType, info.permutation);
        if (!entry) {
            if (!missingShadersLogged_) {
                missingShadersLogged_ = true;
                Log::Error(LogRenderer,
                           "Renderer FSR shader {Type} (permutation {Permutation}) is not in the "
                           "engine shader library ({Error}); cook the engine shaders for this "
                           "format",
                           info.type->name, info.permutation, ErrorCodeName(entry.Error()));
            }

            return Result<void>::Failure(entry.Error());
        }

        const shader::ShaderBindingLayout* layout = set.BindingLayout(entry.Value());
        if (layout == nullptr) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        if (layout->rootConstantBytes > info.rootBytes) {
            Log::Error(LogRenderer,
                       "Renderer FSR {Pass} root constants are {Bytes} bytes but the host has "
                       "{Expected}",
                       info.what, layout->rootConstantBytes, info.rootBytes);
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        const shader::ShaderBindingLayout* stages[] = {layout};
        const char* reason = nullptr;
        opened.entries[index] = entry.Value();
        opened.rootConstantBytes[index] = layout->rootConstantBytes != 0 ? info.rootBytes : 0;
        opened.hasConstants[index] = FsrDeclaresUpscalerConstants(*layout);
        if (opened.hasConstants[index]) {
            auto map = ShaderBindingMap::Build(
                shader::ShaderParameterLayoutOf<FsrUpscalerConstants>(), stages, &reason);
            if (!map) {
                Log::Error(LogRenderer, "Renderer FSR {Pass} constant map failed: {Reason}",
                           info.what, reason != nullptr ? reason : "no reason");
                return Result<void>::Failure(map.Error());
            }

            opened.constantMaps[index] = map.Value();
        }

        auto resourceMap = ShaderResourceMap::Build(*allocator_, *info.layout, stages,
                                                    FsrBindingNames(pass), &reason);
        if (!resourceMap) {
            Log::Error(LogRenderer, "Renderer FSR {Pass} resource map failed: {Reason}", info.what,
                       reason != nullptr ? reason : "no reason");
            return Result<void>::Failure(resourceMap.Error());
        }

        auto owned = UniquePtr<ShaderResourceMap>::TryMake(*allocator_, Move(resourceMap.Value()));
        if (!owned) {
            return Result<void>::Failure(owned.Error());
        }

        opened.resourceMaps[index] = Move(owned.Value());
    }

    shaders_ = Move(opened);
    return Result<void>::Success();
}

namespace {

// pass 하나를 넣는다. parameters는 그래프 arena 값이고 root는 루트 상수 byte(없으면 빈 Span)다.
template <typename Parameters>
Result<void> AddFsrPass(RenderGraph& graph, PipelineCache& cache, ShaderSet& set, uint32 entry,
                        const ShaderResourceMap& resourceMap, const ShaderBindingMap* constantMap,
                        GraphConstantBuffer constants, FsrPass pass, uint32 rootBytes,
                        Span<const uint8> root, const Parameters* parameters,
                        ComputeGroupCount groups) noexcept {
    const FsrPassInfo info = FsrPassInfoOf(pass);
    ComputePipelineRequest request;
    request.set = &set;
    request.computeEntry = entry;
    request.state.drawConstantBytes = rootBytes;
    request.state.bindings = FsrBindingNames(pass);
    auto pipeline = cache.FindOrCreate(request);
    if (!pipeline) {
        Log::Error(LogRenderer, "Renderer FSR {Pass} pipeline could not be created: {Error}",
                   info.what, ErrorCodeName(pipeline.Error()));
        return Result<void>::Failure(pipeline.Error());
    }

    auto failures = graph.Arena().TryNew<uint32>(0u);
    if (!failures) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    GraphPassAccesses accesses(graph);
    if (auto collected = CollectGraphPassAccesses(accesses, GraphPassKind::Compute, *info.layout,
                                                  parameters, &resourceMap);
        !collected) {
        return collected;
    }

    FsrPassRecord record;
    record.resourceMap = &resourceMap;
    record.parameters = parameters;
    record.constantMap = constantMap;
    record.constants = constants;
    record.pipeline = pipeline.Value();
    record.rootBytes = rootBytes;
    if (rootBytes != 0) {
        if (root.Size() != rootBytes) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        platform::MemoryCopy(record.root, root.Data(), rootBytes);
    }

    record.groups = groups;
    record.what = info.what;
    record.failures = failures.Value();
    auto added = graph.AddPass(
        *info.name, GraphPassKind::Compute, GraphPassFlags::None, accesses,
        [record](GraphPassContext& context) noexcept {
            graphics::CommandContext& commands = context.Commands();
            commands.SetPipeline(record.pipeline);
            const char* failed = nullptr;
            if (!context.SetParameters(*record.resourceMap,
                                       static_cast<const Parameters*>(record.parameters))) {
                failed = "resources";
            } else if (record.constantMap != nullptr &&
                       !context.SetConstants(*record.constantMap, record.constants)) {
                failed = "constants";
            } else if (record.rootBytes != 0 && !commands.SetDrawConstants(Span<const uint8>(
                                                    record.root, record.rootBytes))) {
                failed = "root constants";
            }

            if (failed != nullptr) {
                // 틀린 값을 조용히 쓰지 않는다(그래프마다 Error 한 번 — 출력은 정의되지 않는다).
                if (platform::AtomicFetchAdd(record.failures, 1u) == 0) {
                    Log::Error(LogRenderer,
                               "Renderer FSR {Pass} could not bind its {What}; the pass does "
                               "nothing",
                               record.what, failed);
                }

                return;
            }

            commands.Dispatch(record.groups.x, record.groups.y, record.groups.z);
        });
    return added ? Result<void>::Success() : Result<void>::Failure(added.Error());
}

template <typename Constants>
Span<const uint8> FsrRootBytes(const Constants& constants) noexcept {
    return Span<const uint8>(reinterpret_cast<const uint8*>(&constants), sizeof(Constants));
}

} // namespace

FsrUpscaler::Context* FsrUpscaler::FindContext(RenderSceneId scene, ViewId view) noexcept {
    for (Context& context : contexts_) {
        if (context.scene == scene && context.view == view) {
            return &context;
        }
    }

    return nullptr;
}

void FsrUpscaler::RetireContextHandles(Context& context) noexcept {
    for (RenderHandle& handle : context.persistent) {
        if (handle.IsNull()) {
            continue;
        }

        if (!pendingRetire_.TryPushBack(handle) && !retireFailureLogged_) {
            retireFailureLogged_ = true;
            Log::Error(LogRenderer, "Renderer FSR could not queue a history texture for release; "
                                    "it stays allocated until the renderer closes");
        }

        handle = RenderHandle{};
    }

    context.created = false;
}

void FsrUpscaler::RemoveContextAt(usize index) noexcept {
    RetireContextHandles(contexts_[index]);
    (void)contexts_.TryRemoveAtSwap(index);
}

Result<GraphTexture> FsrUpscaler::AddPasses(RenderGraph& graph, PipelineCache& cache,
                                            const UpscaleInputs& inputs) noexcept {
    using ResultType = Result<GraphTexture>;
    if (inputs.color.IsNull() || inputs.depth.IsNull() || inputs.engineShaders == nullptr ||
        inputs.renderSize.x <= 0 || inputs.renderSize.y <= 0 || inputs.outputSize.x <= 0 ||
        inputs.outputSize.y <= 0 || inputs.nearPlane <= 0.0f) {
        Log::Error(LogRenderer, "Renderer FSR needs scene color, depth, the engine shaders, a "
                                "render and output size and a positive near plane");
        return ResultType::Failure(ErrorCode::InvalidArgument);
    }

    if ((inputs.renderSize.x + 1) * FsrMinFractionDivisor < inputs.outputSize.x ||
        (inputs.renderSize.y + 1) * FsrMinFractionDivisor < inputs.outputSize.y ||
        inputs.renderSize.x > inputs.outputSize.x || inputs.renderSize.y > inputs.outputSize.y) {
        Log::Error(LogRenderer,
                   "Renderer FSR render size {RenderX}x{RenderY} is outside [1/3, 1] of the "
                   "output size {OutputX}x{OutputY}",
                   inputs.renderSize.x, inputs.renderSize.y, inputs.outputSize.x,
                   inputs.outputSize.y);
        return ResultType::Failure(ErrorCode::InvalidArgument);
    }

    // 입력은 장면 텍스처 안 view 사각형이다(콜백이 view min을 더한다 — 50.6절 UP2d).
    if (inputs.colorRectMin.x < 0 || inputs.colorRectMin.y < 0 ||
        inputs.colorExtent.x < inputs.colorRectMin.x + inputs.renderSize.x ||
        inputs.colorExtent.y < inputs.colorRectMin.y + inputs.renderSize.y) {
        Log::Error(LogRenderer,
                   "Renderer FSR view rectangle ({X}, {Y}) {Width}x{Height} is outside the scene "
                   "texture {ExtentX}x{ExtentY}",
                   inputs.colorRectMin.x, inputs.colorRectMin.y, inputs.renderSize.x,
                   inputs.renderSize.y, inputs.colorExtent.x, inputs.colorExtent.y);
        return ResultType::Failure(ErrorCode::InvalidArgument);
    }

    ShaderSet& set = *inputs.engineShaders;
    if (shaders_.set != &set || shaders_.epoch != set.Epoch()) {
        if (auto opened = OpenShaders(set); !opened) {
            shaders_ = Shaders{};
            return ResultType::Failure(opened.Error());
        }
    }

    // context 찾기·크기 확인(50.6절 UP2c 크기 — 최대 render 안이고 출력이 같으면 그대로 쓴다).
    Context* context = FindContext(inputs.scene, inputs.view);
    if (context == nullptr) {
        auto added = contexts_.TryEmplaceBack();
        if (!added) {
            return ResultType::Failure(added.Error());
        }

        context = added.Value();
        context->scene = inputs.scene;
        context->view = inputs.view;
    }

    if (context->created && (inputs.renderSize.x > context->maxRenderSize.x ||
                             inputs.renderSize.y > context->maxRenderSize.y ||
                             inputs.outputSize != context->upscaleSize)) {
        RetireContextHandles(*context);
    }

    if (!context->created) {
        context->maxRenderSize = IntVec2(math::Max(inputs.renderSize.x, FsrMinMaxRenderSize),
                                         math::Max(inputs.renderSize.y, FsrMinMaxRenderSize));
        context->upscaleSize = inputs.outputSize;
        context->parity = 0;
        context->constants = FsrConstantState{};
    }

    const uint32 maxWidth = static_cast<uint32>(context->maxRenderSize.x);
    const uint32 maxHeight = static_cast<uint32>(context->maxRenderSize.y);
    const uint32 upscaleWidth = static_cast<uint32>(context->upscaleSize.x);
    const uint32 upscaleHeight = static_cast<uint32>(context->upscaleSize.y);

    // 오래 사는 자원: import(다음 프레임부터) 또는 새로 만듦(첫 프레임·다시 만듦).
    GraphTexture persistent[FsrPersistentTextureCount];
    if (context->created) {
        for (uint32 index = 0; index < FsrPersistentTextureCount; ++index) {
            auto imported =
                graph.ImportTexture(context->persistent[index], FsrPersistentNames[index]);
            if (!imported) {
                Log::Warning(LogRenderer,
                             "Renderer FSR history texture {Name} could not be imported "
                             "({Error}); the view's history restarts",
                             FsrPersistentNames[index], ErrorCodeName(imported.Error()));
                RetireContextHandles(*context);
                break;
            }

            persistent[index] = imported.Value();
        }
    }

    const bool fresh = !context->created;
    if (fresh) {
        const graphics::PixelFormat formats[FsrPersistentTextureCount] = {
            FsrAccumulationFormat, FsrAccumulationFormat, FsrLumaFormat,
            FsrLumaFormat,         FsrLumaHistoryFormat,  FsrLumaHistoryFormat,
            FsrUpscaledFormat,     FsrUpscaledFormat,     FsrFrameInfoFormat,
        };
        for (uint32 index = 0; index < FsrPersistentTextureCount; ++index) {
            const auto kind = static_cast<FsrPersistentTexture>(index);
            const bool upscaled = kind == FsrPersistentTexture::InternalUpscaled0 ||
                                  kind == FsrPersistentTexture::InternalUpscaled1;
            const bool single = kind == FsrPersistentTexture::FrameInfo;
            auto created =
                CreateFsrTexture(graph, single ? 1u : (upscaled ? upscaleWidth : maxWidth),
                                 single ? 1u : (upscaled ? upscaleHeight : maxHeight),
                                 formats[index], FsrPersistentNames[index]);
            if (!created) {
                return ResultType::Failure(created.Error());
            }

            persistent[index] = created.Value();
        }
    }

    const uint32 write = context->parity;
    const uint32 read = write ^ 1u;
    const auto pair = [&persistent](FsrPersistentTexture first, uint32 which) noexcept {
        return persistent[static_cast<uint32>(first) + which];
    };
    const GraphTexture accumulationRead = pair(FsrPersistentTexture::Accumulation0, read);
    const GraphTexture accumulationWrite = pair(FsrPersistentTexture::Accumulation0, write);
    const GraphTexture lumaCurrent = pair(FsrPersistentTexture::Luma0, write);
    const GraphTexture lumaPrevious = pair(FsrPersistentTexture::Luma0, read);
    const GraphTexture lumaHistoryRead = pair(FsrPersistentTexture::LumaHistory0, read);
    const GraphTexture lumaHistoryWrite = pair(FsrPersistentTexture::LumaHistory0, write);
    const GraphTexture upscaledRead = pair(FsrPersistentTexture::InternalUpscaled0, read);
    const GraphTexture upscaledWrite = pair(FsrPersistentTexture::InternalUpscaled0, write);
    const GraphTexture frameInfo = persistent[static_cast<uint32>(FsrPersistentTexture::FrameInfo)];

    // 프레임 안 자원(그래프 일시 텍스처 — FFX aliasable·공유 자원)이다.
    const uint32 halfWidth = FsrHalf(context->maxRenderSize.x);
    const uint32 halfHeight = FsrHalf(context->maxRenderSize.y);
    graphics::TextureDesc spdDesc;
    spdDesc.width = halfWidth;
    spdDesc.height = halfHeight;
    const uint32 spdMipCount = graphics::TextureFullMipCount(spdDesc);
    auto motion = CreateFsrTexture(graph, maxWidth, maxHeight, FsrMotionFormat, "FsrMotion");
    auto dilatedMotion =
        CreateFsrTexture(graph, maxWidth, maxHeight, FsrMotionFormat, "FsrDilatedMotion");
    auto dilatedDepth =
        CreateFsrTexture(graph, maxWidth, maxHeight, FsrDilatedDepthFormat, "FsrDilatedDepth");
    auto reconstructed = CreateFsrTexture(graph, maxWidth, maxHeight, FsrReconstructedDepthFormat,
                                          "FsrReconstructedPreviousNearestDepth");
    auto farthestDepth =
        CreateFsrTexture(graph, maxWidth, maxHeight, FsrHalfFormat, "FsrFarthestDepth");
    auto farthestDepthMip1 =
        CreateFsrTexture(graph, halfWidth, halfHeight, FsrHalfFormat, "FsrFarthestDepthMip1");
    auto lumaInstability =
        CreateFsrTexture(graph, maxWidth, maxHeight, FsrHalfFormat, "FsrLumaInstability");
    auto spdMips =
        CreateFsrTexture(graph, halfWidth, halfHeight, FsrSpdMipsFormat, "FsrSpdMips", spdMipCount);
    auto spdAtomic = CreateFsrTexture(graph, 1, 1, FsrAtomicFormat, "FsrSpdAtomic");
    auto shadingChange =
        CreateFsrTexture(graph, halfWidth, halfHeight, FsrMaskFormat, "FsrShadingChange");
    auto newLocks =
        CreateFsrTexture(graph, upscaleWidth, upscaleHeight, FsrMaskFormat, "FsrNewLocks");
    auto reactiveMasks = CreateFsrTexture(graph, maxWidth, maxHeight, FsrReactiveMasksFormat,
                                          "FsrDilatedReactiveMasks");
    auto output = CreateFsrTexture(graph, upscaleWidth, upscaleHeight, FsrUpscaledFormat,
                                   "FsrUpscaledOutput");
    if (!motion || !dilatedMotion || !dilatedDepth || !reconstructed || !farthestDepth ||
        !farthestDepthMip1 || !lumaInstability || !spdMips || !spdAtomic || !shadingChange ||
        !newLocks || !reactiveMasks || !output) {
        return ResultType::Failure(ErrorCode::OutOfMemory);
    }

    int16 lut[FsrLanczosLutWidth] = {};
    BuildFsrLanczosLut(lut);
    int16 lutPixels[FsrLanczosLutWidth * 2] = {};
    for (uint32 index = 0; index < FsrLanczosLutWidth; ++index) {
        lutPixels[index * 2] = lut[index];
    }

    const float zeroExposure[4] = {};
    auto lanczosLut = CreateFsrConstantTexture(
        graph, FsrLanczosLutWidth, FsrLanczosLutFormat,
        Span<const uint8>(reinterpret_cast<const uint8*>(lutPixels), sizeof(lutPixels)),
        "FsrLanczosLut");
    if (!lanczosLut) {
        return ResultType::Failure(lanczosLut.Error());
    }

    // mask는 장면 extent 크기다(읽기가 view min을 더한다 — 50.6절 UP2d). 호출자 reactive가 없고
    // 반투명 앞 장면 색이 있으면 만들고, 그래도 없는 mask는 매 프레임 0으로 지운 텍스처다.
    const uint32 extentWidth = static_cast<uint32>(inputs.colorExtent.x);
    const uint32 extentHeight = static_cast<uint32>(inputs.colorExtent.y);
    GraphTexture reactive = inputs.reactiveMask;
    GraphTexture transparency = inputs.transparencyMask;
    GraphTexture autoReactive{};
    GraphTexture defaultMask{};
    if (reactive.IsNull() && !inputs.preTranslucencyColor.IsNull()) {
        auto made =
            CreateFsrTexture(graph, extentWidth, extentHeight, FsrMaskFormat, "FsrAutoReactive");
        if (!made) {
            return ResultType::Failure(made.Error());
        }

        autoReactive = made.Value();
        reactive = autoReactive;
    }

    if (reactive.IsNull() || transparency.IsNull()) {
        auto made =
            CreateFsrTexture(graph, extentWidth, extentHeight, FsrMaskFormat, "FsrDefaultMask");
        if (!made) {
            return ResultType::Failure(made.Error());
        }

        defaultMask = made.Value();
        reactive = reactive.IsNull() ? defaultMask : reactive;
        transparency = transparency.IsNull() ? defaultMask : transparency;
    }

    // 노출이 없으면 1×1 값 0(FFX 기본 — 셰이더가 1로 읽는다)이다. velocity가 없는 view의 자리도
    // 같은 텍스처다(motion 준비는 flags로 읽지 않는다).
    GraphTexture exposure = inputs.exposure;
    GraphTexture velocity = inputs.motion;
    if (exposure.IsNull() || velocity.IsNull()) {
        auto defaultExposure = CreateFsrConstantTexture(
            graph, 1, PostExposureFormat,
            Span<const uint8>(reinterpret_cast<const uint8*>(zeroExposure), sizeof(zeroExposure)),
            "FsrDefaultExposure");
        if (!defaultExposure) {
            return ResultType::Failure(defaultExposure.Error());
        }

        exposure = exposure.IsNull() ? defaultExposure.Value() : exposure;
        velocity = velocity.IsNull() ? defaultExposure.Value() : velocity;
    }

    // 상수(FFX fsr3upscalerDispatch 식 — 성공한 뒤 context에 넣는다).
    const bool reset = fresh || inputs.resetHistory;
    FsrConstantState state = context->constants;
    FsrConstantInputs constantInputs;
    constantInputs.renderSize = inputs.renderSize;
    constantInputs.upscaleSize = context->upscaleSize;
    constantInputs.maxRenderSize = context->maxRenderSize;
    constantInputs.maxUpscaleSize = context->upscaleSize;
    constantInputs.jitter = inputs.jitter;
    constantInputs.nearPlane = inputs.nearPlane;
    constantInputs.tanHalfFov = inputs.tanHalfFov;
    constantInputs.deltaTime = inputs.deltaTime;
    constantInputs.preExposure = inputs.preExposure;
    constantInputs.reset = reset;
    constantInputs.inputOffset = inputs.colorRectMin;
    UpdateFsrConstants(state, constantInputs);
    auto constants = graph.CreateConstants(FsrRootBytes(state.constants), "FsrUpscaler");
    if (!constants) {
        return ResultType::Failure(constants.Error());
    }

    // 지우기(50.6절 UP2c — 새 자원은 모두, reset은 FFX처럼 accumulation·luma 둘과 frame info, 매
    // 프레임 reconstructed depth·spd 원자·spd mip 사슬·new locks).
    auto clears = graph.Arena().TryNew<FsrClearList>();
    if (!clears) {
        return ResultType::Failure(ErrorCode::OutOfMemory);
    }

    FsrClearList& clearList = *clears.Value();
    const ClearValue zero = ClearValue::Float(0.0f, 0.0f, 0.0f, 0.0f);
    const ClearValue zeroUint = ClearValue::Uint(0, 0, 0, 0);
    const ClearValue frameInfoReset = ClearValue::Float(
        FsrFrameInfoInitialExposure, FsrFrameInfoInitialPreviousExposure, 0.0f, 0.0f);
    for (uint32 index = 0; index < FsrPersistentTextureCount; ++index) {
        const auto kind = static_cast<FsrPersistentTexture>(index);
        const bool upscaled = kind == FsrPersistentTexture::InternalUpscaled0 ||
                              kind == FsrPersistentTexture::InternalUpscaled1;
        const bool history = kind == FsrPersistentTexture::LumaHistory0 ||
                             kind == FsrPersistentTexture::LumaHistory1 || upscaled;
        if (!reset || (!fresh && history)) {
            continue;
        }

        const bool single = kind == FsrPersistentTexture::FrameInfo;
        const uint32 width = single ? 1u : (upscaled ? upscaleWidth : maxWidth);
        const uint32 height = single ? 1u : (upscaled ? upscaleHeight : maxHeight);
        if (auto added = AddFsrClear(graph, clearList, persistent[index], width, height,
                                     single ? frameInfoReset : zero);
            !added) {
            return ResultType::Failure(added.Error());
        }
    }

    Result<void> clearAdded =
        AddFsrClear(graph, clearList, reconstructed.Value(), maxWidth, maxHeight, zeroUint);
    if (clearAdded) {
        clearAdded = AddFsrClear(graph, clearList, spdAtomic.Value(), 1, 1, zeroUint);
    }

    if (clearAdded) {
        clearAdded =
            AddFsrClear(graph, clearList, newLocks.Value(), upscaleWidth, upscaleHeight, zero);
    }

    if (clearAdded && !defaultMask.IsNull()) {
        clearAdded = AddFsrClear(graph, clearList, defaultMask, extentWidth, extentHeight, zero);
    }

    for (uint32 mip = 0; clearAdded && mip < spdMipCount; ++mip) {
        clearAdded =
            AddFsrClear(graph, clearList, spdMips.Value(), halfWidth, halfHeight, zero, mip);
    }

    if (!clearAdded) {
        return ResultType::Failure(clearAdded.Error());
    }

    if (auto added = AddFsrClearPass(graph, cache, set, clears.Value()); !added) {
        return ResultType::Failure(added.Error());
    }

    // 쓰기 view다.
    auto motionWrite = FsrWriteView(graph, motion.Value());
    auto dilatedMotionWrite = FsrWriteView(graph, dilatedMotion.Value());
    auto dilatedDepthWrite = FsrWriteView(graph, dilatedDepth.Value());
    auto reconstructedWrite = FsrWriteView(graph, reconstructed.Value());
    auto farthestDepthWrite = FsrWriteView(graph, farthestDepth.Value());
    auto lumaWrite = FsrWriteView(graph, lumaCurrent);
    auto atomicWrite = FsrWriteView(graph, spdAtomic.Value());
    auto frameInfoWrite = FsrWriteView(graph, frameInfo);
    auto farthestMip1Write = FsrWriteView(graph, farthestDepthMip1.Value());
    auto shadingChangeWrite = FsrWriteView(graph, shadingChange.Value());
    auto reactiveMasksWrite = FsrWriteView(graph, reactiveMasks.Value());
    auto newLocksWrite = FsrWriteView(graph, newLocks.Value());
    auto accumulationWriteView = FsrWriteView(graph, accumulationWrite);
    auto lumaHistoryWriteView = FsrWriteView(graph, lumaHistoryWrite);
    auto lumaInstabilityWrite = FsrWriteView(graph, lumaInstability.Value());
    auto upscaledWriteView = FsrWriteView(graph, upscaledWrite);
    auto outputWrite = FsrWriteView(graph, output.Value());
    Result<GraphTextureView> spdMipWrites[FsrSpdStoredMips] = {
        FsrWriteView(graph, spdMips.Value(), 0), FsrWriteView(graph, spdMips.Value(), 1),
        FsrWriteView(graph, spdMips.Value(), 2), FsrWriteView(graph, spdMips.Value(), 3),
        FsrWriteView(graph, spdMips.Value(), 4), FsrWriteView(graph, spdMips.Value(), 5),
    };
    graphics::TextureViewDesc spdReadDesc;
    auto spdRead = graph.CreateTextureView(spdMips.Value(), spdReadDesc);
    if (!motionWrite || !dilatedMotionWrite || !dilatedDepthWrite || !reconstructedWrite ||
        !farthestDepthWrite || !lumaWrite || !atomicWrite || !frameInfoWrite ||
        !farthestMip1Write || !shadingChangeWrite || !reactiveMasksWrite || !newLocksWrite ||
        !accumulationWriteView || !lumaHistoryWriteView || !lumaInstabilityWrite ||
        !upscaledWriteView || !outputWrite || !spdRead) {
        return ResultType::Failure(ErrorCode::OutOfMemory);
    }

    for (const Result<GraphTextureView>& view : spdMipWrites) {
        if (!view) {
            return ResultType::Failure(view.Error());
        }
    }

    auto* prepareMotion = graph.AllocateParameters<FsrPrepareMotionParameters>();
    auto* prepareInputs = graph.AllocateParameters<FsrPrepareInputsParameters>();
    auto* lumaPyramid = graph.AllocateParameters<FsrLumaPyramidParameters>();
    auto* shadingPyramid = graph.AllocateParameters<FsrShadingChangePyramidParameters>();
    auto* shading = graph.AllocateParameters<FsrShadingChangeParameters>();
    auto* reactivity = graph.AllocateParameters<FsrPrepareReactivityParameters>();
    auto* instability = graph.AllocateParameters<FsrLumaInstabilityParameters>();
    auto* accumulate = graph.AllocateParameters<FsrAccumulateParameters>();
    auto* rcas = graph.AllocateParameters<FsrRcasParameters>();
    if (prepareMotion == nullptr || prepareInputs == nullptr || lumaPyramid == nullptr ||
        shadingPyramid == nullptr || shading == nullptr || reactivity == nullptr ||
        instability == nullptr || accumulate == nullptr || rcas == nullptr) {
        return ResultType::Failure(ErrorCode::OutOfMemory);
    }

    const bool sharpen = inputs.sharpness > 0.0f;
    const ComputeGroupCount renderGroups =
        GroupCountFor(static_cast<uint32>(inputs.renderSize.x),
                      static_cast<uint32>(inputs.renderSize.y), FsrTileSize, FsrTileSize);
    const ComputeGroupCount shadingGroups =
        GroupCountFor(static_cast<uint32>(inputs.renderSize.x) / 2,
                      static_cast<uint32>(inputs.renderSize.y) / 2, FsrTileSize, FsrTileSize);
    const ComputeGroupCount upscaleGroups =
        GroupCountFor(upscaleWidth, upscaleHeight, FsrTileSize, FsrTileSize);
    const ComputeGroupCount rcasGroups =
        GroupCountFor(upscaleWidth, upscaleHeight, FsrRcasTileSize, FsrRcasTileSize);
    const FsrSpdSetup spd = ComputeFsrSpdSetup(0, 0, static_cast<uint32>(inputs.renderSize.x),
                                               static_cast<uint32>(inputs.renderSize.y));
    const ComputeGroupCount spdGroups{spd.groupsX, spd.groupsY, 1};
    FsrSpdConstants spdConstants;
    spdConstants.counts = {spd.mips, spd.numWorkGroups, spd.workGroupOffsetX, spd.workGroupOffsetY};
    spdConstants.size = {static_cast<uint32>(inputs.renderSize.x),
                         static_cast<uint32>(inputs.renderSize.y), 0u, 0u};

    FsrPrepareMotionConstants motionConstants;
    motionConstants.rect = {inputs.colorRectMin.x, inputs.colorRectMin.y, inputs.renderSize.x,
                            inputs.renderSize.y};
    motionConstants.flags = {inputs.motion.IsNull() ? 0u : 1u, 0u, 0u, 0u};
    motionConstants.clipToPrevClip = ToShaderMatrix(inputs.clipToPrevClip);

    // 파라미터다(읽기는 bilinear clamp 짝 샘플러 — FFX s_LinearClamp).
    FsrRead(prepareMotion->sceneDepth, inputs.depth);
    FsrRead(prepareMotion->sceneVelocity, velocity);
    prepareMotion->fsrMotionTarget.view = motionWrite.Value();

    FsrRead(prepareInputs->fsrInputMotionVectors, motion.Value());
    FsrRead(prepareInputs->fsrInputDepth, inputs.depth);
    FsrRead(prepareInputs->fsrInputColor, inputs.color);
    prepareInputs->fsrDilatedMotionVectorsTarget.view = dilatedMotionWrite.Value();
    prepareInputs->fsrDilatedDepthTarget.view = dilatedDepthWrite.Value();
    prepareInputs->fsrReconstructedPreviousNearestDepthTarget.view = reconstructedWrite.Value();
    prepareInputs->fsrFarthestDepthTarget.view = farthestDepthWrite.Value();
    prepareInputs->fsrCurrentLumaTarget.view = lumaWrite.Value();

    FsrRead(lumaPyramid->fsrCurrentLuma, lumaCurrent);
    FsrRead(lumaPyramid->fsrFarthestDepth, farthestDepth.Value());
    lumaPyramid->fsrSpdGlobalAtomicTarget.view = atomicWrite.Value();
    lumaPyramid->fsrFrameInfoTarget.view = frameInfoWrite.Value();
    lumaPyramid->fsrSpdMip5Target.view = spdMipWrites[FsrSpdLumaMip].Value();
    lumaPyramid->fsrFarthestDepthMip1Target.view = farthestMip1Write.Value();

    FsrRead(shadingPyramid->fsrCurrentLuma, lumaCurrent);
    FsrRead(shadingPyramid->fsrPreviousLuma, lumaPrevious);
    FsrRead(shadingPyramid->fsrDilatedMotionVectors, dilatedMotion.Value());
    FsrRead(shadingPyramid->fsrInputExposure, exposure);
    shadingPyramid->fsrSpdGlobalAtomicTarget.view = atomicWrite.Value();
    shadingPyramid->fsrSpdMip0Target.view = spdMipWrites[0].Value();
    shadingPyramid->fsrSpdMip1Target.view = spdMipWrites[1].Value();
    shadingPyramid->fsrSpdMip2Target.view = spdMipWrites[2].Value();
    shadingPyramid->fsrSpdMip3Target.view = spdMipWrites[3].Value();
    shadingPyramid->fsrSpdMip4Target.view = spdMipWrites[4].Value();
    shadingPyramid->fsrSpdMip5Target.view = spdMipWrites[5].Value();

    shading->fsrSpdMips.view = spdRead.Value();
    shading->fsrSpdMips.sampler = SamplerOverride::Of(FsrLinearClampSampler());
    shading->fsrShadingChangeTarget.view = shadingChangeWrite.Value();

    FsrRead(reactivity->fsrReconstructedPreviousNearestDepth, reconstructed.Value());
    FsrRead(reactivity->fsrDilatedMotionVectors, dilatedMotion.Value());
    FsrRead(reactivity->fsrDilatedDepth, dilatedDepth.Value());
    FsrRead(reactivity->fsrReactiveMask, reactive);
    FsrRead(reactivity->fsrTransparencyAndCompositionMask, transparency);
    FsrRead(reactivity->fsrAccumulation, accumulationRead);
    FsrRead(reactivity->fsrShadingChange, shadingChange.Value());
    FsrRead(reactivity->fsrCurrentLuma, lumaCurrent);
    FsrRead(reactivity->fsrInputExposure, exposure);
    reactivity->fsrDilatedReactiveMasksTarget.view = reactiveMasksWrite.Value();
    reactivity->fsrNewLocksTarget.view = newLocksWrite.Value();
    reactivity->fsrAccumulationTarget.view = accumulationWriteView.Value();

    FsrRead(instability->fsrInputExposure, exposure);
    FsrRead(instability->fsrDilatedReactiveMasks, reactiveMasks.Value());
    FsrRead(instability->fsrDilatedMotionVectors, dilatedMotion.Value());
    FsrRead(instability->fsrFrameInfo, frameInfo);
    FsrRead(instability->fsrLumaHistory, lumaHistoryRead);
    FsrRead(instability->fsrFarthestDepthMip1, farthestDepthMip1.Value());
    FsrRead(instability->fsrCurrentLuma, lumaCurrent);
    instability->fsrLumaHistoryTarget.view = lumaHistoryWriteView.Value();
    instability->fsrLumaInstabilityTarget.view = lumaInstabilityWrite.Value();

    FsrRead(accumulate->fsrInputExposure, exposure);
    FsrRead(accumulate->fsrDilatedReactiveMasks, reactiveMasks.Value());
    FsrRead(accumulate->fsrDilatedMotionVectors, dilatedMotion.Value());
    FsrRead(accumulate->fsrInternalUpscaled, upscaledRead);
    FsrRead(accumulate->fsrLanczosLut, lanczosLut.Value());
    FsrRead(accumulate->fsrFarthestDepthMip1, farthestDepthMip1.Value());
    FsrRead(accumulate->fsrCurrentLuma, lumaCurrent);
    FsrRead(accumulate->fsrLumaInstability, lumaInstability.Value());
    FsrRead(accumulate->fsrInputColor, inputs.color);
    accumulate->fsrInternalUpscaledTarget.view = upscaledWriteView.Value();
    accumulate->fsrNewLocksTarget.view = newLocksWrite.Value();
    if (!sharpen) {
        accumulate->fsrUpscaledOutputTarget.view = outputWrite.Value();
    }

    FsrRead(rcas->fsrInputExposure, exposure);
    FsrRead(rcas->fsrRcasInput, upscaledWrite);
    rcas->fsrUpscaledOutputTarget.view = outputWrite.Value();
    FsrRcasConstants rcasConstants;
    rcasConstants.config = FsrRcasConfig(inputs.sharpness);

    // reactive 생성(FFX ffxFsr3UpscalerContextGenerateReactiveMask — dispatch 앞)이다.
    FsrGenerateReactiveConstants reactiveConstants;
    reactiveConstants.factors = {FsrAutoReactiveScale, FsrAutoReactiveThreshold,
                                 FsrAutoReactiveBinaryValue, 0.0f};
    reactiveConstants.flags = {FsrAutoReactiveFlags, 0u, 0u, 0u};
    FsrGenerateReactiveParameters* generate = nullptr;
    if (!autoReactive.IsNull()) {
        auto reactiveWrite = FsrWriteView(graph, autoReactive);
        generate = graph.AllocateParameters<FsrGenerateReactiveParameters>();
        if (!reactiveWrite || generate == nullptr) {
            return ResultType::Failure(ErrorCode::OutOfMemory);
        }

        FsrRead(generate->fsrOpaqueOnly, inputs.preTranslucencyColor);
        FsrRead(generate->fsrInputColor, inputs.color);
        generate->fsrAutoReactiveTarget.view = reactiveWrite.Value();
    }

    // dispatch(FFX 순서 — reactive 생성·motion 준비가 앞에 선다).
    const auto add = [&](FsrPass pass, Span<const uint8> root, const auto* parameters,
                         ComputeGroupCount groups) noexcept {
        const uint32 index = static_cast<uint32>(pass);
        return AddFsrPass(graph, cache, set, shaders_.entries[index], *shaders_.resourceMaps[index],
                          shaders_.hasConstants[index] ? &shaders_.constantMaps[index] : nullptr,
                          constants.Value(), pass, shaders_.rootConstantBytes[index], root,
                          parameters, groups);
    };
    const Span<const uint8> noRoot;
    Result<void> added = Result<void>::Success();
    if (generate != nullptr) {
        added =
            add(FsrPass::GenerateReactive, FsrRootBytes(reactiveConstants), generate, renderGroups);
    }

    if (added) {
        added =
            add(FsrPass::PrepareMotion, FsrRootBytes(motionConstants), prepareMotion, renderGroups);
    }

    if (added) {
        added = add(FsrPass::PrepareInputs, noRoot, prepareInputs, renderGroups);
    }

    if (added) {
        added = add(FsrPass::LumaPyramid, FsrRootBytes(spdConstants), lumaPyramid, spdGroups);
    }

    if (added) {
        added = add(FsrPass::ShadingChangePyramid, FsrRootBytes(spdConstants), shadingPyramid,
                    spdGroups);
    }

    if (added) {
        added = add(FsrPass::ShadingChange, noRoot, shading, shadingGroups);
    }

    if (added) {
        added = add(FsrPass::PrepareReactivity, noRoot, reactivity, renderGroups);
    }

    if (added) {
        added = add(FsrPass::LumaInstability, noRoot, instability, renderGroups);
    }

    if (added) {
        added = add(sharpen ? FsrPass::AccumulateSharpen : FsrPass::Accumulate, noRoot, accumulate,
                    upscaleGroups);
    }

    if (added && sharpen) {
        added = add(FsrPass::Rcas, FsrRootBytes(rcasConstants), rcas, rcasGroups);
    }

    if (!added) {
        return ResultType::Failure(added.Error());
    }

    // 오래 사는 자원을 내보낸다(import 자원은 같은 handle — RenderGraph 7.4절).
    RenderHandle exported[FsrPersistentTextureCount];
    for (uint32 index = 0; index < FsrPersistentTextureCount; ++index) {
        auto handle = graph.ExportTexture(persistent[index], graphics::ResourceAccess::SrvCompute);
        if (!handle) {
            if (fresh) {
                for (uint32 previous = 0; previous < index; ++previous) {
                    context->persistent[previous] = exported[previous];
                }

                RetireContextHandles(*context);
            }

            return ResultType::Failure(handle.Error());
        }

        exported[index] = handle.Value();
    }

    for (uint32 index = 0; index < FsrPersistentTextureCount; ++index) {
        context->persistent[index] = exported[index];
    }

    context->created = true;
    context->constants = state;
    context->parity = read;
    return ResultType::Success(output.Value());
}

void FsrUpscaler::RetireView(ViewId view) noexcept {
    for (usize index = contexts_.Size(); index > 0; --index) {
        if (contexts_[index - 1].view == view) {
            RemoveContextAt(index - 1);
        }
    }
}

void FsrUpscaler::RetireSceneView(RenderSceneId scene, ViewId view) noexcept {
    for (usize index = 0; index < contexts_.Size(); ++index) {
        if (contexts_[index].scene == scene && contexts_[index].view == view) {
            RemoveContextAt(index);
            return;
        }
    }
}

void FsrUpscaler::ReleaseAll() noexcept {
    for (usize index = contexts_.Size(); index > 0; --index) {
        RemoveContextAt(index - 1);
    }

    shaders_ = Shaders{};
}

void FsrUpscaler::TakeRetiredHandles(Array<RenderHandle>& retired) noexcept {
    usize taken = 0;
    for (; taken < pendingRetire_.Size(); ++taken) {
        if (!retired.TryPushBack(pendingRetire_[taken])) {
            if (!retireFailureLogged_) {
                retireFailureLogged_ = true;
                Log::Error(LogRenderer, "Renderer FSR could not hand its released history "
                                        "textures to the renderer; it tries again next frame");
            }

            break;
        }
    }

    if (taken != 0) {
        (void)pendingRetire_.TryRemoveAt(0, taken);
    }
}

usize FsrUpscaler::ContextCount() const noexcept {
    return contexts_.Size();
}

bool FsrUpscaler::ContextSizes(RenderSceneId scene, ViewId view, IntVec2& maxRenderSize,
                               IntVec2& upscaleSize) const noexcept {
    for (const Context& context : contexts_) {
        if (context.scene == scene && context.view == view) {
            maxRenderSize = context.maxRenderSize;
            upscaleSize = context.upscaleSize;
            return true;
        }
    }

    return false;
}

} // namespace rocks::render

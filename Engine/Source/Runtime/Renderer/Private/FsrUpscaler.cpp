#include <Renderer/FsrUpscaler.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Platform/Atomics.h>
#include <RenderBase/ClearResources.h>
#include <RenderBase/ComputeDispatch.h>
#include <Renderer/PostChainGpu.h>
#include <Renderer/RenderView.h>
#include <Renderer/RendererGpu.h>
#include <Renderer/RendererLog.h>
#include <Renderer/UpscalerComputePass.h>
#include <Renderer/ViewResolution.h>
#include <RendererShaders/FsrShaderParameters.h>
#include <RendererShaders/FsrShaderParameters.shaderparams.h>
#include <RendererShaders/FsrShaderTypes.h>

// FSR 3.1 host다(Docs/Design/Renderer 50.6절 UP2c — FFX ffx_fsr3upscaler.cpp fsr3upscalerDispatch를
// Rocks 렌더 그래프로 다시 쓴 것).
namespace rocks::render {

namespace {

TraceScopeName FsrPrepareInputsPassName("Renderer.FsrPrepareInputs");
TraceScopeName FsrLumaPyramidPassName("Renderer.FsrLumaPyramid");
TraceScopeName FsrShadingChangePyramidPassName("Renderer.FsrShadingChangePyramid");
TraceScopeName FsrShadingChangePassName("Renderer.FsrShadingChange");
TraceScopeName FsrPrepareReactivityPassName("Renderer.FsrPrepareReactivity");
TraceScopeName FsrLumaInstabilityPassName("Renderer.FsrLumaInstability");
TraceScopeName FsrAccumulatePassName("Renderer.FsrAccumulate");
TraceScopeName FsrRcasPassName("Renderer.FsrRcas");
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

UpscalerComputePassInfo MakeFsrPassInfo(const shader::ShaderTypeName* type, uint32 permutation,
                                        const shader::ShaderParameterLayout* layout,
                                        uint32 rootBytes, TraceScopeName* name,
                                        const char* what) noexcept {
    UpscalerComputePassInfo info;
    info.type = type;
    info.permutation = permutation;
    info.layout = layout;
    info.rootBytes = rootBytes;
    info.name = name;
    info.what = what;
    return info;
}

// pass 하나의 고정 정보다(쓰기 이름은 FsrBindingNames).
UpscalerComputePassInfo FsrPassInfoOf(FsrPass pass) noexcept {
    UpscalerComputePassInfo info;
    switch (pass) {
    case FsrPass::PrepareInputs:
        info = MakeFsrPassInfo(&FsrPrepareInputsComputeType, 0,
                               &shader::ShaderParameterLayoutOf<FsrPrepareInputsParameters>(), 0,
                               &FsrPrepareInputsPassName, "FSR prepare inputs");
        break;
    case FsrPass::LumaPyramid:
        info =
            MakeFsrPassInfo(&FsrLumaPyramidComputeType, 0,
                            &shader::ShaderParameterLayoutOf<FsrLumaPyramidParameters>(),
                            sizeof(FsrSpdConstants), &FsrLumaPyramidPassName, "FSR luma pyramid");
        break;
    case FsrPass::ShadingChangePyramid:
        info =
            MakeFsrPassInfo(&FsrShadingChangePyramidComputeType, 0,
                            &shader::ShaderParameterLayoutOf<FsrShadingChangePyramidParameters>(),
                            sizeof(FsrSpdConstants), &FsrShadingChangePyramidPassName,
                            "FSR shading change pyramid");
        break;
    case FsrPass::ShadingChange:
        info = MakeFsrPassInfo(&FsrShadingChangeComputeType, 0,
                               &shader::ShaderParameterLayoutOf<FsrShadingChangeParameters>(), 0,
                               &FsrShadingChangePassName, "FSR shading change");
        break;
    case FsrPass::PrepareReactivity:
        info = MakeFsrPassInfo(&FsrPrepareReactivityComputeType, 0,
                               &shader::ShaderParameterLayoutOf<FsrPrepareReactivityParameters>(),
                               0, &FsrPrepareReactivityPassName, "FSR prepare reactivity");
        break;
    case FsrPass::LumaInstability:
        info = MakeFsrPassInfo(&FsrLumaInstabilityComputeType, 0,
                               &shader::ShaderParameterLayoutOf<FsrLumaInstabilityParameters>(), 0,
                               &FsrLumaInstabilityPassName, "FSR luma instability");
        break;
    case FsrPass::Accumulate:
        info = MakeFsrPassInfo(&FsrAccumulateComputeType, 0,
                               &shader::ShaderParameterLayoutOf<FsrAccumulateParameters>(), 0,
                               &FsrAccumulatePassName, "FSR accumulate");
        break;
    case FsrPass::AccumulateSharpen:
        info = MakeFsrPassInfo(&FsrAccumulateComputeType, FsrApplySharpeningPermutation,
                               &shader::ShaderParameterLayoutOf<FsrAccumulateParameters>(), 0,
                               &FsrAccumulatePassName, "FSR accumulate (sharpen)");
        break;
    case FsrPass::Rcas:
        info = MakeFsrPassInfo(&FsrRcasComputeType, 0,
                               &shader::ShaderParameterLayoutOf<FsrRcasParameters>(),
                               sizeof(FsrRcasConstants), &FsrRcasPassName, "FSR RCAS");
        break;
    }

    return info;
}

// pass의 쓰기 텍스처 이름(slot 순서)이다. sharpen 판 accumulate는 출력을 쓰지 않는다(RCAS가 쓴다).
graphics::PipelineBindingNames FsrBindingNames(FsrPass pass) noexcept {
    graphics::PipelineBindingNames names;
    switch (pass) {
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
    }

    return names;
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

    auto view = UpscalerWriteView(graph, texture, mip);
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

// 절반 크기(최소 1)다 — FFX SPD mip 1 자원 크기.
uint32 FsrHalf(int32 size) noexcept {
    return math::Max(static_cast<uint32>(size) / 2, 1u);
}

} // namespace

FsrUpscaler::FsrUpscaler(Allocator& allocator, const ShaderSet* engineShaders) noexcept
    : allocator_(&allocator), contexts_(allocator), pendingRetire_(allocator),
      inputPasses_(allocator),
      engineShadersPresent_(engineShaders == nullptr || static_cast<bool>(engineShaders->FindEntry(
                                                            FsrAccumulateComputeType.hash))) {
}

FsrUpscaler::~FsrUpscaler() = default;

TemporalUpscalerMethod FsrUpscaler::Method() const noexcept {
    return TemporalUpscalerMethod::Fsr;
}

UpscalerCaps FsrUpscaler::QueryCaps(const graphics::DeviceCaps& caps) const noexcept {
    const graphics::DeviceFeatures& features = caps.features;
    UpscalerCaps out;
    out.supported = features.computeShaders && features.storageImageExtendedFormats &&
                    features.typedUavLoadAdditionalFormats && features.textureViewRanges &&
                    engineShadersPresent_;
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
    const shader::ShaderParameterLayout* constants =
        &shader::ShaderParameterLayoutOf<FsrUpscalerConstants>();
    for (uint32 index = 0; index < FsrPassCount; ++index) {
        const FsrPass pass = static_cast<FsrPass>(index);
        UpscalerComputePassInfo info = FsrPassInfoOf(pass);
        info.bindings = FsrBindingNames(pass);
        if (auto added =
                opened.passes[index].Open(*allocator_, set, info, constants, missingShadersLogged_);
            !added) {
            return added;
        }
    }

    shaders_ = Move(opened);
    return Result<void>::Success();
}

namespace {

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

    // 만든 그래프가 실패했으면 이력 텍스처에 장치 자원이 없다. 이력 없이 다시 만든다.
    if (context->created) {
        for (uint32 index = 0; index < FsrPersistentTextureCount; ++index) {
            if (!graph.CanImport(context->persistent[index])) {
                Log::Warning(LogRenderer,
                             "Renderer FSR history texture {Name} has no device resource (the "
                             "frame that made it failed); the view's history restarts",
                             FsrPersistentNames[index]);
                RetireContextHandles(*context);
                break;
            }
        }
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
                return ResultType::Failure(imported.Error());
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
                CreateUpscalerTexture(graph, single ? 1u : (upscaled ? upscaleWidth : maxWidth),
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
    auto dilatedMotion =
        CreateUpscalerTexture(graph, maxWidth, maxHeight, FsrMotionFormat, "FsrDilatedMotion");
    auto dilatedDepth =
        CreateUpscalerTexture(graph, maxWidth, maxHeight, FsrDilatedDepthFormat, "FsrDilatedDepth");
    auto reconstructed =
        CreateUpscalerTexture(graph, maxWidth, maxHeight, FsrReconstructedDepthFormat,
                              "FsrReconstructedPreviousNearestDepth");
    auto farthestDepth =
        CreateUpscalerTexture(graph, maxWidth, maxHeight, FsrHalfFormat, "FsrFarthestDepth");
    auto farthestDepthMip1 =
        CreateUpscalerTexture(graph, halfWidth, halfHeight, FsrHalfFormat, "FsrFarthestDepthMip1");
    auto lumaInstability =
        CreateUpscalerTexture(graph, maxWidth, maxHeight, FsrHalfFormat, "FsrLumaInstability");
    auto spdMips = CreateUpscalerTexture(graph, halfWidth, halfHeight, FsrSpdMipsFormat,
                                         "FsrSpdMips", spdMipCount);
    auto spdAtomic = CreateUpscalerTexture(graph, 1, 1, FsrAtomicFormat, "FsrSpdAtomic");
    auto shadingChange =
        CreateUpscalerTexture(graph, halfWidth, halfHeight, FsrMaskFormat, "FsrShadingChange");
    auto newLocks =
        CreateUpscalerTexture(graph, upscaleWidth, upscaleHeight, FsrMaskFormat, "FsrNewLocks");
    auto reactiveMasks = CreateUpscalerTexture(graph, maxWidth, maxHeight, FsrReactiveMasksFormat,
                                               "FsrDilatedReactiveMasks");
    auto output = CreateUpscalerTexture(graph, upscaleWidth, upscaleHeight, FsrUpscaledFormat,
                                        "FsrUpscaledOutput");
    if (!dilatedMotion || !dilatedDepth || !reconstructed || !farthestDepth || !farthestDepthMip1 ||
        !lumaInstability || !spdMips || !spdAtomic || !shadingChange || !newLocks ||
        !reactiveMasks || !output) {
        return ResultType::Failure(ErrorCode::OutOfMemory);
    }

    int16 lut[FsrLanczosLutWidth] = {};
    BuildFsrLanczosLut(lut);
    int16 lutPixels[FsrLanczosLutWidth * 2] = {};
    for (uint32 index = 0; index < FsrLanczosLutWidth; ++index) {
        lutPixels[index * 2] = lut[index];
    }

    const float zeroExposure[4] = {};
    auto lanczosLut = CreateUpscalerConstantTexture(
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
    GraphTexture defaultMask{};
    if (reactive.IsNull() && !inputs.preTranslucencyColor.IsNull()) {
        // reactive 생성(FFX ffxFsr3UpscalerContextGenerateReactiveMask — dispatch 앞, 공용 입력
        // pass)이다.
        UpscalerInputPasses::ReactiveInputs reactiveInputs;
        reactiveInputs.preTranslucencyColor = inputs.preTranslucencyColor;
        reactiveInputs.color = inputs.color;
        reactiveInputs.rectMin = inputs.colorRectMin;
        reactiveInputs.renderSize = inputs.renderSize;
        reactiveInputs.extent = inputs.colorExtent;
        auto made = inputPasses_.AddReactiveMask(graph, cache, set, reactiveInputs);
        if (!made) {
            return ResultType::Failure(made.Error());
        }

        reactive = made.Value();
    }

    if (reactive.IsNull() || transparency.IsNull()) {
        auto made = CreateUpscalerTexture(graph, extentWidth, extentHeight, FsrMaskFormat,
                                          "FsrDefaultMask");
        if (!made) {
            return ResultType::Failure(made.Error());
        }

        defaultMask = made.Value();
        reactive = reactive.IsNull() ? defaultMask : reactive;
        transparency = transparency.IsNull() ? defaultMask : transparency;
    }

    // 노출이 없으면 1×1 값 0(FFX 기본 — 셰이더가 1로 읽는다)이다.
    GraphTexture exposure = inputs.exposure;
    if (exposure.IsNull()) {
        auto defaultExposure = CreateUpscalerConstantTexture(
            graph, 1, PostExposureFormat,
            Span<const uint8>(reinterpret_cast<const uint8*>(zeroExposure), sizeof(zeroExposure)),
            "FsrDefaultExposure");
        if (!defaultExposure) {
            return ResultType::Failure(defaultExposure.Error());
        }

        exposure = defaultExposure.Value();
    }

    // motion 준비(공용 입력 pass — context 최대 render 크기 텍스처)다.
    UpscalerInputPasses::MotionInputs motionInputs;
    motionInputs.depth = inputs.depth;
    motionInputs.velocity = inputs.motion;
    motionInputs.rectMin = inputs.colorRectMin;
    motionInputs.renderSize = inputs.renderSize;
    motionInputs.textureSize = context->maxRenderSize;
    motionInputs.clipToPrevClip = inputs.clipToPrevClip;
    auto motion = inputPasses_.AddMotion(graph, cache, set, motionInputs);
    if (!motion) {
        return ResultType::Failure(motion.Error());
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
    auto dilatedMotionWrite = UpscalerWriteView(graph, dilatedMotion.Value());
    auto dilatedDepthWrite = UpscalerWriteView(graph, dilatedDepth.Value());
    auto reconstructedWrite = UpscalerWriteView(graph, reconstructed.Value());
    auto farthestDepthWrite = UpscalerWriteView(graph, farthestDepth.Value());
    auto lumaWrite = UpscalerWriteView(graph, lumaCurrent);
    auto atomicWrite = UpscalerWriteView(graph, spdAtomic.Value());
    auto frameInfoWrite = UpscalerWriteView(graph, frameInfo);
    auto farthestMip1Write = UpscalerWriteView(graph, farthestDepthMip1.Value());
    auto shadingChangeWrite = UpscalerWriteView(graph, shadingChange.Value());
    auto reactiveMasksWrite = UpscalerWriteView(graph, reactiveMasks.Value());
    auto newLocksWrite = UpscalerWriteView(graph, newLocks.Value());
    auto accumulationWriteView = UpscalerWriteView(graph, accumulationWrite);
    auto lumaHistoryWriteView = UpscalerWriteView(graph, lumaHistoryWrite);
    auto lumaInstabilityWrite = UpscalerWriteView(graph, lumaInstability.Value());
    auto upscaledWriteView = UpscalerWriteView(graph, upscaledWrite);
    auto outputWrite = UpscalerWriteView(graph, output.Value());
    Result<GraphTextureView> spdMipWrites[FsrSpdStoredMips] = {
        UpscalerWriteView(graph, spdMips.Value(), 0), UpscalerWriteView(graph, spdMips.Value(), 1),
        UpscalerWriteView(graph, spdMips.Value(), 2), UpscalerWriteView(graph, spdMips.Value(), 3),
        UpscalerWriteView(graph, spdMips.Value(), 4), UpscalerWriteView(graph, spdMips.Value(), 5),
    };
    graphics::TextureViewDesc spdReadDesc;
    auto spdRead = graph.CreateTextureView(spdMips.Value(), spdReadDesc);
    if (!dilatedMotionWrite || !dilatedDepthWrite || !reconstructedWrite || !farthestDepthWrite ||
        !lumaWrite || !atomicWrite || !frameInfoWrite || !farthestMip1Write ||
        !shadingChangeWrite || !reactiveMasksWrite || !newLocksWrite || !accumulationWriteView ||
        !lumaHistoryWriteView || !lumaInstabilityWrite || !upscaledWriteView || !outputWrite ||
        !spdRead) {
        return ResultType::Failure(ErrorCode::OutOfMemory);
    }

    for (const Result<GraphTextureView>& view : spdMipWrites) {
        if (!view) {
            return ResultType::Failure(view.Error());
        }
    }

    auto* prepareInputs = graph.AllocateParameters<FsrPrepareInputsParameters>();
    auto* lumaPyramid = graph.AllocateParameters<FsrLumaPyramidParameters>();
    auto* shadingPyramid = graph.AllocateParameters<FsrShadingChangePyramidParameters>();
    auto* shading = graph.AllocateParameters<FsrShadingChangeParameters>();
    auto* reactivity = graph.AllocateParameters<FsrPrepareReactivityParameters>();
    auto* instability = graph.AllocateParameters<FsrLumaInstabilityParameters>();
    auto* accumulate = graph.AllocateParameters<FsrAccumulateParameters>();
    auto* rcas = graph.AllocateParameters<FsrRcasParameters>();
    if (prepareInputs == nullptr || lumaPyramid == nullptr || shadingPyramid == nullptr ||
        shading == nullptr || reactivity == nullptr || instability == nullptr ||
        accumulate == nullptr || rcas == nullptr) {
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

    // 파라미터다(읽기는 bilinear clamp 짝 샘플러 — FFX s_LinearClamp).
    UpscalerRead(prepareInputs->fsrInputMotionVectors, motion.Value());
    UpscalerRead(prepareInputs->fsrInputDepth, inputs.depth);
    UpscalerRead(prepareInputs->fsrInputColor, inputs.color);
    prepareInputs->fsrDilatedMotionVectorsTarget.view = dilatedMotionWrite.Value();
    prepareInputs->fsrDilatedDepthTarget.view = dilatedDepthWrite.Value();
    prepareInputs->fsrReconstructedPreviousNearestDepthTarget.view = reconstructedWrite.Value();
    prepareInputs->fsrFarthestDepthTarget.view = farthestDepthWrite.Value();
    prepareInputs->fsrCurrentLumaTarget.view = lumaWrite.Value();

    UpscalerRead(lumaPyramid->fsrCurrentLuma, lumaCurrent);
    UpscalerRead(lumaPyramid->fsrFarthestDepth, farthestDepth.Value());
    lumaPyramid->fsrSpdGlobalAtomicTarget.view = atomicWrite.Value();
    lumaPyramid->fsrFrameInfoTarget.view = frameInfoWrite.Value();
    lumaPyramid->fsrSpdMip5Target.view = spdMipWrites[FsrSpdLumaMip].Value();
    lumaPyramid->fsrFarthestDepthMip1Target.view = farthestMip1Write.Value();

    UpscalerRead(shadingPyramid->fsrCurrentLuma, lumaCurrent);
    UpscalerRead(shadingPyramid->fsrPreviousLuma, lumaPrevious);
    UpscalerRead(shadingPyramid->fsrDilatedMotionVectors, dilatedMotion.Value());
    UpscalerRead(shadingPyramid->fsrInputExposure, exposure);
    shadingPyramid->fsrSpdGlobalAtomicTarget.view = atomicWrite.Value();
    shadingPyramid->fsrSpdMip0Target.view = spdMipWrites[0].Value();
    shadingPyramid->fsrSpdMip1Target.view = spdMipWrites[1].Value();
    shadingPyramid->fsrSpdMip2Target.view = spdMipWrites[2].Value();
    shadingPyramid->fsrSpdMip3Target.view = spdMipWrites[3].Value();
    shadingPyramid->fsrSpdMip4Target.view = spdMipWrites[4].Value();
    shadingPyramid->fsrSpdMip5Target.view = spdMipWrites[5].Value();

    shading->fsrSpdMips.view = spdRead.Value();
    shading->fsrSpdMips.sampler = SamplerOverride::Of(UpscalerLinearClampSampler());
    shading->fsrShadingChangeTarget.view = shadingChangeWrite.Value();

    UpscalerRead(reactivity->fsrReconstructedPreviousNearestDepth, reconstructed.Value());
    UpscalerRead(reactivity->fsrDilatedMotionVectors, dilatedMotion.Value());
    UpscalerRead(reactivity->fsrDilatedDepth, dilatedDepth.Value());
    UpscalerRead(reactivity->fsrReactiveMask, reactive);
    UpscalerRead(reactivity->fsrTransparencyAndCompositionMask, transparency);
    UpscalerRead(reactivity->fsrAccumulation, accumulationRead);
    UpscalerRead(reactivity->fsrShadingChange, shadingChange.Value());
    UpscalerRead(reactivity->fsrCurrentLuma, lumaCurrent);
    UpscalerRead(reactivity->fsrInputExposure, exposure);
    reactivity->fsrDilatedReactiveMasksTarget.view = reactiveMasksWrite.Value();
    reactivity->fsrNewLocksTarget.view = newLocksWrite.Value();
    reactivity->fsrAccumulationTarget.view = accumulationWriteView.Value();

    UpscalerRead(instability->fsrInputExposure, exposure);
    UpscalerRead(instability->fsrDilatedReactiveMasks, reactiveMasks.Value());
    UpscalerRead(instability->fsrDilatedMotionVectors, dilatedMotion.Value());
    UpscalerRead(instability->fsrFrameInfo, frameInfo);
    UpscalerRead(instability->fsrLumaHistory, lumaHistoryRead);
    UpscalerRead(instability->fsrFarthestDepthMip1, farthestDepthMip1.Value());
    UpscalerRead(instability->fsrCurrentLuma, lumaCurrent);
    instability->fsrLumaHistoryTarget.view = lumaHistoryWriteView.Value();
    instability->fsrLumaInstabilityTarget.view = lumaInstabilityWrite.Value();

    UpscalerRead(accumulate->fsrInputExposure, exposure);
    UpscalerRead(accumulate->fsrDilatedReactiveMasks, reactiveMasks.Value());
    UpscalerRead(accumulate->fsrDilatedMotionVectors, dilatedMotion.Value());
    UpscalerRead(accumulate->fsrInternalUpscaled, upscaledRead);
    UpscalerRead(accumulate->fsrLanczosLut, lanczosLut.Value());
    UpscalerRead(accumulate->fsrFarthestDepthMip1, farthestDepthMip1.Value());
    UpscalerRead(accumulate->fsrCurrentLuma, lumaCurrent);
    UpscalerRead(accumulate->fsrLumaInstability, lumaInstability.Value());
    UpscalerRead(accumulate->fsrInputColor, inputs.color);
    accumulate->fsrInternalUpscaledTarget.view = upscaledWriteView.Value();
    accumulate->fsrNewLocksTarget.view = newLocksWrite.Value();
    if (!sharpen) {
        accumulate->fsrUpscaledOutputTarget.view = outputWrite.Value();
    }

    UpscalerRead(rcas->fsrInputExposure, exposure);
    UpscalerRead(rcas->fsrRcasInput, upscaledWrite);
    rcas->fsrUpscaledOutputTarget.view = outputWrite.Value();
    FsrRcasConstants rcasConstants;
    rcasConstants.config = FsrRcasConfig(inputs.sharpness);

    // dispatch(FFX 순서 — reactive 생성·motion 준비는 위 공용 입력 pass가 앞에 넣었다).
    const auto add = [&](FsrPass pass, Span<const uint8> root, const void* parameters,
                         ComputeGroupCount groups) noexcept {
        return shaders_.passes[static_cast<uint32>(pass)].Add(graph, cache, constants.Value(), root,
                                                              parameters, groups);
    };
    const Span<const uint8> noRoot;
    Result<void> added = add(FsrPass::PrepareInputs, noRoot, prepareInputs, renderGroups);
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
    inputPasses_.Reset();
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

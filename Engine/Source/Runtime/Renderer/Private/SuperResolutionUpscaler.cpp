#include <Renderer/SuperResolutionUpscaler.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Platform/Atomics.h>
#include <Platform/PlatformMath.h>
#include <RenderBase/ClearResources.h>
#include <RenderBase/ComputeDispatch.h>
#include <Renderer/LensDistortionGpu.h>
#include <Renderer/PostVisualizeSuperResolution.h>
#include <Renderer/RenderView.h>
#include <Renderer/RendererGpu.h>
#include <Renderer/RendererLog.h>
#include <Renderer/TemporalSuperResolutionMath.h>
#include <Renderer/ViewResolution.h>
#include <RendererShaders/SuperResolutionShaderParameters.h>
#include <RendererShaders/SuperResolutionShaderParameters.shaderparams.h>
#include <RendererShaders/SuperResolutionShaderTypes.h>
#include <Shared/SuperResolutionLayout.h>

// temporal super resolution 어댑터다(Docs/Design/Renderer 54.2절 TS2·54.4절 TS4a·54.5절 TS4b —
// UE 5.8 AddTemporalSuperResolutionPasses).
namespace rocks::render {

namespace {

TraceScopeName SuperResolutionClearName("Renderer.SuperResolutionClear");
TraceScopeName SuperResolutionDilateName("Renderer.SuperResolutionDilateVelocity");
TraceScopeName SuperResolutionDecimateName("Renderer.SuperResolutionDecimateHistory");
TraceScopeName SuperResolutionThinName("Renderer.SuperResolutionDetectThinGeometry");
TraceScopeName SuperResolutionFlickerName("Renderer.SuperResolutionMeasureFlicker");
TraceScopeName SuperResolutionRejectName("Renderer.SuperResolutionRejectShading");
TraceScopeName SuperResolutionSpatialName("Renderer.SuperResolutionSpatialAntiAliasing");
TraceScopeName SuperResolutionUpdateName("Renderer.SuperResolutionUpdateHistory");
TraceScopeName SuperResolutionResolveName("Renderer.SuperResolutionResolveHistory");
TraceScopeName SuperResolutionVisualizeName("Renderer.SuperResolutionVisualize");

// 이력 색(보통·알파나 정밀 이력)과 안쪽 텍스처의 형식이다. 셰이더의 image 형식과 같아야 한다.
constexpr graphics::PixelFormat SuperResolutionColorFormat = graphics::PixelFormat::RG11B10Ufloat;
constexpr graphics::PixelFormat SuperResolutionFullColorFormat = graphics::PixelFormat::RGBA16Float;
constexpr graphics::PixelFormat SuperResolutionMaskFormat = graphics::PixelFormat::RGBA8Unorm;
constexpr graphics::PixelFormat SuperResolutionScalarFormat = graphics::PixelFormat::R8Unorm;
constexpr graphics::PixelFormat SuperResolutionErrorFormat = graphics::PixelFormat::R16Float;
constexpr graphics::PixelFormat SuperResolutionDepthFormat = graphics::PixelFormat::RG32Float;
constexpr graphics::PixelFormat SuperResolutionPackedFormat = graphics::PixelFormat::R32Uint;
static_assert(RendererSceneColorFormat == SuperResolutionFullColorFormat,
              "super resolution writes the scene color as RGBA16Float (tsrOutputTarget)");

// 셰이더의 타일 묶음이 요구하는 장치 한도다.
constexpr uint32 SuperResolutionGroupThreads =
    SUPER_RESOLUTION_TILE_SIZE * SUPER_RESOLUTION_TILE_SIZE;
constexpr uint32 SuperResolutionSharedBytes = 32 * 1024;
// 공간 AA가 한쪽으로 찾아가는 화소 수다(품질 1·2).
constexpr uint32 SuperResolutionEdgeSteps[] = {0, 3, 8};
constexpr uint32 SuperResolutionFrameCount = 8;

// 이력 텍스처의 그래프 이름이다(SuperResolutionTexture 순서): 읽는 앞 프레임, 쓰는 벌, 되살리는 벌.
constexpr const char* SuperResolutionPreviousNames[SuperResolutionTextureCount] = {
    "SuperResolutionPreviousColor",   "SuperResolutionPreviousValidity",
    "SuperResolutionPreviousGuide",   "SuperResolutionPreviousUncertainty",
    "SuperResolutionPreviousFlicker", "SuperResolutionPreviousCoverage",
};
constexpr const char* SuperResolutionWrittenNames[SuperResolutionTextureCount] = {
    "SuperResolutionHistoryColor",   "SuperResolutionHistoryValidity",
    "SuperResolutionGuide",          "SuperResolutionGuideUncertainty",
    "SuperResolutionFlickerHistory", "SuperResolutionCoverageHistory",
};
constexpr const char* SuperResolutionResurrectedNames[SuperResolutionTextureCount] = {
    "SuperResolutionResurrectedColor",   "SuperResolutionResurrectedValidity",
    "SuperResolutionResurrectedGuide",   "SuperResolutionResurrectedUncertainty",
    "SuperResolutionResurrectedFlicker", "SuperResolutionResurrectedCoverage",
};

struct SuperResolutionPassDesc {
    const shader::ShaderTypeName* type = nullptr;
    const shader::ShaderParameterLayout* layout = nullptr;
    TraceScopeName* name = nullptr;
    const char* what = "";
};

// pass의 정보다. 쓰기 이름은 그 순열이 선언한 것만 넣는다.
UpscalerComputePassInfo SuperResolutionPassInfo(uint32 index) noexcept {
    UpscalerComputePassInfo info;
    StringView(&writes)[graphics::MaxPipelineNamedSlots] = info.bindings.writableTextures;
    const auto fill = [&info](const shader::ShaderTypeName& type,
                              const shader::ShaderParameterLayout& layout, TraceScopeName& name,
                              const char* what, uint32 permutation) noexcept {
        info.type = &type;
        info.layout = &layout;
        info.name = &name;
        info.what = what;
        info.permutation = permutation;
    };
    // index는 순열이 있는 다섯 가운데 하나면 첫 번호와의 차가 순열이다.
    const auto permutationOf = [index](SuperResolutionPass first, uint32 count,
                                       uint32& permutation) noexcept {
        const uint32 start = static_cast<uint32>(first);
        permutation = index - start;
        return index >= start && index < start + count;
    };
    uint32 permutation = 0;
    if (permutationOf(SuperResolutionPass::DilateVelocityFirst,
                      SuperResolutionDilatePermutationCount, permutation)) {
        fill(SuperResolutionDilateVelocityComputeType,
             shader::ShaderParameterLayoutOf<SuperResolutionDilateVelocityParameters>(),
             SuperResolutionDilateName, "super resolution dilate velocity", permutation);
        writes[0] = "tsrClosestDepthTarget";
        writes[1] = "tsrReprojectionTarget";
        writes[2] = "tsrDilateMaskTarget";
        writes[3] = "tsrOccluderTarget";
        if ((permutation & SuperResolutionFieldPermutation) != 0) {
            writes[4] = "tsrJacobianTarget";
            writes[5] = "tsrBoundaryTarget";
        }
    } else if (permutationOf(SuperResolutionPass::DecimateHistoryFirst,
                             SuperResolutionGuidePermutationCount, permutation)) {
        fill(SuperResolutionDecimateHistoryComputeType,
             shader::ShaderParameterLayoutOf<SuperResolutionDecimateHistoryParameters>(),
             SuperResolutionDecimateName, "super resolution decimate history", permutation);
        writes[0] = "tsrGuideTarget";
        writes[1] = "tsrDecimateMaskTarget";
        writes[2] = "tsrFilledReprojectionTarget";
        if ((permutation & SuperResolutionAlphaPermutation) != 0) {
            writes[3] = "tsrGuideUncertaintyTarget";
        }

        if ((permutation & SuperResolutionFlickerPermutation) != 0) {
            writes[4] = "tsrFlickerTarget";
        }

        if ((permutation & SuperResolutionResurrectionPermutation) != 0) {
            writes[5] = "tsrMovedResurrectedGuideTarget";
            if ((permutation & SuperResolutionAlphaPermutation) != 0) {
                writes[6] = "tsrMovedResurrectedUncertaintyTarget";
            }
        }
    } else if (index == static_cast<uint32>(SuperResolutionPass::DetectThinGeometry)) {
        fill(SuperResolutionDetectThinGeometryComputeType,
             shader::ShaderParameterLayoutOf<SuperResolutionDetectThinGeometryParameters>(),
             SuperResolutionThinName, "super resolution detect thin geometry", 0);
        writes[0] = "tsrThinGeometryTarget";
        writes[1] = "tsrCoverageHistoryTarget";
    } else if (permutationOf(SuperResolutionPass::MeasureFlickerFirst,
                             SuperResolutionFlickerPermutationCount, permutation)) {
        fill(SuperResolutionMeasureFlickerComputeType,
             shader::ShaderParameterLayoutOf<SuperResolutionMeasureFlickerParameters>(),
             SuperResolutionFlickerName, "super resolution measure flicker", permutation);
        writes[0] = "tsrFlickerErrorTarget";
        writes[1] = "tsrFlickerHistoryTarget";
    } else if (permutationOf(SuperResolutionPass::RejectShadingFirst,
                             SuperResolutionRejectPermutationCount, permutation)) {
        fill(SuperResolutionRejectShadingComputeType,
             shader::ShaderParameterLayoutOf<SuperResolutionRejectShadingParameters>(),
             SuperResolutionRejectName, "super resolution reject shading", permutation);
        writes[0] = "tsrRejectionTarget";
        writes[1] = "tsrGuideHistoryTarget";
        writes[2] = "tsrEdgeLumaTarget";
        writes[3] = "tsrEdgeMaskTarget";
        if ((permutation & SuperResolutionAlphaPermutation) != 0) {
            writes[4] = "tsrGuideHistoryUncertaintyTarget";
        }
    } else if (index == static_cast<uint32>(SuperResolutionPass::SpatialAntiAliasing)) {
        fill(SuperResolutionSpatialAntiAliasingComputeType,
             shader::ShaderParameterLayoutOf<SuperResolutionSpatialAntiAliasingParameters>(),
             SuperResolutionSpatialName, "super resolution spatial anti-aliasing", 0);
        writes[0] = "tsrEdgeOffsetTarget";
    } else if (permutationOf(SuperResolutionPass::UpdateHistoryFirst,
                             SuperResolutionUpdatePermutationCount, permutation)) {
        fill(SuperResolutionUpdateHistoryComputeType,
             shader::ShaderParameterLayoutOf<SuperResolutionUpdateHistoryParameters>(),
             SuperResolutionUpdateName, "super resolution update history", permutation);
        const bool alpha = (permutation & SuperResolutionAlphaPermutation) != 0;
        writes[0] = alpha ? "tsrHistoryColorAlphaTarget" : "tsrHistoryColorTarget";
        writes[1] = "tsrHistoryValidityTarget";
        if ((permutation & SuperResolutionWriteOutputPermutation) != 0) {
            writes[2] = "tsrOutputTarget";
        }
    } else if (permutationOf(SuperResolutionPass::VisualizeFirst,
                             SuperResolutionVisualizePermutationCount, permutation)) {
        fill(SuperResolutionVisualizeComputeType,
             shader::ShaderParameterLayoutOf<SuperResolutionVisualizeParameters>(),
             SuperResolutionVisualizeName, "super resolution visualization", permutation);
        info.rootBytes = sizeof(SuperResolutionVisualizeConstants);
        writes[0] = "tsrOutputTarget";
    } else {
        fill(SuperResolutionResolveHistoryComputeType,
             shader::ShaderParameterLayoutOf<SuperResolutionResolveHistoryParameters>(),
             SuperResolutionResolveName, "super resolution resolve history", 0);
        writes[0] = "tsrOutputTarget";
    }

    return info;
}

constexpr uint32 SuperResolutionIndex(SuperResolutionTexture texture) noexcept {
    return static_cast<uint32>(texture);
}

// 이번 프레임이 쓰는 이력 텍스처인가다.
bool SuperResolutionNeeds(const SuperResolutionHistoryRequest& request, uint32 texture) noexcept {
    switch (static_cast<SuperResolutionTexture>(texture)) {
    case SuperResolutionTexture::Uncertainty:
        return request.alpha;
    case SuperResolutionTexture::Flicker:
        return request.flicker;
    case SuperResolutionTexture::Coverage:
        return request.thinGeometry;
    case SuperResolutionTexture::Color:
    case SuperResolutionTexture::Validity:
    case SuperResolutionTexture::Guide:
        return true;
    }

    return false;
}

bool SuperResolutionRecreates(const SuperResolutionHistoryPlan& plan, uint32 texture) noexcept {
    switch (static_cast<SuperResolutionTexture>(texture)) {
    case SuperResolutionTexture::Color:
    case SuperResolutionTexture::Validity:
        return plan.recreateColor;
    case SuperResolutionTexture::Guide:
        return plan.recreateGuide;
    case SuperResolutionTexture::Uncertainty:
        return plan.recreateUncertainty;
    case SuperResolutionTexture::Flicker:
        return plan.recreateFlicker;
    case SuperResolutionTexture::Coverage:
        return plan.recreateCoverage;
    }

    return true;
}

graphics::PixelFormat SuperResolutionFormat(const SuperResolutionHistoryRequest& request,
                                            uint32 texture) noexcept {
    switch (static_cast<SuperResolutionTexture>(texture)) {
    case SuperResolutionTexture::Color:
        return request.fullPrecision ? SuperResolutionFullColorFormat : SuperResolutionColorFormat;
    case SuperResolutionTexture::Guide:
        return SuperResolutionFullColorFormat;
    case SuperResolutionTexture::Flicker:
        return SuperResolutionMaskFormat;
    case SuperResolutionTexture::Validity:
    case SuperResolutionTexture::Uncertainty:
    case SuperResolutionTexture::Coverage:
        return SuperResolutionScalarFormat;
    }

    return SuperResolutionScalarFormat;
}

shader::ShaderFloat4 SuperResolutionSizeAndInverse(IntVec2 size) noexcept {
    const float width = static_cast<float>(size.x);
    const float height = static_cast<float>(size.y);
    return shader::ShaderFloat4{width, height, 1.0f / width, 1.0f / height};
}

ComputeGroupCount SuperResolutionGroups(IntVec2 size, uint32 groupSize) noexcept {
    return GroupCountFor(static_cast<uint32>(size.x), static_cast<uint32>(size.y), groupSize,
                         groupSize);
}

// render ÷ 출력 비율이 범위 안인가다. 올림한 크기라 축마다 한 화소는 봐준다.
bool SuperResolutionFits(int32 render, int32 output) noexcept {
    const float size = static_cast<float>(output);
    return static_cast<float>(render + 1) >= size * SuperResolutionMinFraction &&
           static_cast<float>(render - 1) <= size * SuperResolutionMaxFraction;
}

// 가림 표면(InterlockedMax 대상)을 0으로 지운다.
Result<void> AddSuperResolutionClear(RenderGraph& graph, PipelineCache& cache, ShaderSet& shaders,
                                     GraphTextureView view, uint32 width, uint32 height) noexcept {
    auto failures = graph.Arena().TryNew<uint32>(0u);
    if (!failures) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    GraphPassAccesses accesses(graph);
    accesses.TextureView(view, graphics::ResourceAccess::UavCompute);
    WritableTextureRegion region;
    region.width = width;
    region.height = height;
    ShaderSet* set = &shaders;
    PipelineCache* pipelines = &cache;
    uint32* failed = failures.Value();
    auto added = graph.AddPass(
        SuperResolutionClearName, GraphPassKind::Compute, GraphPassFlags::None, accesses,
        [set, pipelines, view, region, failed](GraphPassContext& pass) noexcept {
            auto cleared =
                ClearWritableTexture(pass.Device(), pass.Commands(), *set, *pipelines,
                                     pass.View(view), ClearValue::Uint(0, 0, 0, 0), region);
            if (!cleared && platform::AtomicFetchAdd(failed, 1u) == 0) {
                Log::Error(LogRenderer,
                           "Renderer super resolution could not clear its occluder texture "
                           "({Error}); this frame's upscale is undefined",
                           ErrorCodeName(cleared.Error()));
            }
        });
    return added ? Result<void>::Success() : Result<void>::Failure(added.Error());
}

} // namespace

struct SuperResolutionUpscaler::Frame {
    ShaderSet* set = nullptr;
    IntVec2 renderSize;
    IntVec2 outputSize;
    SuperResolutionPlan plan;
    SuperResolutionHistoryRequest request;
    SuperResolutionHistoryPlan history;
    // 쓸 벌과 되살릴 벌의 차례다.
    SuperResolutionSlots slots;
    // 되살릴 벌을 읽는가다(차례가 있고 이어 쓸 수 있다).
    bool resurrects = false;
    // 이번 카메라다(벌과 함께 남긴다).
    Vec3d cameraLocation;
    Mat4d translatedWorldToClip = Mat4d::Identity();
    float preExposure = 1.0f;
    GraphConstantBuffer constants;
    // 이력이 없거나 읽지 않는 자리에 묶는 1×1 검정이다.
    GraphTexture black;
    GraphTexture previous[SuperResolutionTextureCount];
    GraphTexture resurrected[SuperResolutionTextureCount];
    GraphTexture written[SuperResolutionTextureCount];
    GraphTextureView writtenViews[SuperResolutionTextureCount];
    // 이번 그래프가 새로 만든 텍스처인가다.
    bool created[SuperResolutionTextureCount] = {};
    // 앞 pass가 UpdateHistory에 넘기는 것이다.
    GraphTexture reprojection;
    GraphTexture rejection;
    GraphTexture edgeOffset;
    GraphTexture closestDepth;
    GraphTexture jacobian;
    GraphTexture boundary;
    // 가시화가 읽는 것이다. 만들지 않은 것은 null이다.
    GraphTexture dilateMask;
    GraphTexture decimateMask;
    GraphTexture thinGeometry;
    // 렌즈 왜곡(54.8절)이다. 하지 않은 프레임의 LUT는 검정이다.
    bool lens = false;
    LensDistortionPlan lensDistortion;
    GraphTexture lensLut;
    GraphTexture previousLensLut;
    GraphTexture resurrectedLensLut;
};

SuperResolutionUpscaler::SuperResolutionUpscaler(Allocator& allocator, uint32 maxTextureSize,
                                                 const ShaderSet* engineShaders) noexcept
    : allocator_(&allocator), contexts_(allocator), pendingRetire_(allocator),
      maxTextureSize_(maxTextureSize),
      engineShadersPresent_(engineShaders == nullptr ||
                            static_cast<bool>(engineShaders->FindEntry(
                                SuperResolutionUpdateHistoryComputeType.hash))) {
}

SuperResolutionUpscaler::~SuperResolutionUpscaler() = default;

TemporalUpscalerMethod SuperResolutionUpscaler::Method() const noexcept {
    return TemporalUpscalerMethod::SuperResolution;
}

UpscalerCaps SuperResolutionUpscaler::QueryCaps(const graphics::DeviceCaps& caps) const noexcept {
    UpscalerCaps out;
    out.supported = caps.features.computeShaders && caps.features.storageImageExtendedFormats &&
                    caps.limits.computeGroupInvocations >= SuperResolutionGroupThreads &&
                    caps.limits.computeSharedMemoryBytes >= SuperResolutionSharedBytes &&
                    engineShadersPresent_;
    out.kind = UpscalerKind::Temporal;
    out.needsDepth = true;
    out.needsMotion = true;
    out.needsJitter = true;
    // 비교하는 색은 preExposure만 보정하면 된다.
    out.needsExposure = false;
    out.hdrInput = true;
    out.propagatesAlpha = true;
    out.orthographic = true;
    // 깜박임 판정이 반투명 앞 장면 색을 읽는다.
    out.needsPreTranslucencyColor = true;
    out.composesSeparateTranslucency = true;
    out.distortsLens = true;
    out.minFraction = SuperResolutionMinFraction;
    out.maxFraction = SuperResolutionMaxFraction;
    return out;
}

Result<UpscalePlan> SuperResolutionUpscaler::Configure(const UpscaleConfig& config) const noexcept {
    ScaledViewRect rect;
    if (!(config.fraction >= SuperResolutionMinFraction &&
          config.fraction <= SuperResolutionMaxFraction) ||
        !ScaleViewRect(IntVec2(0, 0), config.outputSize, config.fraction, rect)) {
        Log::Error(LogRenderer,
                   "Renderer super resolution needs an output size and a fraction in [0.25, 2] "
                   "(fraction {Fraction})",
                   config.fraction);
        return Result<UpscalePlan>::Failure(ErrorCode::InvalidArgument);
    }

    UpscalePlan plan;
    plan.renderSize = rect.size;
    plan.fraction = config.fraction;
    return Result<UpscalePlan>::Success(plan);
}

Result<void> SuperResolutionUpscaler::OpenShaders(ShaderSet& set) noexcept {
    Shaders opened;
    opened.set = &set;
    opened.epoch = set.Epoch();
    const shader::ShaderParameterLayout* constants =
        &shader::ShaderParameterLayoutOf<SuperResolutionConstants>();
    for (uint32 index = 0; index < SuperResolutionPassCount; ++index) {
        if (auto added = opened.passes[index].Open(*allocator_, set, SuperResolutionPassInfo(index),
                                                   constants, missingShadersLogged_);
            !added) {
            return added;
        }
    }

    shaders_ = Move(opened);
    return Result<void>::Success();
}

SuperResolutionUpscaler::Context* SuperResolutionUpscaler::FindContext(RenderSceneId scene,
                                                                       ViewId view) noexcept {
    for (Context& context : contexts_) {
        if (context.scene == scene && context.view == view) {
            return &context;
        }
    }

    return nullptr;
}

void SuperResolutionUpscaler::Retire(RenderHandle& handle) noexcept {
    if (!handle.IsNull() && !pendingRetire_.TryPushBack(handle) && !retireFailureLogged_) {
        retireFailureLogged_ = true;
        Log::Error(LogRenderer,
                   "Renderer super resolution could not queue a history texture for release; it "
                   "stays allocated until the renderer closes");
    }

    handle = RenderHandle{};
}

void SuperResolutionUpscaler::RemoveContextAt(usize index) noexcept {
    for (Slot& slot : contexts_[index].slots) {
        for (RenderHandle& handle : slot.textures) {
            Retire(handle);
        }
    }

    (void)contexts_.TryRemoveAtSwap(index);
}

void SuperResolutionUpscaler::DropLostSlots(const RenderGraph& graph, Context& context) noexcept {
    for (uint32 index = 0; index < SuperResolutionMaxSlotCount; ++index) {
        Slot& slot = context.slots[index];
        bool lost = false;
        for (const RenderHandle handle : slot.textures) {
            lost = lost || (!handle.IsNull() && !graph.CanImport(handle));
        }

        if (!lost) {
            continue;
        }

        Log::Warning(LogRenderer,
                     "Renderer super resolution history slot {Slot} has no device resources (the "
                     "frame that wrote it failed); {Consequence}",
                     index,
                     index == context.current ? "the view's history restarts"
                                              : "it is not used until it is written again");
        for (RenderHandle& handle : slot.textures) {
            Retire(handle);
        }

        slot = Slot{};
    }
}

void SuperResolutionUpscaler::RestartSequence(Context& context,
                                              const SuperResolutionRetention& retention) noexcept {
    if (context.current != 1) {
        const Slot kept = context.slots[context.current];
        context.slots[context.current] = context.slots[1];
        context.slots[1] = kept;
        context.current = 1;
    }

    for (uint32 index = retention.SlotCount(); index < SuperResolutionMaxSlotCount; ++index) {
        for (RenderHandle& handle : context.slots[index].textures) {
            Retire(handle);
        }

        context.slots[index] = Slot{};
    }

    context.retention = retention;
    context.sequence = SuperResolutionSequence{};
}

Result<void> SuperResolutionUpscaler::ImportSlot(
    RenderGraph& graph, const Slot& slot, const Frame& frame,
    const char* const (&names)[SuperResolutionTextureCount],
    GraphTexture (&textures)[SuperResolutionTextureCount]) const noexcept {
    for (uint32 index = 0; index < SuperResolutionTextureCount; ++index) {
        textures[index] = frame.black;
        if (frame.history.reset || !SuperResolutionNeeds(frame.request, index) ||
            slot.textures[index].IsNull()) {
            continue;
        }

        auto imported = graph.ImportTexture(slot.textures[index], names[index]);
        if (!imported) {
            return Result<void>::Failure(imported.Error());
        }

        textures[index] = imported.Value();
    }

    return Result<void>::Success();
}

Result<GraphTexture> SuperResolutionUpscaler::SlotLut(RenderGraph& graph, PipelineCache& cache,
                                                      const UpscaleInputs& inputs,
                                                      const LensDistortionPlan& plan,
                                                      const Frame& frame) const noexcept {
    if (!plan.enabled) {
        return Result<GraphTexture>::Success(frame.black);
    }

    if (SameLensDistortion(plan, inputs.lensDistortion) &&
        plan.lutSize == inputs.lensDistortion.lutSize) {
        return Result<GraphTexture>::Success(inputs.lensDistortionLut);
    }

    return AddLensDistortionLutPass(graph, cache, *frame.set, *inputs.lensDistortionShaders, plan);
}

Result<void> SuperResolutionUpscaler::CreateTextures(RenderGraph& graph, const Slot& write,
                                                     Frame& frame) const noexcept {
    for (uint32 index = 0; index < SuperResolutionTextureCount; ++index) {
        if (!SuperResolutionNeeds(frame.request, index)) {
            continue;
        }

        const char* name = SuperResolutionWrittenNames[index];
        GraphTexture& texture = frame.written[index];
        if (!SuperResolutionRecreates(frame.history, index)) {
            auto imported = graph.ImportTexture(write.textures[index], name);
            if (!imported) {
                return Result<void>::Failure(imported.Error());
            }

            texture = imported.Value();
        }

        if (texture.IsNull()) {
            const bool history = index == SuperResolutionIndex(SuperResolutionTexture::Color) ||
                                 index == SuperResolutionIndex(SuperResolutionTexture::Validity);
            const IntVec2 size = history ? frame.request.historySize : frame.history.guideExtent;
            auto created = CreateUpscalerTexture(graph, static_cast<uint32>(size.x),
                                                 static_cast<uint32>(size.y),
                                                 SuperResolutionFormat(frame.request, index), name);
            if (!created) {
                return Result<void>::Failure(created.Error());
            }

            texture = created.Value();
            frame.created[index] = true;
        }

        auto view = UpscalerWriteView(graph, texture);
        if (!view) {
            return Result<void>::Failure(view.Error());
        }

        frame.writtenViews[index] = view.Value();
    }

    return Result<void>::Success();
}

namespace {

// LUT 크기다. 왜곡하지 않은 프레임은 1×1 검정을 묶는다.
IntVec2 SuperResolutionLutSize(const LensDistortionPlan& plan) noexcept {
    return plan.enabled ? plan.lutSize : IntVec2(1, 1);
}

// 셰이더 상수다(식의 근거는 54.1절 4항과 54.2절).
SuperResolutionConstants MakeSuperResolutionConstants(
    const UpscaleInputs& inputs, const SuperResolutionPlan& plan,
    const SuperResolutionHistoryRequest& request, const SuperResolutionHistoryPlan& history,
    const SuperResolutionHistoryState& read, const SuperResolutionHistoryState* resurrected,
    const Mat4d& clipToResurrectedClip) noexcept {
    const Mat4d& projection = inputs.viewToClip;
    const IntVec2 one(1, 1);
    const IntVec2 previousGuide = history.reset ? one : read.guideSize;
    const PostSuperResolutionSettings& settings = inputs.superResolution;
    SuperResolutionConstants constants;
    constants.tsrClipToPrevClip = ToShaderMatrix(inputs.clipToPrevClip);
    constants.tsrRotationalClipToPrevClip = ToShaderMatrix(inputs.rotationalClipToPrevClip);
    constants.tsrClipToResurrectedClip = ToShaderMatrix(clipToResurrectedClip);
    constants.tsrInputRect = {inputs.colorRectMin.x, inputs.colorRectMin.y, inputs.renderSize.x,
                              inputs.renderSize.y};
    constants.tsrHistorySize = {plan.historySize.x, plan.historySize.y, inputs.outputSize.x,
                                inputs.outputSize.y};
    constants.tsrRenderSize = SuperResolutionSizeAndInverse(inputs.renderSize);
    constants.tsrPreviousGuide = {static_cast<float>(previousGuide.x),
                                  static_cast<float>(previousGuide.y), 0.0f, 0.0f};
    constants.tsrPreviousGuideExtent =
        SuperResolutionSizeAndInverse(history.reset ? one : read.guideExtent);
    constants.tsrPreviousHistory =
        SuperResolutionSizeAndInverse(history.reset ? one : read.historySize);
    const IntVec2 resurrectedGuide = resurrected != nullptr ? resurrected->guideSize : one;
    constants.tsrResurrectedGuide = {
        static_cast<float>(resurrectedGuide.x), static_cast<float>(resurrectedGuide.y),
        resurrected != nullptr ? inputs.preExposure / resurrected->preExposure : 1.0f, 0.0f};
    constants.tsrResurrectedGuideExtent =
        SuperResolutionSizeAndInverse(resurrected != nullptr ? resurrected->guideExtent : one);
    constants.tsrResurrectedHistory =
        SuperResolutionSizeAndInverse(resurrected != nullptr ? resurrected->historySize : one);
    constants.tsrDepth = {
        static_cast<float>(projection.At(2, 2)), static_cast<float>(projection.At(3, 2)),
        static_cast<float>(projection.At(2, 3)), static_cast<float>(projection.At(3, 3))};
    const float halfWidth = static_cast<float>(1.0 / projection.At(0, 0));
    constants.tsrViewPlane = {halfWidth, static_cast<float>(1.0 / projection.At(1, 1)),
                              halfWidth / static_cast<float>(inputs.renderSize.x),
                              projection.At(3, 3) != 0.0 ? 1.0f : 0.0f};
    constants.tsrJitterScale = {
        inputs.jitter.x, inputs.jitter.y, plan.inputToHistory,
        platform::PlatformMath::Pow(2.0f, settings.rejectionExposureOffset)};
    constants.tsrBlend = {plan.theoreticalBlend, plan.hysteresis, plan.historySamples,
                          history.reset ? 1.0f : plan.historyExposureScale};
    constants.tsrClamp = {plan.rejectionClamp, plan.velocityClamp, plan.inversePixelSpeed,
                          plan.fieldThreshold};
    constants.tsrFlicker = {plan.inverseMaxParallax, plan.variationThreshold.x,
                            plan.variationThreshold.y, 0.0f};
    constants.tsrThin0 = {plan.thinDepthScale, settings.thinGeometryMaxRelaxation,
                          settings.thinGeometryMinLineContrast, settings.thinGeometryLineWeight};
    constants.tsrThin1 = {settings.thinGeometryLineFadeRate,
                          settings.thinGeometryLineFadeRateInside,
                          settings.thinGeometryTranslucencyThreshold, 0.0f};
    uint32 flags = history.reset ? uint32{SUPER_RESOLUTION_FLAG_CAMERA_CUT} : 0u;
    flags |= inputs.motion.IsNull() ? 0u : uint32{SUPER_RESOLUTION_FLAG_VELOCITY};
    flags |= settings.rejectionMode == SuperResolutionRejectionMode::Responsive
                 ? uint32{SUPER_RESOLUTION_FLAG_RESPONSIVE}
                 : 0u;
    flags |= settings.historyUpdateQuality >= 2 ? uint32{SUPER_RESOLUTION_FLAG_MOVED_SAMPLES} : 0u;
    flags |= request.alpha ? 0u : uint32{SUPER_RESOLUTION_FLAG_OPAQUE_ALPHA};
    flags |= plan.antiAliasingQuality != 0 ? uint32{SUPER_RESOLUTION_FLAG_ANTI_ALIASING} : 0u;
    flags |= settings.reprojectionField ? uint32{SUPER_RESOLUTION_FLAG_FIELD} : 0u;
    flags |= resurrected != nullptr ? uint32{SUPER_RESOLUTION_FLAG_RESURRECTION} : 0u;
    flags |= inputs.separateTranslucency.IsNull() ? 0u : uint32{SUPER_RESOLUTION_FLAG_TRANSLUCENCY};
    flags |=
        inputs.passthroughTranslucencyAlpha ? uint32{SUPER_RESOLUTION_FLAG_PASSTHROUGH_ALPHA} : 0u;
    // 이력이 없으면 깜박임 이력도 없다.
    flags |=
        history.reset || history.flickerReset ? uint32{SUPER_RESOLUTION_FLAG_FLICKER_RESET} : 0u;
    if (request.thinGeometry) {
        const SuperResolutionThinRange range = settings.thinGeometryRange;
        flags |= inputs.gbufferB.IsNull() ? 0u : uint32{SUPER_RESOLUTION_FLAG_GBUFFER};
        flags |= range == SuperResolutionThinRange::FoliageAndHair
                     ? uint32{SUPER_RESOLUTION_FLAG_THIN_HAIR}
                     : 0u;
        flags |=
            range == SuperResolutionThinRange::All ? uint32{SUPER_RESOLUTION_FLAG_THIN_ALL} : 0u;
        flags |= plan.thinVarying ? uint32{SUPER_RESOLUTION_FLAG_THIN_VARYING} : 0u;
        flags |= settings.thinGeometryTrimRelaxation ? uint32{SUPER_RESOLUTION_FLAG_THIN_TRIM} : 0u;
    }

    constants.tsrFlags = {flags, inputs.frameIndex % SuperResolutionFrameCount,
                          SuperResolutionEdgeSteps[plan.antiAliasingQuality], inputs.frameIndex};
    return constants;
}

} // namespace

Result<GraphTexture> SuperResolutionUpscaler::AddPasses(RenderGraph& graph, PipelineCache& cache,
                                                        const UpscaleInputs& inputs) noexcept {
    using ResultType = Result<GraphTexture>;
    const IntVec2 rectEnd = inputs.colorRectMin + inputs.renderSize;
    if (inputs.color.IsNull() || inputs.depth.IsNull() || inputs.engineShaders == nullptr ||
        inputs.renderSize.x <= 0 || inputs.renderSize.y <= 0 || inputs.outputSize.x <= 0 ||
        inputs.outputSize.y <= 0 || inputs.colorRectMin.x < 0 || inputs.colorRectMin.y < 0 ||
        inputs.colorExtent.x < rectEnd.x || inputs.colorExtent.y < rectEnd.y ||
        !SuperResolutionFits(inputs.renderSize.x, inputs.outputSize.x) ||
        !SuperResolutionFits(inputs.renderSize.y, inputs.outputSize.y) ||
        !(inputs.viewToClip.At(0, 0) > 0.0) || !(inputs.viewToClip.At(1, 1) > 0.0)) {
        Log::Error(LogRenderer,
                   "Renderer super resolution needs scene color, depth, the engine shaders, a "
                   "projection and a view rectangle inside the scene texture whose size is "
                   "[0.25, 2] of the output (render {RenderX}x{RenderY}, output "
                   "{OutputX}x{OutputY})",
                   inputs.renderSize.x, inputs.renderSize.y, inputs.outputSize.x,
                   inputs.outputSize.y);
        return ResultType::Failure(ErrorCode::InvalidArgument);
    }

    ShaderSet& set = *inputs.engineShaders;
    if (shaders_.set != &set || shaders_.epoch != set.Epoch()) {
        if (auto opened = OpenShaders(set); !opened) {
            shaders_ = Shaders{};
            return ResultType::Failure(opened.Error());
        }
    }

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

    const PostSuperResolutionSettings& settings = inputs.superResolution;
    const SuperResolutionRetention retention = MakeSuperResolutionRetention(
        settings.resurrection, settings.resurrectionPersistentFrameCount,
        settings.resurrectionPersistentFrameInterval);
    if (!IsValidSuperResolutionSettings(settings)) {
        Log::Error(LogRenderer, "Renderer super resolution settings are out of range");
        return ResultType::Failure(ErrorCode::InvalidArgument);
    }

    if (inputs.lensDistortion.enabled &&
        (inputs.lensDistortionLut.IsNull() || inputs.lensDistortionShaders == nullptr)) {
        Log::Error(LogRenderer,
                   "Renderer super resolution got a lens distortion without its lookup "
                   "texture or shaders");
        return ResultType::Failure(ErrorCode::InvalidArgument);
    }

    if (inputs.resetHistory || context->retention != retention) {
        RestartSequence(*context, retention);
    }

    DropLostSlots(graph, *context);
    const Slot& read = context->slots[context->current];
    SuperResolutionFrame planInputs;
    planInputs.renderSize = inputs.renderSize;
    planInputs.outputSize = inputs.outputSize;
    planInputs.deltaTime = inputs.deltaTime;
    planInputs.preExposure = inputs.preExposure;
    planInputs.historyPreExposure = read.state.valid ? read.state.preExposure : 0.0f;
    planInputs.maxTextureSize = maxTextureSize_;
    auto plan = MakeSuperResolutionPlan(inputs.superResolution, planInputs);
    if (!plan) {
        Log::Error(LogRenderer,
                   "Renderer super resolution output size or pre-exposure is out of range "
                   "({Error})",
                   ErrorCodeName(plan.Error()));
        return ResultType::Failure(plan.Error());
    }

    Frame frame;
    frame.set = &set;
    frame.renderSize = inputs.renderSize;
    frame.outputSize = inputs.outputSize;
    frame.plan = plan.Value();
    frame.preExposure = inputs.preExposure;
    frame.slots = PlanSuperResolutionSlots(retention, context->sequence);
    frame.cameraLocation = inputs.cameraLocation;
    frame.translatedWorldToClip = inputs.translatedWorldToClip;
    frame.request.historySize = frame.plan.historySize;
    frame.request.renderSize = inputs.renderSize;
    frame.request.alpha = inputs.propagateAlpha;
    frame.request.fullPrecision = inputs.propagateAlpha || !inputs.superResolution.historyR11G11B10;
    frame.request.flicker = frame.plan.flickeringPeriod > 0.0f;
    frame.request.thinGeometry = settings.thinGeometry;
    // 왜곡한 이력은 왜곡 셰이더 없이 읽을 수 없다.
    frame.request.reset = inputs.resetHistory ||
                          (read.lensDistortion.enabled && inputs.lensDistortionShaders == nullptr);
    const Slot& write = context->slots[frame.slots.write];
    frame.history = PlanSuperResolutionHistory(read.state, write.state, frame.request);

    const uint8 blackPixel[4] = {};
    auto black = CreateUpscalerConstantTexture(graph, 1, SuperResolutionMaskFormat,
                                               Span<const uint8>(blackPixel, sizeof(blackPixel)),
                                               "SuperResolutionBlack");
    if (!black) {
        return ResultType::Failure(black.Error());
    }

    frame.black = black.Value();
    if (auto imported =
            ImportSlot(graph, read, frame, SuperResolutionPreviousNames, frame.previous);
        !imported) {
        return ResultType::Failure(imported.Error());
    }

    const Slot& older = context->slots[frame.slots.resurrected];
    frame.resurrects = frame.slots.resurrects && !frame.history.reset &&
                       (!older.lensDistortion.enabled || inputs.lensDistortionShaders != nullptr) &&
                       CanReadSuperResolutionHistory(older.state, frame.request);
    if (frame.resurrects) {
        if (auto imported =
                ImportSlot(graph, older, frame, SuperResolutionResurrectedNames, frame.resurrected);
            !imported) {
            return ResultType::Failure(imported.Error());
        }
    }

    if (!frame.resurrects) {
        for (GraphTexture& texture : frame.resurrected) {
            texture = frame.black;
        }
    }

    if (auto created = CreateTextures(graph, write, frame); !created) {
        return ResultType::Failure(created.Error());
    }

    // 읽지 않는 이력의 왜곡은 보지 않는다.
    const LensDistortionPlan straight;
    const LensDistortionPlan& previousLens = frame.history.reset ? straight : read.lensDistortion;
    const LensDistortionPlan& resurrectedLens = frame.resurrects ? older.lensDistortion : straight;
    frame.lensDistortion = inputs.lensDistortion;
    frame.lens = inputs.lensDistortion.enabled || previousLens.enabled || resurrectedLens.enabled;
    auto lensLut = SlotLut(graph, cache, inputs, inputs.lensDistortion, frame);
    auto previousLut = SlotLut(graph, cache, inputs, previousLens, frame);
    auto resurrectedLut = SlotLut(graph, cache, inputs, resurrectedLens, frame);
    if (!lensLut || !previousLut || !resurrectedLut) {
        return ResultType::Failure(!lensLut       ? lensLut.Error()
                                   : !previousLut ? previousLut.Error()
                                                  : resurrectedLut.Error());
    }

    frame.lensLut = lensLut.Value();
    frame.previousLensLut = previousLut.Value();
    frame.resurrectedLensLut = resurrectedLut.Value();
    // 두 프레임의 카메라에서 바로 구한다. 프레임마다 곱해 가면 오차가 쌓인다.
    const Mat4d clipToResurrectedClip =
        frame.resurrects ? inputs.clipToTranslatedWorld *
                               Mat4d::Translation(inputs.cameraLocation - older.cameraLocation) *
                               older.translatedWorldToClip
                         : Mat4d::Identity();
    SuperResolutionConstants values = MakeSuperResolutionConstants(
        inputs, frame.plan, frame.request, frame.history, read.state,
        frame.resurrects ? &older.state : nullptr, clipToResurrectedClip);
    const IntVec2 lutSize = SuperResolutionLutSize(inputs.lensDistortion);
    const IntVec2 previousLutSize = SuperResolutionLutSize(previousLens);
    const IntVec2 resurrectedLutSize = SuperResolutionLutSize(resurrectedLens);
    values.tsrLensSizes = {static_cast<float>(lutSize.x), static_cast<float>(lutSize.y),
                           static_cast<float>(previousLutSize.x),
                           static_cast<float>(previousLutSize.y)};
    values.tsrLensResurrected = {static_cast<float>(resurrectedLutSize.x),
                                 static_cast<float>(resurrectedLutSize.y), 0.0f, 0.0f};
    values.tsrFlags.x |= frame.lens ? uint32{SUPER_RESOLUTION_FLAG_LENS} : 0u;
    auto constants = graph.CreateConstants(
        Span<const uint8>(reinterpret_cast<const uint8*>(&values), sizeof(values)),
        "SuperResolution");
    if (!constants) {
        return ResultType::Failure(constants.Error());
    }

    frame.constants = constants.Value();
    if (auto added = AddShadingPasses(graph, cache, inputs, frame); !added) {
        return ResultType::Failure(added.Error());
    }

    auto output = AddHistoryPasses(graph, cache, inputs, frame);
    if (!output) {
        return output;
    }

    if (inputs.visualization != nullptr) {
        auto shown = AddVisualizationPasses(graph, cache, inputs, frame, output.Value());
        if (!shown) {
            return shown;
        }

        *inputs.visualization = shown.Value();
    }

    if (auto stored = StoreHistory(graph, *context, frame); !stored) {
        return ResultType::Failure(stored.Error());
    }

    return output;
}

Result<void> SuperResolutionUpscaler::AddShadingPasses(RenderGraph& graph, PipelineCache& cache,
                                                       const UpscaleInputs& inputs,
                                                       Frame& frame) const noexcept {
    const uint32 width = static_cast<uint32>(frame.renderSize.x);
    const uint32 height = static_cast<uint32>(frame.renderSize.y);
    const bool orthographic = inputs.viewToClip.At(3, 3) != 0.0;
    // 직교 투영의 가림 표면은 두 낱말을 나란히 둔다(54.2절 2항).
    const uint32 occluderWidth = orthographic ? width * 2 : width;
    const bool alpha = frame.request.alpha;
    const bool flicker = frame.request.flicker;
    const bool thin = frame.request.thinGeometry;
    const bool field = inputs.superResolution.reprojectionField;
    // 가는 물체 판정은 가까운 표면이 있는 이웃을 경계 텍스처에서 읽는다.
    const bool writesField = field || thin;

    struct Work {
        GraphTexture texture;
        GraphTextureView view;
    };
    Result<void> made = Result<void>::Success();
    const auto create = [&graph, &made, height](uint32 textureWidth, graphics::PixelFormat format,
                                                const char* name) noexcept {
        Work work;
        if (!made) {
            return work;
        }

        auto texture = CreateUpscalerTexture(graph, textureWidth, height, format, name);
        if (!texture) {
            made = Result<void>::Failure(texture.Error());
            return work;
        }

        auto view = UpscalerWriteView(graph, texture.Value());
        if (!view) {
            made = Result<void>::Failure(view.Error());
            return work;
        }

        work.texture = texture.Value();
        work.view = view.Value();
        return work;
    };
    const Work closestDepth =
        create(width, SuperResolutionDepthFormat, "SuperResolutionClosestDepth");
    const Work motion = create(width, SuperResolutionPackedFormat, "SuperResolutionReprojection");
    const Work dilateMask = create(width, SuperResolutionMaskFormat, "SuperResolutionDilateMask");
    const Work occluder =
        create(occluderWidth, SuperResolutionPackedFormat, "SuperResolutionOccluder");
    const Work guide = create(width, SuperResolutionFullColorFormat, "SuperResolutionMovedGuide");
    const Work decimateMask =
        create(width, SuperResolutionMaskFormat, "SuperResolutionDecimateMask");
    const Work filledMotion =
        create(width, SuperResolutionPackedFormat, "SuperResolutionFilledReprojection");
    const Work rejection = create(width, SuperResolutionMaskFormat, "SuperResolutionRejection");
    const Work edgeLuma = create(width, SuperResolutionScalarFormat, "SuperResolutionEdgeLuma");
    const Work edgeMask = create(width, SuperResolutionScalarFormat, "SuperResolutionEdgeMask");
    Work uncertainty;
    if (alpha) {
        uncertainty = create(width, SuperResolutionScalarFormat, "SuperResolutionMovedUncertainty");
    }

    Work movedFlicker;
    Work flickerError;
    if (flicker) {
        movedFlicker = create(width, SuperResolutionMaskFormat, "SuperResolutionMovedFlicker");
        flickerError = create(width, SuperResolutionErrorFormat, "SuperResolutionFlickerError");
    }

    Work jacobian;
    Work boundary;
    if (writesField) {
        jacobian = create(width, SuperResolutionPackedFormat, "SuperResolutionJacobian");
        boundary = create(width, SuperResolutionPackedFormat, "SuperResolutionBoundary");
    }

    Work thinGeometry;
    if (thin) {
        thinGeometry = create(width, SuperResolutionScalarFormat, "SuperResolutionThinGeometry");
    }

    Work resurrectedGuide;
    Work resurrectedUncertainty;
    if (frame.resurrects) {
        resurrectedGuide =
            create(width, SuperResolutionFullColorFormat, "SuperResolutionMovedResurrectedGuide");
        if (alpha) {
            resurrectedUncertainty = create(width, SuperResolutionScalarFormat,
                                            "SuperResolutionMovedResurrectedUncertainty");
        }
    }

    if (!made) {
        return made;
    }

    auto* dilate = graph.AllocateParameters<SuperResolutionDilateVelocityParameters>();
    auto* decimate = graph.AllocateParameters<SuperResolutionDecimateHistoryParameters>();
    auto* detect = graph.AllocateParameters<SuperResolutionDetectThinGeometryParameters>();
    auto* measure = graph.AllocateParameters<SuperResolutionMeasureFlickerParameters>();
    auto* reject = graph.AllocateParameters<SuperResolutionRejectShadingParameters>();
    if (dilate == nullptr || decimate == nullptr || detect == nullptr || measure == nullptr ||
        reject == nullptr) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    if (auto cleared =
            AddSuperResolutionClear(graph, cache, *frame.set, occluder.view, occluderWidth, height);
        !cleared) {
        return cleared;
    }

    const auto add = [&](uint32 pass, const void* parameters, ComputeGroupCount groups) noexcept {
        return shaders_.passes[pass].Add(graph, cache, frame.constants, Span<const uint8>(),
                                         parameters, groups);
    };
    const ComputeGroupCount groups =
        SuperResolutionGroups(frame.renderSize, SUPER_RESOLUTION_GROUP_SIZE);
    const ComputeGroupCount tiles =
        SuperResolutionGroups(frame.renderSize, SUPER_RESOLUTION_TILE_OUTPUT);
    const uint32 guidePermutation =
        (alpha ? SuperResolutionAlphaPermutation : 0u) |
        (flicker ? SuperResolutionFlickerPermutation : 0u) |
        (frame.resurrects ? SuperResolutionResurrectionPermutation : 0u);

    const GraphTexture translucency =
        inputs.separateTranslucency.IsNull() ? frame.black : inputs.separateTranslucency;
    const GraphTexture opaqueColor =
        inputs.preTranslucencyColor.IsNull() ? inputs.color : inputs.preTranslucencyColor;
    UpscalerRead(dilate->sceneDepth, inputs.depth);
    UpscalerRead(dilate->sceneVelocity, inputs.motion.IsNull() ? frame.black : inputs.motion);
    dilate->tsrClosestDepthTarget.view = closestDepth.view;
    dilate->tsrReprojectionTarget.view = motion.view;
    dilate->tsrDilateMaskTarget.view = dilateMask.view;
    dilate->tsrOccluderTarget.view = occluder.view;
    dilate->tsrJacobianTarget.view = jacobian.view;
    dilate->tsrBoundaryTarget.view = boundary.view;
    if (auto added = add(static_cast<uint32>(SuperResolutionPass::DilateVelocityFirst) +
                             (writesField ? SuperResolutionFieldPermutation : 0u),
                         dilate, groups);
        !added) {
        return added;
    }

    UpscalerRead(decimate->tsrReprojection, motion.texture);
    UpscalerRead(decimate->tsrClosestDepth, closestDepth.texture);
    UpscalerRead(decimate->tsrDilateMask, dilateMask.texture);
    UpscalerRead(decimate->tsrOccluder, occluder.texture);
    UpscalerRead(decimate->tsrPreviousGuideColor,
                 frame.previous[SuperResolutionIndex(SuperResolutionTexture::Guide)]);
    UpscalerRead(decimate->tsrPreviousGuideUncertainty,
                 frame.previous[SuperResolutionIndex(SuperResolutionTexture::Uncertainty)]);
    UpscalerRead(decimate->tsrPreviousFlicker,
                 frame.previous[SuperResolutionIndex(SuperResolutionTexture::Flicker)]);
    UpscalerRead(decimate->tsrResurrectedGuideColor,
                 frame.resurrected[SuperResolutionIndex(SuperResolutionTexture::Guide)]);
    UpscalerRead(decimate->tsrResurrectedGuideUncertainty,
                 frame.resurrected[SuperResolutionIndex(SuperResolutionTexture::Uncertainty)]);
    decimate->tsrMovedResurrectedGuideTarget.view = resurrectedGuide.view;
    decimate->tsrMovedResurrectedUncertaintyTarget.view = resurrectedUncertainty.view;
    decimate->tsrGuideTarget.view = guide.view;
    decimate->tsrDecimateMaskTarget.view = decimateMask.view;
    decimate->tsrFilledReprojectionTarget.view = filledMotion.view;
    decimate->tsrGuideUncertaintyTarget.view = uncertainty.view;
    decimate->tsrFlickerTarget.view = movedFlicker.view;
    if (auto added =
            add(static_cast<uint32>(SuperResolutionPass::DecimateHistoryFirst) + guidePermutation,
                decimate, groups);
        !added) {
        return added;
    }

    if (thin) {
        UpscalerRead(detect->sceneDepth, inputs.depth);
        UpscalerRead(detect->gbufferB, inputs.gbufferB.IsNull() ? frame.black : inputs.gbufferB);
        UpscalerRead(detect->sceneColor, inputs.color);
        UpscalerRead(detect->tsrTranslucency, translucency);
        UpscalerRead(detect->tsrOpaqueColor, opaqueColor);
        UpscalerRead(detect->tsrReprojection, motion.texture);
        UpscalerRead(detect->tsrBoundary, boundary.texture);
        UpscalerRead(detect->tsrDilateMask, dilateMask.texture);
        UpscalerRead(detect->tsrDecimateMask, decimateMask.texture);
        UpscalerRead(detect->tsrPreviousCoverage,
                     frame.previous[SuperResolutionIndex(SuperResolutionTexture::Coverage)]);
        detect->tsrThinGeometryTarget.view = thinGeometry.view;
        detect->tsrCoverageHistoryTarget.view =
            frame.writtenViews[SuperResolutionIndex(SuperResolutionTexture::Coverage)];
        if (auto added =
                add(static_cast<uint32>(SuperResolutionPass::DetectThinGeometry), detect, tiles);
            !added) {
            return added;
        }
    }

    const bool thinFlicker = thin && inputs.superResolution.thinGeometryAffectFlickering;
    if (flicker) {
        UpscalerRead(measure->sceneColor, inputs.color);
        UpscalerRead(measure->tsrTranslucency, translucency);
        UpscalerRead(measure->tsrOpaqueColor, opaqueColor);
        UpscalerRead(measure->tsrDilateMask, dilateMask.texture);
        UpscalerRead(measure->tsrDecimateMask, decimateMask.texture);
        UpscalerRead(measure->tsrReprojectedFlicker, movedFlicker.texture);
        UpscalerRead(measure->tsrThinGeometry, thinFlicker ? thinGeometry.texture : GraphTexture{});
        measure->tsrFlickerErrorTarget.view = flickerError.view;
        measure->tsrFlickerHistoryTarget.view =
            frame.writtenViews[SuperResolutionIndex(SuperResolutionTexture::Flicker)];
        if (auto added = add(static_cast<uint32>(SuperResolutionPass::MeasureFlickerFirst) +
                                 (thinFlicker ? SuperResolutionThinFlickerPermutation : 0u),
                             measure, tiles);
            !added) {
            return added;
        }
    }

    UpscalerRead(reject->sceneColor, inputs.color);
    UpscalerRead(reject->tsrTranslucency, translucency);
    UpscalerRead(reject->tsrDecimateMask, decimateMask.texture);
    UpscalerRead(reject->tsrReprojectedGuide, guide.texture);
    UpscalerRead(reject->tsrReprojectedGuideUncertainty, uncertainty.texture);
    UpscalerRead(reject->tsrFlickerError, flickerError.texture);
    UpscalerRead(reject->tsrMovedResurrectedGuide, resurrectedGuide.texture);
    UpscalerRead(reject->tsrMovedResurrectedUncertainty, resurrectedUncertainty.texture);
    UpscalerRead(reject->tsrThinGeometry, thinGeometry.texture);
    reject->tsrRejectionTarget.view = rejection.view;
    reject->tsrGuideHistoryTarget.view =
        frame.writtenViews[SuperResolutionIndex(SuperResolutionTexture::Guide)];
    reject->tsrGuideHistoryUncertaintyTarget.view =
        frame.writtenViews[SuperResolutionIndex(SuperResolutionTexture::Uncertainty)];
    reject->tsrEdgeLumaTarget.view = edgeLuma.view;
    reject->tsrEdgeMaskTarget.view = edgeMask.view;
    if (auto added = add(static_cast<uint32>(SuperResolutionPass::RejectShadingFirst) +
                             guidePermutation + (thin ? SuperResolutionThinRejectPermutation : 0u),
                         reject, tiles);
        !added) {
        return added;
    }

    frame.closestDepth = closestDepth.texture;
    frame.reprojection = filledMotion.texture;
    // field를 끄면 셰이더가 읽지 않는다. 같은 형식의 텍스처를 묶어 둔다.
    frame.jacobian = field ? jacobian.texture : filledMotion.texture;
    frame.boundary = field ? boundary.texture : filledMotion.texture;
    frame.rejection = rejection.texture;
    frame.edgeOffset = frame.black;
    frame.dilateMask = dilateMask.texture;
    frame.decimateMask = decimateMask.texture;
    frame.thinGeometry = thinGeometry.texture;
    if (frame.plan.antiAliasingQuality == 0) {
        return Result<void>::Success();
    }

    const Work edgeOffset = create(width, SuperResolutionMaskFormat, "SuperResolutionEdgeOffset");
    auto* spatial = graph.AllocateParameters<SuperResolutionSpatialAntiAliasingParameters>();
    if (!made || spatial == nullptr) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    UpscalerRead(spatial->tsrEdgeLuma, edgeLuma.texture);
    UpscalerRead(spatial->tsrEdgeMask, edgeMask.texture);
    spatial->tsrEdgeOffsetTarget.view = edgeOffset.view;
    frame.edgeOffset = edgeOffset.texture;
    return add(static_cast<uint32>(SuperResolutionPass::SpatialAntiAliasing), spatial, groups);
}

Result<GraphTexture> SuperResolutionUpscaler::AddHistoryPasses(RenderGraph& graph,
                                                               PipelineCache& cache,
                                                               const UpscaleInputs& inputs,
                                                               Frame& frame) const noexcept {
    using ResultType = Result<GraphTexture>;
    auto output = CreateUpscalerTexture(graph, static_cast<uint32>(frame.outputSize.x),
                                        static_cast<uint32>(frame.outputSize.y),
                                        SuperResolutionFullColorFormat, "SuperResolutionOutput");
    if (!output) {
        return output;
    }

    auto outputView = UpscalerWriteView(graph, output.Value());
    if (!outputView) {
        return ResultType::Failure(outputView.Error());
    }

    auto* update = graph.AllocateParameters<SuperResolutionUpdateHistoryParameters>();
    auto* resolve = graph.AllocateParameters<SuperResolutionResolveHistoryParameters>();
    if (update == nullptr || resolve == nullptr) {
        return ResultType::Failure(ErrorCode::OutOfMemory);
    }

    const uint32 color = SuperResolutionIndex(SuperResolutionTexture::Color);
    const uint32 validity = SuperResolutionIndex(SuperResolutionTexture::Validity);
    const bool writesOutput = frame.plan.historySize == frame.outputSize;
    UpscalerRead(update->sceneColor, inputs.color);
    UpscalerRead(update->tsrTranslucency,
                 inputs.separateTranslucency.IsNull() ? frame.black : inputs.separateTranslucency);
    UpscalerRead(update->tsrFilledReprojection, frame.reprojection);
    UpscalerRead(update->tsrRejection, frame.rejection);
    UpscalerRead(update->tsrEdgeOffset, frame.edgeOffset);
    UpscalerRead(update->tsrPreviousHistoryColor, frame.previous[color]);
    UpscalerRead(update->tsrPreviousHistoryValidity, frame.previous[validity]);
    UpscalerRead(update->tsrJacobian, frame.jacobian);
    UpscalerRead(update->tsrBoundary, frame.boundary);
    UpscalerRead(update->tsrClosestDepth, frame.closestDepth);
    UpscalerRead(update->tsrResurrectedHistoryColor, frame.resurrected[color]);
    UpscalerRead(update->tsrResurrectedHistoryValidity, frame.resurrected[validity]);
    UpscalerRead(update->tsrLensLut, frame.lensLut);
    UpscalerRead(update->tsrPreviousLensLut, frame.previousLensLut);
    UpscalerRead(update->tsrResurrectedLensLut, frame.resurrectedLensLut);
    (frame.request.fullPrecision ? update->tsrHistoryColorAlphaTarget.view
                                 : update->tsrHistoryColorTarget.view) = frame.writtenViews[color];
    update->tsrHistoryValidityTarget.view = frame.writtenViews[validity];
    if (writesOutput) {
        update->tsrOutputTarget.view = outputView.Value();
    }

    const uint32 permutation =
        (frame.request.fullPrecision ? SuperResolutionAlphaPermutation : 0u) |
        (writesOutput ? SuperResolutionWriteOutputPermutation : 0u);
    const uint32 pass = static_cast<uint32>(SuperResolutionPass::UpdateHistoryFirst) + permutation;
    if (auto added = shaders_.passes[pass].Add(
            graph, cache, frame.constants, Span<const uint8>(), update,
            SuperResolutionGroups(frame.plan.historySize, SUPER_RESOLUTION_GROUP_SIZE));
        !added) {
        return ResultType::Failure(added.Error());
    }

    if (!writesOutput) {
        UpscalerRead(resolve->tsrHistoryColor, frame.written[color]);
        resolve->tsrOutputTarget.view = outputView.Value();
        if (auto added =
                shaders_.passes[static_cast<uint32>(SuperResolutionPass::ResolveHistory)].Add(
                    graph, cache, frame.constants, Span<const uint8>(), resolve,
                    SuperResolutionGroups(frame.outputSize, SUPER_RESOLUTION_GROUP_SIZE));
            !added) {
            return ResultType::Failure(added.Error());
        }
    }

    return output;
}

Result<GraphTexture>
SuperResolutionUpscaler::AddVisualizationPasses(RenderGraph& graph, PipelineCache& cache,
                                                const UpscaleInputs& inputs, const Frame& frame,
                                                GraphTexture output) const noexcept {
    using ResultType = Result<GraphTexture>;
    auto shown = CreateUpscalerTexture(
        graph, static_cast<uint32>(frame.outputSize.x), static_cast<uint32>(frame.outputSize.y),
        SuperResolutionFullColorFormat, "SuperResolutionVisualization");
    if (!shown) {
        return shown;
    }

    auto view = UpscalerWriteView(graph, shown.Value());
    auto* parameters = graph.AllocateParameters<SuperResolutionVisualizeParameters>();
    if (!view || parameters == nullptr) {
        return ResultType::Failure(!view ? view.Error() : ErrorCode::OutOfMemory);
    }

    const PostSuperResolutionSettings& settings = inputs.superResolution;
    const SuperResolutionVisualization visualization =
        ResolveSuperResolutionVisualization(settings);
    const bool overview = IsSuperResolutionOverview(visualization);
    int32 tiles[SuperResolutionOverviewTileCount];
    SuperResolutionOverviewTiles(visualization, settings, tiles);
    const IntVec2 tileSize = VisualizeBufferTileSize(frame.outputSize);
    const bool thin = !frame.thinGeometry.IsNull();
    SuperResolutionVisualizeConstants constants;
    constants.row0 = {tiles[0], tiles[1], tiles[2], tiles[3]};
    constants.row1 = {tiles[4], tiles[5], tiles[6], tiles[7]};
    constants.row2 = {tiles[8], tiles[9], tiles[10], tiles[11]};
    constants.row3 = {tiles[12], tiles[13], tiles[14], tiles[15]};
    constants.frame = {overview ? -1 : static_cast<int32>(visualization),
                       (frame.request.flicker ? SUPER_RESOLUTION_VIEW_HAS_FLICKER : 0) |
                           (thin ? SUPER_RESOLUTION_VIEW_HAS_THIN : 0),
                       tileSize.x, tileSize.y};

    const uint32 color = SuperResolutionIndex(SuperResolutionTexture::Color);
    const uint32 validity = SuperResolutionIndex(SuperResolutionTexture::Validity);
    const uint32 flickerHistory = SuperResolutionIndex(SuperResolutionTexture::Flicker);
    UpscalerRead(parameters->sceneColor, inputs.color);
    UpscalerRead(parameters->tsrTranslucency,
                 inputs.separateTranslucency.IsNull() ? frame.black : inputs.separateTranslucency);
    UpscalerRead(parameters->tsrOpaqueColor,
                 inputs.preTranslucencyColor.IsNull() ? inputs.color : inputs.preTranslucencyColor);
    UpscalerRead(parameters->tsrDilateMask, frame.dilateMask);
    UpscalerRead(parameters->tsrFlickerHistory,
                 frame.request.flicker ? frame.written[flickerHistory] : frame.black);
    UpscalerRead(parameters->tsrOutput, output);
    UpscalerRead(parameters->tsrLensLut, frame.lensLut);
    UpscalerRead(parameters->tsrClosestDepth, frame.closestDepth);
    UpscalerRead(parameters->tsrFilledReprojection, frame.reprojection);
    UpscalerRead(parameters->tsrJacobian, frame.jacobian);
    UpscalerRead(parameters->tsrBoundary, frame.boundary);
    UpscalerRead(parameters->tsrThinGeometry, thin ? frame.thinGeometry : frame.black);
    UpscalerRead(parameters->tsrDecimateMask, frame.decimateMask);
    UpscalerRead(parameters->tsrRejection, frame.rejection);
    UpscalerRead(parameters->tsrEdgeOffset, frame.edgeOffset);
    UpscalerRead(parameters->tsrHistoryValidity, frame.written[validity]);
    UpscalerRead(parameters->tsrResurrectedHistoryColor, frame.resurrected[color]);
    UpscalerRead(parameters->tsrResurrectedLensLut, frame.resurrectedLensLut);
    parameters->tsrOutputTarget.view = view.Value();

    // 깜박임만 그리면 앞 pass가 쓸 것이 없고, 깜박임이 없으면 뒤 pass가 그렇다.
    const bool onlyFlickering = visualization == SuperResolutionVisualization::Flickering;
    const bool drawsFlickering =
        onlyFlickering ||
        (overview && visualization != SuperResolutionVisualization::FieldOverview);
    const Span<const uint8> root(reinterpret_cast<const uint8*>(&constants), sizeof(constants));
    const ComputeGroupCount groups =
        SuperResolutionGroups(frame.outputSize, SUPER_RESOLUTION_GROUP_SIZE);
    const uint32 first = static_cast<uint32>(SuperResolutionPass::VisualizeFirst);
    if (!onlyFlickering) {
        if (auto added =
                shaders_.passes[first].Add(graph, cache, frame.constants, root, parameters, groups);
            !added) {
            return ResultType::Failure(added.Error());
        }
    }

    if (drawsFlickering) {
        if (auto added = shaders_.passes[first + SuperResolutionVisualizeFlickerPermutation].Add(
                graph, cache, frame.constants, root, parameters, groups);
            !added) {
            return ResultType::Failure(added.Error());
        }
    }

    return shown;
}

Result<void> SuperResolutionUpscaler::StoreHistory(RenderGraph& graph, Context& context,
                                                   const Frame& frame) noexcept {
    // 읽은 벌은 뒤 프레임이 다시 읽거나 쓴다. 같은 handle로 읽기 상태를 남긴다.
    const auto keep = [&graph, &frame](Span<const GraphTexture> textures) noexcept {
        for (const GraphTexture texture : textures) {
            if (texture.IsNull() || texture == frame.black) {
                continue;
            }

            if (auto kept = graph.ExportTexture(texture, graphics::ResourceAccess::SrvCompute);
                !kept) {
                return Result<void>::Failure(kept.Error());
            }
        }

        return Result<void>::Success();
    };
    if (auto kept = keep(Span<const GraphTexture>(frame.previous, SuperResolutionTextureCount));
        !kept) {
        return kept;
    }

    if (auto kept = keep(Span<const GraphTexture>(frame.resurrected, SuperResolutionTextureCount));
        !kept) {
        return kept;
    }

    RenderHandle exported[SuperResolutionTextureCount];
    for (uint32 index = 0; index < SuperResolutionTextureCount; ++index) {
        if (frame.written[index].IsNull()) {
            continue;
        }

        auto handle =
            graph.ExportTexture(frame.written[index], graphics::ResourceAccess::SrvCompute);
        if (!handle) {
            for (uint32 done = 0; done < index; ++done) {
                if (frame.created[done]) {
                    Retire(exported[done]);
                }
            }

            return Result<void>::Failure(handle.Error());
        }

        exported[index] = handle.Value();
    }

    Slot& slot = context.slots[frame.slots.write];
    for (uint32 index = 0; index < SuperResolutionTextureCount; ++index) {
        // 다시 만들었거나 이번에 쓰지 않은 텍스처의 옛 handle을 놓는다.
        if (frame.created[index] || frame.written[index].IsNull()) {
            Retire(slot.textures[index]);
        }

        slot.textures[index] = exported[index];
    }

    slot.state.valid = true;
    slot.state.fullPrecision = frame.request.fullPrecision;
    slot.state.alpha = frame.request.alpha;
    slot.state.flicker = frame.request.flicker;
    slot.state.thinGeometry = frame.request.thinGeometry;
    slot.state.historySize = frame.request.historySize;
    slot.state.guideExtent = frame.history.guideExtent;
    slot.state.guideSize = frame.request.renderSize;
    slot.state.preExposure = frame.preExposure;
    slot.cameraLocation = frame.cameraLocation;
    slot.translatedWorldToClip = frame.translatedWorldToClip;
    slot.lensDistortion = frame.lensDistortion;
    context.current = frame.slots.write;
    context.sequence = frame.slots.next;
    return Result<void>::Success();
}

void SuperResolutionUpscaler::RetireView(ViewId view) noexcept {
    for (usize index = contexts_.Size(); index > 0; --index) {
        if (contexts_[index - 1].view == view) {
            RemoveContextAt(index - 1);
        }
    }
}

void SuperResolutionUpscaler::RetireSceneView(RenderSceneId scene, ViewId view) noexcept {
    for (usize index = 0; index < contexts_.Size(); ++index) {
        if (contexts_[index].scene == scene && contexts_[index].view == view) {
            RemoveContextAt(index);
            return;
        }
    }
}

void SuperResolutionUpscaler::ReleaseAll() noexcept {
    for (usize index = contexts_.Size(); index > 0; --index) {
        RemoveContextAt(index - 1);
    }

    shaders_ = Shaders{};
}

void SuperResolutionUpscaler::TakeRetiredHandles(Array<RenderHandle>& retired) noexcept {
    usize taken = 0;
    while (taken < pendingRetire_.Size() && retired.TryPushBack(pendingRetire_[taken])) {
        ++taken;
    }

    if (taken < pendingRetire_.Size() && !retireFailureLogged_) {
        retireFailureLogged_ = true;
        Log::Error(LogRenderer, "Renderer super resolution could not hand its released history "
                                "textures to the renderer; it tries again next frame");
    }

    if (taken != 0) {
        (void)pendingRetire_.TryRemoveAt(0, taken);
    }
}

usize SuperResolutionUpscaler::HistoryCount() const noexcept {
    return contexts_.Size();
}

bool SuperResolutionUpscaler::HistoryState(RenderSceneId scene, ViewId view,
                                           SuperResolutionHistoryState& state) const noexcept {
    for (const Context& context : contexts_) {
        if (context.scene == scene && context.view == view) {
            state = context.slots[context.current].state;
            return state.valid;
        }
    }

    return false;
}

} // namespace rocks::render

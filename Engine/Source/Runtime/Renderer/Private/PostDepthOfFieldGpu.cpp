#include <Renderer/PostDepthOfFieldGpu.h>

#include "ComputeParametersPass.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <RenderBase/ComputeDispatch.h>
#include <RenderGraph/GraphParameterCollector.h>
#include <RenderGraph/GraphPassAccesses.h>
#include <Renderer/RenderView.h>
#include <Renderer/RendererLog.h>
#include <RendererShaders/DepthOfFieldShaderParameters.h>
#include <RendererShaders/DepthOfFieldShaderParameters.shaderparams.h>

// DOF 입력 준비 pass(Docs/Design/Renderer 51.5.5·51.5.6절 PP2a)다.
namespace rocks::render {

namespace {

TraceScopeName DepthOfFieldSetupPassName("Renderer.DepthOfFieldSetup");
TraceScopeName DepthOfFieldTemporalPassName("Renderer.DepthOfFieldTemporal");
TraceScopeName DepthOfFieldFlattenPassName("Renderer.DepthOfFieldCocFlatten");
TraceScopeName DepthOfFieldDilatePassName("Renderer.DepthOfFieldCocDilate");
TraceScopeName DepthOfFieldDownsamplePassName("Renderer.DepthOfFieldDownsample");
TraceScopeName DepthOfFieldReducePassName("Renderer.DepthOfFieldReduce");

// DepthOfFieldTemporal.rsf의 표지 bit와 양자화 프레임 주기다.
constexpr uint32 TemporalFlagCut = 1;
constexpr uint32 TemporalFlagExposure = 2;
constexpr uint32 TemporalFlagNoVelocity = 4;
constexpr uint32 TemporalQuantizationPeriod = 8;

graphics::PipelineBindingNames SetupBindingNames() noexcept {
    graphics::PipelineBindingNames names;
    names.writableTextures[0] = "dofFullTarget";
    names.writableTextures[1] = "dofHalfTarget";
    names.writableTextures[2] = "dofCocTarget";
    return names;
}

graphics::PipelineBindingNames TemporalBindingNames() noexcept {
    graphics::PipelineBindingNames names;
    names.writableTextures[0] = "dofTemporalTarget";
    names.writableTextures[1] = "dofTemporalCocTarget";
    return names;
}

graphics::PipelineBindingNames TileBindingNames() noexcept {
    graphics::PipelineBindingNames names;
    names.writableTextures[0] = "dofTileForegroundTarget";
    names.writableTextures[1] = "dofTileBackgroundTarget";
    return names;
}

graphics::PipelineBindingNames DownsampleBindingNames() noexcept {
    graphics::PipelineBindingNames names;
    names.writableTextures[0] = "dofDownsampleColorTarget";
    names.writableTextures[1] = "dofDownsampleCocTarget";
    return names;
}

graphics::PipelineBindingNames ReduceBindingNames() noexcept {
    graphics::PipelineBindingNames names;
    names.writableTextures[0] = "dofReduceColorTarget";
    names.writableTextures[1] = "dofReduceCocTarget";
    return names;
}

Result<DepthOfFieldShaders::Pass> OpenPass(Allocator& allocator, ShaderSet& shaders,
                                           const shader::ShaderTypeName& type, uint32 permutation,
                                           const shader::ShaderParameterLayout& layout,
                                           const graphics::PipelineBindingNames& names) noexcept {
    using ResultType = Result<DepthOfFieldShaders::Pass>;
    auto entry = shaders.FindEntry(type.hash, shader::NoVertexInputType, permutation);
    if (!entry) {
        return ResultType::Failure(entry.Error());
    }

    const shader::ShaderBindingLayout* stages[] = {shaders.BindingLayout(entry.Value())};
    const char* reason = nullptr;
    auto built = ShaderResourceMap::Build(allocator, layout, stages, names, &reason);
    if (!built) {
        Log::Error(LogRenderer, "Renderer depth of field {Type} resource map failed: {Reason}",
                   type.name, reason != nullptr ? reason : "no reason");
        return ResultType::Failure(built.Error());
    }

    auto owned = UniquePtr<ShaderResourceMap>::TryMake(allocator, Move(built.Value()));
    if (!owned) {
        return ResultType::Failure(owned.Error());
    }

    DepthOfFieldShaders::Pass pass;
    pass.entry = entry.Value();
    pass.map = Move(owned.Value());
    return ResultType::Success(Move(pass));
}

template <usize Count>
Result<void>
OpenPasses(Allocator& allocator, ShaderSet& shaders, const shader::ShaderTypeName& type,
           const shader::ShaderParameterLayout& layout, const graphics::PipelineBindingNames& names,
           DepthOfFieldShaders::Pass (&passes)[Count]) noexcept {
    for (usize permutation = 0; permutation < Count; ++permutation) {
        auto pass =
            OpenPass(allocator, shaders, type, static_cast<uint32>(permutation), layout, names);
        if (!pass) {
            return Result<void>::Failure(pass.Error());
        }

        passes[permutation] = Move(pass.Value());
    }

    return Result<void>::Success();
}

struct DepthOfFieldTarget {
    GraphTexture texture;
    GraphTextureView write;
};

Result<GraphTextureView> CreateMipView(RenderGraph& graph, GraphTexture texture, uint32 mip,
                                       graphics::ViewAccess access) noexcept {
    graphics::TextureViewDesc desc;
    desc.firstMip = mip;
    desc.mipCount = 1;
    desc.access = access;
    return graph.CreateTextureView(texture, desc);
}

Result<GraphTexture> CreateTexture(RenderGraph& graph, IntVec2 size, uint32 mips,
                                   graphics::PixelFormat format, const char* name) noexcept {
    graphics::TextureDesc desc;
    desc.width = static_cast<uint32>(size.x);
    desc.height = static_cast<uint32>(size.y);
    desc.mipLevels = mips;
    desc.format = format;
    desc.usage = graphics::TextureUsage::Storage;
    return graph.CreateTexture(desc, name);
}

// wanted가 거짓이면 빈 대상이다(그 퍼뮤테이션이 쓰지 않는 slot).
Result<DepthOfFieldTarget> CreateTarget(RenderGraph& graph, bool wanted, IntVec2 size,
                                        graphics::PixelFormat format, const char* name) noexcept {
    using ResultType = Result<DepthOfFieldTarget>;
    DepthOfFieldTarget target;
    if (!wanted) {
        return ResultType::Success(target);
    }

    auto texture = CreateTexture(graph, size, 1, format, name);
    if (!texture) {
        return ResultType::Failure(texture.Error());
    }

    auto view = CreateMipView(graph, texture.Value(), 0, graphics::ViewAccess::ReadWrite);
    if (!view) {
        return ResultType::Failure(view.Error());
    }

    target.texture = texture.Value();
    target.write = view.Value();
    return ResultType::Success(target);
}

ComputeGroupCount GroupsOf(IntVec2 size) noexcept {
    return GroupCountFor(static_cast<uint32>(size.x), static_cast<uint32>(size.y),
                         DepthOfFieldGroupSide, DepthOfFieldGroupSide);
}

bool ValidPreprocess(const DepthOfFieldShaders& opened, const DepthOfFieldPlan& plan,
                     const DepthOfFieldTexture& preprocess) noexcept {
    return opened.IsOpen() && plan.enabled && !preprocess.color.IsNull() &&
           preprocess.coc.IsNull() != plan.alpha;
}

struct DilateStep {
    DepthOfFieldDilateMode mode = DepthOfFieldDilateMode::StandAlone;
    int32 radius = 1;
    int32 multiplier = 1;
};

Result<DepthOfFieldTiles> AddDilatePass(RenderGraph& graph, PipelineCache& cache,
                                        ShaderSet& shaders, const DepthOfFieldShaders& opened,
                                        const DepthOfFieldPlan& plan, const DilateStep& step,
                                        const DepthOfFieldTiles& source,
                                        const DepthOfFieldTiles& minMax) noexcept {
    using ResultType = Result<DepthOfFieldTiles>;
    const IntVec2 tiles = plan.TileCount();
    auto foreground =
        CreateTarget(graph, true, tiles, DepthOfFieldColorFormat, "DepthOfFieldTileForeground");
    auto background =
        CreateTarget(graph, true, tiles, DepthOfFieldColorFormat, "DepthOfFieldTileBackground");
    auto* parameters = graph.AllocateParameters<DepthOfFieldCocDilateParameters>();
    if (!foreground || !background || parameters == nullptr) {
        return ResultType::Failure(!foreground   ? foreground.Error()
                                   : !background ? background.Error()
                                                 : ErrorCode::OutOfMemory);
    }

    parameters->dofTileForeground.texture = source.foreground;
    parameters->dofTileBackground.texture = source.background;
    if (step.mode == DepthOfFieldDilateMode::MinAbs) {
        parameters->dofMinMaxForeground.texture = minMax.foreground;
        parameters->dofMinMaxBackground.texture = minMax.background;
    }

    parameters->dofTileForegroundTarget.view = foreground.Value().write;
    parameters->dofTileBackgroundTarget.view = background.Value().write;
    // gather 커널 중심의 무작위 이동 오차까지 넣은 가장 먼 거리다(PlanDepthOfFieldDilate와 같다).
    const float cocToDistance =
        plan.EncodedToGather() * (1.0f + 1.0f / (static_cast<float>(plan.ringCount) + 0.5f));
    DepthOfFieldCocDilateConstants constants{};
    constants.dilateTiles = {tiles.x, tiles.y, step.radius, step.multiplier};
    constants.dilateScale = {cocToDistance, 1.0f / cocToDistance, 0.0f, 0.0f};
    const DepthOfFieldShaders::Pass& pass = opened.dilate[static_cast<uint32>(step.mode)];
    if (auto added = AddComputeParametersPass(
            graph, cache, shaders, pass.entry, *pass.map, TileBindingNames(), parameters,
            &constants, GroupsOf(tiles), DepthOfFieldDilatePassName, "depth of field CoC dilate");
        !added) {
        return ResultType::Failure(added.Error());
    }

    DepthOfFieldTiles result;
    result.foreground = foreground.Value().texture;
    result.background = background.Value().texture;
    return ResultType::Success(result);
}

} // namespace

Result<void> OpenDepthOfField(Allocator& allocator, ShaderSet& shaders,
                              DepthOfFieldShaders& out) noexcept {
    DepthOfFieldShaders opened;
    if (auto setup = OpenPasses(allocator, shaders, DepthOfFieldSetupComputeType,
                                shader::ShaderParameterLayoutOf<DepthOfFieldSetupParameters>(),
                                SetupBindingNames(), opened.setup);
        !setup) {
        return setup;
    }

    if (auto temporal =
            OpenPasses(allocator, shaders, DepthOfFieldTemporalComputeType,
                       shader::ShaderParameterLayoutOf<DepthOfFieldTemporalParameters>(),
                       TemporalBindingNames(), opened.temporal);
        !temporal) {
        return temporal;
    }

    auto flatten = OpenPass(allocator, shaders, DepthOfFieldCocFlattenComputeType, 0,
                            shader::ShaderParameterLayoutOf<DepthOfFieldCocFlattenParameters>(),
                            TileBindingNames());
    if (!flatten) {
        return Result<void>::Failure(flatten.Error());
    }

    opened.flatten = Move(flatten.Value());
    if (auto dilate = OpenPasses(allocator, shaders, DepthOfFieldCocDilateComputeType,
                                 shader::ShaderParameterLayoutOf<DepthOfFieldCocDilateParameters>(),
                                 TileBindingNames(), opened.dilate);
        !dilate) {
        return dilate;
    }

    if (auto downsample =
            OpenPasses(allocator, shaders, DepthOfFieldDownsampleComputeType,
                       shader::ShaderParameterLayoutOf<DepthOfFieldDownsampleParameters>(),
                       DownsampleBindingNames(), opened.downsample);
        !downsample) {
        return downsample;
    }

    if (auto reduce = OpenPasses(allocator, shaders, DepthOfFieldReduceComputeType,
                                 shader::ShaderParameterLayoutOf<DepthOfFieldReduceParameters>(),
                                 ReduceBindingNames(), opened.reduce);
        !reduce) {
        return reduce;
    }

    out = Move(opened);
    return Result<void>::Success();
}

Result<DepthOfFieldSetupTextures>
AddDepthOfFieldSetupPass(RenderGraph& graph, PipelineCache& cache, ShaderSet& shaders,
                         const DepthOfFieldShaders& opened,
                         const DepthOfFieldInputs& inputs) noexcept {
    using ResultType = Result<DepthOfFieldSetupTextures>;
    // 직교 투영은 z가 0이라 1 ÷ 깊이가 device Z의 일차식이 아니다.
    if (!opened.IsOpen() || inputs.sceneColor.IsNull() || inputs.sceneDepth.IsNull() ||
        inputs.plan == nullptr || inputs.model == nullptr || !inputs.plan->enabled ||
        inputs.depthTransform.z == 0.0f || inputs.viewRectMin.x < 0 || inputs.viewRectMin.y < 0) {
        return ResultType::Failure(ErrorCode::InvalidArgument);
    }

    const DepthOfFieldPlan& plan = *inputs.plan;
    const DepthOfFieldCocModel& model = *inputs.model;
    const bool full = plan.setupOutput != DepthOfFieldSetupOutput::Half;
    const bool half = plan.setupOutput != DepthOfFieldSetupOutput::Full;
    auto fullTarget =
        CreateTarget(graph, full, plan.fullSize, DepthOfFieldColorFormat, "DepthOfFieldSetupFull");
    auto halfTarget = CreateTarget(graph, half, plan.gatherSize, DepthOfFieldColorFormat,
                                   "DepthOfFieldSetupHalf");
    auto cocTarget = CreateTarget(graph, plan.alpha, half ? plan.gatherSize : plan.fullSize,
                                  DepthOfFieldCocFormat, "DepthOfFieldSetupCoc");
    auto* parameters = graph.AllocateParameters<DepthOfFieldSetupParameters>();
    if (!fullTarget || !halfTarget || !cocTarget || parameters == nullptr) {
        return ResultType::Failure(!fullTarget   ? fullTarget.Error()
                                   : !halfTarget ? halfTarget.Error()
                                   : !cocTarget  ? cocTarget.Error()
                                                 : ErrorCode::OutOfMemory);
    }

    parameters->dofSceneColor.texture = inputs.sceneColor;
    parameters->dofSceneDepth.texture = inputs.sceneDepth;
    parameters->dofFullTarget.view = fullTarget.Value().write;
    parameters->dofHalfTarget.view = halfTarget.Value().write;
    parameters->dofCocTarget.view = cocTarget.Value().write;
    const float basis = plan.encodedBasis;
    DepthOfFieldSetupConstants constants{};
    constants.setupSceneRect = {inputs.viewRectMin.x, inputs.viewRectMin.y, plan.fullSize.x,
                                plan.fullSize.y};
    constants.setupFocus = {model.infinityRadius * basis, model.minForegroundRadius * basis,
                            model.maxBackgroundRadius * basis, model.focusDistance};
    constants.setupBlur = {model.depthBlurRadius * basis, model.depthBlurExponent,
                           inputs.depthTransform.z, -inputs.depthTransform.w};
    const DepthOfFieldShaders::Pass& pass =
        opened.setup[DepthOfFieldSetupPermutation(full, half, plan.alpha)];
    if (auto added = AddComputeParametersPass(graph, cache, shaders, pass.entry, *pass.map,
                                              SetupBindingNames(), parameters, &constants,
                                              GroupsOf(half ? plan.gatherSize : plan.fullSize),
                                              DepthOfFieldSetupPassName, "depth of field setup");
        !added) {
        return ResultType::Failure(added.Error());
    }

    DepthOfFieldSetupTextures textures;
    textures.full.color = fullTarget.Value().texture;
    textures.half.color = halfTarget.Value().texture;
    (half ? textures.half : textures.full).coc = cocTarget.Value().texture;
    return ResultType::Success(textures);
}

Result<DepthOfFieldTexture>
AddDepthOfFieldTemporalPass(RenderGraph& graph, PipelineCache& cache, ShaderSet& shaders,
                            const DepthOfFieldShaders& opened,
                            const DepthOfFieldTemporalInputs& inputs) noexcept {
    using ResultType = Result<DepthOfFieldTexture>;
    const DepthOfFieldHistory& previous = inputs.history;
    if (inputs.plan == nullptr || !ValidPreprocess(opened, *inputs.plan, inputs.setup) ||
        !inputs.plan->temporal || inputs.sceneDepth.IsNull() || !(inputs.preExposure > 0.0f) ||
        inputs.viewRectMin.x < 0 || inputs.viewRectMin.y < 0) {
        return ResultType::Failure(ErrorCode::InvalidArgument);
    }

    const DepthOfFieldPlan& plan = *inputs.plan;
    const bool history = !inputs.reset && !previous.texture.color.IsNull() &&
                         previous.texture.coc.IsNull() != plan.alpha &&
                         previous.divisor == plan.divisor && previous.viewSize.x > 0 &&
                         previous.viewSize.y > 0 && previous.preExposure > 0.0f;
    auto color = CreateTarget(graph, true, plan.preprocessSize, DepthOfFieldColorFormat,
                              "DepthOfFieldTemporalColor");
    auto coc = CreateTarget(graph, plan.alpha, plan.preprocessSize, DepthOfFieldCocFormat,
                            "DepthOfFieldTemporalCoc");
    auto* parameters = graph.AllocateParameters<DepthOfFieldTemporalParameters>();
    if (!color || !coc || parameters == nullptr) {
        return ResultType::Failure(!color ? color.Error()
                                   : !coc ? coc.Error()
                                          : ErrorCode::OutOfMemory);
    }

    // 없는 자리에는 입력을 묶는다. 표지 bit 때문에 결과에 들어가지 않는다.
    const GraphTexture none = inputs.setup.color;
    parameters->dofTemporalColor.texture = inputs.setup.color;
    parameters->dofTemporalCoc.texture = inputs.setup.coc;
    parameters->dofTemporalDepth.texture = inputs.sceneDepth;
    parameters->dofTemporalVelocity.texture = inputs.velocity.IsNull() ? none : inputs.velocity;
    parameters->dofTemporalHistory.texture = history ? previous.texture.color : none;
    parameters->dofTemporalHistoryCoc.texture = history ? previous.texture.coc : inputs.setup.coc;
    parameters->dofTemporalExposure.texture = inputs.exposure.IsNull() ? none : inputs.exposure;
    parameters->dofTemporalTarget.view = color.Value().write;
    parameters->dofTemporalCocTarget.view = coc.Value().write;
    const uint32 flags = (history ? 0u : TemporalFlagCut) |
                         (inputs.exposure.IsNull() ? 0u : TemporalFlagExposure) |
                         (inputs.velocity.IsNull() ? TemporalFlagNoVelocity : 0u);
    const IntVec2 historyView = history ? previous.viewSize : plan.fullSize;
    DepthOfFieldTemporalConstants constants{};
    constants.temporalClipToPrevClip =
        ToShaderMatrix(history ? inputs.clipToPrevClip : Mat4d::Identity());
    constants.temporalSceneRect = {inputs.viewRectMin.x, inputs.viewRectMin.y, plan.fullSize.x,
                                   plan.fullSize.y};
    constants.temporalViews = {plan.preprocessViewSize.x, plan.preprocessViewSize.y, historyView.x,
                               historyView.y};
    constants.temporalJitter = {inputs.jitter.x, inputs.jitter.y,
                                history ? inputs.preExposure / previous.preExposure : 1.0f,
                                1.0f / inputs.preExposure};
    constants.temporalOptions = {math::Clamp(inputs.cocBilateralStrength, 0.0f, 1.0f),
                                 static_cast<float>(flags),
                                 static_cast<float>(inputs.frameIndex % TemporalQuantizationPeriod),
                                 static_cast<float>(plan.divisor)};
    const DepthOfFieldShaders::Pass& pass = opened.temporal[DepthOfFieldTemporalPermutation(
        plan.temporalUpsampling, inputs.quality > 0, plan.alpha)];
    if (auto added = AddComputeParametersPass(
            graph, cache, shaders, pass.entry, *pass.map, TemporalBindingNames(), parameters,
            &constants, GroupsOf(plan.preprocessSize), DepthOfFieldTemporalPassName,
            "depth of field temporal");
        !added) {
        return ResultType::Failure(added.Error());
    }

    DepthOfFieldTexture result;
    result.color = color.Value().texture;
    result.coc = coc.Value().texture;
    return ResultType::Success(result);
}

Result<DepthOfFieldTileSet>
AddDepthOfFieldTilePasses(RenderGraph& graph, PipelineCache& cache, ShaderSet& shaders,
                          const DepthOfFieldShaders& opened, const DepthOfFieldPlan& plan,
                          const DepthOfFieldTexture& preprocess) noexcept {
    using ResultType = Result<DepthOfFieldTileSet>;
    if (!ValidPreprocess(opened, plan, preprocess)) {
        return ResultType::Failure(ErrorCode::InvalidArgument);
    }

    const IntVec2 tiles = plan.TileCount();
    auto foreground = CreateTarget(graph, true, tiles, DepthOfFieldColorFormat,
                                   "DepthOfFieldFlattenedForeground");
    auto background = CreateTarget(graph, true, tiles, DepthOfFieldColorFormat,
                                   "DepthOfFieldFlattenedBackground");
    auto* parameters = graph.AllocateParameters<DepthOfFieldCocFlattenParameters>();
    if (!foreground || !background || parameters == nullptr) {
        return ResultType::Failure(!foreground   ? foreground.Error()
                                   : !background ? background.Error()
                                                 : ErrorCode::OutOfMemory);
    }

    parameters->dofCocInput.texture = plan.alpha ? preprocess.coc : preprocess.color;
    parameters->dofTileForegroundTarget.view = foreground.Value().write;
    parameters->dofTileBackgroundTarget.view = background.Value().write;
    DepthOfFieldCocFlattenConstants constants{};
    constants.flattenSizes = {plan.preprocessSize.x, plan.preprocessSize.y, plan.gatherSize.x,
                              plan.gatherSize.y};
    constants.flattenOptions = {plan.alpha ? 1 : 0, 0, 0, 0};
    if (auto added = AddComputeParametersPass(
            graph, cache, shaders, opened.flatten.entry, *opened.flatten.map, TileBindingNames(),
            parameters, &constants, GroupsOf(tiles), DepthOfFieldFlattenPassName,
            "depth of field CoC flatten");
        !added) {
        return ResultType::Failure(added.Error());
    }

    DepthOfFieldTileSet result;
    result.flattened.foreground = foreground.Value().texture;
    result.flattened.background = background.Value().texture;
    result.dilated = result.flattened;
    const DepthOfFieldDilatePlan& dilate = plan.dilate;
    if (dilate.count == 1) {
        const DilateStep step{DepthOfFieldDilateMode::StandAlone, dilate.radius[0],
                              dilate.multiplier[0]};
        auto standAlone = AddDilatePass(graph, cache, shaders, opened, plan, step, result.flattened,
                                        DepthOfFieldTiles{});
        if (!standAlone) {
            return ResultType::Failure(standAlone.Error());
        }

        result.dilated = standAlone.Value();
        return ResultType::Success(result);
    }

    // 가장 큰 반경을 끝까지 넓힌 뒤, 그 반경 안에서 만나는 가장 작은 반경을 처음부터 넓힌다.
    DepthOfFieldTiles minMax = result.flattened;
    for (int32 index = 0; index < dilate.count; ++index) {
        const DilateStep step{DepthOfFieldDilateMode::MinMax, dilate.radius[index],
                              dilate.multiplier[index]};
        auto widened =
            AddDilatePass(graph, cache, shaders, opened, plan, step, minMax, DepthOfFieldTiles{});
        if (!widened) {
            return ResultType::Failure(widened.Error());
        }

        minMax = widened.Value();
    }

    for (int32 index = 0; index < dilate.count; ++index) {
        const DilateStep step{DepthOfFieldDilateMode::MinAbs, dilate.radius[index],
                              dilate.multiplier[index]};
        auto widened =
            AddDilatePass(graph, cache, shaders, opened, plan, step, result.dilated, minMax);
        if (!widened) {
            return ResultType::Failure(widened.Error());
        }

        result.dilated = widened.Value();
    }

    return ResultType::Success(result);
}

Result<DepthOfFieldTexture>
AddDepthOfFieldDownsamplePass(RenderGraph& graph, PipelineCache& cache, ShaderSet& shaders,
                              const DepthOfFieldShaders& opened, const DepthOfFieldPlan& plan,
                              const DepthOfFieldTexture& preprocess) noexcept {
    using ResultType = Result<DepthOfFieldTexture>;
    if (!ValidPreprocess(opened, plan, preprocess)) {
        return ResultType::Failure(ErrorCode::InvalidArgument);
    }

    const IntVec2 size((plan.preprocessSize.x + 1) / 2, (plan.preprocessSize.y + 1) / 2);
    auto color =
        CreateTarget(graph, true, size, DepthOfFieldColorFormat, "DepthOfFieldNeighborColor");
    auto coc =
        CreateTarget(graph, plan.alpha, size, DepthOfFieldCocFormat, "DepthOfFieldNeighborCoc");
    auto* parameters = graph.AllocateParameters<DepthOfFieldDownsampleParameters>();
    if (!color || !coc || parameters == nullptr) {
        return ResultType::Failure(!color ? color.Error()
                                   : !coc ? coc.Error()
                                          : ErrorCode::OutOfMemory);
    }

    parameters->dofDownsampleColor.texture = preprocess.color;
    parameters->dofDownsampleCoc.texture = preprocess.coc;
    parameters->dofDownsampleColorTarget.view = color.Value().write;
    parameters->dofDownsampleCocTarget.view = coc.Value().write;
    DepthOfFieldDownsampleConstants constants{};
    constants.downsampleSizes = {plan.preprocessSize.x, plan.preprocessSize.y, size.x, size.y};
    constants.downsampleScale = {plan.EncodedToGather(), 0.0f, 0.0f, 0.0f};
    const DepthOfFieldShaders::Pass& pass = opened.downsample[plan.alpha ? 1 : 0];
    if (auto added = AddComputeParametersPass(graph, cache, shaders, pass.entry, *pass.map,
                                              DownsampleBindingNames(), parameters, &constants,
                                              GroupsOf(size), DepthOfFieldDownsamplePassName,
                                              "depth of field downsample");
        !added) {
        return ResultType::Failure(added.Error());
    }

    DepthOfFieldTexture result;
    result.color = color.Value().texture;
    result.coc = coc.Value().texture;
    return ResultType::Success(result);
}

Result<DepthOfFieldTexture>
AddDepthOfFieldReducePasses(RenderGraph& graph, const graphics::Device& device,
                            PipelineCache& cache, ShaderSet& shaders,
                            const DepthOfFieldShaders& opened, const DepthOfFieldPlan& plan,
                            const DepthOfFieldTexture& preprocess) noexcept {
    using ResultType = Result<DepthOfFieldTexture>;
    if (!ValidPreprocess(opened, plan, preprocess)) {
        return ResultType::Failure(ErrorCode::InvalidArgument);
    }

    const IntVec2 size = plan.ReducedSize();
    const uint32 mips = static_cast<uint32>(plan.mipCount);
    DepthOfFieldTexture result;
    auto color =
        CreateTexture(graph, size, mips, DepthOfFieldColorFormat, "DepthOfFieldGatherColor");
    if (!color) {
        return ResultType::Failure(color.Error());
    }

    result.color = color.Value();
    if (plan.alpha) {
        auto coc = CreateTexture(graph, size, mips, DepthOfFieldCocFormat, "DepthOfFieldGatherCoc");
        if (!coc) {
            return ResultType::Failure(coc.Error());
        }

        result.coc = coc.Value();
    }

    IntVec2 inputSize = plan.preprocessSize;
    for (uint32 mip = 0; mip < mips; ++mip) {
        const bool first = mip == 0;
        const uint32 sourceMip = first ? 0 : mip - 1;
        const DepthOfFieldTexture& source = first ? preprocess : result;
        auto colorRead = CreateMipView(graph, source.color, sourceMip, graphics::ViewAccess::Read);
        auto colorWrite = CreateMipView(graph, result.color, mip, graphics::ViewAccess::ReadWrite);
        auto* parameters = graph.AllocateParameters<DepthOfFieldReduceParameters>();
        if (!colorRead || !colorWrite || parameters == nullptr) {
            return ResultType::Failure(!colorRead    ? colorRead.Error()
                                       : !colorWrite ? colorWrite.Error()
                                                     : ErrorCode::OutOfMemory);
        }

        parameters->dofReduceColor.view = colorRead.Value();
        parameters->dofReduceColorTarget.view = colorWrite.Value();
        if (plan.alpha) {
            auto cocRead = CreateMipView(graph, source.coc, sourceMip, graphics::ViewAccess::Read);
            auto cocWrite = CreateMipView(graph, result.coc, mip, graphics::ViewAccess::ReadWrite);
            if (!cocRead || !cocWrite) {
                return ResultType::Failure(!cocRead ? cocRead.Error() : cocWrite.Error());
            }

            parameters->dofReduceCoc.view = cocRead.Value();
            parameters->dofReduceCocTarget.view = cocWrite.Value();
        }

        const IntVec2 outputSize(size.x >> mip, size.y >> mip);
        graphics::TextureViewDesc readDesc;
        readDesc.firstMip = sourceMip;
        readDesc.mipCount = 1;
        DepthOfFieldReduceConstants constants{};
        constants.reduceSizes = {inputSize.x, inputSize.y, outputSize.x, outputSize.y};
        // 밉이 내려갈수록 픽셀 사이가 멀어지므로 CoC 차이를 더 너그럽게 본다.
        const float multiplier = first ? 1.0f : 0.5f / static_cast<float>(1u << (mip - 1));
        const uint32 baseMip = graphics::TextureViewBaseMip(device.Caps().features, readDesc);
        constants.reduceScale = {multiplier, static_cast<float>(baseMip), 0.0f, 0.0f};
        const DepthOfFieldShaders::Pass& pass =
            opened.reduce[DepthOfFieldReducePermutation(first, plan.alpha)];
        if (auto added = AddComputeParametersPass(graph, cache, shaders, pass.entry, *pass.map,
                                                  ReduceBindingNames(), parameters, &constants,
                                                  GroupsOf(outputSize), DepthOfFieldReducePassName,
                                                  "depth of field reduce");
            !added) {
            return ResultType::Failure(added.Error());
        }

        inputSize = outputSize;
    }

    return ResultType::Success(result);
}

} // namespace rocks::render

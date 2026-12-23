#include <Renderer/ExposureIlluminanceGpu.h>

#include "ComputeParametersPass.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <RenderBase/ComputeDispatch.h>
#include <RenderGraph/GraphParameterCollector.h>
#include <RenderGraph/GraphPassAccesses.h>
#include <Renderer/RendererLog.h>
#include <RendererShaders/RendererShaderParameters.shaderparams.h>
#include <RendererShaders/RendererShaderTypes.h>

// illuminance 노출 pass(Docs/Design/Renderer 51.4.6절 PP1f4)다.
namespace rocks::render {

namespace {

TraceScopeName ExposureIlluminanceEmissivePassName("Renderer.ExposureIlluminanceEmissive");
TraceScopeName ExposureIlluminancePassName("Renderer.ExposureIlluminance");

// 두 CS의 한 group 폭(셰이더 numthreads(8, 8, 1))이다.
constexpr uint32 ExposureIlluminanceGroupSide = 8;

graphics::PipelineBindingNames IlluminanceSetupBindingNames() noexcept {
    graphics::PipelineBindingNames names;
    names.writableTextures[0] = "illuminanceSetupTarget";
    return names;
}

graphics::PipelineBindingNames CalculateBindingNames() noexcept {
    graphics::PipelineBindingNames names;
    names.writableTextures[0] = "illuminanceTarget";
    return names;
}

Result<UniquePtr<ShaderResourceMap>> BuildResourceMap(Allocator& allocator, ShaderSet& shaders,
                                                      uint32 entry,
                                                      const shader::ShaderParameterLayout& layout,
                                                      const graphics::PipelineBindingNames& names,
                                                      StringView type) noexcept {
    using ResultType = Result<UniquePtr<ShaderResourceMap>>;
    const shader::ShaderBindingLayout* stages[] = {shaders.BindingLayout(entry)};
    const char* reason = nullptr;
    auto built = ShaderResourceMap::Build(allocator, layout, stages, names, &reason);
    if (!built) {
        Log::Error(LogRenderer,
                   "Renderer exposure illuminance {Type} resource map failed: {Reason}", type,
                   reason != nullptr ? reason : "no reason");
        return ResultType::Failure(built.Error());
    }

    auto owned = UniquePtr<ShaderResourceMap>::TryMake(allocator, Move(built.Value()));
    if (!owned) {
        return ResultType::Failure(owned.Error());
    }

    return ResultType::Success(Move(owned.Value()));
}

bool ValidInputs(const ExposureIlluminanceInputs& inputs) noexcept {
    return !inputs.sceneColor.IsNull() && inputs.exposure != nullptr && inputs.sceneExtent.x > 0 &&
           inputs.sceneExtent.y > 0 && inputs.renderSize.x > 0 && inputs.renderSize.y > 0 &&
           inputs.viewRectMin.x >= 0 && inputs.viewRectMin.y >= 0 && inputs.preExposure > 0.0f;
}

struct IlluminanceTarget {
    GraphTexture texture;
    GraphTextureView write;
};

Result<IlluminanceTarget> CreateIlluminanceTarget(RenderGraph& graph,
                                                  const ExposureIlluminanceInputs& inputs,
                                                  const char* name) noexcept {
    using ResultType = Result<IlluminanceTarget>;
    const IntVec2 extent =
        ExposureIlluminanceExtent(inputs.sceneExtent, inputs.options.downscaleFactor);
    graphics::TextureDesc desc;
    desc.width = static_cast<uint32>(extent.x);
    desc.height = static_cast<uint32>(extent.y);
    desc.format = ExposureIlluminanceFormat;
    desc.usage = graphics::TextureUsage::Storage;
    auto texture = graph.CreateTexture(desc, name);
    if (!texture) {
        return ResultType::Failure(texture.Error());
    }

    graphics::TextureViewDesc viewDesc;
    viewDesc.access = graphics::ViewAccess::ReadWrite;
    auto view = graph.CreateTextureView(texture.Value(), viewDesc);
    if (!view) {
        return ResultType::Failure(view.Error());
    }

    IlluminanceTarget target;
    target.texture = texture.Value();
    target.write = view.Value();
    return ResultType::Success(target);
}

ExposureIlluminanceRect IlluminanceRectOf(const ExposureIlluminanceInputs& inputs) noexcept {
    return ExposureIlluminanceViewRect(inputs.viewRectMin, inputs.renderSize,
                                       inputs.options.downscaleFactor);
}

ComputeGroupCount IlluminanceGroupsOf(const ExposureIlluminanceRect& rect) noexcept {
    return GroupCountFor(static_cast<uint32>(rect.size.x), static_cast<uint32>(rect.size.y),
                         ExposureIlluminanceGroupSide, ExposureIlluminanceGroupSide);
}

shader::ShaderFloat4 WeightsOf(const EyeAdaptationParameters& exposure) noexcept {
    return shader::ShaderFloat4{static_cast<float>(exposure.luminanceWeights[0]),
                                static_cast<float>(exposure.luminanceWeights[1]),
                                static_cast<float>(exposure.luminanceWeights[2]),
                                static_cast<float>(exposure.luminanceMin)};
}

// 축소 휘도 = dot(색 × colorScale, 가중)(clamped면 하한) × luminanceScale이다.
Result<GraphTexture> AddLuminancePass(RenderGraph& graph, PipelineCache& cache, ShaderSet& shaders,
                                      const ExposureIlluminanceShaders& opened,
                                      const ExposureIlluminanceInputs& inputs, float colorScale,
                                      float luminanceScale, bool clamped, TraceScopeName& pass,
                                      const char* texture) noexcept {
    using ResultType = Result<GraphTexture>;
    if (!opened.IsOpen() || !ValidInputs(inputs)) {
        return ResultType::Failure(ErrorCode::InvalidArgument);
    }

    auto target = CreateIlluminanceTarget(graph, inputs, texture);
    if (!target) {
        return ResultType::Failure(target.Error());
    }

    auto* parameters = graph.AllocateParameters<ExposureIlluminanceSetupParameters>();
    if (parameters == nullptr) {
        return ResultType::Failure(ErrorCode::OutOfMemory);
    }

    parameters->illuminanceSceneColor.texture = inputs.sceneColor;
    parameters->illuminanceSetupTarget.view = target.Value().write;
    const ExposureIlluminanceRect rect = IlluminanceRectOf(inputs);
    ExposureIlluminanceSetupConstants constants{};
    constants.illuminanceRect = {rect.min.x, rect.min.y, rect.size.x, rect.size.y};
    constants.illuminanceSceneRect = {inputs.viewRectMin.x, inputs.viewRectMin.y,
                                      inputs.renderSize.x, inputs.renderSize.y};
    constants.illuminanceWeights = WeightsOf(*inputs.exposure);
    constants.illuminanceScales = {colorScale, luminanceScale, clamped ? 1.0f : 0.0f, 0.0f};
    if (auto added =
            AddComputeParametersPass(graph, cache, shaders, opened.setupEntry, *opened.setupMap,
                                     IlluminanceSetupBindingNames(), parameters, &constants,
                                     IlluminanceGroupsOf(rect), pass, texture);
        !added) {
        return ResultType::Failure(added.Error());
    }

    return ResultType::Success(target.Value().texture);
}

// 계산 pass 람다가 값으로 잡는 기록이다.
struct ExposureIlluminanceRecord {
    explicit ExposureIlluminanceRecord(const SharedConstantBindings& source) noexcept
        : bindings(source) {
    }

    SharedConstantBindings bindings;
    SharedConstantSlotMap slotMap;
    const ShaderResourceMap* resourceMap = nullptr;
    const ExposureIlluminanceParameters* parameters = nullptr;
    graphics::PipelineHandle pipeline;
    ExposureIlluminanceConstants constants{};
    ComputeGroupCount groups;
};

} // namespace

Result<void> OpenExposureIlluminance(Allocator& allocator, ShaderSet& shaders,
                                     const SharedConstantSlotTable& slots,
                                     bool clearCoatBottomNormal, bool irisNormal,
                                     ExposureIlluminanceShaders& out) noexcept {
    ExposureIlluminanceShaders opened;
    auto setup =
        shaders.FindEntry(ExposureIlluminanceSetupComputeType.hash, shader::NoVertexInputType);
    if (!setup) {
        return Result<void>::Failure(setup.Error());
    }

    opened.setupEntry = setup.Value();
    auto setupMap =
        BuildResourceMap(allocator, shaders, setup.Value(),
                         shader::ShaderParameterLayoutOf<ExposureIlluminanceSetupParameters>(),
                         IlluminanceSetupBindingNames(), ExposureIlluminanceSetupComputeType.name);
    if (!setupMap) {
        return Result<void>::Failure(setupMap.Error());
    }

    opened.setupMap = Move(setupMap.Value());

    // Deferred를 쿠킹하지 않은 집합에는 기본 퍼뮤테이션도 없다(로그 없음).
    if (!shaders.FindEntry(ExposureIlluminanceComputeType.hash, shader::NoVertexInputType)) {
        out = Move(opened);
        return Result<void>::Success();
    }

    const uint32 permutation =
        (clearCoatBottomNormal ? DeferredLightingClearCoatBottomNormal : 0u) |
        (irisNormal ? DeferredLightingIrisNormal : 0u);
    auto calculate = shaders.FindEntry(ExposureIlluminanceComputeType.hash,
                                       shader::NoVertexInputType, permutation);
    if (!calculate) {
        Log::Error(LogRenderer,
                   "Renderer exposure illuminance needs the permutation {Permutation} "
                   "(CLEAR_COAT_BOTTOM_NORMAL={ClearCoat}, IRIS_NORMAL={Iris}) in the engine "
                   "shader set: {Error}",
                   permutation, clearCoatBottomNormal ? 1u : 0u, irisNormal ? 1u : 0u,
                   ErrorCodeName(calculate.Error()));
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    opened.calculateEntry = calculate.Value();
    const shader::ShaderBindingLayout* stages[] = {shaders.BindingLayout(calculate.Value())};
    const char* reason = nullptr;
    auto slotMap = SharedConstantSlotMap::Build(slots, stages, &reason);
    if (!slotMap) {
        Log::Error(LogRenderer,
                   "Renderer exposure illuminance shared constant map failed: {Reason}",
                   reason != nullptr ? reason : "no reason");
        return Result<void>::Failure(slotMap.Error());
    }

    opened.calculateSlotMap = slotMap.Value();
    auto calculateMap =
        BuildResourceMap(allocator, shaders, calculate.Value(),
                         shader::ShaderParameterLayoutOf<ExposureIlluminanceParameters>(),
                         CalculateBindingNames(), ExposureIlluminanceComputeType.name);
    if (!calculateMap) {
        return Result<void>::Failure(calculateMap.Error());
    }

    opened.calculateMap = Move(calculateMap.Value());
    out = Move(opened);
    return Result<void>::Success();
}

Result<GraphTexture>
AddExposureIlluminanceEmissivePass(RenderGraph& graph, PipelineCache& cache, ShaderSet& shaders,
                                   const ExposureIlluminanceShaders& opened,
                                   const ExposureIlluminanceInputs& inputs) noexcept {
    return AddLuminancePass(graph, cache, shaders, opened, inputs, 1.0f, 1.0f, false,
                            ExposureIlluminanceEmissivePassName, "ExposureIlluminanceEmissive");
}

Result<GraphTexture>
AddExposureIlluminanceForwardPass(RenderGraph& graph, PipelineCache& cache, ShaderSet& shaders,
                                  const ExposureIlluminanceShaders& opened,
                                  const ExposureIlluminanceInputs& inputs) noexcept {
    if (!ValidInputs(inputs)) {
        return Result<GraphTexture>::Failure(ErrorCode::InvalidArgument);
    }

    return AddLuminancePass(graph, cache, shaders, opened, inputs, 1.0f / inputs.preExposure,
                            inputs.preExposure, true, ExposureIlluminancePassName,
                            "ExposureIlluminance");
}

Result<GraphTexture>
AddExposureIlluminancePass(RenderGraph& graph, PipelineCache& cache, ShaderSet& shaders,
                           const ExposureIlluminanceShaders& opened,
                           const ExposureIlluminanceInputs& inputs,
                           const ExposureIlluminanceSurface& surface) noexcept {
    using ResultType = Result<GraphTexture>;
    if (!opened.HasCalculate() || !ValidInputs(inputs) || surface.bindings == nullptr ||
        surface.emissive.IsNull() || surface.depth.IsNull() || surface.gbufferA.IsNull() ||
        surface.gbufferB.IsNull() || surface.gbufferC.IsNull() || surface.gbufferD.IsNull() ||
        surface.preintegratedGf.IsNull() || surface.volume.ambient[0].IsNull()) {
        return ResultType::Failure(ErrorCode::InvalidArgument);
    }

    ComputePipelineRequest request;
    request.set = &shaders;
    request.computeEntry = opened.calculateEntry;
    request.state.drawConstantBytes = static_cast<uint32>(sizeof(ExposureIlluminanceConstants));
    request.state.bindings = CalculateBindingNames();
    auto pipeline = cache.FindOrCreate(request);
    if (!pipeline) {
        Log::Error(LogRenderer,
                   "Renderer exposure illuminance pipeline could not be created: {Error}",
                   ErrorCodeName(pipeline.Error()));
        return ResultType::Failure(pipeline.Error());
    }

    auto target = CreateIlluminanceTarget(graph, inputs, "ExposureIlluminance");
    if (!target) {
        return ResultType::Failure(target.Error());
    }

    auto* parameters = graph.AllocateParameters<ExposureIlluminanceParameters>();
    if (parameters == nullptr) {
        return ResultType::Failure(ErrorCode::OutOfMemory);
    }

    parameters->illuminanceSceneColor.texture = inputs.sceneColor;
    parameters->illuminanceEmissive.texture = surface.emissive;
    parameters->sceneDepth.texture = surface.depth;
    parameters->gbufferA.texture = surface.gbufferA;
    parameters->gbufferB.texture = surface.gbufferB;
    parameters->gbufferC.texture = surface.gbufferC;
    parameters->gbufferD.texture = surface.gbufferD;
    parameters->preintegratedGf.texture = surface.preintegratedGf;
    FillTranslucencyLightingVolumeResources(surface.volume, parameters->translucencyLightingVolume);
    parameters->illuminanceTarget.view = target.Value().write;
    GraphPassAccesses accesses(graph);
    if (auto collected = CollectGraphPassAccesses(
            accesses, GraphPassKind::Compute,
            shader::ShaderParameterLayoutOf<ExposureIlluminanceParameters>(), parameters,
            opened.calculateMap.Get());
        !collected) {
        return ResultType::Failure(collected.Error());
    }

    const ExposureIlluminanceRect rect = IlluminanceRectOf(inputs);
    ExposureIlluminanceRecord record(*surface.bindings);
    record.slotMap = opened.calculateSlotMap;
    record.resourceMap = opened.calculateMap.Get();
    record.parameters = parameters;
    record.pipeline = pipeline.Value();
    record.constants.illuminanceRect = {rect.min.x, rect.min.y, rect.size.x, rect.size.y};
    record.constants.illuminanceSceneRect = {inputs.viewRectMin.x, inputs.viewRectMin.y,
                                             inputs.renderSize.x, inputs.renderSize.y};
    record.constants.illuminanceWeights = WeightsOf(*inputs.exposure);
    record.constants.illuminanceMaterial = {inputs.options.evaluationPositionBias,
                                            inputs.options.luminanceScale,
                                            inputs.options.minBaseColorLuminance,
                                            inputs.options.reconstructFromSceneColor ? 1.0f : 0.0f};
    record.constants.illuminanceScales = {inputs.preExposure, 1.0f / inputs.preExposure, 0.0f,
                                          0.0f};
    record.groups = IlluminanceGroupsOf(rect);
    auto added = graph.AddPass(
        ExposureIlluminancePassName, GraphPassKind::Compute, GraphPassFlags::None, accesses,
        [record](GraphPassContext& pass) noexcept {
            graphics::CommandContext& commands = pass.Commands();
            commands.SetPipeline(record.pipeline);
            const bool bound =
                record.bindings.Apply(commands, record.slotMap).IsOk() &&
                pass.SetParameters(*record.resourceMap, record.parameters).IsOk() &&
                commands.SetDrawConstants(graphics::DrawConstantBytes(record.constants)).IsOk();
            if (!bound) {
                Log::Error(LogRenderer,
                           "Renderer exposure illuminance could not bind its constants or "
                           "resources; auto exposure meters undefined values this frame");
                return;
            }

            commands.Dispatch(record.groups.x, record.groups.y, record.groups.z);
        });
    if (!added) {
        return ResultType::Failure(added.Error());
    }

    return ResultType::Success(target.Value().texture);
}

} // namespace rocks::render

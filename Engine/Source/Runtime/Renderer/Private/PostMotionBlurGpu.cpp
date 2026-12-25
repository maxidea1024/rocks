#include <Renderer/PostMotionBlurGpu.h>

#include "ComputeParametersPass.h"
#include "PostPassHelpers.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Graphics/PipelineState.h>
#include <GraphicsTypes/IndexFormat.h>
#include <RenderBase/PipelineStatePresets.h>
#include <RenderGraph/GraphParameterCollector.h>
#include <RenderGraph/GraphPassAccesses.h>
#include <Renderer/LensDistortionGpu.h>
#include <Renderer/RenderView.h>
#include <Renderer/RendererLog.h>
#include <RendererShaders/MotionBlurShaderParameters.h>
#include <RendererShaders/MotionBlurShaderParameters.shaderparams.h>

// motion blur pass(Docs/Design/Renderer 51.6.5·51.6.6절 PP3b)다.
namespace rocks::render {

namespace {

using post_pass::AddEmptyTexture;
using post_pass::BilinearSampler;
using post_pass::CreateTarget;
using post_pass::GroupsOf;
using post_pass::OpenPass;
using post_pass::OpenPasses;
using post_pass::PassTarget;

TraceScopeName MotionBlurFlattenPassName("Renderer.MotionBlurFlatten");
TraceScopeName MotionBlurTileReducePassName("Renderer.MotionBlurTileReduce");
TraceScopeName MotionBlurTileGatherPassName("Renderer.MotionBlurTileGather");
TraceScopeName MotionBlurTileScatterPassName("Renderer.MotionBlurTileScatter");
TraceScopeName MotionBlurFilterPassName("Renderer.MotionBlurFilter");

graphics::PipelineBindingNames FlattenBindingNames() noexcept {
    graphics::PipelineBindingNames names;
    names.writableTextures[0] = "motionBlurFlatTarget";
    return names;
}

graphics::PipelineBindingNames TileReduceBindingNames() noexcept {
    graphics::PipelineBindingNames names;
    names.writableTextures[0] = "motionBlurReduceTarget0";
    names.writableTextures[1] = "motionBlurReduceTarget1";
    return names;
}

graphics::PipelineBindingNames TileGatherBindingNames() noexcept {
    graphics::PipelineBindingNames names;
    names.writableTextures[0] = "motionBlurGatherTarget0";
    names.writableTextures[1] = "motionBlurGatherTarget1";
    return names;
}

graphics::PipelineBindingNames MotionFilterBindingNames() noexcept {
    graphics::PipelineBindingNames names;
    names.writableTextures[0] = "motionBlurFilterTarget";
    return names;
}

bool HasSecondRange(const MotionBlurPlan& plan) noexcept {
    return plan.directions > 1;
}

bool ValidPlan(const MotionBlurPlan& plan) noexcept {
    return plan.velocitySize.x > 0 && plan.velocitySize.y > 0 && plan.colorSize.x > 0 &&
           plan.colorSize.y > 0 && plan.tileCount.x > 0 && plan.tileCount.y > 0 &&
           plan.maxSampleCount > 0 && plan.directions >= 1 &&
           plan.directions <= MaxMotionBlurDirections;
}

bool ValidTiles(const MotionBlurPlan& plan, const MotionBlurTiles& tiles) noexcept {
    return !tiles.range0.IsNull() && tiles.range1.IsNull() != HasSecondRange(plan);
}

bool ValidColor(const MotionBlurInputs& inputs) noexcept {
    return inputs.plan != nullptr && ValidPlan(*inputs.plan) && !inputs.sceneColor.IsNull() &&
           inputs.colorRectMin.x >= 0 && inputs.colorRectMin.y >= 0 &&
           inputs.colorRectMin.x + inputs.plan->colorSize.x <= inputs.colorExtent.x &&
           inputs.colorRectMin.y + inputs.plan->colorSize.y <= inputs.colorExtent.y;
}

// 타일 텍스처 한 벌이다. 방향이 하나면 range1은 비어 있다.
struct TileTargets {
    PassTarget range0;
    PassTarget range1;

    MotionBlurTiles Tiles() const noexcept {
        return MotionBlurTiles{range0.texture, range1.texture};
    }
};

Result<TileTargets> CreateTiles(RenderGraph& graph, const MotionBlurPlan& plan, const char* name0,
                                const char* name1) noexcept {
    using ResultType = Result<TileTargets>;
    auto range0 = CreateTarget(graph, true, plan.tileCount, MotionBlurFormat, name0);
    auto range1 =
        CreateTarget(graph, HasSecondRange(plan), plan.tileCount, MotionBlurFormat, name1);
    if (!range0 || !range1) {
        return ResultType::Failure(!range0 ? range0.Error() : range1.Error());
    }

    return ResultType::Success(TileTargets{range0.Value(), range1.Value()});
}

// 이웃 3 타일을 읽어 넓힌다. center0은 가운데 타일로 읽을 범위 0이다.
Result<MotionBlurTiles> AddTileGatherPass(RenderGraph& graph, PipelineCache& cache,
                                          ShaderSet& shaders, const MotionBlurShaders& opened,
                                          const MotionBlurPlan& plan, const MotionBlurTiles& tiles,
                                          GraphTexture center0) noexcept {
    using ResultType = Result<MotionBlurTiles>;
    auto targets = CreateTiles(graph, plan, "MotionBlurSpreadRange0", "MotionBlurSpreadRange1");
    auto* parameters = graph.AllocateParameters<MotionBlurTileGatherParameters>();
    if (!targets || parameters == nullptr) {
        return ResultType::Failure(!targets ? targets.Error() : ErrorCode::OutOfMemory);
    }

    parameters->motionBlurGatherCenter0.texture = center0;
    parameters->motionBlurGatherCenter1.texture = tiles.range1;
    parameters->motionBlurGatherRange0.texture = tiles.range0;
    parameters->motionBlurGatherRange1.texture = tiles.range1;
    parameters->motionBlurGatherTarget0.view = targets.Value().range0.write;
    parameters->motionBlurGatherTarget1.view = targets.Value().range1.write;
    MotionBlurTileGatherConstants constants{};
    constants.gatherTileCount = {plan.tileCount.x, plan.tileCount.y, 0, 0};
    constants.gatherScale = {plan.tileVelocityScale, 0.0f, 0.0f, 0.0f};
    const PostShaderPass& pass =
        opened.tileGather[MotionBlurDirectionsPermutation(plan.directions)];
    if (auto added = AddComputeParametersPass(
            graph, cache, shaders, pass.entry, *pass.map, TileGatherBindingNames(), parameters,
            &constants, GroupsOf(plan.tileCount), MotionBlurTileGatherPassName,
            "motion blur tile gather");
        !added) {
        return ResultType::Failure(added.Error());
    }

    return ResultType::Success(targets.Value().Tiles());
}

// pass 람다가 값으로 잡는 타일 그리기 기록이다. 0은 가장 짧은 움직임, 1은 가장 긴 움직임이 이기는
// 그리기다.
struct TileScatterRecord {
    graphics::PipelineHandle pipelines[2];
    const ShaderResourceMap* map = nullptr;
    const MotionBlurTileScatterParameters* parameters = nullptr;
    MotionBlurTileScatterConstants constants{};
    GraphBuffer indices;
    uint32 instanceCount = 0;
    IntVec2 size;
    uint32* failures = nullptr;
};

void ExecuteTileScatter(GraphPassContext& pass, const TileScatterRecord& record) noexcept {
    graphics::CommandContext& commands = pass.Commands();
    for (int32 longest = 0; longest < 2; ++longest) {
        commands.SetPipeline(record.pipelines[longest]);
        commands.SetViewport(graphics::Viewport{0.0f, 0.0f, static_cast<float>(record.size.x),
                                                static_cast<float>(record.size.y), 0.0f, 1.0f});
        commands.SetScissor(graphics::ScissorRect{0, 0, static_cast<uint32>(record.size.x),
                                                  static_cast<uint32>(record.size.y)});
        MotionBlurTileScatterConstants constants = record.constants;
        constants.scatterTileCount.z = longest;
        if (!pass.SetParameters(*record.map, record.parameters).IsOk() ||
            !commands.SetDrawConstants(graphics::DrawConstantBytes(constants)).IsOk()) {
            if (platform::AtomicFetchAdd(record.failures, 1u) == 0) {
                Log::Error(LogRenderer, "Renderer motion blur tile scatter could not bind its "
                                        "resources; long motion blur is cut off at tile borders");
            }

            return;
        }

        commands.SetIndexBuffer(pass.Buffer(record.indices), graphics::IndexFormat::UInt16, 0);
        commands.DrawIndexed(post_pass::InstanceIndexCount, record.instanceCount);
    }
}

// 타일 그리기 파이프라인이다. longest면 가장 긴 움직임이 이기고 긴 쪽 채널만 쓴다.
Result<graphics::PipelineHandle> FindTileScatterPipeline(PipelineCache& cache, ShaderSet& shaders,
                                                         const MotionBlurShaders& opened,
                                                         bool longest) noexcept {
    GraphicsPipelineRequest request;
    request.set = &shaders;
    request.vertexEntry = opened.tileScatterVertexEntry;
    request.pixelEntry = opened.tileScatter.entry;
    request.state.topology = graphics::PrimitiveTopology::TriangleList;
    request.state.colorTargetCount = 1;
    request.state.colorFormats[0] = MotionBlurFormat;
    request.state.depthFormat = MotionBlurScatterDepthFormat;
    request.state.depthStencil = DepthReadWrite();
    request.state.depthStencil.depthCompare =
        longest ? graphics::CompareFunction::Greater : graphics::CompareFunction::Less;
    graphics::ColorTargetBlend blend = OpaqueBlend();
    if (longest) {
        blend.writeMask = graphics::ColorWriteMask::Blue | graphics::ColorWriteMask::Alpha;
    }

    SetBlend(request.state, blend);
    request.state.raster.cullMode = graphics::CullMode::None;
    request.state.drawConstantBytes = sizeof(MotionBlurTileScatterConstants);
    auto pipeline = cache.FindOrCreate(request);
    if (!pipeline) {
        Log::Error(LogRenderer,
                   "Renderer motion blur tile scatter pipeline could not be created: {Error}",
                   ErrorCodeName(pipeline.Error()));
    }

    return pipeline;
}

// 타일마다 움직임이 덮는 사각형을 그려 범위 0을 넓힌다.
Result<GraphTexture> AddTileScatterPass(RenderGraph& graph, PipelineCache& cache,
                                        ShaderSet& shaders, const MotionBlurShaders& opened,
                                        const MotionBlurPlan& plan, GraphTexture range0) noexcept {
    using ResultType = Result<GraphTexture>;
    TileScatterRecord record;
    for (uint32 index = 0; index < 2; ++index) {
        auto pipeline = FindTileScatterPipeline(cache, shaders, opened, index == 1);
        if (!pipeline) {
            return ResultType::Failure(pipeline.Error());
        }

        record.pipelines[index] = pipeline.Value();
    }

    graphics::TextureDesc colorDesc;
    colorDesc.width = static_cast<uint32>(plan.tileCount.x);
    colorDesc.height = static_cast<uint32>(plan.tileCount.y);
    colorDesc.format = MotionBlurFormat;
    colorDesc.usage = graphics::TextureUsage::RenderTarget;
    graphics::TextureDesc depthDesc = colorDesc;
    depthDesc.format = MotionBlurScatterDepthFormat;
    depthDesc.usage = graphics::TextureUsage::DepthStencil;
    auto target = graph.CreateTexture(colorDesc, "MotionBlurScatterRange0");
    auto depth = graph.CreateTexture(depthDesc, "MotionBlurScatterDepth");
    auto indices = post_pass::CreateQuadIndexBuffer(graph, "MotionBlurScatterIndices");
    auto failures = graph.Arena().TryNew<uint32>(0u);
    auto* parameters = graph.AllocateParameters<MotionBlurTileScatterParameters>();
    if (!target || !depth || !indices || !failures || parameters == nullptr) {
        return ResultType::Failure(!target     ? target.Error()
                                   : !depth    ? depth.Error()
                                   : !indices  ? indices.Error()
                                   : !failures ? failures.Error()
                                               : ErrorCode::OutOfMemory);
    }

    parameters->motionBlurScatterRange.texture = range0;
    const uint32 tiles = static_cast<uint32>(plan.tileCount.x * plan.tileCount.y);
    record.map = opened.tileScatter.map.Get();
    record.parameters = parameters;
    record.constants.scatterTileCount = {plan.tileCount.x, plan.tileCount.y, 0, 0};
    record.constants.scatterScale = {plan.tileVelocityScale, 0.0f, 0.0f, 0.0f};
    record.indices = indices.Value();
    record.instanceCount = (tiles + post_pass::QuadsPerInstance - 1) / post_pass::QuadsPerInstance;
    record.size = plan.tileCount;
    record.failures = failures.Value();

    GraphPassAccesses accesses(graph);
    GraphColorTarget colorTarget;
    colorTarget.texture = target.Value();
    GraphDepthTarget depthTarget;
    depthTarget.texture = depth.Value();
    depthTarget.clearDepth = 1.0f;
    accesses.ColorTarget(colorTarget)
        .DepthTarget(depthTarget)
        .Buffer(indices.Value(), graphics::ResourceAccess::VertexOrIndex);
    if (auto collected = CollectGraphPassAccesses(
            accesses, GraphPassKind::Raster,
            shader::ShaderParameterLayoutOf<MotionBlurTileScatterParameters>(), parameters,
            opened.tileScatter.map.Get());
        !collected) {
        return ResultType::Failure(collected.Error());
    }

    auto added = graph.AddPass(
        MotionBlurTileScatterPassName, GraphPassKind::Raster, GraphPassFlags::None, accesses,
        [record](GraphPassContext& pass) noexcept { ExecuteTileScatter(pass, record); });
    return added ? ResultType::Success(target.Value()) : ResultType::Failure(added.Error());
}

// 흐리는 pass 하나다. color는 inputs의 장면 색이거나 앞 필터의 결과다.
Result<GraphTexture> AddFilterPass(RenderGraph& graph, PipelineCache& cache, ShaderSet& shaders,
                                   const MotionBlurShaders& opened, const MotionBlurInputs& inputs,
                                   GraphTexture flat, const MotionBlurTiles& tiles) noexcept {
    using ResultType = Result<GraphTexture>;
    const MotionBlurPlan& plan = *inputs.plan;
    // 뒤 사슬이 이 텍스처에 그릴 수 있다(AfterMotionBlur 반투명 합성).
    auto target =
        CreateTarget(graph, true, plan.colorSize, MotionBlurFormat, "MotionBlurColor", true);
    auto* parameters = graph.AllocateParameters<MotionBlurFilterParameters>();
    if (!target || parameters == nullptr) {
        return ResultType::Failure(!target ? target.Error() : ErrorCode::OutOfMemory);
    }

    parameters->motionBlurFilterColor.texture = inputs.sceneColor;
    parameters->motionBlurFilterColor.sampler = BilinearSampler(graphics::AddressMode::Clamp);
    parameters->motionBlurFilterFlat.texture = flat;
    parameters->motionBlurFilterRange0.texture = tiles.range0;
    parameters->motionBlurFilterRange1.texture = tiles.range1;
    parameters->motionBlurFilterTarget.view = target.Value().write;
    MotionBlurFilterConstants constants{};
    constants.filterRect = {inputs.colorRectMin.x, inputs.colorRectMin.y, plan.colorSize.x,
                            plan.colorSize.y};
    constants.filterExtent = {1.0f / static_cast<float>(inputs.colorExtent.x),
                              1.0f / static_cast<float>(inputs.colorExtent.y),
                              static_cast<float>(plan.velocitySize.x),
                              static_cast<float>(plan.velocitySize.y)};
    constants.filterTiles = {plan.tileCount.x, plan.tileCount.y, plan.maxSampleCount,
                             plan.halfResGather ? 1 : 0};
    constants.filterOptions = {plan.colorTileToVelocityTile, inputs.propagateAlpha ? 1.0f : 0.0f,
                               0.0f, 0.0f};
    const PostShaderPass& pass = opened.filter[MotionBlurDirectionsPermutation(plan.directions)];
    if (auto added = AddComputeParametersPass(
            graph, cache, shaders, pass.entry, *pass.map, MotionFilterBindingNames(), parameters,
            &constants, GroupsOf(plan.colorSize), MotionBlurFilterPassName, "motion blur filter");
        !added) {
        return ResultType::Failure(added.Error());
    }

    return ResultType::Success(target.Value().texture);
}

} // namespace

Result<void> OpenMotionBlur(Allocator& allocator, ShaderSet& shaders,
                            MotionBlurShaders& out) noexcept {
    MotionBlurShaders opened;
    auto flatten = OpenPass(allocator, shaders, MotionBlurFlattenComputeType, 0,
                            shader::ShaderParameterLayoutOf<MotionBlurFlattenParameters>(),
                            FlattenBindingNames());
    if (!flatten) {
        return Result<void>::Failure(flatten.Error());
    }

    opened.flatten = Move(flatten.Value());
    if (auto reduce = OpenPasses(allocator, shaders, MotionBlurTileReduceComputeType,
                                 shader::ShaderParameterLayoutOf<MotionBlurTileReduceParameters>(),
                                 TileReduceBindingNames(), opened.tileReduce);
        !reduce) {
        return reduce;
    }

    if (auto gather = OpenPasses(allocator, shaders, MotionBlurTileGatherComputeType,
                                 shader::ShaderParameterLayoutOf<MotionBlurTileGatherParameters>(),
                                 TileGatherBindingNames(), opened.tileGather);
        !gather) {
        return gather;
    }

    auto vertex =
        shaders.FindEntry(MotionBlurTileScatterVertexType.hash, shader::NoVertexInputType, 0);
    if (!vertex) {
        return Result<void>::Failure(vertex.Error());
    }

    opened.tileScatterVertexEntry = vertex.Value();
    auto scatter = OpenPass(allocator, shaders, MotionBlurTileScatterPixelType, 0,
                            shader::ShaderParameterLayoutOf<MotionBlurTileScatterParameters>(),
                            graphics::PipelineBindingNames(), vertex.Value());
    if (!scatter) {
        return Result<void>::Failure(scatter.Error());
    }

    opened.tileScatter = Move(scatter.Value());
    if (auto filter = OpenPasses(allocator, shaders, MotionBlurFilterComputeType,
                                 shader::ShaderParameterLayoutOf<MotionBlurFilterParameters>(),
                                 MotionFilterBindingNames(), opened.filter);
        !filter) {
        return filter;
    }

    out = Move(opened);
    return Result<void>::Success();
}

Result<GraphTexture> AddMotionBlurFlattenPass(RenderGraph& graph, PipelineCache& cache,
                                              ShaderSet& shaders, const MotionBlurShaders& opened,
                                              const MotionBlurInputs& inputs) noexcept {
    using ResultType = Result<GraphTexture>;
    if (!opened.IsOpen() || inputs.plan == nullptr || !ValidPlan(*inputs.plan) ||
        inputs.sceneDepth.IsNull() || inputs.velocity.IsNull() || inputs.viewRectMin.x < 0 ||
        inputs.viewRectMin.y < 0 ||
        (!inputs.lensDistortionLut.IsNull() &&
         (inputs.lensDistortionLutSize.x <= 0 || inputs.lensDistortionLutSize.y <= 0))) {
        return ResultType::Failure(ErrorCode::InvalidArgument);
    }

    const MotionBlurPlan& plan = *inputs.plan;
    auto target =
        CreateTarget(graph, true, plan.velocitySize, MotionBlurFormat, "MotionBlurVelocityFlat");
    auto* parameters = graph.AllocateParameters<MotionBlurFlattenParameters>();
    if (!target || parameters == nullptr) {
        return ResultType::Failure(!target ? target.Error() : ErrorCode::OutOfMemory);
    }

    parameters->motionBlurSceneDepth.texture = inputs.sceneDepth;
    parameters->motionBlurSceneVelocity.texture = inputs.velocity;
    const bool distorted = !inputs.lensDistortionLut.IsNull();
    parameters->motionBlurLensLut.texture = inputs.lensDistortionLut;
    if (!distorted) {
        auto unused = AddEmptyTexture(graph, 1, LensDistortionLutFormat, "MotionBlurUnusedLut");
        if (!unused) {
            return ResultType::Failure(unused.Error());
        }

        parameters->motionBlurLensLut.texture = unused.Value();
    }

    parameters->motionBlurFlatTarget.view = target.Value().write;
    MotionBlurFlattenConstants constants{};
    constants.flattenRect = {inputs.viewRectMin.x, inputs.viewRectMin.y, plan.velocitySize.x,
                             plan.velocitySize.y};
    constants.flattenDepth = {inputs.depthTransform.x, inputs.depthTransform.y,
                              inputs.depthTransform.z, inputs.depthTransform.w};
    constants.flattenScale = {plan.velocityScale.x, plan.velocityScale.y, plan.velocityMax, 0.0f};
    // 직교 투영의 깊이 변환에는 1 ÷ 깊이 항(z)이 없다.
    constants.flattenOptions = {inputs.depthTransform.z == 0.0f ? 1 : 0,
                                plan.cameraMotionBlur ? 0 : 1,
                                distorted ? inputs.lensDistortionLutSize.x : 0,
                                distorted ? inputs.lensDistortionLutSize.y : 0};
    constants.flattenClipToPrevClip = ToShaderMatrix(inputs.clipToPrevClip);
    if (auto added = AddComputeParametersPass(graph, cache, shaders, opened.flatten.entry,
                                              *opened.flatten.map, FlattenBindingNames(),
                                              parameters, &constants, GroupsOf(plan.velocitySize),
                                              MotionBlurFlattenPassName, "motion blur flatten");
        !added) {
        return ResultType::Failure(added.Error());
    }

    return ResultType::Success(target.Value().texture);
}

Result<MotionBlurTiles> AddMotionBlurTileReducePass(RenderGraph& graph, PipelineCache& cache,
                                                    ShaderSet& shaders,
                                                    const MotionBlurShaders& opened,
                                                    const MotionBlurPlan& plan,
                                                    GraphTexture flat) noexcept {
    using ResultType = Result<MotionBlurTiles>;
    if (!opened.IsOpen() || !ValidPlan(plan) || flat.IsNull()) {
        return ResultType::Failure(ErrorCode::InvalidArgument);
    }

    auto targets = CreateTiles(graph, plan, "MotionBlurTileRange0", "MotionBlurTileRange1");
    auto* parameters = graph.AllocateParameters<MotionBlurTileReduceParameters>();
    if (!targets || parameters == nullptr) {
        return ResultType::Failure(!targets ? targets.Error() : ErrorCode::OutOfMemory);
    }

    parameters->motionBlurReduceFlat.texture = flat;
    parameters->motionBlurReduceTarget0.view = targets.Value().range0.write;
    parameters->motionBlurReduceTarget1.view = targets.Value().range1.write;
    MotionBlurTileReduceConstants constants{};
    constants.reduceSizes = {plan.velocitySize.x, plan.velocitySize.y, plan.tileCount.x,
                             plan.tileCount.y};
    const PostShaderPass& pass =
        opened.tileReduce[MotionBlurDirectionsPermutation(plan.directions)];
    if (auto added = AddComputeParametersPass(
            graph, cache, shaders, pass.entry, *pass.map, TileReduceBindingNames(), parameters,
            &constants, GroupsOf(plan.tileCount), MotionBlurTileReducePassName,
            "motion blur tile reduce");
        !added) {
        return ResultType::Failure(added.Error());
    }

    return ResultType::Success(targets.Value().Tiles());
}

Result<MotionBlurTiles> AddMotionBlurTileSpreadPasses(RenderGraph& graph, PipelineCache& cache,
                                                      ShaderSet& shaders,
                                                      const MotionBlurShaders& opened,
                                                      const MotionBlurPlan& plan,
                                                      const MotionBlurTiles& tiles) noexcept {
    using ResultType = Result<MotionBlurTiles>;
    if (!opened.IsOpen() || !ValidPlan(plan) || !ValidTiles(plan, tiles)) {
        return ResultType::Failure(ErrorCode::InvalidArgument);
    }

    if (!plan.scatter) {
        return AddTileGatherPass(graph, cache, shaders, opened, plan, tiles, tiles.range0);
    }

    auto scattered = AddTileScatterPass(graph, cache, shaders, opened, plan, tiles.range0);
    if (!scattered) {
        return ResultType::Failure(scattered.Error());
    }

    MotionBlurTiles spread;
    spread.range0 = scattered.Value();
    if (HasSecondRange(plan)) {
        // 그리기는 둘째 방향을 넓히지 않는다. 그린 결과를 가운데로 놓고 이웃과 합쳐 둘째 방향만
        // 쓴다.
        auto gathered =
            AddTileGatherPass(graph, cache, shaders, opened, plan, tiles, scattered.Value());
        if (!gathered) {
            return gathered;
        }

        spread.range1 = gathered.Value().range1;
    }

    return ResultType::Success(spread);
}

Result<GraphTexture> AddMotionBlurFilterPasses(RenderGraph& graph, PipelineCache& cache,
                                               ShaderSet& shaders, const MotionBlurShaders& opened,
                                               const MotionBlurInputs& inputs, GraphTexture flat,
                                               const MotionBlurTiles& tiles) noexcept {
    using ResultType = Result<GraphTexture>;
    if (!opened.IsOpen() || !ValidColor(inputs) || flat.IsNull() ||
        !ValidTiles(*inputs.plan, tiles)) {
        return ResultType::Failure(ErrorCode::InvalidArgument);
    }

    auto blurred = AddFilterPass(graph, cache, shaders, opened, inputs, flat, tiles);
    if (!blurred || !inputs.plan->separable) {
        return blurred;
    }

    MotionBlurInputs second = inputs;
    second.sceneColor = blurred.Value();
    second.colorExtent = inputs.plan->colorSize;
    second.colorRectMin = IntVec2(0, 0);
    return AddFilterPass(graph, cache, shaders, opened, second, flat, tiles);
}

Result<GraphTexture> AddMotionBlurPasses(RenderGraph& graph, PipelineCache& cache,
                                         ShaderSet& shaders, const MotionBlurShaders& opened,
                                         const MotionBlurInputs& inputs) noexcept {
    using ResultType = Result<GraphTexture>;
    auto flat = AddMotionBlurFlattenPass(graph, cache, shaders, opened, inputs);
    if (!flat) {
        return flat;
    }

    auto tiles =
        AddMotionBlurTileReducePass(graph, cache, shaders, opened, *inputs.plan, flat.Value());
    if (!tiles) {
        return ResultType::Failure(tiles.Error());
    }

    auto spread =
        AddMotionBlurTileSpreadPasses(graph, cache, shaders, opened, *inputs.plan, tiles.Value());
    if (!spread) {
        return ResultType::Failure(spread.Error());
    }

    return AddMotionBlurFilterPasses(graph, cache, shaders, opened, inputs, flat.Value(),
                                     spread.Value());
}

} // namespace rocks::render

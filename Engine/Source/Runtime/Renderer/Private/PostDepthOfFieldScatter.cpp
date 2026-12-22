#include <Renderer/PostDepthOfFieldScatter.h>

#include "ComputeParametersPass.h"
#include "PostDepthOfFieldPass.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Graphics/PipelineState.h>
#include <GraphicsTypes/IndexFormat.h>
#include <RenderBase/PipelineStatePresets.h>
#include <Renderer/RendererLog.h>
#include <RendererShaders/DepthOfFieldShaderParameters.h>
#include <RendererShaders/DepthOfFieldShaderParameters.shaderparams.h>

// DOF 밝은 점 흩뿌리기 pass(Docs/Design/Renderer 51.5.8절 PP2c)다.
namespace rocks::render {

namespace {

using depth_of_field::BilinearSampler;
using depth_of_field::CreateMipView;
using depth_of_field::GroupsOf;
using depth_of_field::OpenPass;
using depth_of_field::OpenPasses;

TraceScopeName DepthOfFieldScatterSelectPassName("Renderer.DepthOfFieldScatterSelect");
TraceScopeName DepthOfFieldScatterPackPassName("Renderer.DepthOfFieldScatterPack");
TraceScopeName DepthOfFieldScatterPassName("Renderer.DepthOfFieldScatter");

constexpr uint32 ScatterLayerCount = 2;
// 화면에서 흩뿌릴 수 있는 묶음(2 × 2 픽셀)의 비율 단위다.
constexpr float GroupsPerPixel = 0.25f;
// instance 하나가 그리는 사각형 16개의 정점·index 수다.
constexpr uint32 QuadVertexCount = 4;
constexpr uint32 QuadIndexCount = 6;
constexpr uint32 InstanceIndexCount = QuadIndexCount * DepthOfFieldScatterGroupsPerInstance;

graphics::PipelineBindingNames SelectBindingNames() noexcept {
    graphics::PipelineBindingNames names;
    names.writableTextures[0] = "dofSelectColorTarget";
    names.writableTextures[1] = "dofSelectCocTarget";
    names.writableBuffers[0] = "dofSelectList";
    return names;
}

graphics::PipelineBindingNames PackBindingNames() noexcept {
    graphics::PipelineBindingNames names;
    names.writableBuffers[0] = "dofPackList";
    names.writableBuffers[1] = "dofPackArguments";
    return names;
}

graphics::PipelineBindingNames ScatterBindingNames() noexcept {
    graphics::PipelineBindingNames names;
    names.bufferViews[0] = "dofScatterList";
    return names;
}

uint64 MaxListElements(const graphics::Device& device) noexcept {
    const graphics::DeviceLimits& limits = device.Caps().limits;
    const uint64 bytes = math::Min(limits.storageBufferBytes, limits.bufferBytes);
    return math::Min(uint64{limits.texelBufferElements}, bytes / DepthOfFieldScatterElementBytes);
}

struct ScatterBuffers {
    DepthOfFieldScatterList list;
    GraphBufferView entriesWrite;
    GraphBufferView argumentsWrite;
};

Result<ScatterBuffers> CreateBuffers(RenderGraph& graph,
                                     const DepthOfFieldScatterLayout& layout) noexcept {
    using ResultType = Result<ScatterBuffers>;
    graphics::BufferDesc entriesDesc;
    entriesDesc.size = uint64{layout.elementCount} * DepthOfFieldScatterElementBytes;
    entriesDesc.usage = graphics::BufferUsage::ShaderRead | graphics::BufferUsage::ShaderWrite |
                        graphics::BufferUsage::Raw;
    graphics::BufferDesc argumentsDesc;
    argumentsDesc.size = ScatterLayerCount * sizeof(graphics::DrawIndexedIndirectArguments);
    argumentsDesc.usage = graphics::BufferUsage::ShaderRead | graphics::BufferUsage::ShaderWrite |
                          graphics::BufferUsage::Indirect;
    auto entries = graph.CreateBuffer(entriesDesc, "DepthOfFieldScatterList");
    auto arguments = graph.CreateBuffer(argumentsDesc, "DepthOfFieldScatterArguments");
    if (!entries || !arguments) {
        return ResultType::Failure(!entries ? entries.Error() : arguments.Error());
    }

    // 고르기가 세기 시작할 0이다. 나머지는 쓴 만큼만 읽는다.
    const uint32 header[DepthOfFieldScatterElementBytes / sizeof(uint32)] = {};
    if (auto uploaded = graph.UploadBuffer(
            entries.Value(),
            Span<const uint8>(reinterpret_cast<const uint8*>(header), sizeof(header)));
        !uploaded) {
        return ResultType::Failure(uploaded.Error());
    }

    graphics::BufferViewDesc writeDesc;
    writeDesc.kind = graphics::BufferViewKind::Raw;
    writeDesc.access = graphics::ViewAccess::ReadWrite;
    graphics::BufferViewDesc readDesc;
    readDesc.format = graphics::PixelFormat::RGBA32Float;
    graphics::BufferViewDesc argumentsViewDesc;
    argumentsViewDesc.format = graphics::PixelFormat::R32Uint;
    argumentsViewDesc.access = graphics::ViewAccess::ReadWrite;
    auto entriesWrite = graph.CreateBufferView(entries.Value(), writeDesc);
    auto entriesRead = graph.CreateBufferView(entries.Value(), readDesc);
    auto argumentsWrite = graph.CreateBufferView(arguments.Value(), argumentsViewDesc);
    if (!entriesWrite || !entriesRead || !argumentsWrite) {
        return ResultType::Failure(!entriesWrite  ? entriesWrite.Error()
                                   : !entriesRead ? entriesRead.Error()
                                                  : argumentsWrite.Error());
    }

    ScatterBuffers buffers;
    buffers.list.layout = layout;
    buffers.list.entries = entries.Value();
    buffers.list.entriesRead = entriesRead.Value();
    buffers.list.arguments = arguments.Value();
    buffers.entriesWrite = entriesWrite.Value();
    buffers.argumentsWrite = argumentsWrite.Value();
    return ResultType::Success(buffers);
}

// 사각형 16개의 index다. 사각형의 정점은 (왼쪽 위, 오른쪽 위, 왼쪽 아래, 오른쪽 아래)다.
Result<GraphBuffer> CreateIndexBuffer(RenderGraph& graph) noexcept {
    using ResultType = Result<GraphBuffer>;
    constexpr uint16 Corners[QuadIndexCount] = {0, 1, 2, 2, 1, 3};
    uint16 indices[InstanceIndexCount] = {};
    for (uint32 index = 0; index < InstanceIndexCount; ++index) {
        const uint32 quad = index / QuadIndexCount;
        indices[index] =
            static_cast<uint16>(quad * QuadVertexCount + Corners[index % QuadIndexCount]);
    }

    graphics::BufferDesc desc;
    desc.size = sizeof(indices);
    desc.usage = graphics::BufferUsage::Index;
    auto buffer = graph.CreateBuffer(desc, "DepthOfFieldScatterIndices");
    if (!buffer) {
        return buffer;
    }

    if (auto uploaded = graph.UploadBuffer(
            buffer.Value(),
            Span<const uint8>(reinterpret_cast<const uint8*>(indices), sizeof(indices)));
        !uploaded) {
        return ResultType::Failure(uploaded.Error());
    }

    return buffer;
}

// pass 람다가 값으로 잡는 그리기 기록이다.
struct ScatterRecord {
    graphics::PipelineHandle pipeline;
    const ShaderResourceMap* map = nullptr;
    const DepthOfFieldScatterParameters* parameters = nullptr;
    DepthOfFieldScatterConstants constants{};
    GraphBuffer indices;
    GraphBuffer arguments;
    uint64 argumentsOffset = 0;
    IntVec2 size;
    uint32* failures = nullptr;
};

void ExecuteScatter(GraphPassContext& pass, const ScatterRecord& record) noexcept {
    graphics::CommandContext& commands = pass.Commands();
    commands.SetPipeline(record.pipeline);
    commands.SetViewport(graphics::Viewport{0.0f, 0.0f, static_cast<float>(record.size.x),
                                            static_cast<float>(record.size.y), 0.0f, 1.0f});
    commands.SetScissor(graphics::ScissorRect{0, 0, static_cast<uint32>(record.size.x),
                                              static_cast<uint32>(record.size.y)});
    if (!pass.SetParameters(*record.map, record.parameters).IsOk() ||
        !commands.SetDrawConstants(graphics::DrawConstantBytes(record.constants)).IsOk()) {
        if (platform::AtomicFetchAdd(record.failures, 1u) == 0) {
            Log::Error(LogRenderer, "Renderer depth of field scatter could not bind its resources; "
                                    "bright out of focus points are missing");
        }

        return;
    }

    commands.SetIndexBuffer(pass.Buffer(record.indices), graphics::IndexFormat::UInt16, 0);
    commands.DrawIndexedIndirect(pass.Buffer(record.arguments), record.argumentsOffset);
}

// 층 하나에 그린다.
struct ScatterLayer {
    bool foreground = false;
    GraphTexture target;
    // null이면 가림을 비교하지 않는다.
    GraphTexture occlusion;
};

// layer의 그리기 상수다.
DepthOfFieldScatterConstants MakeScatterConstants(const DepthOfFieldScatterInputs& inputs,
                                                  const ScatterLayer& layer, bool shaped) noexcept {
    const DepthOfFieldPlan& plan = *inputs.plan;
    const DepthOfFieldBokehModel& bokeh = *inputs.bokeh;
    const DepthOfFieldPetzvalModel& petzval = plan.petzval;
    const DepthOfFieldVignetteModel& vignette = plan.vignette;
    const DepthOfFieldScatterLayout& layout = inputs.list.layout;
    const auto flag = [&vignette](uint32 index) noexcept {
        const DepthOfFieldVignetteModel::Flag& from = vignette.flags[index];
        return shader::ShaderFloat4{from.direction[0], from.direction[1], from.limit, from.rise};
    };
    DepthOfFieldScatterConstants constants{};
    // 원으로 그리는 판은 외접원이 CoC 원 자신이다.
    constants.scatterView = {1.0f / static_cast<float>(plan.gatherSize.x),
                             1.0f / static_cast<float>(plan.gatherSize.y), plan.EncodedToGather(),
                             shaped ? bokeh.radiusToCircumscribed : 1.0f};
    constants.scatterShape = {bokeh.squeeze, 1.0f / bokeh.squeeze, layer.foreground ? -1.0f : 1.0f,
                              petzval.boxRadius};
    constants.scatterFirstGroup = layer.foreground ? layout.foregroundBase : layout.backgroundBase;
    constants.scatterBarrelRadius = vignette.barrelRadius;
    constants.scatterAperture = {vignette.apertureBase, vignette.apertureSlope};
    constants.scatterPetzval = {petzval.strength, petzval.falloff, petzval.boxExtents[0],
                                petzval.boxExtents[1]};
    constants.scatterBarrel = {vignette.slope[0] * vignette.barrelLength,
                               vignette.slope[1] * vignette.barrelLength, vignette.slope[0],
                               vignette.slope[1]};
    constants.scatterFlag0 = flag(0);
    constants.scatterFlag1 = flag(1);
    constants.scatterFlag2 = flag(2);
    return constants;
}

Result<void> AddScatterPass(RenderGraph& graph, PipelineCache& cache, ShaderSet& shaders,
                            const DepthOfFieldShaders& opened,
                            const DepthOfFieldScatterInputs& inputs, GraphBuffer indices,
                            const ScatterLayer& layer) noexcept {
    const DepthOfFieldPlan& plan = *inputs.plan;
    const bool shaped = plan.scatterBokeh && !inputs.luts.edgeFactor.IsNull();
    const uint32 permutation =
        DepthOfFieldScatterPermutation(plan.scatterLens, shaped, !layer.occlusion.IsNull());
    const DepthOfFieldShaders::Pass& pixelPass = opened.scatter[permutation];
    GraphicsPipelineRequest request;
    request.set = &shaders;
    request.vertexEntry =
        opened.scatterVertexEntries[DepthOfFieldScatterVertexPermutation(permutation)];
    request.pixelEntry = pixelPass.entry;
    request.state.topology = graphics::PrimitiveTopology::TriangleList;
    request.state.colorTargetCount = 1;
    request.state.colorFormats[0] = DepthOfFieldColorFormat;
    SetBlend(request.state, AdditiveBlend());
    request.state.raster.cullMode = graphics::CullMode::None;
    request.state.drawConstantBytes = sizeof(DepthOfFieldScatterConstants);
    request.state.bindings = ScatterBindingNames();
    auto pipeline = cache.FindOrCreate(request);
    if (!pipeline) {
        Log::Error(LogRenderer,
                   "Renderer depth of field scatter pipeline could not be created: {Error}",
                   ErrorCodeName(pipeline.Error()));
        return Result<void>::Failure(pipeline.Error());
    }

    auto failures = graph.Arena().TryNew<uint32>(0u);
    auto* parameters = graph.AllocateParameters<DepthOfFieldScatterParameters>();
    if (!failures || parameters == nullptr) {
        return Result<void>::Failure(!failures ? failures.Error() : ErrorCode::OutOfMemory);
    }

    parameters->dofScatterList.view = inputs.list.entriesRead;
    if (shaped) {
        parameters->dofScatterBokehLut.texture = inputs.luts.edgeFactor;
        parameters->dofScatterBokehLut.sampler = BilinearSampler(graphics::AddressMode::Wrap);
    }

    parameters->dofScatterOcclusion.texture = layer.occlusion;
    ScatterRecord record;
    record.pipeline = pipeline.Value();
    record.map = pixelPass.map.Get();
    record.parameters = parameters;
    record.constants = MakeScatterConstants(inputs, layer, shaped);
    record.indices = indices;
    record.arguments = inputs.list.arguments;
    record.argumentsOffset = layer.foreground ? 0 : sizeof(graphics::DrawIndexedIndirectArguments);
    record.size = plan.gatherSize;
    record.failures = failures.Value();

    GraphPassAccesses accesses(graph);
    GraphColorTarget color;
    color.texture = layer.target;
    color.load = GraphLoadAction::Load;
    accesses.ColorTarget(color)
        .Buffer(indices, graphics::ResourceAccess::VertexOrIndex)
        .Buffer(inputs.list.arguments, graphics::ResourceAccess::IndirectArgs);
    if (auto collected = CollectGraphPassAccesses(
            accesses, GraphPassKind::Raster,
            shader::ShaderParameterLayoutOf<DepthOfFieldScatterParameters>(), parameters,
            pixelPass.map.Get());
        !collected) {
        return collected;
    }

    auto added = graph.AddPass(
        DepthOfFieldScatterPassName, GraphPassKind::Raster, GraphPassFlags::None, accesses,
        [record](GraphPassContext& pass) noexcept { ExecuteScatter(pass, record); });
    return added ? Result<void>::Success() : Result<void>::Failure(added.Error());
}

} // namespace

namespace depth_of_field {

Result<void> OpenScatter(Allocator& allocator, ShaderSet& shaders,
                         DepthOfFieldShaders& out) noexcept {
    if (auto select =
            OpenPasses(allocator, shaders, DepthOfFieldScatterSelectComputeType,
                       shader::ShaderParameterLayoutOf<DepthOfFieldScatterSelectParameters>(),
                       SelectBindingNames(), out.scatterSelect);
        !select) {
        return select;
    }

    auto pack = OpenPass(allocator, shaders, DepthOfFieldScatterPackComputeType, 0,
                         shader::ShaderParameterLayoutOf<DepthOfFieldScatterPackParameters>(),
                         PackBindingNames());
    if (!pack) {
        return Result<void>::Failure(pack.Error());
    }

    out.scatterPack = Move(pack.Value());
    for (uint32 permutation = 0; permutation < DepthOfFieldScatterVertexPermutationCount;
         ++permutation) {
        auto vertex = shaders.FindEntry(DepthOfFieldScatterVertexType.hash,
                                        shader::NoVertexInputType, permutation);
        if (!vertex) {
            return Result<void>::Failure(vertex.Error());
        }

        out.scatterVertexEntries[permutation] = vertex.Value();
    }

    for (uint32 permutation = 0; permutation < DepthOfFieldScatterPermutationCount; ++permutation) {
        auto pixel = OpenPass(
            allocator, shaders, DepthOfFieldScatterPixelType, permutation,
            shader::ShaderParameterLayoutOf<DepthOfFieldScatterParameters>(), ScatterBindingNames(),
            out.scatterVertexEntries[DepthOfFieldScatterVertexPermutation(permutation)]);
        if (!pixel) {
            return Result<void>::Failure(pixel.Error());
        }

        out.scatter[permutation] = Move(pixel.Value());
    }

    return Result<void>::Success();
}

} // namespace depth_of_field

DepthOfFieldScatterLayout MakeDepthOfFieldScatterLayout(const DepthOfFieldPlan& plan,
                                                        float maxSpriteRatio,
                                                        uint64 maxElements) noexcept {
    DepthOfFieldScatterLayout layout;
    const uint32 layers = (plan.scatterForeground ? 1u : 0u) + (plan.scatterBackground ? 1u : 0u);
    if (layers == 0 || maxElements == 0) {
        return layout;
    }

    const float pixels =
        static_cast<float>(plan.preprocessSize.x) * static_cast<float>(plan.preprocessSize.y);
    const float wanted = math::Clamp(maxSpriteRatio, 0.0f, 1.0f) * GroupsPerPixel * pixels -
                         static_cast<float>(MinDepthOfFieldScatterGroups);
    uint32 groups =
        static_cast<uint32>(math::Max(wanted, static_cast<float>(MinDepthOfFieldScatterGroups)));
    // 마지막 instance의 빈 자리까지 있어야 한다.
    constexpr uint32 PerInstance = DepthOfFieldScatterGroupsPerInstance;
    uint32 capacity = (groups + PerInstance - 1) / PerInstance * PerInstance;
    const uint64 affordable = (maxElements - 1) /
                              (uint64{layers} * DepthOfFieldScatterGroupStride * PerInstance) *
                              PerInstance;
    if (capacity > affordable) {
        capacity = static_cast<uint32>(affordable);
        groups = math::Min(groups, capacity);
    }

    layout.foregroundGroups = plan.scatterForeground ? groups : 0;
    layout.backgroundGroups = plan.scatterBackground ? groups : 0;
    layout.backgroundBase = plan.scatterForeground ? capacity : 0;
    layout.elementCount = 1 + layers * capacity * DepthOfFieldScatterGroupStride;
    return layout;
}

Result<DepthOfFieldScatterSelection> AddDepthOfFieldScatterSelectPasses(
    RenderGraph& graph, const graphics::Device& device, PipelineCache& cache, ShaderSet& shaders,
    const DepthOfFieldShaders& opened, const DepthOfFieldScatterSelectInputs& inputs) noexcept {
    using ResultType = Result<DepthOfFieldScatterSelection>;
    if (!opened.IsOpen() || inputs.plan == nullptr || inputs.settings == nullptr ||
        inputs.bokeh == nullptr || !inputs.plan->enabled ||
        (!inputs.plan->scatterForeground && !inputs.plan->scatterBackground) ||
        inputs.preprocess.color.IsNull() || inputs.preprocess.coc.IsNull() == inputs.plan->alpha ||
        inputs.neighbors.color.IsNull() || !(inputs.preExposure > 0.0f) ||
        !(inputs.bokeh->squeeze > 0.0f)) {
        return ResultType::Failure(ErrorCode::InvalidArgument);
    }

    const DepthOfFieldPlan& plan = *inputs.plan;
    const ViewDepthOfFieldSettings& settings = *inputs.settings;
    const DepthOfFieldScatterLayout layout = MakeDepthOfFieldScatterLayout(
        plan, settings.scatterMaxSpriteRatio, MaxListElements(device));
    auto reduced = depth_of_field::CreateReduced(graph, plan);
    auto buffers = CreateBuffers(graph, layout);
    if (!reduced || !buffers) {
        return ResultType::Failure(!reduced ? reduced.Error() : buffers.Error());
    }

    auto colorWrite =
        CreateMipView(graph, reduced.Value().color, 0, graphics::ViewAccess::ReadWrite);
    auto* select = graph.AllocateParameters<DepthOfFieldScatterSelectParameters>();
    auto* pack = graph.AllocateParameters<DepthOfFieldScatterPackParameters>();
    if (!colorWrite || select == nullptr || pack == nullptr) {
        return ResultType::Failure(!colorWrite ? colorWrite.Error() : ErrorCode::OutOfMemory);
    }

    const bool hasExposure = !inputs.exposure.IsNull();
    select->dofSelectColor.texture = inputs.preprocess.color;
    select->dofSelectCoc.texture = inputs.preprocess.coc;
    select->dofSelectNeighbors.texture = inputs.neighbors.color;
    select->dofSelectExposure.texture = hasExposure ? inputs.exposure : inputs.preprocess.color;
    select->dofSelectList.view = buffers.Value().entriesWrite;
    select->dofSelectColorTarget.view = colorWrite.Value();
    if (plan.alpha) {
        auto cocWrite =
            CreateMipView(graph, reduced.Value().coc, 0, graphics::ViewAccess::ReadWrite);
        if (!cocWrite) {
            return ResultType::Failure(cocWrite.Error());
        }

        select->dofSelectCocTarget.view = cocWrite.Value();
    }

    const IntVec2 size = plan.ReducedSize();
    DepthOfFieldScatterSelectConstants constants{};
    constants.selectSizes = {plan.preprocessSize.x, plan.preprocessSize.y, size.x, size.y};
    constants.selectNeighbors = {(plan.preprocessSize.x + 1) / 2, (plan.preprocessSize.y + 1) / 2,
                                 hasExposure ? 1 : 0, 0};
    constants.selectGroups = {layout.foregroundGroups, layout.backgroundGroups,
                              layout.foregroundBase, layout.backgroundBase};
    constants.selectScale = {
        plan.EncodedToGather(),
        math::Max(settings.scatterMinCocRadius, MinDepthOfFieldScatterCocRadius),
        inputs.bokeh->squeeze / math::Pi<float>, 1.0f / inputs.preExposure};
    constants.selectLimits = {settings.scatterNeighborCompareMaxColor,
                              settings.gatherDistinctionLimit, 0.0f, 0.0f};
    const DepthOfFieldShaders::Pass& selectPass = opened.scatterSelect[plan.alpha ? 1 : 0];
    // 스레드 하나가 2 × 2 픽셀을 맡는다.
    if (auto added = AddComputeParametersPass(
            graph, cache, shaders, selectPass.entry, *selectPass.map, SelectBindingNames(), select,
            &constants, GroupsOf(IntVec2(size.x / 2, size.y / 2)),
            DepthOfFieldScatterSelectPassName, "depth of field scatter select");
        !added) {
        return ResultType::Failure(added.Error());
    }

    if (auto added = depth_of_field::AddReduceMips(graph, device, cache, shaders, opened, plan,
                                                   inputs.preprocess, reduced.Value(), 1);
        !added) {
        return ResultType::Failure(added.Error());
    }

    pack->dofPackList.view = buffers.Value().entriesWrite;
    pack->dofPackArguments.view = buffers.Value().argumentsWrite;
    DepthOfFieldScatterPackConstants packConstants{};
    packConstants.packGroups = constants.selectGroups;
    if (auto added = AddComputeParametersPass(
            graph, cache, shaders, opened.scatterPack.entry, *opened.scatterPack.map,
            PackBindingNames(), pack, &packConstants, ComputeGroupCount{1, 1, 1},
            DepthOfFieldScatterPackPassName, "depth of field scatter pack");
        !added) {
        return ResultType::Failure(added.Error());
    }

    DepthOfFieldScatterSelection selection;
    selection.reduced = reduced.Value();
    selection.list = buffers.Value().list;
    return ResultType::Success(selection);
}

Result<void> AddDepthOfFieldScatterPasses(RenderGraph& graph, PipelineCache& cache,
                                          ShaderSet& shaders, const DepthOfFieldShaders& opened,
                                          const DepthOfFieldScatterInputs& inputs) noexcept {
    if (!opened.IsOpen() || inputs.plan == nullptr || inputs.bokeh == nullptr ||
        !inputs.plan->enabled || inputs.list.IsNull() || !(inputs.bokeh->squeeze > 0.0f)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const DepthOfFieldPlan& plan = *inputs.plan;
    const bool missingLayer = (plan.scatterForeground && inputs.layers.foreground.color.IsNull()) ||
                              (plan.scatterBackground && inputs.layers.background.color.IsNull());
    if ((!plan.scatterForeground && !plan.scatterBackground) || missingLayer) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto indices = CreateIndexBuffer(graph);
    if (!indices) {
        return Result<void>::Failure(indices.Error());
    }

    if (plan.scatterForeground) {
        ScatterLayer layer;
        layer.foreground = true;
        layer.target = inputs.layers.foreground.color;
        if (auto added =
                AddScatterPass(graph, cache, shaders, opened, inputs, indices.Value(), layer);
            !added) {
            return added;
        }
    }

    if (plan.scatterBackground) {
        ScatterLayer layer;
        layer.target = inputs.layers.background.color;
        layer.occlusion = inputs.layers.backgroundOcclusion;
        return AddScatterPass(graph, cache, shaders, opened, inputs, indices.Value(), layer);
    }

    return Result<void>::Success();
}

} // namespace rocks::render

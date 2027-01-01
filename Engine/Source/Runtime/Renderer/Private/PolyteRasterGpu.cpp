#include <Renderer/PolyteRasterGpu.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Graphics/Device.h>
#include <Graphics/PipelineState.h>
#include <Platform/Atomics.h>
#include <RenderBase/ComputeDispatch.h>
#include <RenderGraph/GraphPassAccesses.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/InstanceCullingGpu.h>
#include <Renderer/PolyteCullGpu.h>
#include <Renderer/PolyteGpu.h>
#include <Renderer/RendererLog.h>
#include <Renderer/SceneGpuFrame.h>
#include <RendererShaders/PolyteShaderParameters.h>
#include <RendererShaders/PolyteShaderParameters.shaderparams.h>
#include <RendererShaders/PolyteShaderTypes.h>
#include <Shared/PolyteCullLayout.h>
#include <Shared/PolyteVisibilityLayout.h>

#include "EngineComputeDispatch.h"
#include "PostPassHelpers.h"
#include "RadiaLightingPasses.h"

namespace rocks::render {

namespace polyte_raster {

namespace layout = polyte_layout;

TraceScopeName ClearPassName("Renderer.PolyteClear");
TraceScopeName SoftwarePassName("Renderer.PolyteRasterSoftware");
TraceScopeName HardwarePassName("Renderer.PolyteRasterHardware");
TraceScopeName VoxelPassName("Renderer.PolyteRasterVoxel");

constexpr uint32 ClearGroupSide = 8;

static_assert(layout::PolyteRasterDrawOffset >= sizeof(graphics::DispatchIndirectArguments));
static_assert(layout::PolyteRasterAddedDispatchOffset >=
              layout::PolyteRasterDrawOffset + sizeof(graphics::DrawIndirectArguments));
static_assert(layout::PolyteRasterEveryDrawOffset >=
              layout::PolyteRasterAddedDispatchOffset +
                  sizeof(graphics::DispatchIndirectArguments));
static_assert(layout::PolyteRasterArgumentWords * sizeof(uint32) >=
              layout::PolyteRasterEveryVoxelDrawOffset + sizeof(graphics::DrawIndirectArguments));

graphics::PipelineBindingNames BindingNames() noexcept {
    graphics::PipelineBindingNames names;
    names.bufferViews[0] = PolyteSceneName;
    names.bufferViews[1] = PolyteViewsName;
    names.bufferViews[2] = PolytePagesName;
    names.bufferViews[3] = PolyteSectionsName;
    names.bufferViews[4] = PolyteStateReadName;
    names.bufferViews[5] = PolyteVisibleReadName;
    names.bufferViews[6] = PolyteInstanceCustomDataName;
    names.bufferViews[7] = PolyteSkinName;
    names.bufferViews[8] = PolyteAttachmentsName;
    names.writableTextures[0] = PolyteVisibilityName;
    return names;
}

// root 상수에 두 축을 16 bit씩 넣는다.
constexpr uint32 OriginAxisBits = 16;

bool IsPackable(IntVec2 origin) noexcept {
    constexpr int32 Limit = 1 << OriginAxisBits;
    return origin.x >= 0 && origin.y >= 0 && origin.x < Limit && origin.y < Limit;
}

uint32 PackOrigin(IntVec2 origin) noexcept {
    return static_cast<uint32>(origin.x) | static_cast<uint32>(origin.y) << OriginAxisBits;
}

struct HardwareRecord {
    const ShaderResourceMap* map = nullptr;
    const PolyteRasterParameters* parameters = nullptr;
    graphics::PipelineHandle pipeline;
    PolyteRasterConstants constants{};
    GraphBuffer arguments;
    // arguments 안의 자리(byte)와 오류 기록에 쓸 이름이다.
    uint32 argumentOffset = layout::PolyteRasterDrawOffset;
    const char* surfaces = "triangles";
    IntVec2 origin;
    IntVec2 size;
    uint32* failures = nullptr;
};

void ExecuteHardware(GraphPassContext& pass, const HardwareRecord& record) noexcept {
    graphics::CommandContext& commands = pass.Commands();
    commands.SetPipeline(record.pipeline);
    commands.SetViewport(post_pass::RectViewport(record.origin, record.size));
    commands.SetScissor(post_pass::RectScissor(record.origin, record.size));
    if (!pass.SetParameters(*record.map, record.parameters).IsOk() ||
        !commands.SetDrawConstants(graphics::DrawConstantBytes(record.constants)).IsOk()) {
        if (platform::AtomicFetchAdd(record.failures, 1u) == 0) {
            Log::Error(LogRenderer,
                       "Polyte hardware raster could not bind its resources; large Polyte "
                       "{Surfaces} are missing",
                       record.surfaces);
        }

        return;
    }

    commands.DrawIndirect(pass.Buffer(record.arguments), record.argumentOffset);
}

GraphDepthTarget DepthTargetOf(const PolyteRasterInputs& inputs) noexcept {
    GraphDepthTarget target;
    target.texture = inputs.depth;
    target.depthLoad = inputs.clearDepth ? GraphLoadAction::Clear : GraphLoadAction::Load;
    target.stencilLoad = target.depthLoad;
    return target;
}

// 그릴 것이 없어도 깊이는 지운다.
Result<void> AddDepthClear(RenderGraph& graph, const PolyteRasterInputs& inputs) noexcept {
    GraphPassAccesses accesses(graph);
    accesses.DepthTarget(DepthTargetOf(inputs));
    auto added = graph.AddPass(HardwarePassName, GraphPassKind::Raster, GraphPassFlags::None,
                               accesses, [](GraphPassContext&) noexcept {});
    return added ? Result<void>::Success() : Result<void>::Failure(added.Error());
}

Result<void> AddHardware(const SceneGpuFrame& frame, const PostShaderPass& pass, uint32 vertexEntry,
                         const PolyteRasterInputs& inputs, HardwareRecord record,
                         TraceScopeName& name) noexcept {
    GraphicsPipelineRequest request;
    request.set = &frame.shaders;
    request.vertexEntry = vertexEntry;
    request.pixelEntry = pass.entry;
    graphics::PipelineDesc& state = request.state;
    state.topology = graphics::PrimitiveTopology::TriangleList;
    state.colorTargetCount = 0;
    state.colorFormats[0] = graphics::PixelFormat::Unknown;
    state.depthFormat = inputs.depthFormat;
    state.depthStencil.depthTest = true;
    state.depthStencil.depthWrite = false;
    state.depthStencil.depthCompare = graphics::CompareFunction::GreaterEqual;
    // 뒷면은 섹션마다 PS가 버린다.
    state.raster.cullMode = graphics::CullMode::None;
    state.drawConstantBytes = sizeof(PolyteRasterConstants);
    state.bindings = BindingNames();
    auto pipeline = frame.cache.FindOrCreate(request);
    if (!pipeline) {
        Log::Error(LogRenderer,
                   "Polyte hardware raster pipeline for {Surfaces} could not be created: {Error}",
                   record.surfaces, ErrorCodeName(pipeline.Error()));
        return Result<void>::Failure(pipeline.Error());
    }

    RenderGraph& graph = frame.graph;
    auto failures = graph.Arena().TryNew<uint32>(0u);
    if (!failures) {
        return Result<void>::Failure(failures.Error());
    }

    record.map = pass.map.Get();
    record.pipeline = pipeline.Value();
    record.failures = failures.Value();
    GraphPassAccesses accesses(graph);
    accesses.DepthTarget(DepthTargetOf(inputs))
        .Buffer(record.arguments, graphics::ResourceAccess::IndirectArgs);
    if (auto collected =
            CollectGraphPassAccesses(accesses, GraphPassKind::Raster,
                                     shader::ShaderParameterLayoutOf<PolyteRasterParameters>(),
                                     record.parameters, pass.map.Get());
        !collected) {
        return collected;
    }

    auto added = graph.AddPass(
        name, GraphPassKind::Raster, GraphPassFlags::None, accesses,
        [record](GraphPassContext& context) noexcept { ExecuteHardware(context, record); });
    return added ? Result<void>::Success() : Result<void>::Failure(added.Error());
}

} // namespace polyte_raster

PolyteRasterGpu::PolyteRasterGpu(Allocator& allocator) noexcept : allocator_(&allocator) {
}

Result<void> PolyteRasterGpu::Open(ShaderSet& shaders) noexcept {
    const auto vertex =
        shaders.FindEntry(PolyteRasterHardwareVertexType.hash, shader::NoVertexInputType, 0);
    const auto voxelVertex =
        shaders.FindEntry(PolyteRasterVoxelVertexType.hash, shader::NoVertexInputType, 0);
    if (!vertex || !voxelVertex) {
        return Result<void>::Failure(!vertex ? vertex.Error() : voxelVertex.Error());
    }

    if (auto opened = arguments_.Open(*allocator_, shaders); !opened) {
        return opened;
    }

    Shaders opened;
    opened.hardwareVertex = vertex.Value();
    opened.voxelVertex = voxelVertex.Value();
    struct Request {
        const shader::ShaderTypeName* type;
        PostShaderPass* pass;
        uint32 vertexEntry = NoShaderSetEntry;
    };

    const Request requests[] = {
        {&PolyteClearComputeType, &opened.clear},
        {&PolyteRasterSoftwareComputeType, &opened.software},
        {&PolyteRasterHardwarePixelType, &opened.hardware, opened.hardwareVertex},
        {&PolyteRasterVoxelPixelType, &opened.voxel, opened.voxelVertex}};
    for (const Request& request : requests) {
        auto pass = post_pass::OpenPass(*allocator_, shaders, *request.type, 0,
                                        shader::ShaderParameterLayoutOf<PolyteRasterParameters>(),
                                        polyte_raster::BindingNames(), request.vertexEntry);
        if (!pass) {
            return Result<void>::Failure(pass.Error());
        }

        *request.pass = Move(pass.Value());
    }

    shaders_ = Move(opened);
    return Result<void>::Success();
}

Result<PolyteVisibilityTarget> PolyteRasterGpu::CreateTarget(const SceneGpuFrame& frame,
                                                             IntVec2 size) noexcept {
    using Out = Result<PolyteVisibilityTarget>;
    if (!IsOpen() || size.x <= 0 || size.y <= 0) {
        return Out::Failure(ErrorCode::InvalidArgument);
    }

    RenderGraph& graph = frame.graph;
    auto made = post_pass::CreateTarget(graph, true, size, graphics::PixelFormat::R64Uint,
                                        "PolyteVisibility");
    if (!made) {
        return Out::Failure(made.Error());
    }

    auto* parameters = graph.AllocateParameters<PolyteRasterParameters>();
    if (parameters == nullptr) {
        return Out::Failure(ErrorCode::OutOfMemory);
    }

    parameters->polyteVisibility.view = made.Value().write;
    auto cleared = engine_compute::AddDispatch(
        graph, frame.cache, frame.shaders, shaders_.clear.entry, *shaders_.clear.map,
        polyte_raster::BindingNames(), parameters, PolyteRasterConstants{}, GraphTextureView{},
        ComputeGroupCount{GroupsFor(static_cast<uint32>(size.x), polyte_raster::ClearGroupSide),
                          GroupsFor(static_cast<uint32>(size.y), polyte_raster::ClearGroupSide), 1},
        polyte_raster::ClearPassName);
    if (!cleared) {
        return Out::Failure(cleared.Error());
    }

    return Out::Success(PolyteVisibilityTarget{made.Value().texture, made.Value().write, size});
}

Result<GraphBuffer> PolyteRasterGpu::AddRaster(const SceneGpuFrame& frame,
                                               const PolyteRasterInputs& inputs,
                                               const PolyteVisibilityTarget& target) noexcept {
    using Out = Result<GraphBuffer>;
    if (!IsOpen() || inputs.culled == nullptr || inputs.depth.IsNull() || target.write.IsNull() ||
        (!inputs.culled->IsEmpty() && inputs.meshes == nullptr) ||
        !polyte_raster::IsPackable(inputs.depthOrigin)) {
        return Out::Failure(ErrorCode::InvalidArgument);
    }

    RenderGraph& graph = frame.graph;
    const PolyteCullOutput& culled = *inputs.culled;
    if (culled.IsEmpty()) {
        const auto cleared = inputs.clearDepth ? polyte_raster::AddDepthClear(graph, inputs)
                                               : Result<void>::Success();
        return cleared ? Out::Success(GraphBuffer{}) : Out::Failure(cleared.Error());
    }

    GraphBufferView sections = inputs.sections;
    if (sections.IsNull()) {
        constexpr uint32 NoState = 0;
        auto none = UploadUintBuffer(graph, Span<const uint32>(&NoState, 1), "PolyteNoSections");
        if (!none) {
            return Out::Failure(none.Error());
        }

        sections = none.Value();
    }

    const auto arguments = arguments_.AddArguments(frame, culled);
    auto* draw = graph.AllocateParameters<PolyteRasterParameters>();
    if (!arguments || draw == nullptr) {
        return Out::Failure(!arguments ? arguments.Error() : ErrorCode::OutOfMemory);
    }

    radia_lighting::GraphViews views(graph);
    draw->polyteScene.view = culled.scene;
    draw->polyteSkin.view = culled.skin;
    draw->polyteAttachments.view = culled.attachments;
    draw->polyteInstanceCustomData.view = culled.instanceCustomData;
    draw->polyteViews.view = culled.views;
    draw->polytePages.view = inputs.meshes->pages;
    draw->polyteSections.view = sections;
    draw->polyteStateRead.view = views.Read(culled.state);
    draw->polyteVisibleRead.view = views.Read(culled.visible);
    draw->polyteVisibility.view = target.write;
    if (auto made = views.Status(); !made) {
        return Out::Failure(made.Error());
    }

    PolyteRasterConstants constants{};
    constants.polyteRasterSize =
        shader::ShaderUint4{static_cast<uint32>(target.size.x), static_cast<uint32>(target.size.y),
                            culled.capacity.visible, polyte_raster::PackOrigin(inputs.depthOrigin)};
    auto added = engine_compute::AddDispatch(
        graph, frame.cache, frame.shaders, shaders_.software.entry, *shaders_.software.map,
        polyte_raster::BindingNames(), draw, constants, GraphTextureView{}, ComputeGroupCount{},
        polyte_raster::SoftwarePassName,
        engine_compute::IndirectGroups{arguments.Value(),
                                       polyte_layout::PolyteRasterDispatchOffset});
    if (!added) {
        return Out::Failure(added.Error());
    }

    polyte_raster::HardwareRecord record;
    record.parameters = draw;
    record.constants = constants;
    record.arguments = arguments.Value();
    record.origin = inputs.depthOrigin;
    record.size = target.size;
    added = polyte_raster::AddHardware(frame, shaders_.hardware, shaders_.hardwareVertex, inputs,
                                       record, polyte_raster::HardwarePassName);
    if (added && culled.hasVoxels) {
        PolyteRasterInputs voxelInputs = inputs;
        // 깊이는 앞의 pass가 이미 지웠다.
        voxelInputs.clearDepth = false;
        record.argumentOffset = polyte_layout::PolyteRasterVoxelDrawOffset;
        record.surfaces = "voxels";
        added = polyte_raster::AddHardware(frame, shaders_.voxel, shaders_.voxelVertex, voxelInputs,
                                           record, polyte_raster::VoxelPassName);
    }

    return added ? Out::Success(arguments.Value()) : Out::Failure(added.Error());
}

} // namespace rocks::render

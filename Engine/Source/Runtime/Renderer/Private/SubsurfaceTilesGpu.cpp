#include <Renderer/SubsurfaceTilesGpu.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Graphics/Device.h>
#include <Platform/Atomics.h>
#include <RenderBase/ComputeDispatch.h>
#include <Renderer/RendererLog.h>
#include <RendererShaders/RendererShaderParameters.h>
#include <RendererShaders/RendererShaderParameters.shaderparams.h>
#include <RendererShaders/RendererShaderTypes.h>
#include <Shared/SubsurfaceTileLayout.h>

// 화면 공간 산란 타일 분류 pass다(Docs/Design/Renderer 32.8.3절 RS9b3a).
namespace rocks::render {

namespace {

TraceScopeName SubsurfaceTileMarkPassName("Renderer.SubsurfaceTileMark");
TraceScopeName SubsurfaceTileListPassName("Renderer.SubsurfaceTileList");
TraceScopeName SubsurfaceTileTypeListPassName("Renderer.SubsurfaceTileTypeList");

// CS 번호(SubsurfaceTileShaders 배열 순)다.
constexpr uint32 MarkIndex = 0;
constexpr uint32 ListIndex = 1;
constexpr uint32 TypeListIndex = 2;
static_assert(TypeListIndex + 1 == SubsurfaceTileShaders::Count,
              "the type list CS is the last tile CS");
constexpr shader::ShaderTypeName SubsurfaceTileTypes[SubsurfaceTileShaders::Count] = {
    SubsurfaceTileMarkComputeType, SubsurfaceTileListComputeType,
    SubsurfaceTileTypeListComputeType};
constexpr const char* SubsurfaceTileLabels[SubsurfaceTileShaders::Count] = {"mark", "list",
                                                                            "type list"};

// 자원 이름(SubsurfaceTileParameters 멤버 — HLSL 이름)이다.
constexpr char TileFlagsInputName[] = "tileFlagsInput";
constexpr char TileTypeFlagsInputName[] = "tileTypeFlagsInput";
constexpr char TileFlagsName[] = "tileFlags";
constexpr char TileListsName[] = "tileLists";
constexpr char TileCountsName[] = "tileCounts";
constexpr char TileDispatchName[] = "tileDispatch";

graphics::PipelineBindingNames SubsurfaceTileBindingNames(uint32 index) noexcept {
    graphics::PipelineBindingNames names;
    if (index == MarkIndex) {
        names.writableBuffers[0] = TileFlagsName;
    } else {
        names.bufferViews[0] = index == TypeListIndex ? TileTypeFlagsInputName : TileFlagsInputName;
        names.writableBuffers[0] = TileListsName;
        names.writableBuffers[1] = TileCountsName;
        names.writableBuffers[2] = TileDispatchName;
    }

    return names;
}

// pass 람다가 값으로 잡는 기록이다.
struct SubsurfaceTileRecord {
    explicit SubsurfaceTileRecord(const SharedConstantBindings& source) noexcept
        : bindings(source) {
    }

    SharedConstantBindings bindings;
    SharedConstantSlotMap slotMap;
    const ShaderResourceMap* resourceMap = nullptr;
    const SubsurfaceTileParameters* parameters = nullptr;
    graphics::PipelineHandle pipeline;
    ComputeGroupCount groups;
    SubsurfaceTileConstants constants{};
    uint32 index = MarkIndex;
    uint32* failures = nullptr;
};

// 묶고 dispatch한다. 묶기 실패는 렌더러마다 Error 한 번이고 그 pass는 아무것도 하지 않는다.
void ExecuteSubsurfaceTile(GraphPassContext& pass, const SubsurfaceTileRecord& record) noexcept {
    graphics::CommandContext& commands = pass.Commands();
    commands.SetPipeline(record.pipeline);
    const bool constants =
        commands.SetDrawConstants(graphics::DrawConstantBytes(record.constants)).IsOk();
    const bool bound = record.bindings.Apply(commands, record.slotMap) &&
                       pass.SetParameters(*record.resourceMap, record.parameters) && constants;
    if (!bound) {
        if (platform::AtomicFetchAdd(record.failures, 1u) == 0) {
            Log::Error(LogRenderer,
                       "Renderer subsurface tile {Pass} could not bind its constants or "
                       "resources; this frame's subsurface tiles are undefined",
                       SubsurfaceTileLabels[record.index]);
        }

        return;
    }

    commands.Dispatch(record.groups.x, record.groups.y, record.groups.z);
}

Result<graphics::PipelineHandle> SubsurfaceTilePipeline(PipelineCache& cache, ShaderSet& shaders,
                                                        const SubsurfaceTileShaders& opened,
                                                        uint32 index) noexcept {
    ComputePipelineRequest request;
    request.set = &shaders;
    request.computeEntry = opened.entries[index];
    request.state.bindings = SubsurfaceTileBindingNames(index);
    request.state.drawConstantBytes = sizeof(SubsurfaceTileConstants);
    auto pipeline = cache.FindOrCreate(request);
    if (!pipeline) {
        Log::Error(LogRenderer,
                   "Renderer subsurface tile {Pass} pipeline could not be created: {Error}",
                   SubsurfaceTileLabels[index], ErrorCodeName(pipeline.Error()));
    }

    return pipeline;
}

// R32Uint 원소 count개 버퍼다(읽기·쓰기, 간접 인자면 Indirect도).
Result<GraphBuffer> CreateUintBuffer(RenderGraph& graph, uint64 count, bool indirect,
                                     const char* name) noexcept {
    graphics::BufferDesc desc;
    desc.size = (count > 0 ? count : 1) * sizeof(uint32);
    desc.usage = graphics::BufferUsage::ShaderRead | graphics::BufferUsage::ShaderWrite;
    if (indirect) {
        desc.usage = desc.usage | graphics::BufferUsage::Indirect;
    }

    return graph.CreateBuffer(desc, name);
}

Result<GraphBufferView> CreateTileUintView(RenderGraph& graph, GraphBuffer buffer,
                                           graphics::ViewAccess access) noexcept {
    graphics::BufferViewDesc desc;
    desc.format = graphics::PixelFormat::R32Uint;
    desc.access = access;
    return graph.CreateBufferView(buffer, desc);
}

} // namespace

Result<void> OpenSubsurfaceTiles(Allocator& allocator, ShaderSet& shaders,
                                 const SharedConstantSlotTable& slots,
                                 SubsurfaceTileShaders& out) noexcept {
    const char* reason = nullptr;
    for (uint32 index = 0; index < SubsurfaceTileShaders::Count; ++index) {
        auto entry = shaders.FindEntry(SubsurfaceTileTypes[index].hash, shader::NoVertexInputType);
        if (!entry) {
            // 첫 CS부터 없으면 Deferred를 쿠킹하지 않은 집합이다(Deferred 조명과 같이 알린다).
            if (index == MarkIndex && entry.Error() == ErrorCode::NotFound) {
                return Result<void>::Failure(entry.Error());
            }

            Log::Error(LogRenderer,
                       "Renderer subsurface scattering needs {Type} in the engine shader set "
                       "(recook the engine shaders): {Error}",
                       SubsurfaceTileTypes[index].name, ErrorCodeName(entry.Error()));
            return Result<void>::Failure(entry.Error());
        }

        const shader::ShaderBindingLayout* stages[] = {shaders.BindingLayout(entry.Value())};
        auto slotMap = SharedConstantSlotMap::Build(slots, stages, &reason);
        if (!slotMap) {
            Log::Error(LogRenderer,
                       "Renderer subsurface tile {Type} shared constant map failed: {Reason}",
                       SubsurfaceTileTypes[index].name, reason != nullptr ? reason : "no reason");
            return Result<void>::Failure(slotMap.Error());
        }

        auto resourceMap = ShaderResourceMap::Build(
            allocator, shader::ShaderParameterLayoutOf<SubsurfaceTileParameters>(), stages,
            SubsurfaceTileBindingNames(index), &reason);
        if (!resourceMap) {
            Log::Error(LogRenderer, "Renderer subsurface tile {Type} resource map failed: {Reason}",
                       SubsurfaceTileTypes[index].name, reason != nullptr ? reason : "no reason");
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

    return Result<void>::Success();
}

Result<SubsurfaceTileOutputs> AddSubsurfaceTilePasses(RenderGraph& graph, PipelineCache& cache,
                                                      ShaderSet& shaders,
                                                      const SubsurfaceTileShaders& opened,
                                                      const SubsurfaceTileInputs& inputs) noexcept {
    if (opened.entries[MarkIndex] == NoShaderSetEntry || inputs.bindings == nullptr ||
        inputs.bindFailures == nullptr || inputs.depth.IsNull() || inputs.gbufferB.IsNull() ||
        inputs.gbufferD.IsNull() || inputs.subsurfaceProfileAtlas.IsNull()) {
        return Result<SubsurfaceTileOutputs>::Failure(ErrorCode::InvalidArgument);
    }

    SubsurfaceTileOutputs outputs;
    outputs.viewport = ComputeSubsurfaceViewport(inputs.viewRectMin, inputs.renderSize,
                                                 inputs.sceneExtent, inputs.halfRes);
    outputs.tileDimension = SubsurfaceTileDimension(outputs.viewport);
    const uint32 tileCount =
        static_cast<uint32>(outputs.tileDimension.x) * static_cast<uint32>(outputs.tileDimension.y);
    auto flags = CreateUintBuffer(graph, tileCount, false, "SubsurfaceTileFlags");
    auto lists = CreateUintBuffer(graph, static_cast<uint64>(tileCount) * SubsurfaceTileTypeCount,
                                  false, "SubsurfaceTileLists");
    auto counts = CreateUintBuffer(graph, SubsurfaceTileTypeCount, false, "SubsurfaceTileCounts");
    auto dispatch = CreateUintBuffer(
        graph, static_cast<uint64>(SubsurfaceTileTypeCount) * SubsurfaceTileDispatchUints, true,
        "SubsurfaceTileDispatch");
    if (!flags || !lists || !counts || !dispatch) {
        return Result<SubsurfaceTileOutputs>::Failure(!flags    ? flags.Error()
                                                      : !lists  ? lists.Error()
                                                      : !counts ? counts.Error()
                                                                : dispatch.Error());
    }

    outputs.flags = flags.Value();
    outputs.lists = lists.Value();
    outputs.counts = counts.Value();
    outputs.dispatch = dispatch.Value();
    auto flagsWrite = CreateTileUintView(graph, outputs.flags, graphics::ViewAccess::ReadWrite);
    auto flagsRead = CreateTileUintView(graph, outputs.flags, graphics::ViewAccess::Read);
    auto listsWrite = CreateTileUintView(graph, outputs.lists, graphics::ViewAccess::ReadWrite);
    auto countsWrite = CreateTileUintView(graph, outputs.counts, graphics::ViewAccess::ReadWrite);
    auto dispatchWrite =
        CreateTileUintView(graph, outputs.dispatch, graphics::ViewAccess::ReadWrite);
    if (!flagsWrite || !flagsRead || !listsWrite || !countsWrite || !dispatchWrite) {
        return Result<SubsurfaceTileOutputs>::Failure(ErrorCode::OutOfMemory);
    }

    // 상수(두 CS 공용)다.
    const SubsurfaceViewport& viewport = outputs.viewport;
    SubsurfaceTileConstants constants{};
    constants.outputRect = {viewport.rectMin.x, viewport.rectMin.y,
                            viewport.rectMin.x + viewport.rectSize.x,
                            viewport.rectMin.y + viewport.rectSize.y};
    constants.outputExtents = {
        1.0f / static_cast<float>(viewport.extent.x), 1.0f / static_cast<float>(viewport.extent.y),
        static_cast<float>(viewport.extent.x), static_cast<float>(viewport.extent.y)};
    // 장면 view 사각형 끝 bilinear UV(UE UVViewportBilinearMax = (max − 0.5) ÷ extent)다.
    const float sceneInverseX = 1.0f / static_cast<float>(inputs.sceneExtent.x);
    const float sceneInverseY = 1.0f / static_cast<float>(inputs.sceneExtent.y);
    constants.sceneExtents = {
        sceneInverseX, sceneInverseY,
        (static_cast<float>(inputs.viewRectMin.x + inputs.renderSize.x) - 0.5f) * sceneInverseX,
        (static_cast<float>(inputs.viewRectMin.y + inputs.renderSize.y) - 0.5f) * sceneInverseY};
    constants.controls = {static_cast<float>(inputs.sssScaleX), inputs.subpixelThreshold,
                          inputs.halfRes ? 1.0f : 0.0f, 0.0f};
    constants.tileGrid = {static_cast<uint32>(outputs.tileDimension.x),
                          static_cast<uint32>(outputs.tileDimension.y), tileCount, 0u};

    SubsurfaceTileParameters* parameters = graph.AllocateParameters<SubsurfaceTileParameters>();
    if (parameters == nullptr) {
        return Result<SubsurfaceTileOutputs>::Failure(ErrorCode::OutOfMemory);
    }

    parameters->sceneDepth.texture = inputs.depth;
    parameters->gbufferB.texture = inputs.gbufferB;
    parameters->gbufferD.texture = inputs.gbufferD;
    parameters->subsurfaceProfileAtlas.texture = inputs.subsurfaceProfileAtlas;
    parameters->tileFlagsInput.view = flagsRead.Value();
    parameters->tileFlags.view = flagsWrite.Value();
    parameters->tileLists.view = listsWrite.Value();
    parameters->tileCounts.view = countsWrite.Value();
    parameters->tileDispatch.view = dispatchWrite.Value();

    // 분류 pass는 mark·list 둘이다(종류 목록은 Burley 갈래가 setup 뒤에 넣는다).
    for (uint32 index = 0; index <= ListIndex; ++index) {
        auto pipeline = SubsurfaceTilePipeline(cache, shaders, opened, index);
        if (!pipeline) {
            return Result<SubsurfaceTileOutputs>::Failure(pipeline.Error());
        }

        SubsurfaceTileRecord record(*inputs.bindings);
        record.slotMap = opened.slotMaps[index];
        record.resourceMap = opened.resources[index].Get();
        record.parameters = parameters;
        record.pipeline = pipeline.Value();
        record.constants = constants;
        record.index = index;
        record.failures = inputs.bindFailures;
        GraphPassAccesses accesses(graph);
        if (index == MarkIndex) {
            record.groups = ComputeGroupCount{static_cast<uint32>(outputs.tileDimension.x),
                                              static_cast<uint32>(outputs.tileDimension.y), 1u};
            accesses.Texture(inputs.depth, graphics::ResourceAccess::SrvCompute)
                .Texture(inputs.gbufferB, graphics::ResourceAccess::SrvCompute)
                .Texture(inputs.gbufferD, graphics::ResourceAccess::SrvCompute)
                .Texture(inputs.subsurfaceProfileAtlas, graphics::ResourceAccess::SrvCompute)
                .BufferView(flagsWrite.Value(), graphics::ResourceAccess::UavCompute);
        } else {
            record.groups = ComputeGroupCount{1u, 1u, 1u};
            accesses.BufferView(flagsRead.Value(), graphics::ResourceAccess::SrvCompute)
                .BufferView(listsWrite.Value(), graphics::ResourceAccess::UavCompute)
                .BufferView(countsWrite.Value(), graphics::ResourceAccess::UavCompute)
                .BufferView(dispatchWrite.Value(), graphics::ResourceAccess::UavCompute);
        }

        // 목록은 setup·분리형(32.8.4절 RS9b3b)이 읽는다(그 셰이더가 없으면 읽는 pass가 없어
        // 그래프가 지운다).
        auto added = graph.AddPass(
            index == MarkIndex ? SubsurfaceTileMarkPassName : SubsurfaceTileListPassName,
            GraphPassKind::Compute, GraphPassFlags::None, accesses,
            [record](GraphPassContext& pass) noexcept { ExecuteSubsurfaceTile(pass, record); });
        if (!added) {
            return Result<SubsurfaceTileOutputs>::Failure(added.Error());
        }
    }

    return Result<SubsurfaceTileOutputs>::Success(outputs);
}

Result<void> AddSubsurfaceTileTypeListPass(RenderGraph& graph, PipelineCache& cache,
                                           ShaderSet& shaders, const SubsurfaceTileShaders& opened,
                                           const SubsurfaceTileOutputs& tiles,
                                           GraphBuffer typeFlags,
                                           const SharedConstantBindings* bindings,
                                           uint32* bindFailures) noexcept {
    if (opened.entries[TypeListIndex] == NoShaderSetEntry || bindings == nullptr ||
        bindFailures == nullptr || typeFlags.IsNull() || tiles.lists.IsNull() ||
        tiles.counts.IsNull() || tiles.dispatch.IsNull()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto typeRead = CreateTileUintView(graph, typeFlags, graphics::ViewAccess::Read);
    auto listsWrite = CreateTileUintView(graph, tiles.lists, graphics::ViewAccess::ReadWrite);
    auto countsWrite = CreateTileUintView(graph, tiles.counts, graphics::ViewAccess::ReadWrite);
    auto dispatchWrite = CreateTileUintView(graph, tiles.dispatch, graphics::ViewAccess::ReadWrite);
    SubsurfaceTileParameters* parameters = graph.AllocateParameters<SubsurfaceTileParameters>();
    if (!typeRead || !listsWrite || !countsWrite || !dispatchWrite || parameters == nullptr) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    auto pipeline = SubsurfaceTilePipeline(cache, shaders, opened, TypeListIndex);
    if (!pipeline) {
        return Result<void>::Failure(pipeline.Error());
    }

    parameters->tileTypeFlagsInput.view = typeRead.Value();
    parameters->tileLists.view = listsWrite.Value();
    parameters->tileCounts.view = countsWrite.Value();
    parameters->tileDispatch.view = dispatchWrite.Value();
    const uint32 tileCount =
        static_cast<uint32>(tiles.tileDimension.x) * static_cast<uint32>(tiles.tileDimension.y);
    SubsurfaceTileRecord record(*bindings);
    record.slotMap = opened.slotMaps[TypeListIndex];
    record.resourceMap = opened.resources[TypeListIndex].Get();
    record.parameters = parameters;
    record.pipeline = pipeline.Value();
    record.constants.tileGrid = {static_cast<uint32>(tiles.tileDimension.x),
                                 static_cast<uint32>(tiles.tileDimension.y), tileCount, 0u};
    record.index = TypeListIndex;
    record.failures = bindFailures;
    record.groups = ComputeGroupCount{1u, 1u, 1u};
    GraphPassAccesses accesses(graph);
    accesses.BufferView(typeRead.Value(), graphics::ResourceAccess::SrvCompute)
        .BufferView(listsWrite.Value(), graphics::ResourceAccess::UavCompute)
        .BufferView(countsWrite.Value(), graphics::ResourceAccess::UavCompute)
        .BufferView(dispatchWrite.Value(), graphics::ResourceAccess::UavCompute);
    auto added = graph.AddPass(
        SubsurfaceTileTypeListPassName, GraphPassKind::Compute, GraphPassFlags::None, accesses,
        [record](GraphPassContext& pass) noexcept { ExecuteSubsurfaceTile(pass, record); });
    if (!added) {
        return Result<void>::Failure(added.Error());
    }

    return Result<void>::Success();
}

} // namespace rocks::render

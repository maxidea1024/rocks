#include <Renderer/RayHitGatherGpu.h>

#include <Core/Move.h>
#include <RendererShaders/RaySceneShaderParameters.h>
#include <RendererShaders/RaySceneShaderParameters.shaderparams.h>
#include <RendererShaders/RaySceneShaderTypes.h>
#include <Shared/RaySceneLayout.h>

#include "EngineComputeDispatch.h"
#include "PostPassHelpers.h"

namespace rocks::render {

namespace {

TraceScopeName RayHitListClearPassName("Renderer.RayHitListClear");
TraceScopeName RayHitCountPassName("Renderer.RayHitCount");
TraceScopeName RayHitPlacePassName("Renderer.RayHitPlace");
TraceScopeName RayHitListPassName("Renderer.RayHitList");

graphics::PipelineBindingNames RayHitGatherNames() noexcept {
    graphics::PipelineBindingNames names;
    names.bufferViews[0] = RayGeometriesName;
    names.bufferViews[1] = RayHitsName;
    names.writableBuffers[0] = RayHitListsOutputName;
    names.writableBuffers[1] = RaySurfacesOutputName;
    names.writableBuffers[2] = RayHitArgumentsOutputName;
    return names;
}

// raw 버퍼와 그 쓰기·읽기 view다.
struct RawBuffer {
    GraphBuffer buffer;
    GraphBufferView read;
    GraphBufferView write;
};

Result<RawBuffer> CreateRawBuffer(RenderGraph& graph, uint64 bytes, const char* name,
                                  graphics::BufferUsage more = graphics::BufferUsage::None) {
    using Out = Result<RawBuffer>;
    graphics::BufferDesc desc;
    desc.size = bytes;
    desc.usage = graphics::BufferUsage::ShaderRead | graphics::BufferUsage::ShaderWrite |
                 graphics::BufferUsage::Raw | more;
    auto buffer = graph.CreateBuffer(desc, name);
    if (!buffer) {
        return Out::Failure(buffer.Error());
    }

    graphics::BufferViewDesc view;
    view.kind = graphics::BufferViewKind::Raw;
    auto read = graph.CreateBufferView(buffer.Value(), view);
    view.access = graphics::ViewAccess::ReadWrite;
    auto write = graph.CreateBufferView(buffer.Value(), view);
    if (!read || !write) {
        return Out::Failure(!read ? read.Error() : write.Error());
    }

    return Out::Success(RawBuffer{buffer.Value(), read.Value(), write.Value()});
}

// 목록 앞의 칸들을 0으로 채운다.
Result<void> ClearListHeader(RenderGraph& graph, GraphBuffer lists, uint32 binCount) noexcept {
    graphics::BufferViewDesc desc;
    desc.kind = graphics::BufferViewKind::Raw;
    desc.access = graphics::ViewAccess::ReadWrite;
    desc.elementCount = (binCount + RayHitListHeaderCells) * RayHitBinBytes / sizeof(uint32);
    auto header = graph.CreateBufferView(lists, desc);
    if (!header) {
        return Result<void>::Failure(header.Error());
    }

    const GraphBufferView targets[] = {header.Value()};
    return engine_compute::AddRawClear(graph, targets, 0, RayHitListClearPassName, "Ray hit lists");
}

} // namespace

Result<void> OpenRayHitGather(Allocator& allocator, ShaderSet& shaders,
                              RayHitGatherShaders& out) noexcept {
    RayHitGatherShaders opened;
    struct Entry {
        const shader::ShaderTypeName& type;
        PostShaderPass& pass;
    };

    const Entry entries[] = {{RayHitCountComputeType, opened.count},
                             {RayHitPlaceComputeType, opened.place},
                             {RayHitListComputeType, opened.list}};
    for (const Entry& entry : entries) {
        auto pass = post_pass::OpenPass(allocator, shaders, entry.type, 0,
                                        shader::ShaderParameterLayoutOf<RayHitGatherParameters>(),
                                        RayHitGatherNames());
        if (!pass) {
            return Result<void>::Failure(pass.Error());
        }

        if (!shaders.EntryFeaturesSupported(pass.Value().entry)) {
            return Result<void>::Failure(ErrorCode::Unsupported);
        }

        entry.pass = Move(pass.Value());
    }

    out = Move(opened);
    return Result<void>::Success();
}

Result<RayHitGatherResult> AddRayHitGatherPasses(RenderGraph& graph, PipelineCache& cache,
                                                 ShaderSet& shaders,
                                                 const RayHitGatherShaders& opened,
                                                 const RayHitGatherInputs& inputs) noexcept {
    using Out = Result<RayHitGatherResult>;
    if (!opened.IsOpen() || inputs.hits.IsNull() || inputs.geometries.IsNull() ||
        inputs.rayCount == 0) {
        return Out::Failure(ErrorCode::InvalidArgument);
    }

    const uint64 headerBytes = (uint64{inputs.binCount} + RayHitListHeaderCells) * RayHitBinBytes;
    auto lists = CreateRawBuffer(graph, headerBytes + uint64{inputs.rayCount} * sizeof(uint32),
                                 "RayHitLists");
    // "없음"인 표면의 투과와 세부는 채우지 않는다.
    const bool path = inputs.content == RaySurfaceContent::Path;
    const uint64 surfaceBytes = uint64{inputs.rayCount} * RaySurfaceBytes;
    const uint64 pathBytes = path ? uint64{inputs.rayCount} * RaySurfacePathBytes : 0u;
    const uint64 decalFirstByte = inputs.decals ? surfaceBytes + pathBytes : 0u;
    const uint64 decalBytes = inputs.decals ? uint64{inputs.rayCount} * RayDecalRecordBytes : 0u;
    auto surfaces = CreateRawBuffer(graph, surfaceBytes + pathBytes + decalBytes, "RaySurfaces");
    auto* const parameters = graph.AllocateParameters<RayHitGatherParameters>();
    if (!lists || !surfaces || parameters == nullptr) {
        return Out::Failure(!lists      ? lists.Error()
                            : !surfaces ? surfaces.Error()
                                        : ErrorCode::OutOfMemory);
    }

    RayHitGatherResult result;
    result.lists = lists.Value().read;
    result.surfaces = surfaces.Value().read;
    result.surfacesOutput = surfaces.Value().write;
    result.decalFirstByte = static_cast<uint32>(decalFirstByte);
    parameters->rayGeometries.view = inputs.geometries;
    parameters->rayHits.view = inputs.hits;
    parameters->rayHitListsOutput.view = lists.Value().write;
    parameters->raySurfacesOutput.view = surfaces.Value().write;
    if (inputs.binCount != 0) {
        auto arguments = CreateRawBuffer(graph, uint64{inputs.binCount} * RayHitArgumentBytes,
                                         "RayHitArguments", graphics::BufferUsage::Indirect);
        if (!arguments) {
            return Out::Failure(arguments.Error());
        }

        result.arguments = arguments.Value().buffer;
        parameters->rayHitArgumentsOutput.view = arguments.Value().write;
    }

    if (auto cleared = ClearListHeader(graph, lists.Value().buffer, inputs.binCount); !cleared) {
        return Out::Failure(cleared.Error());
    }

    RayHitGatherConstants constants{};
    constants.gatherControl =
        shader::ShaderUint4{inputs.rayCount, inputs.binCount,
                            path ? static_cast<uint32>(surfaceBytes) : 0u, result.decalFirstByte};
    constants.gatherChoice.x = inputs.closureSeed;
    const engine_compute::IndirectGroups rays{inputs.groups.buffer, inputs.groups.offset};
    const auto add = [&](const PostShaderPass& pass, uint32 threads, TraceScopeName& name,
                         const engine_compute::IndirectGroups& indirect) noexcept {
        return engine_compute::AddDispatch(
            graph, cache, shaders, pass.entry, *pass.map, RayHitGatherNames(), parameters,
            constants, GraphTextureView{}, WrapGroupCount(GroupsFor(threads, RayHitGroupSize)),
            name, indirect);
    };
    auto added = add(opened.count, inputs.rayCount, RayHitCountPassName, rays);
    if (added && inputs.binCount != 0) {
        added = add(opened.place, inputs.binCount, RayHitPlacePassName, {});
    }

    if (added && inputs.binCount != 0) {
        added = add(opened.list, inputs.rayCount, RayHitListPassName, rays);
    }

    return added ? Out::Success(result) : Out::Failure(added.Error());
}

} // namespace rocks::render

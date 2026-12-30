#include "RayMeshSources.h"

#include <Graphics/Device.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/RenderMeshTable.h>
#include <Renderer/SceneGpuFrame.h>

#include "RendererMaterialDraw.h"
#include "RendererMeshDraw.h"

namespace rocks::render {

namespace {

// Ready, Pending, Failed 가운데 하나다. 놓은 버퍼와 모르는 handle은 Failed다.
RenderResourceState BufferStateOf(const SceneGpuFrame& frame, RenderHandle handle) noexcept {
    auto state = frame.handles.State(handle);
    return state && state.Value() != RenderResourceState::Retired ? state.Value()
                                                                  : RenderResourceState::Failed;
}

} // namespace

uint32 RayMeshSources::NumberOf(const RenderMesh& mesh) const noexcept {
    for (uint32 index = 0; index < sources_.Size(); ++index) {
        if (sources_[index].mesh == &mesh) {
            return index;
        }
    }

    return NotReady;
}

Result<uint32> RayMeshSources::Find(const SceneGpuFrame& frame, const RenderMesh& mesh,
                                    Array<ImportedBuffer>& imported) noexcept {
    using Out = Result<uint32>;
    if (const uint32 number = NumberOf(mesh); number != NotReady) {
        return Out::Success(number);
    }

    RayMeshSource source;
    source.mesh = &mesh;
    if (mesh.streams.IsEmpty() || !EncodeRayDeformStreams(mesh, source.streams)) {
        return Out::Success(Unreadable);
    }

    return Import(frame, source, imported);
}

Result<uint32> RayMeshSources::FindTerrain(const SceneGpuFrame& frame, const RenderMesh& grid,
                                           const RayTerrainGeometry& terrain,
                                           Array<ImportedBuffer>& imported) noexcept {
    if (const uint32 number = NumberOf(grid); number != NotReady) {
        return Result<uint32>::Success(number);
    }

    RayMeshSource source;
    source.mesh = &grid;
    source.streams[0] =
        shader::ShaderUint4{terrain.sideVertices, terrain.subsections, terrain.lodBias, 0u};
    return Import(frame, source, imported);
}

// 버퍼가 모두 준비되었으면 그래프에 들이고 목록에 더한다.
Result<uint32> RayMeshSources::Import(const SceneGpuFrame& frame, RayMeshSource& source,
                                      Array<ImportedBuffer>& imported) noexcept {
    using Out = Result<uint32>;
    const RenderMesh& mesh = *source.mesh;
    const bool terrain = mesh.streams.IsEmpty();
    const RenderHandle vertexHandle =
        terrain ? RenderHandle{} : RenderHandle{mesh.streams[0].buffer.slot};
    const RenderHandle indexHandle{mesh.indices.buffer.slot};
    const RenderResourceState indexState = BufferStateOf(frame, indexHandle);
    const RenderResourceState vertexState =
        terrain ? indexState : BufferStateOf(frame, vertexHandle);
    if (indexState != RenderResourceState::Ready || vertexState != RenderResourceState::Ready) {
        const bool isLost =
            indexState == RenderResourceState::Failed || vertexState == RenderResourceState::Failed;
        return Out::Success(isLost ? Lost : NotReady);
    }

    if (!terrain) {
        auto vertices = ImportBufferOnce(frame.graph, imported, vertexHandle, "RayMeshVertices");
        if (!vertices) {
            return Out::Failure(vertices.Error());
        }

        source.vertices = vertices.Value();
    }

    auto indices = ImportBufferOnce(frame.graph, imported, indexHandle, "RayMeshIndices");
    if (!indices) {
        return Out::Failure(indices.Error());
    }

    source.indices = indices.Value();
    if (auto pushed = sources_.TryPushBack(source); !pushed) {
        return Out::Failure(pushed.Error());
    }

    return Out::Success(static_cast<uint32>(sources_.Size() - 1));
}

Result<void> RayMeshSources::CreateParameters(RenderGraph& graph, const MeshPassParameters& base,
                                              GraphPassAccesses& accesses) noexcept {
    constexpr graphics::ResourceAccess Read = graphics::ResourceAccess::SrvCompute;
    graphics::BufferViewDesc raw;
    raw.kind = graphics::BufferViewKind::Raw;
    for (RayMeshSource& source : sources_) {
        auto* const parameters = graph.AllocateParameters<MeshPassParameters>();
        auto indices = graph.CreateBufferView(source.indices, raw);
        if (!indices || parameters == nullptr) {
            return Result<void>::Failure(!indices ? indices.Error() : ErrorCode::OutOfMemory);
        }

        *parameters = base;
        parameters->rayDeformIndices.view = indices.Value();
        accesses.BufferView(indices.Value(), Read);
        if (!source.vertices.IsNull()) {
            auto vertices = graph.CreateBufferView(source.vertices, raw);
            if (!vertices) {
                return Result<void>::Failure(vertices.Error());
            }

            parameters->rayDeformVertices.view = vertices.Value();
            accesses.BufferView(vertices.Value(), Read);
        }

        source.parameters = parameters;
    }

    return Result<void>::Success();
}

} // namespace rocks::render

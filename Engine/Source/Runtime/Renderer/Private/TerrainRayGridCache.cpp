#include <Renderer/TerrainRayGridCache.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Graphics/Device.h>
#include <RenderBase/RenderBufferUpload.h>
#include <Renderer/RendererLog.h>
#include <Renderer/TerrainRayGrid.h>
#include <Renderer/TerrainSharedGeometry.h>

#include "OwnedBuffer.h"

namespace rocks::render {

TerrainRayGridCache::TerrainRayGridCache(Allocator& allocator) noexcept
    : allocator_(&allocator), entries_(allocator) {
}

Result<const RenderMesh*> TerrainRayGridCache::Find(graphics::Device& device,
                                                    RenderHandleTable& handles, uint32 sideVertices,
                                                    uint32 subsections) noexcept {
    using Out = Result<const RenderMesh*>;
    for (const UniquePtr<Entry>& entry : entries_) {
        if (entry->sideVertices == sideVertices && entry->subsections == subsections) {
            return entry->indices.IsNull() ? Out::Failure(ErrorCode::DependencyFailed)
                                           : Out::Success(&entry->mesh);
        }
    }

    // 만든 버퍼를 둘 자리를 먼저 잡는다.
    auto made = UniquePtr<Entry>::TryMake(*allocator_, *allocator_);
    if (!made) {
        return Out::Failure(made.Error());
    }

    made.Value()->sideVertices = sideVertices;
    made.Value()->subsections = subsections;
    if (auto pushed = entries_.TryPushBack(Move(made.Value())); !pushed) {
        return Out::Failure(pushed.Error());
    }

    Entry& entry = *entries_.Last();
    if (auto created = Create(device, handles, entry); !created) {
        Log::Error(LogRenderer,
                   "The ray tracing grid of terrain with {Side} vertices per side and "
                   "{Subsections} subsections could not be created ({Error}); rays do not see "
                   "that terrain",
                   sideVertices, subsections, ErrorCodeName(created.Error()));
        return Out::Failure(created.Error());
    }

    return Out::Success(&entry.mesh);
}

Result<void> TerrainRayGridCache::Create(graphics::Device& device, RenderHandleTable& handles,
                                         Entry& entry) noexcept {
    Array<uint8> indices(*allocator_);
    if (auto built = BuildTerrainRayGrid(entry.sideVertices, entry.subsections, indices); !built) {
        return built;
    }

    RenderMeshSection section;
    section.indexCount = TerrainRayGridTriangles(entry.sideVertices, entry.subsections) * 3;
    if (auto pushed = entry.mesh.sections.TryPushBack(section); !pushed) {
        return pushed;
    }

    auto buffer =
        CreateOwnedBuffer(device, handles, graphics::BufferUsage::Index | MeshBufferReadUsage,
                          indices.View(), "TerrainRayGridIndices");
    if (!buffer) {
        return Result<void>::Failure(buffer.Error());
    }

    entry.indices = buffer.Value();
    entry.mesh.vertexCount = TerrainRayGridVertices(entry.sideVertices, entry.subsections);
    entry.mesh.indices.buffer = RenderBufferRef{buffer.Value().slot};
    entry.mesh.indices.format = TerrainUses32BitIndices(entry.mesh.vertexCount)
                                    ? graphics::IndexFormat::UInt32
                                    : graphics::IndexFormat::UInt16;
    return Result<void>::Success();
}

void TerrainRayGridCache::Release(Array<RenderHandle>& retired) noexcept {
    for (UniquePtr<Entry>& entry : entries_) {
        HandBackResource(entry->indices, retired, "TerrainRayGridIndices");
    }

    entries_.Clear();
}

} // namespace rocks::render

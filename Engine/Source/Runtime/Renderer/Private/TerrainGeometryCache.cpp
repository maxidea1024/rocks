#include <Renderer/TerrainGeometryCache.h>

#include <Core/Diagnostics/Log.h>
#include <Graphics/Device.h>
#include <Renderer/RendererLog.h>

// 지형 공유 기하 GPU 캐시다(Docs/Design/Renderer 45.2.10절 TNR1b3b1).
namespace rocks::render {

namespace {

// 장치 버퍼 하나를 만들어 새 handle에 잇는다(기본 정점 stream과 같은 길 —
// RendererGpu::DefaultStream). 실패하면 handle을 Failed로 두고 지운다.
Result<RenderHandle> TerrainGeometryUpload(graphics::Device& device, RenderHandleTable& handles,
                                           graphics::BufferUsage usage,
                                           Span<const uint8> contents) noexcept {
    auto handle = handles.Reserve(RenderResourceKind::Buffer);
    if (!handle) {
        return handle;
    }

    const auto abandon = [&handles, &handle](ErrorCode error) noexcept {
        (void)handles.MarkFailed(handle.Value(), error);
        if (auto begun = handles.BeginRetire(handle.Value());
            !begun || !handles.Remove(handle.Value())) {
            Log::Error(LogRenderer, "Renderer terrain geometry handle {Index} could not be removed",
                       handle.Value().slot.index);
        }
    };

    graphics::BufferDesc desc;
    desc.size = contents.Size();
    desc.usage = usage;
    auto buffer = device.CreateBuffer(desc, contents);
    if (!buffer) {
        abandon(buffer.Error());
        return Result<RenderHandle>::Failure(buffer.Error());
    }

    if (auto bound = handles.BindBuffer(handle.Value(), buffer.Value()); !bound) {
        device.Retire(buffer.Value());
        abandon(bound.Error());
        return Result<RenderHandle>::Failure(bound.Error());
    }

    return handle;
}

// 만든 handle을 회수 목록으로 넘긴다(장치 자원은 호출자의 retire가 놓는다).
void TerrainGeometryHandBack(RenderHandle handle, Array<RenderHandle>& retired) noexcept {
    if (handle.IsNull()) {
        return;
    }

    if (auto pushed = retired.TryPushBack(handle); !pushed) {
        Log::Error(LogRenderer,
                   "Renderer terrain geometry handle {Index} could not be handed back "
                   "for retire",
                   handle.slot.index);
    }
}

} // namespace

TerrainGeometryCache::TerrainGeometryCache(Allocator& allocator) noexcept
    : allocator_(&allocator), entries_(allocator) {
}

Result<const TerrainGeometryGpu*>
TerrainGeometryCache::Find(graphics::Device& device, RenderHandleTable& handles,
                           uint32 subsectionSizeQuads, uint32 numSubsections,
                           Array<RenderHandle>& retired) noexcept {
    for (const TerrainGeometryGpu& entry : entries_) {
        if (entry.subsectionSizeQuads == subsectionSizeQuads &&
            entry.numSubsections == numSubsections) {
            if (entry.failed) {
                return Result<const TerrainGeometryGpu*>::Failure(ErrorCode::DependencyFailed);
            }

            return Result<const TerrainGeometryGpu*>::Success(&entry);
        }
    }

    TerrainGeometryGpu made;
    made.subsectionSizeQuads = subsectionSizeQuads;
    made.numSubsections = numSubsections;
    bool sizeRejected = false;
    auto created = Create(device, handles, made, retired, sizeRejected);
    if (!created) {
        // 크기 오류(BuildTerrainSharedGeometry의 InvalidArgument)는 호출자 값 오류라 항목을 남기지
        // 않는다. 장치·handle·할당 실패(장치의 InvalidArgument 포함)는 실패 항목으로 남겨 Error를
        // 한 번만 낸다.
        if (sizeRejected) {
            return Result<const TerrainGeometryGpu*>::Failure(created.Error());
        }

        Log::Error(LogRenderer,
                   "Renderer terrain shared geometry ({Quads} quads, {Subsections} subsections) "
                   "could not be created: {Error}; terrain components of that size are not drawn",
                   subsectionSizeQuads, numSubsections, ErrorCodeName(created.Error()));
        made.failed = true;
    }

    if (auto pushed = entries_.TryPushBack(made); !pushed) {
        // 자리를 잡지 못하면 만든 handle을 남길 곳이 없다 — 회수 목록으로 넘긴다.
        TerrainGeometryHandBack(made.vertices, retired);
        TerrainGeometryHandBack(made.indices, retired);
        return Result<const TerrainGeometryGpu*>::Failure(pushed.Error());
    }

    const TerrainGeometryGpu& entry = entries_[entries_.Size() - 1];
    if (entry.failed) {
        return Result<const TerrainGeometryGpu*>::Failure(created.Error());
    }

    return Result<const TerrainGeometryGpu*>::Success(&entry);
}

Result<void> TerrainGeometryCache::Create(graphics::Device& device, RenderHandleTable& handles,
                                          TerrainGeometryGpu& entry, Array<RenderHandle>& retired,
                                          bool& sizeRejected) noexcept {
    TerrainSharedGeometry geometry(*allocator_);
    if (auto built =
            BuildTerrainSharedGeometry(entry.subsectionSizeQuads, entry.numSubsections, geometry);
        !built) {
        sizeRejected = built.Error() == ErrorCode::InvalidArgument;
        return built;
    }

    auto vertices = TerrainGeometryUpload(device, handles, graphics::BufferUsage::Vertex,
                                          geometry.vertices.View());
    if (!vertices) {
        return Result<void>::Failure(vertices.Error());
    }

    auto indices = TerrainGeometryUpload(device, handles, graphics::BufferUsage::Index,
                                         geometry.indices.View());
    if (!indices) {
        TerrainGeometryHandBack(vertices.Value(), retired);
        return Result<void>::Failure(indices.Error());
    }

    entry.vertices = vertices.Value();
    entry.indices = indices.Value();
    entry.indexFormat =
        geometry.use32BitIndices ? graphics::IndexFormat::UInt32 : graphics::IndexFormat::UInt16;
    entry.lodCount = geometry.lodCount;
    for (uint32 lod = 0; lod < geometry.lodCount; ++lod) {
        entry.lods[lod] = geometry.lods[lod];
    }

    return Result<void>::Success();
}

void TerrainGeometryCache::Release(Array<RenderHandle>& retired) noexcept {
    for (const TerrainGeometryGpu& entry : entries_) {
        TerrainGeometryHandBack(entry.vertices, retired);
        TerrainGeometryHandBack(entry.indices, retired);
    }

    entries_.Clear();
}

} // namespace rocks::render

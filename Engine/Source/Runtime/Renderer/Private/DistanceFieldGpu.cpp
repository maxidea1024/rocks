#include <Renderer/DistanceFieldGpu.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Graphics/Device.h>
#include <Platform/Memory.h>
#include <RenderBase/ComputeDispatch.h>
#include <Renderer/DistanceFieldScene.h>
#include <Renderer/MeshDistanceFieldStreaming.h>
#include <Renderer/RendererDistanceFields.h>
#include <Renderer/RendererLog.h>
#include <RendererShaders/DistanceFieldTraceShaderParameters.h>
#include <RendererShaders/DistanceFieldTraceShaderParameters.shaderparams.h>
#include <RendererShaders/DistanceFieldTraceShaderTypes.h>
#include <RendererShaders/RendererShaderParameters.h>
#include <RendererShaders/RendererShaderParameters.shaderparams.h>
#include <RendererShaders/RendererShaderTypes.h>
#include <Shared/DistanceFieldSceneLayout.h>

#include "DistanceFieldBindings.h"
#include "EngineComputeDispatch.h"
#include "OwnedBuffer.h"
#include "PostPassHelpers.h"

namespace rocks::render {

namespace {

TraceScopeName DistanceFieldCopyPassName("Renderer.DistanceFieldAtlasCopy");
TraceScopeName DistanceFieldUploadPassName("Renderer.DistanceFieldAtlasUpload");
TraceScopeName DistanceFieldSamplePassName("Renderer.DistanceFieldSample");
TraceScopeName DistanceFieldTracePassName("Renderer.DistanceFieldTrace");

constexpr uint32 DistanceFieldAtlasSide = DistanceFieldAtlasBricksPerAxis * DistanceFieldBrickSize;
constexpr uint64 MinimumDistanceFieldTableBytes = 4096;

static_assert(DistanceFieldAtlasBricksPerAxis == MeshDistanceFieldAtlasBricksPerAxis &&
                  DistanceFieldBrickSize == RenderMeshDistanceFieldBrickSize &&
                  DistanceFieldUniqueBrickSize == RenderMeshDistanceFieldUniqueBrickSize &&
                  DistanceFieldEmptyBrick == RenderMeshDistanceFieldEmptyBrick,
              "the shader layout must match the CPU distance field constants");

graphics::PipelineBindingNames DistanceFieldUploadBindingNames() noexcept {
    graphics::PipelineBindingNames names;
    names.bufferViews[0] = DistanceFieldUploadBricksName;
    names.bufferViews[1] = DistanceFieldUploadDataName;
    names.writableTextures[0] = DistanceFieldUploadTargetName;
    return names;
}

graphics::PipelineBindingNames DistanceFieldCopyBindingNames() noexcept {
    graphics::PipelineBindingNames names;
    names.writableTextures[0] = DistanceFieldCopyTargetName;
    return names;
}

graphics::PipelineBindingNames DistanceFieldSampleBindingNames() noexcept {
    graphics::PipelineBindingNames names;
    names.bufferViews[0] = DistanceFieldObjectsName;
    names.bufferViews[1] = DistanceFieldAssetsName;
    names.bufferViews[2] = DistanceFieldIndirectionName;
    names.bufferViews[3] = DistanceFieldSampleInputsName;
    names.writableBuffers[0] = DistanceFieldSampleResultsName;
    return names;
}

graphics::PipelineBindingNames DistanceFieldTraceBindingNames() noexcept {
    graphics::PipelineBindingNames names;
    names.bufferViews[0] = DistanceFieldObjectsName;
    names.bufferViews[1] = DistanceFieldAssetsName;
    names.bufferViews[2] = DistanceFieldIndirectionName;
    names.bufferViews[3] = DistanceFieldTraceInputsName;
    names.writableBuffers[0] = DistanceFieldTraceResultsName;
    return names;
}

Result<GraphTextureView> DistanceFieldWriteView(RenderGraph& graph, GraphTexture texture) noexcept {
    graphics::TextureViewDesc write;
    write.access = graphics::ViewAccess::ReadWrite;
    return graph.CreateTextureView(texture, write);
}

} // namespace

DistanceFieldCaps DistanceFieldCapsOf(const graphics::Device& device) noexcept {
    DistanceFieldCaps caps;
    const uint32 largest = device.Caps().limits.textureSize3D;
    caps.supported =
        device.Info().backend != graphics::Backend::OpenGL && largest >= DistanceFieldAtlasSide &&
        graphics::HasPixelFormatCaps(device.GetPixelFormatCaps(graphics::PixelFormat::R8Unorm),
                                     graphics::PixelFormatCaps::Texture3D |
                                         graphics::PixelFormatCaps::Filterable |
                                         graphics::PixelFormatCaps::StorageWrite);
    caps.atlasDepthLimit = caps.supported ? largest / DistanceFieldBrickSize : 0;
    // 전역 거리장의 합치기는 같은 atlas를 쓰면서 읽는다.
    caps.global = caps.supported && graphics::HasPixelFormatCaps(
                                        device.GetPixelFormatCaps(graphics::PixelFormat::R8Unorm),
                                        graphics::PixelFormatCaps::StorageRead);
    return caps;
}

Result<void> OpenDistanceFieldShaders(Allocator& allocator, ShaderSet& shaders,
                                      DistanceFieldShaders& out) noexcept {
    auto upload =
        post_pass::OpenPass(allocator, shaders, DistanceFieldAtlasUploadComputeType, 0,
                            shader::ShaderParameterLayoutOf<DistanceFieldAtlasUploadParameters>(),
                            DistanceFieldUploadBindingNames());
    if (!upload) {
        return Result<void>::Failure(upload.Error());
    }

    auto copy =
        post_pass::OpenPass(allocator, shaders, DistanceFieldAtlasCopyComputeType, 0,
                            shader::ShaderParameterLayoutOf<DistanceFieldAtlasCopyParameters>(),
                            DistanceFieldCopyBindingNames());
    if (!copy) {
        return Result<void>::Failure(copy.Error());
    }

    auto sample =
        post_pass::OpenPass(allocator, shaders, DistanceFieldSampleComputeType, 0,
                            shader::ShaderParameterLayoutOf<DistanceFieldSampleParameters>(),
                            DistanceFieldSampleBindingNames());
    if (!sample) {
        return Result<void>::Failure(sample.Error());
    }

    auto trace =
        post_pass::OpenPass(allocator, shaders, DistanceFieldTraceSampleComputeType, 0,
                            shader::ShaderParameterLayoutOf<DistanceFieldTraceSampleParameters>(),
                            DistanceFieldTraceBindingNames());
    if (!trace) {
        return Result<void>::Failure(trace.Error());
    }

    out.upload = Move(upload.Value());
    out.copy = Move(copy.Value());
    out.sample = Move(sample.Value());
    out.trace = Move(trace.Value());
    return Result<void>::Success();
}

DistanceFieldGpu::DistanceFieldGpu(Allocator& allocator) noexcept
    : allocator_(&allocator), scenes_(allocator) {
}

void DistanceFieldGpu::SetShaders(DistanceFieldShaders&& shaders) noexcept {
    shaders_ = Move(shaders);
    shadersMissingReported_ = false;
}

Result<void> DistanceFieldGpu::Prepare(const DistanceFieldGpuFrame& frame,
                                       RendererDistanceFields& fields,
                                       RenderSceneId scene) noexcept {
    if (!fields.IsActive()) {
        Release(frame.retired);
        return Result<void>::Success();
    }

    if (!shaders_.IsOpen()) {
        if (!shadersMissingReported_) {
            shadersMissingReported_ = true;
            Log::Warning(LogRenderer,
                         "Distance fields need the distance field compute shaders (recook the "
                         "engine shaders); the scene has no distance fields (reported once)");
        }

        return Result<void>::Success();
    }

    Result<void> shared = Result<void>::Success();
    if (frame.number != preparedFrame_) {
        preparedFrame_ = frame.number;
        graphAtlas_ = GraphTexture{};
        graphAssets_ = GraphBufferView{};
        graphIndirection_ = GraphBufferView{};
        shared = PrepareShared(frame, fields.Streaming());
        if (!shared) {
            graphAtlas_ = GraphTexture{};
        }
    }

    DistanceFieldScene* objects = fields.FindScene(scene);
    if (objects == nullptr) {
        return shared;
    }

    SceneEntry* entry = nullptr;
    for (SceneEntry& existing : scenes_) {
        if (existing.scene == scene) {
            entry = &existing;
        }
    }

    if (entry == nullptr) {
        SceneEntry added;
        added.scene = scene;
        if (auto pushed = scenes_.TryPushBack(added); !pushed) {
            return pushed;
        }

        entry = &scenes_.Last();
    }

    TableUpload upload;
    upload.bytes = engine_compute::BytesOf(objects->Rows());
    upload.dirty = objects->DirtyRows();
    upload.strideBytes = DistanceFieldObjectFloat4Count * sizeof(shader::ShaderFloat4);
    upload.format = graphics::PixelFormat::RGBA32Float;
    upload.name = "DistanceFieldObjects";
    if (auto uploaded = UploadTable(frame, entry->objects, upload); !uploaded) {
        return uploaded;
    }

    objects->MarkUploaded();
    auto view = ImportTable(frame, entry->objects, upload);
    if (!view) {
        return Result<void>::Failure(view.Error());
    }

    entry->view = view.Value();
    entry->objectCount = objects->ObjectCount();
    entry->preparedFrame = frame.number;
    return shared;
}

Result<void> DistanceFieldGpu::PrepareShared(const DistanceFieldGpuFrame& frame,
                                             MeshDistanceFieldStreaming& streaming) noexcept {
    auto state = frame.handles.State(atlas_);
    if (atlas_.IsNull() || !state || state.Value() != RenderResourceState::Ready) {
        // 처음이거나, 자원을 놓았거나, atlas를 만든 그래프가 실패했다. 올라왔다고 적은 mip을 모두
        // 지우고 처음부터 올린다.
        if (!atlas_.IsNull()) {
            Log::Warning(LogRenderer,
                         "The distance field atlas is not ready; every mesh distance field is "
                         "uploaded again");
        }

        streaming.Reset();
        HandBackResource(atlas_, frame.retired, "distance field atlas");
        atlasDepth_ = 0;
        tablesStale_ = true;
    }

    // 갱신이 실패해도 이미 자리를 준 것은 올린다.
    Result<void> updated = streaming.Update();
    if (streaming.AssetRows().IsEmpty()) {
        return updated;
    }

    if (auto prepared = PrepareAtlas(frame, math::Max(streaming.AtlasDepth(), 1u)); !prepared) {
        return prepared;
    }

    const bool changed = !streaming.DirtyAssets().IsEmpty();
    if (auto uploaded = UploadBricks(frame, streaming); !uploaded) {
        return uploaded;
    }

    TableUpload assets;
    assets.bytes = engine_compute::BytesOf(streaming.AssetRows());
    assets.dirty = streaming.DirtyAssets();
    assets.strideBytes = DistanceFieldAssetFloat4Count * sizeof(shader::ShaderFloat4);
    assets.format = graphics::PixelFormat::RGBA32Float;
    assets.name = "DistanceFieldAssets";
    assets.all = tablesStale_;
    TableUpload indirection;
    indirection.bytes = engine_compute::BytesOf(streaming.Indirection());
    indirection.dirty = streaming.DirtyIndirection();
    indirection.strideBytes = sizeof(uint32);
    indirection.format = graphics::PixelFormat::R32Uint;
    indirection.name = "DistanceFieldIndirection";
    indirection.all = tablesStale_;
    if (auto uploaded = UploadTable(frame, assets_, assets); !uploaded) {
        return uploaded;
    }

    if (auto uploaded = UploadTable(frame, indirection_, indirection); !uploaded) {
        return uploaded;
    }

    tablesStale_ = false;
    streaming.MarkUploaded();
    auto assetView = ImportTable(frame, assets_, assets);
    auto indirectionView = ImportTable(frame, indirection_, indirection);
    if (!assetView || !indirectionView) {
        return Result<void>::Failure(!assetView ? assetView.Error() : indirectionView.Error());
    }

    graphAssets_ = assetView.Value();
    graphIndirection_ = indirectionView.Value();
    if (changed) {
        ReportSettled(streaming);
    }

    return updated;
}

Result<void> DistanceFieldGpu::PrepareAtlas(const DistanceFieldGpuFrame& frame,
                                            uint32 depth) noexcept {
    GraphTexture previous;
    if (!atlas_.IsNull()) {
        auto imported = frame.graph.ImportTexture(atlas_, "DistanceFieldAtlas");
        if (!imported) {
            return Result<void>::Failure(imported.Error());
        }

        previous = imported.Value();
        if (depth <= atlasDepth_) {
            graphAtlas_ = previous;
            return Result<void>::Success();
        }
    }

    graphics::TextureDesc desc;
    desc.dimension = graphics::TextureDimension::Texture3D;
    desc.width = DistanceFieldAtlasSide;
    desc.height = DistanceFieldAtlasSide;
    desc.depth = depth * DistanceFieldBrickSize;
    desc.format = graphics::PixelFormat::R8Unorm;
    desc.usage = graphics::TextureUsage::Storage;
    auto created = frame.graph.CreateTexture(desc, "DistanceFieldAtlas");
    if (!created) {
        return Result<void>::Failure(created.Error());
    }

    if (!previous.IsNull()) {
        auto target = DistanceFieldWriteView(frame.graph, created.Value());
        auto* parameters = frame.graph.AllocateParameters<DistanceFieldAtlasCopyParameters>();
        if (!target || parameters == nullptr) {
            return Result<void>::Failure(!target ? target.Error() : ErrorCode::OutOfMemory);
        }

        parameters->distanceFieldCopySource.texture = previous;
        parameters->distanceFieldCopyTarget.view = target.Value();
        if (auto added = engine_compute::AddDispatch(
                frame.graph, frame.cache, frame.shaders, shaders_.copy.entry, *shaders_.copy.map,
                DistanceFieldCopyBindingNames(), parameters, engine_compute::NoConstants{},
                GraphTextureView{},
                ComputeGroupCount{DistanceFieldAtlasBricksPerAxis, DistanceFieldAtlasBricksPerAxis,
                                  atlasDepth_},
                DistanceFieldCopyPassName);
            !added) {
            return added;
        }
    }

    auto exported = frame.graph.ExportTexture(created.Value());
    if (!exported) {
        return Result<void>::Failure(exported.Error());
    }

    HandBackResource(atlas_, frame.retired, "distance field atlas");
    atlas_ = exported.Value();
    atlasDepth_ = depth;
    graphAtlas_ = created.Value();
    return Result<void>::Success();
}

Result<void> DistanceFieldGpu::UploadBricks(const DistanceFieldGpuFrame& frame,
                                            const MeshDistanceFieldStreaming& streaming) noexcept {
    const Span<const uint32> bricks = streaming.UploadBricks();
    if (bricks.IsEmpty()) {
        return Result<void>::Success();
    }

    auto numbers = engine_compute::UploadRawBuffer(frame.graph, engine_compute::BytesOf(bricks),
                                                   "DistanceFieldUploadBricks");
    auto data = engine_compute::UploadRawBuffer(frame.graph, streaming.UploadData(),
                                                "DistanceFieldUploadData");
    auto target = DistanceFieldWriteView(frame.graph, graphAtlas_);
    auto* parameters = frame.graph.AllocateParameters<DistanceFieldAtlasUploadParameters>();
    if (!numbers || !data || !target || parameters == nullptr) {
        return Result<void>::Failure(!numbers  ? numbers.Error()
                                     : !data   ? data.Error()
                                     : !target ? target.Error()
                                               : ErrorCode::OutOfMemory);
    }

    parameters->distanceFieldUploadBricks.view = numbers.Value();
    parameters->distanceFieldUploadData.view = data.Value();
    parameters->distanceFieldUploadTarget.view = target.Value();
    const uint32 count = static_cast<uint32>(bricks.Size());
    DistanceFieldAtlasUploadConstants constants{};
    constants.uploadControl = shader::ShaderUint4{count, 0u, 0u, 0u};
    return engine_compute::AddDispatch(
        frame.graph, frame.cache, frame.shaders, shaders_.upload.entry, *shaders_.upload.map,
        DistanceFieldUploadBindingNames(), parameters, constants, GraphTextureView{},
        WrapGroupCount(count), DistanceFieldUploadPassName);
}

Result<void> DistanceFieldGpu::UploadTable(const DistanceFieldGpuFrame& frame, TableBuffer& table,
                                           const TableUpload& upload) noexcept {
    const uint64 bytes = upload.bytes.Size();
    if (table.handle.IsNull() || bytes > table.capacityBytes) {
        const uint64 limit = uint64{frame.device.Caps().limits.texelBufferElements} *
                             graphics::GetPixelFormatInfo(upload.format).blockBytes;
        if (bytes > limit) {
            if (!tableTooLargeReported_) {
                tableTooLargeReported_ = true;
                Log::Error(LogRenderer,
                           "{Name} needs {Bytes} bytes and the device allows {Limit}; the scene "
                           "has no distance fields (reported once)",
                           upload.name, bytes, limit);
            }

            return Result<void>::Failure(ErrorCode::CapacityExceeded);
        }

        uint64 capacity = MinimumDistanceFieldTableBytes;
        while (capacity < bytes) {
            capacity *= 2;
        }

        capacity = math::Min(capacity, limit);
        Array<uint8> contents(*allocator_);
        if (auto sized = contents.TryResize(static_cast<usize>(capacity)); !sized) {
            return sized;
        }

        platform::MemoryZero(contents.Data(), contents.Size());
        if (bytes != 0) {
            platform::MemoryCopy(contents.Data(), upload.bytes.Data(), upload.bytes.Size());
        }

        auto created =
            CreateOwnedBuffer(frame.device, frame.handles, graphics::BufferUsage::ShaderRead,
                              contents.View(), upload.name);
        if (!created) {
            return Result<void>::Failure(created.Error());
        }

        HandBackResource(table.handle, frame.retired, upload.name);
        table.handle = created.Value();
        table.capacityBytes = capacity;
        return Result<void>::Success();
    }

    auto buffer = frame.handles.Buffer(table.handle);
    if (!buffer) {
        return Result<void>::Failure(buffer.Error());
    }

    if (upload.all) {
        return bytes == 0 ? Result<void>::Success()
                          : frame.device.UpdateBuffer(buffer.Value(), 0, upload.bytes);
    }

    for (const ElementRange& range : upload.dirty) {
        // 표가 줄었으면 그 밖의 구간은 읽는 곳이 없다.
        const uint64 first = uint64{range.first} * upload.strideBytes;
        const uint64 end = math::Min(first + uint64{range.count} * upload.strideBytes, bytes);
        if (first >= end) {
            continue;
        }

        if (auto updated = frame.device.UpdateBuffer(
                buffer.Value(), first,
                Span<const uint8>(upload.bytes.Data() + first, static_cast<usize>(end - first)));
            !updated) {
            return updated;
        }
    }

    return Result<void>::Success();
}

Result<GraphBufferView> DistanceFieldGpu::ImportTable(const DistanceFieldGpuFrame& frame,
                                                      const TableBuffer& table,
                                                      const TableUpload& upload) noexcept {
    auto imported = frame.graph.ImportBuffer(table.handle, upload.name);
    if (!imported) {
        return Result<GraphBufferView>::Failure(imported.Error());
    }

    graphics::BufferViewDesc view;
    view.format = upload.format;
    return frame.graph.CreateBufferView(imported.Value(), view);
}

void DistanceFieldGpu::ReportSettled(const MeshDistanceFieldStreaming& streaming) noexcept {
    const MeshDistanceFieldStreamingStats stats = streaming.Stats();
    if (stats.pendingReads != 0 || stats.completeAssets != stats.activeAssets ||
        (stats.activeAssets == reportedAssets_ && stats.bricks == reportedBricks_)) {
        return;
    }

    reportedAssets_ = stats.activeAssets;
    reportedBricks_ = stats.bricks;
    Log::Info(LogRenderer,
              "Scene distance fields: {Assets} meshes, {Bricks} bricks, atlas depth {Depth} bricks",
              stats.activeAssets, stats.bricks, atlasDepth_);
}

bool DistanceFieldGpu::FindBinding(RenderSceneId scene, DistanceFieldBinding& out) const noexcept {
    out = DistanceFieldBinding{};
    if (graphAtlas_.IsNull() || graphAssets_.IsNull() || graphIndirection_.IsNull()) {
        return false;
    }

    for (const SceneEntry& entry : scenes_) {
        if (entry.scene == scene && entry.preparedFrame == preparedFrame_) {
            out.objects = entry.view;
            out.assets = graphAssets_;
            out.indirection = graphIndirection_;
            out.atlas = graphAtlas_;
            out.objectCount = entry.objectCount;
            return true;
        }
    }

    return false;
}

Result<void> DistanceFieldGpu::RecordSample(const DistanceFieldGpuFrame& frame, RenderSceneId scene,
                                            GraphBufferView inputs, uint32 count,
                                            GraphBufferView results) noexcept {
    DistanceFieldBinding binding;
    if (shaders_.sample.map == nullptr || !FindBinding(scene, binding)) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    if (count == 0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto* parameters = frame.graph.AllocateParameters<DistanceFieldSampleParameters>();
    if (parameters == nullptr) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    FillDistanceFieldBinding(binding, *parameters);
    parameters->distanceFieldSampleInputs.view = inputs;
    parameters->distanceFieldSampleResults.view = results;
    DistanceFieldSampleConstants constants{};
    constants.sampleControl = shader::ShaderUint4{count, 0u, 0u, 0u};
    return engine_compute::AddDispatch(
        frame.graph, frame.cache, frame.shaders, shaders_.sample.entry, *shaders_.sample.map,
        DistanceFieldSampleBindingNames(), parameters, constants, GraphTextureView{},
        WrapGroupCount(GroupsFor(count, DistanceFieldSampleGroupSize)),
        DistanceFieldSamplePassName);
}

Result<void> DistanceFieldGpu::RecordTrace(const DistanceFieldGpuFrame& frame, RenderSceneId scene,
                                           GraphBufferView inputs, uint32 count,
                                           GraphBufferView results) noexcept {
    DistanceFieldBinding binding;
    if (shaders_.trace.map == nullptr || !FindBinding(scene, binding)) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    if (count == 0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto* parameters = frame.graph.AllocateParameters<DistanceFieldTraceSampleParameters>();
    if (parameters == nullptr) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    FillDistanceFieldBinding(binding, *parameters);
    parameters->distanceFieldTraceInputs.view = inputs;
    parameters->distanceFieldTraceResults.view = results;
    DistanceFieldSampleConstants constants{};
    constants.sampleControl = shader::ShaderUint4{count, 0u, 0u, 0u};
    return engine_compute::AddDispatch(
        frame.graph, frame.cache, frame.shaders, shaders_.trace.entry, *shaders_.trace.map,
        DistanceFieldTraceBindingNames(), parameters, constants, GraphTextureView{},
        WrapGroupCount(GroupsFor(count, DistanceFieldSampleGroupSize)), DistanceFieldTracePassName);
}

void DistanceFieldGpu::RemoveScene(RenderSceneId scene, Array<RenderHandle>& retired) noexcept {
    for (usize index = 0; index < scenes_.Size(); ++index) {
        if (scenes_[index].scene == scene) {
            HandBackResource(scenes_[index].objects.handle, retired, "DistanceFieldObjects");
            (void)scenes_.TryRemoveAt(index);
            return;
        }
    }
}

void DistanceFieldGpu::Release(Array<RenderHandle>& retired) noexcept {
    for (SceneEntry& entry : scenes_) {
        HandBackResource(entry.objects.handle, retired, "DistanceFieldObjects");
    }

    scenes_.Clear();
    HandBackResource(atlas_, retired, "distance field atlas");
    HandBackResource(assets_.handle, retired, "DistanceFieldAssets");
    HandBackResource(indirection_.handle, retired, "DistanceFieldIndirection");
    assets_ = TableBuffer{};
    indirection_ = TableBuffer{};
    atlasDepth_ = 0;
    graphAtlas_ = GraphTexture{};
    graphAssets_ = GraphBufferView{};
    graphIndirection_ = GraphBufferView{};
    preparedFrame_ = NumericLimits<uint64>::Max();
    tablesStale_ = false;
    reportedAssets_ = 0;
    reportedBricks_ = 0;
}

} // namespace rocks::render

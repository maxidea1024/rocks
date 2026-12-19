#include <Renderer/RendererGpu.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Move.h>
#include <Graphics/Device.h>
#include <Platform/Atomics.h>
#include <RenderBase/ClearResources.h>
#include <RenderBase/ComputeDispatch.h>
#include <RenderBase/ShaderParameters.h>
#include <RenderBase/ShaderSet.h>
#include <RenderGraph/GraphParameterCollector.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/RenderSparseVolumeTextureTable.h>
#include <Renderer/Renderer.h>
#include <Renderer/RendererLog.h>
#include <Renderer/SparseVolumeTextureGpu.h>
#include <RendererShaders/RendererShaderParameters.h>
#include <RendererShaders/RendererShaderParameters.shaderparams.h>
#include <RendererShaders/RendererShaderTypes.h>

// sparse volume texture GPU 자원이다(Docs/Design/Renderer 48.8절 4–9 — UE
// SparseVolumeTextureStreamingManager.cpp AddInternal·root 올리기, UpdateSparseVolumeTexture.usf).
// 장면 그래프 맨 앞에서 렌더러 전역 SVT 테이블을 따라 GPU 자원을 만들거나(page table 지우기 → tile
// 올리기 → page table 갱신) 들이고, 지운 행의 자원을 retired로 넘긴다.
namespace rocks::render {

namespace {

TraceScopeName SparseVolumeTextureClearPassName("Renderer.SparseVolumeTextureClear");
TraceScopeName SparseVolumeTextureUploadPassName("Renderer.SparseVolumeTextureUpload");
TraceScopeName SparseVolumeTexturePageTablePassName("Renderer.SparseVolumeTexturePageTable");

// 올리기 CS의 이름 표다(버퍼 view slot 0–3 대상 좌표·occupancy·시작 voxel·voxel 바이트, 쓰기
// 텍스처 slot 0 tile 텍스처 — 원문 선언).
graphics::PipelineBindingNames SparseVolumeTextureUploadBindingNames() noexcept {
    graphics::PipelineBindingNames names;
    names.bufferViews[0] = SparseVolumeUploadDstCoordsName;
    names.bufferViews[1] = SparseVolumeUploadOccupancyName;
    names.bufferViews[2] = SparseVolumeUploadVoxelStartsName;
    names.bufferViews[3] = SparseVolumeUploadVoxelsName;
    names.writableTextures[0] = SparseVolumeTextureUploadTargetName;
    return names;
}

// page table 갱신 CS의 이름 표다(버퍼 view slot 0 갱신, 쓰기 텍스처 slot 0 page table mip).
graphics::PipelineBindingNames SparseVolumeTexturePageTableBindingNames() noexcept {
    graphics::PipelineBindingNames names;
    names.bufferViews[0] = SparseVolumePageTableUpdatesName;
    names.writableTextures[0] = SparseVolumePageTableName;
    return names;
}

// page table mip 크기다(max(1, 해상도 >> mip)).
IntVec3 SparseVolumePageTableMipSize(const IntVec3& resolution, uint32 mip) noexcept {
    const auto axis = [mip](int32 value) noexcept {
        const int32 shifted = value >> mip;
        return shifted > 0 ? shifted : 1;
    };
    return IntVec3(axis(resolution.x), axis(resolution.y), axis(resolution.z));
}

// raw 읽기 버퍼를 만들어 올린다(빈 데이터는 0 word 하나 — 버퍼 크기는 0일 수 없다).
Result<GraphBufferView> UploadSparseVolumeRawBuffer(RenderGraph& graph, Span<const uint8> bytes,
                                                    const char* name) noexcept {
    static const uint32 Zero = 0;
    const Span<const uint8> data =
        bytes.IsEmpty() ? Span<const uint8>(reinterpret_cast<const uint8*>(&Zero), sizeof(Zero))
                        : bytes;
    graphics::BufferDesc desc;
    desc.size = data.Size();
    desc.usage = graphics::BufferUsage::ShaderRead | graphics::BufferUsage::Raw;
    auto buffer = graph.CreateBuffer(desc, name);
    if (!buffer) {
        return Result<GraphBufferView>::Failure(buffer.Error());
    }

    if (auto uploaded = graph.UploadBuffer(buffer.Value(), data); !uploaded) {
        return Result<GraphBufferView>::Failure(uploaded.Error());
    }

    graphics::BufferViewDesc view;
    view.kind = graphics::BufferViewKind::Raw;
    view.access = graphics::ViewAccess::Read;
    return graph.CreateBufferView(buffer.Value(), view);
}

template <typename T>
Span<const uint8> SparseVolumeBytes(Span<const T> values) noexcept {
    return Span<const uint8>(reinterpret_cast<const uint8*>(values.Data()),
                             values.Size() * sizeof(T));
}

// 엔진 CS 한 번(올리기·page table 갱신)의 기록이다. 쓰기 텍스처는 slot 0에 직접 묶는다.
template <typename Parameters, typename Constants>
struct SparseVolumeDispatchRecord {
    const ShaderResourceMap* resourceMap = nullptr;
    const Parameters* parameters = nullptr;
    graphics::PipelineHandle pipeline;
    Constants constants{};
    GraphTextureView target;
    ComputeGroupCount groups;
    uint32* failures = nullptr;
};

// 엔진 CS 하나를 넣는다(target은 쓰기 slot 0 — 파라미터가 묶지 않을 때). 파이프라인을 만들지
// 못하면 Log Error와 그 오류다.
template <typename Parameters, typename Constants>
Result<void> AddSparseVolumeDispatch(RenderGraph& graph, PipelineCache& cache, ShaderSet& shaders,
                                     uint32 entry, const ShaderResourceMap& resourceMap,
                                     const graphics::PipelineBindingNames& names,
                                     const Parameters* parameters, const Constants& constants,
                                     GraphTextureView target, ComputeGroupCount groups,
                                     TraceScopeName& name) noexcept {
    ComputePipelineRequest request;
    request.set = &shaders;
    request.computeEntry = entry;
    request.state.drawConstantBytes = sizeof(Constants);
    request.state.bindings = names;
    auto pipeline = cache.FindOrCreate(request);
    if (!pipeline) {
        Log::Error(LogRenderer,
                   "Renderer sparse volume texture pipeline could not be created: {Error}",
                   ErrorCodeName(pipeline.Error()));
        return Result<void>::Failure(pipeline.Error());
    }

    auto failures = graph.Arena().TryNew<uint32>(0u);
    if (!failures) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    GraphPassAccesses accesses(graph);
    if (auto collected = CollectGraphPassAccesses(accesses, GraphPassKind::Compute,
                                                  shader::ShaderParameterLayoutOf<Parameters>(),
                                                  parameters, &resourceMap);
        !collected) {
        return collected;
    }

    if (!target.IsNull()) {
        accesses.TextureView(target, graphics::ResourceAccess::UavCompute);
    }

    SparseVolumeDispatchRecord<Parameters, Constants> record;
    record.resourceMap = &resourceMap;
    record.parameters = parameters;
    record.pipeline = pipeline.Value();
    record.constants = constants;
    record.target = target;
    record.groups = groups;
    record.failures = failures.Value();
    auto added = graph.AddPass(
        name, GraphPassKind::Compute, GraphPassFlags::None, accesses,
        [record](GraphPassContext& pass) noexcept {
            graphics::CommandContext& commands = pass.Commands();
            commands.SetPipeline(record.pipeline);
            if (!pass.SetParameters(*record.resourceMap, record.parameters) ||
                !commands.SetDrawConstants(graphics::DrawConstantBytes(record.constants))) {
                // 틀린 값을 조용히 쓰지 않는다(그래프마다 Error 한 번 — 내용은 정의되지 않는다).
                if (platform::AtomicFetchAdd(record.failures, 1u) == 0) {
                    Log::Error(LogRenderer,
                               "Renderer sparse volume texture update could not bind its "
                               "resources; the texture contents are undefined");
                }

                return;
            }

            if (!record.target.IsNull()) {
                commands.SetWritableTexture(0, pass.View(record.target));
            }

            commands.Dispatch(record.groups.x, record.groups.y, record.groups.z);
        });
    return added ? Result<void>::Success() : Result<void>::Failure(added.Error());
}

// page table mip 하나를 0(null tile)으로 지우는 pass다.
Result<void> AddSparseVolumePageTableClear(RenderGraph& graph, graphics::Device& device,
                                           ShaderSet& shaders, PipelineCache& cache,
                                           GraphTextureView target, const IntVec3& size) noexcept {
    auto failures = graph.Arena().TryNew<uint32>(0u);
    if (!failures) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    WritableTextureRegion region;
    region.width = uint32(size.x);
    region.height = uint32(size.y);
    region.depth = uint32(size.z);
    graphics::Device* devicePointer = &device;
    ShaderSet* shaderSet = &shaders;
    PipelineCache* pipelines = &cache;
    uint32* failed = failures.Value();
    GraphPassAccesses accesses(graph);
    accesses.TextureView(target, graphics::ResourceAccess::UavCompute);
    auto added = graph.AddPass(
        SparseVolumeTextureClearPassName, GraphPassKind::Compute, GraphPassFlags::None, accesses,
        [devicePointer, shaderSet, pipelines, target, region,
         failed](GraphPassContext& pass) noexcept {
            auto cleared =
                ClearWritableTexture(*devicePointer, pass.Commands(), *shaderSet, *pipelines,
                                     pass.View(target), ClearValue::Uint(0, 0, 0, 0), region);
            if (!cleared && platform::AtomicFetchAdd(failed, 1u) == 0) {
                Log::Error(LogRenderer,
                           "Renderer sparse volume texture page table could not be cleared "
                           "({Error}); its contents are undefined",
                           ErrorCodeName(cleared.Error()));
            }
        });
    return added ? Result<void>::Success() : Result<void>::Failure(added.Error());
}

} // namespace

bool SparseVolumeTextureUploadFormatOf(graphics::PixelFormat attributeFormat,
                                       SparseVolumeTextureUploadFormat& out) noexcept {
    switch (attributeFormat) {
    case graphics::PixelFormat::R8Unorm:
        out = SparseVolumeTextureUploadFormat::R8;
        return true;
    case graphics::PixelFormat::RG8Unorm:
        out = SparseVolumeTextureUploadFormat::Rg8;
        return true;
    case graphics::PixelFormat::RGBA8Unorm:
    case graphics::PixelFormat::BGRA8Unorm:
        out = SparseVolumeTextureUploadFormat::Rgba8;
        return true;
    case graphics::PixelFormat::R16Float:
        out = SparseVolumeTextureUploadFormat::R16f;
        return true;
    case graphics::PixelFormat::RG16Float:
        out = SparseVolumeTextureUploadFormat::Rg16f;
        return true;
    case graphics::PixelFormat::RGBA16Float:
        out = SparseVolumeTextureUploadFormat::Rgba16f;
        return true;
    case graphics::PixelFormat::R32Float:
        out = SparseVolumeTextureUploadFormat::R32f;
        return true;
    case graphics::PixelFormat::RG32Float:
        out = SparseVolumeTextureUploadFormat::Rg32f;
        return true;
    case graphics::PixelFormat::RGBA32Float:
        out = SparseVolumeTextureUploadFormat::Rgba32f;
        return true;
    case graphics::PixelFormat::RGB10A2Unorm:
        out = SparseVolumeTextureUploadFormat::Rgb10a2;
        return true;
    case graphics::PixelFormat::RG11B10Ufloat:
        out = SparseVolumeTextureUploadFormat::R11g11b10f;
        return true;
    default:
        return false;
    }
}

Result<void> OpenSparseVolumeTextureShaders(Allocator& allocator, ShaderSet& shaders,
                                            SparseVolumeTextureShaders& out) noexcept {
    SparseVolumeTextureShaders opened;
    const auto build = [&](uint32 entry, const shader::ShaderParameterLayout& layout,
                           const graphics::PipelineBindingNames& names,
                           UniquePtr<ShaderResourceMap>& map) noexcept -> Result<void> {
        const shader::ShaderBindingLayout* stages[] = {shaders.BindingLayout(entry)};
        const char* reason = nullptr;
        auto built = ShaderResourceMap::Build(allocator, layout, stages, names, &reason);
        if (!built) {
            Log::Error(LogRenderer, "Renderer sparse volume texture resource map failed: {Reason}",
                       reason != nullptr ? reason : "no reason");
            return Result<void>::Failure(built.Error());
        }

        auto owned = UniquePtr<ShaderResourceMap>::TryMake(allocator, Move(built.Value()));
        if (!owned) {
            return Result<void>::Failure(owned.Error());
        }

        map = Move(owned.Value());
        return Result<void>::Success();
    };

    auto pageTable = shaders.FindEntry(SparseVolumeTexturePageTableUpdateComputeType.hash,
                                       shader::NoVertexInputType);
    if (!pageTable) {
        return Result<void>::Failure(pageTable.Error());
    }

    if (auto built =
            build(pageTable.Value(),
                  shader::ShaderParameterLayoutOf<SparseVolumeTexturePageTableUpdateParameters>(),
                  SparseVolumeTexturePageTableBindingNames(), opened.pageTableMap);
        !built) {
        return built;
    }

    opened.pageTableEntry = pageTable.Value();
    // 올리기 퍼뮤테이션은 형식마다다(GLES는 넷만 — 없으면 그 형식 SVT를 만들지 않는다).
    for (uint32 format = 0; format < SparseVolumeTextureUploadFormatCount; ++format) {
        auto found = shaders.FindEntry(SparseVolumeTextureUploadTilesComputeType.hash,
                                       shader::NoVertexInputType, format);
        if (!found) {
            continue;
        }

        if (auto built =
                build(found.Value(),
                      shader::ShaderParameterLayoutOf<SparseVolumeTextureUploadParameters>(),
                      SparseVolumeTextureUploadBindingNames(), opened.uploadMaps[format]);
            !built) {
            return built;
        }

        opened.uploadEntries[format] = found.Value();
    }

    out = Move(opened);
    return Result<void>::Success();
}

bool RendererGpu::FindSparseVolumeTextureBinding(RenderSparseVolumeTextureId id, uint32 frame,
                                                 SparseVolumeTextureBinding& out) const noexcept {
    out = SparseVolumeTextureBinding{};
    const RenderSparseVolumeTexture* svt = renderer_->SparseVolumeTextures().Find(id);
    if (svt == nullptr || frame >= svt->frames.Size() ||
        id.slot.index >= sparseVolumeTextureGpu_.Size()) {
        return false;
    }

    const SparseVolumeTextureGpuEntry* entry = sparseVolumeTextureGpu_[id.slot.index].Get();
    if (entry == nullptr || entry->unavailable || entry->revision != svt->revision ||
        frame >= entry->graphPageTables.Size() || entry->graphPageTables[frame].IsNull()) {
        return false;
    }

    out.pageTable = entry->graphPageTables[frame];
    out.tileA = !entry->graphTiles[0].IsNull() ? entry->graphTiles[0] : sparseVolumeTextureBlack_;
    out.tileB = !entry->graphTiles[1].IsNull() ? entry->graphTiles[1] : sparseVolumeTextureBlack_;
    const RenderSparseVolumeTextureFrame& frameData = svt->frames[frame];
    out.packed = MakeSparseVolumeTexturePackedUniforms(
        svt->volumeResolution, frameData.pageTableAabbMin, entry->tileTextureVoxels, frame,
        frameData.MipCount());
    return true;
}

const SparseVolumeTextureGpuEntry*
RendererGpu::SparseVolumeTextureGpuAt(uint32 index) const noexcept {
    return index < sparseVolumeTextureGpu_.Size() ? sparseVolumeTextureGpu_[index].Get() : nullptr;
}

void RendererGpu::ReleaseSparseVolumeTextureGpu(SparseVolumeTextureGpuEntry& entry,
                                                Array<RenderHandle>& retired) noexcept {
    const auto release = [&retired](RenderHandle& handle) noexcept {
        if (handle.IsNull()) {
            return;
        }

        if (auto pushed = retired.TryPushBack(handle); !pushed) {
            Log::Error(LogRenderer, "Renderer sparse volume texture handle could not be handed "
                                    "back for retire");
        }

        handle = RenderHandle{};
    };
    for (RenderHandle& handle : entry.tiles) {
        release(handle);
    }

    for (RenderHandle& handle : entry.pageTables) {
        release(handle);
    }

    entry.pageTables.Clear();
    entry.graphPageTables.Clear();
    entry.graphTiles[0] = GraphTexture{};
    entry.graphTiles[1] = GraphTexture{};
}

Result<void> RendererGpu::PrepareSparseVolumeTextures(graphics::Device& device,
                                                      const RenderHandleTable& handles,
                                                      RenderGraph& graph, PipelineCache& cache,
                                                      Array<RenderHandle>& retired) noexcept {
    sparseVolumeTextureBlack_ = GraphTexture{};
    const RenderSparseVolumeTextureTable& table = renderer_->SparseVolumeTextures();
    const bool enabled = renderer_->SparseVolumeTexturesEnabled();
    // 지운 행·바뀐 행·꺼진 설정의 자원을 놓는다.
    for (uint32 index = 0; index < sparseVolumeTextureGpu_.Size(); ++index) {
        UniquePtr<SparseVolumeTextureGpuEntry>& entry = sparseVolumeTextureGpu_[index];
        if (entry == nullptr) {
            continue;
        }

        const RenderSparseVolumeTexture* svt = table.AtIndex(index);
        if (enabled && svt != nullptr && svt->revision == entry->revision) {
            continue;
        }

        ReleaseSparseVolumeTextureGpu(*entry, retired);
        entry = UniquePtr<SparseVolumeTextureGpuEntry>();
    }

    if (!enabled || table.LiveCount() == 0) {
        return Result<void>::Success();
    }

    if (!sparseVolumeTextureShaders_.IsOpen()) {
        if (!sparseVolumeTextureShadersMissingReported_) {
            sparseVolumeTextureShadersMissingReported_ = true;
            Log::Warning(LogRenderer,
                         "Renderer sparse volume textures need the sparse volume texture compute "
                         "shaders (recook the engine shaders); sparse volume textures have no "
                         "binding (reported once)");
        }

        return Result<void>::Success();
    }

    if (auto reserved = sparseVolumeTextureGpu_.TryEnsureCapacity(table.IndexCount()); !reserved) {
        return reserved;
    }

    while (sparseVolumeTextureGpu_.Size() < table.IndexCount()) {
        (void)sparseVolumeTextureGpu_.TryPushBack(UniquePtr<SparseVolumeTextureGpuEntry>());
    }

    bool needsBlack = false;
    for (uint32 index = 0; index < table.IndexCount(); ++index) {
        const RenderSparseVolumeTexture* svt = table.AtIndex(index);
        if (svt == nullptr) {
            continue;
        }

        UniquePtr<SparseVolumeTextureGpuEntry>& slot = sparseVolumeTextureGpu_[index];
        if (slot != nullptr && !slot->unavailable) {
            if (auto imported = ImportSparseVolumeTextureGpu(handles, graph, *svt, *slot);
                !imported) {
                if (imported.Error() != ErrorCode::NotFound) {
                    return imported;
                }

                // 장치 자원이 이어지지 않았다(앞 그래프 실패): 놓고 다시 만든다.
                Log::Warning(LogRenderer,
                             "Sparse volume texture {Index}:{Generation} resources are not ready; "
                             "they are rebuilt",
                             svt->id.slot.index, svt->id.slot.generation);
                ReleaseSparseVolumeTextureGpu(*slot, retired);
                slot = UniquePtr<SparseVolumeTextureGpuEntry>();
            }
        }

        if (slot == nullptr) {
            auto made = UniquePtr<SparseVolumeTextureGpuEntry>::TryMake(*allocator_, *allocator_);
            if (!made) {
                return Result<void>::Failure(made.Error());
            }

            slot = Move(made.Value());
            slot->revision = svt->revision;
            if (auto created = CreateSparseVolumeTextureGpu(device, graph, cache, *svt, *slot);
                !created) {
                // 그래프에 반쯤 선언한 자원은 내보내지 않았으므로 그래프와 함께 사라진다.
                slot = UniquePtr<SparseVolumeTextureGpuEntry>();
                return created;
            }
        }

        if (!slot->unavailable && (slot->graphTiles[0].IsNull() || slot->graphTiles[1].IsNull())) {
            needsBlack = true;
        }
    }

    if (needsBlack) {
        // 없는 속성이 읽는 내장 검정 3D 텍스처다(48.8절 9 — 1×1×1 RGBA8Unorm 0).
        graphics::TextureDesc desc;
        desc.dimension = graphics::TextureDimension::Texture3D;
        desc.width = 1;
        desc.height = 1;
        desc.depth = 1;
        desc.format = graphics::PixelFormat::RGBA8Unorm;
        desc.usage = graphics::TextureUsage::Sampled;
        auto black = graph.CreateTexture(desc, "SparseVolumeTextureBlack");
        if (!black) {
            return Result<void>::Failure(black.Error());
        }

        const uint8 zero[4] = {};
        if (auto uploaded = graph.UploadTexture(black.Value(), 0, Span<const uint8>(zero, 4));
            !uploaded) {
            return uploaded;
        }

        sparseVolumeTextureBlack_ = black.Value();
    }

    return Result<void>::Success();
}

Result<void>
RendererGpu::ImportSparseVolumeTextureGpu(const RenderHandleTable& handles, RenderGraph& graph,
                                          const RenderSparseVolumeTexture& svt,
                                          SparseVolumeTextureGpuEntry& entry) noexcept {
    const auto ready = [&handles](RenderHandle handle) noexcept {
        auto state = handles.State(handle);
        return state && state.Value() == RenderResourceState::Ready;
    };
    for (const RenderHandle handle : entry.tiles) {
        if (!handle.IsNull() && !ready(handle)) {
            return Result<void>::Failure(ErrorCode::NotFound);
        }
    }

    for (const RenderHandle handle : entry.pageTables) {
        if (!ready(handle)) {
            return Result<void>::Failure(ErrorCode::NotFound);
        }
    }

    for (int32 attribute = 0; attribute < graphics::SparseVolumeAttributeCount; ++attribute) {
        entry.graphTiles[attribute] = GraphTexture{};
        if (entry.tiles[attribute].IsNull()) {
            continue;
        }

        auto imported = graph.ImportTexture(entry.tiles[attribute], "SparseVolumeTextureTiles");
        if (!imported) {
            return Result<void>::Failure(imported.Error());
        }

        entry.graphTiles[attribute] = imported.Value();
    }

    for (usize frame = 0; frame < entry.pageTables.Size(); ++frame) {
        GraphImportOptions options;
        options.mipLevels = svt.frames[frame].MipCount();
        auto imported =
            graph.ImportTexture(entry.pageTables[frame], "SparseVolumeTexturePageTable", options);
        if (!imported) {
            return Result<void>::Failure(imported.Error());
        }

        entry.graphPageTables[frame] = imported.Value();
    }

    return Result<void>::Success();
}

Result<void> RendererGpu::CreateSparseVolumeTextureGpu(
    graphics::Device& device, RenderGraph& graph, PipelineCache& cache,
    const RenderSparseVolumeTexture& svt, SparseVolumeTextureGpuEntry& entry) noexcept {
    // 만들 수 없으면 행마다 Warning 한 번이고 binding이 없다(D8 — 조용한 대체 없음).
    const auto unavailable = [&svt, &entry](const char* reason) noexcept {
        entry.unavailable = true;
        Log::Warning(LogRenderer,
                     "Sparse volume texture {Index}:{Generation} is not created: {Reason}; it has "
                     "no binding",
                     svt.id.slot.index, svt.id.slot.generation, reason);
        return Result<void>::Success();
    };

    // 형식·장치 능력(48.8절 4)이다.
    const graphics::PixelFormat formats[graphics::SparseVolumeAttributeCount] = {svt.formatA,
                                                                                 svt.formatB};
    SparseVolumeTextureUploadFormat uploads[graphics::SparseVolumeAttributeCount] = {};
    uint32 maxVoxelBytes = 1;
    for (int32 attribute = 0; attribute < graphics::SparseVolumeAttributeCount; ++attribute) {
        if (formats[attribute] == graphics::PixelFormat::Unknown) {
            continue;
        }

        if (!SparseVolumeTextureUploadFormatOf(formats[attribute], uploads[attribute])) {
            return unavailable("its attribute format is not a sparse volume texture format");
        }

        const graphics::PixelFormat tileFormat = SparseVolumeTileTextureFormat(formats[attribute]);
        if (!graphics::HasPixelFormatCaps(device.GetPixelFormatCaps(tileFormat),
                                          graphics::PixelFormatCaps::Texture3D |
                                              graphics::PixelFormatCaps::Filterable |
                                              graphics::PixelFormatCaps::StorageWrite)) {
            return unavailable("the device cannot write or filter its tile texture format");
        }

        if (sparseVolumeTextureShaders_.uploadMaps[uint32(uploads[attribute])] == nullptr) {
            return unavailable("the engine shader set has no upload shader for its format");
        }

        const uint32 bytes = graphics::SparseVolumeVoxelBytes(formats[attribute]);
        maxVoxelBytes = bytes > maxVoxelBytes ? bytes : maxVoxelBytes;
    }

    if (!graphics::HasPixelFormatCaps(device.GetPixelFormatCaps(graphics::PixelFormat::R32Uint),
                                      graphics::PixelFormatCaps::Texture3D |
                                          graphics::PixelFormatCaps::StorageWrite)) {
        return unavailable("the device cannot write R32Uint 3D page tables");
    }

    // tile 풀(48.8절 5)이다.
    const bool allMips = svt.residency == RenderSparseVolumeTextureResidency::AllMips;
    uint32 rootTiles = 0;
    uint32 maxFrameTiles = 0;
    uint64 allTiles = 0;
    const uint32 maxTexture3D = device.Caps().limits.textureSize3D;
    for (const RenderSparseVolumeTextureFrame& frame : svt.frames) {
        rootTiles += frame.firstStreamingTile;
        maxFrameTiles = frame.TileCount() > maxFrameTiles ? frame.TileCount() : maxFrameTiles;
        allTiles += frame.TileCount();
        const IntVec3& resolution = frame.pageTableResolution;
        if (uint32(resolution.x) > maxTexture3D || uint32(resolution.y) > maxTexture3D ||
            uint32(resolution.z) > maxTexture3D) {
            return unavailable("its page table is larger than the device 3D texture limit");
        }
    }

    const uint64 needed = 1 + (allMips ? allTiles : rootTiles);
    const uint32 capacity =
        allMips ? (allTiles + 1 > 0xFFFFFFFFull ? 0xFFFFFFFFu : uint32(allTiles + 1))
                : SparseVolumeTileCapacity(rootTiles, maxFrameTiles, uint32(svt.frames.Size()),
                                           svt.streamingPoolSizeFactor);
    const SparseVolumeTileTextureSize size =
        SparseVolumeTileTextureResolution(capacity, maxVoxelBytes);
    if (size.clamped) {
        Log::Warning(LogRenderer,
                     "Sparse volume texture {Index}:{Generation} needs {Capacity} tiles; the tile "
                     "texture is clamped to {Clamped} tiles",
                     svt.id.slot.index, svt.id.slot.generation, capacity, size.Capacity());
    }

    if (needed > size.Capacity()) {
        return unavailable("its tiles do not fit in the largest possible tile texture");
    }

    const IntVec3 voxels = size.tiles * graphics::SparseVolumeTilePaddedSize;
    if (uint32(voxels.x) > maxTexture3D || uint32(voxels.y) > maxTexture3D ||
        uint32(voxels.z) > maxTexture3D) {
        return unavailable("its tile texture is larger than the device 3D texture limit");
    }

    entry.tileTextureTiles = size.tiles;
    entry.tileTextureVoxels = voxels;
    for (int32 attribute = 0; attribute < graphics::SparseVolumeAttributeCount; ++attribute) {
        if (formats[attribute] == graphics::PixelFormat::Unknown) {
            continue;
        }

        graphics::TextureDesc desc;
        desc.dimension = graphics::TextureDimension::Texture3D;
        desc.width = uint32(voxels.x);
        desc.height = uint32(voxels.y);
        desc.depth = uint32(voxels.z);
        desc.format = SparseVolumeTileTextureFormat(formats[attribute]);
        desc.usage = graphics::TextureUsage::Storage;
        auto texture = graph.CreateTexture(desc, "SparseVolumeTextureTiles");
        if (!texture) {
            return Result<void>::Failure(texture.Error());
        }

        entry.graphTiles[attribute] = texture.Value();
    }

    if (auto reserved = entry.pageTables.TryReserve(svt.frames.Size()); !reserved) {
        return reserved;
    }

    if (auto sized = entry.graphPageTables.TryResize(svt.frames.Size()); !sized) {
        return sized;
    }

    for (usize frame = 0; frame < svt.frames.Size(); ++frame) {
        const RenderSparseVolumeTextureFrame& data = svt.frames[frame];
        graphics::TextureDesc desc;
        desc.dimension = graphics::TextureDimension::Texture3D;
        desc.width = uint32(data.pageTableResolution.x);
        desc.height = uint32(data.pageTableResolution.y);
        desc.depth = uint32(data.pageTableResolution.z);
        desc.format = graphics::PixelFormat::R32Uint;
        desc.usage = graphics::TextureUsage::Storage;
        desc.mipLevels = data.MipCount();
        auto texture = graph.CreateTexture(desc, "SparseVolumeTexturePageTable");
        if (!texture) {
            return Result<void>::Failure(texture.Error());
        }

        entry.graphPageTables[frame] = texture.Value();
        for (uint32 mip = 0; mip < data.MipCount(); ++mip) {
            graphics::TextureViewDesc write;
            write.firstMip = mip;
            write.mipCount = 1;
            write.access = graphics::ViewAccess::ReadWrite;
            auto view = graph.CreateTextureView(texture.Value(), write);
            if (!view) {
                return Result<void>::Failure(view.Error());
            }

            if (auto cleared = AddSparseVolumePageTableClear(
                    graph, device, *shaders_, cache, view.Value(),
                    SparseVolumePageTableMipSize(data.pageTableResolution, mip));
                !cleared) {
                return cleared;
            }
        }
    }

    // 올리기 묶음과 page table 갱신이다(48.8절 5–7): slot 0 null, 프레임마다 root tile, AllMips면
    // 그 뒤 프레임 순·tile 순.
    SparseVolumeTileUploadBatch batch(*allocator_);
    batch.Reset(svt.formatA, svt.formatB);
    if (auto added = batch.AddNullTile(0); !added) {
        return added;
    }

    Array<uint32> entries(*allocator_);
    Array<uint8> resident(*allocator_);
    Array<uint8> residentPages(*allocator_);
    Array<SparseVolumePageTableUpdate> updates(*allocator_);
    Array<uint32> updateWords(*allocator_);
    // 프레임·mip마다 (프레임, mip, 첫 갱신, 갱신 수)다.
    struct MipUpdates {
        uint32 frame = 0;
        uint32 mip = 0;
        uint32 first = 0;
        uint32 count = 0;
    };
    Array<MipUpdates> dispatches(*allocator_);
    uint32 rootSlot = 1;
    uint32 streamingSlot = 1 + rootTiles;
    for (uint32 frame = 0; frame < svt.frames.Size(); ++frame) {
        const RenderSparseVolumeTextureFrame& data = svt.frames[frame];
        const graphics::SparseVolumeTextureFrameView view = svt.FrameView(frame);
        entries.Clear();
        resident.Clear();
        if (auto sized = entries.TryResize(data.TileCount()); !sized) {
            return sized;
        }

        if (auto sized = resident.TryResize(data.TileCount()); !sized) {
            return sized;
        }

        for (uint32 tile = 0; tile < data.TileCount(); ++tile) {
            const bool root = tile < data.firstStreamingTile;
            if (!root && !allMips) {
                continue;
            }

            const uint32 slotIndex = root ? rootSlot++ : streamingSlot++;
            const uint32 coord = graphics::PackSparseVolumeTileCoord(
                SparseVolumeTileSlotCoord(slotIndex, size.tiles));
            entries[tile] = coord;
            resident[tile] = 1;
            if (auto added =
                    batch.AddTile(coord, view, data.rootData.View(), data.streamable.View(), tile);
                !added) {
                return added;
            }
        }

        residentPages.Clear();
        if (auto sized = residentPages.TryResize(data.pageCoords.Size()); !sized) {
            return sized;
        }

        if (auto built = BuildSparseVolumePageTableUpdates(view, resident.View(), entries.View(),
                                                           residentPages, updates);
            !built) {
            return built;
        }

        for (const SparseVolumePageTableUpdate& update : updates) {
            if (dispatches.IsEmpty() || dispatches[dispatches.Size() - 1].frame != frame ||
                dispatches[dispatches.Size() - 1].mip != update.mip) {
                MipUpdates mip;
                mip.frame = frame;
                mip.mip = update.mip;
                mip.first = uint32(updateWords.Size() / 2);
                if (auto pushed = dispatches.TryPushBack(mip); !pushed) {
                    return pushed;
                }
            }

            ++dispatches[dispatches.Size() - 1].count;
            if (auto pushed = updateWords.TryPushBack(update.coord); !pushed) {
                return pushed;
            }

            if (auto pushed = updateWords.TryPushBack(update.entry); !pushed) {
                return pushed;
            }
        }
    }

    if (auto finished = batch.Finish(); !finished) {
        return finished;
    }

    // tile 올리기 dispatch다(속성마다 하나 — 48.8절 8).
    const uint32 tileCount = batch.TileCount();
    const uint32 groups = tileCount < MaxWrappedGroupsPerAxis ? tileCount : MaxWrappedGroupsPerAxis;
    auto dstCoords = UploadSparseVolumeRawBuffer(graph, SparseVolumeBytes(batch.DstCoords()),
                                                 "SparseVolumeTextureUploadCoords");
    if (!dstCoords) {
        return Result<void>::Failure(dstCoords.Error());
    }

    const Vec4 fallbacks[graphics::SparseVolumeAttributeCount] = {svt.fallbackA, svt.fallbackB};
    for (int32 attribute = 0; attribute < graphics::SparseVolumeAttributeCount; ++attribute) {
        if (formats[attribute] == graphics::PixelFormat::Unknown) {
            continue;
        }

        auto occupancy =
            UploadSparseVolumeRawBuffer(graph, SparseVolumeBytes(batch.Occupancy(attribute)),
                                        "SparseVolumeTextureUploadOccupancy");
        auto starts =
            UploadSparseVolumeRawBuffer(graph, SparseVolumeBytes(batch.VoxelStarts(attribute)),
                                        "SparseVolumeTextureUploadStarts");
        auto voxelBytes = UploadSparseVolumeRawBuffer(graph, batch.Voxels(attribute),
                                                      "SparseVolumeTextureUploadVoxels");
        graphics::TextureViewDesc write;
        write.access = graphics::ViewAccess::ReadWrite;
        auto target = graph.CreateTextureView(entry.graphTiles[attribute], write);
        auto* parameters = graph.AllocateParameters<SparseVolumeTextureUploadParameters>();
        if (!occupancy || !starts || !voxelBytes || !target || parameters == nullptr) {
            const ErrorCode error = !occupancy    ? occupancy.Error()
                                    : !starts     ? starts.Error()
                                    : !voxelBytes ? voxelBytes.Error()
                                    : !target     ? target.Error()
                                                  : ErrorCode::OutOfMemory;
            return Result<void>::Failure(error);
        }

        parameters->sparseVolumeUploadDstCoords.view = dstCoords.Value();
        parameters->sparseVolumeUploadOccupancy.view = occupancy.Value();
        parameters->sparseVolumeUploadVoxelStarts.view = starts.Value();
        parameters->sparseVolumeUploadVoxels.view = voxelBytes.Value();
        const Vec4 fallback =
            graphics::QuantizeSparseVolumeVoxel(formats[attribute], fallbacks[attribute]);
        SparseVolumeTextureUploadConstants constants{};
        constants.uploadTiles = shader::ShaderUint4{
            tileCount, groups, formats[attribute] == graphics::PixelFormat::BGRA8Unorm ? 1u : 0u,
            0u};
        constants.uploadFallback =
            shader::ShaderFloat4{fallback.x, fallback.y, fallback.z, fallback.w};
        const uint32 upload = uint32(uploads[attribute]);
        if (auto added = AddSparseVolumeDispatch(
                graph, cache, *shaders_, sparseVolumeTextureShaders_.uploadEntries[upload],
                *sparseVolumeTextureShaders_.uploadMaps[upload],
                SparseVolumeTextureUploadBindingNames(), parameters, constants, target.Value(),
                ComputeGroupCount{groups, 1, 1}, SparseVolumeTextureUploadPassName);
            !added) {
            return added;
        }
    }

    // page table 갱신 dispatch다(프레임·mip마다 하나).
    if (!dispatches.IsEmpty()) {
        auto updatesView = UploadSparseVolumeRawBuffer(graph, SparseVolumeBytes(updateWords.View()),
                                                       "SparseVolumeTexturePageTableUpdates");
        if (!updatesView) {
            return Result<void>::Failure(updatesView.Error());
        }

        for (const MipUpdates& mip : dispatches) {
            graphics::TextureViewDesc write;
            write.firstMip = mip.mip;
            write.mipCount = 1;
            write.access = graphics::ViewAccess::ReadWrite;
            auto target = graph.CreateTextureView(entry.graphPageTables[mip.frame], write);
            auto* parameters =
                graph.AllocateParameters<SparseVolumeTexturePageTableUpdateParameters>();
            if (!target || parameters == nullptr) {
                return Result<void>::Failure(!target ? target.Error() : ErrorCode::OutOfMemory);
            }

            parameters->sparseVolumePageTableUpdates.view = updatesView.Value();
            parameters->sparseVolumePageTable.view = target.Value();
            SparseVolumeTexturePageTableUpdateConstants constants{};
            constants.pageTableUpdates = shader::ShaderUint4{mip.count, mip.first, 0u, 0u};
            if (auto added = AddSparseVolumeDispatch(
                    graph, cache, *shaders_, sparseVolumeTextureShaders_.pageTableEntry,
                    *sparseVolumeTextureShaders_.pageTableMap,
                    SparseVolumeTexturePageTableBindingNames(), parameters, constants,
                    GraphTextureView{},
                    WrapGroupCount(GroupsFor(mip.count, SparseVolumeTextureUploadGroupSize)),
                    SparseVolumeTexturePageTablePassName);
                !added) {
                return added;
            }
        }
    }

    // 내보낸다(다음 그래프부터 들인다). 실패하면 이 entry는 다음 그래프에서 다시 만든다.
    for (int32 attribute = 0; attribute < graphics::SparseVolumeAttributeCount; ++attribute) {
        if (entry.graphTiles[attribute].IsNull()) {
            continue;
        }

        auto exported = graph.ExportTexture(entry.graphTiles[attribute]);
        if (!exported) {
            return Result<void>::Failure(exported.Error());
        }

        entry.tiles[attribute] = exported.Value();
    }

    for (const GraphTexture pageTable : entry.graphPageTables) {
        auto exported = graph.ExportTexture(pageTable);
        if (!exported) {
            return Result<void>::Failure(exported.Error());
        }

        (void)entry.pageTables.TryPushBack(exported.Value());
    }

    return Result<void>::Success();
}

} // namespace rocks::render

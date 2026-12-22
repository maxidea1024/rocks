#include <Base/NumericLimits.h>
#include <Renderer/RendererGpu.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Move.h>
#include <Core/ScopeExit.h>
#include <Graphics/Device.h>
#include <Platform/Atomics.h>
#include <RenderBase/ClearResources.h>
#include <RenderBase/ComputeDispatch.h>
#include <RenderBase/ShaderParameters.h>
#include <RenderBase/ShaderSet.h>
#include <RenderGraph/GraphParameterCollector.h>
#include <RenderGraph/GraphPassAccesses.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/RenderSparseVolumeTextureTable.h>
#include <Renderer/Renderer.h>
#include <Renderer/RendererLog.h>
#include <Renderer/SparseVolumeTextureGpu.h>
#include <Renderer/SparseVolumeTextureStreaming.h>
#include <RendererShaders/RendererShaderParameters.h>

#include "RendererMaterialDraw.h"
#include <RendererShaders/RendererShaderParameters.shaderparams.h>
#include <RendererShaders/RendererShaderTypes.h>

// sparse volume texture GPU 자원이다(Docs/Design/Renderer 48.8절 4–9 — UE
// SparseVolumeTextureStreamingManager.cpp AddInternal·root 올리기, UpdateSparseVolumeTexture.usf).
// 장면 그래프 맨 앞에서 렌더러 전역 SVT 테이블을 따라 GPU 자원을 만들거나(page table 지우기 → tile
// 올리기 → page table 갱신) 들이고, 지운 행의 자원을 retired로 넘긴다. 렌더러 프레임마다 한 번
// 스트리밍 관리자를 갱신해 읽어 온 tile과 page table 갱신을 같은 CS로 기록한다(48.9절 7).
namespace rocks::render {

namespace {

TraceScopeName SparseVolumeTextureClearPassName("Renderer.SparseVolumeTextureClear");
TraceScopeName SparseVolumeTextureUploadPassName("Renderer.SparseVolumeTextureUpload");
TraceScopeName SparseVolumeTexturePageTablePassName("Renderer.SparseVolumeTexturePageTable");
TraceScopeName SparseVolumeTextureSamplePassName("Renderer.SparseVolumeTextureSample");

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

// 표본 대조 CS의 이름 표다(버퍼 view slot 0 표본 입력, 쓰기 버퍼 slot 0 결과).
graphics::PipelineBindingNames SparseVolumeTextureSampleBindingNames() noexcept {
    graphics::PipelineBindingNames names;
    names.bufferViews[0] = SparseVolumeSampleInputsName;
    names.writableBuffers[0] = SparseVolumeSampleResultsName;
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
    // 표본 대조 CS는 시험·디버그용이다(없으면 지도가 null — 기록이 NotFound).
    if (auto sample =
            shaders.FindEntry(SparseVolumeTextureSampleComputeType.hash, shader::NoVertexInputType);
        sample) {
        if (auto built =
                build(sample.Value(),
                      shader::ShaderParameterLayoutOf<SparseVolumeTextureSampleParameters>(),
                      SparseVolumeTextureSampleBindingNames(), opened.sampleMap);
            !built) {
            return built;
        }

        opened.sampleEntry = sample.Value();
    }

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

Result<void> RendererGpu::SparseVolumeTextureFallback(RenderGraph& graph,
                                                      SparseVolumeTextureBinding& out,
                                                      GraphConstantBuffer& uniforms) noexcept {
    // 1×1×1 3D 텍스처 하나를 0으로 만든다(UE GBlackUintVolumeTexture·GBlackVolumeTexture).
    const auto makeZero = [&graph](graphics::PixelFormat format,
                                   const char* name) noexcept -> Result<GraphTexture> {
        graphics::TextureDesc desc;
        desc.dimension = graphics::TextureDimension::Texture3D;
        desc.width = 1;
        desc.height = 1;
        desc.depth = 1;
        desc.format = format;
        desc.usage = graphics::TextureUsage::Sampled;
        auto texture = graph.CreateTexture(desc, name);
        if (!texture) {
            return texture;
        }

        const uint8 zero[4] = {};
        if (auto uploaded = graph.UploadTexture(texture.Value(), 0, Span<const uint8>(zero, 4));
            !uploaded) {
            return Result<GraphTexture>::Failure(uploaded.Error());
        }

        return texture;
    };
    if (sparseVolumeTextureBlackUint_.IsNull()) {
        auto made = makeZero(graphics::PixelFormat::R32Uint, "SparseVolumeTextureBlackPageTable");
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        sparseVolumeTextureBlackUint_ = made.Value();
    }

    if (sparseVolumeTextureBlack_.IsNull()) {
        auto made = makeZero(graphics::PixelFormat::RGBA8Unorm, "SparseVolumeTextureBlack");
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        sparseVolumeTextureBlack_ = made.Value();
    }

    if (sparseVolumeTextureZeroUniforms_.IsNull()) {
        const SparseVolumeTexturePackedUniforms zero{};
        auto made = graph.CreateConstants(
            Span<const uint8>(reinterpret_cast<const uint8*>(&zero), sizeof(zero)),
            "SparseVolumeTextureZeroUniforms");
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        sparseVolumeTextureZeroUniforms_ = made.Value();
    }

    out = SparseVolumeTextureBinding{};
    out.pageTable = sparseVolumeTextureBlackUint_;
    out.tileA = sparseVolumeTextureBlack_;
    out.tileB = sparseVolumeTextureBlack_;
    uniforms = sparseVolumeTextureZeroUniforms_;
    return Result<void>::Success();
}

Result<void> RendererGpu::AppendMaterialSparseVolumeBindings(
    RenderGraph& graph, GraphPassAccesses& accesses, graphics::ResourceAccess access,
    const MaterialGpu& material, const MaterialPassShaders& shaders, uint32 frame,
    MaterialTextureBinding* textures, uint32& textureCount,
    MaterialSparseVolumeBinding* sparseVolumes, uint32& sparseVolumeCount,
    Array<GraphTexture>* declared) noexcept {
    const uint32 firstTexture = textureCount;
    // 접근은 그래프 텍스처마다 한 번 선언한다(page table·tile이 slot 사이·없음 binding에서 겹친다).
    const auto declare = [&](GraphTexture texture) noexcept -> Result<void> {
        if (declared != nullptr) {
            for (const GraphTexture& entry : *declared) {
                if (entry == texture) {
                    return Result<void>::Success();
                }
            }

            accesses.Texture(texture, access);
            return declared->TryPushBack(texture);
        }

        for (uint32 index = firstTexture; index < textureCount; ++index) {
            if (textures[index].texture == texture) {
                return Result<void>::Success();
            }
        }

        accesses.Texture(texture, access);
        return Result<void>::Success();
    };
    for (const MaterialSparseVolumeSlot& entry : material.sparseVolumeSlots) {
        SparseVolumeTextureBinding binding;
        GraphConstantBuffer uniforms;
        if (!entry.id.IsNull() && FindSparseVolumeTextureBinding(entry.id, frame, binding)) {
            auto made = graph.CreateConstants(
                Span<const uint8>(reinterpret_cast<const uint8*>(&binding.packed),
                                  sizeof(binding.packed)),
                "SparseVolumeTextureUniforms");
            if (!made) {
                return Result<void>::Failure(made.Error());
            }

            uniforms = made.Value();
        } else if (auto fallback = SparseVolumeTextureFallback(graph, binding, uniforms);
                   !fallback) {
            return fallback;
        }

        const GraphTexture resources[MaterialTextureBindingsPerSlot] = {
            binding.pageTable, binding.tileA, binding.tileB};
        for (const GraphTexture& texture : resources) {
            if (auto declaredOnce = declare(texture); !declaredOnce) {
                return declaredOnce;
            }
        }

        for (uint32 stage = 0; stage < MaterialStageCount; ++stage) {
            const usize place = static_cast<usize>(entry.slot) * MaterialStageCount + stage;
            const usize first = place * MaterialSparseVolumeSlotsPerStage;
            if (place >= shaders.textureSlots.Size() ||
                first + MaterialSparseVolumeSlotsPerStage > shaders.sparseVolumeSlots.Size()) {
                continue;
            }

            const graphics::ShaderStage bindStage = MaterialBindStage(shaders.compute, stage);
            const uint32 textureSlots[MaterialTextureBindingsPerSlot] = {
                shaders.textureSlots[place],
                shaders.sparseVolumeSlots[first + MaterialSparseVolumeTileASlot],
                shaders.sparseVolumeSlots[first + MaterialSparseVolumeTileBSlot]};
            for (uint32 index = 0; index < MaterialTextureBindingsPerSlot; ++index) {
                if (textureSlots[index] != NoMaterialBindingSlot) {
                    textures[textureCount++] =
                        MaterialTextureBinding{bindStage, textureSlots[index], resources[index]};
                }
            }

            const uint32 tileASamplerSlot =
                shaders.sparseVolumeSlots[first + MaterialSparseVolumeTileASamplerSlot];
            const uint32 tileBSamplerSlot =
                shaders.sparseVolumeSlots[first + MaterialSparseVolumeTileBSamplerSlot];
            const uint32 uniformsSlot =
                shaders.sparseVolumeSlots[first + MaterialSparseVolumeUniformsSlot];
            if (tileASamplerSlot != NoMaterialBindingSlot ||
                tileBSamplerSlot != NoMaterialBindingSlot ||
                uniformsSlot != NoMaterialBindingSlot) {
                sparseVolumes[sparseVolumeCount++] = MaterialSparseVolumeBinding{
                    bindStage, tileASamplerSlot, tileBSamplerSlot, uniformsSlot, uniforms};
            }
        }
    }

    return Result<void>::Success();
}

const SparseVolumeTextureGpuEntry*
RendererGpu::SparseVolumeTextureGpuAt(uint32 index) const noexcept {
    return index < sparseVolumeTextureGpu_.Size() ? sparseVolumeTextureGpu_[index].Get() : nullptr;
}

void RendererGpu::ReleaseSparseVolumeTextureGpu(SparseVolumeTextureGpuEntry& entry,
                                                Array<RenderHandle>& retired) noexcept {
    // tile 풀이 사라지므로 스트리밍 상주 상태도 지운다(그 index에 새 SVT가 있으면 무동작).
    if (renderer_ != nullptr) {
        renderer_->SparseVolumeTextureStreamingManager().Deactivate(entry.index, entry.revision);
    }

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
    // 이 그래프의 없음 binding은 처음 쓸 때 다시 만든다(48.10절 4).
    sparseVolumeTextureBlack_ = GraphTexture{};
    sparseVolumeTextureBlackUint_ = GraphTexture{};
    sparseVolumeTextureZeroUniforms_ = GraphConstantBuffer{};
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

    // SVT가 없거나 꺼져도 스트리밍은 갱신한다(제거한 SVT의 소스를 진행 읽기가 끝나면 놓는다).
    if (!enabled || table.LiveCount() == 0) {
        return UpdateSparseVolumeTextureStreaming(graph, cache, table);
    }

    if (!sparseVolumeTextureShaders_.IsOpen()) {
        if (!sparseVolumeTextureShadersMissingReported_) {
            sparseVolumeTextureShadersMissingReported_ = true;
            Log::Warning(LogRenderer,
                         "Renderer sparse volume textures need the sparse volume texture compute "
                         "shaders (recook the engine shaders); sparse volume textures have no "
                         "binding (reported once)");
        }

        return UpdateSparseVolumeTextureStreaming(graph, cache, table);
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
            slot->index = index;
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

    return UpdateSparseVolumeTextureStreaming(graph, cache, table);
}

Result<void> RendererGpu::UpdateSparseVolumeTextureStreaming(
    RenderGraph& graph, PipelineCache& cache,
    const RenderSparseVolumeTextureTable& table) noexcept {
    // 렌더러 프레임마다 한 번이다(장면 그래프가 여럿이면 첫 그래프 — 48.9절 7).
    const uint64 frame = renderer_->FrameNumber();
    if (frame == sparseVolumeTextureStreamingFrame_) {
        return Result<void>::Success();
    }

    sparseVolumeTextureStreamingFrame_ = frame;
    // 실패해도 낸 것은 관리자가 상주로 두었으므로 모두 기록한다.
    Result<void> updated =
        renderer_->SparseVolumeTextureStreamingManager().Update(sparseVolumeTextureUpdates_);
    for (const UniquePtr<SparseVolumeTextureGpuUpdate>& update : sparseVolumeTextureUpdates_) {
        const RenderSparseVolumeTexture* svt = table.AtIndex(update->index);
        const SparseVolumeTextureGpuEntry* entry = SparseVolumeTextureGpuAt(update->index);
        if (svt == nullptr || entry == nullptr || entry->unavailable ||
            entry->revision != svt->revision) {
            continue;
        }

        if (auto recorded = RecordSparseVolumeTextureGpuUpdate(graph, cache, *svt, *entry, *update);
            !recorded && updated) {
            updated = Move(recorded);
        }
    }

    return updated;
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
        allMips
            ? (allTiles + 1 > uint64(NumericLimits<uint32>::Max()) ? NumericLimits<uint32>::Max()
                                                                   : uint32(allTiles + 1))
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

    // 스트리밍 관리자가 tile 풀을 열고 처음 올릴 것(null·root tile, AllMips면 모든 tile)을 낸다
    // (48.9절 3). 아래에서 실패하면 다음 그래프가 다시 만들므로 비활성으로 되돌린다.
    SparseVolumeTextureStreaming& streaming = renderer_->SparseVolumeTextureStreamingManager();
    SparseVolumeTextureGpuUpdate initial(*allocator_);
    if (auto activated = streaming.Activate(svt.id.slot.index, size.tiles, initial); !activated) {
        if (activated.Error() == ErrorCode::OutOfMemory) {
            return activated;
        }

        return unavailable(activated.Error() == ErrorCode::CorruptData
                               ? "its root tile bytes do not match the tile layout"
                               : "its tile pool could not be opened");
    }

    auto deactivate = MakeScopeExit(
        [&streaming, &svt]() noexcept { streaming.Deactivate(svt.id.slot.index, svt.revision); });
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

    if (auto recorded = RecordSparseVolumeTextureGpuUpdate(graph, cache, svt, entry, initial);
        !recorded) {
        return recorded;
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

    deactivate.Dismiss();
    return Result<void>::Success();
}

Result<void> RendererGpu::RecordSparseVolumeTextureGpuUpdate(
    RenderGraph& graph, PipelineCache& cache, const RenderSparseVolumeTexture& svt,
    const SparseVolumeTextureGpuEntry& entry, const SparseVolumeTextureGpuUpdate& update) noexcept {
    // tile 올리기 dispatch다(속성마다 하나 — 48.8절 8).
    const SparseVolumeTileUploadBatch& batch = update.batch;
    const uint32 tileCount = batch.TileCount();
    if (tileCount != 0) {
        const uint32 groups =
            tileCount < MaxWrappedGroupsPerAxis ? tileCount : MaxWrappedGroupsPerAxis;
        auto dstCoords = UploadSparseVolumeRawBuffer(graph, SparseVolumeBytes(batch.DstCoords()),
                                                     "SparseVolumeTextureUploadCoords");
        if (!dstCoords) {
            return Result<void>::Failure(dstCoords.Error());
        }

        const graphics::PixelFormat formats[graphics::SparseVolumeAttributeCount] = {svt.formatA,
                                                                                     svt.formatB};
        const Vec4 fallbacks[graphics::SparseVolumeAttributeCount] = {svt.fallbackA, svt.fallbackB};
        for (int32 attribute = 0; attribute < graphics::SparseVolumeAttributeCount; ++attribute) {
            SparseVolumeTextureUploadFormat upload{};
            if (formats[attribute] == graphics::PixelFormat::Unknown ||
                entry.graphTiles[attribute].IsNull() ||
                !SparseVolumeTextureUploadFormatOf(formats[attribute], upload)) {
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
                tileCount, groups,
                formats[attribute] == graphics::PixelFormat::BGRA8Unorm ? 1u : 0u, 0u};
            constants.uploadFallback =
                shader::ShaderFloat4{fallback.x, fallback.y, fallback.z, fallback.w};
            const uint32 format = uint32(upload);
            if (auto added = AddSparseVolumeDispatch(
                    graph, cache, *shaders_, sparseVolumeTextureShaders_.uploadEntries[format],
                    *sparseVolumeTextureShaders_.uploadMaps[format],
                    SparseVolumeTextureUploadBindingNames(), parameters, constants, target.Value(),
                    ComputeGroupCount{groups, 1, 1}, SparseVolumeTextureUploadPassName);
                !added) {
                return added;
            }
        }
    }

    // page table 갱신 dispatch다(프레임·mip마다 하나).
    if (update.dispatches.IsEmpty()) {
        return Result<void>::Success();
    }

    auto updatesView =
        UploadSparseVolumeRawBuffer(graph, SparseVolumeBytes(update.pageTableWords.View()),
                                    "SparseVolumeTexturePageTableUpdates");
    if (!updatesView) {
        return Result<void>::Failure(updatesView.Error());
    }

    for (const SparseVolumePageTableDispatch& dispatch : update.dispatches) {
        if (dispatch.frame >= entry.graphPageTables.Size()) {
            continue;
        }

        graphics::TextureViewDesc write;
        write.firstMip = dispatch.mip;
        write.mipCount = 1;
        write.access = graphics::ViewAccess::ReadWrite;
        auto target = graph.CreateTextureView(entry.graphPageTables[dispatch.frame], write);
        auto* parameters = graph.AllocateParameters<SparseVolumeTexturePageTableUpdateParameters>();
        if (!target || parameters == nullptr) {
            return Result<void>::Failure(!target ? target.Error() : ErrorCode::OutOfMemory);
        }

        parameters->sparseVolumePageTableUpdates.view = updatesView.Value();
        parameters->sparseVolumePageTable.view = target.Value();
        SparseVolumeTexturePageTableUpdateConstants constants{};
        constants.pageTableUpdates = shader::ShaderUint4{dispatch.count, dispatch.first, 0u, 0u};
        if (auto added = AddSparseVolumeDispatch(
                graph, cache, *shaders_, sparseVolumeTextureShaders_.pageTableEntry,
                *sparseVolumeTextureShaders_.pageTableMap,
                SparseVolumeTexturePageTableBindingNames(), parameters, constants,
                GraphTextureView{},
                WrapGroupCount(GroupsFor(dispatch.count, SparseVolumeTextureUploadGroupSize)),
                SparseVolumeTexturePageTablePassName);
            !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> RendererGpu::RecordSparseVolumeTextureSample(RenderGraph& graph, PipelineCache& cache,
                                                          const SparseVolumeTextureBinding& binding,
                                                          const uint32 (&addressModes)[3],
                                                          GraphBufferView samples, uint32 count,
                                                          GraphBufferView output) noexcept {
    if (!sparseVolumeTextureShaders_.sampleMap || shaders_ == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    // 주소 모드는 include 상수 Clamp 0·Wrap 1·Mirror 2다.
    constexpr uint32 AddressModeCount = 3;
    if (count == 0 || addressModes[0] >= AddressModeCount || addressModes[1] >= AddressModeCount ||
        addressModes[2] >= AddressModeCount) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto* parameters = graph.AllocateParameters<SparseVolumeTextureSampleParameters>();
    if (parameters == nullptr) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    const SamplerOverride tileSampler = SamplerOverride::Of(SparseVolumeTileSamplerDesc());
    parameters->sparseVolumeSamplePageTable.texture = binding.pageTable;
    parameters->sparseVolumeSampleTileA.texture = binding.tileA;
    parameters->sparseVolumeSampleTileA.sampler = tileSampler;
    parameters->sparseVolumeSampleTileB.texture = binding.tileB;
    parameters->sparseVolumeSampleTileB.sampler = tileSampler;
    parameters->sparseVolumeSampleInputs.view = samples;
    parameters->sparseVolumeSampleResults.view = output;
    const SparseVolumeTexturePackedUniforms& packed = binding.packed;
    SparseVolumeTextureSampleConstants constants{};
    constants.samplePacked0 = shader::ShaderUint4{packed.packed0[0], packed.packed0[1],
                                                  packed.packed0[2], packed.packed0[3]};
    constants.samplePacked1 = shader::ShaderUint4{packed.packed1[0], packed.packed1[1],
                                                  packed.packed1[2], packed.packed1[3]};
    constants.sampleControl =
        shader::ShaderUint4{addressModes[0], addressModes[1], addressModes[2], count};
    return AddSparseVolumeDispatch(
        graph, cache, *shaders_, sparseVolumeTextureShaders_.sampleEntry,
        *sparseVolumeTextureShaders_.sampleMap, SparseVolumeTextureSampleBindingNames(), parameters,
        constants, GraphTextureView{},
        WrapGroupCount(GroupsFor(count, SparseVolumeTextureUploadGroupSize)),
        SparseVolumeTextureSamplePassName);
}

} // namespace rocks::render

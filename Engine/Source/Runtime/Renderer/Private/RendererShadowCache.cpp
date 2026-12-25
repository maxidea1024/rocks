#include <Renderer/RendererGpu.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Graphics/Device.h>
#include <GraphicsTypes/PixelFormat.h>
#include <Platform/Atomics.h>
#include <RenderBase/EngineShaderTypes.h>
#include <RenderBase/FullscreenPass.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/RenderScene.h>
#include <Renderer/Renderer.h>
#include <Renderer/RendererLog.h>
#include <RendererShaders/RendererShaderParameters.h>
#include <RendererShaders/RendererShaderParameters.shaderparams.h>
#include <RendererShaders/RendererShaderTypes.h>

// whole-scene 그림자 캐시다(Docs/Design/Renderer 43.5c절 BW3a — UE ShadowSetup.cpp
// ComputeWholeSceneShadowCacheModes·CSMSceneExtension·ShadowDepthRendering.cpp
// CopyCachedShadowMap). local 그림자 view(spot·point 면)와 CSM 단(43.5d절 BW3b — 켰을 때)마다
// 정적 시전 물체만 그린 깊이를 장면 버퍼에 두고, 투영·정적 시전 서명·머티리얼 revision이 같은 동안
// atlas 타일로 복사한 뒤 움직이는 물체만 그린다.
namespace rocks::render {

namespace {

TraceScopeName ShadowCacheCopyPassName("Renderer.ShadowCacheCopy");
constexpr uint64 ShadowCacheBytesPerMib = 1024ull * 1024ull;

// 복사 pass 람다가 값으로 잡는 그리기 하나다.
struct ShadowCacheCopyRecordDraw {
    graphics::Viewport viewport;
    graphics::ScissorRect scissor;
    ShadowCacheCopyConstants constants;
    const ShadowCacheCopyParameters* parameters = nullptr;
};

struct ShadowCacheCopyRecord {
    Span<const ShadowCacheCopyRecordDraw> draws;
    const ShaderResourceMap* resourceMap = nullptr;
    graphics::PipelineHandle pipeline;
    uint32* failures = nullptr;
};

// 그 종류의 캐시 설정이 켜졌는가다(local은 cacheWholeScene, CSM 단은 csmCaching, VoxelSun과 물체별
// 그림자는 캐시하지 않는다 — 36.6e절 BW5e·53.3절).
bool ShadowCacheKindEnabled(const ShadowCacheSettings& settings, ShadowViewKind kind) noexcept {
    if (kind == ShadowViewKind::VoxelSun || kind == ShadowViewKind::Object) {
        return false;
    }

    return kind == ShadowViewKind::Cascade ? settings.csmCaching : settings.cacheWholeScene;
}

uint64 ShadowCacheTileBytes(uint32 tileResolution) noexcept {
    return static_cast<uint64>(tileResolution) * tileResolution *
           graphics::GetPixelFormatInfo(RendererShadowAtlasFormat).blockBytes;
}

} // namespace

Result<void> RendererGpu::OpenShadowCacheCopy(ShaderSet& shaders,
                                              const SharedConstantSlotTable& slots,
                                              uint32& vertexEntry,
                                              FullscreenPixelShader& out) noexcept {
    auto vertex = shaders.FindEntry(FullscreenTriangleVertexType.hash, shader::NoVertexInputType);
    auto pixel = shaders.FindEntry(ShadowCacheCopyPixelType.hash, shader::NoVertexInputType);
    if (!vertex || !pixel) {
        Log::Error(LogRenderer,
                   "Renderer shadow cache needs FullscreenTriangleVertex and ShadowCacheCopyPixel "
                   "in the engine shader set (recook the engine shaders): {Error}",
                   ErrorCodeName(!vertex ? vertex.Error() : pixel.Error()));
        return Result<void>::Failure(!vertex ? vertex.Error() : pixel.Error());
    }

    FullscreenPixelShader opened;
    if (auto made = OpenFullscreenPixelShader(
            *allocator_, shaders, slots, vertex.Value(), pixel.Value(),
            shader::ShaderParameterLayoutOf<ShadowCacheCopyParameters>(),
            graphics::PipelineBindingNames{}, "shadow cache copy", opened);
        !made) {
        return made;
    }

    vertexEntry = vertex.Value();
    out = Move(opened);
    return Result<void>::Success();
}

Result<void> RendererGpu::PrepareShadowCache(RenderHandleTable& handles, RenderGraph& graph,
                                             SceneBuffers& buffers, const ShadowFrame& frame,
                                             double now, ShadowCachePlan& plan,
                                             Array<RenderHandle>& retired) noexcept {
    const ShadowCacheSettings& settings = renderer_->ShadowConfig().cache;
    const usize viewCount = frame.views.Size();
    if (auto sized = plan.modes.TryResize(viewCount); !sized) {
        return sized;
    }

    if (auto sized = plan.textures.TryResize(viewCount); !sized) {
        return sized;
    }

    if (auto sized = plan.entries.TryResize(viewCount); !sized) {
        return sized;
    }

    plan.now = now;
    for (usize index = 0; index < viewCount; ++index) {
        plan.modes[index] = ShadowCacheMode::Uncached;
        plan.textures[index] = GraphTexture{};
        plan.entries[index] = NoShadowCacheEntry;
    }

    // 설정을 끈 종류의 항목과 오래 쓰지 않은 항목(2초 — 시간이 거꾸로 가면 새 시작으로 본다)을
    // 버린다(UE CSMSceneExtension LRU, CSMCaching 0이면 그 광원 항목 제거).
    for (usize index = 0; index < buffers.shadowCache.Size();) {
        ShadowCacheEntry& entry = *buffers.shadowCache[index];
        if (!ShadowCacheKindEnabled(settings, entry.projection.kind) ||
            now < entry.lastUsedSeconds || now - entry.lastUsedSeconds > ShadowCacheUnusedSeconds) {
            if (!entry.depth.IsNull()) {
                if (auto pushed = retired.TryPushBack(entry.depth); !pushed) {
                    return pushed;
                }
            }

            if (auto removed = buffers.shadowCache.TryRemoveAtSwap(index); !removed) {
                return removed;
            }

            continue;
        }

        ++index;
    }

    uint64 bytesInUse = 0;
    for (const UniquePtr<ShadowCacheEntry>& entry : buffers.shadowCache) {
        bytesInUse += entry->bytes;
    }

    const uint64 budget = static_cast<uint64>(settings.wholeSceneCacheMb) * ShadowCacheBytesPerMib;
    for (usize index = 0; index < viewCount; ++index) {
        const ShadowViewSetup& setup = frame.views[index];
        if (!setup.placed || setup.group != 0 || !ShadowCacheKindEnabled(settings, setup.kind)) {
            continue;
        }

        const ShadowViewBatches& range = frame.ranges[index];
        const Span<const ShadowStaticCaster> casters =
            frame.staticCasters.View().Slice(range.staticCasterOffset, range.staticCasterCount);
        uint32 found = NoShadowCacheEntry;
        for (usize entryIndex = 0; entryIndex < buffers.shadowCache.Size(); ++entryIndex) {
            const ShadowViewSetup& cached = buffers.shadowCache[entryIndex]->projection;
            if (cached.kind == setup.kind && cached.lightRow == setup.lightRow &&
                cached.viewIndex == setup.viewIndex && cached.index == setup.index) {
                found = static_cast<uint32>(entryIndex);
                break;
            }
        }

        const uint64 tileBytes = ShadowCacheTileBytes(setup.tileResolution);
        ShadowCacheQuery query;
        query.enabled = ShadowCacheKindEnabled(settings, setup.kind);
        query.entryExists = found != NoShadowCacheEntry;
        if (query.entryExists) {
            const ShadowCacheEntry& entry = *buffers.shadowCache[found];
            query.projectionCompatible = ShadowCacheProjectionCompatible(entry.projection, setup);
            query.projectionSame = SameShadowCacheProjection(entry.projection, setup);
            query.castersSame = entry.casters.Size() == casters.Size();
            for (usize caster = 0; query.castersSame && caster < casters.Size(); ++caster) {
                query.castersSame = entry.casters[caster] == casters[caster];
            }

            // 목록이 자라거나 허용 오차가 바뀌면 같은 물체도 다르게 그려진다.
            query.castersSame =
                query.castersSame && (range.polyteStaticCount == 0 ||
                                      entry.polyteRevision == polyteShadowLists_.Revision());
            const auto state = entry.depth.IsNull()
                                   ? Result<RenderResourceState>::Failure(ErrorCode::NotFound)
                                   : handles.State(entry.depth);
            query.textureReady = state && state.Value() == RenderResourceState::Ready;
            query.entryComplete = entry.complete;
        }

        const uint64 replaced = query.entryExists ? buffers.shadowCache[found]->bytes : 0u;
        query.withinBudget = bytesInUse - replaced + tileBytes <= budget;
        const ShadowCacheMode mode = ChooseShadowCacheMode(query);
        plan.modes[index] = mode;
        if (mode == ShadowCacheMode::Uncached) {
            // 비호환 투영(CSM 광원 방향·단 반경 변경)이면 항목을 무효화하고 새 투영을 둔다. 다음
            // 프레임은 텍스처가 없어 Refresh다(UE InvalidateCachedShadow — 43.5d절).
            if (query.entryExists && query.enabled && !query.projectionCompatible) {
                ShadowCacheEntry& entry = *buffers.shadowCache[found];
                if (!entry.depth.IsNull()) {
                    if (auto pushed = retired.TryPushBack(entry.depth); !pushed) {
                        return pushed;
                    }

                    entry.depth = RenderHandle{};
                }

                bytesInUse -= entry.bytes;
                entry.bytes = 0;
                entry.projection = setup;
                entry.lastUsedSeconds = now;
            }

            continue;
        }

        if (mode == ShadowCacheMode::Reuse) {
            ShadowCacheEntry& entry = *buffers.shadowCache[found];
            auto imported = graph.ImportTexture(entry.depth, "ShadowCache");
            if (!imported) {
                return Result<void>::Failure(imported.Error());
            }

            entry.lastUsedSeconds = now;
            plan.textures[index] = imported.Value();
            plan.entries[index] = found;
            continue;
        }

        // Refresh: 텍스처를 새로 만든다. 옛 깊이는 지금 retire하고 항목의 깊이는 export 전까지
        // null이다(정적 pass를 넣지 못하면 다음 프레임도 Refresh다).
        if (found == NoShadowCacheEntry) {
            auto made = UniquePtr<ShadowCacheEntry>::TryMake(*allocator_, *allocator_);
            if (!made) {
                return Result<void>::Failure(made.Error());
            }

            if (auto pushed = buffers.shadowCache.TryPushBack(Move(made.Value())); !pushed) {
                return pushed;
            }

            found = static_cast<uint32>(buffers.shadowCache.Size() - 1);
        }

        ShadowCacheEntry& entry = *buffers.shadowCache[found];
        if (!entry.depth.IsNull()) {
            if (auto pushed = retired.TryPushBack(entry.depth); !pushed) {
                return pushed;
            }

            entry.depth = RenderHandle{};
        }

        graphics::TextureDesc desc;
        desc.width = setup.tileResolution;
        desc.height = setup.tileResolution;
        desc.format = RendererShadowAtlasFormat;
        desc.usage = graphics::TextureUsage::DepthStencil;
        auto created = graph.CreateTexture(desc, "ShadowCache");
        if (!created) {
            return Result<void>::Failure(created.Error());
        }

        bytesInUse = bytesInUse - entry.bytes + tileBytes;
        entry.bytes = tileBytes;
        entry.projection = setup;
        entry.lastUsedSeconds = now;
        plan.textures[index] = created.Value();
        plan.entries[index] = found;
    }

    lastFrameShadowCacheModes_.Clear();
    if (auto copied = lastFrameShadowCacheModes_.TryAppend(plan.modes.View()); !copied) {
        return copied;
    }

    return Result<void>::Success();
}

Result<void> RendererGpu::ExportShadowCacheEntry(RenderGraph& graph, SceneBuffers& buffers,
                                                 const ShadowFrame& frame,
                                                 const ShadowCachePlan& plan, usize view,
                                                 bool complete) noexcept {
    ShadowCacheEntry& entry = *buffers.shadowCache[plan.entries[view]];
    auto exported = graph.ExportTexture(plan.textures[view]);
    if (!exported) {
        return Result<void>::Failure(exported.Error());
    }

    // 값을 다 쓰기 전에 실패하면 재사용하지 않게 먼저 불완전으로 둔다(45.2.10절 TNR1b3b2).
    entry.complete = false;
    const ShadowViewBatches& range = frame.ranges[view];
    entry.casters.Clear();
    if (auto copied = entry.casters.TryAppend(
            frame.staticCasters.View().Slice(range.staticCasterOffset, range.staticCasterCount));
        !copied) {
        return copied;
    }

    entry.depth = exported.Value();
    entry.complete = complete;
    entry.polyteRevision = range.polyteStaticCount != 0 ? polyteShadowLists_.Revision() : 0u;
    return Result<void>::Success();
}

Result<void> RendererGpu::AddShadowCacheCopyPass(RenderGraph& graph, PipelineCache& cache,
                                                 GraphTexture atlas,
                                                 Span<const ShadowCacheCopyDraw> copies) noexcept {
    auto request = FullscreenPipelineRequest(*shaders_, shadowCacheCopy_.entry,
                                             graphics::PixelFormat::Unknown);
    if (!request) {
        return Result<void>::Failure(request.Error());
    }

    // 깊이만 쓴다(비교 Always·쓰기 — UE CopyCachedShadowMap의 깊이 출력).
    GraphicsPipelineRequest pipeline = request.Value();
    pipeline.vertexEntry = shadowCacheCopyVertex_;
    pipeline.state.colorTargetCount = 0;
    pipeline.state.colorFormats[0] = graphics::PixelFormat::Unknown;
    pipeline.state.depthFormat = RendererShadowAtlasFormat;
    pipeline.state.depthStencil.depthTest = true;
    pipeline.state.depthStencil.depthWrite = true;
    pipeline.state.depthStencil.depthCompare = graphics::CompareFunction::Always;
    pipeline.state.drawConstantBytes = sizeof(ShadowCacheCopyConstants);
    auto handle = cache.FindOrCreate(pipeline);
    if (!handle) {
        Log::Error(LogRenderer, "Renderer shadow cache copy pipeline could not be created: {Error}",
                   ErrorCodeName(handle.Error()));
        return Result<void>::Failure(handle.Error());
    }

    auto draws = graph.Arena().TryNewArray<ShadowCacheCopyRecordDraw>(copies.Size());
    auto failures = graph.Arena().TryNew<uint32>(0u);
    if (!draws || !failures) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    GraphDepthTarget target;
    target.texture = atlas;
    target.clearDepth = 1.0f;
    GraphPassAccesses accesses(graph);
    accesses.DepthTarget(target);
    for (usize index = 0; index < copies.Size(); ++index) {
        const ShadowCacheCopyDraw& copy = copies[index];
        auto* parameters = graph.AllocateParameters<ShadowCacheCopyParameters>();
        if (parameters == nullptr) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        parameters->shadowCacheDepth.texture = copy.cache;
        accesses.Texture(copy.cache, graphics::ResourceAccess::SrvGraphics);
        ShadowCacheCopyRecordDraw& draw = draws.Value()[index];
        draw.viewport = graphics::Viewport{static_cast<float>(copy.atlasX),
                                           static_cast<float>(copy.atlasY),
                                           static_cast<float>(copy.tileResolution),
                                           static_cast<float>(copy.tileResolution),
                                           0.0f,
                                           1.0f};
        draw.scissor = graphics::ScissorRect{copy.atlasX, copy.atlasY, copy.tileResolution,
                                             copy.tileResolution};
        draw.constants.tile = {static_cast<int32>(copy.atlasX), static_cast<int32>(copy.atlasY), 0,
                               0};
        draw.parameters = parameters;
    }

    const ShadowCacheCopyRecord record{
        Span<const ShadowCacheCopyRecordDraw>(draws.Value().Data(), copies.Size()),
        shadowCacheCopy_.resourceMap.Get(), handle.Value(), failures.Value()};
    auto added = graph.AddPass(
        ShadowCacheCopyPassName, GraphPassKind::Raster, GraphPassFlags::None, accesses,
        [record](GraphPassContext& pass) noexcept {
            graphics::CommandContext& commands = pass.Commands();
            commands.SetPipeline(record.pipeline);
            for (const ShadowCacheCopyRecordDraw& draw : record.draws) {
                commands.SetViewport(draw.viewport);
                commands.SetScissor(draw.scissor);
                // 묶기가 실패하면 그 타일을 채우지 않는다(정적 그림자가 빠진다 — 그래프마다 Error
                // 한 번).
                if (!pass.SetParameters(*record.resourceMap, draw.parameters) ||
                    !commands.SetDrawConstants(graphics::DrawConstantBytes(draw.constants))) {
                    if (platform::AtomicFetchAdd(record.failures, 1u) == 0) {
                        Log::Error(LogRenderer,
                                   "Renderer shadow cache copy could not bind its resources; "
                                   "cached static shadows are missing this frame");
                    }

                    continue;
                }

                DrawFullscreenTriangle(commands);
            }
        });
    if (!added) {
        return Result<void>::Failure(added.Error());
    }

    return Result<void>::Success();
}

void RendererGpu::ReleaseShadowCache(SceneBuffers& buffers, Array<RenderHandle>& retired) noexcept {
    for (const UniquePtr<ShadowCacheEntry>& entry : buffers.shadowCache) {
        if (!entry->depth.IsNull()) {
            if (auto pushed = retired.TryPushBack(entry->depth); !pushed) {
                Log::Error(LogRenderer, "Renderer could not retire a shadow cache texture: {Error}",
                           ErrorCodeName(pushed.Error()));
            }
        }
    }

    buffers.shadowCache.Clear();
}

} // namespace rocks::render

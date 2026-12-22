// 지형 그리기 기록이다(Docs/Design/Renderer 45.2.10절 TNR1b3b2): 지형 그리기
// 항목(TerrainDrawItem)에서 메시 pass 그리기 묶음(DrawBatch)을 만든다. 공유 기하·heightmap
// 묶기·레코드 시작·LOD 블록 시작·LOD index 범위와 pass마다 파이프라인이다.
#include <Renderer/RendererGpu.h>

#include "RendererMaterialDraw.h"
#include "RendererMeshDraw.h"

#include <Core/Containers/BitArray.h>
#include <Core/Diagnostics/Log.h>
#include <Graphics/Device.h>
#include <RenderBase/PipelineStatePresets.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/MaterialVertexLayout.h>
#include <Renderer/RenderMaterialTable.h>
#include <Renderer/RenderTerrainTable.h>
#include <Renderer/Renderer.h>
#include <Renderer/RendererLog.h>
#include <Renderer/TerrainFrame.h>
#include <Renderer/TerrainSharedGeometry.h>
#include <RendererShaders/RendererShaderParameters.h>

namespace rocks::render {

namespace {

// 검정 fallback heightmap(UE GBlackTexture — 높이 (0 − 32768)/128 = −256 cm, 법선 (−1, −1, 0)
// 정규화 평면)의 형식과 byte 수다.
constexpr graphics::PixelFormat TerrainFallbackHeightmapFormat = graphics::PixelFormat::RGBA8Unorm;
constexpr uint32 TerrainFallbackHeightmapBytes = 4;

// heightmap 샘플러다(단계 0 정점 point·clamp, 1 픽셀 bilinear·clamp — UE
// LandscapeRender.cpp:2350–2352).
constexpr graphics::Filter TerrainHeightmapFilters[TerrainBindingStageCount] = {
    graphics::Filter::Point, graphics::Filter::Bilinear};

graphics::SamplerDesc TerrainHeightmapSamplerDesc(uint32 stage) noexcept {
    graphics::SamplerDesc desc;
    desc.filter = TerrainHeightmapFilters[stage];
    desc.addressU = graphics::AddressMode::Clamp;
    desc.addressV = graphics::AddressMode::Clamp;
    desc.addressW = graphics::AddressMode::Clamp;
    return desc;
}

// 머티리얼을 묶는 지형 그리기 pass인가다(위치 전용 Wireframe은 머티리얼이 없다).
bool IsTerrainMaterialPass(const TerrainDrawItem& item) noexcept {
    return item.pass == MeshPass::MaterialDepth || item.pass == MeshPass::BasePass ||
           item.pass == MeshPass::ShadowMaterial ||
           (item.pass == MeshPass::Wireframe && !item.material.IsNull());
}

const char* TerrainResourceStateName(RenderResourceState state) noexcept {
    switch (state) {
    case RenderResourceState::Pending:
        return "pending";
    case RenderResourceState::Ready:
        return "ready";
    case RenderResourceState::Failed:
        return "failed";
    case RenderResourceState::Retired:
        return "retired";
    }

    return "unknown";
}

} // namespace

bool BindTerrainHeightmap(GraphPassContext& pass, const DrawBatch& draw) noexcept {
    graphics::CommandContext& commands = pass.Commands();
    const graphics::TextureHandle texture = pass.Texture(draw.terrainHeightmap);
    for (uint32 stage = 0; stage < TerrainBindingStageCount; ++stage) {
        if (draw.terrainSlots->textures[stage] != NoTerrainBindingSlot) {
            commands.SetTexture(MaterialStages[stage], draw.terrainSlots->textures[stage], texture);
        }

        if (draw.terrainSlots->samplers[stage] != NoTerrainBindingSlot) {
            const graphics::SamplerDesc sampler = TerrainHeightmapSamplerDesc(stage);
            if (!commands.SetSampler(MaterialStages[stage], draw.terrainSlots->samplers[stage],
                                     &sampler)) {
                return false;
            }
        }
    }

    return true;
}

void UnbindTerrainHeightmap(graphics::CommandContext& commands,
                            const TerrainBindingSlots& slots) noexcept {
    for (uint32 stage = 0; stage < TerrainBindingStageCount; ++stage) {
        if (slots.textures[stage] != NoTerrainBindingSlot) {
            commands.ClearTexture(MaterialStages[stage], slots.textures[stage]);
        }

        if (slots.samplers[stage] != NoTerrainBindingSlot) {
            (void)commands.SetSampler(MaterialStages[stage], slots.samplers[stage], nullptr);
        }
    }
}

RendererGpu::TerrainMaterialPasses RendererGpu::TerrainPassesOf(graphics::Device& device,
                                                                RenderMaterialId id) noexcept {
    TerrainMaterialPasses out;
    MaterialGpu* material = PrepareMaterial(device, id);
    if (material != nullptr && material->terrain == nullptr) {
        // 사용 대상에 Terrain이 없는 머티리얼은 엔진 기본 머티리얼로 그린다(45.2.6절 — skinned와
        // 같은 규칙, 머티리얼 revision마다 Warning 한 번).
        if (!material->terrainFallbackReported) {
            material->terrainFallbackReported = true;
            Log::Warning(LogRenderer,
                         "Render material {Index}:{Generation} has no Terrain shaders; terrain "
                         "using it is drawn with the engine default material",
                         id.slot.index, id.slot.generation);
        }

        const RenderMaterialId engineDefault = renderer_->Materials().EngineDefault();
        MaterialGpu* fallback = PrepareMaterial(device, engineDefault);
        if (fallback != nullptr && fallback != material && fallback->terrain == nullptr &&
            !fallback->terrainFallbackReported) {
            fallback->terrainFallbackReported = true;
            Log::Error(LogRenderer,
                       "The engine default material {Index}:{Generation} has no Terrain shaders; "
                       "terrain that falls back to it is not drawn by material passes",
                       engineDefault.slot.index, engineDefault.slot.generation);
        }

        material = fallback;
    }

    if (material != nullptr && material->terrain != nullptr) {
        out.owner = material;
        out.passes = material->terrain.Get();
    }

    return out;
}

void RendererGpu::ReportTerrainHeightmapState(SceneBuffers& buffers, uint32 row,
                                              RenderHandle heightmap,
                                              RenderResourceState state) noexcept {
    Array<TerrainHeightmapReport>& reports = buffers.terrainHeightmapReports;
    if (row >= reports.Size() && !reports.TryResize(static_cast<usize>(row) + 1)) {
        // 기억 칸이 없으면 알리기만 못 한다(그리기는 상태대로 fallback을 묶는다).
        return;
    }

    TerrainHeightmapReport& report = reports[row];
    if (report.heightmap == heightmap && report.state == state) {
        return;
    }

    report.heightmap = heightmap;
    report.state = state;
    if (state != RenderResourceState::Ready) {
        Log::Warning(LogRenderer,
                     "Terrain row {Row} heightmap {Index}:{Generation} is {State}; it is drawn "
                     "with a black heightmap until the texture is ready",
                     row, heightmap.slot.index, heightmap.slot.generation,
                     TerrainResourceStateName(state));
    }
}

Result<GraphTexture> RendererGpu::TerrainFallbackHeightmap(TerrainDrawFrame& frame) noexcept {
    if (!frame.fallbackHeightmap.IsNull()) {
        return Result<GraphTexture>::Success(frame.fallbackHeightmap);
    }

    graphics::TextureDesc desc;
    desc.width = 1;
    desc.height = 1;
    desc.format = TerrainFallbackHeightmapFormat;
    desc.usage = graphics::TextureUsage::Sampled;
    auto texture = frame.graph->CreateTexture(desc, "TerrainFallbackHeightmap");
    if (!texture) {
        return texture;
    }

    // 그래프 텍스처는 써야 읽을 수 있다(VolumetricCloudShadowBlack과 같은 길).
    const uint8 black[TerrainFallbackHeightmapBytes] = {};
    if (auto uploaded = frame.graph->UploadTexture(
            texture.Value(), 0, Span<const uint8>(black, TerrainFallbackHeightmapBytes));
        !uploaded) {
        return Result<GraphTexture>::Failure(uploaded.Error());
    }

    frame.fallbackHeightmap = texture.Value();
    return texture;
}

Result<graphics::PipelineHandle> RendererGpu::TerrainMaterialPipelineFor(
    PipelineCache& cache, const TerrainDrawItem& item, const MaterialGpu& owner,
    const MaterialGpu& passes, const MaterialPassShaders& shaders,
    const TerrainDrawRequest& request, bool writesGBufferD) noexcept {
    MaterialVertexLayout layout;
    BuildTerrainVertexLayout(layout);
    GraphicsPipelineRequest pipeline;
    pipeline.set = shaders.vertexSet;
    pipeline.vertexEntry = shaders.vertexEntry;
    pipeline.pixelSet = shaders.pixelSet;
    pipeline.pixelEntry = shaders.pixelEntry;
    pipeline.state.layout.attributes =
        Span<const graphics::VertexAttribute>(layout.attributes, layout.attributeCount);
    pipeline.state.layout.streams =
        Span<const graphics::VertexStream>(layout.streams, layout.streamCount);
    // 메시 머티리얼 pass(recordMaterialDraws)와 같은 타깃·깊이 상태다.
    if (item.pass == MeshPass::BasePass) {
        SetBasePassColorTargets(pipeline.state, request.gbuffer, request.gbufferD, writesGBufferD);
        // prepass 켬: 깊이 쓰기 없이 GreaterEqual, early pass에서 마스크한 머티리얼만 Equal(UE
        // MaskedInEarlyPass — 결정 RB3). 끔: 쓰기와 함께 GreaterEqual.
        graphics::DepthStencilState depth = request.prepass ? DepthRead() : DepthReadWrite();
        const RenderMaterial* table = renderer_->Materials().Find(owner.id);
        if (request.prepass && passes.hasDepth && table != nullptr &&
            table->state.usesOpacityMask) {
            depth.depthCompare = graphics::CompareFunction::Equal;
        }

        pipeline.state.depthStencil = WithReceiveDecalStencil(depth);
    } else if (item.pass == MeshPass::Wireframe) {
        pipeline.state.colorTargetCount = 1;
        pipeline.state.colorFormats[0] = RendererSceneColorFormat;
        pipeline.state.depthStencil = DepthReadWrite();
    } else if (item.pass == MeshPass::ShadowMaterial) {
        pipeline.state.colorTargetCount = 0;
        pipeline.state.depthStencil = ShadowDepthState();
    } else {
        pipeline.state.colorTargetCount = 0;
        pipeline.state.depthStencil = DepthReadWrite();
    }

    const bool shadow = item.pass == MeshPass::ShadowMaterial;
    pipeline.state.depthFormat = shadow ? RendererShadowAtlasFormat : sceneDepthFormat_;
    pipeline.state.sampleCount = shadow ? 1u : request.sampleCount;
    pipeline.state.raster = RasterFor(item.cull);
    if (item.pass == MeshPass::Wireframe) {
        pipeline.state.raster.fillMode = graphics::FillMode::Wireframe;
    }

    pipeline.state.drawConstantBytes = sizeof(MeshDrawConstants);
    pipeline.state.bindings = MeshPassBindingNames();
    return cache.FindOrCreate(pipeline);
}

void RendererGpu::ReportTerrainRecordFailure(SceneBuffers& buffers, uint32 row,
                                             TerrainRecordStep step, const char* detail,
                                             ErrorCode error, StringView device) noexcept {
    Array<TerrainRecordFailure>& failures = buffers.terrainRecordFailures;
    // 기억 칸을 늘리지 못하면 되풀이를 막지 못할 뿐 실패는 그대로 알린다.
    const bool remembered =
        row < failures.Size() || failures.TryResize(static_cast<usize>(row) + 1).IsOk();
    if (remembered && !failures[row].Note(step, buffers.terrainRecordFrame)) {
        return;
    }

    Log::Error(LogRenderer,
               "Terrain row {Row} draw could not be recorded ({Step}: {Error}; device: {Device}); "
               "it is skipped",
               row, detail, ErrorCodeName(error), device);
}

Result<bool>
RendererGpu::RecordTerrainDraw(TerrainDrawFrame& frame, const TerrainDrawRequest& request,
                               const TerrainDrawItem& item, GraphPassAccesses& accesses,
                               Array<GraphTexture>& declared, DrawBatch& draw,
                               RenderMeshSection& section, TerrainDrawOutcome& outcome) noexcept {
    graphics::Device& device = *frame.device;
    const RenderTerrainTable& table = *frame.table;
    const TerrainFrame& terrain = renderer_->Terrain();
    const uint32 record =
        item.row < terrain.recordOfRow.Size() ? terrain.recordOfRow[item.row] : NoTerrainRecord;
    if (record == NoTerrainRecord || !table.IsRowAlive(item.row)) {
        outcome.incomplete = true;
        return Result<bool>::Success(false);
    }

    const TerrainRenderDesc& desc = table.Desc(item.row);
    const bool materialPass = IsTerrainMaterialPass(item);
    // 프로젝트 셰이더 집합이 없으면 머티리얼 그리기가 없다(메시 머티리얼 pass와 같다).
    if (materialPass && project_ == nullptr) {
        return Result<bool>::Success(false);
    }

    const graphics::DeviceFeatures& features = device.Caps().features;
    const PassShaders* positionShaders = nullptr;
    TerrainMaterialPasses chosen;
    const MaterialPassShaders* materialShaders = nullptr;
    bool writesGBufferD = false;
    if (!materialPass) {
        const bool open =
            item.pass == MeshPass::Wireframe ? wireframeTerrainOpen_ : terrainPositionOpen_;
        if (!open) {
            const bool wireframe = item.pass == MeshPass::Wireframe;
            bool& reported =
                wireframe ? terrainWireframeMissingReported_ : terrainPositionMissingReported_;
            if (!reported) {
                reported = true;
                Log::Error(LogRenderer,
                           "The engine shader set has no Terrain position-only {Pass} shaders (an "
                           "old cook); terrain is not drawn there",
                           wireframe ? "wireframe" : "depth and shadow");
            }

            outcome.incomplete = true;
            return Result<bool>::Success(false);
        }

        positionShaders = item.pass == MeshPass::Wireframe     ? &wireframeTerrainShaders_
                          : item.pass == MeshPass::ShadowDepth ? &shadowTerrainShaders_
                                                               : &depthTerrainShaders_;
    } else {
        chosen = TerrainPassesOf(device, item.material);
        const MaterialGpu* passes = chosen.passes;
        if (passes == nullptr || (item.pass == MeshPass::MaterialDepth && !passes->hasDepth) ||
            (item.pass == MeshPass::ShadowMaterial && !passes->hasShadow) ||
            (item.pass == MeshPass::Wireframe && !passes->hasWireframe)) {
            outcome.incomplete = true;
            return Result<bool>::Success(false);
        }

        // Deferred view의 머티리얼 depth는 GBuffer가 거부하는 머티리얼을 뺀다(메시와 같다 — 원인
        // Error는 base pass가 낸다).
        if (item.pass == MeshPass::MaterialDepth && request.gbuffer &&
            GBufferDrawFailure(*passes, true, features) != 0) {
            return Result<bool>::Success(false);
        }

        if (item.pass == MeshPass::BasePass && request.gbuffer) {
            const uint8 failure = GBufferDrawFailure(*passes, request.gbufferD, features);
            writesGBufferD = WritesGBufferD(passes->gbuffer);
            if (failure != 0) {
                ReportGBufferDrawFailure(*chosen.owner, failure);
                return Result<bool>::Success(false);
            }
        }

        materialShaders = item.pass == MeshPass::ShadowMaterial  ? &passes->shadow
                          : item.pass == MeshPass::Wireframe     ? &passes->wireframe
                          : item.pass == MeshPass::MaterialDepth ? &passes->depth
                          : request.gbuffer                      ? &passes->gbuffer
                                                                 : &passes->base;
    }

    // heightmap: Ready가 아니면 검정 fallback을 묶는다(Pending은 캐시·capture를 다시 그리게 표시,
    // Failed는 매 프레임 같으므로 완전으로 본다 — 45.2.10절).
    const RenderHandle heightmapHandle{desc.heightmap.slot};
    auto heightmapState = frame.handles->State(heightmapHandle);
    const RenderResourceState state =
        heightmapState ? heightmapState.Value() : RenderResourceState::Failed;
    ReportTerrainHeightmapState(*frame.buffers, item.row, heightmapHandle, state);
    GraphTexture heightmap;
    const bool fallback = state != RenderResourceState::Ready;
    if (!fallback) {
        auto imported = ImportTextureOnce(device, *frame.handles, *frame.graph,
                                          *frame.importedTextures, heightmapHandle);
        if (!imported) {
            ReportTerrainRecordFailure(*frame.buffers, item.row, TerrainRecordStep::HeightmapImport,
                                       "heightmap import", imported.Error(), StringView());
            outcome.incomplete = true;
            return Result<bool>::Success(false);
        }

        heightmap = imported.Value();
    } else {
        if (state == RenderResourceState::Pending) {
            outcome.pending = true;
            outcome.incomplete = true;
        }

        auto black = TerrainFallbackHeightmap(frame);
        if (!black) {
            return Result<bool>::Failure(black.Error());
        }

        heightmap = black.Value();
    }

    bool seen = false;
    for (const GraphTexture& entry : declared) {
        seen = seen || entry == heightmap;
    }

    if (!seen) {
        accesses.Texture(heightmap, graphics::ResourceAccess::SrvGraphics);
        if (auto pushed = declared.TryPushBack(heightmap); !pushed) {
            return Result<bool>::Failure(pushed.Error());
        }
    }

    // 공유 기하(실패한 키는 캐시가 Error 한 번을 냈다).
    auto geometry = terrainGeometry_.Find(device, *frame.handles, desc.subsectionSizeQuads,
                                          desc.numSubsections, *frame.retired);
    if (!geometry) {
        outcome.incomplete = true;
        return Result<bool>::Success(false);
    }

    const TerrainGeometryGpu& shared = *geometry.Value();
    if (item.lod >= shared.lodCount) {
        ReportTerrainRecordFailure(*frame.buffers, item.row, TerrainRecordStep::LodIndexRange,
                                   "LOD index range", ErrorCode::InvalidArgument, StringView());
        outcome.incomplete = true;
        return Result<bool>::Success(false);
    }

    const RenderHandle geometryHandles[] = {shared.vertices, shared.indices};
    for (const RenderHandle handle : geometryHandles) {
        auto geometryState = frame.handles->State(handle);
        if (!geometryState || geometryState.Value() != RenderResourceState::Ready) {
            ReportTerrainRecordFailure(
                *frame.buffers, item.row, TerrainRecordStep::GeometryState, "shared geometry state",
                geometryState ? ErrorCode::DependencyFailed : geometryState.Error(), StringView());
            outcome.incomplete = true;
            return Result<bool>::Success(false);
        }
    }

    auto vertices =
        ImportBufferOnce(*frame.graph, *frame.imported, shared.vertices, "TerrainVertices");
    auto indices =
        ImportBufferOnce(*frame.graph, *frame.imported, shared.indices, "TerrainIndices");
    if (!vertices || !indices) {
        ReportTerrainRecordFailure(*frame.buffers, item.row, TerrainRecordStep::GeometryImport,
                                   "shared geometry import",
                                   !vertices ? vertices.Error() : indices.Error(), StringView());
        outcome.incomplete = true;
        return Result<bool>::Success(false);
    }

    Result<graphics::PipelineHandle> pipeline =
        Result<graphics::PipelineHandle>::Failure(ErrorCode::InvalidArgument);
    if (materialPass) {
        pipeline = TerrainMaterialPipelineFor(*frame.cache, item, *chosen.owner, *chosen.passes,
                                              *materialShaders, request, writesGBufferD);
    } else {
        MaterialVertexLayout layout;
        BuildTerrainVertexLayout(layout);
        pipeline = SkinnedPositionPipelineFor(
            *frame.cache, item.pass, item.cull, layout,
            item.pass == MeshPass::ShadowDepth ? 1u : request.sampleCount, *positionShaders,
            nullptr);
    }

    if (!pipeline) {
        // 장치가 셰이더·파이프라인을 거부하면(DependencyFailed) 이유는 장치 LastError에만 있다.
        ReportTerrainRecordFailure(
            *frame.buffers, item.row, TerrainRecordStep::Pipeline, "pipeline", pipeline.Error(),
            pipeline.Error() == ErrorCode::DependencyFailed ? device.LastError() : StringView());
        outcome.incomplete = true;
        return Result<bool>::Success(false);
    }

    // View 상수 표본 수가 대상 표본 수와 다르면 masked coverage가 틀린다(31.10절 RS8c1 — 그림자는
    // 보지 않는다).
    if (materialPass && item.pass != MeshPass::ShadowMaterial &&
        request.viewConstantSamples != request.sampleCount) {
        ReportTerrainRecordFailure(*frame.buffers, item.row, TerrainRecordStep::SampleCount,
                                   "View msaaSampleCount differs from the target",
                                   ErrorCode::InvalidArgument, StringView());
        outcome.incomplete = true;
        return Result<bool>::Success(false);
    }

    const MaterialDraw* bound = nullptr;
    if (materialPass) {
        const char* step = "frame arena";
        auto made = BuildMaterialDraw(device, *frame.handles, *frame.graph, *frame.importedTextures,
                                      declared, accesses, *chosen.owner, *materialShaders, step);
        if (!made) {
            ReportTerrainRecordFailure(*frame.buffers, item.row, TerrainRecordStep::Material, step,
                                       made.Error(), StringView());
            outcome.incomplete = true;
            return Result<bool>::Success(false);
        }

        bound = made.Value();
    }

    accesses.Buffer(vertices.Value(), graphics::ResourceAccess::VertexOrIndex)
        .Buffer(indices.Value(), graphics::ResourceAccess::VertexOrIndex);
    const TerrainLodIndexRange& lod = shared.lods[item.lod];
    section.firstIndex = lod.first;
    section.indexCount = lod.count;
    draw = DrawBatch{};
    draw.pipeline = pipeline.Value();
    draw.streams[0] = vertices.Value();
    draw.streamCount = 1;
    draw.indexBuffer = indices.Value();
    draw.indexFormat = shared.indexFormat;
    draw.sections = &section;
    draw.sectionCount = 1;
    draw.instanceOffset = request.blockStart;
    draw.instanceCount = 1;
    draw.listEntry = request.phase == TerrainDrawPhase::Direct ? NoDrawListEntry : item.listEntry;
    draw.material = bound;
    draw.stencilReference =
        item.pass == MeshPass::BasePass && desc.receivesDecals ? RendererStencilReceiveDecal : 0u;
    draw.castContactShadow = item.pass == MeshPass::BasePass && desc.castContactShadow;
    draw.alphaHoldout = item.pass == MeshPass::BasePass && desc.holdout;
    draw.vertexInputRecord = record;
    if (positionShaders != nullptr) {
        draw.slotMap = &positionShaders->slotMap;
        draw.resourceMap = positionShaders->resourceMap.Get();
        draw.terrainSlots = &positionShaders->terrainSlots;
    } else {
        draw.terrainSlots = &materialShaders->terrainSlots;
    }

    draw.terrainHeightmap = heightmap;
    TerrainDrawRecord diagnostic;
    diagnostic.pass = item.pass;
    diagnostic.shadowCache = request.shadowCache;
    diagnostic.phase = request.phase;
    diagnostic.listEntry = item.listEntry;
    diagnostic.row = item.row;
    diagnostic.record = record;
    diagnostic.lod = item.lod;
    diagnostic.blockStart = request.blockStart;
    diagnostic.firstIndex = lod.first;
    diagnostic.indexCount = lod.count;
    diagnostic.fallbackHeightmap = fallback;
    if (auto pushed = lastFrameTerrainDraws_.TryPushBack(diagnostic); !pushed) {
        return Result<bool>::Failure(pushed.Error());
    }

    return Result<bool>::Success(true);
}

void RendererGpu::NoteTerrainIndirect(Span<const DrawBatch> draws) noexcept {
    // 그리기마다 진단 기록이 하나씩 같은 순서로 끝에 있다(RecordTerrainDraw).
    const usize first = lastFrameTerrainDraws_.Size() - draws.Size();
    for (usize index = 0; index < draws.Size(); ++index) {
        lastFrameTerrainDraws_[first + index].indirectArg = draws[index].firstArg;
    }
}

Result<Span<const DrawBatch>>
RendererGpu::RecordTerrainDraws(TerrainDrawFrame& frame, const TerrainDrawRequest& request,
                                GraphPassAccesses& accesses, TerrainDrawOutcome& outcome) noexcept {
    const auto inGroup = [&request](MeshPass pass) noexcept {
        switch (request.group) {
        case TerrainPassGroup::Depth:
            return pass == MeshPass::PositionDepth || pass == MeshPass::MaterialDepth;
        case TerrainPassGroup::Base:
            return pass == MeshPass::BasePass;
        case TerrainPassGroup::Shadow:
            return pass == MeshPass::ShadowDepth || pass == MeshPass::ShadowMaterial;
        case TerrainPassGroup::Wireframe:
            return pass == MeshPass::Wireframe;
        }

        return false;
    };
    usize itemCount = 0;
    for (const TerrainDrawItem& item : request.items) {
        itemCount += inGroup(item.pass) ? 1u : 0u;
    }

    if (itemCount == 0) {
        return Result<Span<const DrawBatch>>::Success(Span<const DrawBatch>());
    }

    // 원소 수가 장치 상한을 넘은 프레임은 지형을 그리지 않는다(Error는 Renderer가 넘는 동안 한 번 —
    // 결정 R18). 캐시·capture는 상한이 풀리면 다시 그린다.
    if (renderer_->Terrain().overLimit) {
        outcome.incomplete = true;
        outcome.pending = true;
        return Result<Span<const DrawBatch>>::Success(Span<const DrawBatch>());
    }

    auto draws = frame.graph->Arena().TryNewArray<DrawBatch>(itemCount);
    auto sections = frame.graph->Arena().TryNewArray<RenderMeshSection>(itemCount);
    if (!draws || !sections) {
        return Result<Span<const DrawBatch>>::Failure(ErrorCode::OutOfMemory);
    }

    // Deferred view의 위치 전용 depth는 그 행의 base 머티리얼을 GBuffer가 거부하면 뺀다(메시
    // rejectedInDeferredView와 같다 — 깊이만 남아 검은 실루엣이 뒤를 가리지 않게). 거부한 행을 행
    // 번호 bit로 한 번 모은다(항목마다 base 항목을 찾지 않는다).
    BitArray rejectedRows(*allocator_);
    if (request.group == TerrainPassGroup::Depth && request.gbuffer && project_ != nullptr) {
        const graphics::DeviceFeatures& features = frame.device->Caps().features;
        for (const TerrainDrawItem& base : request.items) {
            if (base.pass != MeshPass::BasePass) {
                continue;
            }

            const TerrainMaterialPasses passes = TerrainPassesOf(*frame.device, base.material);
            if (passes.passes == nullptr ||
                GBufferDrawFailure(*passes.passes, true, features) == 0) {
                continue;
            }

            if (base.row >= rejectedRows.Size()) {
                if (auto resized = rejectedRows.TryResize(static_cast<usize>(base.row) + 1);
                    !resized) {
                    return Result<Span<const DrawBatch>>::Failure(resized.Error());
                }
            }

            rejectedRows[base.row] = true;
        }
    }

    Array<GraphTexture> declared(*allocator_);
    usize drawCount = 0;
    for (const TerrainDrawItem& item : request.items) {
        if (!inGroup(item.pass)) {
            continue;
        }

        if (item.pass == MeshPass::PositionDepth && item.row < rejectedRows.Size() &&
            rejectedRows[item.row]) {
            continue;
        }

        auto recorded =
            RecordTerrainDraw(frame, request, item, accesses, declared, draws.Value()[drawCount],
                              sections.Value()[drawCount], outcome);
        if (!recorded) {
            return Result<Span<const DrawBatch>>::Failure(recorded.Error());
        }

        drawCount += recorded.Value() ? 1u : 0u;
    }

    return Result<Span<const DrawBatch>>::Success(
        Span<const DrawBatch>(draws.Value().Data(), drawCount));
}

} // namespace rocks::render

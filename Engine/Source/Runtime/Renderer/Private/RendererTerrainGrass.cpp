// 지형 grass map 그리기다(Docs/Design/Renderer 55.7절 TNR10 — UE FLandscapeGrassWeightExporter):
// 요청한 component의 머티리얼에서 GrassWeight 출력, 물리 머티리얼 번호와 정점 높이를 텍스처 하나에
// 그리고 readback으로 내보낸다.
#include <Renderer/RendererGpu.h>

#include "RendererMaterialDraw.h"
#include "RendererMeshDraw.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Math/Vector4.h>
#include <Graphics/Device.h>
#include <RenderBase/RenderLane.h>
#include <RenderData/RenderTerrainGrassMap.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/RadiaCardView.h>
#include <Renderer/RenderMaterialTable.h>
#include <Renderer/RenderTerrainTable.h>
#include <Renderer/Renderer.h>
#include <Renderer/RendererLog.h>
#include <Renderer/TerrainFrame.h>
#include <RendererShaders/RendererShaderParameters.h>
#include <RendererShaders/RendererShaderParameters.shaderparams.h>

namespace rocks::render {

namespace {

TraceScopeName TerrainGrassPassName("Renderer.TerrainGrassMap");

constexpr graphics::PixelFormat TerrainGrassMapFormat = graphics::PixelFormat::RGBA8Unorm;
// 정점 하나를 그리는 삼각형의 꼭짓점 수다.
constexpr uint32 TerrainGrassVertexCorners = 3;
// 장 수와 함께 담는, 마지막 장이 물리 머티리얼 번호라는 bit다(TerrainGrassPass.rsf와 같다).
constexpr uint32 TerrainGrassNumberLayerBit = 0x80000000u;
// 직교 view의 깊이 범위다(cm — 그림의 깊이는 읽지 않는다).
constexpr double TerrainGrassViewDepth = 2097152.0;

// component 원점에서 똑바로 내려다보는 직교 view다(UE FLandscapeGrassWeightExporter 생성자의 view).
// 그리는 자리는 셰이더가 정하므로 머티리얼이 읽는 값으로만 쓰인다. extent는 화면이 덮는 한
// 변(cm)이다.
RadiaCardView MakeTerrainGrassView(const Vec3d& origin, double extent, uint32 width,
                                   uint32 height) noexcept {
    RadiaCardView view;
    view.cameraLocation = origin;
    view.rect.width = width;
    view.rect.height = height;
    // 행 벡터 p·M이다. 오른쪽은 +X, 위는 −Y, 앞은 −Z다.
    view.translatedWorldToView = Mat4d::FromColumns(
        Vector4<double>(1.0, 0.0, 0.0, 0.0), Vector4<double>(0.0, -1.0, 0.0, 0.0),
        Vector4<double>(0.0, 0.0, -1.0, 0.0), Vector4<double>(0.0, 0.0, 0.0, 1.0));
    view.viewToTranslatedWorld = view.translatedWorldToView.Transposed();
    const double scale = 2.0 / extent;
    view.viewToClip = Mat4d::FromColumns(
        Vector4<double>(scale, 0.0, 0.0, 0.0), Vector4<double>(0.0, scale, 0.0, 0.0),
        Vector4<double>(0.0, 0.0, -1.0 / TerrainGrassViewDepth, 0.5),
        Vector4<double>(0.0, 0.0, 0.0, 1.0));
    view.clipToView = Mat4d::FromColumns(
        Vector4<double>(1.0 / scale, 0.0, 0.0, 0.0), Vector4<double>(0.0, 1.0 / scale, 0.0, 0.0),
        Vector4<double>(0.0, 0.0, -TerrainGrassViewDepth, 0.5 * TerrainGrassViewDepth),
        Vector4<double>(0.0, 0.0, 0.0, 1.0));
    view.translatedWorldToClip = view.translatedWorldToView * view.viewToClip;
    view.clipToTranslatedWorld = view.clipToView * view.viewToTranslatedWorld;
    return view;
}

// pass 람다가 값으로 잡는 기록이다.
struct TerrainGrassRecord {
    DrawBatch draw;
    const SharedConstantBindings* bindings = nullptr;
    const MeshPassParameters* parameters = nullptr;
    graphics::Viewport viewport;
    graphics::ScissorRect scissor;
    uint32 vertexCount = 0;
    uint32 layerCount = 0;
    bool hasNumberLayer = false;
};

// 그렸으면 참이다.
bool ExecuteTerrainGrass(GraphPassContext& pass, const TerrainGrassRecord& record) noexcept {
    graphics::CommandContext& commands = pass.Commands();
    commands.SetViewport(record.viewport);
    commands.SetScissor(record.scissor);
    commands.SetPipeline(record.draw.pipeline);
    const MaterialDraw& material = *record.draw.material;
    // LOD 블록 자리에 장 수와 번호 장이 있는지를 담는다(TerrainGrassPass.rsf).
    const uint32 layers =
        record.layerCount | (record.hasNumberLayer ? TerrainGrassNumberLayerBit : 0u);
    const MeshDrawConstants constants{layers, record.draw.texCoordCount, 0,
                                      record.draw.vertexInputRecord};
    const bool isBound =
        record.bindings->Apply(commands, material.slotMap) &&
        pass.SetParameters(*material.resourceMap, record.parameters) &&
        BindMaterial(pass, material) &&
        BindTerrainHeightmap(pass, *record.draw.terrainSlots, record.draw.terrainHeightmap,
                             TerrainHeightmapUse::Draw) &&
        commands.SetDrawConstants(graphics::DrawConstantBytes(constants));
    if (isBound) {
        commands.Draw(record.vertexCount, record.layerCount);
    } else {
        // 등록과 쿠킹이 맞으면 일어나지 않는다.
        Log::Error(LogRenderer, "The terrain grass map draw could not bind its constants, scene "
                                "resources or samplers; the request fails");
    }

    UnbindTerrainHeightmap(commands, *record.draw.terrainSlots, false);
    return isBound;
}

} // namespace

Result<ConstantBlock*> RendererGpu::TerrainGrassViewConstantBlock(SceneBuffers& scene,
                                                                  usize index) noexcept {
    while (scene.terrainGrassViewConstants.Size() <= index) {
        auto block = UniquePtr<ConstantBlock>::TryMake(
            *allocator_, *allocator_, shader::ShaderParameterLayoutOf<render::ViewConstants>(),
            ConstantBlockLifetime::PerFrame);
        if (!block || !block.Value()->Initialize() ||
            !scene.terrainGrassViewConstants.TryPushBack(Move(block.Value()))) {
            return Result<ConstantBlock*>::Failure(ErrorCode::OutOfMemory);
        }
    }

    return Result<ConstantBlock*>::Success(scene.terrainGrassViewConstants[index].Get());
}

Result<RendererGpu::TerrainMaterialPasses>
RendererGpu::TerrainGrassPassesOf(TerrainDrawFrame& frame, uint32 row) noexcept {
    using Passes = Result<TerrainMaterialPasses>;
    const TerrainRenderDesc& desc = frame.table->Desc(row);
    const RenderMaterialId id = desc.materials[desc.lodToMaterial[0]];
    const RenderMaterialTable& materials = renderer_->Materials();
    const RenderMaterial* material = id.IsNull() ? nullptr : materials.Find(id);
    if (material == nullptr) {
        return Passes::Failure(id.IsNull() ? ErrorCode::DependencyFailed : ErrorCode::NotReady);
    }

    // 셰이더를 컴파일하는 중이면 판정이 Skip이다(그림은 엔진 기본 머티리얼로 나온다).
    if (material->verdict == RenderMaterialVerdict::Wait ||
        material->reason == RenderMaterialReason::Compiling) {
        return Passes::Failure(ErrorCode::NotReady);
    }

    if (material->verdict != RenderMaterialVerdict::Draw || !material->terrainReady) {
        return Passes::Failure(ErrorCode::DependencyFailed);
    }

    // 이 pass가 읽을 것이 하나도 없는 머티리얼이라 셰이더를 만들지 않았다. 읽을 것이 있는데
    // 셰이더가 없는 것(아래)과 다르다.
    if (!TerrainGrassMaterialNeeded(material->traits)) {
        return Passes::Failure(ErrorCode::Unsupported);
    }

    MaterialGpu* owner = PrepareMaterial(*frame.device, id);
    if (owner == nullptr || owner->terrain == nullptr || !owner->terrain->hasTerrainGrass) {
        return Passes::Failure(ErrorCode::DependencyFailed);
    }

    for (const RenderHandle texture : owner->textures) {
        if (texture.IsNull()) {
            continue;
        }

        auto state = frame.handles->State(texture);
        if (!state || state.Value() != RenderResourceState::Ready) {
            return Passes::Failure(state && state.Value() == RenderResourceState::Pending
                                       ? ErrorCode::NotReady
                                       : ErrorCode::DependencyFailed);
        }
    }

    return Passes::Success(TerrainMaterialPasses{owner, owner->terrain.Get()});
}

Result<RenderHandle> RendererGpu::AddTerrainGrassPass(
    TerrainDrawFrame& frame, const RenderTerrainGrassMapRequest& request, usize index,
    const MeshPassParameters& parameters, Span<const GraphBufferView> bufferReads) noexcept {
    using Exported = Result<RenderHandle>;
    if (request.weightCount > TerrainGrassMapMaxWeights) {
        return Exported::Failure(ErrorCode::InvalidArgument);
    }

    const RenderTerrainTable& table = *frame.table;
    if (table.Find(request.terrain) == nullptr) {
        return Exported::Failure(ErrorCode::NotFound);
    }

    const uint32 row = request.terrain.slot.index;
    const TerrainFrame& terrain = renderer_->Terrain();
    if (terrain.overLimit) {
        return Exported::Failure(ErrorCode::CapacityExceeded);
    }

    if (table.GpuRow(row) == NoTerrainGpuRow) {
        return Exported::Failure(ErrorCode::NotReady);
    }

    const uint32 record =
        row < terrain.recordOfRow.Size() ? terrain.recordOfRow[row] : NoTerrainRecord;
    if (record == NoTerrainRecord || project_ == nullptr) {
        // 다른 지형과 같은 LOD 칸이라 그리지 않는 component다(테이블이 알렸다).
        return Exported::Failure(ErrorCode::DependencyFailed);
    }

    auto passes = TerrainGrassPassesOf(frame, row);
    if (!passes) {
        return Exported::Failure(passes.Error());
    }

    graphics::Device& device = *frame.device;
    RenderGraph& graph = *frame.graph;
    const TerrainRenderDesc& desc = table.Desc(row);
    const RenderHandle heightmapHandle{desc.heightmap.slot};
    auto heightmapState = frame.handles->State(heightmapHandle);
    if (!heightmapState || heightmapState.Value() != RenderResourceState::Ready) {
        return Exported::Failure(heightmapState &&
                                         heightmapState.Value() == RenderResourceState::Pending
                                     ? ErrorCode::NotReady
                                     : ErrorCode::DependencyFailed);
    }

    auto heightmap =
        ImportTextureOnce(device, *frame.handles, graph, *frame.importedTextures, heightmapHandle);
    if (!heightmap) {
        return Exported::Failure(heightmap.Error());
    }

    GraphPassAccesses accesses(graph);
    Array<GraphTexture> declared(*allocator_);
    accesses.Texture(heightmap.Value(), graphics::ResourceAccess::SrvGraphics);
    if (auto pushed = declared.TryPushBack(heightmap.Value()); !pushed) {
        return Exported::Failure(pushed.Error());
    }

    const MaterialPassShaders& shaders = passes.Value().passes->terrainGrass;
    const char* step = "frame arena";
    auto material = BuildMaterialDraw(device, *frame.handles, graph, *frame.importedTextures,
                                      declared, accesses, *passes.Value().owner, shaders, step);
    if (!material) {
        Log::Error(LogRenderer,
                   "The terrain grass map draw could not be recorded ({Step}: {Error})",
                   StringView(step), ErrorCodeName(material.Error()));
        return Exported::Failure(material.Error());
    }

    GraphicsPipelineRequest pipelineRequest;
    pipelineRequest.set = shaders.vertexSet;
    pipelineRequest.vertexEntry = shaders.vertexEntry;
    pipelineRequest.pixelSet = shaders.pixelSet;
    pipelineRequest.pixelEntry = shaders.pixelEntry;
    pipelineRequest.state.colorTargetCount = 1;
    pipelineRequest.state.colorFormats[0] = TerrainGrassMapFormat;
    pipelineRequest.state.raster = RasterFor(graphics::CullMode::None);
    pipelineRequest.state.drawConstantBytes = sizeof(MeshDrawConstants);
    pipelineRequest.state.bindings = MeshPassBindingNames();
    auto pipeline = frame.cache->FindOrCreate(pipelineRequest);
    if (!pipeline) {
        Log::Error(LogRenderer,
                   "The terrain grass map pipeline could not be created: {Error} (device: "
                   "{Device})",
                   ErrorCodeName(pipeline.Error()),
                   pipeline.Error() == ErrorCode::DependencyFailed ? device.LastError()
                                                                   : StringView());
        return Exported::Failure(pipeline.Error());
    }

    const uint32 verts = desc.componentSizeQuads + 1;
    const uint32 layers =
        TerrainGrassMapLayerCount(request.weightCount, request.readsPhysicalMaterial);
    const uint32 width = verts * layers;
    auto viewBlock = TerrainGrassViewConstantBlock(*frame.buffers, index);
    auto bindings = graph.Arena().TryNew<SharedConstantBindings>(*slots_);
    auto recorded = graph.Arena().TryNew<TerrainGrassRecord>();
    if (!viewBlock || !bindings || !recorded) {
        return Exported::Failure(ErrorCode::OutOfMemory);
    }

    ViewConstants constants;
    MakeRadiaCardViewConstants(MakeTerrainGrassView(desc.localToWorld.GetTranslation(),
                                                    2.0 * desc.bounds.sphereRadius + 1.0, width,
                                                    verts),
                               width, 1.0f, ViewConstants{}, constants);
    constants.invBufferSize = {1.0f / static_cast<float>(width), 1.0f / static_cast<float>(verts)};
    if (auto set = viewBlock.Value()->SetStruct(constants); !set) {
        return Exported::Failure(set.Error());
    }

    if (auto committed = viewBlock.Value()->Commit(device); !committed) {
        return Exported::Failure(committed.Error());
    }

    if (!bindings.Value()->Bind("View", viewBlock.Value()) ||
        !bindings.Value()->Bind("Scene", frame.buffers->sceneConstants.Get())) {
        return Exported::Failure(ErrorCode::InvalidArgument);
    }

    graphics::TextureDesc targetDesc;
    targetDesc.width = width;
    targetDesc.height = verts;
    targetDesc.format = TerrainGrassMapFormat;
    targetDesc.usage = graphics::TextureUsage::RenderTarget;
    auto target = graph.CreateTexture(targetDesc, "TerrainGrassMap");
    if (!target) {
        return Exported::Failure(target.Error());
    }

    accesses.RenderTarget(target.Value(), GraphLoadAction::Clear,
                          graphics::ClearColor{0.0f, 0.0f, 0.0f, 0.0f});
    for (const GraphBufferView view : bufferReads) {
        accesses.BufferView(view, graphics::ResourceAccess::SrvGraphics);
    }

    if (!parameters.systemTextures.perlinNoiseGradient.texture.IsNull()) {
        accesses
            .Texture(parameters.systemTextures.perlinNoiseGradient.texture,
                     graphics::ResourceAccess::SrvGraphics)
            .Texture(parameters.systemTextures.perlinNoise3D.texture,
                     graphics::ResourceAccess::SrvGraphics);
    }

    TerrainGrassRecord& out = *recorded.Value();
    out.draw.pipeline = pipeline.Value();
    out.draw.material = material.Value();
    out.draw.terrainSlots = &shaders.terrainSlots;
    out.draw.terrainHeightmap = heightmap.Value();
    out.draw.vertexInputRecord = record;
    out.bindings = bindings.Value();
    out.parameters = &parameters;
    out.viewport = graphics::Viewport{
        0.0f, 0.0f, static_cast<float>(width), static_cast<float>(verts), 0.0f, 1.0f};
    out.scissor = graphics::ScissorRect{0, 0, width, verts};
    out.vertexCount = verts * verts * TerrainGrassVertexCorners;
    out.layerCount = layers;
    out.hasNumberLayer = request.readsPhysicalMaterial;
    const TerrainGrassRecord* kept = &out;
    if (auto added = graph.AddPass(
            TerrainGrassPassName, GraphPassKind::Raster, GraphPassFlags::None, accesses,
            [this, kept, number = request.request](GraphPassContext& pass) noexcept {
                if (!ExecuteTerrainGrass(pass, *kept)) {
                    FailTerrainGrass(number, ErrorCode::DependencyFailed);
                }
            });
        !added) {
        return Exported::Failure(added.Error());
    }

    return graph.ExportTexture(target.Value());
}

Result<void> RendererGpu::AddTerrainGrassPasses(TerrainDrawFrame& frame,
                                                const MeshPassParameters& parameters,
                                                Span<const GraphBufferView> bufferReads) noexcept {
    const Span<const RenderTerrainGrassMapRequest> requests = renderer_->TerrainGrassMaps();
    // 내보낸 handle을 잃지 않게 자리를 먼저 확보한다.
    if (auto reserved =
            terrainGrassResults_.TryReserve(terrainGrassResults_.Size() + requests.Size());
        !reserved) {
        return reserved;
    }

    for (usize index = 0; index < requests.Size(); ++index) {
        TerrainGrassExport result;
        result.request = requests[index].request;
        auto drawn = AddTerrainGrassPass(frame, requests[index], index, parameters, bufferReads);
        if (drawn) {
            result.handle = drawn.Value();
        } else {
            result.error = drawn.Error();
        }

        (void)terrainGrassResults_.TryPushBack(result);
    }

    return Result<void>::Success();
}

void RendererGpu::FailTerrainGrass(uint32 request, ErrorCode error) noexcept {
    for (TerrainGrassExport& result : terrainGrassResults_) {
        if (result.request == request) {
            result.error = error;
        }
    }
}

void RendererGpu::DropTerrainGrassResults(Array<RenderHandle>& retired) noexcept {
    if (terrainGrassResults_.IsEmpty()) {
        return;
    }

    Log::Error(LogRenderer,
               "{Count} terrain grass maps were not posted for readback (FinishFrame was not "
               "called after the graph); they are dropped",
               static_cast<uint64>(terrainGrassResults_.Size()));
    for (const TerrainGrassExport& result : terrainGrassResults_) {
        if (!result.handle.IsNull() && !retired.TryPushBack(result.handle)) {
            Log::Error(LogRenderer,
                       "The terrain grass map of request {Request} could not be handed back for "
                       "retire",
                       result.request);
        }
    }

    terrainGrassResults_.Clear();
}

void RendererGpu::PostTerrainGrassReadbacks(RenderLane& lane, bool executed,
                                            Span<const RendererFramePacket> packets,
                                            Array<RenderHandle>& retired) noexcept {
    for (const RendererFramePacket& packet : packets) {
        for (const RenderTerrainGrassMapRequest& request : packet.terrainGrassMaps) {
            // 장면을 기록하지 못한 프레임이면 결과가 없다.
            TerrainGrassExport result;
            result.request = request.request;
            result.error = ErrorCode::NotReady;
            for (const TerrainGrassExport& entry : terrainGrassResults_) {
                if (entry.request == request.request) {
                    result = entry;
                    break;
                }
            }

            if (result.error == ErrorCode::None && !executed) {
                result.error = ErrorCode::DependencyFailed;
            }

            if (result.error == ErrorCode::None) {
                auto posted = lane.RequestReadback(
                    result.handle,
                    EncodeTerrainGrassMapTag(TerrainGrassMapTag{request.request, ErrorCode::None}));
                if (posted) {
                    continue;
                }

                result.error = posted.Error();
            }

            auto posted = lane.PostReadbackResult(
                RenderBlob{},
                EncodeTerrainGrassMapTag(TerrainGrassMapTag{request.request, result.error}));
            if (!posted) {
                // 기다리는 쪽에는 이 오류가 통지로 간다.
                Log::Error(LogRenderer,
                           "The result of terrain grass map request {Request} could not be kept: "
                           "{Error}",
                           request.request, ErrorCodeName(posted.Error()));
            }
        }
    }

    for (const TerrainGrassExport& result : terrainGrassResults_) {
        if (!result.handle.IsNull() && !retired.TryPushBack(result.handle)) {
            Log::Error(LogRenderer,
                       "The terrain grass map of request {Request} could not be handed back for "
                       "retire",
                       result.request);
        }
    }

    terrainGrassResults_.Clear();
}

} // namespace rocks::render

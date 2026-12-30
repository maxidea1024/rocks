#include <Renderer/GlobalDistanceFieldGpu.h>

#include <Base/InitializerList.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Graphics/Device.h>
#include <RenderBase/ComputeDispatch.h>
#include <Renderer/DistanceFieldGpu.h>
#include <Renderer/RenderView.h>
#include <Renderer/RendererDistanceFields.h>
#include <Renderer/RendererLog.h>
#include <Renderer/TerrainFieldScene.h>
#include <RendererShaders/DistanceFieldTraceShaderParameters.h>
#include <RendererShaders/DistanceFieldTraceShaderParameters.shaderparams.h>
#include <RendererShaders/DistanceFieldTraceShaderTypes.h>
#include <RendererShaders/GlobalDistanceFieldTerrainShaderParameters.h>
#include <RendererShaders/GlobalDistanceFieldTerrainShaderParameters.shaderparams.h>
#include <RendererShaders/GlobalDistanceFieldTerrainShaderTypes.h>
#include <RendererShaders/RendererShaderParameters.h>
#include <RendererShaders/RendererShaderParameters.shaderparams.h>
#include <RendererShaders/RendererShaderTypes.h>
#include <Shared/GlobalDistanceFieldLayout.h>

#include "DistanceFieldBindings.h"
#include "EngineComputeDispatch.h"
#include "GlobalDistanceFieldTerrainPasses.h"
#include "OwnedBuffer.h"
#include "PostPassHelpers.h"
#include "RendererMaterialDraw.h"

// 전역 거리장의 GPU 기록이다(Docs/Design/Renderer 37.5c절 3.2–3.4, UE
// UpdateGlobalDistanceFieldVolume).
namespace rocks::render {

namespace {

TraceScopeName GlobalFieldClearPassName("Renderer.GlobalDistanceFieldClear");
TraceScopeName GlobalFieldInitializePassName("Renderer.GlobalDistanceFieldInitialize");
TraceScopeName GlobalFieldObjectsPassName("Renderer.GlobalDistanceFieldObjects");
TraceScopeName GlobalFieldPageTilesPassName("Renderer.GlobalDistanceFieldPageTiles");
TraceScopeName GlobalFieldObjectGridPassName("Renderer.GlobalDistanceFieldObjectGrid");
TraceScopeName GlobalFieldPagesPassName("Renderer.GlobalDistanceFieldPages");
TraceScopeName GlobalFieldReturnArgumentsPassName("Renderer.GlobalDistanceFieldReturnArguments");
TraceScopeName GlobalFieldReturnPassName("Renderer.GlobalDistanceFieldReturn");
TraceScopeName GlobalFieldCompositePassName("Renderer.GlobalDistanceFieldComposite");
TraceScopeName GlobalFieldPageObjectsPassName("Renderer.GlobalDistanceFieldPageObjects");
TraceScopeName GlobalFieldMipPassName("Renderer.GlobalDistanceFieldMip");
TraceScopeName GlobalFieldSamplePassName("Renderer.GlobalDistanceFieldSample");
TraceScopeName GlobalFieldTracePassName("Renderer.GlobalDistanceFieldTrace");

constexpr const char* GlobalFieldPageAtlasLabel = "GlobalDistanceFieldPageAtlas";
constexpr const char* GlobalFieldCoverageAtlasLabel = "GlobalDistanceFieldCoverageAtlas";
constexpr const char* GlobalFieldMipLabel = "GlobalDistanceFieldMip";
constexpr const char* GlobalFieldPageTableLabel = "GlobalDistanceFieldPageTable";
constexpr const char* GlobalFieldFreePagesLabel = "GlobalDistanceFieldFreePages";
constexpr const char* GlobalFieldPageObjectsLabel = "GlobalDistanceFieldPageObjects";

// 층을 나누면 표가 셋이다: 움직이지 않는 층, 움직이는 층, 읽는 표.
constexpr uint32 GlobalFieldLayeredTables = 3;
constexpr uint32 MaxGlobalFieldObjectsPerCell = 8192;

graphics::PipelineBindingNames GlobalFieldObjectsNames() noexcept {
    graphics::PipelineBindingNames names;
    names.bufferViews[0] = DistanceFieldObjectsName;
    names.writableBuffers[0] = GlobalFieldObjectsOutputName;
    return names;
}

graphics::PipelineBindingNames GlobalFieldPageTilesNames() noexcept {
    graphics::PipelineBindingNames names;
    names.bufferViews[0] = GlobalFieldUpdateBoxesName;
    names.writableBuffers[0] = GlobalFieldCellsOutputName;
    names.writableBuffers[1] = GlobalFieldPagesOutputName;
    names.writableBuffers[2] = GlobalFieldArgumentsOutputName;
    return names;
}

graphics::PipelineBindingNames GlobalFieldObjectGridNames() noexcept {
    graphics::PipelineBindingNames names;
    names.bufferViews[0] = DistanceFieldObjectsName;
    names.bufferViews[1] = GlobalFieldObjectsName;
    names.bufferViews[2] = GlobalFieldCellsName;
    names.writableBuffers[0] = GlobalFieldCellObjectsOutputName;
    return names;
}

graphics::PipelineBindingNames GlobalFieldPagesNames() noexcept {
    graphics::PipelineBindingNames names;
    names.bufferViews[0] = DistanceFieldObjectsName;
    names.bufferViews[1] = DistanceFieldAssetsName;
    names.bufferViews[2] = DistanceFieldIndirectionName;
    names.bufferViews[3] = GlobalFieldPagesName;
    names.bufferViews[4] = GlobalFieldCellObjectsName;
    names.bufferViews[5] = GlobalFieldTerrainPagesName;
    names.writableBuffers[0] = GlobalFieldPageTableOutputName;
    names.writableBuffers[1] = GlobalFieldFreePagesOutputName;
    names.writableBuffers[2] = GlobalFieldReturnedOutputName;
    names.writableBuffers[3] = GlobalFieldCompositeOutputName;
    names.writableBuffers[4] = GlobalFieldArgumentsOutputName;
    return names;
}

graphics::PipelineBindingNames GlobalFieldReturnArgumentsNames() noexcept {
    graphics::PipelineBindingNames names;
    names.bufferViews[0] = GlobalFieldReturnedName;
    names.writableBuffers[0] = GlobalFieldFreePagesOutputName;
    names.writableBuffers[1] = GlobalFieldArgumentsOutputName;
    return names;
}

graphics::PipelineBindingNames GlobalFieldReturnNames() noexcept {
    graphics::PipelineBindingNames names;
    names.bufferViews[0] = GlobalFieldReturnedName;
    names.writableBuffers[0] = GlobalFieldFreePagesOutputName;
    return names;
}

graphics::PipelineBindingNames GlobalFieldInitializeNames() noexcept {
    graphics::PipelineBindingNames names;
    names.writableBuffers[0] = GlobalFieldFreePagesOutputName;
    return names;
}

graphics::PipelineBindingNames GlobalFieldCompositeNames() noexcept {
    graphics::PipelineBindingNames names;
    names.bufferViews[0] = DistanceFieldObjectsName;
    names.bufferViews[1] = DistanceFieldAssetsName;
    names.bufferViews[2] = DistanceFieldIndirectionName;
    names.bufferViews[3] = GlobalFieldCompositeName;
    names.bufferViews[4] = GlobalFieldCellObjectsName;
    names.writableBuffers[0] = GlobalFieldPageTableOutputName;
    names.writableTextures[1] = GlobalFieldPageAtlasOutputName;
    names.writableTextures[2] = GlobalFieldCoverageAtlasOutputName;
    return names;
}

graphics::PipelineBindingNames GlobalFieldPageObjectsNames() noexcept {
    graphics::PipelineBindingNames names;
    names.bufferViews[0] = DistanceFieldObjectsName;
    names.bufferViews[1] = DistanceFieldAssetsName;
    names.bufferViews[2] = DistanceFieldIndirectionName;
    names.bufferViews[3] = GlobalFieldCompositeName;
    names.bufferViews[4] = GlobalFieldCellObjectsName;
    names.bufferViews[5] = GlobalDistanceFieldPageTableName;
    names.writableBuffers[0] = GlobalFieldPageObjectsOutputName;
    return names;
}

graphics::PipelineBindingNames GlobalFieldMipNames() noexcept {
    graphics::PipelineBindingNames names;
    names.bufferViews[0] = GlobalDistanceFieldPageTableName;
    names.writableTextures[0] = GlobalFieldMipOutputName;
    return names;
}

graphics::PipelineBindingNames GlobalFieldMipPropagateNames() noexcept {
    graphics::PipelineBindingNames names;
    names.writableTextures[0] = GlobalFieldMipOutputName;
    return names;
}

graphics::PipelineBindingNames GlobalFieldSampleNames() noexcept {
    graphics::PipelineBindingNames names;
    names.bufferViews[0] = GlobalDistanceFieldClipmapsName;
    names.bufferViews[1] = GlobalDistanceFieldPageTableName;
    names.bufferViews[2] = GlobalFieldSampleInputsName;
    names.writableBuffers[0] = GlobalFieldSampleResultsName;
    return names;
}

graphics::PipelineBindingNames GlobalFieldTraceNames() noexcept {
    graphics::PipelineBindingNames names;
    names.bufferViews[0] = GlobalDistanceFieldClipmapsName;
    names.bufferViews[1] = GlobalDistanceFieldPageTableName;
    names.bufferViews[2] = GlobalFieldTraceInputsName;
    names.writableBuffers[0] = GlobalFieldTraceResultsName;
    return names;
}

// raw 버퍼 하나와 그 view들이다. counter는 앞의 word 하나만 덮는 쓰기 view다.
struct GlobalFieldBuffer {
    GraphBuffer buffer;
    GraphBufferView read;
    GraphBufferView write;
    GraphBufferView counter;
};

Result<GraphBufferView> GlobalFieldRawView(RenderGraph& graph, GraphBuffer buffer,
                                           graphics::ViewAccess access,
                                           uint64 elementCount = 0) noexcept {
    graphics::BufferViewDesc view;
    view.kind = graphics::BufferViewKind::Raw;
    view.access = access;
    view.elementCount = elementCount;
    return graph.CreateBufferView(buffer, view);
}

graphics::BufferDesc GlobalFieldBufferDesc(uint64 words) noexcept {
    graphics::BufferDesc desc;
    desc.size = words * sizeof(uint32);
    desc.usage = graphics::BufferUsage::ShaderRead | graphics::BufferUsage::ShaderWrite |
                 graphics::BufferUsage::Raw;
    return desc;
}

Result<GlobalFieldBuffer> CreateGlobalFieldBuffer(RenderGraph& graph,
                                                  const graphics::BufferDesc& desc,
                                                  const char* name) noexcept {
    using Out = Result<GlobalFieldBuffer>;
    auto buffer = graph.CreateBuffer(desc, name);
    if (!buffer) {
        return Out::Failure(buffer.Error());
    }

    auto read = GlobalFieldRawView(graph, buffer.Value(), graphics::ViewAccess::Read);
    auto write = GlobalFieldRawView(graph, buffer.Value(), graphics::ViewAccess::ReadWrite);
    auto counter = GlobalFieldRawView(graph, buffer.Value(), graphics::ViewAccess::ReadWrite, 1);
    if (!read || !write || !counter) {
        return Out::Failure(!read ? read.Error() : !write ? write.Error() : counter.Error());
    }

    GlobalFieldBuffer out;
    out.buffer = buffer.Value();
    out.read = read.Value();
    out.write = write.Value();
    out.counter = counter.Value();
    return Out::Success(out);
}

Result<GraphTexture> CreateGlobalFieldTexture(RenderGraph& graph, uint32 width, uint32 depth,
                                              const char* name) noexcept {
    graphics::TextureDesc desc;
    desc.dimension = graphics::TextureDimension::Texture3D;
    desc.width = width;
    desc.height = width;
    desc.depth = depth;
    desc.format = graphics::PixelFormat::R8Unorm;
    desc.usage = graphics::TextureUsage::Storage;
    return graph.CreateTexture(desc, name);
}

Result<GraphTextureView> GlobalFieldWriteView(RenderGraph& graph, GraphTexture texture) noexcept {
    graphics::TextureViewDesc write;
    write.access = graphics::ViewAccess::ReadWrite;
    return graph.CreateTextureView(texture, write);
}

template <typename Parameters>
void BindGlobalFieldScene(const DistanceFieldBinding& scene, Parameters& parameters) noexcept {
    parameters.distanceFieldObjects.view = scene.objects;
    parameters.distanceFieldAssets.view = scene.assets;
    parameters.distanceFieldIndirection.view = scene.indirection;
    parameters.distanceFieldAtlas.texture = scene.atlas;
    parameters.distanceFieldAtlas.sampler =
        post_pass::BilinearSampler(graphics::AddressMode::Clamp);
}

shader::ShaderFloat4 GlobalFieldFloat4(const shader::ShaderFloat3& value, double w) noexcept {
    return shader::ShaderFloat4{value.x, value.y, value.z, static_cast<float>(w)};
}

shader::ShaderFloat4 GlobalFieldFloat4(const Vec3d& value, double w) noexcept {
    return shader::ShaderFloat4{static_cast<float>(value.x), static_cast<float>(value.y),
                                static_cast<float>(value.z), static_cast<float>(w)};
}

uint32 GlobalFieldTableCount(const GlobalDistanceFieldLayout& layout) noexcept {
    return layout.layers == 1 ? 1 : GlobalFieldLayeredTables;
}

// 읽는 쪽이 쓰는 표의 시작(word)이다.
uint32 GlobalFieldReadTable(const GlobalDistanceFieldLayout& layout) noexcept {
    return (GlobalFieldTableCount(layout) - 1) * layout.clipmapCount * layout.PagesPerClipmap();
}

Vec3d GlobalFieldTexelScale(uint32 pageSize, const GlobalDistanceFieldLayout& layout) noexcept {
    const double side = static_cast<double>(GlobalDistanceFieldAtlasPagesPerAxis * pageSize);
    return Vec3d(1.0 / side, 1.0 / side, 1.0 / static_cast<double>(layout.atlasSlices * pageSize));
}

} // namespace

struct GlobalDistanceFieldGpu::SceneInputs {
    const DistanceFieldBinding& objects;
    Span<const TerrainFieldEntry> terrains;
    // 이 그래프에 둔 지형 텍스처다.
    Array<ImportedTexture>& imported;
};

struct GlobalDistanceFieldGpu::LayerUpdate {
    const DistanceFieldBinding& scene;
    const GlobalDistanceFieldClipmap& placed;
    Span<const GlobalDistanceFieldUpdateBox> boxes;
    uint32 clipmap = 0;
    // GlobalDistanceFieldLayer* 셰이더 상수다.
    uint32 layer = GlobalDistanceFieldLayerAll;
    uint32 objectsPerCell = 1;
    // 이 층에 드는 지형을 고른 것이다.
    GlobalDistanceFieldTerrainPasses* terrains = nullptr;
};

Result<void> OpenGlobalDistanceFieldShaders(Allocator& allocator, ShaderSet& shaders,
                                            GlobalDistanceFieldShaders& out) noexcept {
    GlobalDistanceFieldShaders opened;
    Result<void> result = Result<void>::Success();
    const auto open =
        [&](const shader::ShaderTypeName& type, const shader::ShaderParameterLayout& layout,
            const graphics::PipelineBindingNames& names, PostShaderPass& pass) noexcept {
            if (!result) {
                return;
            }

            auto made = post_pass::OpenPass(allocator, shaders, type, 0, layout, names);
            if (!made) {
                result = Result<void>::Failure(made.Error());
                return;
            }

            pass = Move(made.Value());
        };
    open(GlobalDistanceFieldObjectsComputeType,
         shader::ShaderParameterLayoutOf<GlobalDistanceFieldObjectsParameters>(),
         GlobalFieldObjectsNames(), opened.objects);
    open(GlobalDistanceFieldPageTilesComputeType,
         shader::ShaderParameterLayoutOf<GlobalDistanceFieldPageTilesParameters>(),
         GlobalFieldPageTilesNames(), opened.pageTiles);
    open(GlobalDistanceFieldObjectGridComputeType,
         shader::ShaderParameterLayoutOf<GlobalDistanceFieldObjectGridParameters>(),
         GlobalFieldObjectGridNames(), opened.objectGrid);
    open(GlobalDistanceFieldPagesComputeType,
         shader::ShaderParameterLayoutOf<GlobalDistanceFieldPagesParameters>(),
         GlobalFieldPagesNames(), opened.pages);
    open(GlobalDistanceFieldReturnArgumentsComputeType,
         shader::ShaderParameterLayoutOf<GlobalDistanceFieldReturnArgumentsParameters>(),
         GlobalFieldReturnArgumentsNames(), opened.returnArguments);
    open(GlobalDistanceFieldReturnComputeType,
         shader::ShaderParameterLayoutOf<GlobalDistanceFieldReturnParameters>(),
         GlobalFieldReturnNames(), opened.returnPages);
    open(GlobalDistanceFieldInitializeComputeType,
         shader::ShaderParameterLayoutOf<GlobalDistanceFieldInitializeParameters>(),
         GlobalFieldInitializeNames(), opened.initialize);
    open(GlobalDistanceFieldCompositeComputeType,
         shader::ShaderParameterLayoutOf<GlobalDistanceFieldCompositeParameters>(),
         GlobalFieldCompositeNames(), opened.composite);
    open(GlobalDistanceFieldPageObjectsComputeType,
         shader::ShaderParameterLayoutOf<GlobalDistanceFieldPageObjectsParameters>(),
         GlobalFieldPageObjectsNames(), opened.pageObjects);
    open(GlobalDistanceFieldTerrainPagesComputeType,
         shader::ShaderParameterLayoutOf<GlobalDistanceFieldTerrainPagesParameters>(),
         GlobalFieldTerrainPagesNames(), opened.terrainPages);
    open(GlobalDistanceFieldTerrainCompositeComputeType,
         shader::ShaderParameterLayoutOf<GlobalDistanceFieldTerrainCompositeParameters>(),
         GlobalFieldTerrainCompositeNames(), opened.terrainComposite);
    open(GlobalDistanceFieldTerrainObjectsComputeType,
         shader::ShaderParameterLayoutOf<GlobalDistanceFieldTerrainObjectsParameters>(),
         GlobalFieldTerrainObjectsNames(), opened.terrainObjects);
    open(GlobalDistanceFieldMipComputeType,
         shader::ShaderParameterLayoutOf<GlobalDistanceFieldMipParameters>(), GlobalFieldMipNames(),
         opened.mip);
    open(GlobalDistanceFieldMipPropagateComputeType,
         shader::ShaderParameterLayoutOf<GlobalDistanceFieldMipPropagateParameters>(),
         GlobalFieldMipPropagateNames(), opened.mipPropagate);
    open(GlobalDistanceFieldSampleComputeType,
         shader::ShaderParameterLayoutOf<GlobalDistanceFieldSampleParameters>(),
         GlobalFieldSampleNames(), opened.sample);
    open(GlobalDistanceFieldTraceSampleComputeType,
         shader::ShaderParameterLayoutOf<GlobalDistanceFieldTraceSampleParameters>(),
         GlobalFieldTraceNames(), opened.trace);
    if (!result) {
        return result;
    }

    opened.opened = true;
    out = Move(opened);
    return result;
}

GlobalDistanceFieldGpu::GlobalDistanceFieldGpu(Allocator& allocator) noexcept : views_(allocator) {
}

void GlobalDistanceFieldGpu::SetShaders(GlobalDistanceFieldShaders&& shaders) noexcept {
    shaders_ = Move(shaders);
    shadersMissingReported_ = false;
}

Result<void> GlobalDistanceFieldGpu::Prepare(const SceneGpuFrame& frame,
                                             RendererDistanceFields& fields,
                                             const DistanceFieldGpu& objects,
                                             RenderSceneId scene) noexcept {
    for (usize index = views_.Size(); index-- > 0;) {
        if (fields.FindGlobalView(views_[index].scene, views_[index].view) == nullptr) {
            ReleaseEntry(views_[index], frame.retired);
            (void)views_.TryRemoveAtSwap(index);
        }
    }

    // 다음 갱신이 이번에 준비된 지형을 넣는다(37.5s절 3.1).
    TerrainFieldScene* const terrains = fields.FindTerrains(scene);
    if (terrains != nullptr) {
        terrains->UpdateReadiness(frame.handles);
    }

    Array<ImportedTexture> imported(views_.GetAllocator());
    Result<void> result = Result<void>::Success();
    for (const UniquePtr<GlobalDistanceFieldViewState>& state : fields.GlobalViews()) {
        if (state->scene != scene) {
            continue;
        }

        ViewEntry* entry = FindEntry(scene, state->view);
        if (entry != nullptr) {
            entry->prepared = false;
            entry->binding = GlobalDistanceFieldBinding{};
        }

        if (state->updatedFrame != frame.number || !state->clipmaps.IsValid()) {
            continue;
        }

        if (!shaders_.IsOpen()) {
            if (!shadersMissingReported_) {
                shadersMissingReported_ = true;
                Log::Warning(LogRenderer,
                             "The global distance field needs its compute shaders (recook the "
                             "engine shaders); the views have no global distance field (reported "
                             "once)");
            }

            continue;
        }

        DistanceFieldBinding binding;
        if (!objects.FindBinding(scene, binding)) {
            state->clipmaps.Invalidate();
            continue;
        }

        if (entry == nullptr) {
            ViewEntry added;
            added.scene = scene;
            added.view = state->view;
            if (auto pushed = views_.TryPushBack(added); !pushed) {
                state->clipmaps.Invalidate();
                return pushed;
            }

            entry = &views_.Last();
        }

        const SceneInputs inputs{
            binding, terrains != nullptr ? terrains->Entries() : Span<const TerrainFieldEntry>(),
            imported};
        if (auto prepared = PrepareView(frame, *state, fields.Settings().global, inputs, *entry);
            !prepared) {
            // 일부만 만들었을 수 있다. 다음 갱신이 처음부터 만든다.
            state->clipmaps.Invalidate();
            entry->binding = GlobalDistanceFieldBinding{};
            entry->prepared = false;
            result = Move(prepared);
        }
    }

    return result;
}

Result<void> GlobalDistanceFieldGpu::PrepareView(const SceneGpuFrame& frame,
                                                 GlobalDistanceFieldViewState& state,
                                                 const GlobalDistanceFieldSettings& settings,
                                                 const SceneInputs& inputs,
                                                 ViewEntry& entry) noexcept {
    const GlobalDistanceFieldClipmaps& clipmaps = state.clipmaps;
    const GlobalDistanceFieldLayout& layout = clipmaps.Layout();
    bool available = false;
    if (entry.layout == layout) {
        auto imported = ImportResources(frame, entry);
        if (!imported) {
            return Result<void>::Failure(imported.Error());
        }

        available = imported.Value();
    }

    if (!available) {
        if (!clipmaps.Resets()) {
            // 만든 것을 잃었는데 이번 갱신은 일부만 다시 만든다. 다음 갱신이 처음부터 만든다.
            ReleaseEntry(entry, frame.retired);
            state.clipmaps.Invalidate();
            return Result<void>::Success();
        }

        if (auto created = CreateResources(frame, layout, entry); !created) {
            return created;
        }
    }

    if (clipmaps.Resets()) {
        if (auto reset = ResetPages(frame, entry); !reset) {
            return reset;
        }
    }

    for (uint32 clipmap = 0; clipmap < layout.clipmapCount; ++clipmap) {
        GlobalDistanceFieldTerrainPasses terrains(frame, shaders_, inputs.imported,
                                                  views_.GetAllocator());
        LayerUpdate update{inputs.objects, clipmaps.Clipmap(clipmap), {}};
        update.clipmap = clipmap;
        update.objectsPerCell =
            math::Clamp(settings.objectsPerCell, 1u, MaxGlobalFieldObjectsPerCell);
        // 지형은 움직이지 않는 층에 든다. 층을 나누지 않으면 하나뿐인 층에 든다.
        if (auto selected = terrains.Select(
                inputs.terrains, update.placed, layout, clipmap,
                clipmaps.Boxes(clipmap, layout.layers > 1 ? GlobalDistanceFieldLayer::Static
                                                          : GlobalDistanceFieldLayer::Full),
                settings.terrainThickness);
            !selected) {
            return selected;
        }

        update.terrains = &terrains;
        bool changed = false;
        if (layout.layers > 1) {
            update.layer = GlobalDistanceFieldLayerStatic;
            update.boxes = clipmaps.Boxes(clipmap, GlobalDistanceFieldLayer::Static);
            if (!update.boxes.IsEmpty()) {
                changed = true;
                if (auto updated = UpdateLayer(frame, update, entry); !updated) {
                    return updated;
                }
            }
        }

        update.layer =
            layout.layers > 1 ? GlobalDistanceFieldLayerMoving : GlobalDistanceFieldLayerAll;
        update.terrains = layout.layers > 1 ? nullptr : &terrains;
        update.boxes = clipmaps.Boxes(clipmap, GlobalDistanceFieldLayer::Full);
        if (!update.boxes.IsEmpty()) {
            changed = true;
            if (auto updated = UpdateLayer(frame, update, entry); !updated) {
                return updated;
            }
        }

        if (changed) {
            if (auto updated = UpdateMip(frame, clipmap, clipmaps.Clipmap(clipmap), entry);
                !updated) {
                return updated;
            }
        }
    }

    if (auto built = BuildBinding(frame, state, settings, entry); !built) {
        return built;
    }

    state.clipmaps.MarkBuilt();
    entry.prepared = true;
    return Result<void>::Success();
}

Result<bool> GlobalDistanceFieldGpu::ImportResources(const SceneGpuFrame& frame,
                                                     ViewEntry& entry) noexcept {
    using Out = Result<bool>;
    // 같은 그래프에서 이미 두었다(이번에 만든 것은 그래프가 끝나야 Ready다).
    if (entry.graphFrame == frame.number) {
        return Out::Success(true);
    }

    const GlobalDistanceFieldHandles& handles = entry.handles;
    for (const RenderHandle& handle : {handles.pageAtlas, handles.coverageAtlas, handles.mip,
                                       handles.pageTable, handles.freePages}) {
        auto state = frame.handles.State(handle);
        if (handle.IsNull() || !state || state.Value() != RenderResourceState::Ready) {
            return Out::Success(false);
        }
    }

    if (entry.layout.objectGrid) {
        auto state = frame.handles.State(handles.pageObjects);
        if (handles.pageObjects.IsNull() || !state || state.Value() != RenderResourceState::Ready) {
            return Out::Success(false);
        }

        auto pageObjects =
            frame.graph.ImportBuffer(handles.pageObjects, GlobalFieldPageObjectsLabel);
        if (!pageObjects) {
            return Out::Failure(pageObjects.Error());
        }

        entry.pageObjects = pageObjects.Value();
    }

    auto pageAtlas = frame.graph.ImportTexture(handles.pageAtlas, GlobalFieldPageAtlasLabel);
    auto coverageAtlas =
        frame.graph.ImportTexture(handles.coverageAtlas, GlobalFieldCoverageAtlasLabel);
    auto mip = frame.graph.ImportTexture(handles.mip, GlobalFieldMipLabel);
    auto pageTable = frame.graph.ImportBuffer(handles.pageTable, GlobalFieldPageTableLabel);
    auto freePages = frame.graph.ImportBuffer(handles.freePages, GlobalFieldFreePagesLabel);
    if (!pageAtlas || !coverageAtlas || !mip || !pageTable || !freePages) {
        return Out::Failure(!pageAtlas       ? pageAtlas.Error()
                            : !coverageAtlas ? coverageAtlas.Error()
                            : !mip           ? mip.Error()
                            : !pageTable     ? pageTable.Error()
                                             : freePages.Error());
    }

    entry.pageAtlas = pageAtlas.Value();
    entry.coverageAtlas = coverageAtlas.Value();
    entry.mip = mip.Value();
    entry.pageTable = pageTable.Value();
    entry.freePages = freePages.Value();
    entry.graphFrame = frame.number;
    return Out::Success(true);
}

Result<void> GlobalDistanceFieldGpu::CreateResources(const SceneGpuFrame& frame,
                                                     const GlobalDistanceFieldLayout& layout,
                                                     ViewEntry& entry) noexcept {
    ReleaseEntry(entry, frame.retired);
    auto pageAtlas = CreateGlobalFieldTexture(
        frame.graph, GlobalDistanceFieldAtlasPagesPerAxis * GlobalDistanceFieldPageSize,
        layout.atlasSlices * GlobalDistanceFieldPageSize, GlobalFieldPageAtlasLabel);
    auto coverageAtlas = CreateGlobalFieldTexture(
        frame.graph, GlobalDistanceFieldAtlasPagesPerAxis * GlobalDistanceFieldCoveragePageSize,
        layout.atlasSlices * GlobalDistanceFieldCoveragePageSize, GlobalFieldCoverageAtlasLabel);
    auto mip =
        CreateGlobalFieldTexture(frame.graph, layout.mipResolution,
                                 layout.mipResolution * layout.clipmapCount, GlobalFieldMipLabel);
    const uint64 tableWords =
        uint64{GlobalFieldTableCount(layout)} * layout.clipmapCount * layout.PagesPerClipmap();
    auto pageTable =
        frame.graph.CreateBuffer(GlobalFieldBufferDesc(tableWords), GlobalFieldPageTableLabel);
    auto freePages = frame.graph.CreateBuffer(
        GlobalFieldBufferDesc(uint64{layout.AtlasPages()} + 1), GlobalFieldFreePagesLabel);
    if (!pageAtlas || !coverageAtlas || !mip || !pageTable || !freePages) {
        return Result<void>::Failure(!pageAtlas       ? pageAtlas.Error()
                                     : !coverageAtlas ? coverageAtlas.Error()
                                     : !mip           ? mip.Error()
                                     : !pageTable     ? pageTable.Error()
                                                      : freePages.Error());
    }

    entry.pageAtlas = pageAtlas.Value();
    entry.coverageAtlas = coverageAtlas.Value();
    entry.mip = mip.Value();
    entry.pageTable = pageTable.Value();
    entry.freePages = freePages.Value();
    if (layout.objectGrid) {
        constexpr uint64 PageWords =
            uint64{GlobalDistanceFieldObjectCells} * GlobalDistanceFieldObjectsPerCell;
        auto pageObjects = frame.graph.CreateBuffer(
            GlobalFieldBufferDesc(layout.AtlasPages() * PageWords), GlobalFieldPageObjectsLabel);
        if (!pageObjects) {
            return Result<void>::Failure(pageObjects.Error());
        }

        entry.pageObjects = pageObjects.Value();
    }

    const auto exportTexture = [&frame](GraphTexture texture, RenderHandle& out) noexcept {
        auto exported = frame.graph.ExportTexture(texture, graphics::ResourceAccess::SrvCompute);
        if (exported) {
            out = exported.Value();
        }

        return exported ? Result<void>::Success() : Result<void>::Failure(exported.Error());
    };
    const auto exportBuffer = [&frame](GraphBuffer buffer, RenderHandle& out) noexcept {
        auto exported = frame.graph.ExportBuffer(buffer, graphics::ResourceAccess::SrvCompute);
        if (exported) {
            out = exported.Value();
        }

        return exported ? Result<void>::Success() : Result<void>::Failure(exported.Error());
    };
    Result<void> result = exportTexture(entry.pageAtlas, entry.handles.pageAtlas);
    if (result) {
        result = exportTexture(entry.coverageAtlas, entry.handles.coverageAtlas);
    }

    if (result) {
        result = exportTexture(entry.mip, entry.handles.mip);
    }

    if (result) {
        result = exportBuffer(entry.pageTable, entry.handles.pageTable);
    }

    if (result) {
        result = exportBuffer(entry.freePages, entry.handles.freePages);
    }

    if (result && layout.objectGrid) {
        result = exportBuffer(entry.pageObjects, entry.handles.pageObjects);
    }

    if (!result) {
        ReleaseEntry(entry, frame.retired);
        return result;
    }

    entry.layout = layout;
    entry.graphFrame = frame.number;
    return result;
}

Result<void> GlobalDistanceFieldGpu::ResetPages(const SceneGpuFrame& frame,
                                                const ViewEntry& entry) noexcept {
    auto table = GlobalFieldRawView(frame.graph, entry.pageTable, graphics::ViewAccess::ReadWrite);
    auto freePages =
        GlobalFieldRawView(frame.graph, entry.freePages, graphics::ViewAccess::ReadWrite);
    auto* parameters = frame.graph.AllocateParameters<GlobalDistanceFieldInitializeParameters>();
    if (!table || !freePages || parameters == nullptr) {
        return Result<void>::Failure(!table       ? table.Error()
                                     : !freePages ? freePages.Error()
                                                  : ErrorCode::OutOfMemory);
    }

    const GraphBufferView tables[] = {table.Value()};
    if (auto cleared =
            engine_compute::AddRawClear(frame.graph, tables, GlobalDistanceFieldNoPage,
                                        GlobalFieldClearPassName, GlobalFieldPageTableLabel);
        !cleared) {
        return cleared;
    }

    const uint32 pages = entry.layout.AtlasPages();
    parameters->globalFieldFreePagesOutput.view = freePages.Value();
    GlobalDistanceFieldInitializeConstants constants{};
    constants.initializeControl = shader::ShaderUint4{pages, 0u, 0u, 0u};
    return engine_compute::AddDispatch(
        frame.graph, frame.cache, frame.shaders, shaders_.initialize.entry,
        *shaders_.initialize.map, GlobalFieldInitializeNames(), parameters, constants,
        GraphTextureView{}, WrapGroupCount(GroupsFor(pages, GlobalDistanceFieldPageGroupSize)),
        GlobalFieldInitializePassName);
}

Result<void> GlobalDistanceFieldGpu::UpdateLayer(const SceneGpuFrame& frame,
                                                 const LayerUpdate& update,
                                                 const ViewEntry& entry) noexcept {
    RenderGraph& graph = frame.graph;
    const GlobalDistanceFieldLayout& layout = entry.layout;
    const uint32 objectCount = update.scene.objectCount;
    const uint32 pages = layout.PagesPerClipmap();
    const uint32 cellsPerAxis = layout.CellsPerAxis();
    const uint32 cells = cellsPerAxis * cellsPerAxis * cellsPerAxis;
    // 칸마다 모든 객체가 드는 것보다 크게 잡을 까닭이 없다.
    const uint32 cellObjects = cells * math::Max(math::Min(update.objectsPerCell, objectCount), 1u);

    // ---- 갱신 상자 ----
    Array<shader::ShaderFloat4> boxes(views_.GetAllocator());
    if (auto reserved =
            boxes.TryReserve(update.boxes.Size() * GlobalDistanceFieldUpdateBoxFloat4Count);
        !reserved) {
        return reserved;
    }

    for (const GlobalDistanceFieldUpdateBox& box : update.boxes) {
        (void)boxes.TryPushBack(GlobalFieldFloat4(box.center - update.placed.center, 0.0));
        (void)boxes.TryPushBack(GlobalFieldFloat4(box.extent, 0.0));
    }

    auto boxView = engine_compute::UploadRawBuffer(
        graph,
        engine_compute::BytesOf(Span<const shader::ShaderFloat4>(boxes.Data(), boxes.Size())),
        "GlobalDistanceFieldUpdateBoxes");
    if (!boxView) {
        return Result<void>::Failure(boxView.Error());
    }

    // ---- 이 층만 쓰는 버퍼 ----
    constexpr uint64 ArgumentWords = GlobalDistanceFieldArgumentBytes / sizeof(uint32);
    graphics::BufferDesc argumentDesc = GlobalFieldBufferDesc(ArgumentWords);
    argumentDesc.usage = argumentDesc.usage | graphics::BufferUsage::Indirect;
    auto objectList = CreateGlobalFieldBuffer(graph, GlobalFieldBufferDesc(uint64{objectCount} + 1),
                                              "GlobalDistanceFieldObjectList");
    auto cellList =
        CreateGlobalFieldBuffer(graph, GlobalFieldBufferDesc(cells), "GlobalDistanceFieldCells");
    auto pageList = CreateGlobalFieldBuffer(graph, GlobalFieldBufferDesc(uint64{pages} + 1),
                                            "GlobalDistanceFieldPages");
    auto cellObjectList =
        CreateGlobalFieldBuffer(graph, GlobalFieldBufferDesc(1 + uint64{cells} * 2 + cellObjects),
                                "GlobalDistanceFieldCellObjects");
    auto returnedList = CreateGlobalFieldBuffer(graph, GlobalFieldBufferDesc(uint64{pages} + 1),
                                                "GlobalDistanceFieldReturnedPages");
    auto compositeList = CreateGlobalFieldBuffer(graph, GlobalFieldBufferDesc(pages),
                                                 "GlobalDistanceFieldCompositePages");
    auto selectArguments =
        CreateGlobalFieldBuffer(graph, argumentDesc, "GlobalDistanceFieldSelectArguments");
    auto pageArguments =
        CreateGlobalFieldBuffer(graph, argumentDesc, "GlobalDistanceFieldPageArguments");
    for (const Result<GlobalFieldBuffer>* made :
         {&objectList, &cellList, &pageList, &cellObjectList, &returnedList, &compositeList,
          &selectArguments, &pageArguments}) {
        if (!*made) {
            return Result<void>::Failure(made->Error());
        }
    }

    const GraphBufferView counters[] = {
        objectList.Value().counter,   pageList.Value().counter,      cellObjectList.Value().counter,
        returnedList.Value().counter, selectArguments.Value().write, pageArguments.Value().write};
    if (auto cleared = engine_compute::AddRawClear(graph, counters, 0u, GlobalFieldClearPassName,
                                                   "The global distance field update counters");
        !cleared) {
        return cleared;
    }

    // ---- 상수 ----
    shader::ShaderFloat3 centerHigh;
    shader::ShaderFloat3 centerLow;
    SplitDoubleFloat(update.placed.center, centerHigh, centerLow);
    const uint32 tableStride = layout.clipmapCount * pages;
    const uint32 tableOffset = update.clipmap * pages;
    const uint32 table = update.layer == GlobalDistanceFieldLayerMoving ? tableStride : 0u;
    GlobalDistanceFieldUpdateConstants constants{};
    constants.clipmapCenterHigh = GlobalFieldFloat4(centerHigh, layout.Extent(update.clipmap));
    constants.clipmapCenterLow = GlobalFieldFloat4(centerLow, update.placed.minObjectRadius);
    constants.clipmapScroll = shader::ShaderUint4{update.placed.scroll[0], update.placed.scroll[1],
                                                  update.placed.scroll[2], layout.pagesPerAxis};
    constants.pageTables = shader::ShaderUint4{
        table + tableOffset, tableOffset, GlobalFieldReadTable(layout) + tableOffset, update.layer};
    constants.counts = shader::ShaderUint4{objectCount, static_cast<uint32>(update.boxes.Size()),
                                           cellObjects, layout.AtlasPages()};
    const auto dispatch = [&](const PostShaderPass& pass,
                              const graphics::PipelineBindingNames& names, const auto* parameters,
                              ComputeGroupCount groups, TraceScopeName& name,
                              const engine_compute::IndirectGroups& indirect) noexcept {
        return engine_compute::AddDispatch(graph, frame.cache, frame.shaders, pass.entry, *pass.map,
                                           names, parameters, constants, GraphTextureView{}, groups,
                                           name, indirect);
    };

    // ---- 객체 고르기 ----
    if (objectCount != 0) {
        auto* parameters = graph.AllocateParameters<GlobalDistanceFieldObjectsParameters>();
        if (parameters == nullptr) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        parameters->distanceFieldObjects.view = update.scene.objects;
        parameters->globalFieldObjectsOutput.view = objectList.Value().write;
        if (auto added =
                dispatch(shaders_.objects, GlobalFieldObjectsNames(), parameters,
                         WrapGroupCount(GroupsFor(objectCount, GlobalDistanceFieldObjectGroupSize)),
                         GlobalFieldObjectsPassName, {});
            !added) {
            return added;
        }
    }

    // ---- 칸과 page 고르기 ----
    auto* tiles = graph.AllocateParameters<GlobalDistanceFieldPageTilesParameters>();
    auto* grid = graph.AllocateParameters<GlobalDistanceFieldObjectGridParameters>();
    auto* allocate = graph.AllocateParameters<GlobalDistanceFieldPagesParameters>();
    auto* returnArguments =
        graph.AllocateParameters<GlobalDistanceFieldReturnArgumentsParameters>();
    auto* returned = graph.AllocateParameters<GlobalDistanceFieldReturnParameters>();
    auto* composite = graph.AllocateParameters<GlobalDistanceFieldCompositeParameters>();
    if (tiles == nullptr || grid == nullptr || allocate == nullptr || returnArguments == nullptr ||
        returned == nullptr || composite == nullptr) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    auto tableWrite = GlobalFieldRawView(graph, entry.pageTable, graphics::ViewAccess::ReadWrite);
    auto freeWrite = GlobalFieldRawView(graph, entry.freePages, graphics::ViewAccess::ReadWrite);
    auto atlasWrite = GlobalFieldWriteView(graph, entry.pageAtlas);
    auto coverageWrite = GlobalFieldWriteView(graph, entry.coverageAtlas);
    if (!tableWrite || !freeWrite || !atlasWrite || !coverageWrite) {
        return Result<void>::Failure(!tableWrite   ? tableWrite.Error()
                                     : !freeWrite  ? freeWrite.Error()
                                     : !atlasWrite ? atlasWrite.Error()
                                                   : coverageWrite.Error());
    }

    tiles->globalFieldUpdateBoxes.view = boxView.Value();
    tiles->globalFieldCellsOutput.view = cellList.Value().write;
    tiles->globalFieldPagesOutput.view = pageList.Value().write;
    tiles->globalFieldArgumentsOutput.view = selectArguments.Value().write;
    if (auto added = dispatch(shaders_.pageTiles, GlobalFieldPageTilesNames(), tiles,
                              ComputeGroupCount{cellsPerAxis, cellsPerAxis, cellsPerAxis},
                              GlobalFieldPageTilesPassName, {});
        !added) {
        return added;
    }

    // ---- 칸마다 객체 목록 ----
    grid->distanceFieldObjects.view = update.scene.objects;
    grid->globalFieldObjects.view = objectList.Value().read;
    grid->globalFieldCells.view = cellList.Value().read;
    grid->globalFieldCellObjectsOutput.view = cellObjectList.Value().write;
    if (auto added = dispatch(shaders_.objectGrid, GlobalFieldObjectGridNames(), grid,
                              ComputeGroupCount{}, GlobalFieldObjectGridPassName,
                              {selectArguments.Value().buffer, GlobalDistanceFieldCellArguments});
        !added) {
        return added;
    }

    // ---- 지형이 가까운 page ----
    // 표시하지 않았으면 셰이더가 읽지 않으므로 page 목록을 대신 묶는다.
    const bool hasTerrain = update.terrains != nullptr && !update.terrains->IsEmpty();
    allocate->globalFieldTerrainPages.view = pageList.Value().read;
    if (hasTerrain) {
        auto marks = update.terrains->AddPageMarks(
            constants, pageList.Value().read, pages,
            {selectArguments.Value().buffer, GlobalDistanceFieldPageArguments});
        if (!marks) {
            return Result<void>::Failure(marks.Error());
        }

        allocate->globalFieldTerrainPages.view = marks.Value();
        constants.terrains.z = 1u;
    }

    // ---- page 잡기와 놓기 ----
    BindGlobalFieldScene(update.scene, *allocate);
    allocate->globalFieldPages.view = pageList.Value().read;
    allocate->globalFieldCellObjects.view = cellObjectList.Value().read;
    allocate->globalFieldPageTableOutput.view = tableWrite.Value();
    allocate->globalFieldFreePagesOutput.view = freeWrite.Value();
    allocate->globalFieldReturnedOutput.view = returnedList.Value().write;
    allocate->globalFieldCompositeOutput.view = compositeList.Value().write;
    allocate->globalFieldArgumentsOutput.view = pageArguments.Value().write;
    if (auto added = dispatch(shaders_.pages, GlobalFieldPagesNames(), allocate,
                              ComputeGroupCount{}, GlobalFieldPagesPassName,
                              {selectArguments.Value().buffer, GlobalDistanceFieldPageArguments});
        !added) {
        return added;
    }

    returnArguments->globalFieldReturned.view = returnedList.Value().read;
    returnArguments->globalFieldFreePagesOutput.view = freeWrite.Value();
    returnArguments->globalFieldArgumentsOutput.view = pageArguments.Value().write;
    if (auto added = engine_compute::AddDispatch(
            graph, frame.cache, frame.shaders, shaders_.returnArguments.entry,
            *shaders_.returnArguments.map, GlobalFieldReturnArgumentsNames(), returnArguments,
            engine_compute::NoConstants{}, GraphTextureView{}, ComputeGroupCount{1, 1, 1},
            GlobalFieldReturnArgumentsPassName);
        !added) {
        return added;
    }

    returned->globalFieldReturned.view = returnedList.Value().read;
    returned->globalFieldFreePagesOutput.view = freeWrite.Value();
    if (auto added = engine_compute::AddDispatch(
            graph, frame.cache, frame.shaders, shaders_.returnPages.entry,
            *shaders_.returnPages.map, GlobalFieldReturnNames(), returned,
            engine_compute::NoConstants{}, GraphTextureView{}, ComputeGroupCount{},
            GlobalFieldReturnPassName,
            {pageArguments.Value().buffer, GlobalDistanceFieldReturnArguments});
        !added) {
        return added;
    }

    // ---- 합치기 ----
    BindGlobalFieldScene(update.scene, *composite);
    composite->globalFieldComposite.view = compositeList.Value().read;
    composite->globalFieldCellObjects.view = cellObjectList.Value().read;
    composite->globalFieldPageTableOutput.view = tableWrite.Value();
    composite->globalFieldPageAtlasOutput.view = atlasWrite.Value();
    composite->globalFieldCoverageAtlasOutput.view = coverageWrite.Value();
    if (auto added =
            dispatch(shaders_.composite, GlobalFieldCompositeNames(), composite,
                     ComputeGroupCount{}, GlobalFieldCompositePassName,
                     {pageArguments.Value().buffer, GlobalDistanceFieldCompositeArguments});
        !added) {
        return added;
    }

    auto tableRead = GlobalFieldRawView(graph, entry.pageTable, graphics::ViewAccess::Read);
    if (!tableRead) {
        return Result<void>::Failure(tableRead.Error());
    }

    GlobalDistanceFieldTerrainPasses::Targets terrainTargets;
    terrainTargets.compositePages = compositeList.Value().read;
    terrainTargets.pageTable = tableRead.Value();
    terrainTargets.pageAtlas = atlasWrite.Value();
    terrainTargets.coverageAtlas = coverageWrite.Value();
    if (hasTerrain) {
        if (auto added = update.terrains->AddComposite(
                constants, terrainTargets,
                {pageArguments.Value().buffer, GlobalDistanceFieldCompositeArguments});
            !added) {
            return added;
        }
    }

    if (!layout.objectGrid) {
        return Result<void>::Success();
    }

    // ---- 칸마다 가까운 객체 ----
    auto objectsWrite =
        GlobalFieldRawView(graph, entry.pageObjects, graphics::ViewAccess::ReadWrite);
    auto* pageObjects = graph.AllocateParameters<GlobalDistanceFieldPageObjectsParameters>();
    if (!objectsWrite || pageObjects == nullptr) {
        return Result<void>::Failure(!objectsWrite ? objectsWrite.Error() : ErrorCode::OutOfMemory);
    }

    BindGlobalFieldScene(update.scene, *pageObjects);
    pageObjects->globalFieldComposite.view = compositeList.Value().read;
    pageObjects->globalFieldCellObjects.view = cellObjectList.Value().read;
    pageObjects->globalDistanceFieldPageTable.view = tableRead.Value();
    pageObjects->globalFieldPageObjectsOutput.view = objectsWrite.Value();
    if (auto added =
            dispatch(shaders_.pageObjects, GlobalFieldPageObjectsNames(), pageObjects,
                     ComputeGroupCount{}, GlobalFieldPageObjectsPassName,
                     {pageArguments.Value().buffer, GlobalDistanceFieldPageObjectArguments});
        !added || !hasTerrain) {
        return added;
    }

    terrainTargets.pageObjects = objectsWrite.Value();
    return update.terrains->AddObjects(
        constants, terrainTargets,
        {pageArguments.Value().buffer, GlobalDistanceFieldPageObjectArguments});
}

Result<void> GlobalDistanceFieldGpu::UpdateMip(const SceneGpuFrame& frame, uint32 clipmap,
                                               const GlobalDistanceFieldClipmap& placed,
                                               ViewEntry& entry) noexcept {
    // 다섯 단계를 두 텍스처에 번갈아 쓴다. 홀수이므로 마지막이 남겨 둘 텍스처다.
    static_assert(GlobalDistanceFieldMipSteps % 2 == 1);
    const GlobalDistanceFieldLayout& layout = entry.layout;
    const uint32 resolution = layout.mipResolution;
    auto scratch = CreateGlobalFieldTexture(frame.graph, resolution, resolution,
                                            "GlobalDistanceFieldMipScratch");
    if (!scratch) {
        return Result<void>::Failure(scratch.Error());
    }

    auto mipWrite = GlobalFieldWriteView(frame.graph, entry.mip);
    auto scratchWrite = GlobalFieldWriteView(frame.graph, scratch.Value());
    auto table = GlobalFieldRawView(frame.graph, entry.pageTable, graphics::ViewAccess::Read);
    if (!mipWrite || !scratchWrite || !table) {
        return Result<void>::Failure(!mipWrite       ? mipWrite.Error()
                                     : !scratchWrite ? scratchWrite.Error()
                                                     : table.Error());
    }

    const uint32 slab = clipmap * resolution;
    const uint32 groupsPerAxis = GroupsFor(resolution, GlobalDistanceFieldVoxelGroupSize);
    const ComputeGroupCount groups{groupsPerAxis, groupsPerAxis, groupsPerAxis};
    GlobalDistanceFieldMipConstants constants{};
    constants.mipScroll = shader::ShaderUint4{placed.scroll[0], placed.scroll[1], placed.scroll[2],
                                              layout.pagesPerAxis};
    constants.mipPageAtlas = GlobalFieldFloat4(
        GlobalFieldTexelScale(GlobalDistanceFieldPageSize, layout), 1.0 / layout.mipFactor);
    constants.mipControl = shader::ShaderUint4{
        resolution, 0u, slab, GlobalFieldReadTable(layout) + clipmap * layout.PagesPerClipmap()};
    auto* first = frame.graph.AllocateParameters<GlobalDistanceFieldMipParameters>();
    if (first == nullptr) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    first->globalDistanceFieldPageTable.view = table.Value();
    first->globalDistanceFieldPageAtlas.texture = entry.pageAtlas;
    first->globalDistanceFieldPageAtlas.sampler =
        post_pass::BilinearSampler(graphics::AddressMode::Clamp);
    first->globalFieldMipOutput.view = mipWrite.Value();
    if (auto added =
            engine_compute::AddDispatch(frame.graph, frame.cache, frame.shaders, shaders_.mip.entry,
                                        *shaders_.mip.map, GlobalFieldMipNames(), first, constants,
                                        GraphTextureView{}, groups, GlobalFieldMipPassName);
        !added) {
        return added;
    }

    for (uint32 index = 1; index < GlobalDistanceFieldMipSteps; ++index) {
        const bool toScratch = index % 2 == 1;
        auto* parameters =
            frame.graph.AllocateParameters<GlobalDistanceFieldMipPropagateParameters>();
        if (parameters == nullptr) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        parameters->globalFieldMipSource.texture = toScratch ? entry.mip : scratch.Value();
        parameters->globalFieldMipOutput.view = toScratch ? scratchWrite.Value() : mipWrite.Value();
        constants.mipControl.y = toScratch ? slab : 0u;
        constants.mipControl.z = toScratch ? 0u : slab;
        if (auto added = engine_compute::AddDispatch(
                frame.graph, frame.cache, frame.shaders, shaders_.mipPropagate.entry,
                *shaders_.mipPropagate.map, GlobalFieldMipPropagateNames(), parameters, constants,
                GraphTextureView{}, groups, GlobalFieldMipPassName);
            !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> GlobalDistanceFieldGpu::BuildBinding(const SceneGpuFrame& frame,
                                                  const GlobalDistanceFieldViewState& state,
                                                  const GlobalDistanceFieldSettings& settings,
                                                  ViewEntry& entry) noexcept {
    const GlobalDistanceFieldLayout& layout = entry.layout;
    shader::ShaderFloat4
        values[GlobalDistanceFieldHeadFloat4Count +
               GlobalDistanceFieldMaxClipmaps * GlobalDistanceFieldClipmapFloat4Count] = {};
    values[GlobalDistanceFieldHeadCounts] = shader::ShaderFloat4{
        static_cast<float>(layout.clipmapCount), static_cast<float>(layout.pagesPerAxis),
        static_cast<float>(GlobalFieldReadTable(layout)), static_cast<float>(layout.mipFactor)};
    values[GlobalDistanceFieldHeadPageAtlas] = GlobalFieldFloat4(
        GlobalFieldTexelScale(GlobalDistanceFieldPageSize, layout), layout.mipResolution);
    values[GlobalDistanceFieldHeadCoverageAtlas] = GlobalFieldFloat4(
        GlobalFieldTexelScale(GlobalDistanceFieldCoveragePageSize, layout), layout.MipTransition());
    values[GlobalDistanceFieldHeadTrace] =
        shader::ShaderFloat4{settings.coveredExpandScale, settings.notCoveredExpandScale,
                             settings.notCoveredMinStepScale, 0.0f};
    values[GlobalDistanceFieldHeadDither] = shader::ShaderFloat4{
        settings.ditheredStepThreshold, settings.ditheredTraceThreshold, 0.0f, 0.0f};
    for (uint32 clipmap = 0; clipmap < layout.clipmapCount; ++clipmap) {
        const GlobalDistanceFieldClipmap& placed = state.clipmaps.Clipmap(clipmap);
        shader::ShaderFloat4* const row = values + GlobalDistanceFieldHeadFloat4Count +
                                          clipmap * GlobalDistanceFieldClipmapFloat4Count;
        row[GlobalDistanceFieldClipmapCenter] =
            GlobalFieldFloat4(placed.center - state.cameraLocation, layout.Extent(clipmap));
        row[GlobalDistanceFieldClipmapScroll] = shader::ShaderFloat4{
            static_cast<float>(placed.scroll[0]), static_cast<float>(placed.scroll[1]),
            static_cast<float>(placed.scroll[2]), static_cast<float>(layout.VoxelSize(clipmap))};
    }

    auto clipmapView =
        engine_compute::UploadFloat4Table(frame.graph, values, "GlobalDistanceFieldClipmaps");
    auto table = GlobalFieldRawView(frame.graph, entry.pageTable, graphics::ViewAccess::Read);
    if (!clipmapView || !table) {
        return Result<void>::Failure(!clipmapView ? clipmapView.Error() : table.Error());
    }

    entry.binding.clipmaps = clipmapView.Value();
    entry.binding.pageTable = table.Value();
    entry.binding.pageAtlas = entry.pageAtlas;
    entry.binding.coverageAtlas = entry.coverageAtlas;
    entry.binding.mip = entry.mip;
    if (layout.objectGrid) {
        auto pageObjects =
            GlobalFieldRawView(frame.graph, entry.pageObjects, graphics::ViewAccess::Read);
        if (!pageObjects) {
            return Result<void>::Failure(pageObjects.Error());
        }

        entry.binding.pageObjects = pageObjects.Value();
    }

    return Result<void>::Success();
}

bool GlobalDistanceFieldGpu::FindBinding(RenderSceneId scene, ViewId view,
                                         GlobalDistanceFieldBinding& out) const noexcept {
    out = GlobalDistanceFieldBinding{};
    for (const ViewEntry& entry : views_) {
        if (entry.scene == scene && entry.view == view && entry.prepared) {
            out = entry.binding;
            return true;
        }
    }

    return false;
}

Result<void> GlobalDistanceFieldGpu::RecordSample(const SceneGpuFrame& frame, RenderSceneId scene,
                                                  ViewId view, GraphBufferView inputs, uint32 count,
                                                  GraphBufferView results) noexcept {
    GlobalDistanceFieldBinding binding;
    if (!shaders_.IsOpen() || !FindBinding(scene, view, binding)) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    if (count == 0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto* parameters = frame.graph.AllocateParameters<GlobalDistanceFieldSampleParameters>();
    if (parameters == nullptr) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    FillGlobalDistanceFieldBinding(binding, *parameters);
    parameters->globalFieldSampleInputs.view = inputs;
    parameters->globalFieldSampleResults.view = results;
    GlobalDistanceFieldSampleConstants constants{};
    constants.sampleControl = shader::ShaderUint4{count, 0u, 0u, 0u};
    return engine_compute::AddDispatch(
        frame.graph, frame.cache, frame.shaders, shaders_.sample.entry, *shaders_.sample.map,
        GlobalFieldSampleNames(), parameters, constants, GraphTextureView{},
        WrapGroupCount(GroupsFor(count, GlobalDistanceFieldPageGroupSize)),
        GlobalFieldSamplePassName);
}

Result<void> GlobalDistanceFieldGpu::RecordTrace(const SceneGpuFrame& frame, RenderSceneId scene,
                                                 ViewId view, GraphBufferView inputs, uint32 count,
                                                 GraphBufferView results) noexcept {
    GlobalDistanceFieldBinding binding;
    if (!shaders_.IsOpen() || !FindBinding(scene, view, binding)) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    if (count == 0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto* parameters = frame.graph.AllocateParameters<GlobalDistanceFieldTraceSampleParameters>();
    if (parameters == nullptr) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    FillGlobalDistanceFieldBinding(binding, *parameters);
    parameters->globalFieldTraceInputs.view = inputs;
    parameters->globalFieldTraceResults.view = results;
    GlobalDistanceFieldSampleConstants constants{};
    constants.sampleControl = shader::ShaderUint4{count, 0u, 0u, 0u};
    return engine_compute::AddDispatch(
        frame.graph, frame.cache, frame.shaders, shaders_.trace.entry, *shaders_.trace.map,
        GlobalFieldTraceNames(), parameters, constants, GraphTextureView{},
        WrapGroupCount(GroupsFor(count, GlobalDistanceFieldPageGroupSize)),
        GlobalFieldTracePassName);
}

GlobalDistanceFieldHandles GlobalDistanceFieldGpu::Handles(RenderSceneId scene,
                                                           ViewId view) const noexcept {
    for (const ViewEntry& entry : views_) {
        if (entry.scene == scene && entry.view == view) {
            return entry.handles;
        }
    }

    return GlobalDistanceFieldHandles{};
}

GlobalDistanceFieldGpu::ViewEntry* GlobalDistanceFieldGpu::FindEntry(RenderSceneId scene,
                                                                     ViewId view) noexcept {
    for (ViewEntry& entry : views_) {
        if (entry.scene == scene && entry.view == view) {
            return &entry;
        }
    }

    return nullptr;
}

void GlobalDistanceFieldGpu::ReleaseEntry(ViewEntry& entry, Array<RenderHandle>& retired) noexcept {
    HandBackResource(entry.handles.pageAtlas, retired, GlobalFieldPageAtlasLabel);
    HandBackResource(entry.handles.coverageAtlas, retired, GlobalFieldCoverageAtlasLabel);
    HandBackResource(entry.handles.mip, retired, GlobalFieldMipLabel);
    HandBackResource(entry.handles.pageTable, retired, GlobalFieldPageTableLabel);
    HandBackResource(entry.handles.freePages, retired, GlobalFieldFreePagesLabel);
    HandBackResource(entry.handles.pageObjects, retired, GlobalFieldPageObjectsLabel);
    entry.layout = GlobalDistanceFieldLayout{};
    entry.graphFrame = NumericLimits<uint64>::Max();
    entry.binding = GlobalDistanceFieldBinding{};
    entry.prepared = false;
}

void GlobalDistanceFieldGpu::RemoveScene(RenderSceneId scene,
                                         Array<RenderHandle>& retired) noexcept {
    for (usize index = views_.Size(); index-- > 0;) {
        if (views_[index].scene == scene) {
            ReleaseEntry(views_[index], retired);
            (void)views_.TryRemoveAtSwap(index);
        }
    }
}

void GlobalDistanceFieldGpu::Release(Array<RenderHandle>& retired) noexcept {
    for (ViewEntry& entry : views_) {
        ReleaseEntry(entry, retired);
    }

    views_.Clear();
}

} // namespace rocks::render

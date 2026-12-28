#include "GlobalDistanceFieldTerrainPasses.h"

#include <Core/Math/MathUtility.h>
#include <Renderer/GlobalDistanceFieldTerrain.h>
#include <RendererShaders/GlobalDistanceFieldTerrainShaderParameters.h>
#include <RendererShaders/GlobalDistanceFieldTerrainShaderParameters.shaderparams.h>
#include <RendererShaders/GlobalDistanceFieldTerrainShaderTypes.h>
#include <RendererShaders/RendererShaderParameters.shaderparams.h>
#include <RendererShaders/RendererShaderTypes.h>

#include "PostPassHelpers.h"

namespace rocks::render {

namespace {

TraceScopeName GlobalFieldTerrainClearPassName("Renderer.GlobalDistanceFieldTerrainClear");
TraceScopeName GlobalFieldTerrainPagesPassName("Renderer.GlobalDistanceFieldTerrainPages");
TraceScopeName GlobalFieldTerrainCompositePassName("Renderer.GlobalDistanceFieldTerrainComposite");
TraceScopeName GlobalFieldTerrainObjectsPassName("Renderer.GlobalDistanceFieldTerrainObjects");

constexpr const char* GlobalFieldTerrainPagesLabel = "GlobalDistanceFieldTerrainPages";

// 상자가 갱신 상자 가운데 하나와 margin 안에서 겹치는가다.
bool TouchesUpdate(const Box<double>& bounds, Span<const GlobalDistanceFieldUpdateBox> boxes,
                   double margin) noexcept {
    const Vec3d center = bounds.Center();
    const Vec3d extent = bounds.HalfExtents() + Vec3d::Splat(margin);
    for (const GlobalDistanceFieldUpdateBox& box : boxes) {
        if (math::Abs(center.x - box.center.x) <= extent.x + box.extent.x &&
            math::Abs(center.y - box.center.y) <= extent.y + box.extent.y &&
            math::Abs(center.z - box.center.z) <= extent.z + box.extent.z) {
            return true;
        }
    }

    return false;
}

template <typename Parameters>
Result<void>
AddTerrainDispatch(const SceneGpuFrame& frame, const PostShaderPass& pass,
                   const graphics::PipelineBindingNames& names, const Parameters* parameters,
                   const GlobalDistanceFieldUpdateConstants& constants, TraceScopeName& name,
                   const engine_compute::IndirectGroups& groups) noexcept {
    return engine_compute::AddDispatch(frame.graph, frame.cache, frame.shaders, pass.entry,
                                       *pass.map, names, parameters, constants, GraphTextureView{},
                                       ComputeGroupCount{}, name, groups);
}

} // namespace

graphics::PipelineBindingNames GlobalFieldTerrainPagesNames() noexcept {
    graphics::PipelineBindingNames names;
    names.bufferViews[0] = GlobalFieldTerrainsName;
    names.bufferViews[1] = GlobalFieldPagesName;
    names.writableBuffers[0] = GlobalFieldTerrainPagesOutputName;
    return names;
}

graphics::PipelineBindingNames GlobalFieldTerrainCompositeNames() noexcept {
    graphics::PipelineBindingNames names;
    names.bufferViews[0] = GlobalFieldTerrainsName;
    names.bufferViews[1] = GlobalFieldCompositeName;
    names.bufferViews[2] = GlobalDistanceFieldPageTableName;
    names.writableTextures[0] = GlobalFieldPageAtlasOutputName;
    names.writableTextures[1] = GlobalFieldCoverageAtlasOutputName;
    return names;
}

graphics::PipelineBindingNames GlobalFieldTerrainObjectsNames() noexcept {
    graphics::PipelineBindingNames names;
    names.bufferViews[0] = GlobalFieldTerrainsName;
    names.bufferViews[1] = GlobalFieldCompositeName;
    names.bufferViews[2] = GlobalDistanceFieldPageTableName;
    names.writableBuffers[0] = GlobalFieldPageObjectsOutputName;
    return names;
}

GlobalDistanceFieldTerrainPasses::GlobalDistanceFieldTerrainPasses(
    const SceneGpuFrame& frame, const GlobalDistanceFieldShaders& shaders,
    Array<ImportedTexture>& imported, Allocator& allocator) noexcept
    : frame_(frame), shaders_(shaders), imported_(imported), batches_(allocator), rows_(allocator) {
}

Result<void> GlobalDistanceFieldTerrainPasses::Select(
    Span<const TerrainFieldEntry> entries, const GlobalDistanceFieldClipmap& placed,
    const GlobalDistanceFieldLayout& layout, uint32 clipmap,
    Span<const GlobalDistanceFieldUpdateBox> boxes, double thickness) noexcept {
    batches_.Clear();
    rows_.Clear();
    rowView_ = GraphBufferView{};
    // 갱신은 상자에 걸친 page를 통째로 다시 만든다. 그 page에서 영향 반경 안의 지형까지 본다.
    const double margin = layout.PageSize(clipmap) + layout.InfluenceRadius(clipmap);
    const TerrainFieldEntry* previous = nullptr;
    for (const TerrainFieldEntry& entry : entries) {
        if (!TouchesUpdate(entry.bounds, boxes, margin)) {
            continue;
        }

        if (previous == nullptr || !(previous->heightmap == entry.heightmap) ||
            !(previous->holes == entry.holes)) {
            const RenderHandle handles[] = {
                RenderHandle{entry.heightmap.slot},
                RenderHandle{entry.holes.IsNull() ? entry.heightmap.slot : entry.holes.slot}};
            // 지난 준비 뒤에 놓은 텍스처일 수 있다. 바뀐 값이 오면 목록이 다시 만들게 한다.
            auto heights = frame_.handles.State(handles[0]);
            auto holes = frame_.handles.State(handles[1]);
            if (!heights || !holes || heights.Value() != RenderResourceState::Ready ||
                holes.Value() != RenderResourceState::Ready) {
                continue;
            }

            auto heightmap = ImportTextureOnce(frame_.device, frame_.handles, frame_.graph,
                                               imported_, handles[0]);
            auto hole = ImportTextureOnce(frame_.device, frame_.handles, frame_.graph, imported_,
                                          handles[1]);
            if (!heightmap || !hole) {
                return Result<void>::Failure(!heightmap ? heightmap.Error() : hole.Error());
            }

            Batch batch;
            batch.heightmap = heightmap.Value();
            batch.holes = hole.Value();
            batch.first = static_cast<uint32>(rows_.Size() / GlobalFieldTerrainRowFloat4s);
            if (auto pushed = batches_.TryPushBack(batch); !pushed) {
                return pushed;
            }

            previous = &entry;
        }

        const usize first = rows_.Size();
        if (auto grown = rows_.TryResize(first + GlobalFieldTerrainRowFloat4s); !grown) {
            return grown;
        }

        PackGlobalFieldTerrain(entry, placed.center, thickness * layout.VoxelSize(clipmap),
                               rows_.Data() + first);
        ++batches_.Last().count;
    }

    if (batches_.IsEmpty()) {
        return Result<void>::Success();
    }

    auto view = engine_compute::UploadFloat4Table(frame_.graph, rows_.View(),
                                                  "GlobalDistanceFieldTerrains");
    if (!view) {
        return Result<void>::Failure(view.Error());
    }

    rowView_ = view.Value();
    return Result<void>::Success();
}

template <typename Parameters>
void GlobalDistanceFieldTerrainPasses::BindTerrains(const Batch& batch,
                                                    Parameters& parameters) const noexcept {
    parameters.globalFieldTerrains.view = rowView_;
    parameters.globalFieldTerrainHeightmap.texture = batch.heightmap;
    parameters.globalFieldTerrainHeightmap.sampler =
        post_pass::BilinearSampler(graphics::AddressMode::Clamp);
    parameters.globalFieldTerrainHoles.texture = batch.holes;
    parameters.globalFieldTerrainHoles.sampler =
        post_pass::BilinearSampler(graphics::AddressMode::Clamp);
}

GlobalDistanceFieldUpdateConstants GlobalDistanceFieldTerrainPasses::BatchConstants(
    const GlobalDistanceFieldUpdateConstants& constants, const Batch& batch) noexcept {
    GlobalDistanceFieldUpdateConstants out = constants;
    out.terrains = shader::ShaderUint4{batch.count, batch.first, 0u, 0u};
    return out;
}

Result<GraphBufferView> GlobalDistanceFieldTerrainPasses::AddPageMarks(
    const GlobalDistanceFieldUpdateConstants& constants, GraphBufferView pages, uint32 pageCount,
    const engine_compute::IndirectGroups& groups) noexcept {
    using Out = Result<GraphBufferView>;
    RenderGraph& graph = frame_.graph;
    graphics::BufferDesc desc;
    desc.size = uint64{pageCount} * sizeof(uint32);
    desc.usage = graphics::BufferUsage::ShaderRead | graphics::BufferUsage::ShaderWrite |
                 graphics::BufferUsage::Raw;
    auto buffer = graph.CreateBuffer(desc, GlobalFieldTerrainPagesLabel);
    if (!buffer) {
        return Out::Failure(buffer.Error());
    }

    graphics::BufferViewDesc view;
    view.kind = graphics::BufferViewKind::Raw;
    auto read = graph.CreateBufferView(buffer.Value(), view);
    view.access = graphics::ViewAccess::ReadWrite;
    auto write = graph.CreateBufferView(buffer.Value(), view);
    if (!read || !write) {
        return Out::Failure(!read ? read.Error() : write.Error());
    }

    const GraphBufferView targets[] = {write.Value()};
    if (auto cleared = engine_compute::AddRawClear(
            graph, targets, 0u, GlobalFieldTerrainClearPassName, GlobalFieldTerrainPagesLabel);
        !cleared) {
        return Out::Failure(cleared.Error());
    }

    for (const Batch& batch : batches_) {
        auto* parameters = graph.AllocateParameters<GlobalDistanceFieldTerrainPagesParameters>();
        if (parameters == nullptr) {
            return Out::Failure(ErrorCode::OutOfMemory);
        }

        BindTerrains(batch, *parameters);
        parameters->globalFieldPages.view = pages;
        parameters->globalFieldTerrainPagesOutput.view = write.Value();
        if (auto added = AddTerrainDispatch(
                frame_, shaders_.terrainPages, GlobalFieldTerrainPagesNames(), parameters,
                BatchConstants(constants, batch), GlobalFieldTerrainPagesPassName, groups);
            !added) {
            return Out::Failure(added.Error());
        }
    }

    return Out::Success(read.Value());
}

Result<void> GlobalDistanceFieldTerrainPasses::AddComposite(
    const GlobalDistanceFieldUpdateConstants& constants, const Targets& targets,
    const engine_compute::IndirectGroups& groups) noexcept {
    for (const Batch& batch : batches_) {
        auto* parameters =
            frame_.graph.AllocateParameters<GlobalDistanceFieldTerrainCompositeParameters>();
        if (parameters == nullptr) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        BindTerrains(batch, *parameters);
        parameters->globalFieldComposite.view = targets.compositePages;
        parameters->globalDistanceFieldPageTable.view = targets.pageTable;
        parameters->globalFieldPageAtlasOutput.view = targets.pageAtlas;
        parameters->globalFieldCoverageAtlasOutput.view = targets.coverageAtlas;
        if (auto added = AddTerrainDispatch(
                frame_, shaders_.terrainComposite, GlobalFieldTerrainCompositeNames(), parameters,
                BatchConstants(constants, batch), GlobalFieldTerrainCompositePassName, groups);
            !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> GlobalDistanceFieldTerrainPasses::AddObjects(
    const GlobalDistanceFieldUpdateConstants& constants, const Targets& targets,
    const engine_compute::IndirectGroups& groups) noexcept {
    for (const Batch& batch : batches_) {
        auto* parameters =
            frame_.graph.AllocateParameters<GlobalDistanceFieldTerrainObjectsParameters>();
        if (parameters == nullptr) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        BindTerrains(batch, *parameters);
        parameters->globalFieldComposite.view = targets.compositePages;
        parameters->globalDistanceFieldPageTable.view = targets.pageTable;
        parameters->globalFieldPageObjectsOutput.view = targets.pageObjects;
        if (auto added = AddTerrainDispatch(
                frame_, shaders_.terrainObjects, GlobalFieldTerrainObjectsNames(), parameters,
                BatchConstants(constants, batch), GlobalFieldTerrainObjectsPassName, groups);
            !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::render

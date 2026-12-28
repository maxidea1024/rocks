#include "RendererGpuRayMaterial.h"

#include <Base/InitializerList.h>
#include <Graphics/Device.h>
#include <RenderBase/SharedConstantBindings.h>
#include <RenderData/RenderMeshDesc.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/RenderMeshTable.h>
#include <Renderer/RenderTerrainTable.h>
#include <Renderer/Renderer.h>
#include <Renderer/SceneGpuFrame.h>
#include <Renderer/TerrainFrame.h>
#include <RendererShaders/RendererShaderTypes.h>

#include "RendererMaterialDraw.h"
#include "RendererMeshDraw.h"

// 광선 추적 장면의 머티리얼 CS(움직이는 정점, 마스크, 히트의 표면)가 함께 쓰는
// 도구다(Docs/Design/RayScene 4.7절, 8장).
namespace rocks::render {

uint64 RendererGpu::RayMeshInputHash(RayMeshInput input) noexcept {
    switch (input) {
    case RayMeshInput::Skinned:
        return SkinnedMeshVertexInputName.hash;
    case RayMeshInput::Morph:
        return SkinnedMeshMorphVertexInputName.hash;
    case RayMeshInput::Cloth:
        return SkinnedMeshClothVertexInputName.hash;
    case RayMeshInput::Spline:
        return SplineMeshVertexInputName.hash;
    case RayMeshInput::Terrain:
        return TerrainVertexInputName.hash;
    case RayMeshInput::Static:
        break;
    }

    return StaticMeshVertexInputName.hash;
}

RendererGpu::RayMeshInput RendererGpu::RaySkinnedInputOf(const RenderMesh& mesh,
                                                         uint32 section) noexcept {
    if (FindRenderClothSection(mesh, section) != nullptr) {
        return RayMeshInput::Cloth;
    }

    return mesh.morphTargetCount != 0 ? RayMeshInput::Morph : RayMeshInput::Skinned;
}

RendererGpu::MaterialGpu* RendererGpu::RayMeshPassesOf(MaterialGpu* owner,
                                                       RayMeshInput input) noexcept {
    if (owner == nullptr) {
        return nullptr;
    }

    const auto deformed = [owner](DeformedMeshInput value) noexcept {
        return owner->deformed[static_cast<uint32>(value)].Get();
    };
    switch (input) {
    case RayMeshInput::Skinned:
        return deformed(DeformedMeshInput::Skinned);
    case RayMeshInput::Morph:
        return deformed(DeformedMeshInput::Morph);
    case RayMeshInput::Cloth:
        return deformed(DeformedMeshInput::Cloth);
    case RayMeshInput::Spline:
        return deformed(DeformedMeshInput::Spline);
    case RayMeshInput::Terrain:
        return owner->terrain.Get();
    case RayMeshInput::Static:
        break;
    }

    return owner;
}

Result<GraphTexture> RendererGpu::RayTerrainHeightmap(const SceneGpuFrame& frame,
                                                      const RenderTerrainTable& table, uint32 row,
                                                      Array<ImportedTexture>& importedTextures,
                                                      TerrainDrawFrame& fallback) noexcept {
    const RenderHandle handle{table.Desc(row).heightmap.slot};
    auto state = frame.handles.State(handle);
    if (state && state.Value() == RenderResourceState::Pending) {
        return Result<GraphTexture>::Success(GraphTexture{});
    }

    if (state && state.Value() == RenderResourceState::Ready) {
        return ImportTextureOnce(frame.device, frame.handles, frame.graph, importedTextures,
                                 handle);
    }

    fallback.graph = &frame.graph;
    return TerrainFallbackHeightmap(fallback);
}

Result<bool> RendererGpu::PlanRayTerrain(const SceneGpuFrame& frame, const RayTerrainInputs& inputs,
                                         uint32 row, const RayTerrainGeometry& terrain,
                                         RayTerrainDraw& out) noexcept {
    using Out = Result<bool>;
    const TerrainFrame& data = renderer_->Terrain();
    if (data.overLimit || row >= data.recordOfRow.Size() ||
        data.recordOfRow[row] == NoTerrainRecord) {
        return Out::Success(false);
    }

    auto heightmap =
        RayTerrainHeightmap(frame, inputs.table, row, inputs.importedTextures, inputs.fallback);
    if (!heightmap || heightmap.Value().IsNull()) {
        return heightmap ? Out::Success(false) : Out::Failure(heightmap.Error());
    }

    auto grid = terrainRayGrids_.Find(frame.device, frame.handles, terrain.sideVertices,
                                      terrain.subsections);
    if (!grid) {
        // 캐시가 까닭을 알린다.
        return Out::Success(false);
    }

    auto source = inputs.sources.FindTerrain(frame, *grid.Value(), terrain, inputs.imported);
    if (!source) {
        return Out::Failure(source.Error());
    }

    out.source = source.Value();
    out.inputRecord = data.recordOfRow[row];
    out.lodBlock = terrain.lodBlock * data.lodCellCount;
    out.heightmap = heightmap.Value();
    return Out::Success(source.Value() != RayMeshSources::NotReady);
}

const char* RendererGpu::PrepareRayMaterialPass(const RenderMaterial& material, uint64 shaderType,
                                                uint64 meshInput,
                                                const graphics::PipelineBindingNames& names,
                                                uint32 textureCount, MaterialPassShaders& shaders,
                                                bool& ready, const char* ownConstant) noexcept {
    auto entry = project_->FindMaterialEntry(material.bundleId, shaderType, meshInput);
    if (!entry || !project_->EntryFeaturesSupported(entry.Value())) {
        return nullptr;
    }

    if (!OpenMaterialComputePass(*project_, entry.Value(), names, textureCount, shaders)) {
        return "ray tracing material binding maps could not be built";
    }

    for (const SharedConstantSlotUse& use : shaders.slotMap.Uses()) {
        bool known = false;
        for (const char* name : {"View", "Scene", "SkyLight", ownConstant}) {
            if (name != nullptr) {
                auto slot = slots_->FindByName(name);
                known = known || (slot && slot.Value() == use.slot);
            }
        }

        if (!known) {
            return nullptr;
        }
    }

    ready = true;
    return nullptr;
}

Result<SharedConstantBindings> RendererGpu::RayMaterialConstants(SceneBuffers& buffers,
                                                                 usize viewIndex) noexcept {
    using Out = Result<SharedConstantBindings>;
    auto view = ViewConstantBlock(buffers, viewIndex);
    auto skyLight = SkyLightConstantBlock(buffers);
    if (!view || !skyLight) {
        return Out::Failure(!view ? view.Error() : skyLight.Error());
    }

    SharedConstantBindings bindings(*slots_);
    if (!bindings.Bind("View", view.Value()) ||
        !bindings.Bind("Scene", buffers.sceneConstants.Get()) ||
        !bindings.Bind("SkyLight", skyLight.Value())) {
        return Out::Failure(ErrorCode::InvalidArgument);
    }

    return Out::Success(bindings);
}

void RendererGpu::DeclareRayMaterialResources(const MeshPassParameters& parameters,
                                              GraphPassAccesses& accesses) noexcept {
    constexpr graphics::ResourceAccess Read = graphics::ResourceAccess::SrvCompute;
    const SceneResources& scene = parameters.sceneResources;
    accesses.BufferView(scene.instanceData.view, Read)
        .BufferView(scene.instanceIndices.view, Read)
        .BufferView(scene.instanceGroups.view, Read)
        .BufferView(scene.instanceCustomData.view, Read)
        .BufferView(scene.skinData.view, Read)
        .BufferView(scene.morphDeltas.view, Read)
        .BufferView(scene.clothVertices.view, Read)
        .BufferView(scene.terrainData.view, Read)
        .BufferView(scene.particleData.view, Read);
    const SystemTextureResources& system = parameters.systemTextures;
    if (!system.perlinNoiseGradient.texture.IsNull()) {
        accesses.Texture(system.perlinNoiseGradient.texture, Read)
            .Texture(system.perlinNoise3D.texture, Read);
    }
}

} // namespace rocks::render

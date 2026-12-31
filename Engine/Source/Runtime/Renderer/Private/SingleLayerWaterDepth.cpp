#include <Renderer/SingleLayerWaterDepth.h>

#include <Renderer/RenderMaterialTable.h>
#include <RendererShaders/RendererShaderTypes.h>

namespace rocks::render {

Result<void> AppendWaterDepthBatches(const RenderMaterialTable& materials,
                                     Span<const InstanceBatch> waterBatches,
                                     Array<InstanceBatch>& engineBatches,
                                     Array<InstanceBatch>& materialBatches) noexcept {
    for (const InstanceBatch& water : waterBatches) {
        const RenderMaterial* const material = materials.Find(water.material);
        if (material == nullptr) {
            continue;
        }

        InstanceBatch batch = water;
        batch.pass = MeshPass::CustomDepth;
        // 물 pass만 읽는 값이다.
        batch.alphaHoldout = false;
        batch.lightmapAtlas = {};
        batch.lightmapTexCoordPair = 0;
        const bool isParticle = water.particleDraw != NoParticleDraw;
        const bool usesMaterial = isParticle || CustomDepthMaterialNeeded(material->traits);
        if (!usesMaterial) {
            batch.material = {};
        }

        const bool isEngineDraw = !usesMaterial && water.terrainRow == NoTerrainRow;
        Array<InstanceBatch>& target = isEngineDraw ? engineBatches : materialBatches;
        if (auto pushed = target.TryPushBack(batch); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::render

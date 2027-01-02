#include <Renderer/RendererGpu.h>

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/Renderer.h>
#include <Renderer/SceneGpuFrame.h>
#include <RendererShaders/RendererShaderTypes.h>

#include "PolyteBinDraws.h"

namespace rocks::render {

namespace polyte_velocity {

TraceScopeName PassName("Renderer.Velocity.PolyteMaterials");
TraceScopeName OffsetPassName("Renderer.MotionVectorOffset.Polyte");

} // namespace polyte_velocity

bool RendererGpu::NeedsPolyteMaterialVelocity(graphics::Device& device,
                                              Span<const PolyteShadingBin> bins,
                                              bool motionVectorOffset) noexcept {
    for (const PolyteShadingBin& bin : bins) {
        if (PolyteVelocityMaterialOf(device, bin, motionVectorOffset) != nullptr) {
            return true;
        }
    }

    return false;
}

RendererGpu::MaterialGpu* RendererGpu::PolyteVelocityMaterialOf(graphics::Device& device,
                                                                const PolyteShadingBin& bin,
                                                                bool motionVectorOffset) noexcept {
    // 준비 실패는 PrepareMaterial이 revision마다 한 번 알린다.
    MaterialGpu* const material = PrepareMaterial(device, bin.key.material);
    if (material == nullptr || material->polyte.Get() == nullptr ||
        !material->polyte->hasVelocity) {
        return nullptr;
    }

    const RenderMaterial* const found = renderer_->Materials().Find(material->id);
    return found != nullptr && MotionVectorOffsetPassNeeded(found->traits) == motionVectorOffset
               ? material
               : nullptr;
}

Result<void> RendererGpu::AddPolyteMaterialVelocity(const SceneGpuFrame& frame,
                                                    const polyte_bins::TilePassInputs& tiles,
                                                    Span<const GraphColorTarget> targets,
                                                    bool motionVectorOffset,
                                                    GraphPassAccesses& accesses,
                                                    ImportedTextures& importedTextures) noexcept {
    auto draws = frame.graph.Arena().TryNewArray<polyte_bins::Draw>(tiles.bins.Size());
    if (!draws) {
        return Result<void>::Failure(draws.Error());
    }

    graphics::PipelineDesc desc = polyte_bins::TilePassState();
    desc.colorTargetCount = static_cast<uint32>(targets.Size());
    desc.colorFormats[0] = sceneVelocityFormat_;
    if (motionVectorOffset) {
        desc.colorFormats[1] = MotionVectorOffsetFormat;
    }

    const auto state = frame.cache.AddState(desc);
    DeclaredTextures declared(*allocator_);
    usize drawCount = 0;
    for (const PolyteShadingBin& bin : tiles.bins) {
        MaterialGpu* const material =
            PolyteVelocityMaterialOf(frame.device, bin, motionVectorOffset);
        if (material == nullptr) {
            continue;
        }

        polyte_bins::Draw& draw = draws.Value()[drawCount];
        if (!RecordPolyteBinDraw(frame, bin, *material, material->polyte->velocity, state, accesses,
                                 importedTextures, declared, draw)) {
            continue;
        }

        const RenderMaterial* const found = renderer_->Materials().Find(material->id);
        if (found != nullptr && found->traits.hasPixelAnimation) {
            draw.constants.drawFlags |= MeshDrawFlagPixelAnimation;
        }

        ++drawCount;
    }

    if (drawCount == 0) {
        return Result<void>::Success();
    }

    polyte_bins::TilePassTargets output;
    output.colors = targets;
    output.passName = motionVectorOffset ? "motion vector offset pass" : "velocity pass";
    return polyte_bins::AddTilePass(
        frame.graph,
        motionVectorOffset ? polyte_velocity::OffsetPassName : polyte_velocity::PassName, tiles,
        output, Span<const polyte_bins::Draw>(draws.Value().Data(), drawCount), accesses);
}

} // namespace rocks::render

// 렌더러가 가상 텍스처의 페이지를 그리는 부분이다(Docs/Design/VirtualTexture 6장).
#include <Renderer/RendererGpu.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Graphics/Device.h>
#include <RenderBase/ShaderSet.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/RenderMaterialTable.h>
#include <Renderer/Renderer.h>
#include <Renderer/RendererLog.h>
#include <Renderer/RuntimeVirtualTextureFeedback.h>
#include <Renderer/RuntimeVirtualTexturePageView.h>
#include <Renderer/SceneGpuFrame.h>
#include <RendererShaders/RendererShaderTypes.h>
#include <RendererShaders/RendererShaderParameters.shaderparams.h>
#include <RendererShaders/VirtualTextureShaderParameters.shaderparams.h>
#include <RendererShaders/VirtualTextureShaderTypes.h>

#include "RendererMaterialDraw.h"

namespace rocks::render {

namespace {

// 프레임마다 다시 쓰는 블록의 목록에서 index번째다. 없으면 만든다.
template <typename Constants>
Result<ConstantBlock*> FrameConstantBlockAt(Allocator& allocator,
                                            Array<UniquePtr<ConstantBlock>>& blocks,
                                            usize index) noexcept {
    while (blocks.Size() <= index) {
        auto block = UniquePtr<ConstantBlock>::TryMake(allocator, allocator,
                                                       shader::ShaderParameterLayoutOf<Constants>(),
                                                       ConstantBlockLifetime::PerFrame);
        if (!block || !block.Value()->Initialize() || !blocks.TryPushBack(Move(block.Value()))) {
            return Result<ConstantBlock*>::Failure(ErrorCode::OutOfMemory);
        }
    }

    return Result<ConstantBlock*>::Success(blocks[index].Get());
}

} // namespace

const char* RendererGpu::PrepareVirtualTexturePasses(const RenderMaterial& material,
                                                     uint64 meshInput, uint32 textureCount,
                                                     MaterialGpu& target) noexcept {
    auto vertex = project_->FindMaterialEntry(material.bundleId,
                                              RuntimeVirtualTextureVertexType.hash, meshInput);
    if (!vertex) {
        return nullptr;
    }

    for (uint32 output = 0; output < RuntimeVirtualTexturePassOutputCount; ++output) {
        if (!RuntimeVirtualTexturePixelNeeded(material.traits, output)) {
            continue;
        }

        auto pixel = project_->FindMaterialEntry(
            material.bundleId, RuntimeVirtualTexturePixelType.hash, meshInput, output);
        if (!pixel) {
            continue;
        }

        auto shaders = UniquePtr<MaterialPassShaders>::TryMake(*allocator_, *allocator_);
        if (!shaders) {
            return "out of memory";
        }

        if (!OpenMaterialPass(*project_, vertex.Value(), *project_, pixel.Value(), textureCount,
                              *shaders.Value())) {
            return "runtime virtual texture binding maps could not be built";
        }

        target.virtualTexture[output] = Move(shaders.Value());
    }

    return nullptr;
}

Result<void> RendererGpu::AttachVirtualTextureFeedback(RenderGraph& graph,
                                                       GraphPassAccesses& accesses,
                                                       const MaterialPassShaders& shaders,
                                                       Array<GraphTexture>& declared,
                                                       MaterialDraw& draw) noexcept {
    if (shaders.feedbackConstantsSlot == NoMaterialBindingSlot) {
        return Result<void>::Success();
    }

    auto target = virtualTextureFeedback_.Current(graph);
    if (!target) {
        return Result<void>::Failure(target.Error());
    }

    draw.feedbackConstantsSlot = shaders.feedbackConstantsSlot;
    draw.feedbackBoard = target.Value().board;
    draw.feedbackConstants = target.Value().constants;
    for (const GraphTexture& entry : declared) {
        if (entry == target.Value().texture) {
            return Result<void>::Success();
        }
    }

    accesses.TextureView(target.Value().board, graphics::ResourceAccess::UavGraphics);
    return declared.TryPushBack(target.Value().texture);
}

bool RendererGpu::UsesVirtualTextureFeedback(const graphics::Device& device,
                                             const material::MaterialShaderTraitsFixed& traits,
                                             uint32 otherStorageImages) noexcept {
    const graphics::DeviceCaps& caps = device.Caps();
    const shader::ShaderFormatFacts& facts = project_->Library().Facts();
    if (WritesVirtualTextureFeedback(caps, traits, facts, otherStorageImages)) {
        return true;
    }

    if (!virtualTextureFeedbackLimitReported_ && caps.features.pixelStores &&
        VirtualTextureFeedbackPassNeeded(traits, facts)) {
        virtualTextureFeedbackLimitReported_ = true;
        Log::Warning(LogRenderer,
                     "This device allows {Images} storage images in a pixel shader and {Outputs} "
                     "pixel outputs in all (0: no shared limit), too few for materials to report "
                     "the virtual texture pages they read; pages only they read stay coarse",
                     caps.limits.pixel.storageImages, caps.limits.pixelOutputs);
    }

    return false;
}

bool RendererGpu::FeedbackNeedsDepthPass(const graphics::Device& device,
                                         const RenderViewResult& view) const noexcept {
    if (project_ == nullptr) {
        return false;
    }

    const shader::ShaderFormatFacts& facts = project_->Library().Facts();
    const auto needs = [&](RenderMaterialId id) noexcept {
        const RenderMaterial* const material = renderer_->Materials().Find(id);
        return material != nullptr &&
               VirtualTextureFeedbackNeedsDepthPass(device.Caps(), material->traits, facts);
    };
    for (const InstanceBatch& batch : view.baseBatches) {
        if (needs(batch.material)) {
            return true;
        }
    }

    for (const TerrainDrawItem& item : view.terrainDraws) {
        if (item.pass == MeshPass::BasePass && needs(item.material)) {
            return true;
        }
    }

    return false;
}

Result<void> RendererGpu::AppendMaterialVirtualTextureBindings(
    RenderGraph& graph, GraphPassAccesses& accesses, graphics::ResourceAccess access,
    const MaterialGpu& material, const MaterialPassShaders& shaders,
    MaterialTextureBinding* textures, uint32& textureCount,
    MaterialPagedTextureBinding* pagedTextures, uint32& pagedTextureCount,
    Array<GraphTexture>* declared) noexcept {
    constexpr uint32 TextureCount = VirtualTextureMaxLayers + 1;
    static_assert(TextureCount <= MaterialTextureBindingsPerSlot,
                  "a virtual texture slot fits the binding arrays");
    // 셰이더가 읽는 것만 선언하고 묶는다. 같은 접근을 두 번 선언하는 것은 그래프가 받는다.
    const auto declare = [&](GraphTexture texture) noexcept -> Result<void> {
        if (declared == nullptr) {
            accesses.Texture(texture, access);
            return Result<void>::Success();
        }

        for (const GraphTexture& entry : *declared) {
            if (entry == texture) {
                return Result<void>::Success();
            }
        }

        accesses.Texture(texture, access);
        return declared->TryPushBack(texture);
    };
    for (const MaterialVirtualTextureSlot& entry : material.virtualTextureSlots) {
        auto found = virtualTextureBindings_.Find(graph, entry.id, entry.content, entry.isAdaptive);
        if (!found) {
            return Result<void>::Failure(found.Error());
        }

        const RuntimeVirtualTextureBinding& binding = found.Value();
        if (binding.isMismatched && !material.virtualTextureMismatchReported) {
            material.virtualTextureMismatchReported = true;
            Log::Warning(LogRenderer,
                         "Material {Index}.{Generation} reads texture slot {Slot} as virtual "
                         "texture content {Content}, but {Asset} holds another content; the slot "
                         "is empty",
                         material.id.slot.index, material.id.slot.generation, entry.slot,
                         static_cast<uint32>(entry.content), entry.id.asset);
        }

        GraphTexture resources[TextureCount] = {binding.pageTable};
        for (uint32 layer = 0; layer < VirtualTextureMaxLayers; ++layer) {
            resources[layer + 1] = binding.layers[layer];
        }

        for (uint32 stage = 0; stage < MaterialStageCount; ++stage) {
            const usize place = static_cast<usize>(entry.slot) * MaterialStageCount + stage;
            const usize first = place * MaterialVirtualTextureSlotsPerStage;
            if (place >= shaders.textureSlots.Size() ||
                first + MaterialVirtualTextureSlotsPerStage > shaders.virtualTextureSlots.Size()) {
                continue;
            }

            const graphics::ShaderStage bindStage = MaterialBindStage(shaders.compute, stage);
            for (uint32 index = 0; index < TextureCount; ++index) {
                const uint32 bindSlot = index == 0 ? shaders.textureSlots[place]
                                                   : shaders.virtualTextureSlots[first + index - 1];
                if (bindSlot == NoMaterialBindingSlot) {
                    continue;
                }

                if (auto declaredOnce = declare(resources[index]); !declaredOnce) {
                    return declaredOnce;
                }

                textures[textureCount++] =
                    MaterialTextureBinding{bindStage, bindSlot, resources[index]};
            }

            const uint32 constantsSlot =
                shaders.virtualTextureSlots[first + MaterialVirtualTextureConstantsSlot];
            if (constantsSlot != NoMaterialBindingSlot) {
                pagedTextures[pagedTextureCount++] = MaterialPagedTextureBinding{
                    bindStage, NoMaterialBindingSlot, NoMaterialBindingSlot, constantsSlot,
                    binding.constants};
            }
        }
    }

    return Result<void>::Success();
}

Result<RendererGpu::VirtualTexturePagePlace> RendererGpu::OpenVirtualTexturePage(
    const SceneGpuFrame& frame, SceneBuffers& scene, const RuntimeVirtualTextureShape& shape,
    const VirtualTexturePage& page, const RuntimeVirtualTexturePageGrid& grid, uint32 cell,
    const ViewConstants& sceneView, usize index) noexcept {
    using ResultType = Result<VirtualTexturePagePlace>;
    auto viewBlock =
        FrameConstantBlockAt<ViewConstants>(*allocator_, scene.virtualTextureViewConstants, index);
    auto passBlock = FrameConstantBlockAt<RuntimeVirtualTexturePassConstants>(
        *allocator_, scene.virtualTexturePassConstants, index);
    // 두 블록은 같은 기록의 뒤에서 채운다. 묶는 것은 실행할 때다.
    auto skyLight = SkyLightConstantBlock(scene);
    auto skyAtmosphere = SkyAtmosphereConstantBlock(scene, 0);
    auto bindings = frame.graph.Arena().TryNew<SharedConstantBindings>(*slots_);
    if (!viewBlock || !passBlock || !skyLight || !skyAtmosphere || !bindings) {
        return ResultType::Failure(ErrorCode::OutOfMemory);
    }

    const RadiaCardView view = MakeRuntimeVirtualTexturePageView(shape, page, grid.Origin(cell));
    ViewConstants viewConstants;
    MakeRuntimeVirtualTexturePageViewConstants(view, grid.Size(), sceneView, viewConstants);
    Result<void> filled = viewBlock.Value()->SetStruct(viewConstants);
    if (filled) {
        filled = passBlock.Value()->SetStruct(MakeRuntimeVirtualTexturePassConstants(shape, page));
    }

    ConstantBlock* const committed[] = {viewBlock.Value(), passBlock.Value()};
    for (ConstantBlock* const block : committed) {
        if (filled) {
            filled = block->Commit(frame.device);
        }
    }

    if (!filled) {
        return ResultType::Failure(filled.Error());
    }

    SharedConstantBindings& bound = *bindings.Value();
    if (!bound.Bind("View", viewBlock.Value()) ||
        !bound.Bind("Scene", scene.sceneConstants.Get()) ||
        !bound.Bind("RuntimeVirtualTexturePass", passBlock.Value()) ||
        !bound.Bind("SkyLight", skyLight.Value()) ||
        !bound.Bind("SkyAtmosphere", skyAtmosphere.Value())) {
        return ResultType::Failure(ErrorCode::InvalidArgument);
    }

    auto viewport = frame.graph.Arena().TryNew<graphics::Viewport>(graphics::Viewport{
        static_cast<float>(view.rect.x), static_cast<float>(view.rect.y),
        static_cast<float>(view.rect.width), static_cast<float>(view.rect.height), 0.0f, 1.0f});
    auto scissor = frame.graph.Arena().TryNew<graphics::ScissorRect>(
        graphics::ScissorRect{view.rect.x, view.rect.y, view.rect.width, view.rect.height});
    if (!viewport || !scissor) {
        return ResultType::Failure(ErrorCode::OutOfMemory);
    }

    return ResultType::Success(VirtualTexturePagePlace{&bound, viewport.Value(), scissor.Value()});
}

} // namespace rocks::render

#include <Renderer/RendererGpu.h>

#include <Core/Diagnostics/Log.h>
#include <Graphics/Device.h>
#include <Platform/Atomics.h>
#include <RenderBase/EngineShaderTypes.h>
#include <RenderBase/FullscreenPass.h>
#include <RenderBase/ShaderSet.h>
#include <RenderBase/SharedConstantBindings.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/LightFunctionAtlas.h>
#include <Renderer/LightProfileAtlas.h>
#include <Renderer/Renderer.h>
#include <Renderer/RendererLog.h>
#include <RendererShaders/RendererShaderParameters.h>
#include <RendererShaders/RendererShaderParameters.shaderparams.h>
#include <RendererShaders/RendererShaderTypes.h>

#include "RendererMaterialDraw.h"

// 광원 함수 atlas slot pass다(Docs/Design/Renderer 32.14.7절 RS9e4 — UE LightFunctionAtlas.cpp
// RenderAtlasSlots). slot마다 광원 profile atlas slice 하나의 왼쪽 위 128²에 광원 함수 머티리얼을
// 그린다(매 프레임 — 시간에 따라 바뀌는 머티리얼).
namespace rocks::render {

namespace {

TraceScopeName LightFunctionAtlasPassName("Renderer.LightFunctionAtlas");
// 그리지 못한 slot의 값이다(감마 압축된 1 — 광원 함수 없이 그린 것과 같다).
constexpr graphics::ClearColor LightFunctionAtlasUnitClear{1.0f, 1.0f, 1.0f, 1.0f};

struct LightFunctionAtlasRecord {
    graphics::PipelineHandle pipeline;
    const MaterialDraw* material = nullptr;
    SharedConstantBindings bindings;
    const MeshPassParameters* parameters = nullptr;
    graphics::Viewport viewport;
    graphics::ScissorRect scissor;
    uint32* failures = nullptr;
};

void ExecuteLightFunctionAtlasPass(GraphPassContext& pass,
                                   const LightFunctionAtlasRecord& record) noexcept {
    graphics::CommandContext& commands = pass.Commands();
    commands.SetViewport(record.viewport);
    commands.SetScissor(record.scissor);
    commands.SetPipeline(record.pipeline);
    const MaterialDraw& material = *record.material;
    const bool bound = record.bindings.Apply(commands, material.slotMap) &&
                       pass.SetParameters(*material.resourceMap, record.parameters) &&
                       BindMaterial(pass, material);
    if (!bound) {
        // 틀린 값을 조용히 쓰지 않는다(그래프마다 Error 한 번 — slot 값은 정의되지 않는다).
        if (platform::AtomicFetchAdd(record.failures, 1u) == 0) {
            Log::Error(LogRenderer, "Renderer light function atlas pass could not bind its "
                                    "constants or resources; the light function slot is undefined");
        }

        return;
    }

    DrawFullscreenTriangle(commands);
}

} // namespace

const char* RendererGpu::PrepareLightFunctionPass(const RenderMaterial& material,
                                                  uint32 textureCount,
                                                  MaterialGpu& entry) noexcept {
    // 호환 아닌 머티리얼은 slot PS가 없다(렌더러 CPU 배정이 이미 뺀다 — 32.14.7절).
    if (!LightFunctionAtlasPassNeeded(material.traits)) {
        return nullptr;
    }

    auto vertex = shaders_->FindEntry(FullscreenTriangleVertexType.hash, shader::NoVertexInputType);
    if (!vertex) {
        return "the engine shader set has no FullscreenTriangleVertex";
    }

    auto pixel = project_->FindMaterialEntry(material.bundleId, LightFunctionAtlasPixelType.hash,
                                             shader::NoVertexInputType);
    if (!pixel) {
        return "the light function atlas shader is missing from the project shader set";
    }

    if (!OpenMaterialPass(*shaders_, vertex.Value(), *project_, pixel.Value(), textureCount,
                          entry.lightFunction)) {
        return "light function atlas binding maps could not be built";
    }

    entry.hasLightFunction = true;
    return nullptr;
}

Result<void> RendererGpu::AddLightFunctionAtlasPasses(
    graphics::Device& device, const RenderHandleTable& handles, RenderGraph& graph,
    PipelineCache& cache, Array<ImportedTexture>& importedTextures,
    const MeshPassParameters* sceneParameters, const SharedConstantBindings& bindings,
    bool renderTarget, GraphTexture atlas) noexcept {
    const Span<const RenderMaterialId> slots = renderer_->LightFunctionSlots();
    if (slots.IsEmpty()) {
        return Result<void>::Success();
    }

    // CPU로 올린 배열(채우기 셰이더 없음)은 그릴 수 없다 — slot 값은
    // 1이다(PrepareLightProfileAtlas가 Error를 남겼다).
    if (!renderTarget || atlas.IsNull() || sceneParameters == nullptr) {
        return Result<void>::Success();
    }

    auto failures = graph.Arena().TryNew<uint32>(0u);
    if (!failures) {
        return Result<void>::Failure(failures.Error());
    }

    const uint32 firstSlice = renderer_->LightProfileAtlas().FirstLightFunctionSlice();
    const float side = static_cast<float>(LightFunctionAtlasSlotResolution);
    for (uint32 slot = 0; slot < slots.Size(); ++slot) {
        const RenderMaterialId id = slots[slot];
        MaterialGpu* material = PrepareMaterial(device, id);
        GraphPassAccesses accesses(graph);
        GraphColorTarget target;
        target.texture = atlas;
        target.slice = firstSlice + slot;
        if (material == nullptr || !material->hasLightFunction) {
            // 준비 실패는 PrepareMaterial이 revision마다 알린다. PS가 없으면 여기서 한 번 알린다.
            if (material != nullptr && !material->lightFunctionFailureReported) {
                material->lightFunctionFailureReported = true;
                Log::Warning(LogRenderer,
                             "Render material {Index}:{Generation} has no light function atlas "
                             "shader; its lights are drawn without a light function",
                             id.slot.index, id.slot.generation);
            }

            target.load = GraphLoadAction::Clear;
            target.clear = LightFunctionAtlasUnitClear;
            accesses.ColorTarget(target);
            if (auto added = graph.AddPass(LightFunctionAtlasPassName, GraphPassKind::Raster,
                                           GraphPassFlags::None, accesses,
                                           [](GraphPassContext&) noexcept {});
                !added) {
                return Result<void>::Failure(added.Error());
            }

            continue;
        }

        const MaterialPassShaders& shaders = material->lightFunction;
        GraphicsPipelineRequest request;
        request.set = shaders.vertexSet;
        request.vertexEntry = shaders.vertexEntry;
        request.pixelSet = shaders.pixelSet;
        request.pixelEntry = shaders.pixelEntry;
        request.state.colorTargetCount = 1;
        request.state.colorFormats[0] = LightProfileAtlasFormat;
        request.state.depthStencil.depthTest = false;
        request.state.depthStencil.depthWrite = false;
        request.state.raster.cullMode = graphics::CullMode::None;
        request.state.drawConstantBytes = 0;
        request.state.bindings = MeshPassBindingNames();
        auto pipeline = cache.FindOrCreate(request);
        auto drawMaterial = graph.Arena().TryNew<MaterialDraw>();
        auto textureBindings = graph.Arena().TryNewArray<MaterialTextureBinding>(
            MaterialTextureBindingCapacity(material->textures.Size()));
        auto pagedBindings = graph.Arena().TryNewArray<MaterialPagedTextureBinding>(
            MaterialPagedTextureBindingCapacity(material->textures.Size()));
        bool recorded = pipeline && drawMaterial && textureBindings && pagedBindings;
        uint32 textureCount = 0;
        for (usize index = 0; recorded && index < material->textures.Size(); ++index) {
            // 페이지로 나뉜 텍스처의 slot은 아래 AppendMaterialPagedTextureBindings가
            // 묶는다(48.10절 4).
            if (material->textures[index].IsNull()) {
                continue;
            }

            auto texture = ImportMaterialTexture(device, handles, graph, importedTextures,
                                                 *material, index, material->textures[index]);
            recorded = texture.IsOk();
            if (!recorded) {
                break;
            }

            accesses.Texture(texture.Value(), graphics::ResourceAccess::SrvGraphics);
            for (uint32 stage = 0; stage < MaterialStageCount; ++stage) {
                const uint32 bindSlot = shaders.textureSlots[index * MaterialStageCount + stage];
                if (bindSlot != NoMaterialBindingSlot) {
                    textureBindings.Value()[textureCount++] =
                        MaterialTextureBinding{MaterialStages[stage], bindSlot, texture.Value()};
                }
            }
        }

        // SVT는 프레임 0이다(48.10절 4).
        uint32 pagedTextureCount = 0;
        recorded =
            recorded && AppendMaterialPagedTextureBindings(
                            graph, accesses, graphics::ResourceAccess::SrvGraphics, *material,
                            shaders, 0, textureBindings.Value().Data(), textureCount,
                            pagedBindings.Value().Data(), pagedTextureCount, nullptr)
                            .IsOk();
        if (!recorded) {
            if (!material->recordFailureReported) {
                Log::Error(
                    LogRenderer,
                    "Render material {Index}:{Generation} light function atlas draw could "
                    "not be recorded (pipeline: {Reason}); its slot is drawn as no light function",
                    id.slot.index, id.slot.generation, cache.LastFailure().View());
                material->recordFailureReported = true;
            }

            GraphPassAccesses unit(graph);
            target.load = GraphLoadAction::Clear;
            target.clear = LightFunctionAtlasUnitClear;
            unit.ColorTarget(target);
            if (auto added =
                    graph.AddPass(LightFunctionAtlasPassName, GraphPassKind::Raster,
                                  GraphPassFlags::None, unit, [](GraphPassContext&) noexcept {});
                !added) {
                return Result<void>::Failure(added.Error());
            }

            continue;
        }

        // 머티리얼 noise 시스템 텍스처(Renderer 21.13절)도 이 pass가 읽는다고 선언한다.
        if (!sceneParameters->systemTextures.perlinNoiseGradient.texture.IsNull()) {
            accesses
                .Texture(sceneParameters->systemTextures.perlinNoiseGradient.texture,
                         graphics::ResourceAccess::SrvGraphics)
                .Texture(sceneParameters->systemTextures.perlinNoise3D.texture,
                         graphics::ResourceAccess::SrvGraphics);
        }

        MaterialDraw& bound = *drawMaterial.Value();
        bound.slotMap = shaders.slotMap;
        bound.resourceMap = shaders.resourceMap.Get();
        bound.textureSamplerSlots = shaders.textureSamplerSlots.View();
        bound.constants = material->constants;
        for (uint32 stage = 0; stage < MaterialStageCount; ++stage) {
            bound.constantSlots[stage] = shaders.constantSlots[stage];
            bound.sharedWrapSlots[stage] = shaders.sharedWrapSlots[stage];
            bound.sharedClampSlots[stage] = shaders.sharedClampSlots[stage];
        }

        bound.textures = textureBindings.Value().Data();
        bound.textureCount = textureCount;
        bound.pagedTextures = pagedBindings.Value().Data();
        bound.pagedTextureCount = pagedTextureCount;
        // slot 밖 texel은 읽지 않으므로 남은 slice는 그대로 둔다(DontCare).
        target.load = GraphLoadAction::DontCare;
        accesses.ColorTarget(target);
        LightFunctionAtlasRecord record{pipeline.Value(),
                                        drawMaterial.Value(),
                                        bindings,
                                        sceneParameters,
                                        graphics::Viewport{0.0f, 0.0f, side, side, 0.0f, 1.0f},
                                        graphics::ScissorRect{0, 0,
                                                              LightFunctionAtlasSlotResolution,
                                                              LightFunctionAtlasSlotResolution},
                                        failures.Value()};
        if (auto added = graph.AddPass(LightFunctionAtlasPassName, GraphPassKind::Raster,
                                       GraphPassFlags::None, accesses,
                                       [record](GraphPassContext& pass) noexcept {
                                           ExecuteLightFunctionAtlasPass(pass, record);
                                       });
            !added) {
            return Result<void>::Failure(added.Error());
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::render

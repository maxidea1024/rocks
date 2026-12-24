#include <Renderer/RendererGpu.h>

#include <Core/Diagnostics/Log.h>
#include <Graphics/Device.h>
#include <Platform/Atomics.h>
#include <RenderBase/ShaderSet.h>
#include <RenderBase/SharedConstantBindings.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/RenderView.h>
#include <Renderer/Renderer.h>
#include <Renderer/RendererLog.h>
#include <RendererShaders/RendererShaderParameters.h>
#include <RendererShaders/RendererShaderParameters.shaderparams.h>
#include <RendererShaders/RendererShaderTypes.h>
#include <Shared/DecalDefinitions.h>

#include "RendererMaterialDraw.h"

// deferred decal pass다(Docs/Design/Renderer 30.5절 RS7d2 — UE PostProcessDeferredDecals.cpp
// AddDeferredDecalPass). 정렬 목록을 대상 모드 구간마다 graph pass 하나로 그리고, 그리기마다 decal
// 파이프라인·Decal 상수(PerDraw)·머티리얼 묶기를 둔다.
namespace rocks::render {

// base pass 수신 flag(HLSL Shared/DecalDefinitions.h)와 같은 값이다.
static_assert(MeshDrawFlagReceivesDecals == MESH_DRAW_FLAG_RECEIVES_DECALS);
static_assert(MeshDrawFlagCastContactShadow == MESH_DRAW_FLAG_CAST_CONTACT_SHADOW);
static_assert(MeshDrawFlagSelfShadowOnly == MESH_DRAW_FLAG_SELF_SHADOW_ONLY);

namespace {

TraceScopeName DecalPassName("Renderer.Decals");
// unit cube 정점 수(UE GCubeIndices 36 — 비색인 그리기)다.
constexpr uint32 DecalCubeVertices = 36;

// 그리기 하나다(그래프 arena).
struct DecalDraw {
    graphics::PipelineHandle pipeline;
    const MaterialDraw* material = nullptr;
    const ShaderBindingMap* constantMap = nullptr;
    DecalConstants constants;
};

struct DecalPassRecord {
    Span<const DecalDraw> draws;
    SharedConstantBindings bindings;
    const MeshPassParameters* parameters = nullptr;
    graphics::Viewport viewport;
    graphics::ScissorRect scissor;
    uint32* failures = nullptr;
};

void ExecuteDecalPass(GraphPassContext& pass, const DecalPassRecord& record) noexcept {
    graphics::CommandContext& commands = pass.Commands();
    commands.SetViewport(record.viewport);
    commands.SetScissor(record.scissor);
    // 수신 스텐실 bit만 그린다(UE DDS_*_StencilEqual0 — 기준·읽기 mask 수신 bit, 30.5절).
    commands.SetStencilReference(RendererStencilReceiveDecal);
    for (const DecalDraw& draw : record.draws) {
        commands.SetPipeline(draw.pipeline);
        const MaterialDraw& material = *draw.material;
        bool bound = record.bindings.Apply(commands, material.slotMap) &&
                     pass.SetParameters(*material.resourceMap, record.parameters) &&
                     BindMaterial(pass, material);
        const Span<const uint8> bytes(reinterpret_cast<const uint8*>(&draw.constants),
                                      sizeof(draw.constants));
        for (const ShaderConstantPlacement& placement : draw.constantMap->Placements()) {
            bound =
                bound &&
                commands.SetConstantData(ShaderStageOfBit(placement.stage), placement.slot, bytes)
                    .IsOk();
        }

        if (!bound) {
            // 틀린 값을 조용히 쓰지 않는다(그래프마다 Error 한 번).
            if (platform::AtomicFetchAdd(record.failures, 1u) == 0) {
                Log::Error(LogRenderer, "Renderer decal pass could not bind its constants or "
                                        "resources; the decal is skipped");
            }

            continue;
        }

        commands.Draw(DecalCubeVertices);
    }
}

// decal 깊이·스텐실 상태다(PDD ComputeDecalDepthState·GetDecalDepthState — 깊이 쓰기 없음, 밖이면
// NearOrEqual(reversed-Z GreaterEqual), 스텐실 Equal·Keep).
graphics::DepthStencilState DecalDepthState(bool depthTest, bool stencilTest) noexcept {
    graphics::DepthStencilState state;
    state.depthTest = depthTest;
    state.depthWrite = false;
    state.depthCompare = graphics::CompareFunction::GreaterEqual;
    state.stencilTest = stencilTest;
    state.stencilReadMask = static_cast<uint8>(RendererStencilReceiveDecal);
    state.stencilWriteMask = 0;
    graphics::StencilFace face;
    face.compare = graphics::CompareFunction::Equal;
    state.front = face;
    state.back = face;
    return state;
}

// decal 원점을 상위·하위로 나눈 Decal 상수다(UE DecalPositionHigh·MakeToRelativeWorldMatrix).
DecalConstants MakeDecalConstants(const ViewDecal& decal, const RenderView& view) noexcept {
    DecalConstants constants;
    constants.decalToClip = ToShaderMatrix(decal.transforms.decalToClip);
    constants.svPositionToDecal = ToShaderMatrix(decal.transforms.svPositionToDecal);
    const Mat4d& translated = decal.transforms.decalToTranslatedWorld;
    const Vec3d origin = translated.GetTranslation() + view.cameraLocation;
    shader::ShaderFloat3 high;
    shader::ShaderFloat3 low;
    SplitDoubleFloat(origin, high, low);
    Mat4d relative = translated;
    relative.m[12] = origin.x - static_cast<double>(high.x);
    relative.m[13] = origin.y - static_cast<double>(high.y);
    relative.m[14] = origin.z - static_cast<double>(high.z);
    constants.decalToRelative = ToShaderMatrix(relative);
    constants.decalPositionHigh = {high.x, high.y, high.z, 0.0f};
    constants.decalInvScale = {static_cast<float>(decal.transforms.invScale.x),
                               static_cast<float>(decal.transforms.invScale.y),
                               static_cast<float>(decal.transforms.invScale.z), 0.0f};
    constants.decalOrientation = {static_cast<float>(decal.transforms.orientation.x),
                                  static_cast<float>(decal.transforms.orientation.y),
                                  static_cast<float>(decal.transforms.orientation.z), 0.0f};
    constants.decalParams = {decal.fadeAlpha, decal.lifetimeAlpha, 0.0f, 0.0f};
    constants.decalColor = {decal.color.x, decal.color.y, decal.color.z, decal.color.w};
    return constants;
}

} // namespace

uint32 RendererGpu::DecalPassIndex(DecalRenderStage stage) noexcept {
    switch (stage) {
    case DecalRenderStage::BeforeLighting:
        return 0;
    case DecalRenderStage::BeforeBasePass:
        return 1;
    case DecalRenderStage::Emissive:
        return 2;
    case DecalRenderStage::AmbientOcclusion:
        return 3;
    case DecalRenderStage::None:
        break;
    }

    return DecalPassCount;
}

void RendererGpu::ReportDecalSkips(RenderSceneId scene, const RenderDecalTable& table,
                                   Span<const DecalSkip> skipped,
                                   Span<const ViewDecal> drawn) noexcept {
    // 이 view에서 그려진 decal과 장면 표에서 사라진 decal의 항목만 지운다(다른 view·화면 밖이라
    // 목록에 없는 decal은 그대로 — 같은 원인을 다시 알리지 않는다).
    usize kept = 0;
    for (usize index = 0; index < decalSkipReports_.Size(); ++index) {
        const DecalSkipReport report = decalSkipReports_[index];
        // 이 장면의 살아 있는 decal 항목만 그려진 목록과 맞춘다(항목은 원인이 있는 decal만이라
        // 적다).
        const bool ownScene = report.scene == scene;
        bool keep = !ownScene || table.Find(report.id) != nullptr;
        for (usize at = 0; keep && ownScene && at < drawn.Size(); ++at) {
            keep = !(drawn[at].id == report.id);
        }

        if (keep) {
            decalSkipReports_[kept++] = report;
        }
    }

    // 줄이기만 하므로 실패하지 않는다.
    (void)decalSkipReports_.TryResize(kept);
    for (const DecalSkip& skip : skipped) {
        DecalSkipReport* found = nullptr;
        for (DecalSkipReport& report : decalSkipReports_) {
            found = report.scene == scene && report.id == skip.id ? &report : found;
        }

        if (found != nullptr && found->reason == skip.reason) {
            continue;
        }

        if (found != nullptr) {
            found->reason = skip.reason;
        } else if (!decalSkipReports_.TryPushBack(DecalSkipReport{scene, skip.id, skip.reason}) &&
                   !decalSkipReportsFullReported_) {
            Log::Error(LogRenderer, "Renderer decal skip reasons could not be recorded (out of "
                                    "memory); the same decal reasons may be logged again");
            decalSkipReportsFullReported_ = true;
        }

        if (skip.reason == DecalSkipReason::MaterialPending) {
            continue;
        }

        const bool contract = skip.reason == DecalSkipReason::MissingMaterial ||
                              skip.reason == DecalSkipReason::NotDecalMaterial;
        if (contract) {
            Log::Error(LogRenderer, "Render decal {Index}:{Generation} is not drawn: {Reason}",
                       skip.id.slot.index, skip.id.slot.generation,
                       DecalSkipReasonName(skip.reason));
        } else {
            Log::Warning(LogRenderer, "Render decal {Index}:{Generation} is not drawn: {Reason}",
                         skip.id.slot.index, skip.id.slot.generation,
                         DecalSkipReasonName(skip.reason));
        }
    }
}

RendererGpu::MaterialPassShaders& RendererGpu::DecalShadersOf(MaterialGpu& entry,
                                                              uint32 index) noexcept {
    switch (index) {
    case 1:
        return entry.decalDBuffer;
    case 2:
        return entry.decalEmissive;
    case 3:
        return entry.decalAmbientOcclusion;
    default:
        return entry.decalGBuffer;
    }
}

const char* RendererGpu::PrepareDecalPasses(const RenderMaterial& material, uint32 textureCount,
                                            uint32 renderPaths, MaterialGpu& entry) noexcept {
    auto vertex = shaders_->FindEntry(DeferredDecalVertexType.hash, shader::NoVertexInputType);
    if (!vertex) {
        return "the engine shader set has no DeferredDecalVertex (recook the engine shaders)";
    }

    const struct {
        DecalRenderStage stage;
        const shader::ShaderTypeName* type;
        uint32 path;
        bool needed;
    } passes[] = {
        {DecalRenderStage::BeforeLighting, &DeferredDecalPixelType,
         shader::ShaderRenderPathDeferred, DeferredDecalPassNeeded(material.traits)},
        {DecalRenderStage::BeforeBasePass, &DBufferDecalPixelType, shader::DBufferShaderRenderPaths,
         DBufferDecalPassNeeded(material.traits)},
        {DecalRenderStage::Emissive, &DeferredDecalEmissivePixelType,
         shader::DBufferShaderRenderPaths, DecalEmissivePassNeeded(material.traits)},
        {DecalRenderStage::AmbientOcclusion, &DeferredDecalAmbientOcclusionPixelType,
         shader::DeferredShaderRenderPaths, DecalAmbientOcclusionPassNeeded(material.traits)},
    };
    for (const auto& pass : passes) {
        if (!pass.needed || (renderPaths & pass.path) == 0) {
            continue;
        }

        auto pixel = project_->FindMaterialEntry(material.bundleId, pass.type->hash,
                                                 shader::NoVertexInputType);
        if (!pixel) {
            return "decal shaders are missing from the project shader set";
        }

        const uint32 index = DecalPassIndex(pass.stage);
        MaterialPassShaders& shaders = DecalShadersOf(entry, index);
        if (!OpenMaterialPass(*shaders_, vertex.Value(), *project_, pixel.Value(), textureCount,
                              shaders)) {
            return "decal binding maps could not be built";
        }

        const shader::ShaderBindingLayout* stages[] = {shaders_->BindingLayout(vertex.Value()),
                                                       project_->BindingLayout(pixel.Value())};
        const char* reason = nullptr;
        auto map = ShaderBindingMap::Build(shader::ShaderParameterLayoutOf<DecalConstants>(),
                                           stages, &reason);
        if (!map) {
            Log::Error(LogRenderer, "Renderer decal constant map failed: {Reason}",
                       reason != nullptr ? reason : "no reason");
            return "the decal constant map could not be built";
        }

        entry.decalConstants[index] = map.Value();
        entry.hasDecal[index] = true;
    }

    return nullptr;
}

Result<void> RendererGpu::AddDecalStage(graphics::Device& device, RenderHandleTable& handles,
                                        RenderGraph& graph, PipelineCache& cache,
                                        Array<ImportedTexture>& importedTextures,
                                        const DecalStageInputs& inputs) noexcept {
    if (inputs.view == nullptr || inputs.bindings == nullptr || inputs.sceneParameters == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const uint32 passIndex = DecalPassIndex(inputs.stage);
    if (passIndex == DecalPassCount) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    Array<uint32> order(*allocator_);
    if (auto sorted = SortStageDecals(inputs.decals, inputs.stage, order); !sorted) {
        return sorted;
    }

    if (order.IsEmpty()) {
        return Result<void>::Success();
    }

    const bool independentBlend = device.Caps().features.independentBlend;
    const RenderView& view = *inputs.view;
    const graphics::Viewport viewport{static_cast<float>(view.viewRectMin.x),
                                      static_cast<float>(view.viewRectMin.y),
                                      static_cast<float>(view.renderSize.x),
                                      static_cast<float>(view.renderSize.y),
                                      0.0f,
                                      1.0f};
    const graphics::ScissorRect scissor{
        static_cast<uint32>(view.viewRectMin.x), static_cast<uint32>(view.viewRectMin.y),
        static_cast<uint32>(view.renderSize.x), static_cast<uint32>(view.renderSize.y)};
    for (uint32 begin = 0; begin < order.Size();) {
        const uint32 end = DecalBatchEnd(inputs.decals, order.View(), inputs.stage, begin);
        const DecalRenderTargetMode mode =
            DecalRenderTargetModeOf(inputs.decals[order[begin]].desc, inputs.stage);
        // 대상 묶음(UE GetDeferredDecalPassParameters — GBuffer: SceneColor·A·B·C, NoNormal:
        // SceneColor·B·C, DBuffer: A·B·C, SceneColor: SceneColor, AO: 화면 AO)이다. DBuffer 첫
        // 구간은 clear 값으로 연다(30.5절 RS7d3 — 그릴 decal이 없어도 pass를 넣어 base pass가 읽을
        // 값을 만든다).
        GraphTexture colors[DecalMaxRenderTargets];
        graphics::PixelFormat formats[DecalMaxRenderTargets] = {};
        graphics::ClearColor clears[DecalMaxRenderTargets] = {};
        uint32 colorCount = 0;
        const auto addColor = [&](GraphTexture texture, graphics::PixelFormat format,
                                  graphics::ClearColor clear) noexcept {
            colors[colorCount] = texture;
            formats[colorCount] = format;
            clears[colorCount] = clear;
            ++colorCount;
        };
        if (mode == DecalRenderTargetMode::SceneColorAndGBuffer) {
            addColor(inputs.sceneColor, RendererSceneColorFormat, {});
            addColor(inputs.gbufferA, RendererGBufferAFormat, {});
            addColor(inputs.gbufferB, RendererGBufferBFormat, {});
            addColor(inputs.gbufferC, RendererGBufferCFormat, {});
        } else if (mode == DecalRenderTargetMode::SceneColorAndGBufferNoNormal) {
            addColor(inputs.sceneColor, RendererSceneColorFormat, {});
            addColor(inputs.gbufferB, RendererGBufferBFormat, {});
            addColor(inputs.gbufferC, RendererGBufferCFormat, {});
        } else if (mode == DecalRenderTargetMode::DBuffer) {
            addColor(inputs.dbufferA, RendererDBufferAFormat, RendererDBufferAClear);
            addColor(inputs.dbufferB, RendererDBufferBFormat, RendererDBufferBClear);
            addColor(inputs.dbufferC, RendererDBufferCFormat, RendererDBufferCClear);
        } else if (mode == DecalRenderTargetMode::SceneColor) {
            addColor(inputs.sceneColor, RendererSceneColorFormat, {});
        } else if (mode == DecalRenderTargetMode::AmbientOcclusion) {
            addColor(inputs.screenAmbientOcclusion, RendererScreenAmbientOcclusionFormat, {});
        } else {
            return Result<void>::Failure(ErrorCode::Unsupported);
        }

        for (uint32 index = 0; index < colorCount; ++index) {
            if (colors[index].IsNull()) {
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }
        }

        const bool clearing = mode == DecalRenderTargetMode::DBuffer && begin == 0;
        GraphPassAccesses accesses(graph);
        for (uint32 index = 0; index < colorCount; ++index) {
            GraphColorTarget color;
            color.texture = colors[index];
            color.load = clearing ? GraphLoadAction::Clear : GraphLoadAction::Load;
            color.clear = clears[index];
            accesses.ColorTarget(color);
        }

        // 깊이는 읽기 전용 attachment(스텐실·깊이 검사)이자 PS의 sceneDepth SRV다(1표본 view는
        // 같은 텍스처 — 그래프가 DepthRead|Srv로 합친다, 30.5절 RS7d2. MSAA view의 Emissive
        // stage는 MSAA attachment와 resolve된 SRV다 — 31.9절 RS8b2).
        GraphDepthTarget depthTarget;
        depthTarget.texture = inputs.depthTarget;
        depthTarget.depthLoad = GraphLoadAction::Load;
        depthTarget.stencilLoad = GraphLoadAction::Load;
        depthTarget.readOnly = true;
        accesses.DepthTarget(depthTarget)
            .Texture(inputs.depthRead, graphics::ResourceAccess::SrvGraphics);

        MeshPassParameters* parameters = graph.AllocateParameters<MeshPassParameters>();
        auto draws = graph.Arena().TryNewArray<DecalDraw>(end - begin);
        auto failures = graph.Arena().TryNew<uint32>(0u);
        if (parameters == nullptr || !draws || !failures) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        *parameters = *inputs.sceneParameters;
        parameters->sceneDepth.texture = inputs.depthRead;
        if (inputs.readsScene) {
            // GBuffer A를 attachment로 묶은 구간은 그 법선을 읽지 못한다. 셰이더가 검정을 보고
            // 깊이로 면 법선을 되살린다(53.7절 FU7). DBuffer decal은 GBuffer 앞이다.
            if (inputs.readsWorldNormal && !inputs.gbufferA.IsNull() &&
                inputs.stage != DecalRenderStage::BeforeBasePass &&
                mode != DecalRenderTargetMode::SceneColorAndGBuffer) {
                parameters->sceneGBufferA.texture = inputs.gbufferA;
            }

            accesses
                .Texture(parameters->sceneGBufferA.texture, graphics::ResourceAccess::SrvGraphics)
                .Texture(parameters->sceneCustomDepth.texture,
                         graphics::ResourceAccess::SrvGraphics)
                .TextureView(parameters->sceneCustomStencil.view,
                             graphics::ResourceAccess::SrvGraphics);
        }

        // 머티리얼 noise 시스템 텍스처(Renderer 21.13절)도 이 pass가 읽는다고 선언한다.
        if (!parameters->systemTextures.perlinNoiseGradient.texture.IsNull()) {
            accesses
                .Texture(parameters->systemTextures.perlinNoiseGradient.texture,
                         graphics::ResourceAccess::SrvGraphics)
                .Texture(parameters->systemTextures.perlinNoise3D.texture,
                         graphics::ResourceAccess::SrvGraphics);
        }

        Array<GraphTexture> declared(*allocator_);
        uint32 drawCount = 0;
        for (uint32 at = begin; at < end; ++at) {
            const ViewDecal& decal = inputs.decals[order[at]];
            MaterialGpu* material = PrepareMaterial(device, decal.material);
            if (material == nullptr) {
                // 준비 실패는 PrepareMaterial이 revision마다 한 번 알린다.
                continue;
            }

            const auto skipMaterial = [&](uint8 failure, const char* reason) noexcept {
                if ((material->decalFailuresReported & failure) == 0) {
                    Log::Warning(
                        LogRenderer,
                        "Render material {Index}:{Generation} decals are not drawn: {Reason}",
                        decal.material.slot.index, decal.material.slot.generation, reason);
                    material->decalFailuresReported |= failure;
                }
            };
            if (!material->hasDecal[passIndex]) {
                // 쿠킹 렌더 경로에 이 view 경로가 없다(Project 라이브러리 renderPaths).
                skipMaterial(DecalDrawFailureNoShader,
                             "the project shader set has no decal shader for this view path");
                continue;
            }

            const MaterialPassShaders& shaders = DecalShadersOf(*material, passIndex);
            GraphicsPipelineRequest request;
            request.set = shaders.vertexSet;
            request.vertexEntry = shaders.vertexEntry;
            request.pixelSet = shaders.pixelSet;
            request.pixelEntry = shaders.pixelEntry;
            request.state.colorTargetCount = colorCount;
            for (uint32 index = 0; index < colorCount; ++index) {
                request.state.colorFormats[index] = formats[index];
            }

            if (DecalBlendStates(decal.desc, inputs.stage, mode,
                                 Span<graphics::ColorTargetBlend>(request.state.blend,
                                                                  colorCount)) != colorCount) {
                skipMaterial(DecalDrawFailureNoBlendState,
                             "the decal blend combination has no blend state");
                continue;
            }

            if (!independentBlend &&
                !DecalBlendStatesUniform(
                    Span<const graphics::ColorTargetBlend>(request.state.blend, colorCount))) {
                skipMaterial(DecalDrawFailureNoIndependentBlend,
                             "the device has no independent blend for this decal's render "
                             "targets");
                continue;
            }

            // DBuffer는 base pass 앞이라 수신 스텐실이 아직 없다(base pass가 인스턴스 표지로
            // 거른다 — 30.5절 RS7d3).
            request.state.depthStencil = DecalDepthState(
                decal.raster.depthTest, inputs.stage != DecalRenderStage::BeforeBasePass);
            request.state.depthFormat = sceneDepthFormat_;
            request.state.sampleCount = inputs.sampleCount;
            request.state.raster.cullMode = decal.raster.cull;
            // decal 셰이더는 그리기별 루트 상수를 쓰지 않는다(Decal 상수는 PerDraw 상수 버퍼).
            request.state.drawConstantBytes = 0;
            request.state.bindings = MeshPassBindingNames();
            auto pipeline = cache.FindOrCreate(request);
            auto drawMaterial = graph.Arena().TryNew<MaterialDraw>();
            auto bindings = graph.Arena().TryNewArray<MaterialTextureBinding>(
                material->textures.Size() * MaterialStageCount * MaterialTextureBindingsPerSlot +
                1);
            auto sparseBindings = graph.Arena().TryNewArray<MaterialSparseVolumeBinding>(
                material->sparseVolumeSlots.Size() * MaterialStageCount + 1);
            bool recorded = pipeline && drawMaterial && bindings && sparseBindings;
            uint32 textureBindings = 0;
            for (usize slot = 0; recorded && slot < material->textures.Size(); ++slot) {
                // SVT slot은 아래 AppendMaterialSparseVolumeBindings가 묶는다(48.10절 4).
                if (material->textures[slot].IsNull()) {
                    continue;
                }

                auto texture = ImportTextureOnce(device, handles, graph, importedTextures,
                                                 material->textures[slot]);
                recorded = texture.IsOk();
                if (!recorded) {
                    break;
                }

                bool seen = false;
                for (const GraphTexture& entry : declared) {
                    seen = seen || entry == texture.Value();
                }

                if (!seen) {
                    accesses.Texture(texture.Value(), graphics::ResourceAccess::SrvGraphics);
                    recorded = declared.TryPushBack(texture.Value()).IsOk();
                }

                for (uint32 stage = 0; recorded && stage < MaterialStageCount; ++stage) {
                    const uint32 bindSlot = shaders.textureSlots[slot * MaterialStageCount + stage];
                    if (bindSlot != NoMaterialBindingSlot) {
                        bindings.Value()[textureBindings++] = MaterialTextureBinding{
                            MaterialStages[stage], bindSlot, texture.Value()};
                    }
                }
            }

            // decal은 SVT 프레임 0이다(48.10절 4).
            uint32 sparseVolumeBindings = 0;
            recorded =
                recorded && AppendMaterialSparseVolumeBindings(
                                graph, accesses, graphics::ResourceAccess::SrvGraphics, *material,
                                shaders, 0, bindings.Value().Data(), textureBindings,
                                sparseBindings.Value().Data(), sparseVolumeBindings, &declared)
                                .IsOk();
            if (!recorded) {
                if (!material->recordFailureReported) {
                    Log::Error(LogRenderer,
                               "Render material {Index}:{Generation} decal draw could not be "
                               "recorded{Link}; the decal is skipped",
                               decal.material.slot.index, decal.material.slot.generation,
                               cache.LastLinkFailure());
                    material->recordFailureReported = true;
                }

                continue;
            }

            MaterialDraw& bound = *drawMaterial.Value();
            bound.slotMap = shaders.slotMap;
            bound.resourceMap = shaders.resourceMap.Get();
            bound.constants = material->constants;
            for (uint32 stage = 0; stage < MaterialStageCount; ++stage) {
                bound.constantSlots[stage] = shaders.constantSlots[stage];
                bound.sharedWrapSlots[stage] = shaders.sharedWrapSlots[stage];
                bound.sharedClampSlots[stage] = shaders.sharedClampSlots[stage];
            }

            bound.textures = bindings.Value().Data();
            bound.textureCount = textureBindings;
            bound.sparseVolumes = sparseBindings.Value().Data();
            bound.sparseVolumeCount = sparseVolumeBindings;
            DecalDraw& draw = draws.Value()[drawCount++];
            draw.pipeline = pipeline.Value();
            draw.material = drawMaterial.Value();
            draw.constantMap = &material->decalConstants[passIndex];
            draw.constants = MakeDecalConstants(decal, view);
        }

        if (drawCount != 0 || clearing) {
            DecalPassRecord record{Span<const DecalDraw>(draws.Value().Data(), drawCount),
                                   *inputs.bindings,
                                   parameters,
                                   viewport,
                                   scissor,
                                   failures.Value()};
            if (auto added = graph.AddPass(
                    DecalPassName, GraphPassKind::Raster, GraphPassFlags::None, accesses,
                    [record](GraphPassContext& pass) noexcept { ExecuteDecalPass(pass, record); });
                !added) {
                return Result<void>::Failure(added.Error());
            }
        }

        begin = end;
    }

    return Result<void>::Success();
}

} // namespace rocks::render

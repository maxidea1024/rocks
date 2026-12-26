#include "RendererPostMaterials.h"

#include <Core/Diagnostics/Log.h>
#include <Graphics/Device.h>
#include <Graphics/ShaderBindings.h>
#include <MaterialSchema/MaterialArtifact.h>
#include <MaterialSchema/Nodes/Texture/TextureNodeEnums.h>
#include <Platform/Atomics.h>
#include <RenderBase/EngineShaderTypes.h>
#include <RenderBase/FullscreenPass.h>
#include <RenderBase/PipelineStatePresets.h>
#include <RenderBase/ShaderSet.h>
#include <RenderBase/SharedConstantBindings.h>
#include <Renderer/CustomDepth.h>
#include <Renderer/Renderer.h>
#include <Renderer/RendererLog.h>
#include <Renderer/SceneColorCopyGpu.h>
#include <Renderer/SceneSupply.h>
#include <RendererShaders/RendererShaderParameters.h>
#include <RendererShaders/RendererShaderParameters.shaderparams.h>
#include <RendererShaders/RendererShaderTypes.h>
#include <Shared/ShadingModelDefinitions.h>
// SceneSupplyLayout.h는 shading model 정의를 먼저 읽어야 한다.
#include <Shared/SceneSupplyLayout.h>

#include "RendererMaterialDraw.h"

// 후처리 머티리얼 pass다(Docs/Design/Renderer 51.9.6절 PP6c — UE PostProcessMaterial.cpp
// AddPostProcessMaterialPass·AddPostProcessMaterialChain). 머티리얼 하나가 전체 화면 pass 하나이고,
// 섞거나 스텐실로 버리는 머티리얼은 그 앞에 입력을 출력에 옮기는 pass가 하나 더 있다.
namespace rocks::render {

namespace {

TraceScopeName PostMaterialPassName("Renderer.PostMaterial");
TraceScopeName PostMaterialCopyPassName("Renderer.PostMaterialCopy");

constexpr StringView PostMaterialCopySourceName("PostMaterialCopySource");
constexpr StringView PostMaterialSlotName("PostMaterial");

struct PostMaterialRecord {
    graphics::PipelineHandle pipeline;
    const MaterialDraw* material = nullptr;
    SharedConstantBindings bindings;
    const MeshPassParameters* parameters = nullptr;
    graphics::Viewport viewport;
    graphics::ScissorRect scissor;
    uint32* failures = nullptr;
};

void ExecutePostMaterialPass(GraphPassContext& pass, const PostMaterialRecord& record) noexcept {
    graphics::CommandContext& commands = pass.Commands();
    commands.SetViewport(record.viewport);
    commands.SetScissor(record.scissor);
    commands.SetPipeline(record.pipeline);
    const MaterialDraw& material = *record.material;
    const bool bound = record.bindings.Apply(commands, material.slotMap) &&
                       pass.SetParameters(*material.resourceMap, record.parameters) &&
                       BindMaterial(pass, material);
    if (!bound) {
        if (platform::AtomicFetchAdd(record.failures, 1u) == 0) {
            Log::Error(LogRenderer, "Renderer post process material pass could not bind its "
                                    "constants or resources; its output is undefined");
        }

        return;
    }

    DrawFullscreenTriangle(commands);
}

graphics::Viewport PostMaterialViewport(const PostMaterialRect& rect) noexcept {
    return graphics::Viewport{static_cast<float>(rect.min.x),
                              static_cast<float>(rect.min.y),
                              static_cast<float>(rect.size.x),
                              static_cast<float>(rect.size.y),
                              0.0f,
                              1.0f};
}

graphics::ScissorRect PostMaterialScissor(const PostMaterialRect& rect) noexcept {
    return graphics::ScissorRect{static_cast<uint32>(rect.min.x), static_cast<uint32>(rect.min.y),
                                 static_cast<uint32>(rect.size.x),
                                 static_cast<uint32>(rect.size.y)};
}

// 시간 업스케일 뒤에 그리는 자리다.
bool DrawnAfterUpscale(material::BlendableLocation location) noexcept {
    return location == material::BlendableLocation::ScreenSpaceReflectionInput ||
           location == material::BlendableLocation::SceneColorBeforeBloom ||
           location == material::BlendableLocation::ReplacingTonemapper ||
           location == material::BlendableLocation::SceneColorAfterTonemapping;
}

// 업스케일 뒤 사슬이 만든 입력(장면 색, bloom, 톤 매핑 앞 장면 색)이다. 나머지 id는 render 크기
// 장면에서 온다.
constexpr uint32 ChainSceneTextures =
    (1u << static_cast<uint32>(material::SceneTextureId::PostProcessInput0)) |
    (1u << static_cast<uint32>(material::SceneTextureId::PostProcessInput2)) |
    (1u << static_cast<uint32>(material::SceneTextureId::PostProcessInput3));

} // namespace

// 머티리얼 하나가 쓰는 곳이다.
struct RendererGpu::PostMaterialPasses::Target {
    PostMaterialImage image;
    graphics::PixelFormat format = graphics::PixelFormat::RGBA16Float;
    // 사용자 장면 텍스처면 그 이름과 나눗수다(아니면 None).
    Name userTexture;
    IntVec2 divisor{1, 1};
    // 그리지 않은 픽셀이 앞 값을 지켜야 하고 아직 값이 없는가다(입력을 먼저 옮긴다).
    bool primes = false;
    // 이미 있는 값 위에 그리는가다.
    bool loads = false;
};

const char* RendererGpu::PreparePostMaterialPass(const RenderMaterial& material,
                                                 uint32 textureCount, MaterialGpu& entry) noexcept {
    auto vertex = shaders_->FindEntry(FullscreenTriangleVertexType.hash, shader::NoVertexInputType);
    if (!vertex) {
        return "the engine shader set has no FullscreenTriangleVertex";
    }

    auto pixel = project_->FindMaterialEntry(material.bundleId, PostMaterialPixelType.hash,
                                             shader::NoVertexInputType);
    if (!pixel) {
        return "the post process material shader is missing from the project shader set";
    }

    if (!OpenMaterialPass(*shaders_, vertex.Value(), *project_, pixel.Value(), textureCount,
                          entry.postMaterial)) {
        return "post process material binding maps could not be built";
    }

    entry.hasPostMaterial = true;
    return nullptr;
}

Result<ConstantBlock*> RendererGpu::PostMaterialConstantBlock(SceneBuffers& scene,
                                                              usize index) noexcept {
    while (scene.postMaterialConstants.Size() <= index) {
        auto block = UniquePtr<ConstantBlock>::TryMake(
            *allocator_, *allocator_, shader::ShaderParameterLayoutOf<PostMaterialConstants>(),
            ConstantBlockLifetime::PerFrame);
        if (!block || !block.Value()->Initialize() ||
            !scene.postMaterialConstants.TryPushBack(Move(block.Value()))) {
            return Result<ConstantBlock*>::Failure(ErrorCode::OutOfMemory);
        }
    }

    return Result<ConstantBlock*>::Success(scene.postMaterialConstants[index].Get());
}

RendererGpu::PostMaterialPasses::PostMaterialPasses(Allocator& allocator,
                                                    const PostMaterialContext& context) noexcept
    : context_(context), items_(allocator), userTextures_(allocator) {
}

Result<void> RendererGpu::PostMaterialPasses::Prepare() noexcept {
    RendererGpu& gpu = *context_.renderer;
    const RenderView& view = context_.view->view;
    if (auto reserved = items_.TryReserve(context_.view->postMaterials.Size()); !reserved) {
        return reserved;
    }

    bool sceneWritesUserTexture = false;
    bool chainReadsUserTexture = false;
    for (const PostMaterialItem& item : context_.view->postMaterials) {
        const RenderMaterial* table = gpu.renderer_->Materials().Find(item.material);
        const MaterialGpu* material = gpu.PrepareMaterial(*context_.device, item.material);
        // 준비하지 못한 이유는 PrepareMaterial이 알린다.
        if (table == nullptr || material == nullptr || !material->hasPostMaterial) {
            continue;
        }

        if (auto pushed = items_.TryPushBack(item); !pushed) {
            return pushed;
        }

        usedSceneTextures_ |= table->traits.usedSceneTextures;
        const bool stencilTested =
            table->postProcess.stencilTest && view.postMaterialSettings.stencilTest;
        if (DrawnAfterUpscale(item.location)) {
            readsSceneAfterUpscale_ = readsSceneAfterUpscale_ || stencilTested ||
                                      (table->traits.usedSceneTextures & ~ChainSceneTextures) != 0;
            chainReadsUserTexture =
                chainReadsUserTexture ||
                (table->artifact != nullptr && !table->artifact->userSceneTextures.IsEmpty());
        } else {
            sceneWritesUserTexture =
                sceneWritesUserTexture || !table->postProcess.userSceneTexture.IsNone();
        }

        if (!stencilTested) {
            continue;
        }

        if (CustomDepthWritesStencil(view.customDepthSettings)) {
            usedSceneTextures_ |= 1u << SceneTextureIdCustomStencil;
        } else if (!gpu.postMaterialStencilReported_) {
            gpu.postMaterialStencilReported_ = true;
            Log::Warning(LogRenderer,
                         "Post process material {Index}:{Generation} uses the stencil test but "
                         "the view does not write custom stencil (render.custom_depth must be 3); "
                         "it is applied to every pixel (reported once)",
                         item.material.slot.index, item.material.slot.generation);
        }
    }

    readsSceneAfterUpscale_ =
        readsSceneAfterUpscale_ || (sceneWritesUserTexture && chainReadsUserTexture);
    return Result<void>::Success();
}

bool RendererGpu::PostMaterialPasses::Has(material::BlendableLocation location) const noexcept {
    return !PostMaterialsAt(items_.View(), location).IsEmpty();
}

Result<PostMaterialResult>
RendererGpu::PostMaterialPasses::AddPasses(const PostMaterialStage& stage) noexcept {
    const uint32 carriedInput =
        stage.location == material::BlendableLocation::TranslucencyAfterDepthOfField ? 1u : 0u;
    PostMaterialImage inputs[PostMaterialInputCount];
    for (uint32 index = 0; index < PostMaterialInputCount; ++index) {
        inputs[index] = stage.inputs[index];
    }

    inputs[1] = translucency_;
    inputs[4] = velocity_;
    PostMaterialResult result;
    result.image = inputs[carriedInput];
    if (parameters_ == nullptr || black_.IsNull() || result.image.texture.IsNull()) {
        return Result<PostMaterialResult>::Failure(ErrorCode::InvalidArgument);
    }

    RendererGpu& gpu = *context_.renderer;
    const ViewPostMaterialSettings& settings = context_.view->view.postMaterialSettings;
    for (const PostMaterialItem& item : PostMaterialsAt(items_.View(), stage.location)) {
        const RenderMaterial* table = gpu.renderer_->Materials().Find(item.material);
        if (table == nullptr) {
            continue;
        }

        const bool stencil = table->postProcess.stencilTest && settings.stencilTest &&
                             CustomDepthWritesStencil(context_.view->view.customDepthSettings);
        const bool keepsPixels =
            stencil ||
            PostMaterialBlends(table->traits.blendMode, table->postProcess.outputAlpha, settings);
        auto target = MakeTarget(*table, stage, inputs[carriedInput], keepsPixels);
        if (!target) {
            return Result<PostMaterialResult>::Failure(target.Error());
        }

        if (target.Value().primes) {
            auto copied = AddCopyPass(inputs[carriedInput], target.Value());
            if (!copied) {
                return Result<PostMaterialResult>::Failure(copied.Error());
            }

            if (!copied.Value()) {
                continue;
            }

            target.Value().loads = true;
        }

        auto drawn = AddMaterialPass(item, stage, inputs, carriedInput, target.Value());
        if (!drawn) {
            return Result<PostMaterialResult>::Failure(drawn.Error());
        }

        if (!drawn.Value()) {
            continue;
        }

        if (!target.Value().userTexture.IsNone()) {
            if (auto written = userTextures_.Write(
                    target.Value().userTexture, target.Value().divisor,
                    target.Value().image.rect.size, target.Value().image.texture);
                !written) {
                return Result<PostMaterialResult>::Failure(written.Error());
            }

            continue;
        }

        inputs[carriedInput] = target.Value().image;
        result.image = target.Value().image;
        result.drawn = true;
        ++gpu.lastFramePostMaterials_;
    }

    return Result<PostMaterialResult>::Success(result);
}

Result<RendererGpu::PostMaterialPasses::Target> RendererGpu::PostMaterialPasses::MakeTarget(
    const RenderMaterial& material, const PostMaterialStage& stage,
    const PostMaterialImage& carried, bool keepsPixels) noexcept {
    Target target;
    target.format = stage.format;
    target.image.rect =
        stage.output.size.x > 0 && stage.output.size.y > 0 ? stage.output : carried.rect;
    const char* name = "PostMaterialOutput";
    const Span<const RenderUserSceneTextureOverride> overrides =
        material.userSceneTextureOverrides.View();
    const material::MaterialPostProcessTraits& traits = material.postProcess;
    const Name written = traits.userSceneTexture.IsNone()
                             ? traits.userSceneTexture
                             : ResolveUserSceneTextureName(traits.userSceneTexture, overrides);
    if (!written.IsNone() && !(written == material.sceneColorTextureName)) {
        const IntVec2* relative = nullptr;
        if (!traits.resolutionRelativeToInput.IsNone()) {
            if (const auto* input = userTextures_.Latest(
                    ResolveUserSceneTextureName(traits.resolutionRelativeToInput, overrides))) {
                relative = &input->divisor;
            }
        }

        target.userTexture = written;
        target.divisor = UserSceneTextureDivisor(
            IntVec2(traits.userTextureDivisorX, traits.userTextureDivisorY), relative);
        target.format = graphics::PixelFormat::RGBA16Float;
        const IntVec2 size = UserSceneTextureSize(context_.view->view.renderSize, target.divisor);
        target.image.rect = PostMaterialRect{IntVec2(0, 0), size, size};
        if (const auto* existing = userTextures_.Find(written, target.divisor)) {
            target.image.texture = existing->texture;
            target.loads = keepsPixels;
            return Result<Target>::Success(target);
        }

        name = "UserSceneTexture";
    }

    graphics::TextureDesc desc;
    desc.width = static_cast<uint32>(target.image.rect.extent.x);
    desc.height = static_cast<uint32>(target.image.rect.extent.y);
    desc.format = target.format;
    desc.usage = graphics::TextureUsage::RenderTarget;
    auto texture = context_.graph->CreateTexture(desc, name);
    if (!texture) {
        return Result<Target>::Failure(texture.Error());
    }

    target.image.texture = texture.Value();
    target.primes = keepsPixels;
    return Result<Target>::Success(target);
}

Result<bool> RendererGpu::PostMaterialPasses::AddCopyPass(const PostMaterialImage& source,
                                                          const Target& target) noexcept {
    const PostMaterialImage& destination = target.image;
    RendererGpu& gpu = *context_.renderer;
    ShaderSet& shaders = *gpu.shaders_;
    auto pixel = shaders.FindEntry(PostMaterialCopyPixelType.hash, shader::NoVertexInputType);
    const shader::ShaderBindingLayout* layout =
        pixel ? shaders.BindingLayout(pixel.Value()) : nullptr;
    auto slot = layout != nullptr ? graphics::FindTextureSlot(*layout, PostMaterialCopySourceName)
                                  : Result<uint32>::Failure(ErrorCode::NotFound);
    if (!slot) {
        if (!gpu.postMaterialCopyMissingReported_) {
            gpu.postMaterialCopyMissingReported_ = true;
            Log::Error(LogRenderer, "PostMaterialCopyPixel is missing from the engine shader set "
                                    "(recook the engine shaders); post process materials that "
                                    "blend or use the stencil test are not drawn");
        }

        return Result<bool>::Success(false);
    }

    auto request = FullscreenPipelineRequest(shaders, pixel.Value(), target.format);
    if (!request) {
        return Result<bool>::Failure(request.Error());
    }

    request.Value().state.drawConstantBytes = sizeof(PostMaterialCopyConstants);
    const Vec2 scale(
        static_cast<float>(source.rect.size.x) / static_cast<float>(destination.rect.size.x),
        static_cast<float>(source.rect.size.y) / static_cast<float>(destination.rect.size.y));
    PostMaterialCopyConstants constants{};
    constants.transform = {scale.x, scale.y,
                           static_cast<float>(source.rect.min.x) -
                               static_cast<float>(destination.rect.min.x) * scale.x,
                           static_cast<float>(source.rect.min.y) -
                               static_cast<float>(destination.rect.min.y) * scale.y};
    GraphColorTarget color;
    color.texture = destination.texture;
    color.load = GraphLoadAction::DontCare;
    GraphPassAccesses accesses(*context_.graph);
    accesses.Texture(source.texture, graphics::ResourceAccess::SrvGraphics).ColorTarget(color);
    const GraphTexture input = source.texture;
    const uint32 inputSlot = slot.Value();
    const graphics::Viewport viewport = PostMaterialViewport(destination.rect);
    const graphics::ScissorRect scissor = PostMaterialScissor(destination.rect);
    auto added = context_.graph->AddFullscreenPass(
        PostMaterialCopyPassName, GraphPassFlags::None, accesses, *context_.cache, request.Value(),
        [=](GraphPassContext& pass) noexcept {
            graphics::CommandContext& commands = pass.Commands();
            commands.SetViewport(viewport);
            commands.SetScissor(scissor);
            commands.SetTexture(graphics::ShaderStage::Pixel, inputSlot, pass.Texture(input));
            if (!commands.SetDrawConstants(graphics::DrawConstantBytes(constants))) {
                Log::Error(LogRenderer,
                           "Renderer post process material copy constants could not be set");
            }
        });
    if (!added) {
        return Result<bool>::Failure(added.Error());
    }

    return Result<bool>::Success(true);
}

Result<bool> RendererGpu::PostMaterialPasses::AddMaterialPass(
    const PostMaterialItem& item, const PostMaterialStage& stage,
    const PostMaterialImage (&inputs)[PostMaterialInputCount], uint32 carriedInput,
    const Target& target) noexcept {
    RendererGpu& gpu = *context_.renderer;
    RenderGraph& graph = *context_.graph;
    const RenderView& view = context_.view->view;
    const RenderMaterial* table = gpu.renderer_->Materials().Find(item.material);
    MaterialGpu* material = gpu.PrepareMaterial(*context_.device, item.material);
    if (table == nullptr || material == nullptr || !material->hasPostMaterial) {
        return Result<bool>::Success(false);
    }

    const MaterialPassShaders& shaders = material->postMaterial;
    const bool blends = PostMaterialBlends(table->traits.blendMode, table->postProcess.outputAlpha,
                                           view.postMaterialSettings);
    GraphicsPipelineRequest request;
    request.set = shaders.vertexSet;
    request.vertexEntry = shaders.vertexEntry;
    request.pixelSet = shaders.pixelSet;
    request.pixelEntry = shaders.pixelEntry;
    request.state.colorTargetCount = 1;
    request.state.colorFormats[0] = target.format;
    request.state.depthStencil.depthTest = false;
    request.state.depthStencil.depthWrite = false;
    request.state.raster.cullMode = graphics::CullMode::None;
    request.state.drawConstantBytes = 0;
    request.state.bindings = MeshPassBindingNames();
    if (blends) {
        SetBlend(request.state, PostMaterialBlend(table->traits.blendMode));
    }

    auto pipeline = context_.cache->FindOrCreate(request);
    auto drawMaterial = graph.Arena().TryNew<MaterialDraw>();
    auto textureBindings = graph.Arena().TryNewArray<MaterialTextureBinding>(
        material->textures.Size() * MaterialStageCount * MaterialTextureBindingsPerSlot + 1);
    auto sparseBindings = graph.Arena().TryNewArray<MaterialSparseVolumeBinding>(
        material->sparseVolumeSlots.Size() * MaterialStageCount + 1);
    auto failures = graph.Arena().TryNew<uint32>(0u);
    MeshPassParameters* parameters = graph.AllocateParameters<MeshPassParameters>();
    if (!drawMaterial || !textureBindings || !sparseBindings || !failures ||
        parameters == nullptr) {
        return Result<bool>::Failure(ErrorCode::OutOfMemory);
    }

    GraphPassAccesses accesses(graph);
    bool recorded = pipeline.IsOk();
    uint32 textureCount = 0;
    for (usize index = 0; recorded && index < material->textures.Size(); ++index) {
        // SVT slot은 아래 AppendMaterialSparseVolumeBindings가 묶는다(48.10절 4).
        if (material->textures[index].IsNull()) {
            continue;
        }

        auto texture = ImportTextureOnce(*context_.device, *context_.handles, graph,
                                         *context_.importedTextures, material->textures[index]);
        recorded = texture.IsOk();
        if (!recorded) {
            break;
        }

        if (texture.Value() == target.image.texture) {
            // 자기가 그리는 render target을 읽는다. 읽으면서 쓸 수 없으므로 사용자 장면 텍스처처럼
            // 검정을 준다.
            texture = Result<GraphTexture>::Success(black_);
            if (!material->outputReadReported) {
                material->outputReadReported = true;
                Log::Error(LogRenderer,
                           "Post process material {Index}:{Generation} samples the render target "
                           "that its view is drawn to; the texture reads black",
                           item.material.slot.index, item.material.slot.generation);
            }
        }

        accesses.Texture(texture.Value(), graphics::ResourceAccess::SrvGraphics);
        for (uint32 bindStage = 0; bindStage < MaterialStageCount; ++bindStage) {
            const uint32 bindSlot = shaders.textureSlots[index * MaterialStageCount + bindStage];
            if (bindSlot != NoMaterialBindingSlot) {
                textureBindings.Value()[textureCount++] =
                    MaterialTextureBinding{MaterialStages[bindStage], bindSlot, texture.Value()};
            }
        }
    }

    // SVT는 프레임 0이다(48.10절 4).
    uint32 sparseVolumeCount = 0;
    recorded = recorded && gpu.AppendMaterialSparseVolumeBindings(
                                  graph, accesses, graphics::ResourceAccess::SrvGraphics, *material,
                                  shaders, 0, textureBindings.Value().Data(), textureCount,
                                  sparseBindings.Value().Data(), sparseVolumeCount, nullptr)
                               .IsOk();
    if (!recorded) {
        if (!material->recordFailureReported) {
            material->recordFailureReported = true;
            Log::Error(LogRenderer,
                       "Post process material {Index}:{Generation} could not be recorded{Link}; "
                       "it is not drawn",
                       item.material.slot.index, item.material.slot.generation,
                       context_.cache->LastLinkFailure());
        }

        return Result<bool>::Success(false);
    }

    // 입력 다섯과 사용자 장면 텍스처 다섯이다. 없는 것은 1×1 검정이다.
    PostMaterialImage slots[PostMaterialSlotCount];
    for (uint32 index = 0; index < PostMaterialInputCount; ++index) {
        slots[index] = inputs[index];
    }

    if (table->artifact != nullptr) {
        const Array<Name>& names = table->artifact->userSceneTextures;
        for (usize index = 0; index < names.Size() && index < PostMaterialUserInputCount; ++index) {
            const Name name =
                ResolveUserSceneTextureName(names[index], table->userSceneTextureOverrides.View());
            PostMaterialImage& slot = slots[PostMaterialInputCount + index];
            if (name == table->sceneColorTextureName) {
                slot = inputs[0];
                continue;
            }

            const auto* entry = userTextures_.Latest(name);
            if (entry != nullptr && !(entry->texture == target.image.texture)) {
                slot = PostMaterialImage{entry->texture,
                                         PostMaterialRect{IntVec2(0, 0), entry->size, entry->size}};
            }
        }
    }

    *parameters = *parameters_;
    PostMaterialResources& resources = parameters->postMaterial;
    GraphTextureParameter<shader::ShaderTexture2D<>>* const slotParameters[PostMaterialSlotCount] =
        {&resources.input0, &resources.input1, &resources.input2, &resources.input3,
         &resources.input4, &resources.user0,  &resources.user1,  &resources.user2,
         &resources.user3,  &resources.user4};
    PostMaterialConstants constants{};
    for (uint32 index = 0; index < PostMaterialSlotCount; ++index) {
        PostMaterialImage& slot = slots[index];
        if (slot.texture.IsNull()) {
            slot = PostMaterialImage{black_, PostMaterialRect{}};
        }

        slotParameters[index]->texture = slot.texture;
        slotParameters[index]->sampler = SamplerOverride::Of(SceneColorCopySampler());
        accesses.Texture(slot.texture, graphics::ResourceAccess::SrvGraphics);
        PostMaterialSlotConstants(slot.rect, constants.postMaterialRegions[index],
                                  constants.postMaterialExtents[index]);
    }

    resources.velocity.texture = velocity_.texture.IsNull() ? black_ : velocity_.texture;
    resources.exposure.texture = stage.exposure.IsNull() ? black_ : stage.exposure;
    accesses.Texture(resources.velocity.texture, graphics::ResourceAccess::SrvGraphics)
        .Texture(resources.exposure.texture, graphics::ResourceAccess::SrvGraphics)
        .Texture(parameters->sceneDepth.texture, graphics::ResourceAccess::SrvGraphics)
        .Texture(parameters->sceneColorCopy.texture, graphics::ResourceAccess::SrvGraphics)
        .Texture(parameters->sceneGBufferA.texture, graphics::ResourceAccess::SrvGraphics)
        .Texture(parameters->sceneGBufferB.texture, graphics::ResourceAccess::SrvGraphics)
        .Texture(parameters->sceneGBufferC.texture, graphics::ResourceAccess::SrvGraphics)
        .Texture(parameters->sceneGBufferD.texture, graphics::ResourceAccess::SrvGraphics)
        .Texture(parameters->sceneAmbientOcclusion.texture, graphics::ResourceAccess::SrvGraphics)
        .Texture(parameters->sceneCustomDepth.texture, graphics::ResourceAccess::SrvGraphics)
        .TextureView(parameters->sceneCustomStencil.view, graphics::ResourceAccess::SrvGraphics);
    // 머티리얼 noise 시스템 텍스처(Renderer 21.13절)도 읽는다고 선언한다.
    if (!parameters->systemTextures.perlinNoiseGradient.texture.IsNull()) {
        accesses
            .Texture(parameters->systemTextures.perlinNoiseGradient.texture,
                     graphics::ResourceAccess::SrvGraphics)
            .Texture(parameters->systemTextures.perlinNoise3D.texture,
                     graphics::ResourceAccess::SrvGraphics);
    }

    const PostMaterialRect& rect = target.image.rect;
    const material::MaterialPostProcessTraits& traits = table->postProcess;
    const bool stencil = traits.stencilTest && view.postMaterialSettings.stencilTest &&
                         CustomDepthWritesStencil(view.customDepthSettings);
    constants.postMaterialOutput = {static_cast<float>(rect.min.x), static_cast<float>(rect.min.y),
                                    1.0f / static_cast<float>(rect.size.x),
                                    1.0f / static_cast<float>(rect.size.y)};
    constants.postMaterialScale = {table->traits.postPreExposedOutput ? view.preExposure : 1.0f,
                                   traits.outputAlpha ? 1.0f : 0.0f, 0.0f, 0.0f};
    constants.postMaterialStencil = {
        traits.stencilRef, PostMaterialStencilMask(traits.stencilCompare), stencil ? 1u : 0u, 0u};
    constants.postMaterialFlags = {velocity_.texture.IsNull() ? 0u : 1u,
                                   stage.exposure.IsNull() ? 0u : 1u, carriedInput, 0u};
    constants.postMaterialClipToPrevClip = ToShaderMatrix(context_.view->clipToPrevClip);
    auto block = gpu.PostMaterialConstantBlock(*context_.buffers, *context_.blockIndex);
    if (!block) {
        return Result<bool>::Failure(block.Error());
    }

    // 이 view만의 값이면 그 상수를 새 버퍼에 담아 머티리얼 상수 대신 묶는다(51.9.7절 PP6d).
    graphics::ConstantBufferHandle materialConstants = material->constants;
    if (item.constantCount != 0) {
        Array<graphics::ConstantBufferHandle>& overrides = context_.buffers->postMaterialOverrides;
        const usize index = *context_.blockIndex;
        if (overrides.Size() <= index) {
            if (auto sized = overrides.TryResize(index + 1); !sized) {
                return Result<bool>::Failure(sized.Error());
            }
        }

        const float* values =
            context_.view->postMaterialConstants.Data() + static_cast<usize>(item.constantOffset);
        auto created = context_.device->CreateConstantBuffer(
            graphics::ConstantBufferLifetime::SingleFrame,
            Span<const uint8>(reinterpret_cast<const uint8*>(values),
                              static_cast<usize>(item.constantCount) * sizeof(float)));
        if (!created) {
            return Result<bool>::Failure(created.Error());
        }

        // 지난 프레임에 이 번호가 쓴 버퍼는 마지막 사용 fence 뒤 놓인다.
        if (!overrides[index].IsNull()) {
            context_.device->Retire(overrides[index]);
        }

        overrides[index] = created.Value();
        materialConstants = created.Value();
    }

    ++*context_.blockIndex;
    if (auto set = block.Value()->SetStruct(constants); !set) {
        return Result<bool>::Failure(set.Error());
    }

    if (auto committed = block.Value()->Commit(*context_.device); !committed) {
        return Result<bool>::Failure(committed.Error());
    }

    SharedConstantBindings bindings = *context_.bindings;
    if (!bindings.Bind(PostMaterialSlotName, block.Value())) {
        return Result<bool>::Failure(ErrorCode::InvalidArgument);
    }

    MaterialDraw& bound = *drawMaterial.Value();
    bound.slotMap = shaders.slotMap;
    bound.resourceMap = shaders.resourceMap.Get();
    bound.constants = materialConstants;
    for (uint32 bindStage = 0; bindStage < MaterialStageCount; ++bindStage) {
        bound.constantSlots[bindStage] = shaders.constantSlots[bindStage];
        bound.sharedWrapSlots[bindStage] = shaders.sharedWrapSlots[bindStage];
        bound.sharedClampSlots[bindStage] = shaders.sharedClampSlots[bindStage];
    }

    bound.textures = textureBindings.Value().Data();
    bound.textureCount = textureCount;
    bound.sparseVolumes = sparseBindings.Value().Data();
    bound.sparseVolumeCount = sparseVolumeCount;
    GraphColorTarget color;
    color.texture = target.image.texture;
    color.load = target.loads ? GraphLoadAction::Load : GraphLoadAction::DontCare;
    accesses.ColorTarget(color);
    const PostMaterialRecord record{
        pipeline.Value(),           drawMaterial.Value(),      bindings,        parameters,
        PostMaterialViewport(rect), PostMaterialScissor(rect), failures.Value()};
    if (auto added = graph.AddPass(
            PostMaterialPassName, GraphPassKind::Raster, GraphPassFlags::None, accesses,
            [record](GraphPassContext& pass) noexcept { ExecutePostMaterialPass(pass, record); });
        !added) {
        return Result<bool>::Failure(added.Error());
    }

    return Result<bool>::Success(true);
}

} // namespace rocks::render

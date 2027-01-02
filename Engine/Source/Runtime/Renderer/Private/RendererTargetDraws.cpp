// 머티리얼을 render target에 그리는 pass다(Docs/Design/RenderTargetTexture 7장 — UE
// DrawMaterialToRenderTarget). 요청 하나가 raster pass 하나이고, view보다 먼저 번호 순서로 그린다.
// 결과는 프레임을 끝낼 때 요청마다 통지 하나로 돌려준다.
#include <Renderer/RendererGpu.h>

#include "RendererMaterialDraw.h"
#include "RendererMeshDraw.h"
#include "RequestViewTime.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/Vector4.h>
#include <Graphics/Device.h>
#include <MaterialSchema/MaterialBindingNames.h>
#include <RenderBase/RenderLane.h>
#include <RenderBase/UiMaterialShaders.h>
#include <RenderData/RenderTargetDraw.h>
#include <RenderGraph/GenerateMipsPass.h>
#include <RenderGraph/RenderGraph.h>
#include <RenderGraph/RenderTargetPasses.h>
#include <Renderer/RadiaCardView.h>
#include <Renderer/RenderMaterialTable.h>
#include <Renderer/RenderTargetDrawBlend.h>
#include <Renderer/RenderTargetMipRun.h>
#include <Renderer/Renderer.h>
#include <Renderer/RendererLog.h>
#include <Renderer/TranslucencyComposition.h>
#include <RendererShaders/RendererShaderParameters.h>
#include <RendererShaders/RendererShaderParameters.shaderparams.h>
#include <cstddef>

namespace rocks::render {

namespace {

TraceScopeName TargetDrawPassName("Renderer.RenderTargetDraw");
TraceScopeName TargetClearPassName("Renderer.RenderTargetClear");
TraceScopeName TargetCopyPassName("Renderer.RenderTargetCopy");

// 사각형 하나의 정점 수다(삼각형 둘).
constexpr uint32 TargetQuadVertices = 6;
// 직교 view의 깊이 범위다(cm — WPO로 움직인 정점이 잘리지 않게 넉넉히 둔다).
constexpr double TargetDrawViewDepth = 2097152.0;
// 셰이더가 색을 65504로 자르라는 MeshDrawConstants::instanceListOffset 값이다
// (RenderTargetQuadPass.rsf RenderTargetQuadClampHalf).
constexpr uint32 TargetDrawClampHalf = 1;
// 이 정점 입력의 UV는 모든 채널이 같다.
constexpr uint32 TargetQuadTexCoords = 8;

bool IsHalfFloatFormat(graphics::PixelFormat format) noexcept {
    return format == graphics::PixelFormat::R16Float ||
           format == graphics::PixelFormat::RG16Float ||
           format == graphics::PixelFormat::RGBA16Float;
}

graphics::TextureDesc DescOf(const RenderTargetDrawTarget& target) noexcept {
    graphics::TextureDesc desc;
    desc.dimension = target.dimension;
    desc.width = target.width;
    desc.height = target.height;
    desc.depth = target.depth;
    desc.arraySize = graphics::TextureArraySizeFromSlices(target.dimension, target.slices);
    desc.format = target.format;
    desc.usage = target.hasStorageUsage
                     ? graphics::TextureUsage::RenderTarget | graphics::TextureUsage::Storage
                     : graphics::TextureUsage::RenderTarget;
    desc.mipLevels = target.mips;
    return desc;
}

// 대상의 픽셀 좌표가 월드 좌표인 직교 view다. 카메라는 원점에서 똑바로 내려다보고, 화면의 왼쪽 위가
// (0, 0), 오른쪽 아래가 (width, height)다.
RadiaCardView MakeTargetDrawView(uint32 width, uint32 height) noexcept {
    RadiaCardView view;
    view.rect.width = width;
    view.rect.height = height;
    // 행 벡터 p·M이다. 오른쪽은 +X, 위는 −Y, 앞은 −Z다.
    view.translatedWorldToView = Mat4d::FromColumns(
        Vector4<double>(1.0, 0.0, 0.0, 0.0), Vector4<double>(0.0, -1.0, 0.0, 0.0),
        Vector4<double>(0.0, 0.0, -1.0, 0.0), Vector4<double>(0.0, 0.0, 0.0, 1.0));
    view.viewToTranslatedWorld = view.translatedWorldToView.Transposed();
    const double halfWidth = 0.5 * width;
    const double halfHeight = 0.5 * height;
    view.viewToClip = Mat4d::FromColumns(Vector4<double>(1.0 / halfWidth, 0.0, 0.0, -1.0),
                                         Vector4<double>(0.0, 1.0 / halfHeight, 0.0, 1.0),
                                         Vector4<double>(0.0, 0.0, -1.0 / TargetDrawViewDepth, 0.5),
                                         Vector4<double>(0.0, 0.0, 0.0, 1.0));
    view.clipToView = Mat4d::FromColumns(
        Vector4<double>(halfWidth, 0.0, 0.0, halfWidth),
        Vector4<double>(0.0, halfHeight, 0.0, -halfHeight),
        Vector4<double>(0.0, 0.0, -TargetDrawViewDepth, 0.5 * TargetDrawViewDepth),
        Vector4<double>(0.0, 0.0, 0.0, 1.0));
    view.translatedWorldToClip = view.translatedWorldToView * view.viewToClip;
    view.clipToTranslatedWorld = view.clipToView * view.viewToTranslatedWorld;
    return view;
}

// UI 머티리얼 셰이더의 정점이다(UiMaterial.rsf UiMaterialInput).
struct TargetUiVertex {
    float position[2];
    float uv[2];
    float color[4];
    // 로컬 uv와 요소의 픽셀 크기다.
    float material[4];
};

void MakeTargetUiQuad(uint32 width, uint32 height,
                      TargetUiVertex (&out)[TargetQuadVertices]) noexcept {
    constexpr uint32 Corners[TargetQuadVertices] = {0, 1, 2, 2, 1, 3};
    const float size[2] = {static_cast<float>(width), static_cast<float>(height)};
    for (uint32 index = 0; index < TargetQuadVertices; ++index) {
        const float u = (Corners[index] & 1u) != 0 ? 1.0f : 0.0f;
        const float v = (Corners[index] & 2u) != 0 ? 1.0f : 0.0f;
        out[index] = TargetUiVertex{
            {u * size[0], v * size[1]}, {u, v}, {1.0f, 1.0f, 1.0f, 1.0f}, {u, v, size[0], size[1]}};
    }
}

// pass 람다가 읽는 기록이다(그래프 arena).
struct TargetDrawRecord {
    graphics::PipelineHandle pipeline;
    const MaterialDraw* material = nullptr;
    graphics::Viewport viewport;
    graphics::ScissorRect scissor;
    // Surface다.
    const SharedConstantBindings* bindings = nullptr;
    const MeshPassParameters* parameters = nullptr;
    MeshDrawConstants mesh;
    // UserInterface다.
    GraphBuffer vertices;
    UiMaterialConstants ui;
    MaterialTextureBinding noise[UiMaterialNoiseCount * MaterialStageCount];
    // 그 텍스처의 샘플러 자리와 noise 번호다.
    uint32 noiseSamplers[UiMaterialNoiseCount * MaterialStageCount] = {};
    uint32 noiseKinds[UiMaterialNoiseCount * MaterialStageCount] = {};
    uint32 noiseCount = 0;
};

bool BindSurfaceDraw(GraphPassContext& pass, const TargetDrawRecord& record) noexcept {
    graphics::CommandContext& commands = pass.Commands();
    return record.bindings->Apply(commands, record.material->slotMap) &&
           pass.SetParameters(*record.material->resourceMap, record.parameters) &&
           BindMaterial(pass, *record.material) &&
           commands.SetDrawConstants(graphics::DrawConstantBytes(record.mesh));
}

bool BindUiDraw(GraphPassContext& pass, const TargetDrawRecord& record) noexcept {
    graphics::CommandContext& commands = pass.Commands();
    const graphics::VertexBufferBinding vertices{pass.Buffer(record.vertices), 0};
    commands.SetVertexBuffers(0, Span<const graphics::VertexBufferBinding>(&vertices, 1));
    if (!BindMaterial(pass, *record.material)) {
        return false;
    }

    for (uint32 index = 0; index < record.noiseCount; ++index) {
        const MaterialTextureBinding& binding = record.noise[index];
        const graphics::SamplerDesc sampler = UiMaterialNoiseSampler(record.noiseKinds[index]);
        commands.SetTexture(binding.stage, binding.slot, pass.Texture(binding.texture));
        if (record.noiseSamplers[index] != NoMaterialBindingSlot &&
            !commands.SetSampler(binding.stage, record.noiseSamplers[index], &sampler)) {
            return false;
        }
    }

    return commands.SetDrawConstants(graphics::DrawConstantBytes(record.ui)).IsOk();
}

// 그렸으면 참이다.
bool ExecuteTargetDraw(GraphPassContext& pass, const TargetDrawRecord& record) noexcept {
    graphics::CommandContext& commands = pass.Commands();
    commands.SetViewport(record.viewport);
    commands.SetScissor(record.scissor);
    commands.SetPipeline(record.pipeline);
    const bool isBound =
        record.bindings != nullptr ? BindSurfaceDraw(pass, record) : BindUiDraw(pass, record);
    if (isBound) {
        commands.Draw(TargetQuadVertices);
        return true;
    }

    // 등록과 쿠킹이 맞으면 일어나지 않는다.
    Log::Error(LogRenderer, "A render target draw could not bind its constants, scene resources or "
                            "samplers; the draw fails");
    return false;
}

// 준비되지 않은 머티리얼의 결과다. NotReady면 다시 보낼 요청이다.
ErrorCode MaterialDrawError(const RenderMaterial& material) noexcept {
    const MaterialDomain domain = material.traits.domain;
    if (material.artifact != nullptr && domain != MaterialDomain::Surface &&
        domain != MaterialDomain::UserInterface) {
        return ErrorCode::InvalidArgument;
    }

    switch (material.reason) {
    case RenderMaterialReason::None:
        // 이 용도의 셰이더를 쿠킹하지 않았다.
        return material.quadReady ? ErrorCode::None : ErrorCode::UnsupportedCapability;
    case RenderMaterialReason::Compiling:
    case RenderMaterialReason::PendingTexture:
    case RenderMaterialReason::NoContext:
        return ErrorCode::NotReady;
    case RenderMaterialReason::Collections:
    case RenderMaterialReason::Unsupported:
    case RenderMaterialReason::Incomplete:
        return ErrorCode::UnsupportedCapability;
    default:
        return ErrorCode::DependencyFailed;
    }
}

} // namespace

// --- 머티리얼 ---

const char* RendererGpu::PrepareTargetDrawPass(const RenderMaterial& material, uint32 textureCount,
                                               MaterialGpu& entry) noexcept {
    const bool isUi = material.traits.domain == MaterialDomain::UserInterface;
    const shader::VertexInputTypeId input =
        isUi ? shader::NoVertexInputType : RenderTargetQuadVertexInputName.hash;
    auto vertex = project_->FindMaterialEntry(
        material.bundleId, isUi ? UiMaterialVertexType.hash : RenderTargetQuadVertexType.hash,
        input);
    auto pixel = project_->FindMaterialEntry(
        material.bundleId, isUi ? UiMaterialPixelType.hash : RenderTargetQuadPixelType.hash, input,
        isUi ? UiMaterialPixelPermutation(UiMaterialShape::Default, false) : 0);
    if (!vertex || !pixel) {
        return "render target draw shaders are missing from the project shader set";
    }

    const Result<void> opened =
        isUi ? OpenUiMaterialPass(vertex.Value(), pixel.Value(), textureCount, entry)
             : OpenMaterialPass(*project_, vertex.Value(), *project_, pixel.Value(), textureCount,
                                entry.targetDraw);
    if (!opened) {
        return "render target draw binding maps could not be built";
    }

    entry.hasTargetDraw = true;
    return nullptr;
}

Result<void> RendererGpu::OpenUiMaterialPass(uint32 vertexEntry, uint32 pixelEntry,
                                             uint32 textureCount, MaterialGpu& entry) noexcept {
    const shader::ShaderBindingLayout* stages[MaterialStageCount] = {
        project_->BindingLayout(vertexEntry), project_->BindingLayout(pixelEntry)};
    if (stages[0] == nullptr || stages[1] == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    MaterialPassShaders& out = entry.targetDraw;
    if (!out.ResetTextureSlots(textureCount)) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    for (uint32 stage = 0; stage < MaterialStageCount; ++stage) {
        const shader::ShaderBindingLayout& layout = *stages[stage];
        out.constantSlots[stage] =
            SlotOrNone(graphics::FindConstantBufferSlot(layout, material::MaterialConstantsName));
        out.sharedWrapSlots[stage] =
            SlotOrNone(graphics::FindSamplerSlot(layout, material::SharedWrapSamplerName));
        out.sharedClampSlots[stage] =
            SlotOrNone(graphics::FindSamplerSlot(layout, material::SharedClampSamplerName));
        out.FindTextureSlots(layout, stage);
        out.FindCollectionSlots(&layout, stage);

        for (uint32 noise = 0; noise < UiMaterialNoiseCount; ++noise) {
            entry.targetDrawNoise.textures[noise][stage] =
                SlotOrNone(graphics::FindTextureSlot(layout, UiMaterialNoiseTextureNames[noise]));
            entry.targetDrawNoise.samplers[noise][stage] =
                SlotOrNone(graphics::FindSamplerSlot(layout, UiMaterialNoiseSamplerNames[noise]));
        }
    }

    out.vertexSet = project_;
    out.vertexEntry = vertexEntry;
    out.pixelSet = project_;
    out.pixelEntry = pixelEntry;
    out.attributeMask = stages[0]->attributeMask;
    out.pixelRenderTargetMask = stages[1]->renderTargetMask;
    out.ready = true;
    return Result<void>::Success();
}

Result<RendererGpu::MaterialGpu*>
RendererGpu::TargetDrawMaterialOf(TargetDrawFrame& frame,
                                  const RenderTargetDrawRequest& request) noexcept {
    using Found = Result<MaterialGpu*>;
    const RenderMaterial* material = renderer_->Materials().Find(request.material);
    if (material == nullptr || project_ == nullptr) {
        return Found::Failure(ErrorCode::NotReady);
    }

    if (const ErrorCode error = MaterialDrawError(*material); error != ErrorCode::None) {
        return Found::Failure(error);
    }

    MaterialGpu* owner = PrepareMaterial(*frame.device, request.material);
    if (owner == nullptr || !owner->hasTargetDraw) {
        return Found::Failure(ErrorCode::DependencyFailed);
    }

    const RenderHandle target{request.target.texture.slot};
    for (const RenderHandle texture : owner->textures) {
        if (texture.IsNull()) {
            continue;
        }

        if (texture == target) {
            return Found::Failure(ErrorCode::InvalidArgument);
        }

        auto state = frame.handles->State(texture);
        if (!state || state.Value() != RenderResourceState::Ready) {
            return Found::Failure(state && state.Value() == RenderResourceState::Pending
                                      ? ErrorCode::NotReady
                                      : ErrorCode::DependencyFailed);
        }
    }

    return Found::Success(owner);
}

// --- pass ---

Result<GraphTexture>
RendererGpu::ImportTargetDrawTarget(TargetDrawFrame& frame,
                                    const RenderTargetDrawTarget& target) noexcept {
    using Imported = Result<GraphTexture>;
    const RenderHandle handle{target.texture.slot};
    auto state = frame.handles->State(handle);
    if (!state) {
        return Imported::Failure(state.Error());
    }

    if (state.Value() != RenderResourceState::Ready) {
        return Imported::Failure(state.Value() == RenderResourceState::Pending
                                     ? ErrorCode::NotReady
                                     : ErrorCode::DependencyFailed);
    }

    return frame.graph->ImportTexture(handle, "RenderTargetDraw",
                                      RenderTargetImportOptions(DescOf(target)));
}

Result<void> RendererGpu::AddTargetClearPasses(TargetDrawFrame& frame,
                                               const RenderTargetDrawRequest& request) noexcept {
    auto target = ImportTargetDrawTarget(frame, request.target);
    if (!target) {
        return Result<void>::Failure(target.Error());
    }

    const bool isVolume = request.target.dimension == graphics::TextureDimension::Texture3D;
    for (uint32 mip = 0; mip < request.target.mips; ++mip) {
        const uint32 depth = request.target.depth >> mip;
        const uint32 slices = isVolume ? (depth > 0 ? depth : 1) : request.target.slices;
        for (uint32 slice = 0; slice < slices; ++slice) {
            GraphColorTarget color;
            color.texture = target.Value();
            color.load = GraphLoadAction::Clear;
            color.clear = graphics::ClearColor{request.color.r, request.color.g, request.color.b,
                                               request.color.a};
            color.mipLevel = mip;
            color.slice = slice;
            GraphPassAccesses accesses(*frame.graph);
            accesses.ColorTarget(color);
            // 지우기는 pass의 load가 하므로 적을 명령이 없다.
            if (auto added = frame.graph->AddPass(
                    TargetClearPassName, GraphPassKind::Raster, GraphPassFlags::None, accesses,
                    [this, number = request.number](GraphPassContext&) noexcept {
                        NoteTargetDrawRecorded(number);
                    });
                !added) {
                return Result<void>::Failure(added.Error());
            }
        }
    }

    return Result<void>::Success();
}

Result<void> RendererGpu::AddTargetCopyPass(TargetDrawFrame& frame,
                                            const RenderTargetDrawRequest& request) noexcept {
    using Added = Result<void>;
    const RenderTargetDrawTarget& target = request.target;
    const RenderTargetDrawTarget& from = request.source;
    if (target.dimension != graphics::TextureDimension::Texture2D ||
        from.dimension != graphics::TextureDimension::Texture2D || target.width == 0 ||
        target.height == 0 || target.width != from.width || target.height != from.height ||
        target.format != from.format || target.texture == from.texture) {
        return Added::Failure(ErrorCode::InvalidArgument);
    }

    auto source = ImportTargetDrawTarget(frame, from);
    if (!source) {
        return Added::Failure(source.Error());
    }

    auto destination = ImportTargetDrawTarget(frame, target);
    if (!destination) {
        return Added::Failure(destination.Error());
    }

    graphics::TextureCopyRegion region;
    region.size = IntVec2(static_cast<int32>(target.width), static_cast<int32>(target.height));
    constexpr graphics::SubresourceRange FirstMip{0, 1, 0, 1};
    GraphPassAccesses accesses(*frame.graph);
    accesses.Texture(source.Value(), graphics::ResourceAccess::CopySource, FirstMip);
    accesses.Texture(destination.Value(), graphics::ResourceAccess::CopyDestination, FirstMip);
    auto added = frame.graph->AddPass(
        TargetCopyPassName, GraphPassKind::Copy, GraphPassFlags::None, accesses,
        [this, region, to = destination.Value(), texture = source.Value(),
         number = request.number](GraphPassContext& pass) noexcept {
            auto copied =
                pass.Commands().CopyTextureRegion(pass.Texture(to), pass.Texture(texture), region);
            if (copied) {
                NoteTargetDrawRecorded(number);
                return;
            }

            Log::Error(LogRenderer, "Render target copy {Number} failed: {Error}", number,
                       ErrorCodeName(copied.Error()));
            SetTargetDrawError(number, copied.Error() == ErrorCode::NotReady
                                           ? ErrorCode::DependencyFailed
                                           : copied.Error());
        });
    return added ? Added::Success() : Added::Failure(added.Error());
}

Result<ConstantBlock*> RendererGpu::TargetDrawViewConstantBlock(SceneBuffers& scene,
                                                                usize index) noexcept {
    while (scene.targetDrawViewConstants.Size() <= index) {
        auto block = UniquePtr<ConstantBlock>::TryMake(
            *allocator_, *allocator_, shader::ShaderParameterLayoutOf<render::ViewConstants>(),
            ConstantBlockLifetime::PerFrame);
        if (!block || !block.Value()->Initialize() ||
            !scene.targetDrawViewConstants.TryPushBack(Move(block.Value()))) {
            return Result<ConstantBlock*>::Failure(ErrorCode::OutOfMemory);
        }
    }

    return Result<ConstantBlock*>::Success(scene.targetDrawViewConstants[index].Get());
}

Result<const SharedConstantBindings*>
RendererGpu::BindTargetDrawView(TargetDrawFrame& frame, const RenderTargetDrawRequest& request,
                                usize index) noexcept {
    using Bound = Result<const SharedConstantBindings*>;
    auto block = TargetDrawViewConstantBlock(*frame.buffers, index);
    auto bindings = frame.graph->Arena().TryNew<SharedConstantBindings>(*slots_);
    if (!block || !bindings) {
        return Bound::Failure(ErrorCode::OutOfMemory);
    }

    const uint32 width = request.target.width;
    const uint32 height = request.target.height;
    ViewConstants constants;
    MakeRadiaCardViewConstants(MakeTargetDrawView(width, height), width, 1.0f,
                               MakeRequestViewTime(request), constants);
    constants.invBufferSize = {1.0f / static_cast<float>(width), 1.0f / static_cast<float>(height)};
    if (auto set = block.Value()->SetStruct(constants); !set) {
        return Bound::Failure(set.Error());
    }

    if (auto committed = block.Value()->Commit(*frame.device); !committed) {
        return Bound::Failure(committed.Error());
    }

    if (!bindings.Value()->Bind("View", block.Value()) ||
        !bindings.Value()->Bind("Scene", frame.buffers->sceneConstants.Get())) {
        return Bound::Failure(ErrorCode::InvalidArgument);
    }

    return Bound::Success(bindings.Value());
}

Result<void> RendererGpu::AddTargetMaterialPass(TargetDrawFrame& frame,
                                                const RenderTargetDrawRequest& request, usize index,
                                                const MeshPassParameters& parameters,
                                                Span<const GraphBufferView> bufferReads) noexcept {
    using Added = Result<void>;
    const RenderTargetDrawTarget& target = request.target;
    if (target.dimension != graphics::TextureDimension::Texture2D || target.width == 0 ||
        target.height == 0) {
        return Added::Failure(ErrorCode::InvalidArgument);
    }

    auto owner = TargetDrawMaterialOf(frame, request);
    if (!owner) {
        return Added::Failure(owner.Error());
    }

    auto imported = ImportTargetDrawTarget(frame, request.target);
    if (!imported) {
        return Added::Failure(imported.Error());
    }

    graphics::Device& device = *frame.device;
    RenderGraph& graph = *frame.graph;
    const MaterialGpu& material = *owner.Value();
    const MaterialPassShaders& shaders = material.targetDraw;
    const material::MaterialShaderTraitsFixed& traits =
        renderer_->Materials().Find(request.material)->traits;
    const bool isUi = traits.domain == MaterialDomain::UserInterface;
    GraphPassAccesses accesses(graph);
    Array<GraphTexture> declared(*allocator_);
    const char* step = "frame arena";
    auto draw = BuildMaterialDraw(device, *frame.handles, graph, *frame.importedTextures, declared,
                                  accesses, material, shaders, step);
    auto recorded = graph.Arena().TryNew<TargetDrawRecord>();
    if (!draw || !recorded) {
        const ErrorCode error = !draw ? draw.Error() : recorded.Error();
        Log::Error(LogRenderer, "A render target draw could not be recorded ({Step}: {Error})",
                   StringView(step), ErrorCodeName(error));
        return Added::Failure(error);
    }

    GraphicsPipelineRequest pipelineRequest;
    pipelineRequest.set = shaders.vertexSet;
    pipelineRequest.vertexEntry = shaders.vertexEntry;
    pipelineRequest.pixelSet = shaders.pixelSet;
    pipelineRequest.pixelEntry = shaders.pixelEntry;
    graphics::PipelineDesc& state = pipelineRequest.state;
    state.colorTargetCount = 1;
    state.colorFormats[0] = target.format;
    state.raster = RasterFor(graphics::CullMode::None);
    state.blend[0] = RenderTargetDrawBlend(
        traits.blendMode,
        isUi ? TransmittanceBlend::None
             : TransmittanceBlendOf(traits.blendMode, traits.shadingModels,
                                    traits.composesTransmittance,
                                    project_->Library().Facts().dualSourceBlending));
    graphics::VertexAttribute attributes[UiMaterialAttributeCount];
    const graphics::VertexStream stream{sizeof(TargetUiVertex), graphics::VertexStepRate::Vertex};
    if (isUi) {
        MakeUiMaterialVertexAttributes(
            offsetof(TargetUiVertex, position), offsetof(TargetUiVertex, color),
            offsetof(TargetUiVertex, uv), offsetof(TargetUiVertex, material), attributes);
        state.layout = {Span<const graphics::VertexAttribute>(attributes),
                        Span<const graphics::VertexStream>(&stream, 1)};
        state.drawConstantBytes = UiMaterialConstantBytes;
    } else {
        state.drawConstantBytes = sizeof(MeshDrawConstants);
        state.bindings = MeshPassBindingNames();
    }

    auto pipeline = frame.cache->FindOrCreate(pipelineRequest);
    if (!pipeline) {
        Log::Error(LogRenderer,
                   "A render target draw pipeline could not be created: {Error} ({Reason})",
                   ErrorCodeName(pipeline.Error()), frame.cache->LastFailure().View());
        return Added::Failure(pipeline.Error());
    }

    const float width = static_cast<float>(target.width);
    const float height = static_cast<float>(target.height);
    TargetDrawRecord& out = *recorded.Value();
    out.pipeline = pipeline.Value();
    out.material = draw.Value();
    out.viewport = graphics::Viewport{0.0f, 0.0f, width, height, 0.0f, 1.0f};
    out.scissor = graphics::ScissorRect{0, 0, target.width, target.height};
    const GraphTexture noise[UiMaterialNoiseCount] = {
        parameters.systemTextures.perlinNoiseGradient.texture,
        parameters.systemTextures.perlinNoise3D.texture};
    if (isUi) {
        for (uint32 kind = 0; kind < UiMaterialNoiseCount; ++kind) {
            for (uint32 stage = 0; stage < MaterialStageCount; ++stage) {
                const uint32 slot = material.targetDrawNoise.textures[kind][stage];
                if (slot == NoMaterialBindingSlot) {
                    continue;
                }

                if (noise[kind].IsNull()) {
                    return Added::Failure(ErrorCode::DependencyFailed);
                }

                out.noise[out.noiseCount] =
                    MaterialTextureBinding{MaterialStages[stage], slot, noise[kind]};
                out.noiseSamplers[out.noiseCount] = material.targetDrawNoise.samplers[kind][stage];
                out.noiseKinds[out.noiseCount++] = kind;
            }
        }

        TargetUiVertex vertices[TargetQuadVertices];
        MakeTargetUiQuad(target.width, target.height, vertices);
        graphics::BufferDesc desc;
        desc.size = sizeof(vertices);
        desc.usage = graphics::BufferUsage::Vertex;
        auto buffer = graph.CreateBuffer(desc, "RenderTargetDrawVertices");
        if (!buffer) {
            return Added::Failure(buffer.Error());
        }

        if (auto uploaded = graph.UploadBuffer(
                buffer.Value(),
                Span<const uint8>(reinterpret_cast<const uint8*>(vertices), sizeof(vertices)));
            !uploaded) {
            return uploaded;
        }

        accesses.Buffer(buffer.Value(), graphics::ResourceAccess::VertexOrIndex);
        out.vertices = buffer.Value();
        out.ui.screen = Vec4(2.0f / width, -2.0f / height, -1.0f, 1.0f);
        out.ui.target = Vec4(width, height, 1.0f / width, 1.0f / height);
        out.ui.time = Vec4(request.time, request.realTime, request.deltaTime, 0.0f);
        // 16 bit float 대상에 무한대를 쓰지 않는다.
        out.ui.params.x = IsHalfFloatFormat(target.format) ? UiMaterialMaxHalfColor : 0.0f;
    } else {
        auto bindings = BindTargetDrawView(frame, request, index);
        if (!bindings) {
            return Added::Failure(bindings.Error());
        }

        out.bindings = bindings.Value();
        out.parameters = &parameters;
        out.mesh = MeshDrawConstants{IsHalfFloatFormat(target.format) ? TargetDrawClampHalf : 0u,
                                     TargetQuadTexCoords, 0, 0};
        for (const GraphBufferView view : bufferReads) {
            accesses.BufferView(view, graphics::ResourceAccess::SrvGraphics);
        }
    }

    for (const GraphTexture texture : noise) {
        if (!texture.IsNull()) {
            accesses.Texture(texture, graphics::ResourceAccess::SrvGraphics);
        }
    }

    accesses.RenderTarget(imported.Value(), GraphLoadAction::Load);
    const TargetDrawRecord* kept = &out;
    auto added =
        graph.AddPass(TargetDrawPassName, GraphPassKind::Raster, GraphPassFlags::None, accesses,
                      [this, kept, number = request.number](GraphPassContext& pass) noexcept {
                          if (ExecuteTargetDraw(pass, *kept)) {
                              NoteTargetDrawRecorded(number);
                          } else {
                              SetTargetDrawError(number, ErrorCode::DependencyFailed);
                          }
                      });
    return added ? Added::Success() : Added::Failure(added.Error());
}

Result<void> RendererGpu::AddTargetForeignPasses(TargetDrawFrame& frame,
                                                 const RenderTargetDrawRequest& request) noexcept {
    using Added = Result<void>;
    if (frame.lane == nullptr) {
        if (!targetDrawLaneMissingReported_) {
            targetDrawLaneMissingReported_ = true;
            Log::Error(LogRenderer,
                       "Draw {Number} into a render target needs the render lane context, and the "
                       "host did not give it to RendererLaneScenes::Record",
                       request.number);
        }

        return Added::Failure(ErrorCode::WrongContext);
    }

    const RenderTargetDrawTarget& target = request.target;
    if (request.passes == nullptr || target.dimension != graphics::TextureDimension::Texture2D) {
        return Added::Failure(ErrorCode::InvalidArgument);
    }

    auto imported = ImportTargetDrawTarget(frame, target);
    if (!imported) {
        return Added::Failure(imported.Error());
    }

    RenderTargetPassReport report;
    report.owner = this;
    report.number = request.number;
    report.recorded = [](void* owner, uint64 number) noexcept {
        static_cast<RendererGpu*>(owner)->NoteTargetDrawRecorded(number);
    };
    report.failed = [](void* owner, uint64 number, ErrorCode error) noexcept {
        static_cast<RendererGpu*>(owner)->SetTargetDrawError(number, error);
    };
    return request.passes->AddPasses({.graph = *frame.graph,
                                      .device = *frame.device,
                                      .lane = *frame.lane,
                                      .target = imported.Value(),
                                      .format = target.format,
                                      .width = target.width,
                                      .height = target.height,
                                      .time = request.time,
                                      .realTime = request.realTime,
                                      .deltaTime = request.deltaTime,
                                      .realDeltaTime = request.realDeltaTime,
                                      .report = report});
}

Result<void> RendererGpu::AddTargetDrawMips(TargetDrawFrame& frame,
                                            const RenderTargetDrawRequest& request) noexcept {
    auto target = ImportTargetDrawTarget(frame, request.target);
    if (!target) {
        return Result<void>::Failure(target.Error());
    }

    return AddGenerateMipsPass(*frame.graph, *frame.device, *shaders_, *frame.cache, target.Value(),
                               DescOf(request.target),
                               request.nearestMips ? MipGenerationFilter::Nearest
                                                   : MipGenerationFilter::Average);
}

Result<void> RendererGpu::AddTargetDrawPasses(TargetDrawFrame& frame,
                                              const MeshPassParameters& parameters,
                                              Span<const GraphBufferView> bufferReads) noexcept {
    const RenderTargetDrawList packet = renderer_->TargetDraws();
    if (auto reserved =
            targetDrawResults_.TryReserve(targetDrawResults_.Size() + packet.requests.Size());
        !reserved) {
        return reserved;
    }

    uint64 blocked = targetDrawOrder_.Blocked(renderer_->LastScene(), packet);
    const Span<const RenderTargetDrawRequest> requests = packet.requests;
    RenderTargetMipRun mipRun;
    const auto addMips = [&](const RenderTargetDrawRequest* ended) noexcept {
        if (ended == nullptr) {
            return;
        }

        if (auto mips = AddTargetDrawMips(frame, *ended); !mips) {
            Log::Error(LogRenderer,
                       "The mips of a render target could not be generated after draw {Number}: "
                       "{Error}",
                       ended->number, ErrorCodeName(mips.Error()));
            SetTargetDrawError(ended->number, mips.Error());
        }
    };
    for (usize index = 0; index < requests.Size(); ++index) {
        const RenderTargetDrawRequest& request = requests[index];
        addMips(mipRun.EndBefore(request));
        Result<void> added = Result<void>::Failure(ErrorCode::NotReady);
        if (request.number <= blocked) {
            switch (request.kind) {
            case RenderTargetDrawKind::Material:
                added = AddTargetMaterialPass(frame, request, index, parameters, bufferReads);
                break;
            case RenderTargetDrawKind::Clear:
                added = AddTargetClearPasses(frame, request);
                break;
            case RenderTargetDrawKind::Copy:
                added = AddTargetCopyPass(frame, request);
                break;
            case RenderTargetDrawKind::Passes:
                added = AddTargetForeignPasses(frame, request);
                break;
            }
        }

        const ErrorCode error = added ? ErrorCode::None : added.Error();
        (void)targetDrawResults_.TryPushBack(RenderTargetDrawResult{request.number, error, false});
        if (error == ErrorCode::NotReady) {
            // 뒤 요청은 이 요청이 그려진 뒤에 그린다.
            blocked = blocked < request.number ? blocked : request.number;
        } else if (error == ErrorCode::None) {
            mipRun.NoteDrawn(request);
        }
    }

    addMips(mipRun.End());
    return Result<void>::Success();
}

// --- 결과 ---

RenderTargetDrawResult* RendererGpu::FindTargetDrawResult(uint64 number) noexcept {
    for (RenderTargetDrawResult& result : targetDrawResults_) {
        if (result.number == number) {
            return &result;
        }
    }

    return nullptr;
}

void RendererGpu::SetTargetDrawError(uint64 number, ErrorCode error) noexcept {
    if (RenderTargetDrawResult* result = FindTargetDrawResult(number); result != nullptr) {
        result->error = error;
    }
}

void RendererGpu::NoteTargetDrawRecorded(uint64 number) noexcept {
    if (RenderTargetDrawResult* result = FindTargetDrawResult(number); result != nullptr) {
        result->isRecorded = true;
    }
}

void RendererGpu::PostTargetDrawResults(RenderLane& lane, bool executed,
                                        Span<const RendererFramePacket> packets) noexcept {
    for (const RendererFramePacket& packet : packets) {
        uint64 firstNotReady = RenderTargetDrawOrder::NotBlocked;
        for (const RenderTargetDrawRequest& request : packet.targetDraws.requests) {
            const RenderTargetDrawTag tag = RenderTargetDrawTagOf(
                request.number, FindTargetDrawResult(request.number), executed);
            if (tag.error == ErrorCode::NotReady && request.number < firstNotReady) {
                firstNotReady = request.number;
            }

            auto posted = lane.PostReadbackResult(RenderBlob{}, EncodeRenderTargetDrawTag(tag));
            if (!posted) {
                // 통지는 이 오류로 간다. 받는 쪽은 그렸는지 알 수 없는 요청으로 끝낸다.
                Log::Error(LogRenderer,
                           "The result of render target draw {Number} could not be kept: {Error}",
                           request.number, ErrorCodeName(posted.Error()));
            }
        }

        targetDrawOrder_.Finish(packet.scene, packet.targetDraws, firstNotReady);
    }

    targetDrawResults_.Clear();
}

} // namespace rocks::render

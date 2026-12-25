#include <Renderer/RadiaCardPlacementGpu.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Graphics/Device.h>
#include <Platform/Atomics.h>
#include <RenderBase/PipelineStatePresets.h>
#include <RenderGraph/GraphParameterCollector.h>
#include <RenderGraph/GraphPassAccesses.h>
#include <Renderer/RadiaScene.h>
#include <Renderer/RenderView.h>
#include <Renderer/RendererGpu.h>
#include <Renderer/RendererLog.h>
#include <RendererShaders/RadiaShaderParameters.h>
#include <RendererShaders/RadiaShaderParameters.shaderparams.h>
#include <RendererShaders/RadiaShaderTypes.h>

#include "EngineComputeDispatch.h"
#include "PostPassHelpers.h"

namespace rocks::render {

namespace {

TraceScopeName RadiaCardPlacementPassName("Renderer.RadiaCardPlacement");

// 카드 하나의 정점 수다(Radia/RadiaCardPlacement.rsf의 표).
constexpr uint32 PlacementEdgeVertices = 24;
constexpr uint32 PlacementFaceVertices = 6;

// 카드 상자를 그리는 한 번이다.
struct PlacementDraw {
    bool face = false;
    graphics::CompareFunction depthCompare = graphics::CompareFunction::Greater;
    float opacity = 1.0f;
};

// 가려진 모서리는 흐리게 남기고, 앞면은 반투명으로 채운다(UE 앞면 alpha 0.25).
constexpr PlacementDraw PlacementDraws[] = {{false, graphics::CompareFunction::Less, 0.15f},
                                            {true, graphics::CompareFunction::Greater, 0.25f},
                                            {false, graphics::CompareFunction::GreaterEqual, 1.0f}};
constexpr usize PlacementDrawCount = sizeof(PlacementDraws) / sizeof(PlacementDraws[0]);

// pass 람다가 값으로 잡는 기록이다.
struct RadiaCardPlacementRecord {
    const ShaderResourceMap* resourceMap = nullptr;
    const RadiaCardPlacementParameters* parameters = nullptr;
    graphics::PipelineHandle pipelines[PlacementDrawCount];
    RadiaCardPlacementConstants constants[PlacementDrawCount];
    graphics::Viewport viewport;
    graphics::ScissorRect scissor;
    uint32 cardCount = 0;
};

graphics::PipelineBindingNames RadiaCardPlacementNames() noexcept {
    graphics::PipelineBindingNames names;
    names.bufferViews[0] = RadiaCardsName;
    names.bufferViews[1] = RadiaPlacementCardsName;
    return names;
}

void ExecuteRadiaCardPlacement(GraphPassContext& pass,
                               const RadiaCardPlacementRecord& record) noexcept {
    graphics::CommandContext& commands = pass.Commands();
    for (usize draw = 0; draw < PlacementDrawCount; ++draw) {
        commands.SetPipeline(record.pipelines[draw]);
        commands.SetViewport(record.viewport);
        commands.SetScissor(record.scissor);
        if (!pass.SetParameters(*record.resourceMap, record.parameters) ||
            !commands.SetDrawConstants(graphics::DrawConstantBytes(record.constants[draw]))) {
            Log::Error(LogRenderer, "Renderer Radia card placement could not bind its constants or "
                                    "tables; the cards are not drawn");
            return;
        }

        commands.Draw(PlacementDraws[draw].face ? PlacementFaceVertices : PlacementEdgeVertices,
                      record.cardCount);
    }
}

Result<graphics::PipelineHandle> FindPlacementPipeline(PipelineCache& cache, ShaderSet& shaders,
                                                       const RadiaCardPlacementShaders& opened,
                                                       graphics::PixelFormat depthFormat,
                                                       const PlacementDraw& draw) noexcept {
    GraphicsPipelineRequest request;
    request.set = &shaders;
    request.vertexEntry = opened.vertexEntry;
    request.pixelEntry = opened.pixel.entry;
    request.state.bindings = RadiaCardPlacementNames();
    request.state.topology = draw.face ? graphics::PrimitiveTopology::TriangleList
                                       : graphics::PrimitiveTopology::LineList;
    request.state.colorTargetCount = 1;
    request.state.colorFormats[0] = RendererSceneColorFormat;
    graphics::ColorTargetBlend blend;
    blend.enable = true;
    blend.sourceColor = graphics::BlendFactor::SourceAlpha;
    blend.destinationColor = graphics::BlendFactor::InverseSourceAlpha;
    blend.sourceAlpha = graphics::BlendFactor::Zero;
    blend.destinationAlpha = graphics::BlendFactor::One;
    blend.writeMask = graphics::ColorWriteMask::Red | graphics::ColorWriteMask::Green |
                      graphics::ColorWriteMask::Blue;
    SetBlend(request.state, blend);
    request.state.depthFormat = depthFormat;
    request.state.depthStencil.depthTest = true;
    request.state.depthStencil.depthWrite = false;
    request.state.depthStencil.depthCompare = draw.depthCompare;
    request.state.raster.cullMode = graphics::CullMode::None;
    request.state.drawConstantBytes = sizeof(RadiaCardPlacementConstants);
    auto pipeline = cache.FindOrCreate(request);
    if (!pipeline) {
        Log::Error(LogRenderer,
                   "Renderer Radia card placement pipeline could not be created: {Error}",
                   ErrorCodeName(pipeline.Error()));
    }

    return pipeline;
}

} // namespace

Result<void> OpenRadiaCardPlacement(Allocator& allocator, ShaderSet& shaders,
                                    RadiaCardPlacementShaders& out) noexcept {
    auto vertex = shaders.FindEntry(RadiaCardPlacementVertexType.hash, shader::NoVertexInputType);
    if (!vertex) {
        return Result<void>::Failure(vertex.Error());
    }

    auto pixel =
        post_pass::OpenPass(allocator, shaders, RadiaCardPlacementPixelType, 0,
                            shader::ShaderParameterLayoutOf<RadiaCardPlacementParameters>(),
                            RadiaCardPlacementNames(), vertex.Value());
    if (!pixel) {
        return Result<void>::Failure(pixel.Error());
    }

    out.vertexEntry = vertex.Value();
    out.pixel = Move(pixel.Value());
    return Result<void>::Success();
}

Result<void> SelectRadiaPlacementCards(const RadiaScene& scene,
                                       const RadiaPlacementSettings& settings,
                                       const Vec3d& cameraLocation, Array<uint32>& out) noexcept {
    out.Clear();
    const double maxDistance = static_cast<double>(settings.maxDistance);
    for (uint32 index = 0; index < scene.MeshCardsSlotCount(); ++index) {
        if (!scene.HasMeshCards(index)) {
            continue;
        }

        const Box<double>& bounds = scene.MeshCardsBounds(index);
        const Vec3d offset = cameraLocation - bounds.Center();
        const Vec3d halfExtent = bounds.HalfExtents();
        const Vec3d outside(math::Max(math::Abs(offset.x) - halfExtent.x, 0.0),
                            math::Max(math::Abs(offset.y) - halfExtent.y, 0.0),
                            math::Max(math::Abs(offset.z) - halfExtent.z, 0.0));
        if (outside.Length() > maxDistance) {
            continue;
        }

        const RadiaMeshCards& placed = scene.MeshCards(index);
        for (uint32 number = 0; number < placed.cardCount; ++number) {
            const RadiaCard& card = scene.Card(placed.firstCard + number);
            const bool chosen =
                (settings.card < 0 || card.sourceCard == static_cast<uint32>(settings.card)) &&
                (settings.direction < 0 ||
                 card.direction == static_cast<uint32>(settings.direction));
            if (!chosen) {
                continue;
            }

            if (auto pushed = out.TryPushBack(placed.firstCard + number); !pushed) {
                return pushed;
            }
        }
    }

    return Result<void>::Success();
}

Result<void> AddRadiaCardPlacementPass(RenderGraph& graph, PipelineCache& cache, ShaderSet& shaders,
                                       const RadiaCardPlacementShaders& opened,
                                       const RadiaCardPlacementInputs& inputs) noexcept {
    if (!opened.IsOpen() || inputs.radiaCards.IsNull() || inputs.sceneColor.IsNull() ||
        inputs.sceneDepth.IsNull()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (inputs.cards.IsEmpty()) {
        return Result<void>::Success();
    }

    RadiaCardPlacementRecord record;
    for (usize draw = 0; draw < PlacementDrawCount; ++draw) {
        auto pipeline =
            FindPlacementPipeline(cache, shaders, opened, inputs.depthFormat, PlacementDraws[draw]);
        if (!pipeline) {
            return Result<void>::Failure(pipeline.Error());
        }

        shader::ShaderFloat3 high;
        shader::ShaderFloat3 low;
        SplitDoubleFloat(inputs.translatedOrigin, high, low);
        record.pipelines[draw] = pipeline.Value();
        RadiaCardPlacementConstants& constants = record.constants[draw];
        constants = RadiaCardPlacementConstants{};
        constants.placementToClip = inputs.translatedWorldToClip;
        constants.placementCameraHigh =
            shader::ShaderFloat4{high.x, high.y, high.z, PlacementDraws[draw].face ? 1.0f : 0.0f};
        constants.placementCameraLow =
            shader::ShaderFloat4{low.x, low.y, low.z, PlacementDraws[draw].opacity};
    }

    graphics::BufferDesc cardDesc;
    cardDesc.size = inputs.cards.Size() * sizeof(uint32);
    cardDesc.usage = graphics::BufferUsage::ShaderRead;
    auto cards = graph.CreateBuffer(cardDesc, "RadiaPlacementCards");
    if (!cards) {
        return Result<void>::Failure(cards.Error());
    }

    if (auto uploaded = graph.UploadBuffer(cards.Value(), engine_compute::BytesOf(inputs.cards));
        !uploaded) {
        return Result<void>::Failure(uploaded.Error());
    }

    graphics::BufferViewDesc viewDesc;
    viewDesc.format = graphics::PixelFormat::R32Uint;
    auto view = graph.CreateBufferView(cards.Value(), viewDesc);
    auto* parameters = graph.AllocateParameters<RadiaCardPlacementParameters>();
    if (!view || parameters == nullptr) {
        return Result<void>::Failure(!view ? view.Error() : ErrorCode::OutOfMemory);
    }

    parameters->radiaCards.view = inputs.radiaCards;
    parameters->radiaPlacementCards.view = view.Value();

    GraphColorTarget color;
    color.texture = inputs.sceneColor;
    color.load = GraphLoadAction::Load;
    GraphDepthTarget depth;
    depth.texture = inputs.sceneDepth;
    depth.depthLoad = GraphLoadAction::Load;
    depth.stencilLoad = GraphLoadAction::Load;
    GraphPassAccesses accesses(graph);
    accesses.ColorTarget(color).DepthTarget(depth);
    if (auto collected = CollectGraphPassAccesses(
            accesses, GraphPassKind::Raster,
            shader::ShaderParameterLayoutOf<RadiaCardPlacementParameters>(), parameters,
            opened.pixel.map.Get());
        !collected) {
        return collected;
    }

    record.resourceMap = opened.pixel.map.Get();
    record.parameters = parameters;
    record.viewport = graphics::Viewport{static_cast<float>(inputs.viewRectMin.x),
                                         static_cast<float>(inputs.viewRectMin.y),
                                         static_cast<float>(inputs.renderSize.x),
                                         static_cast<float>(inputs.renderSize.y),
                                         0.0f,
                                         1.0f};
    record.scissor = graphics::ScissorRect{
        static_cast<uint32>(inputs.viewRectMin.x), static_cast<uint32>(inputs.viewRectMin.y),
        static_cast<uint32>(inputs.renderSize.x), static_cast<uint32>(inputs.renderSize.y)};
    record.cardCount = static_cast<uint32>(inputs.cards.Size());
    auto added = graph.AddPass(
        RadiaCardPlacementPassName, GraphPassKind::Raster, GraphPassFlags::None, accesses,
        [record](GraphPassContext& pass) noexcept { ExecuteRadiaCardPlacement(pass, record); });
    return added ? Result<void>::Success() : Result<void>::Failure(added.Error());
}

} // namespace rocks::render

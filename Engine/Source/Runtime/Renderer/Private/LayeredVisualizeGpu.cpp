#include <Renderer/LayeredVisualizeGpu.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Graphics/Device.h>
#include <Graphics/PipelineState.h>
#include <Platform/Atomics.h>
#include <RenderBase/EngineShaderTypes.h>
#include <RenderBase/FullscreenPass.h>
#include <RenderGraph/GraphPassAccesses.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/LayeredSurfaceTargets.h>
#include <Renderer/RenderView.h>
#include <Renderer/RendererGpu.h>
#include <Renderer/RendererLog.h>
#include <Renderer/SceneGpuFrame.h>
#include <RendererShaders/RendererShaderParameters.h>
#include <RendererShaders/RendererShaderParameters.shaderparams.h>
#include <RendererShaders/RendererShaderTypes.h>
#include <Shared/LayeredSurfaceLayout.h>
#include <Shared/LayeredVisualizeLayout.h>

#include "PostPassHelpers.h"

namespace rocks::render {

// 셰이더의 종류와 같은 값이다.
#define ROCKS_CHECK_LAYERED_VISUALIZATION(name)                                                    \
    static_assert(LayeredVisualize##name == static_cast<uint32>(LayeredVisualization::name))
ROCKS_CHECK_LAYERED_VISUALIZATION(Properties);
ROCKS_CHECK_LAYERED_VISUALIZATION(ClosureCount);
ROCKS_CHECK_LAYERED_VISUALIZATION(ByteCount);
ROCKS_CHECK_LAYERED_VISUALIZATION(StorageKind);
ROCKS_CHECK_LAYERED_VISUALIZATION(Closures);
#undef ROCKS_CHECK_LAYERED_VISUALIZATION

namespace layered_visualize {

TraceScopeName PassName("Renderer.LayeredVisualize");

bool IsPositive(IntVec2 size) noexcept {
    return size.x > 0 && size.y > 0;
}

bool IsComplete(const LayeredVisualizeInputs& inputs) noexcept {
    const bool stored =
        inputs.storage.layered
            ? !inputs.layeredSurface.IsNull() && !inputs.layeredTopLayer.IsNull()
            : !inputs.gbufferA.IsNull() && !inputs.gbufferB.IsNull() && !inputs.gbufferC.IsNull();
    return inputs.mode != LayeredVisualization::None && stored && !inputs.color.IsNull() &&
           !inputs.target.IsNull() && !inputs.font.IsNull() && IsPositive(inputs.viewRectSize) &&
           IsPositive(inputs.targetSize) && inputs.viewRectMin.x >= 0 && inputs.viewRectMin.y >= 0;
}

shader::ShaderUint4 RectOf(IntVec2 min, IntVec2 size) noexcept {
    return shader::ShaderUint4{static_cast<uint32>(min.x), static_cast<uint32>(min.y),
                               static_cast<uint32>(size.x), static_cast<uint32>(size.y)};
}

LayeredVisualizeConstants ConstantsOf(const LayeredVisualizeInputs& inputs) noexcept {
    const IntVec2 size = inputs.targetSize;
    const bool inside = inputs.probe.x >= 0 && inputs.probe.y >= 0 && inputs.probe.x < size.x &&
                        inputs.probe.y < size.y;
    const IntVec2 probe = inside ? inputs.probe : IntVec2(size.x / 2, size.y / 2);
    const LayeredVisualizeTable table = MakeLayeredVisualizeTable(size, inputs.storage.closures);
    const LayeredVisualizeLegend legend = MakeLayeredVisualizeLegend(inputs.mode, inputs.storage);
    LayeredVisualizeConstants constants{};
    constants.layeredVisualizeView = RectOf(inputs.viewRectMin, inputs.viewRectSize);
    constants.layeredVisualizeTarget =
        shader::ShaderUint4{static_cast<uint32>(size.x), static_cast<uint32>(size.y),
                            static_cast<uint32>(inputs.mode), inputs.storage.layered ? 1u : 0u};
    constants.layeredVisualizeProbe = shader::ShaderUint4{
        static_cast<uint32>(probe.x), static_cast<uint32>(probe.y), inputs.storage.bytesPerPixel,
        inputs.storage.layered && inputs.storage.staticShadow ? static_cast<uint32>(sizeof(uint32))
                                                              : 0u};
    constants.layeredVisualizeTable =
        shader::ShaderUint4{table.columns, table.blocks, legend.firstKind, legend.count};
    constants.layeredVisualizeForward = shader::ShaderFloat4{
        static_cast<float>(inputs.viewForward.x), static_cast<float>(inputs.viewForward.y),
        static_cast<float>(inputs.viewForward.z), inputs.storage.irradianceExposure};
    return constants;
}

// 읽지 않는 자리의 빈 텍스처들을 묶는다. 다층 저장이면 GBuffer 자리가, 아니면 단어 자리가 비어
// 있다.
Result<void> BindStorage(RenderGraph& graph, const LayeredVisualizeInputs& inputs,
                         LayeredVisualizeParameters& parameters) noexcept {
    const auto empty =
        post_pass::AddEmptyTexture(graph, 1, graphics::PixelFormat::RGBA8Unorm, "LayeredNoGBuffer");
    const auto emptyArray =
        post_pass::AddEmptyTexture(graph, 1, graphics::PixelFormat::RGBA8Unorm, "LayeredNoGBufferD",
                                   graphics::TextureDimension::Texture2DArray);
    if (!empty || !emptyArray) {
        return Result<void>::Failure(!empty ? empty.Error() : emptyArray.Error());
    }

    const auto orEmpty = [&](GraphTexture texture) noexcept {
        return inputs.storage.layered || texture.IsNull() ? empty.Value() : texture;
    };
    parameters.layeredVisualizeGBufferA.texture = orEmpty(inputs.gbufferA);
    parameters.layeredVisualizeGBufferB.texture = orEmpty(inputs.gbufferB);
    parameters.layeredVisualizeGBufferC.texture = orEmpty(inputs.gbufferC);
    parameters.layeredVisualizeGBufferD.texture =
        inputs.storage.layered || inputs.gbufferD.IsNull() ? emptyArray.Value() : inputs.gbufferD;
    parameters.layeredSurface.texture = inputs.layeredSurface;
    parameters.layeredTopLayer.texture = inputs.layeredTopLayer;
    if (inputs.storage.layered) {
        return Result<void>::Success();
    }

    const auto words =
        post_pass::AddEmptyTexture(graph, 1, LayeredSurfaceFormat, "LayeredNoSurface",
                                   graphics::TextureDimension::Texture2DArray);
    const auto top =
        post_pass::AddEmptyTexture(graph, 1, LayeredSurfaceFormat, "LayeredNoTopLayer");
    if (!words || !top) {
        return Result<void>::Failure(!words ? words.Error() : top.Error());
    }

    parameters.layeredSurface.texture = words.Value();
    parameters.layeredTopLayer.texture = top.Value();
    return Result<void>::Success();
}

} // namespace layered_visualize

LayeredVisualizeInputs MakeLayeredVisualizeInputs(const RenderView& view,
                                                  const RendererSceneOutput& output,
                                                  float irradianceExposure) noexcept {
    LayeredVisualizeInputs inputs;
    inputs.mode = view.layeredVisualization;
    inputs.storage.layered = !output.layeredSurface.IsNull();
    inputs.storage.irradianceExposure = irradianceExposure;
    inputs.storage.staticShadow = output.gbufferStaticShadow;
    // 구운 그림자는 두 저장 방식 모두 화소마다 단어 하나다.
    const uint32 shadowWords = output.gbufferStaticShadow ? 1u : 0u;
    if (inputs.storage.layered) {
        // 단어들에 산란 데이터와 최상층 데이터를 더한다.
        inputs.storage.bytesPerPixel =
            (output.layeredWords + LayeredScatterWords + 1u + shadowWords) *
            static_cast<uint32>(sizeof(uint32));
        inputs.storage.closures = math::Clamp(output.layeredClosureCount, 1u, LayeredMaxClosures);
    } else {
        inputs.storage.bytesPerPixel = ((output.gbufferD.IsNull() ? 3u : 4u) + shadowWords) *
                                       static_cast<uint32>(sizeof(uint32));
    }

    inputs.layeredSurface = output.layeredSurface;
    inputs.layeredTopLayer = output.layeredTopLayer;
    inputs.gbufferA = output.gbufferA;
    inputs.gbufferB = output.gbufferB;
    inputs.gbufferC = output.gbufferC;
    inputs.gbufferD = output.gbufferD;
    inputs.viewRectMin = view.viewRectMin;
    inputs.viewRectSize = view.renderSize;
    inputs.viewForward = ViewForwardOf(view);
    const IntVec2 pixel = view.layeredVisualizationPixel;
    const IntVec2 shown = view.outputSize;
    if (pixel.x >= 0 && pixel.y >= 0 && pixel.x < shown.x && pixel.y < shown.y) {
        inputs.probe = IntVec2(static_cast<int32>(int64{pixel.x} * view.renderSize.x / shown.x),
                               static_cast<int32>(int64{pixel.y} * view.renderSize.y / shown.y));
    }

    return inputs;
}

LayeredVisualizeGpu::LayeredVisualizeGpu(Allocator& allocator) noexcept : allocator_(&allocator) {
}

Result<void> LayeredVisualizeGpu::Open(ShaderSet& shaders) noexcept {
    auto present = shaders.FindEntry(LayeredVisualizePixelType.hash, shader::NoVertexInputType);
    if (!present) {
        return Result<void>::Failure(present.Error());
    }

    auto vertex = shaders.FindEntry(FullscreenTriangleVertexType.hash, shader::NoVertexInputType);
    if (!vertex) {
        return Result<void>::Failure(vertex.Error());
    }

    auto opened = post_pass::OpenPass(*allocator_, shaders, LayeredVisualizePixelType, 0,
                                      shader::ShaderParameterLayoutOf<LayeredVisualizeParameters>(),
                                      graphics::PipelineBindingNames{}, vertex.Value());
    if (!opened) {
        return Result<void>::Failure(opened.Error());
    }

    shader_ = Move(opened.Value());
    return Result<void>::Success();
}

void LayeredVisualizeGpu::Close() noexcept {
    shader_ = PostShaderPass{};
}

Result<void> LayeredVisualizeGpu::AddPass(const SceneGpuFrame& frame,
                                          const LayeredVisualizeInputs& inputs) const noexcept {
    if (!IsOpen() || !layered_visualize::IsComplete(inputs)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto request = FullscreenPipelineRequest(frame.shaders, shader_.entry, inputs.targetFormat);
    if (!request) {
        return Result<void>::Failure(request.Error());
    }

    RenderGraph& graph = frame.graph;
    auto failures = graph.Arena().TryNew<uint32>(0u);
    auto* parameters = graph.AllocateParameters<LayeredVisualizeParameters>();
    if (!failures || parameters == nullptr) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    if (auto bound = layered_visualize::BindStorage(graph, inputs, *parameters); !bound) {
        return bound;
    }

    parameters->layeredVisualizeSceneColor.texture = inputs.color;
    parameters->layeredVisualizeFont.texture = inputs.font;
    GraphPassAccesses accesses(graph);
    GraphColorTarget target;
    target.texture = inputs.target;
    target.load = GraphLoadAction::DontCare;
    accesses.ColorTarget(target);
    const ShaderResourceMap* const map = shader_.map.Get();
    if (auto collected = CollectGraphPassAccesses(
            accesses, GraphPassKind::Raster,
            shader::ShaderParameterLayoutOf<LayeredVisualizeParameters>(), parameters, map);
        !collected) {
        return collected;
    }

    GraphicsPipelineRequest pipeline = request.Value();
    pipeline.state.drawConstantBytes = sizeof(LayeredVisualizeConstants);
    const LayeredVisualizeConstants constants = layered_visualize::ConstantsOf(inputs);
    const IntVec2 size = inputs.targetSize;
    uint32* const failed = failures.Value();
    auto added = graph.AddFullscreenPass(
        layered_visualize::PassName, GraphPassFlags::None, accesses, frame.cache, pipeline,
        [map, parameters, constants, size, failed](GraphPassContext& pass) noexcept {
            graphics::CommandContext& commands = pass.Commands();
            commands.SetViewport(post_pass::RectViewport(IntVec2(0, 0), size));
            commands.SetScissor(post_pass::RectScissor(IntVec2(0, 0), size));
            if ((!pass.SetParameters(*map, parameters).IsOk() ||
                 !commands.SetDrawConstants(graphics::DrawConstantBytes(constants)).IsOk()) &&
                platform::AtomicFetchAdd(failed, 1u) == 0) {
                Log::Error(LogRenderer, "The layered surface visualization could not bind its "
                                        "resources; its image is undefined");
            }
        });
    return added ? Result<void>::Success() : Result<void>::Failure(added.Error());
}

} // namespace rocks::render

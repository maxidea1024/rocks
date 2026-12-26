#include <Renderer/LayeredRadiaSurfaceGpu.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Graphics/Device.h>
#include <Platform/Atomics.h>
#include <RenderBase/EngineShaderTypes.h>
#include <RenderBase/FullscreenPass.h>
#include <RenderGraph/GraphPassAccesses.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/RendererGpu.h>
#include <Renderer/RendererLog.h>
#include <Renderer/SceneGpuFrame.h>
#include <RendererShaders/RendererShaderParameters.h>
#include <RendererShaders/RendererShaderParameters.shaderparams.h>
#include <RendererShaders/RendererShaderTypes.h>
#include <Shared/LayeredSurfaceLayout.h>

#include "PostPassHelpers.h"

namespace rocks::render {

static_assert(LayeredClosureLimit == LayeredMaxClosures,
              "the public closure limit follows the shader layout");

namespace layered_radia_surface {

TraceScopeName PassName("Renderer.LayeredRadiaSurface");

bool IsComplete(const LayeredRadiaSurfaceInputs& inputs) noexcept {
    return !inputs.layeredSurface.IsNull() && !inputs.gbuffer.gbufferA.IsNull() &&
           !inputs.gbuffer.gbufferB.IsNull() && inputs.bufferSize.x > 0 &&
           inputs.bufferSize.y > 0 && inputs.viewRectSize.x > 0 && inputs.viewRectSize.y > 0;
}

Result<GraphTexture> CreateTarget(RenderGraph& graph, IntVec2 size, graphics::PixelFormat format,
                                  const char* name) noexcept {
    graphics::TextureDesc desc;
    desc.width = static_cast<uint32>(size.x);
    desc.height = static_cast<uint32>(size.y);
    desc.format = format;
    desc.usage = graphics::TextureUsage::RenderTarget;
    return graph.CreateTexture(desc, name);
}

} // namespace layered_radia_surface

uint32 LayeredRadiaClosureCount(uint32 visible, uint32 limit) noexcept {
    return math::Clamp(math::Min(visible, limit), 1u, LayeredMaxClosures);
}

LayeredRadiaSurfaceGpu::LayeredRadiaSurfaceGpu(Allocator& allocator) noexcept
    : allocator_(&allocator) {
}

Result<void> LayeredRadiaSurfaceGpu::Open(ShaderSet& shaders) noexcept {
    Close();
    auto vertex = shaders.FindEntry(FullscreenTriangleVertexType.hash, shader::NoVertexInputType);
    if (!vertex) {
        return Result<void>::Failure(vertex.Error());
    }

    PostShaderPass opened[2];
    for (uint32 customData = 0; customData < 2; ++customData) {
        auto present = shaders.FindEntry(LayeredRadiaSurfacePixelType.hash,
                                         shader::NoVertexInputType, customData);
        if (!present) {
            return Result<void>::Failure(present.Error());
        }

        auto pass =
            post_pass::OpenPass(*allocator_, shaders, LayeredRadiaSurfacePixelType, customData,
                                shader::ShaderParameterLayoutOf<LayeredRadiaSurfaceParameters>(),
                                graphics::PipelineBindingNames{}, vertex.Value());
        if (!pass) {
            return Result<void>::Failure(pass.Error());
        }

        opened[customData] = Move(pass.Value());
    }

    shaders_[0] = Move(opened[0]);
    shaders_[1] = Move(opened[1]);
    return Result<void>::Success();
}

void LayeredRadiaSurfaceGpu::Close() noexcept {
    shaders_[0] = PostShaderPass{};
    shaders_[1] = PostShaderPass{};
}

Result<void> LayeredRadiaSurfaceGpu::AddPasses(const SceneGpuFrame& frame,
                                               const LayeredRadiaSurfaceInputs& inputs,
                                               uint32 count,
                                               LayeredRadiaSurfaces& out) const noexcept {
    if (!IsOpen() || !layered_radia_surface::IsComplete(inputs) || count == 0 ||
        count > LayeredMaxClosures) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const bool customData = !inputs.gbuffer.gbufferD.IsNull();
    const PostShaderPass& shader = shaders_[customData ? 1 : 0];
    auto request = FullscreenPipelineRequest(frame.shaders, shader.entry, RendererGBufferAFormat);
    if (!request) {
        return Result<void>::Failure(request.Error());
    }

    GraphicsPipelineRequest pipeline = request.Value();
    pipeline.state.colorTargetCount = customData ? 3 : 2;
    pipeline.state.colorFormats[1] = RendererGBufferBFormat;
    if (customData) {
        pipeline.state.colorFormats[2] = RendererGBufferDFormat;
    }

    pipeline.state.drawConstantBytes = sizeof(LayeredRadiaSurfaceConstants);
    RenderGraph& graph = frame.graph;
    auto failures = graph.Arena().TryNew<uint32>(0u);
    auto* parameters = graph.AllocateParameters<LayeredRadiaSurfaceParameters>();
    if (!failures || parameters == nullptr) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    parameters->layeredSurface.texture = inputs.layeredSurface;
    parameters->layeredRadiaGBufferA.texture = inputs.gbuffer.gbufferA;
    parameters->layeredRadiaGBufferB.texture = inputs.gbuffer.gbufferB;
    parameters->layeredRadiaGBufferD.texture = inputs.gbuffer.gbufferD;
    const ShaderResourceMap* const map = shader.map.Get();
    uint32* const failed = failures.Value();
    const graphics::Viewport viewport =
        post_pass::RectViewport(inputs.viewRectMin, inputs.viewRectSize);
    const graphics::ScissorRect scissor =
        post_pass::RectScissor(inputs.viewRectMin, inputs.viewRectSize);
    LayeredRadiaSurfaces surfaces;
    surfaces.count = count;
    for (uint32 index = 0; index < count; ++index) {
        struct Request {
            GraphTexture* target;
            graphics::PixelFormat format;
            const char* name;
        };

        RadiaGBufferSurface& surface = surfaces.closures[index];
        const Request requests[] = {
            {&surface.gbufferA, RendererGBufferAFormat, "LayeredRadiaGBufferA"},
            {&surface.gbufferB, RendererGBufferBFormat, "LayeredRadiaGBufferB"},
            {&surface.gbufferD, RendererGBufferDFormat, "LayeredRadiaGBufferD"}};
        GraphPassAccesses accesses(graph);
        for (uint32 slot = 0; slot < pipeline.state.colorTargetCount; ++slot) {
            auto made = layered_radia_surface::CreateTarget(
                graph, inputs.bufferSize, requests[slot].format, requests[slot].name);
            if (!made) {
                return Result<void>::Failure(made.Error());
            }

            *requests[slot].target = made.Value();
            GraphColorTarget target;
            target.texture = made.Value();
            target.clear = graphics::ClearColor{0.0f, 0.0f, 0.0f, 0.0f};
            accesses.ColorTarget(target);
        }

        if (auto collected = CollectGraphPassAccesses(
                accesses, GraphPassKind::Raster,
                shader::ShaderParameterLayoutOf<LayeredRadiaSurfaceParameters>(), parameters, map);
            !collected) {
            return collected;
        }

        const LayeredRadiaSurfaceConstants constants{shader::ShaderUint4{index, 0u, 0u, 0u}};
        auto added = graph.AddFullscreenPass(
            layered_radia_surface::PassName, GraphPassFlags::None, accesses, frame.cache, pipeline,
            [map, parameters, constants, viewport, scissor,
             failed](GraphPassContext& pass) noexcept {
                graphics::CommandContext& commands = pass.Commands();
                commands.SetViewport(viewport);
                commands.SetScissor(scissor);
                if ((!pass.SetParameters(*map, parameters).IsOk() ||
                     !commands.SetDrawConstants(graphics::DrawConstantBytes(constants)).IsOk()) &&
                    platform::AtomicFetchAdd(failed, 1u) == 0) {
                    Log::Error(LogRenderer,
                               "The layered closure surface for Radia could not bind its "
                               "resources; the indirect light of layered pixels is undefined");
                }
            });
        if (!added) {
            return Result<void>::Failure(added.Error());
        }
    }

    out = surfaces;
    return Result<void>::Success();
}

} // namespace rocks::render

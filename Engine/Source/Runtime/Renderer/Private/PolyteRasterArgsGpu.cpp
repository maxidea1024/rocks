#include <Renderer/PolyteRasterArgsGpu.h>

#include <Core/Move.h>
#include <RenderBase/ComputeDispatch.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/PolyteCullGpu.h>
#include <Renderer/SceneGpuFrame.h>
#include <RendererShaders/PolyteShaderParameters.h>
#include <RendererShaders/PolyteShaderParameters.shaderparams.h>
#include <RendererShaders/PolyteShaderTypes.h>
#include <Shared/PolyteVisibilityLayout.h>

#include "EngineComputeDispatch.h"
#include "PostPassHelpers.h"
#include "RadiaLightingPasses.h"

namespace rocks::render {

namespace polyte_raster_args {

TraceScopeName PassName("Renderer.PolyteRasterArgs");

graphics::PipelineBindingNames BindingNames() noexcept {
    graphics::PipelineBindingNames names;
    names.bufferViews[0] = PolyteStateReadName;
    names.writableBuffers[0] = PolyteRasterArgumentsName;
    return names;
}

} // namespace polyte_raster_args

Result<void> PolyteRasterArgsGpu::Open(Allocator& allocator, ShaderSet& shaders) noexcept {
    auto pass = post_pass::OpenPass(allocator, shaders, PolyteRasterArgsComputeType, 0,
                                    shader::ShaderParameterLayoutOf<PolyteRasterParameters>(),
                                    polyte_raster_args::BindingNames());
    if (!pass) {
        return Result<void>::Failure(pass.Error());
    }

    pass_ = Move(pass.Value());
    return Result<void>::Success();
}

Result<GraphBuffer>
PolyteRasterArgsGpu::AddArguments(const SceneGpuFrame& frame,
                                  const PolyteCullOutput& culled) const noexcept {
    using Out = Result<GraphBuffer>;
    if (!IsOpen() || culled.IsEmpty()) {
        return Out::Failure(ErrorCode::InvalidArgument);
    }

    RenderGraph& graph = frame.graph;
    auto arguments = radia_lighting::CreateRawBuffer(
        graph, polyte_layout::PolyteRasterArgumentWords, "PolyteRasterArguments", true);
    auto* parameters = graph.AllocateParameters<PolyteRasterParameters>();
    if (!arguments || parameters == nullptr) {
        return Out::Failure(!arguments ? arguments.Error() : ErrorCode::OutOfMemory);
    }

    radia_lighting::GraphViews views(graph);
    parameters->polyteStateRead.view = views.Read(culled.state);
    parameters->polyteRasterArguments.view = views.Write(arguments.Value());
    if (auto made = views.Status(); !made) {
        return Out::Failure(made.Error());
    }

    const auto added = engine_compute::AddDispatch(
        graph, frame.cache, frame.shaders, pass_.entry, *pass_.map,
        polyte_raster_args::BindingNames(), parameters, engine_compute::NoConstants{},
        GraphTextureView{}, ComputeGroupCount{1, 1, 1}, polyte_raster_args::PassName);
    return added ? Out::Success(arguments.Value()) : Out::Failure(added.Error());
}

} // namespace rocks::render

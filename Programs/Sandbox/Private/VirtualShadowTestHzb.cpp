#include "VirtualShadowTestHzb.h"

#if SANDBOX_POLYTE_BUILD
#include "SandboxShaders.h"

#include <RenderGraph/GraphPassAccesses.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/InstanceCullingGpu.h>

namespace sandbox {

using namespace rocks;

namespace virtual_shadow_test_hzb {

TraceScopeName MarkPassName("SelfTest.VirtualShadowHzbMarks");

// 셰이더의 그룹 크기다.
constexpr uint32 GroupSize = 64;

} // namespace virtual_shadow_test_hzb

bool VirtualShadowTestHzb::AddMarks(const render::SceneGpuFrame& frame,
                                    const render::VirtualShadowPageBuffers& pages,
                                    uint32 poolPages) noexcept {
    using namespace virtual_shadow_test_hzb;
    if (pipeline_.IsNull()) {
        graphics::ComputePipelineDesc desc;
        desc.bindings.bufferViews[0] = "Maps";
        desc.bindings.bufferViews[1] = "Run";
        desc.bindings.writableBuffers[0] = "Records";
        auto made =
            shaders::CreateComputePipeline(frame.device, shaders::VirtualShadowHzbMarkCS, desc);
        if (!test_.Check(made.IsOk(), "the occlusion mark pipeline is created")) {
            return false;
        }

        pipeline_ = made.Value();
    }

    render::RenderGraph& graph = frame.graph;
    const shader::ShaderFloat4 run{static_cast<float>(test_.frame), 0.0f, 0.0f, 0.0f};
    graphics::BufferViewDesc rawWrite;
    rawWrite.kind = graphics::BufferViewKind::Raw;
    rawWrite.access = graphics::ViewAccess::ReadWrite;
    auto values = render::UploadFloat4Buffer(graph, Span<const shader::ShaderFloat4>(&run, 1),
                                             "SelfTestHzbRun");
    auto records = graph.CreateBufferView(pages.records, rawWrite);
    if (!test_.Check(values && records, "the occlusion mark buffers are made")) {
        return false;
    }

    const render::GraphBufferView mapsView = pages.maps;
    const render::GraphBufferView valuesView = values.Value();
    const render::GraphBufferView recordsView = records.Value();
    const graphics::PipelineHandle pipeline = pipeline_;
    render::GraphPassAccesses accesses(graph);
    accesses.BufferView(mapsView, graphics::ResourceAccess::SrvCompute)
        .BufferView(valuesView, graphics::ResourceAccess::SrvCompute)
        .BufferView(recordsView, graphics::ResourceAccess::UavCompute);
    auto added =
        graph.AddPass(MarkPassName, render::GraphPassKind::Compute, render::GraphPassFlags::None,
                      accesses, [=](render::GraphPassContext& pass) noexcept {
                          graphics::CommandContext& commands = pass.Commands();
                          commands.SetPipeline(pipeline);
                          commands.SetBufferView(0, pass.View(mapsView));
                          commands.SetBufferView(1, pass.View(valuesView));
                          commands.SetWritableBufferView(0, pass.View(recordsView));
                          commands.Dispatch((poolPages + GroupSize - 1) / GroupSize, 1);
                      });
    return test_.Check(added.IsOk(), "the occlusion marks are recorded");
}

void VirtualShadowTestHzb::Close() noexcept {
    if (!pipeline_.IsNull()) {
        renderer_.Device().Retire(pipeline_);
        pipeline_ = graphics::PipelineHandle{};
    }
}

} // namespace sandbox
#endif

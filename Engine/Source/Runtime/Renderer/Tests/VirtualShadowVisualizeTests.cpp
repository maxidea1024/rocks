#include "../../RenderGraph/Tests/GraphTestSupport.h"
#include "../../RenderBase/Tests/CapturedLogs.h"
#include "VirtualShadowGpuBench.h"
#include "VirtualShadowRendererBench.h"

#include <Core/Containers/Span.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/StringView.h>
#include <Platform/Memory.h>
#include <RenderBase/ShaderParameters.h>
#include <RenderBase/SharedConstantBindings.h>
#include <RenderData/RenderLightDesc.h>
#include <RenderData/ViewDesc.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/PathTracing.h>
#include <Renderer/PostCanvasText.h>
#include <Renderer/PostChainGpu.h>
#include <Renderer/RenderView.h>
#include <Renderer/RendererGpu.h>
#include <Renderer/RendererVirtualShadows.h>
#include <Renderer/VirtualShadowMapList.h>
#include <Renderer/VirtualShadowVisualizeGpu.h>
#include <Renderer/VirtualShadowVisualizeLabels.h>
#include <RendererShaders/RendererShaderParameters.h>
#include <RendererShaders/RendererShaderParameters.shaderparams.h>
#include <RendererShaders/VirtualShadowShaderParameters.h>
#include <TestSupport/Test.h>

// 가상 그림자 시각화 시험이다(Docs/Design/VirtualShadows 13.6절): 글자, 사슬의 차례, 화면 설정,
// 광원 통계, pass가 받는 값. 그림의 값은 Sandbox의 자기 시험이 실제 장치에서 본다.

using namespace rocks;

namespace virtual_shadow_visualize_tests_file {

using render::VirtualShadowVisualization;

bool HasLine(const render::PostCanvasText& canvas, StringView text) noexcept {
    for (const render::PostCanvasLine& line : canvas.Lines()) {
        const Span<const uint8> chars = canvas.Chars().Slice(line.first, line.count);
        if (StringView(reinterpret_cast<const char*>(chars.Data()), chars.Size()) == text) {
            return true;
        }
    }

    return false;
}

TEST(VirtualShadowVisualize_Labels) {
    render::VirtualShadowVisualizationLabels labels;
    labels.pages.poolPages = 8192;
    labels.pages.usedPages = 1234;
    labels.pages.newPages = 56;
    labels.pages.initializedPages = 78;
    labels.pages.failedRequests = 9;
    labels.pages.poolBias = 0.25f;
    labels.lights = {12, 3, 4, 2};
    {
        render::PostCanvasText canvas;
        CHECK(render::AddVirtualShadowVisualizationLabels(canvas, labels) == 0);
        CHECK(canvas.Lines().IsEmpty());
    }

    constexpr uint32 LineCounts[] = {0, 7, 9};
    constexpr const char* Titles[] = {"", "Virtual Shadow Detail", "Virtual Shadow Cache"};
    for (uint32 mode = 1; mode <= render::LastVirtualShadowVisualization; ++mode) {
        render::PostCanvasText canvas;
        labels.mode = static_cast<VirtualShadowVisualization>(mode);
        const uint32 added = render::AddVirtualShadowVisualizationLabels(canvas, labels);
        CHECK(added == LineCounts[mode] && canvas.Lines().Size() == added && !canvas.Dropped());
        CHECK(HasLine(canvas, Titles[mode]));
        CHECK(
            HasLine(canvas, "Pages 1234 of 8192: new 56, cleared or copied 78, without a page 9"));
        CHECK(HasLine(canvas, "Resolution bias for a full pool 0.25"));
        CHECK(HasLine(canvas, "Lights 12: coarser for the table limit 3, small 4 (2 wait for a "
                              "redraw)"));
    }
}

// Polyte 뒤, 나머지 가시화 앞이다.
TEST(VirtualShadowVisualize_StageOrder) {
    using Stage = render::PostChainStage;
    CHECK(render::PostChainLastStage({.visualizePolyte = true, .visualizeVirtualShadow = true}) ==
          Stage::VisualizeVirtualShadow);
    CHECK(render::PostChainLastStage({.visualizeVirtualShadow = true, .visualizeLayers = true}) ==
          Stage::VisualizeLayers);
    CHECK(render::PostChainLastStage({.visualizeVirtualShadow = true, .upscale = true}) ==
          Stage::Upscale);
    CHECK(Stage::VisualizePolyte < Stage::VisualizeVirtualShadow &&
          Stage::VisualizeVirtualShadow < Stage::VisualizeLayers);
}

TEST(VirtualShadowVisualize_ViewCopiesMode) {
    render::ViewDesc desc;
    desc.id = render::ViewId{SlotHandle{0, 1}};
    desc.nearPlane = 10.0;
    desc.renderSize = IntVec2(64, 64);
    desc.bufferSize = desc.renderSize;
    desc.outputSize = desc.renderSize;
    desc.virtualShadowVisualization = VirtualShadowVisualization::Cache;
    auto view = render::MakeRenderView(desc);
    REQUIRE(view);
    CHECK(view.Value().virtualShadowVisualization == VirtualShadowVisualization::Cache);
    // 경로 추적 화면에는 그림자 맵이 없다.
    CHECK(render::PathTracingViewOf(desc, render::PathTracingSystemSettings{})
              .virtualShadowVisualization == VirtualShadowVisualization::None);

    desc.virtualShadowVisualization =
        static_cast<VirtualShadowVisualization>(render::LastVirtualShadowVisualization + 1);
    CHECK(render::ValidateViewDesc(desc) != nullptr);
}

// 해는 화면마다, 지역 광원은 하나씩 센다. 화면에서 아주 작은 광원을 따로 센다.
TEST(VirtualShadowVisualize_LightStats) {
    using namespace virtual_shadow_renderer_bench;
    SystemAllocator allocator;
    Bench bench(allocator);
    REQUIRE(bench.surface.ready && bench.Start() && bench.Frame());
    const render::RendererVirtualShadows& shadows = bench.Virtual();
    REQUIRE(shadows.Maps() != nullptr);
    const render::VirtualShadowLightStats stats = shadows.LightStats();
    CHECK(stats.lights == LightCount);
    CHECK((stats == render::VirtualShadowLightStats{LightCount, 0, 0, 0}));

    // 표의 상한(48 MiB)을 넘을 만큼 더하면 맵을 성기게 한 광원을 센다.
    constexpr uint32 AddedLamps = 130;
    render::RenderLightAdd lamps[AddedLamps];
    for (uint32 index = 0; index < AddedLamps; ++index) {
        lamps[index] = {render::RenderLightId{SlotHandle{LightCount + index, 1}},
                        Local(render::RenderLightKind::Point, 1500.0)};
    }

    render::SceneChangeList crowd;
    crowd.lightAdds = lamps;
    REQUIRE(bench.Frame(crowd) && shadows.Maps() != nullptr);
    CHECK(shadows.LightStats().lights == LightCount + AddedLamps);
    CHECK(shadows.LightStats().loweredLights != 0 &&
          shadows.LightStats().loweredLights == shadows.Maps()->LoweredLights());

    REQUIRE(bench.renderer.RemoveScene(Scene));
    CHECK(shadows.LightStats() == render::VirtualShadowLightStats{});
}

} // namespace virtual_shadow_visualize_tests_file

namespace rocks::render::renderer_gpu_virtual_shadow_tests {

constexpr StringView VisualizePass = "Renderer.VirtualShadowVisualize";

// pass는 종류와 결과의 크기를 셰이더에 준다. 입력이 모자라면 그래프에 아무것도 더하지 않는다.
TEST(VirtualShadowVisualize_PassPassesTheModeAndTheSize) {
    HeapBench heap;
    REQUIRE(heap.bench.Get() != nullptr);
    Bench& bench = *heap.bench;
    REQUIRE(bench.opened && bench.Start());
    Allocator& allocator = bench.graphs.allocator;
    ConstantBlock viewConstants(allocator, shader::ShaderParameterLayoutOf<ViewConstants>(),
                                ConstantBlockLifetime::PerFrame);
    REQUIRE(viewConstants.Initialize());
    REQUIRE(viewConstants.SetStruct(bench.renderer.Views()[0].constants));
    REQUIRE(viewConstants.Commit(bench.graphs.device));
    SharedConstantBindings bindings(bench.slots);
    REQUIRE(bindings.Bind("View", &viewConstants));
    bench.graphs.device.KeepDrawInputs(true);
    RenderGraph graph(bench.graphs.Next());
    const uint8 zeros[64] = {};
    const auto texture = [&](graphics::PixelFormat format, const char* name) noexcept {
        graphics::TextureDesc desc;
        desc.width = 4;
        desc.height = 4;
        desc.format = format;
        desc.usage = graphics::TextureUsage::Sampled;
        auto made = graph.CreateTexture(desc, name);
        return made && graph.UploadTexture(made.Value(), 0, zeros) ? made.Value() : GraphTexture{};
    };
    const auto buffer = [&](graphics::PixelFormat format, const char* name) noexcept {
        const bool raw = format == graphics::PixelFormat::Unknown;
        graphics::BufferDesc desc;
        desc.size = sizeof(zeros);
        desc.usage = raw ? graphics::BufferUsage::ShaderRead | graphics::BufferUsage::Raw
                         : graphics::BufferUsage::ShaderRead;
        auto made = graph.CreateBuffer(desc, name);
        if (!made || !graph.UploadBuffer(made.Value(), zeros)) {
            return GraphBufferView{};
        }

        graphics::BufferViewDesc view;
        if (raw) {
            view.kind = graphics::BufferViewKind::Raw;
        } else {
            view.format = format;
        }

        auto readable = graph.CreateBufferView(made.Value(), view);
        return readable ? readable.Value() : GraphBufferView{};
    };
    VirtualShadowVisualizeInputs inputs;
    inputs.mode = VirtualShadowVisualization::Cache;
    inputs.reads.pages = buffer(graphics::PixelFormat::Unknown, "Pages");
    inputs.reads.pool = texture(graphics::PixelFormat::R32Uint, "Pool");
    inputs.records = buffer(graphics::PixelFormat::Unknown, "Records");
    inputs.bindings = &bindings;
    inputs.lightData = buffer(graphics::PixelFormat::RGBA32Float, "Lights");
    inputs.lightGrid = buffer(graphics::PixelFormat::R32Uint, "Grid");
    inputs.depth = texture(graphics::PixelFormat::R32Float, "Depth");
    inputs.gbufferA = texture(RendererGBufferAFormat, "GBufferA");
    inputs.gbufferB = texture(RendererGBufferBFormat, "GBufferB");
    inputs.targetSize = IntVec2(33, 17);

    VirtualShadowVisualizeShaders opened;
    const auto add = [&]() noexcept {
        return AddVirtualShadowVisualizePass(graph, bench.cache, bench.shaders.set, opened, inputs);
    };
    const uint32 before = graph.PassCount();
    // 열지 않았다.
    CHECK(!add() && add().Error() == ErrorCode::InvalidArgument);
    REQUIRE(OpenVirtualShadowVisualize(allocator, bench.shaders.set, bench.slots, opened));
    REQUIRE(opened.IsOpen());
    VirtualShadowVisualizeInputs whole = inputs;
    inputs.mode = VirtualShadowVisualization::None;
    CHECK(!add());
    inputs = whole;
    inputs.records = GraphBufferView{};
    CHECK(!add());
    inputs = whole;
    inputs.gbufferA = GraphTexture{};
    CHECK(!add());
    inputs = whole;
    inputs.targetSize.y = 0;
    CHECK(!add());
    inputs = whole;
    CHECK(graph.PassCount() == before);

    const auto made = add();
    REQUIRE(made);
    REQUIRE(graph.PassCount() == before + 1);
    CHECK(StringView(graph.PassName(GraphPass{before})) == VisualizePass);
    TraceScopeName readName("ReadVirtualShadowColors");
    GraphPassAccesses reads(graph);
    reads.Texture(made.Value(), graphics::ResourceAccess::SrvCompute);
    REQUIRE(graph.AddPass(readName, GraphPassKind::Compute, GraphPassFlags::HasSideEffects, reads,
                          [](GraphPassContext&) noexcept {}));
    const usize first = bench.graphs.device.DispatchInputs().Size();
    CHECK(graph.Execute());
    const auto dispatches = bench.graphs.device.DispatchInputs();
    REQUIRE(dispatches.Size() == first + 1);
    VirtualShadowVisualizeConstants constants;
    REQUIRE(dispatches[first].constantBytes == sizeof(constants));
    platform::MemoryCopy(&constants, dispatches[first].constants, sizeof(constants));
    CHECK(constants.virtualShadowVisualize.x ==
          static_cast<uint32>(VirtualShadowVisualization::Cache));
    CHECK(constants.virtualShadowVisualize.z == 33 && constants.virtualShadowVisualize.w == 17);
    viewConstants.Release(bench.graphs.device);
}

} // namespace rocks::render::renderer_gpu_virtual_shadow_tests

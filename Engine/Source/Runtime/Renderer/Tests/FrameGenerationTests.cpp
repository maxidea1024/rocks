#include "../../RenderBase/Tests/RegistryShaderSet.h"
#include "../../RenderGraph/Tests/GraphTestSupport.h"

#include <Base/InitializerList.h>
#include <Config/ConfigContext.h>
#include <Config/Tests/ConfigTestSupport.h>
#include <Core/Math/MathUtility.h>
#include <Core/Text/StringView.h>
#include <Platform/PlatformMath.h>
#include <RenderBase/PipelineCache.h>
#include <RenderData/ViewDisplayOutput.h>
#include <Renderer/FrameGeneration.h>
#include <Renderer/OpticalFlow.h>
#include <Renderer/Renderer.h>
#include <Renderer/RendererGpu.h>
#include <Renderer/RendererSettings.h>
#include <RendererShaders/RendererShaderTypes.h>
#include <ShaderCore/ShaderFormatTypes.h>
#include <ShaderCore/ShaderTypeRegistry.h>
#include <TestSupport/Test.h>

// 창의 프레임 생성 시험이다(Docs/Design/Renderer 57.7절 FG4): 건너뛰는 이유의 표와 차례, 밝기
// 범위, 지원하지 않는 이유, 이어지는 실패, view 고르기, 설정. 생성한 그림은 Sandbox
// FrameGenerationSelfTest가 본다.
using namespace rocks;

namespace frame_generation_tests_file {

using graphics::SwapChainPresentMode;
using render::FrameGenerationFacts;
using render::FrameGenerationMethod;
using render::FrameGenerationSkipReason;
using render::FrameGenerationSupport;

constexpr IntVec2 Window(640, 360);

FrameGenerationFacts GoodFacts() noexcept {
    FrameGenerationFacts facts;
    facts.enabled = true;
    facts.displayedViews = 1;
    facts.supportedView = true;
    facts.windowSize = Window;
    facts.renderSize = Window;
    return facts;
}

graphics::DeviceCaps GoodCaps() noexcept {
    graphics::DeviceCaps caps;
    caps.features.pacedPresent = true;
    caps.features.computeShaders = true;
    caps.features.storageImageExtendedFormats = true;
    caps.features.textureViewRanges = true;
    return caps;
}

render::FrameGenerationSettings FsrSettings() noexcept {
    render::FrameGenerationSettings settings;
    settings.method = FrameGenerationMethod::Fsr;
    return settings;
}

TEST(FrameGeneration_SkipReasons) {
    CHECK(render::EvaluateFrameGeneration(GoodFacts()) == FrameGenerationSkipReason::None);

    FrameGenerationFacts facts = GoodFacts();
    facts.enabled = false;
    CHECK(render::EvaluateFrameGeneration(facts) == FrameGenerationSkipReason::Disabled);
    facts = GoodFacts();
    facts.displayedViews = 0;
    CHECK(render::EvaluateFrameGeneration(facts) == FrameGenerationSkipReason::NoScene);
    facts.displayedViews = 2;
    CHECK(render::EvaluateFrameGeneration(facts) == FrameGenerationSkipReason::MultipleViews);
    facts = GoodFacts();
    facts.supportedView = false;
    CHECK(render::EvaluateFrameGeneration(facts) == FrameGenerationSkipReason::UnsupportedView);
    facts = GoodFacts();
    facts.historyReset = true;
    CHECK(render::EvaluateFrameGeneration(facts) == FrameGenerationSkipReason::HistoryReset);
}

// 창은 optical flow의, 렌더 크기는 보간의 최소 크기까지 받는다.
TEST(FrameGeneration_SizeLimits) {
    constexpr int32 WindowMinimum = render::OpticalFlowMinimumSize;
    constexpr int32 ViewMinimum = render::FrameInterpolationMinimumRenderSize;
    FrameGenerationFacts facts = GoodFacts();
    facts.windowSize = IntVec2(WindowMinimum, WindowMinimum);
    facts.renderSize = IntVec2(ViewMinimum, ViewMinimum);
    CHECK(render::EvaluateFrameGeneration(facts) == FrameGenerationSkipReason::None);
    for (const IntVec2& window :
         {IntVec2(WindowMinimum - 1, WindowMinimum), IntVec2(WindowMinimum, WindowMinimum - 1)}) {
        facts.windowSize = window;
        CHECK(render::EvaluateFrameGeneration(facts) == FrameGenerationSkipReason::TooSmall);
    }

    facts.windowSize = Window;
    for (const IntVec2& view :
         {IntVec2(ViewMinimum - 1, ViewMinimum), IntVec2(ViewMinimum, ViewMinimum - 1)}) {
        facts.renderSize = view;
        CHECK(render::EvaluateFrameGeneration(facts) == FrameGenerationSkipReason::TooSmall);
    }
}

// 이유가 겹치면 표의 위에 있는 것이다. 모두 틀린 사실에서 위의 것부터 하나씩 고친다.
TEST(FrameGeneration_SkipReasonOrder) {
    FrameGenerationFacts facts;
    facts.historyReset = true;
    CHECK(render::EvaluateFrameGeneration(facts) == FrameGenerationSkipReason::Disabled);
    facts.enabled = true;
    CHECK(render::EvaluateFrameGeneration(facts) == FrameGenerationSkipReason::NoScene);
    facts.displayedViews = 3;
    CHECK(render::EvaluateFrameGeneration(facts) == FrameGenerationSkipReason::MultipleViews);
    facts.displayedViews = 1;
    CHECK(render::EvaluateFrameGeneration(facts) == FrameGenerationSkipReason::UnsupportedView);
    facts.supportedView = true;
    CHECK(render::EvaluateFrameGeneration(facts) == FrameGenerationSkipReason::TooSmall);
    facts.windowSize = Window;
    facts.renderSize = Window;
    CHECK(render::EvaluateFrameGeneration(facts) == FrameGenerationSkipReason::HistoryReset);
    facts.historyReset = false;
    CHECK(render::EvaluateFrameGeneration(facts) == FrameGenerationSkipReason::None);
}

TEST(FrameGeneration_Names) {
    constexpr uint32 Count = static_cast<uint32>(FrameGenerationSkipReason::Count);
    const StringView unknown("Unknown");
    for (uint32 index = 0; index < Count; ++index) {
        const StringView name(
            render::FrameGenerationSkipReasonName(static_cast<FrameGenerationSkipReason>(index)));
        CHECK(name != unknown);
        for (uint32 other = 0; other < index; ++other) {
            CHECK(name != StringView(render::FrameGenerationSkipReasonName(
                              static_cast<FrameGenerationSkipReason>(other))));
        }
    }

    CHECK(StringView(render::FrameGenerationSkipReasonName(FrameGenerationSkipReason::Count)) ==
          unknown);
    CHECK(StringView(render::FrameGenerationSupportName(FrameGenerationSupport::MissingShaders)) ==
          StringView("MissingShaders"));
}

// 최대값은 화면 최대 휘도가 장면 층에서 갖는 값(paper white의 배수)에 80 nit를 곱한 것이다.
TEST(FrameGeneration_Luminance) {
    constexpr float Tolerance = 1.0e-3f;
    const auto isNear = [](Vec2 value, float maximum) noexcept {
        return value.x == 0.0f && math::Abs(value.y - maximum) < Tolerance;
    };
    CHECK(isNear(render::FrameGenerationLuminance(1000.0f, 80.0f), 1000.0f));
    CHECK(isNear(render::FrameGenerationLuminance(1000.0f, 200.0f), 400.0f));
    CHECK(isNear(render::FrameGenerationLuminance(600.0f, 100.0f), 480.0f));

    const float nan = platform::PlatformMath::QuietNaN<float>();
    for (const float unknown : {0.0f, -5.0f, nan}) {
        CHECK(isNear(render::FrameGenerationLuminance(unknown, 80.0f), 1000.0f));
        const float paperWhite = render::ViewDisplayOutput{}.paperWhiteNits;
        CHECK(isNear(render::FrameGenerationLuminance(1000.0f, unknown),
                     1000.0f * 80.0f / paperWhite));
    }
}

// 렌더러 셰이더가 모두 있는 집합과 빈 집합을 가진 기록 장치다.
struct GenerationBench {
    render::testing::GraphBench graphs;
    shader::ShaderTypeRegistry registry{graphs.allocator};
    bool registered = registry.Register(render::RendererShaderTypes()) &&
                      registry.RegisterVertexInputTypes(render::RendererVertexInputTypes()) &&
                      registry.Freeze();
    // 보간 셰이더는 모두 compute다.
    render::testing::RegistryShaderSet shaders{graphs.allocator, graphs.device, registry, nullptr,
                                               shader::ShaderFeatureCompute};
    render::ShaderSet closed{EmptyDesc(graphs.allocator)};
    render::PipelineCache cache{graphs.allocator, graphs.device};
    render::FrameGeneration generation{graphs.allocator};

    static render::ShaderSetDesc EmptyDesc(Allocator& allocator) noexcept {
        render::ShaderSetDesc desc;
        desc.allocator = &allocator;
        return desc;
    }

    bool IsReady() const noexcept {
        return registered && shaders.ready;
    }
};

TEST(FrameGeneration_Support) {
    GenerationBench bench;
    REQUIRE(bench.IsReady());
    const render::ShaderSet& set = bench.shaders.set;
    graphics::DeviceCaps caps = GoodCaps();
    CHECK(render::FrameGeneration::QueryCaps(caps, set) == FrameGenerationSupport::Supported);
    CHECK(render::FrameGeneration::QueryCaps(caps, bench.closed) ==
          FrameGenerationSupport::MissingShaders);
    // 장치 조건이 셰이더보다, 표시 queue가 장치 조건보다 먼저다.
    caps.features.textureViewRanges = false;
    CHECK(render::FrameGeneration::QueryCaps(caps, bench.closed) ==
          FrameGenerationSupport::UnsupportedDevice);
    caps.features.pacedPresent = false;
    CHECK(render::FrameGeneration::QueryCaps(caps, bench.closed) ==
          FrameGenerationSupport::NoPresentQueue);
}

TEST(FrameGeneration_SelectPresentMode) {
    GenerationBench bench;
    REQUIRE(bench.IsReady());
    const render::ShaderSet& set = bench.shaders.set;
    render::FrameGeneration& generation = bench.generation;
    const graphics::DeviceCaps caps = GoodCaps();
    CHECK(generation.SelectPresentMode(caps, set, {}) == SwapChainPresentMode::Direct);
    CHECK(generation.SelectPresentMode(caps, set, FsrSettings()) == SwapChainPresentMode::Paced);
    CHECK(generation.SelectPresentMode(graphics::DeviceCaps{}, set, FsrSettings()) ==
          SwapChainPresentMode::Direct);
    CHECK(generation.SelectPresentMode(caps, bench.closed, FsrSettings()) ==
          SwapChainPresentMode::Direct);
    // 쓸 수 없던 까닭이 사라지면 다시 쓴다.
    CHECK(generation.SelectPresentMode(caps, set, FsrSettings()) == SwapChainPresentMode::Paced);
}

// 장면 하나를 그린 창의 입력이다. 텍스처는 그래프마다 새로 선언한다.
struct WindowFrame {
    explicit WindowFrame(Allocator& allocator) noexcept : view(allocator), other(allocator) {
        view.view.id.slot = SlotHandle{3, 1};
        view.view.outputSize = Window;
        view.view.renderSize = Window;
        view.view.nearPlane = 10.0;
        view.historyReset = false;
        other.view = view.view;
        other.view.id.slot = SlotHandle{4, 1};
        other.historyReset = false;
        outputs[0].view = view.view.id;
        outputs[0].displayed = true;
        outputs[1].view = other.view.id;
    }

    bool MakeTextures(render::RenderGraph& graph) noexcept {
        graphics::TextureDesc desc;
        desc.width = static_cast<uint32>(Window.x);
        desc.height = static_cast<uint32>(Window.y);
        desc.format = graphics::PixelFormat::RGBA8UnormSrgb;
        desc.usage = graphics::TextureUsage::RenderTarget;
        auto color = graph.CreateTexture(desc, "FrameGenerationTestLayer");
        auto depth = graph.CreateTexture(desc, "FrameGenerationTestDepth");
        if (!color || !depth) {
            return false;
        }

        sceneLayer = color.Value();
        outputs[0].depth = depth.Value();
        outputs[1].depth = depth.Value();
        return true;
    }

    render::FrameGenerationInputs Inputs(render::ShaderSet& set) const noexcept {
        render::FrameGenerationInputs inputs;
        inputs.settings = FsrSettings();
        inputs.presentMode = SwapChainPresentMode::Paced;
        inputs.sceneLayer = sceneLayer;
        inputs.sceneLayerFormat = graphics::PixelFormat::RGBA8UnormSrgb;
        inputs.windowSize = Window;
        inputs.sceneOutputs = Span<const render::RendererSceneOutput>(outputs, 2);
        inputs.views = Span<const render::RenderViewResult>(&view, 1);
        inputs.engineShaders = &set;
        return inputs;
    }

    render::GraphTexture sceneLayer;
    render::RenderViewResult view;
    render::RenderViewResult other;
    render::RendererSceneOutput outputs[2] = {};
};

// 생성하지 않는 프레임은 성공이고, 결과와 통계가 이유를 알린다.
TEST(FrameGeneration_ReportsSkippedFrames) {
    GenerationBench bench;
    REQUIRE(bench.IsReady());
    render::RenderGraph graph(bench.graphs.Next());
    WindowFrame frame(bench.graphs.allocator);
    REQUIRE(frame.MakeTextures(graph));
    render::FrameGeneration& generation = bench.generation;
    const auto reasonOf = [&](const render::FrameGenerationInputs& inputs) noexcept {
        auto result = generation.AddPasses(graph, bench.cache, inputs);
        return result && result.Value().color.IsNull() ? result.Value().reason
                                                       : FrameGenerationSkipReason::Count;
    };

    const render::FrameGenerationInputs valid = frame.Inputs(bench.shaders.set);
    render::FrameGenerationInputs inputs = valid;
    inputs.settings.method = FrameGenerationMethod::None;
    CHECK(reasonOf(inputs) == FrameGenerationSkipReason::Disabled);
    inputs = valid;
    inputs.presentMode = SwapChainPresentMode::Direct;
    CHECK(reasonOf(inputs) == FrameGenerationSkipReason::Disabled);
    inputs = valid;
    inputs.sceneOutputs = {};
    CHECK(reasonOf(inputs) == FrameGenerationSkipReason::NoScene);
    // 표시하지 않은 view(장면 capture)는 세지 않는다.
    frame.outputs[0].displayed = false;
    CHECK(reasonOf(valid) == FrameGenerationSkipReason::NoScene);
    frame.outputs[0].displayed = true;
    frame.outputs[1].displayed = true;
    CHECK(reasonOf(valid) == FrameGenerationSkipReason::MultipleViews);
    frame.outputs[1].displayed = false;

    // 받지 않는 view다: 직교 투영, 깊이 없음, 창 밖의 사각형, view 결과 없음.
    frame.view.view.projection = render::ViewProjection::Orthographic;
    CHECK(reasonOf(valid) == FrameGenerationSkipReason::UnsupportedView);
    frame.view.view.projection = render::ViewProjection::Perspective;
    const render::GraphTexture depth = frame.outputs[0].depth;
    frame.outputs[0].depth = {};
    CHECK(reasonOf(valid) == FrameGenerationSkipReason::UnsupportedView);
    frame.outputs[0].depth = depth;
    frame.view.view.outputRectMin = IntVec2(1, 0);
    CHECK(reasonOf(valid) == FrameGenerationSkipReason::UnsupportedView);
    frame.view.view.outputRectMin = IntVec2(0, 0);
    inputs = valid;
    inputs.views = Span<const render::RenderViewResult>(&frame.other, 1);
    CHECK(reasonOf(inputs) == FrameGenerationSkipReason::UnsupportedView);
    // 같은 id의 반사 capture face는 창의 view가 아니다.
    frame.view.reflectionCapture = true;
    CHECK(reasonOf(valid) == FrameGenerationSkipReason::UnsupportedView);
    frame.view.reflectionCapture = false;
    frame.view.view.renderSize = IntVec2(4, 4);
    CHECK(reasonOf(valid) == FrameGenerationSkipReason::TooSmall);

    const render::FrameGenerationStatistics& statistics = generation.Statistics();
    const auto skipped = [&](FrameGenerationSkipReason reason) noexcept {
        return statistics.skipped[static_cast<usize>(reason)];
    };
    CHECK(statistics.generated == 0);
    CHECK(skipped(FrameGenerationSkipReason::Disabled) == 0);
    CHECK(skipped(FrameGenerationSkipReason::NoScene) == 2);
    CHECK(skipped(FrameGenerationSkipReason::MultipleViews) == 1);
    CHECK(skipped(FrameGenerationSkipReason::UnsupportedView) == 5);
    CHECK(skipped(FrameGenerationSkipReason::TooSmall) == 1);
    generation.Close();
}

// 이어서 실패하면 멈추고, 껐다 켜거나 셰이더 집합이 바뀌면 다시 해 본다.
TEST(FrameGeneration_StopsAfterRepeatedFailures) {
    GenerationBench bench;
    REQUIRE(bench.IsReady());
    render::RenderGraph graph(bench.graphs.Next());
    WindowFrame frame(bench.graphs.allocator);
    REQUIRE(frame.MakeTextures(graph));
    render::FrameGeneration& generation = bench.generation;
    const graphics::DeviceCaps caps = GoodCaps();
    const auto select = [&](const render::FrameGenerationSettings& settings) noexcept {
        return generation.SelectPresentMode(caps, bench.shaders.set, settings);
    };
    // 열지 않은 집합이라 pass를 만들지 못한다.
    const auto fail = [&]() noexcept {
        auto result = generation.AddPasses(graph, bench.cache, frame.Inputs(bench.closed));
        // 호스트가 실패를 다시 알려도 한 번만 센다.
        generation.FinishFrame(false);
        return !result.IsOk();
    };

    for (uint32 index = 0; index < render::FrameGeneration::FailureLimit; ++index) {
        CHECK(select(FsrSettings()) == SwapChainPresentMode::Paced);
        CHECK(fail());
    }

    CHECK(select(FsrSettings()) == SwapChainPresentMode::Direct);
    CHECK(select(FsrSettings()) == SwapChainPresentMode::Direct);
    CHECK(select({}) == SwapChainPresentMode::Direct);
    CHECK(select(FsrSettings()) == SwapChainPresentMode::Paced);

    for (uint32 index = 0; index < render::FrameGeneration::FailureLimit; ++index) {
        CHECK(fail());
    }

    CHECK(select(FsrSettings()) == SwapChainPresentMode::Direct);
    render::testing::RegistryShaderSet replaced(bench.graphs.allocator, bench.graphs.device,
                                                bench.registry, nullptr,
                                                shader::ShaderFeatureCompute);
    REQUIRE(replaced.ready);
    CHECK(generation.SelectPresentMode(caps, replaced.set, FsrSettings()) ==
          SwapChainPresentMode::Paced);
    CHECK(generation.Statistics().generated == 0);
    generation.Close();
}

TEST(FrameGeneration_Settings) {
    test::config::ConfigFixture settings(test::config::DevelopmentRules());
    config::ConfigContext& context = settings.Context();
    REQUIRE(render::RegisterRendererSettings(context));
    REQUIRE(context.Sync());
    REQUIRE(context.CompleteStartup());
    const auto assign = [&context](const char* name, const char* value) noexcept {
        return context.AddAssignment(config::ConfigLayer::Session, "test", name, value).IsOk() &&
               context.Sync().IsOk();
    };
    render::FrameGenerationSettings filled;
    filled.method = FrameGenerationMethod::Fsr;
    filled.view = render::FrameInterpolationView::Motion;
    render::FillFrameGenerationSettings(filled);
    CHECK(filled == render::FrameGenerationSettings{});
    REQUIRE(assign("render.frame_generation", "1"));
    REQUIRE(assign("render.frame_generation.visualize", "2"));
    render::FillFrameGenerationSettings(filled);
    CHECK(filled.method == FrameGenerationMethod::Fsr);
    CHECK(filled.view == render::FrameInterpolationView::Disocclusion);
    CHECK(!context.AddAssignment(config::ConfigLayer::Session, "test", "render.frame_generation",
                                 "2"));
    CHECK(!context.AddAssignment(config::ConfigLayer::Session, "test",
                                 "render.frame_generation.visualize", "3"));
}

} // namespace frame_generation_tests_file

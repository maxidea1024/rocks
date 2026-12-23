#include "UiRenderTestBench.h"

#include <TestSupport/Test.h>
#include <UiCore/PaintList.h>
#include <UiRender/LaneUiRenderer.h>

// 창 색각 pass 시험이다(Docs/Design/Renderer 51.8.8절). 기록 장치로 pass가 언제 들어가는지와
// 파이프라인 수명을 본다. 픽셀은 UiDemo self-test가 실제 장치로 본다.

namespace rocks::ui {

namespace color_vision_pass_tests_file {

namespace {

constexpr uint32 WindowWidth = 32;
constexpr uint32 WindowHeight = 16;

// 창 하나와 오프스크린 대상 하나를 그린다.
Result<void> DrawBoth(LaneUiRenderer& renderer, Allocator& allocator, UiWindowSurfaceId surface,
                      UiTextureId target) noexcept {
    PaintList list(allocator);
    if (auto added = list.TryAddBox({Geometry::Root({8, 8}, {}), {1, 1, 1, 1}, 0}); !added) {
        return added;
    }

    DrawBatch batch(allocator);
    if (auto built = batch.Build(list); !built) {
        return built;
    }

    UiDrawBuffer buffer(allocator);
    if (auto added = buffer.AddWindow(surface, WindowWidth, WindowHeight, {0, 0, 0, 1}, batch);
        !added) {
        return added;
    }

    if (auto added = buffer.AddOffscreen(target, WindowWidth, WindowHeight, {0, 0, 0, 1}, batch);
        !added) {
        return added;
    }

    return renderer.DrawWindows(buffer);
}

} // namespace

// 켠 동안 창에만 사본 한 번과 pass 하나를 더한다. 끄거나 심각도 칸이 0이면 넣지 않는다.
// 파이프라인은 처음 쓸 때 하나 만들고 셰이더 교체·닫기가 Retire한다.
TEST(UiRender_ColorVisionAddsOneWindowPass) {
    testing::LaneBench bench;
    testing::UiShaderRegistry types(bench.allocator);
    REQUIRE(types.ready);
    render::testing::RegistryShaderSet shaders(bench.allocator, bench.device, types.registry,
                                               &testing::FillUiLayout);
    render::testing::RegistryShaderSet swapped(bench.allocator, bench.device, types.registry,
                                               &testing::FillUiLayout);
    REQUIRE(shaders.ready && swapped.ready);
    REQUIRE(bench.Start());
    REQUIRE(bench.laneRenderer.Open(bench.device, shaders.set, testing::LinearWindow));
    const usize fixedPipelines = bench.device.LivePipelines();
    {
        LaneUiRenderer renderer(bench.allocator, bench.lane, bench.laneRenderer);
        int fakeNativeWindow = 0;
        UiWindowSurfaceDesc windowDesc;
        windowDesc.nativeWindow = &fakeNativeWindow;
        windowDesc.width = WindowWidth;
        windowDesc.height = WindowHeight;
        auto surface = renderer.CreateWindowSurface(windowDesc);
        auto target =
            renderer.CreateRenderTarget(WindowWidth, WindowHeight, UiTextureSampling::Image);
        REQUIRE(surface && target);
        const auto draw = [&]() noexcept {
            return DrawBoth(renderer, bench.allocator, surface.Value(), target.Value()).IsOk() &&
                   bench.Settle();
        };

        REQUIRE(draw());
        const UiLaneRenderer::Stats& stats = bench.laneRenderer.Statistics();
        const uint64 plainPasses = stats.passesRecorded;
        CHECK(stats.colorVisionFrames == 0);
        CHECK(bench.device.CopyPassTargetFormats().IsEmpty());

        // 설정은 렌더 lane 작업으로 간다. 심각도 칸 0은 넣지 않는다.
        REQUIRE(renderer.SetColorVision({ColorVisionType::Deuteranope, 0.05f, true, false}));
        REQUIRE(draw());
        CHECK(bench.laneRenderer.ColorVision().type == ColorVisionType::Deuteranope);
        CHECK(stats.colorVisionFrames == 0);
        CHECK(bench.device.LivePipelines() == fixedPipelines);

        REQUIRE(renderer.SetColorVision({ColorVisionType::Deuteranope, 1.0f, true, false}));
        const uint64 before = stats.passesRecorded;
        const uint64 presents = bench.device.PresentCount();
        REQUIRE(draw());
        CHECK(stats.colorVisionFrames == 1);
        CHECK(stats.passesRecorded == before + plainPasses + 1);
        CHECK(bench.device.PresentCount() == presents + 1);
        // 사본은 창 형식이고, 오프스크린 대상에는 걸지 않는다.
        REQUIRE(bench.device.CopyPassTargetFormats().Size() == 1);
        CHECK(bench.device.CopyPassTargetFormats()[0] == testing::LinearWindow);
        CHECK(bench.device.LivePipelines() == fixedPipelines + 1);
        REQUIRE(draw());
        CHECK(bench.device.LivePipelines() == fixedPipelines + 1);

        // 셰이더 교체는 옛 파이프라인을 놓고 다음 프레임에 새로 만든다.
        REQUIRE(bench.laneRenderer.ReloadShaders(bench.device, swapped.set));
        CHECK(bench.device.LivePipelines() == fixedPipelines);
        REQUIRE(draw());
        CHECK(bench.device.LivePipelines() == fixedPipelines + 1);
        CHECK(stats.colorVisionFrames == 3);

        REQUIRE(renderer.SetColorVision({}));
        REQUIRE(draw());
        CHECK(stats.colorVisionFrames == 3);
        CHECK(bench.device.ValidationErrorCount() == 0);
        renderer.ReleaseTexture(target.Value());
        REQUIRE(renderer.DestroyWindowSurface(surface.Value()));
    }

    REQUIRE(bench.Settle());
    bench.laneRenderer.Close(bench.device);
    CHECK(bench.device.LivePipelines() == 0);
    REQUIRE(bench.lane.Shutdown());
}

} // namespace color_vision_pass_tests_file

} // namespace rocks::ui

#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <Platform/PlatformMath.h>
#include <TestSupport/Test.h>
#include <WorldIntegration/Textures/TextureViewpoint.h>

// view를 텍스처의 관찰 지점으로 바꾸는 시험이다(Docs/Design/TextureStreaming 5.7.4절).
using namespace rocks;

namespace texture_viewpoint_tests_file {

constexpr int32 RenderWidth = 960;
constexpr int32 OutputWidth = 1920;

// 렌더 폭과 출력 폭이 다르고 TAA로 출력 해상도까지 쌓는 원근 view다.
render::ViewDesc UpsampledView() noexcept {
    render::ViewDesc view;
    view.cameraLocation = Vec3d(10.0, 20.0, 30.0);
    view.renderSize = IntVec2(RenderWidth, 540);
    view.outputSize = IntVec2(OutputWidth, 1080);
    view.realtimeUpdate = true;
    view.post.antiAliasing = render::AntiAliasingMethod::TemporalAA;
    view.post.temporalUpsampling = true;
    return view;
}

float WidthOf(const render::ViewDesc& view) noexcept {
    const auto viewpoint = TextureViewpointOf(view);
    return viewpoint.HasValue() ? viewpoint.Value().sampleWidth : 0.0f;
}

} // namespace texture_viewpoint_tests_file

using namespace texture_viewpoint_tests_file;

// 출력 해상도로 쌓는 view만 출력 폭을 쓴다. 렌더러가 그 방식을 쓰지 못하는 조건은 모두 렌더 폭이다.
TEST(TextureViewpoint_SampleWidth) {
    const render::ViewDesc upsampled = UpsampledView();
    CHECK(WidthOf(upsampled) == static_cast<float>(OutputWidth));

    // 출력보다 크게 그리면 렌더 폭이다.
    render::ViewDesc view = upsampled;
    view.renderSize = IntVec2(OutputWidth * 2, 2160);
    CHECK(WidthOf(view) == static_cast<float>(OutputWidth * 2));

    view = upsampled;
    view.outputSize = IntVec2(0, 0);
    CHECK(WidthOf(view) == static_cast<float>(RenderWidth));

    view = upsampled;
    view.post.temporalUpsampling = false;
    CHECK(WidthOf(view) == static_cast<float>(RenderWidth));

    // 두 방식은 설정과 상관없이 출력 해상도로 쌓는다.
    view.post.antiAliasing = render::AntiAliasingMethod::TemporalSuperResolution;
    CHECK(WidthOf(view) == static_cast<float>(OutputWidth));
    view.post.antiAliasing = render::AntiAliasingMethod::TemporalAA;
    view.post.temporalUpscaler = render::TemporalUpscalerMethod::SuperResolution;
    CHECK(WidthOf(view) == static_cast<float>(OutputWidth));

    view = upsampled;
    view.post.antiAliasing = render::AntiAliasingMethod::Fxaa;
    CHECK(WidthOf(view) == static_cast<float>(RenderWidth));

    // 이어서 갱신하지 않는 view는 FXAA로 그린다.
    view = upsampled;
    view.realtimeUpdate = false;
    CHECK(WidthOf(view) == static_cast<float>(RenderWidth));

    const render::RenderViewMode unlit[] = {
        render::RenderViewMode::Unlit, render::RenderViewMode::Wireframe,
        render::RenderViewMode::LightmapDensity, render::RenderViewMode::LightmapTexels,
        render::RenderViewMode::StationaryLightOverlap};
    for (const render::RenderViewMode mode : unlit) {
        view = upsampled;
        view.viewMode = mode;
        CHECK(WidthOf(view) == static_cast<float>(RenderWidth));
    }

    view = upsampled;
    view.viewMode = render::RenderViewMode::DetailLighting;
    CHECK(WidthOf(view) == static_cast<float>(OutputWidth));
}

// 화각이 90도보다 좁으면 크게 보이는 만큼 키운다. 넓은 화각은 줄이지 않는다. LOD 거리 배율은 보지
// 않는다. 직교 view는 화각을 보지 않고 보이는 폭의 절반을 거리로 쓴다.
TEST(TextureViewpoint_BoostAndOrthographic) {
    render::ViewDesc view = UpsampledView();
    struct Case {
        // 화면 절반 폭 ÷ 거리다.
        double halfWidth;
        float boost;
    };
    const Case cases[] = {{1.0, 1.0f}, {0.5, 2.0f}, {0.2, 5.0f}, {0.01, 100.0f}, {3.0, 1.0f}};
    view.lodDistanceFactor = 0.25;
    for (const Case& item : cases) {
        view.horizontalFov = 2.0 * math::Atan(item.halfWidth);
        const auto viewpoint = TextureViewpointOf(view);
        REQUIRE(viewpoint.HasValue());
        CHECK(math::Abs(viewpoint.Value().boost - item.boost) < 1.0e-5f * item.boost);
        CHECK(viewpoint.Value().fixedDistance == 0.0f);
        CHECK(viewpoint.Value().position == view.cameraLocation);
    }

    view.projection = render::ViewProjection::Orthographic;
    view.orthoWidth = 3000.0;
    view.horizontalFov = 0.1;
    const auto viewpoint = TextureViewpointOf(view);
    REQUIRE(viewpoint.HasValue());
    CHECK(viewpoint.Value().fixedDistance == 1500.0f && viewpoint.Value().boost == 1.0f);
    // 아주 좁은 view도 그 폭 그대로다.
    view.orthoWidth = 0.5;
    CHECK(TextureViewpointOf(view).Value().fixedDistance == 0.25f);
}

// 그릴 것이 없거나 값이 틀린 view에는 관찰 지점이 없다. 하나라도 틀리면 계획이 입력 전체를
// 거부하기 때문이다.
TEST(TextureViewpoint_SkipsUnusableViews) {
    render::ViewDesc view = UpsampledView();
    view.renderSize = IntVec2(0, 0);
    CHECK(!TextureViewpointOf(view).HasValue());

    view = UpsampledView();
    view.cameraLocation.x = platform::PlatformMath::Infinity<double>();
    CHECK(!TextureViewpointOf(view).HasValue());

    view = UpsampledView();
    for (const double fov : {0.0, -1.0, platform::PlatformMath::Infinity<double>()}) {
        view.horizontalFov = fov;
        CHECK(!TextureViewpointOf(view).HasValue());
    }

    view = UpsampledView();
    view.projection = render::ViewProjection::Orthographic;
    view.orthoWidth = 0.0;
    CHECK(!TextureViewpointOf(view).HasValue());
}

#include <Base/InitializerList.h>
#include <Core/Math/IntersectionOverlap.h>
#include <Core/Math/MathUtility.h>
#include <Platform/PlatformMath.h>
#include <RenderData/ViewFrustum.h>
#include <TestSupport/Test.h>
#include <WorldIntegration/Textures/TextureViewpoint.h>

// view를 텍스처의 관찰 지점으로 바꾸는 시험이다(Docs/Design/TextureStreaming 5.7.4절).
using namespace rocks;

namespace rocks::texture_viewpoint_tests_file {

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

} // namespace rocks::texture_viewpoint_tests_file

using namespace rocks::texture_viewpoint_tests_file;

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

// 보이는 영역은 렌더러가 물체를 고르는 것과 같다. 투영 방식과 카메라의 방향, 화면 비율, 먼 거리를
// 그대로 따른다.
TEST(TextureViewpoint_FrustumIsTheRenderersOwn) {
    const auto matches = [](const render::ViewDesc& view, uint32 planes) noexcept {
        const auto viewpoint = TextureViewpointOf(view);
        const auto frustum = render::TryMakeViewFrustum(view);
        if (!viewpoint.HasValue() || !frustum || viewpoint.Value().frustum.planeCount != planes ||
            frustum.Value().planeCount != planes) {
            return false;
        }

        for (uint32 index = 0; index < planes; ++index) {
            const Plane<double>& seen = viewpoint.Value().frustum.planes[index];
            const Plane<double>& drawn = frustum.Value().planes[index];
            if (!(seen.normal == drawn.normal) || seen.distance != drawn.distance) {
                return false;
            }
        }

        return true;
    };
    const auto sees = [](const render::ViewDesc& view, const Vec3d& offset) noexcept {
        const auto viewpoint = TextureViewpointOf(view);
        return viewpoint.HasValue() &&
               Overlap(viewpoint.Value().frustum, Box<double>(offset, offset)) != QueryResult::Miss;
    };

    render::ViewDesc view = UpsampledView();
    view.horizontalFov = math::HalfPi<double>;
    CHECK(matches(view, render::PerspectiveFrustumPlanes));
    CHECK(sees(view, Vec3d(100.0, 90.0, 0.0)) && !sees(view, Vec3d(100.0, 110.0, 0.0)));
    CHECK(!sees(view, Vec3d(100.0, 0.0, 90.0)) && !sees(view, Vec3d(-100.0, 0.0, 0.0)));

    // 세로로 긴 화면이다.
    view.renderSize = IntVec2(540, 960);
    CHECK(matches(view, render::PerspectiveFrustumPlanes));
    CHECK(sees(view, Vec3d(100.0, 0.0, 150.0)));

    // 오른쪽(+Y)을 본다.
    view.cameraRotation = Rotator<double>(0.0, 90.0, 0.0);
    CHECK(matches(view, render::PerspectiveFrustumPlanes));
    CHECK(sees(view, Vec3d(0.0, 100.0, 0.0)) && !sees(view, Vec3d(100.0, 0.0, 0.0)));

    view.maxViewDistance = 500.0;
    CHECK(matches(view, render::PerspectiveFrustumPlanes + 1));
    CHECK(sees(view, Vec3d(0.0, 499.0, 0.0)) && !sees(view, Vec3d(0.0, 501.0, 0.0)));

    view = UpsampledView();
    view.projection = render::ViewProjection::Orthographic;
    view.orthoWidth = 1000.0;
    CHECK(matches(view, render::OrthographicFrustumPlanes));
    CHECK(sees(view, Vec3d(10.0, 490.0, 0.0)) && !sees(view, Vec3d(10.0, 510.0, 0.0)));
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

    // 크기는 구할 수 있지만 보이는 영역을 만들지 못한다.
    view = UpsampledView();
    view.maxViewDistance = -1.0;
    CHECK(!TextureViewpointOf(view).HasValue());
}

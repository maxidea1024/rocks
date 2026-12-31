#include "VirtualShadowRendererBench.h"

#include <Core/Math/Vector3.h>
#include <Core/Memory/SystemAllocator.h>
#include <RenderData/SceneChangeList.h>
#include <Renderer/LightGrid.h>
#include <Renderer/Renderer.h>
#include <Renderer/VolumetricCloud.h>
#include <TestSupport/Test.h>

// 이번 화면의 가상 그림자를 만들기 전에 도는 두 pass(대기의 화면별 LUT, 하늘빛 capture의 구름)가
// 프레임마다 무엇을 읽는지 본다(Docs/Design/VirtualShadows 8.4절).
using namespace rocks;

namespace renderer_virtual_shadow_previous_tests_file {

using namespace virtual_shadow_renderer_bench;

const Vec3d CapturePosition(-300.0, 70.0, 900.0);

bool Equals(const shader::ShaderFloat4& value, const Vec3d& expected) noexcept {
    return value.x == static_cast<float>(expected.x) && value.y == static_cast<float>(expected.y) &&
           value.z == static_cast<float>(expected.z) && value.w == 0.0f;
}

bool IsZero(const shader::ShaderFloat4& value) noexcept {
    return Equals(value, Vec3d(0.0, 0.0, 0.0));
}

// 지난 표의 맵 firstReadMap을 가리키는 칸인가다.
bool Points(const shader::ShaderFloat4& source, uint32 firstReadMap) noexcept {
    return source.x == render::ForwardLightVirtualShadowValue(firstReadMap) && source.y == 0.0f &&
           source.z == 0.0f && source.w == 1.0f;
}

// 대기, 구름, 실시간 하늘빛 capture가 있는 장면이다.
render::SceneChangeList Sky() noexcept {
    render::SceneChangeList changes;
    changes.skyAtmosphereChanged = true;
    changes.skyAtmosphere.present = true;
    changes.volumetricCloudChanged = true;
    changes.volumetricCloud.present = true;
    changes.volumetricCloud.material = Surface;
    changes.skyLightChanged = true;
    changes.skyLight.present = true;
    changes.skyLight.realTimeCapture = true;
    changes.skyLight.capturePosition = CapturePosition;
    return changes;
}

void Prepare(Bench& bench) noexcept {
    bench.lights[SunRow].atmosphereSunLightIndex = 0;
    bench.lights[SunRow].castShadowsOnAtmosphere = true;
    render::VolumetricCloudSettings clouds;
    clouds.skyCaptureShadowFromOpaque = true;
    bench.renderer.SetVolumetricCloudSettings(clouds);
}

uint32 FirstReadMap(const Bench& bench, usize viewIndex) noexcept {
    return bench.Virtual().Maps()->FirstReadMap(bench.Virtual().LightOf(SunRow, viewIndex));
}

// 이 화면의 LUT이 지난 표를 읽되 그림자가 없는가다.
bool LutIsLit(const render::RenderViewResult& view) noexcept {
    return view.skyLutReadsPreviousShadow && IsZero(view.skyLutOpaqueShadow[0]) &&
           IsZero(view.skyLutOpaqueShadow[1]) && IsZero(view.skyLutOpaqueShadowMapOffset);
}

// 모든 face의 구름이 그 맵을 읽는가다.
bool CaptureReads(const render::SkyLightFrame& sky, uint32 firstReadMap, const Vec3d& viewCamera,
                  const Vec3d& mapCamera) noexcept {
    bool same = sky.cloudVirtualShadow && !sky.cloudOpaqueShadow;
    for (const render::SkyCloudCaptureFace& face : sky.cloudFaces) {
        const render::VolumetricCloudConstants& cloud = face.cloudConstants;
        same = same && Points(cloud.cloudOpaqueShadow, firstReadMap) &&
               Equals(cloud.cloudOpaqueShadowLevelOffset, CapturePosition - viewCamera) &&
               Equals(cloud.cloudOpaqueShadowMapOffset, CapturePosition - mapCamera);
    }

    return same;
}

bool CaptureIsLit(const render::SkyLightFrame& sky) noexcept {
    bool lit = !sky.cloudVirtualShadow && !sky.cloudOpaqueShadow;
    for (const render::SkyCloudCaptureFace& face : sky.cloudFaces) {
        lit = lit && face.cloudConstants.cloudOpaqueShadow.w == 0.0f;
    }

    return lit;
}

TEST(RendererVirtualShadowPrevious_TwoViewsReadTheirOwnMaps) {
    SystemAllocator allocator;
    Bench bench(allocator);
    Prepare(bench);
    bench.viewCount = 2;
    bench.views[0].cameraLocation = Vec3d(0.0, 0.0, 100.0);
    bench.views[1].cameraLocation = Vec3d(0.0, 800.0, 100.0);
    // 첫 프레임에는 읽을 것이 없다.
    REQUIRE(bench.surface.ready && bench.Start(Sky()));
    REQUIRE(bench.ReadsVirtual(0, SunRow) && bench.ReadsVirtual(1, SunRow));
    REQUIRE(bench.renderer.SkyLight().cloud);
    CHECK(LutIsLit(bench.renderer.Views()[0]) && LutIsLit(bench.renderer.Views()[1]));
    CHECK(CaptureIsLit(bench.renderer.SkyLight()));

    // 카메라를 조금 옮긴다. 지난 표의 끝에는 둘째 화면의 맵 자료가 남아 있다.
    const uint32 maps[] = {FirstReadMap(bench, 0), FirstReadMap(bench, 1)};
    const Vec3d mapCamera = bench.views[1].cameraLocation;
    bench.views[0].cameraLocation = Vec3d(25.0, 3.0, 110.0);
    bench.views[1].cameraLocation = Vec3d(40.0, 820.0, 90.0);
    REQUIRE(bench.Frame());
    for (usize index = 0; index < 2; ++index) {
        const render::RenderViewResult& view = bench.renderer.Views()[index];
        CHECK(view.skyLutReadsPreviousShadow);
        CHECK(Points(view.skyLutOpaqueShadow[0], maps[index]));
        CHECK(IsZero(view.skyLutOpaqueShadow[1]));
        CHECK(Equals(view.skyLutOpaqueShadowMapOffset,
                     bench.views[index].cameraLocation - mapCamera));
        // 뒤쪽 pass는 이번 표를 읽고 차이가 없다.
        CHECK(Points(view.skyOpaqueShadow[0], FirstReadMap(bench, index)));
        CHECK(IsZero(view.volumetricCloudConstants.cloudOpaqueShadowLevelOffset) &&
              IsZero(view.volumetricCloudConstants.cloudOpaqueShadowMapOffset));
    }

    // capture는 첫 화면의 것을 읽는다.
    CHECK(
        CaptureReads(bench.renderer.SkyLight(), maps[0], bench.views[0].cameraLocation, mapCamera));
}

TEST(RendererVirtualShadowPrevious_FarMoveKeepsOnlyTheFirstView) {
    SystemAllocator allocator;
    Bench bench(allocator);
    Prepare(bench);
    bench.viewCount = 2;
    REQUIRE(bench.surface.ready && bench.Start(Sky()));
    REQUIRE(bench.Frame());
    const uint32 first = FirstReadMap(bench, 0);
    // 거친 단계의 맵 하나보다 멀리 옮긴다. 첫 화면이 돌면 지난 페이지가 다른 것으로 채워진다.
    const Vec3d jump(0.0, 1.0e6, 0.0);
    bench.views[0].cameraLocation = jump;
    bench.views[1].cameraLocation = jump;
    REQUIRE(bench.Frame());
    const render::RenderViewResult& left = bench.renderer.Views()[0];
    CHECK(Points(left.skyLutOpaqueShadow[0], first));
    CHECK(Equals(left.skyLutOpaqueShadowMapOffset, jump));
    CHECK(LutIsLit(bench.renderer.Views()[1]));
    CHECK(CaptureReads(bench.renderer.SkyLight(), first, jump, Vec3d(0.0, 0.0, 0.0)));
    // 다음 프레임에는 둘 다 다시 읽는다.
    REQUIRE(bench.Frame());
    CHECK(bench.renderer.Views()[0].skyLutOpaqueShadow[0].w == 1.0f);
    CHECK(bench.renderer.Views()[1].skyLutOpaqueShadow[0].w == 1.0f);
}

TEST(RendererVirtualShadowPrevious_AddingAndRemovingViews) {
    SystemAllocator allocator;
    Bench bench(allocator);
    Prepare(bench);
    REQUIRE(bench.surface.ready && bench.Start(Sky()));
    const uint32 alone = FirstReadMap(bench, 0);
    bench.viewCount = 2;
    REQUIRE(bench.Frame());
    CHECK(Points(bench.renderer.Views()[0].skyLutOpaqueShadow[0], alone));
    CHECK(LutIsLit(bench.renderer.Views()[1]));
    const uint32 right = FirstReadMap(bench, 1);
    // 첫 화면을 빼면 둘째가 첫째 자리에 온다.
    bench.views[0] = bench.views[1];
    bench.viewCount = 1;
    REQUIRE(bench.Frame());
    CHECK(Points(bench.renderer.Views()[0].skyLutOpaqueShadow[0], right));
    CHECK(
        CaptureReads(bench.renderer.SkyLight(), right, Vec3d(0.0, 0.0, 0.0), Vec3d(0.0, 0.0, 0.0)));
}

// 첫 화면이 atlas로 읽으면 capture도 atlas의 단을 읽고, LUT은 뒤쪽 pass와 같은 값을 쓴다.
TEST(RendererVirtualShadowPrevious_AtlasViewsDoNotReadThePreviousTable) {
    SystemAllocator allocator;
    Bench bench(allocator);
    Prepare(bench);
    bench.viewCount = 2;
    bench.views[0].renderPath = RenderPath::ForwardPlus;
    REQUIRE(bench.surface.ready && bench.Start(Sky()));
    REQUIRE(bench.Frame());
    REQUIRE(!bench.ReadsVirtual(0, SunRow) && bench.ReadsVirtual(1, SunRow));
    const render::RenderViewResult& atlas = bench.renderer.Views()[0];
    CHECK(!atlas.skyLutReadsPreviousShadow && atlas.skyOpaqueShadow[0].x > 0.0f);
    CHECK(bench.renderer.Views()[1].skyLutReadsPreviousShadow);
    const render::SkyLightFrame& sky = bench.renderer.SkyLight();
    CHECK(sky.cloudOpaqueShadow && !sky.cloudVirtualShadow);
    CHECK(sky.cloudFaces[0].cloudConstants.cloudOpaqueShadow.x == 0.0f &&
          sky.cloudFaces[0].cloudConstants.cloudOpaqueShadow.w == 1.0f);
    CHECK(IsZero(sky.cloudFaces[0].cloudConstants.cloudOpaqueShadowMapOffset));
}

// 대기에 드리우지 않는 해와, capture가 불투명 그림자를 끈 설정은 지난 표도 읽지 않는다.
TEST(RendererVirtualShadowPrevious_FollowsTheSettings) {
    SystemAllocator allocator;
    Bench bench(allocator);
    Prepare(bench);
    bench.lights[SunRow].castShadowsOnAtmosphere = false;
    bench.renderer.SetVolumetricCloudSettings(render::VolumetricCloudSettings{});
    REQUIRE(bench.surface.ready && bench.Start(Sky()));
    REQUIRE(bench.Frame());
    REQUIRE(bench.ReadsVirtual(0, SunRow));
    CHECK(!bench.renderer.Views()[0].skyLutReadsPreviousShadow);
    CHECK(CaptureIsLit(bench.renderer.SkyLight()));
}

} // namespace renderer_virtual_shadow_previous_tests_file

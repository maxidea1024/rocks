#include "VirtualShadowRendererBench.h"

#include <Core/Math/Matrix4.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/SystemAllocator.h>
#include <RenderData/RenderHeterogeneousVolumeDesc.h>
#include <RenderData/SceneChangeList.h>
#include <Renderer/HeterogeneousVolumeShadow.h>
#include <Renderer/LightGrid.h>
#include <Renderer/Renderer.h>
#include <Renderer/TranslucentShadows.h>
#include <TestSupport/Test.h>

// 가상 그림자로 읽는 광원은 그림자 atlas에 view가 없다. atlas의 view에서 광원을 찾던 곳들이 그
// 광원을 빠뜨리지 않는지 본다(Docs/Design/VirtualShadows 8.2·8.8절): 구름과 대기가 읽는 불투명
// 그림자, 물체별 반투명 그림자, 이종 볼륨 그림자 맵.
using namespace rocks;

namespace renderer_virtual_shadow_readers_tests_file {

using namespace virtual_shadow_renderer_bench;

bool IsZero(const shader::ShaderFloat4& value) noexcept {
    return value.x == 0.0f && value.y == 0.0f && value.z == 0.0f && value.w == 0.0f;
}

// 대기와 구름이 있는 장면이다.
render::SceneChangeList Sky() noexcept {
    render::SceneChangeList changes;
    changes.skyAtmosphereChanged = true;
    changes.skyAtmosphere.present = true;
    changes.volumetricCloudChanged = true;
    changes.volumetricCloud.present = true;
    changes.volumetricCloud.material = Surface;
    return changes;
}

// 하늘과 구름은 해의 맵 번호를 받는다. 거리 fade는 없다(yz가 0). 같은 프레임의 atlas 화면은 가장 먼
// 단의 자리를 받는다.
TEST(RendererVirtualShadowReaders_SkyAndCloudsReadTheMapOfTheSun) {
    SystemAllocator allocator;
    Bench bench(allocator);
    bench.viewCount = 2;
    bench.views[1].renderPath = RenderPath::ForwardPlus;
    bench.lights[SunRow].atmosphereSunLightIndex = 0;
    bench.lights[SunRow].castShadowsOnAtmosphere = true;
    bench.lights[SunRow].castShadowsOnClouds = true;
    REQUIRE(bench.surface.ready && bench.Start(Sky()));
    REQUIRE(bench.ReadsVirtual(0, SunRow) && !bench.ReadsVirtual(1, SunRow));

    const render::RenderViewResult& paged = bench.renderer.Views()[0];
    const render::RenderViewResult& atlas = bench.renderer.Views()[1];
    REQUIRE(paged.skyAtmosphere && paged.volumetricCloud && atlas.volumetricCloud);
    const float map = bench.ShadowValue(0, SunRow);
    const shader::ShaderFloat4 sources[] = {paged.skyOpaqueShadow[0],
                                            paged.volumetricCloudConstants.cloudOpaqueShadow};
    for (const shader::ShaderFloat4& source : sources) {
        CHECK(source.x == map && source.x < 0.0f);
        CHECK(source.y == 0.0f && source.z == 0.0f && source.w == 1.0f);
    }

    CHECK(IsZero(paged.skyOpaqueShadow[1]));
    CHECK(atlas.skyOpaqueShadow[0].x > 0.0f && atlas.skyOpaqueShadow[0].w == 1.0f);
    CHECK(atlas.volumetricCloudConstants.cloudOpaqueShadow.x == atlas.skyOpaqueShadow[0].x);
}

// 광원이 대기와 구름에 드리우지 않으면 가상 그림자를 읽어도 비어 있다.
TEST(RendererVirtualShadowReaders_SkyAndCloudsFollowTheLightSettings) {
    SystemAllocator allocator;
    Bench bench(allocator);
    bench.lights[SunRow].atmosphereSunLightIndex = 0;
    bench.lights[SunRow].castShadowsOnAtmosphere = false;
    bench.lights[SunRow].castShadowsOnClouds = true;
    REQUIRE(bench.surface.ready && bench.Start(Sky()));
    REQUIRE(bench.ReadsVirtual(0, SunRow));
    const render::RenderViewResult& view = bench.renderer.Views()[0];
    CHECK(IsZero(view.skyOpaqueShadow[0]));
    CHECK(view.volumetricCloudConstants.cloudOpaqueShadow.x < 0.0f);
}

// 물체별 반투명 그림자의 (광원 행, 배치됨)이 atlas를 쓸 때와 같은가다.
TEST(RendererVirtualShadowReaders_TranslucentObjectsKeepTheirShadows) {
    renderer_test::TestMaterialOptions options;
    options.blendMode = BlendMode::Translucent;
    uint32 counts[2][LightCount] = {};
    for (uint32 pass = 0; pass < 2; ++pass) {
        SystemAllocator allocator;
        Bench bench(allocator, options);
        bench.settings.virtualShadows.enabled = pass == 0;
        bench.renderer.SetSystemSettings(bench.settings);
        bench.lights[SunRow].castTranslucentShadows = true;
        bench.lights[SpotRow].castTranslucentShadows = true;
        bench.lights[PointRow].castTranslucentShadows = false;
        for (uint32& flags : bench.flags) {
            flags = render::RenderInstanceCastVolumetricTranslucentShadow;
        }

        REQUIRE(bench.surface.ready && bench.Start());
        CHECK(bench.ReadsVirtual(0, SunRow) == (pass == 0));
        for (const render::TranslucentShadowSetup& shadow :
             bench.renderer.TranslucentShadows().shadows) {
            counts[pass][shadow.lightRow] += shadow.placed ? 1u : 0u;
        }
    }

    for (uint32 row = 0; row < LightCount; ++row) {
        CHECK(counts[0][row] == counts[1][row]);
    }

    CHECK(counts[0][SunRow] == InstanceCount && counts[0][SpotRow] > 0u);
    CHECK(counts[0][PointRow] == 0u);
}

bool SameMatrix(const Mat4d& left, const Mat4d& right) noexcept {
    for (uint32 row = 0; row < 4; ++row) {
        for (uint32 column = 0; column < 4; ++column) {
            if (left.At(row, column) != right.At(row, column)) {
                return false;
            }
        }
    }

    return true;
}

struct VolumeScene {
    VolumeScene() noexcept {
        volume.id = render::RenderHeterogeneousVolumeId{SlotHandle{0, 1}};
        volume.desc.localToWorld = Mat4d::Translation(Vec3d(1000.0, 0.0, 100.0));
        volume.desc.localBoundsExtent = Vec3(50.0f, 50.0f, 50.0f);
        volume.desc.material = Surface;
        volume.desc.castShadow = true;
    }

    bool Start(Bench& bench, bool isVirtual) const noexcept {
        bench.settings.virtualShadows.enabled = isVirtual;
        bench.settings.heterogeneousVolume.shadows = true;
        bench.renderer.SetSystemSettings(bench.settings);
        for (RenderLightDesc& light : bench.lights) {
            light.castVolumetricShadow = true;
        }

        render::SceneChangeList changes;
        changes.heterogeneousVolumeAdds =
            Span<const render::RenderHeterogeneousVolumeAdd>(&volume, 1);
        return bench.surface.ready && bench.Start(changes);
    }

    render::RenderHeterogeneousVolumeAdd volume;
};

// 이종 볼륨의 그림자 맵은 atlas를 쓸 때와 같은 면과 투영을 갖는다. 모양만 빌린 view는 atlas의
// 목록에 남지 않는다.
TEST(RendererVirtualShadowReaders_HeterogeneousVolumesKeepTheirShadowMaps) {
    const VolumeScene scene;
    SystemAllocator allocator;
    Bench paged(allocator);
    Bench atlas(allocator);
    REQUIRE(scene.Start(paged, true) && scene.Start(atlas, false));
    CHECK(paged.renderer.Shadows().views.IsEmpty());
    CHECK(!atlas.renderer.Shadows().views.IsEmpty());
    const render::HeterogeneousVolumeShadowView& left =
        paged.renderer.Views()[0].heterogeneousVolumeShadows;
    const render::HeterogeneousVolumeShadowView& right =
        atlas.renderer.Views()[0].heterogeneousVolumeShadows;
    CHECK(left.setupFailures == 0u && right.setupFailures == 0u);
    REQUIRE(left.maps.Size() == LightCount && right.maps.Size() == LightCount);
    for (uint32 index = 0; index < LightCount; ++index) {
        const render::HeterogeneousVolumeShadowMap& a = left.maps[index];
        const render::HeterogeneousVolumeShadowMap& b = right.maps[index];
        CHECK(a.lightRow == b.lightRow && a.casterCount == b.casterCount && a.casterCount == 1u);
        REQUIRE(a.setup.faceCount == b.setup.faceCount && a.setup.faceCount > 0u);
        for (uint32 face = 0; face < a.setup.faceCount; ++face) {
            CHECK(SameMatrix(a.setup.faces[face].translatedWorldToShadow,
                             b.setup.faces[face].translatedWorldToShadow));
        }
    }
}

// 볼륨 그림자를 끈 광원은 맵이 없다.
TEST(RendererVirtualShadowReaders_HeterogeneousVolumesFollowTheLightSettings) {
    const VolumeScene scene;
    SystemAllocator allocator;
    Bench bench(allocator);
    REQUIRE(scene.Start(bench, true));
    render::RenderLightUpdate update;
    update.id = render::RenderLightId{SlotHandle{SpotRow, 1}};
    update.desc = bench.lights[SpotRow];
    update.desc.castVolumetricShadow = false;
    render::SceneChangeList changes;
    changes.lightUpdates = Span<const render::RenderLightUpdate>(&update, 1);
    REQUIRE(bench.Frame(changes));
    const render::HeterogeneousVolumeShadowView& maps =
        bench.renderer.Views()[0].heterogeneousVolumeShadows;
    REQUIRE(maps.maps.Size() == LightCount - 1);
    for (const render::HeterogeneousVolumeShadowMap& map : maps.maps) {
        CHECK(map.lightRow != SpotRow);
    }
}

} // namespace renderer_virtual_shadow_readers_tests_file

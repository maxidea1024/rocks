#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <Platform/PlatformMath.h>
#include <RenderData/RenderLightDesc.h>
#include <RenderData/SceneChangeList.h>
#include <Renderer/HeterogeneousVolumeVoxelGrid.h>
#include <Renderer/PathTracing.h>
#include <Renderer/PathTracingVolumes.h>
#include <Renderer/RenderLightTable.h>
#include <Renderer/SkyAtmosphere.h>
#include <Renderer/VolumetricCloud.h>
#include <Shared/RaySceneLayout.h>
#include <TestSupport/Test.h>

// 경로 추적이 적분하는 안개와 대기의 자료다(Docs/Design/RayScene 13장).
using namespace rocks;

namespace path_tracing_volumes_tests_file {

namespace {

using render::PathTracingSettings;
using render::PathTracingVolumes;

// 안개 하나와 대기 하나, 해 하나를 담은 광원 테이블이다.
struct VolumeLights {
    VolumeLights() noexcept : table(allocator) {
        fog.present = true;
        fog.volumetricFog = true;
        fog.density[0] = 2.0e-5f;
        fog.heightFalloff[0] = 2.0e-4f;
        fog.height[0] = 500.0;
        fog.volumetricFogDistance = 6000.0f;
    }

    bool Apply() noexcept {
        render::RenderLightDesc sun;
        sun.kind = render::RenderLightKind::Directional;
        sun.direction = Vec3d(0.6, 0.0, 0.8);
        sun.tangent = Vec3d(0.0, 1.0, 0.0);
        sun.color = Vec3d(10.0, 8.0, 6.0);
        sun.atmosphereSunLightIndex = 0;
        sun.sourceRadius = 0.6f;
        sun.castCloudShadows = castCloudShadows;
        const render::RenderLightAdd adds[] = {
            {render::RenderLightId{SlotHandle{0, generation}}, sun}};
        const render::RenderLightId removes[] = {
            render::RenderLightId{SlotHandle{0, generation - 1}}};
        render::SceneChangeList changes;
        changes.lightAdds = adds;
        if (generation > 1) {
            changes.lightRemoves = removes;
        }

        changes.fogChanged = true;
        changes.fog = fog;
        changes.skyAtmosphereChanged = true;
        changes.skyAtmosphere = air;
        ++generation;
        if (!table.Reserve(changes)) {
            return false;
        }

        table.Apply(changes);
        return true;
    }

    SystemAllocator allocator;
    render::RenderLightTable table;
    render::RenderHeightFogDesc fog;
    render::RenderSkyAtmosphereDesc air;
    uint32 generation = 1;
    bool castCloudShadows = false;
};

bool Near(double value, double expected, double tolerance) noexcept {
    return math::Abs(value - expected) <= tolerance * math::Max(math::Abs(expected), 1.0e-30);
}

} // namespace

// 볼륨 안개를 켜고 주 pass에 보이고 두께가 있는 안개만 적분한다. 나머지는 Raster가 그린다.
TEST(PathTracingVolumes_TracesOnlyVolumetricFog) {
    using Change = void (*)(render::RenderHeightFogDesc&) noexcept;
    const Change changes[] = {
        [](render::RenderHeightFogDesc& fog) noexcept { fog.present = false; },
        [](render::RenderHeightFogDesc& fog) noexcept { fog.volumetricFog = false; },
        [](render::RenderHeightFogDesc& fog) noexcept { fog.renderInMainPass = false; },
        [](render::RenderHeightFogDesc& fog) noexcept { fog.volumetricFogDistance = 0.0f; },
        [](render::RenderHeightFogDesc& fog) noexcept { fog.volumetricFogExtinctionScale = 0.0f; },
        [](render::RenderHeightFogDesc& fog) noexcept { fog.density[0] = 0.0f; }};
    VolumeLights lights;
    REQUIRE(lights.Apply());
    CHECK(render::MakePathTracingVolumes(lights.table, Vec3d(), PathTracingSettings{}).fog);
    const render::RenderHeightFogDesc fog = lights.fog;
    for (const Change change : changes) {
        lights.fog = fog;
        change(lights.fog);
        REQUIRE(lights.Apply());
        const PathTracingVolumes volumes =
            render::MakePathTracingVolumes(lights.table, Vec3d(), PathTracingSettings{});
        CHECK(!volumes.fog && !volumes.atmosphere);
        CHECK(volumes.rows[render::PathVolumeFogRow + 2].w == 0.0f);
    }

    // 둘째 층만 있어도 안개다.
    lights.fog = fog;
    lights.fog.density[0] = 0.0f;
    lights.fog.density[1] = 1.0e-5f;
    REQUIRE(lights.Apply());
    CHECK(render::MakePathTracingVolumes(lights.table, Vec3d(), PathTracingSettings{}).fog);
}

// 높이는 카메라에 상대적이고, 상자의 위쪽 끝은 안개가 사라지는 높이다.
TEST(PathTracingVolumes_DescribesTheFogAroundTheCamera) {
    VolumeLights lights;
    lights.fog.density[1] = 4.0e-6f;
    lights.fog.heightFalloff[1] = 0.0f;
    lights.fog.height[1] = -300.0;
    lights.fog.volumetricFogExtinctionScale = 2.0f;
    lights.fog.volumetricFogScatteringDistribution = 0.4f;
    lights.fog.volumetricFogAlbedo = Vec3d(0.25, 0.5, 0.75);
    REQUIRE(lights.Apply());
    PathTracingSettings settings;
    settings.fogDensityClamp = 4.0f;
    const PathTracingVolumes volumes =
        render::MakePathTracingVolumes(lights.table, Vec3d(70.0, 80.0, 200.0), settings);
    REQUIRE(volumes.fog);
    const shader::ShaderFloat4* const rows = &volumes.rows[render::PathVolumeFogRow];
    CHECK(Near(rows[0].x, 2.0e-5, 1.0e-6) && Near(rows[0].y, 4.0e-6, 1.0e-6));
    CHECK(rows[0].z == 300.0f && rows[0].w == -500.0f);
    CHECK(Near(rows[1].x, 2.0e-4, 1.0e-6));
    CHECK(Near(rows[1].y, render::PathTracingFogMinFalloff, 1.0e-6));
    CHECK(rows[1].z == 2.0f && rows[1].w == 0.4f);
    CHECK(rows[2].x == 0.25f && rows[2].y == 0.5f && rows[2].z == 0.75f && rows[2].w == 3.6e7f);
    // 첫 층은 log2(20) ÷ 0.0002 = 21610 cm 위에서 사라지므로 반지름이 먼저다. 둘째 층도 그렇다.
    CHECK(rows[3].x == -6500.0f && rows[3].y == 6300.0f);

    lights.fog.density[1] = 0.0f;
    lights.fog.heightFalloff[0] = 2.0e-3f;
    REQUIRE(lights.Apply());
    const PathTracingVolumes single =
        render::MakePathTracingVolumes(lights.table, Vec3d(70.0, 80.0, 200.0), settings);
    const shader::ShaderFloat4& bounds = single.rows[render::PathVolumeFogRow + 3];
    CHECK(bounds.x == -5700.0f);
    CHECK(Near(bounds.y, 300.0 + platform::PlatformMath::Log2(20.0) / 2.0e-3, 1.0e-4));
}

// 대기는 설정을 켠 view만 적분한다. 고도는 행성 크기의 float에서도 1 mm까지 맞는다.
TEST(PathTracingVolumes_DescribesTheAtmosphere) {
    VolumeLights lights;
    lights.fog.present = false;
    lights.air.present = true;
    lights.air.planetCenterKm = Vec3d(0.0, 0.0, -6360.0);
    lights.air.rayleighScattering = Vec3d(0.005, 0.013, 0.033);
    lights.air.mieScattering = Vec3d(0.004, 0.004, 0.004);
    lights.air.mieExtinction = Vec3d(0.0044, 0.0044, 0.0044);
    lights.air.absorptionExtinction = Vec3d(0.0006, 0.0018, 0.0001);
    lights.air.absorptionDensity0LayerWidth = 25.0f;
    lights.air.absorptionDensity0LinearTerm = 1.0f / 15.0f;
    lights.air.absorptionDensity0ConstantTerm = -2.0f / 3.0f;
    lights.air.absorptionDensity1LinearTerm = -1.0f / 15.0f;
    lights.air.absorptionDensity1ConstantTerm = 8.0f / 3.0f;
    lights.air.groundAlbedo = Vec3d(0.4, 0.3, 0.2);
    REQUIRE(lights.Apply());
    const Vec3d camera(2.0e5, 0.0, 170.0);
    PathTracingSettings settings;
    CHECK(!render::MakePathTracingVolumes(lights.table, camera, settings).atmosphere);

    settings.referenceAtmosphere = true;
    const PathTracingVolumes volumes =
        render::MakePathTracingVolumes(lights.table, camera, settings);
    REQUIRE(volumes.atmosphere && !volumes.fog);
    const shader::ShaderFloat4* const rows = &volumes.rows[render::PathVolumeAtmosphereRow];
    CHECK(rows[0].x == 2.0f && rows[0].z == 6360.0017f);
    const double expected = Vec3d(2.0, 0.0, 6360.0017).Length() - 6360.0;
    CHECK(Near(rows[0].w / (2.0 * 6360.0), expected, 1.0e-4));
    CHECK(rows[1].x == 6360.0f && rows[1].y == 60.0f * 12780.0f && rows[1].z == 0.8f);
    CHECK(rows[2].z == 0.033f && rows[2].w == 0.125f);
    CHECK(Near(rows[3].w, 1.0 / 1.2, 1.0e-6) && rows[4].x == 0.0044f);
    CHECK(rows[5].y == 0.0018f && rows[5].w == 25.0f);
    CHECK(rows[6].x == 1.0f / 15.0f && rows[6].y == -2.0f / 3.0f && rows[6].z == -1.0f / 15.0f &&
          rows[6].w == 8.0f / 3.0f);
    CHECK(rows[7].x == 0.4f && rows[7].z == 0.2f);
}

// 해의 원반은 Raster의 하늘과 같은 밝기이고, 없는 광원은 어느 방향과도 맞지 않는다.
TEST(PathTracingVolumes_ShowsTheAtmosphereLights) {
    VolumeLights lights;
    lights.air.present = true;
    REQUIRE(lights.Apply());
    PathTracingSettings settings;
    settings.referenceAtmosphere = true;
    const PathTracingVolumes volumes =
        render::MakePathTracingVolumes(lights.table, Vec3d(), settings);
    const shader::ShaderFloat4* const rows = &volumes.rows[render::PathVolumeDiscRow];
    CHECK(rows[0].x == 0.6f && rows[0].z == 0.8f && Near(rows[0].w, 0.8, 1.0e-6));
    const double solidAngle = 2.0 * math::Pi<double> * 0.2;
    CHECK(Near(rows[1].x, 10.0 / solidAngle, 1.0e-5) && Near(rows[1].z, 6.0 / solidAngle, 1.0e-5));
    CHECK(rows[2].w == 2.0f && rows[3].x == 0.0f);
}

// 격자의 자리는 카메라에서 잰다. 빈 격자는 없는 것과 같다.
TEST(PathTracingVolumes_DescribesTheVoxelGrid) {
    SystemAllocator allocator;
    render::HeterogeneousVolumeVoxelGrid grid(allocator);
    PathTracingVolumes volumes;
    volumes.heterogeneous = true;
    render::SetPathTracingVoxelGrid(grid, Vec3d::Zero(), volumes);
    CHECK(!volumes.heterogeneous);

    grid.boundsMin = Vec3d(1.0e7 + 100.0, -50.0, 0.0);
    grid.boundsMax = Vec3d(1.0e7 + 400.0, 50.0, 60.0);
    grid.topResolution = IntVec3(6, 2, 3);
    grid.options.indirection = true;
    render::SetPathTracingVoxelGrid(grid, Vec3d(1.0e7, 0.0, 10.0), volumes);
    CHECK(volumes.heterogeneous);
    const shader::ShaderFloat4* const rows = &volumes.rows[render::PathVolumeGridRow];
    CHECK(rows[0].x == 100.0f && rows[0].y == -50.0f && rows[0].z == -10.0f && rows[0].w == 1.0f);
    CHECK(rows[1].x == 300.0f && rows[1].y == 100.0f && rows[1].z == 60.0f);
    CHECK(rows[2].x == 6.0f && rows[2].y == 2.0f && rows[2].z == 3.0f);
    grid.options.indirection = false;
    render::SetPathTracingVoxelGrid(grid, Vec3d::Zero(), volumes);
    CHECK(volumes.heterogeneous && rows[0].w == 0.0f);
}

// 구름 맵은 카메라를 가운데에 두고 위쪽에 맞춘다. 층의 반지름은 카메라까지의 거리와의 제곱 차로
// 배정밀도에서 뺀 값이다(13.9절).
TEST(PathTracingVolumes_DescribesTheClouds) {
    VolumeLights lights;
    lights.air.present = true;
    lights.castCloudShadows = true;
    REQUIRE(lights.Apply());
    render::RenderVolumetricCloudDesc cloud;
    cloud.present = true;
    const render::VolumetricCloudLayer layer =
        render::VolumetricCloudLayerOf(cloud, lights.table.SkyAtmosphere());
    PathTracingSettings settings;
    settings.referenceAtmosphere = true;
    settings.cloudMapResolution = 64;
    settings.cloudRoughnessCutoff = 0.25f;
    const int32 directional[2] = {3, 1};
    const Vec3d camera(3.0e8, -2.0e8, 5.0e7);
    PathTracingVolumes volumes = render::MakePathTracingVolumes(lights.table, camera, settings);
    render::SetPathTracingClouds(lights.table, layer, camera, directional, settings, volumes);
    REQUIRE(volumes.clouds);
    const shader::ShaderFloat4* const rows = &volumes.rows[render::PathVolumeCloudRow];
    const Vec3d axisX(rows[0].x, rows[0].y, rows[0].z);
    const Vec3d axisY(rows[1].x, rows[1].y, rows[1].z);
    const Vec3d up(rows[2].x, rows[2].y, rows[2].z);
    CHECK(Near(axisX.Length(), 1.0, 1.0e-6) && math::Abs(Dot(axisX, axisY)) < 1.0e-6);
    CHECK((Cross(axisX, axisY) - up).Length() < 1.0e-6);
    const Vec3d fromCenter = camera * 1.0e-5 - layer.centerKm;
    CHECK((up - fromCenter * (1.0 / fromCenter.Length())).Length() < 1.0e-6);
    // 층에 들어선 자리에서 재는 방식은 시작 거리 350km가 맵의 반 변이고, 걷는 길이는 50km다.
    CHECK(Near(rows[0].w, 350.0, 1.0e-6) && Near(rows[2].w, 50.0, 1.0e-6));
    CHECK(Near(rows[1].w, fromCenter.Length(), 1.0e-6));
    const double height = fromCenter.Length();
    CHECK(
        Near(rows[3].x, (layer.bottomRadiusKm - height) * (layer.bottomRadiusKm + height), 1.0e-6));
    CHECK(Near(rows[3].y, (layer.topRadiusKm - height) * (layer.topRadiusKm + height), 1.0e-6));
    CHECK(rows[3].z == 0.25f && rows[3].w == 64.0f);
    // 둘째 대기 광원은 없다.
    CHECK(rows[4].x == 3.0f && rows[4].y == -1.0f);
}

// 카메라에서 재는 방식은 짧은 쪽이 맵의 크기이고, 구름을 지나는 대기가 없거나 두께나 거리가 없으면
// 구름도 없다.
TEST(PathTracingVolumes_LimitsTheClouds) {
    VolumeLights lights;
    lights.air.present = true;
    REQUIRE(lights.Apply());
    render::RenderVolumetricCloudDesc cloud;
    cloud.present = true;
    cloud.tracingMaxDistanceMode =
        render::RenderVolumetricCloudTracingMaxDistanceMode::DistanceFromPointOfView;
    PathTracingSettings settings;
    const int32 directional[2] = {0, -1};
    const auto cloudsOf = [&](bool atmosphere) noexcept {
        PathTracingVolumes volumes;
        volumes.atmosphere = atmosphere;
        render::SetPathTracingClouds(
            lights.table, render::VolumetricCloudLayerOf(cloud, lights.table.SkyAtmosphere()),
            Vec3d(), directional, settings, volumes);
        return volumes;
    };
    const PathTracingVolumes volumes = cloudsOf(true);
    REQUIRE(volumes.clouds);
    const shader::ShaderFloat4* const rows = &volumes.rows[render::PathVolumeCloudRow];
    CHECK(Near(rows[0].w, 50.0, 1.0e-6) && Near(rows[2].w, 100.0, 1.0e-6));
    // 구름 그림자를 드리우지 않는 광원이다.
    CHECK(rows[4].x == -1.0f && rows[4].y == -1.0f);

    CHECK(!cloudsOf(false).clouds);
    cloud.tracingMaxDistanceKm = 0.0f;
    CHECK(!cloudsOf(true).clouds);
    cloud.tracingMaxDistanceKm = 50.0f;
    cloud.layerHeightKm = 0.0f;
    CHECK(!cloudsOf(true).clouds);
}

} // namespace path_tracing_volumes_tests_file

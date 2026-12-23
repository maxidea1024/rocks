// 볼륨 구름의 그림자·하늘 AO와 먼 표면의 합성
// 시험이다(Docs/Design/Ignis 14.13.5·14.13.6·14.13.10절): 그림자 맵이 하늘·구름·먼 벽을 어둡게 함,
// 층의 앞·안·뒤에 있는 표면, sky 재질 돔, 반투명.
#include "IgnisSkyCloudFixture.h"

#include <Base/InitializerList.h>

using namespace rocks;
namespace bake_sky_cloud_shadow_tests_file {

using namespace rocks::editor_set_test;
using namespace rocks::ignis_test;
using namespace rocks::ignis_extract_test;

constexpr AssetId GlowId = TestMaterialId(200);
constexpr AssetId MatteId = TestMaterialId(201);
constexpr LinearColor Glow(8.0f, 4.0f, 2.0f);
constexpr LinearColor Matte(0.75f, 0.5f, 0.25f);
// 맵을 작게 해 시험을 줄인다(512의 1/4).
constexpr float SmallMap = 0.25f;
constexpr double Pi = 3.14159265358979;

struct ShadowScene {
    explicit ShadowScene(bool hasAtmosphere) noexcept {
        if (!fixture.ready || !MakeConstantCloud(fixture)) {
            return;
        }

        parts.cloud = fixture.AddCloud();
        parts.suns[0] = fixture.AddSun(ComponentMobility::Static, 0, SunIntensity, -50.0);
        if (hasAtmosphere) {
            parts.atmosphere = fixture.AddAtmosphere();
        }

        ready = !parts.cloud.IsNull() && !parts.suns[0].IsNull();
    }

    bool CastCloudShadows(uint32 sun, bool casts, float strength = 1.0f) noexcept {
        return fixture.EditSun(
            parts.suns[sun], [&](DirectionalLightComponent& light) noexcept -> Result<void> {
                if (auto scale = light.SetCloudShadowMapResolutionScale(SmallMap); !scale) {
                    return scale;
                }

                if (auto set = light.SetCloudShadowStrength(strength); !set) {
                    return set;
                }

                return light.SetCastCloudShadows(casts);
            });
    }

    CloudFixture fixture;
    CloudSceneParts parts;
    bool ready = false;
};

// 위를 가리키는 texel의 값이다. 없으면 음수다.
Vec3d ZenithValue(SkyFixture& fixture) noexcept {
    BakeExtractResult result;
    if (!fixture.Extract(result)) {
        return Vec3d(-1.0, -1.0, -1.0);
    }

    const BakeSky* sky = CapturedSky(result);
    return sky != nullptr ? SkyValue(*sky, Vec3d::UnitZ()) : Vec3d(-1.0, -1.0, -1.0);
}

// 같은 texel을 고르게 나눈 방향들에서 값(방향, 위쪽 평면까지의 거리 배율)을 평균한다.
template <typename Value>
Vec3d ZenithAverage(Value&& valueOf) noexcept {
    constexpr uint32 Side = 8;
    const SkyTexel texel = NearestSkyTexel(SkyCubeSize, Vec3d::UnitZ());
    Vec3d sum;
    for (uint32 index = 0; index < Side * Side; ++index) {
        const SkyTexel part{texel.face, texel.x * Side + index % Side,
                            texel.y * Side + index / Side};
        const Vec3d direction = part.Direction(SkyCubeSize * Side);
        sum = sum + valueOf(direction, 1.0 / direction.z);
    }

    return sum / (Side * Side);
}

// 높이 bottom(cm)에서 아래를 보는 넓은 판이다.
ObjectHandle AddCeiling(SkyFixture& fixture, double bottom, AssetId material) noexcept {
    constexpr double Thickness = 100.0;
    const double side = bottom * 4.0;
    return fixture.AddBox(Vec3d(0.0, 0.0, bottom + Thickness * 0.5), Vec3d(side, side, Thickness),
                          material);
}

// 그림자 맵: 광원마다 켜고, 세기를 바꾸고, 하늘 AO를 켠 cube가 참조와 같다. 세기 0은 끔과 같다.
TEST(BakeSkyCloudShadow_Maps) {
    ShadowScene scene(true);
    REQUIRE(scene.ready);
    CloudFixture& fixture = scene.fixture;
    scene.parts.suns[1] =
        fixture.AddSun(ComponentMobility::Movable, 1, SunIntensity * 0.5f, -70.0, 120.0);
    REQUIRE(!scene.parts.suns[1].IsNull());
    BakeExtractResult off;
    REQUIRE(fixture.Extract(off).IsOk());
    REQUIRE(CapturedSky(off) != nullptr);
    for (const uint32 sun : {0u, 1u}) {
        printf("  sun %u\n", sun);
        REQUIRE(scene.CastCloudShadows(sun, true));
        CHECK(CaptureMatches(fixture, scene.parts));
        REQUIRE(scene.CastCloudShadows(sun, true, 0.5f));
        CHECK(CaptureMatches(fixture, scene.parts));
        BakeExtractResult lit;
        REQUIRE(fixture.Extract(lit).IsOk());
        REQUIRE(CapturedSky(lit) != nullptr);
        CHECK(!SameFaces(*CapturedSky(lit), *CapturedSky(off)));

        REQUIRE(scene.CastCloudShadows(sun, true, 0.0f));
        BakeExtractResult weak;
        REQUIRE(fixture.Extract(weak).IsOk());
        REQUIRE(CapturedSky(weak) != nullptr);
        CHECK(SameFaces(*CapturedSky(weak), *CapturedSky(off)));
    }

    printf("  sky occlusion\n");
    REQUIRE(fixture.EditSky([](SkyLightComponent& sky) noexcept -> Result<void> {
        if (auto scale = sky.SetCloudAmbientOcclusionMapResolutionScale(SmallMap); !scale) {
            return scale;
        }

        return sky.SetCloudAmbientOcclusion(true);
    }));
    CHECK(CaptureMatches(fixture, scene.parts));
}

// 먼 벽의 directional 직접광은 구름 그림자를 받는다. 맵이 없으면 받지 않는다.
TEST(BakeSkyCloudShadow_FarWall) {
    // 벽이 덮은 +X 방향의 값이다.
    const auto wallValue = [](SkyFixture& fixture) noexcept {
        BakeExtractResult result;
        const bool extracted = fixture.Extract(result).IsOk();
        const BakeSky* sky = extracted ? CapturedSky(result) : nullptr;
        return sky != nullptr ? SkyValue(*sky, Vec3d::UnitX()) : Vec3d(-1.0, -1.0, -1.0);
    };
    ShadowScene scene(false);
    REQUIRE(scene.ready);
    CloudFixture& fixture = scene.fixture;
    REQUIRE(
        (MakeSkyMaterial(fixture, MatteId, "/Game/Ignis/M_SkyMatte", Matte, LinearColor::Black()) &&
         !fixture.AddFarWall(MatteId).IsNull()));
    const render::RenderLightDesc sun = SunDescOf(fixture, scene.parts.suns[0]);
    const Vec3d lit = ToVec3d(Matte) * sun.color * (-sun.direction.x / Pi);
    CHECK(NearRelative(wallValue(fixture), lit, 1.0e-3));

    for (const float strength : {1.0f, 0.5f}) {
        REQUIRE(scene.CastCloudShadows(0, true));
        REQUIRE(fixture.EditSun(scene.parts.suns[0], [&](DirectionalLightComponent& l) noexcept {
            return l.SetCloudShadowOnSurfaceStrength(strength);
        }));
        CloudReference reference(fixture.env.allocator, &ConstantCloudFormula);
        REQUIRE(reference.Prepare(fixture, scene.parts,
                                  [](render::VolumetricCloudTraceInput&) noexcept {}));
        const double transmittance =
            reference.SurfaceTransmittance(0, Vec3d(FarDistance, 0.0, 0.0));
        printf("  transmittance %g\n", transmittance);
        CHECK((transmittance > 0.0 && transmittance < 0.9));
        CHECK(NearRelative(wallValue(fixture), lit * transmittance, 2.0e-3));
    }
}

// 층의 앞·안·뒤에 있는 발광 판이다. 앞이면 구름이 없고, 뒤면 하늘까지 추적한 구름이 덮고, 안이면 그
// 깊이로 직접 추적한 값에 가깝고 멀수록 어둡다.
TEST(BakeSkyCloudShadow_Cut) {
    for (const bool hasAir : {false, true}) {
        ShadowScene scene(hasAir);
        REQUIRE(scene.ready);
        CloudFixture& fixture = scene.fixture;
        REQUIRE(
            MakeSkyMaterial(fixture, GlowId, "/Game/Ignis/M_SkyGlow", LinearColor::Black(), Glow));
        if (hasAir) {
            scene.parts.fog = fixture.AddFog(FogHeight, DenseFog);
            REQUIRE(!scene.parts.fog.IsNull());
        }

        const ObjectHandle ceiling = AddCeiling(fixture, 10.0 * KmToCm, GlowId);
        REQUIRE(!ceiling.IsNull());
        CloudReference reference(fixture.env.allocator, &ConstantCloudFormula);
        REQUIRE(reference.Prepare(fixture, scene.parts,
                                  [](render::VolumetricCloudTraceInput&) noexcept {}));
        double previous = NumericLimits<double>::Max();
        for (const double heightKm : {1.0, 2.5, 3.0, 3.5, 4.0, 4.5, 8.0}) {
            REQUIRE(
                fixture.Edit<StaticMeshComponent>(ceiling, [&](StaticMeshComponent& mesh) noexcept {
                    return mesh.SetRelativeLocation(Vec3d(0.0, 0.0, heightKm * KmToCm + 50.0));
                }));
            const Vec3d value = ZenithValue(fixture);
            const bool isInside =
                heightKm > CloudBottomKm && heightKm < CloudBottomKm + CloudHeightKm;
            const Vec3d expected =
                ZenithAverage([&](const Vec3d& direction, double scale) noexcept {
                    return reference.Through(direction, heightKm * KmToCm * scale, ToVec3d(Glow));
                });
            printf("  air %d height %g km\n", hasAir ? 1 : 0, heightKm);
            CHECK(NearRelative(value, expected, isInside ? 2.0e-2 : 3.0e-3));
            if (!hasAir) {
                CHECK(value.x <= previous);
                previous = value.x;
            }
        }
    }
}

// sky 재질의 돔은 거리와 관계없이 구름이 앞에 덮인다.
TEST(BakeSkyCloudShadow_SkyDome) {
    ShadowScene scene(true);
    REQUIRE(scene.ready);
    CloudFixture& fixture = scene.fixture;
    scene.parts.fog = fixture.AddFog(FogHeight, DenseFog);
    REQUIRE((!scene.parts.fog.IsNull() &&
             MakeSkyMaterial(fixture, GlowId, "/Game/Ignis/M_SkyGlow", LinearColor::Black(), Glow,
                             [](Material& material) noexcept { material.traits.isSky = true; })));
    const ObjectHandle ceiling = AddCeiling(fixture, 20.0 * KmToCm, GlowId);
    REQUIRE(!ceiling.IsNull());
    const Vec3d far20 = ZenithValue(fixture);
    REQUIRE(fixture.Edit<StaticMeshComponent>(ceiling, [&](StaticMeshComponent& mesh) noexcept {
        return mesh.SetRelativeLocation(Vec3d(0.0, 0.0, 1.0 * KmToCm));
    }));
    CHECK(far20.x > 0.0);
    CHECK(NearRelative(ZenithValue(fixture), far20, 1.0e-5));
}

// 층 앞의 더하는 유리는 구름 위에 그대로 더해지고, 층 뒤의 유리는 구름이 가린다.
TEST(BakeSkyCloudShadow_Translucent) {
    ShadowScene scene(false);
    REQUIRE(scene.ready);
    CloudFixture& fixture = scene.fixture;
    const Vec3d empty = ZenithValue(fixture);
    REQUIRE(MakeSkyMaterial(
        fixture, GlowId, "/Game/Ignis/M_SkyGlow", LinearColor::Black(), Glow,
        [](Material& material) noexcept { material.traits.blendMode = BlendMode::Additive; }));
    CloudReference reference(fixture.env.allocator, &ConstantCloudFormula);
    REQUIRE(reference.Prepare(fixture, scene.parts,
                              [](render::VolumetricCloudTraceInput&) noexcept {}));
    const ObjectHandle glass = AddCeiling(fixture, 1.0 * KmToCm, GlowId);
    REQUIRE(!glass.IsNull());
    CHECK(NearRelative(ZenithValue(fixture), empty + ToVec3d(Glow), 1.0e-3));

    REQUIRE(fixture.Edit<StaticMeshComponent>(glass, [&](StaticMeshComponent& mesh) noexcept {
        return mesh.SetRelativeLocation(Vec3d(0.0, 0.0, 10.0 * KmToCm));
    }));
    const Vec3d transmittance = ZenithAverage([&](const Vec3d& direction, double scale) noexcept {
        double value = 1.0;
        (void)reference.Front(direction, 10.0 * KmToCm * scale, value);
        return Vec3d(value, value, value);
    });
    CHECK((transmittance.x > 0.0 && transmittance.x < 0.9));
    CHECK(NearRelative(ZenithValue(fixture), empty + ToVec3d(Glow) * transmittance, 3.0e-3));
}

} // namespace bake_sky_cloud_shadow_tests_file

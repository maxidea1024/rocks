// CapturedScene 하늘의 먼 기하 시험이다(Docs/Design/Ignis 14.12.5·14.12.6·14.12.8절): 문턱, 덮은
// 비율, 빛을 받는 벽, 대상 고르기, 하늘 전용 물체 떼어 내기, 대기·안개 너머의 표면, 레벨 지문,
// 취소, 스케줄러와 무관함.
#include "ExtractBothWays.h"
#include "IgnisSkyDomeFixture.h"
#include "IgnisSplineMeshFixture.h"

#include <Base/InitializerList.h>
#include <Core/CancelToken.h>
#include <Task/WorkerScheduler.h>
#include <WorldIntegration/Components/SkeletalMeshComponent.generated.h>
#include <WorldIntegration/Components/SkeletalMeshComponent.h>

using namespace rocks;
namespace bake_sky_geometry_tests_file {

using namespace rocks::editor_set_test;
using namespace rocks::ignis_test;
using namespace rocks::ignis_extract_test;

constexpr double ValueTolerance = 1.0e-3;
// SpecifiedCubemap 하늘은 half로 반올림한다(14.8.4절). 그 상대 오차의 상한이다(2^-11).
constexpr double HalfTolerance = 1.0 / 2048.0;
constexpr double Pi = 3.14159265358979;
constexpr AssetId GlowId = TestMaterialId(200);
constexpr AssetId MatteId = TestMaterialId(201);
constexpr AssetId OtherId = TestMaterialId(202);
constexpr LinearColor Glow(2.0f, 1.0f, 0.5f);
constexpr LinearColor Matte(0.75f, 0.5f, 0.25f);

Vec3d ToVector(const LinearColor& color) noexcept {
    return Vec3d(color.r, color.g, color.b);
}

bool MakeGlow(Fixture& fixture) noexcept {
    return MakeSkyMaterial(fixture, GlowId, "/Game/Ignis/M_SkyGlow", LinearColor::Black(), Glow);
}

// 벽이 덮은 +X 방향 texel의 값이다. 하늘이 없으면 음수다.
Vec3d WallValue(const BakeExtractResult& result) noexcept {
    const BakeSky* sky = CapturedSky(result);
    return sky != nullptr ? SkyValue(*sky, Vec3d::UnitX()) : Vec3d(-1.0, -1.0, -1.0);
}

bool ExtractsTo(SkyFixture& fixture, const Vec3d& expected) noexcept {
    BakeExtractResult result;
    return fixture.Extract(result).IsOk() &&
           NearRelative(WallValue(result), expected, ValueTolerance);
}

bool ExtractLevels(SkyFixture& fixture, bool evaluateSurfaces, BakeExtractResult& out) noexcept {
    BakeExtractOptions options = fixture.Options();
    options.evaluateSurfaces = evaluateSurfaces;
    return ExtractBothWays(fixture.GetWorld(), options, out, fixture.cache).IsOk() &&
           out.status == BakeExtractStatus::Ok && out.levelFingerprints.Size() == 1;
}

// 문턱: 벽의 앞면이 문턱 바로 밖이면 보이고, 안이면 근평면이 잘라 보이지 않는다(남은 것은 한면
// 표면의 뒷면뿐이다). 면의 모서리 방향에서도 거리는 평면까지다. 0이면 5 cm다.
TEST(BakeSkyGeometry_Threshold) {
    constexpr double CloseDistance = 6.0;
    SkyFixture fixture;
    REQUIRE((fixture.ready && MakeGlow(fixture)));
    const ObjectHandle wall = fixture.AddFarWall(GlowId);
    REQUIRE(!wall.IsNull());
    const auto setThreshold = [&](double threshold) noexcept {
        return fixture.EditSky([&](SkyLightComponent& sky) noexcept {
            return sky.SetSkyDistanceThreshold(static_cast<float>(threshold));
        });
    };
    for (const double offset : {-1.0, 1.0}) {
        REQUIRE(setThreshold(FarDistance + offset));
        BakeExtractResult result;
        REQUIRE(fixture.Extract(result).IsOk());
        const BakeSky* sky = CapturedSky(result);
        REQUIRE(sky != nullptr);
        bool same = true;
        ForEachSkyTexel(SkyCubeSize, [&](const SkyTexel& texel) noexcept {
            const Vec3d direction = texel.Direction(SkyCubeSize);
            const double axis = math::Max(math::Abs(direction.y), math::Abs(direction.z));
            if (direction.x > axis) {
                same =
                    same && NearRelative(SkyValue(*sky, texel),
                                         offset < 0.0 ? ToVector(Glow) : Vec3d(), ValueTolerance);
            }
        });
        CHECK(same);
    }

    REQUIRE(setThreshold(0.0));
    REQUIRE(fixture.Edit<StaticMeshComponent>(wall, [&](StaticMeshComponent& value) noexcept {
        return value.SetRelativeLocation(Vec3d(CloseDistance + FarThickness * 0.5, 0.0, 0.0));
    }));
    CHECK(ExtractsTo(fixture, ToVector(Glow)));
}

// texel의 절반을 덮는 벽은 값도 절반이다(표본은 texel을 정사각 칸으로 나눠 칸마다 하나다).
TEST(BakeSkyGeometry_Coverage) {
    // +X 면에서 y / x = 1 / 16이 texel 하나의 가운데다.
    constexpr double Edge = FarDistance / SkyCubeSize;
    SkyFixture fixture;
    REQUIRE((fixture.ready && MakeGlow(fixture)));
    REQUIRE(!fixture
                 .AddBox(Vec3d(FarDistance + FarThickness * 0.5, Edge - FarSize * 0.5, 0.0),
                         Vec3d(FarThickness, FarSize, FarSize), GlowId)
                 .IsNull());
    BakeExtractResult result;
    REQUIRE(fixture.Extract(result).IsOk());
    const BakeSky* sky = CapturedSky(result);
    REQUIRE(sky != nullptr);
    constexpr double Step = 2.0 / SkyCubeSize;
    const auto at = [&](double y) noexcept {
        return SkyValue(*sky, Vec3d(1.0, y, Step * 0.5).NormalizedOr(Vec3d::UnitX()));
    };
    CHECK(NearRelative(at(Step * 0.5), ToVector(Glow) * 0.5, ValueTolerance));
    CHECK(NearRelative(at(-Step * 0.5), ToVector(Glow), ValueTolerance));
    CHECK(NearRelative(at(Step * 1.5), Vec3d(), ValueTolerance));
}

// 빛을 받는 벽: albedo × 조도 × cos / π다. sky light는 벽을 비추지 않는다(안개 하늘이 있어도
// 반사광이 늘지 않는다). captureEmissiveOnly면 발광만이다.
TEST(BakeSkyGeometry_LitWall) {
    SkyFixture fixture;
    REQUIRE((fixture.ready && MakeSkyMaterial(fixture, MatteId, "/Game/Ignis/M_SkyMatte", Matte,
                                              LinearColor(0.0f, 0.0f, 0.125f))));
    REQUIRE(!fixture.AddFarWall(MatteId).IsNull());
    const ObjectHandle sun = fixture.AddSun(ComponentMobility::Static, -1);
    REQUIRE(!sun.IsNull());
    const render::RenderLightDesc desc = SunDescOf(fixture, sun);
    const double cosine = -desc.direction.x;
    REQUIRE(cosine > 0.5);
    const Vec3d emissive(0.0, 0.0, 0.125);
    const Vec3d lit =
        Vec3d(Matte.r * desc.color.x, Matte.g * desc.color.y, Matte.b * desc.color.z) *
        (cosine / Pi);
    CHECK(ExtractsTo(fixture, emissive + lit));

    // 광원의 간접 배율은 보이는 표면의 직접광과 무관하다.
    REQUIRE(
        fixture.Edit<DirectionalLightComponent>(sun, [](DirectionalLightComponent& light) noexcept {
            return light.SetIndirectLightingIntensity(5.0f);
        }));
    CHECK(ExtractsTo(fixture, emissive + lit));

    REQUIRE(fixture.EditSky(
        [](SkyLightComponent& sky) noexcept { return sky.SetCaptureEmissiveOnly(true); }));
    CHECK(ExtractsTo(fixture, emissive));
}

// Static sky light는 Static 물체와 굽는 광원만, Stationary는 Movable도 본다.
TEST(BakeSkyGeometry_Mobility) {
    for (const bool isStationary : {false, true}) {
        SkyFixture fixture(isStationary ? ComponentMobility::Stationary
                                        : ComponentMobility::Static);
        REQUIRE((fixture.ready &&
                 MakeSkyMaterial(fixture, MatteId, "/Game/Ignis/M_SkyMatte", Matte, Glow)));
        const ObjectHandle wall = fixture.AddFarWall(MatteId, ComponentMobility::Movable);
        const ObjectHandle sun = fixture.AddSun(ComponentMobility::Movable, -1);
        REQUIRE((!wall.IsNull() && !sun.IsNull()));
        const render::RenderLightDesc desc = SunDescOf(fixture, sun);
        const Vec3d lit =
            Vec3d(Matte.r * desc.color.x, Matte.g * desc.color.y, Matte.b * desc.color.z) *
            (-desc.direction.x / Pi);
        CHECK(ExtractsTo(fixture, isStationary ? ToVector(Glow) + lit : Vec3d()));

        REQUIRE(fixture.Edit<StaticMeshComponent>(wall, [](StaticMeshComponent& value) noexcept {
            value.SetMobility(ComponentMobility::Static);
            return Result<void>::Success();
        }));
        CHECK(ExtractsTo(fixture, isStationary ? ToVector(Glow) + lit : ToVector(Glow)));

        BakeExtractResult result;
        REQUIRE(fixture.Extract(result).IsOk());
        CHECK(result.scene.lights.IsEmpty());
        CHECK(result.scene.instances.Size() == 1);
    }
}

// 보임 플래그: visibleInReflectionCaptures·renderInMainPass·visible 가운데 하나라도 꺼지면 없다.
// 그림자를 끈 물체는 보인다. ISM은 인스턴스마다 본다.
TEST(BakeSkyGeometry_VisibleFlags) {
    SkyFixture fixture;
    REQUIRE((fixture.ready && MakeGlow(fixture)));
    const ObjectHandle wall = fixture.AddFarWall(GlowId);
    REQUIRE(!wall.IsNull());
    enum class Flag : uint8 {
        ReflectionCaptures,
        MainPass,
        Visible,
        CastShadow
    };
    for (const Flag flag :
         {Flag::ReflectionCaptures, Flag::MainPass, Flag::Visible, Flag::CastShadow}) {
        const auto set = [&](bool value) noexcept {
            return fixture.Edit<StaticMeshComponent>(
                wall, [&](StaticMeshComponent& component) noexcept {
                    switch (flag) {
                    case Flag::ReflectionCaptures:
                        component.SetVisibleInReflectionCaptures(value);
                        break;
                    case Flag::MainPass:
                        component.SetRenderInMainPass(value);
                        break;
                    case Flag::Visible:
                        component.SetVisibility(value);
                        break;
                    case Flag::CastShadow:
                        component.SetCastShadow(value);
                        break;
                    }

                    return Result<void>::Success();
                });
        };
        REQUIRE(set(false));
        printf("  flag %u\n", static_cast<uint32>(flag));
        CHECK(ExtractsTo(fixture, flag == Flag::CastShadow ? ToVector(Glow) : Vec3d()));
        REQUIRE(set(true));
    }

    REQUIRE(fixture.Edit<StaticMeshComponent>(wall, [](StaticMeshComponent& component) noexcept {
        component.SetVisibility(false);
        return Result<void>::Success();
    }));
    // 문턱 안의 인스턴스와 밖의 인스턴스다.
    const Transform instances[] = {Transform(Quatd::Identity(), Vec3d(), Vec3d(10.0, 10.0, 10.0)),
                                   Transform(Quatd::Identity(),
                                             Vec3d(FarDistance + FarThickness * 0.5, 0.0, 0.0),
                                             Vec3d(FarThickness, FarSize, FarSize))};
    const ObjectHandle ism =
        fixture.SpawnIsm(fixture.scene.level, Vec3d(), Span<const Transform>(instances, 2));
    REQUIRE(!ism.IsNull());
    SoftObjectRef<MaterialBase> glow(fixture.env.allocator);
    REQUIRE(glow.TryAssign(GlowId, "").IsOk());
    REQUIRE(fixture.Edit<InstancedStaticMeshComponent>(
        ism, [&](InstancedStaticMeshComponent& component) noexcept {
            return component.SetMaterial(0, glow);
        }));
    CHECK(ExtractsTo(fixture, ToVector(Glow)));
}

// 다루지 않는 종류의 물체가 문턱 밖에 있으면 IGN036 detail 1, 하늘 전용 메시를 열 수 없으면
// detail 2다. 둘 다 Warning이고 나머지는 그대로 찍는다.
TEST(BakeSkyGeometry_SkippedPrimitives) {
    SkyFixture fixture(ComponentMobility::Stationary);
    REQUIRE((fixture.ready && MakeGlow(fixture)));
    REQUIRE(!fixture.AddFarWall(GlowId).IsNull());
    auto actor = fixture.GetWorld().SpawnActor<Actor>(fixture.NextSpawn(Transform()));
    REQUIRE(static_cast<bool>(actor));
    auto skeletal = fixture.GetWorld().AddComponent<SkeletalMeshComponent>(actor.Value());
    REQUIRE(static_cast<bool>(skeletal));
    const ObjectHandle missing = fixture.AddBox(Vec3d(-FarDistance, 0.0, 0.0), Vec3d(1.0, 1.0, 1.0),
                                                GlowId, ComponentMobility::Movable);
    REQUIRE(!missing.IsNull());
    SoftObjectRef<StaticMesh> missingMesh(fixture.env.allocator);
    REQUIRE(missingMesh.TryAssign(MissingMesh, "").IsOk());
    REQUIRE(fixture.Edit<StaticMeshComponent>(missing, [&](StaticMeshComponent& value) noexcept {
        return value.SetStaticMesh(missingMesh);
    }));

    BakeExtractResult result;
    REQUIRE(fixture.Extract(result).IsOk());
    CHECK(NearRelative(WallValue(result), ToVector(Glow), ValueTolerance));
    CHECK(CountCode(result, IgnisDiagnosticCode::SkyCapturePrimitiveSkipped) == 2);
    CHECK(HasDiagnostic(result, IgnisDiagnosticCode::SkyCapturePrimitiveSkipped, 1,
                        IgnisDiagnosticSeverity::Warning, fixture.KeyOf(skeletal.Value())));
    CHECK(HasDiagnostic(result, IgnisDiagnosticCode::SkyCapturePrimitiveSkipped, 2,
                        IgnisDiagnosticSeverity::Warning, fixture.KeyOf(missing)));
}

// 하늘 전용 물체는 cube에만 남는다: 있는 장면과 없는 장면에서 cube를 뺀 나머지가 byte까지 같고,
// 진단도 같다. 굽는 물체와 메시·머티리얼을 나눠 쓰는 것과 혼자 쓰는 것을 함께 둔다.
TEST(BakeSkyGeometry_SkyOnlyRemoved) {
    BakeExtractResult results[2];
    for (uint32 round = 0; round < 2; ++round) {
        SkyFixture fixture(ComponentMobility::Stationary);
        REQUIRE((fixture.ready && MakeGlow(fixture) &&
                 MakeSkyMaterial(fixture, MatteId, "/Game/Ignis/M_SkyMatte", Matte,
                                 LinearColor::Black())));
        REQUIRE(
            (!fixture.AddBox(Vec3d(0.0, 0.0, -30.0), Vec3d(50.0, 50.0, 10.0), MatteId).IsNull() &&
             !fixture.AddBox(Vec3d(0.0, -FarDistance, 0.0), Vec3d(50.0, 10.0, 50.0), MatteId)
                  .IsNull()));
        if (round == 1) {
            fixture.nextObject = 0;
            REQUIRE(!fixture.AddFarWall(GlowId, ComponentMobility::Movable).IsNull());
            fixture.nextObject = 100;
            REQUIRE((!fixture
                          .AddBox(Vec3d(-FarDistance, 0.0, 0.0), Vec3d(10.0, 50.0, 50.0), MatteId,
                                  ComponentMobility::Movable)
                          .IsNull() &&
                     !fixture.AddSun(ComponentMobility::Movable, -1).IsNull()));
        }

        REQUIRE(fixture.Extract(results[round]).IsOk());
        REQUIRE(CapturedSky(results[round]) != nullptr);
    }

    CHECK(!SameFaces(*CapturedSky(results[0]), *CapturedSky(results[1])));
    CHECK(results[1].scene.instances.Size() == 2);
    CHECK(results[1].scene.meshes.Size() == 1);
    CHECK(results[1].scene.materialCombos.Size() == 1);
    CHECK(results[1].scene.lights.IsEmpty());
    CHECK(results[1].instanceFingerprints.Size() == results[1].scene.instances.Size());
    CHECK(results[1].instanceOwners.Size() == results[1].scene.instances.Size());
    CHECK(results[0].diagnostics.Size() == results[1].diagnostics.Size());
    for (const BakeInstance& instance : results[1].scene.instances) {
        CHECK(!HasFlag(instance, BakeInstanceFlags::SkyCapture));
    }

    const ContentHash expected = RevisionOf(results[0]);
    results[1].scene.sky = Move(results[0].scene.sky);
    CHECK(RevisionOf(results[1]) == expected);
}

// 하늘 전용으로만 쓰는 휜 모양은 굽는 모양의 번호를 바꾸지 않는다.
TEST(BakeSkyGeometry_SkyOnlyShapesLeaveNoGap) {
    constexpr uint32 MovableShapes = 6;
    BakeExtractResult results[2];
    for (uint32 round = 0; round < 2; ++round) {
        SkyFixture fixture(ComponentMobility::Stationary);
        REQUIRE((fixture.ready && MakeGlow(fixture)));
        SoftObjectRef<MaterialBase> material(fixture.env.allocator);
        REQUIRE(material.TryAssign(GlowId, "").IsOk());
        const auto spawn = [&](uint64 id, double roll, ComponentMobility mobility) noexcept {
            SplineMeshParams params = RampSpline();
            params.endRoll = roll;
            const ObjectHandle spline = SpawnSplineMesh(fixture, fixture.scene, params, id);
            return !spline.IsNull() && fixture.Edit<SplineMeshComponent>(
                                           spline, [&](SplineMeshComponent& value) noexcept {
                                               value.SetMobility(mobility);
                                               return value.SetMaterial(0, material);
                                           });
        };
        REQUIRE(
            (spawn(1, 0.1, ComponentMobility::Static) && spawn(2, 0.2, ComponentMobility::Static)));
        for (uint32 shape = 0; round == 1 && shape < MovableShapes; ++shape) {
            REQUIRE(spawn(10 + shape, 0.3 + 0.1 * shape, ComponentMobility::Movable));
        }

        REQUIRE(fixture.Extract(results[round]).IsOk());
        REQUIRE(CapturedSky(results[round]) != nullptr);
        REQUIRE(results[round].scene.meshes.Size() == 2);
        CHECK(results[round].scene.meshes[0].variant == 1);
        CHECK(results[round].scene.meshes[1].variant == 2);
    }

    CHECK(!SameFaces(*CapturedSky(results[0]), *CapturedSky(results[1])));
    const ContentHash expected = RevisionOf(results[0]);
    results[1].scene.sky = Move(results[0].scene.sky);
    CHECK(RevisionOf(results[1]) == expected);
}

// 모두 하늘 전용이면 원점은 0이고 인스턴스가 없다.
TEST(BakeSkyGeometry_OnlySkyObjects) {
    SkyFixture fixture(ComponentMobility::Stationary);
    REQUIRE((fixture.ready && MakeGlow(fixture)));
    REQUIRE(!fixture.AddFarWall(GlowId, ComponentMobility::Movable).IsNull());
    BakeExtractResult result;
    REQUIRE(fixture.Extract(result).IsOk());
    CHECK(NearRelative(WallValue(result), ToVector(Glow), ValueTolerance));
    CHECK(result.scene.instances.IsEmpty());
    CHECK(result.scene.meshes.IsEmpty());
    CHECK(result.scene.materialCombos.IsEmpty());
    CHECK(result.scene.materialSurfaces.IsEmpty());
    CHECK(result.scene.origin == Vec3d());
}

// Error가 있는 장면은 하늘을 찍지 않고 Blocked로 끝난다.
TEST(BakeSkyGeometry_BlockedScene) {
    SkyFixture fixture(ComponentMobility::Stationary);
    REQUIRE((fixture.ready && MakeGlow(fixture)));
    REQUIRE((!fixture.AddFarWall(GlowId, ComponentMobility::Movable).IsNull() &&
             !fixture.AddFarWall(GlowId).IsNull()));
    REQUIRE(fixture.EditSettings([](WorldSettings& settings) noexcept {
        settings.lightBakeSettings.packedLightAndShadowMapTextureSize = BadTextureSize;
    }));
    BakeExtractResult result;
    REQUIRE(fixture.Extract(result).IsOk());
    CHECK(result.status == BakeExtractStatus::Blocked);
    CHECK(result.scene.instances.Size() == 1);
}

// 굽기용 배율과 스위치는 보이는 표면을 바꾸지 않는다(머티리얼 배율 0).
TEST(BakeSkyGeometry_MaterialBoosts) {
    SkyFixture fixture;
    REQUIRE(fixture.ready);
    REQUIRE(MakeSkyMaterial(fixture, GlowId, "/Game/Ignis/M_SkyGlow", LinearColor::Black(), Glow,
                            [](Material& material) noexcept {
                                material.lightBakeSettings.emissiveBoost = 0.0f;
                                material.lightBakeSettings.diffuseBoost = 0.0f;
                            }));
    const ObjectHandle wall = fixture.AddFarWall(GlowId);
    REQUIRE(!wall.IsNull());
    CHECK(ExtractsTo(fixture, ToVector(Glow)));
    REQUIRE(fixture.Edit<StaticMeshComponent>(wall, [](StaticMeshComponent& value) noexcept {
        LightBakePrimitiveSettings settings = value.LightBakeSettings();
        settings.useEmissiveForStaticLighting = false;
        settings.emissiveBoost = 0.0f;
        return value.SetLightBakeSettings(settings);
    }));
    CHECK(ExtractsTo(fixture, ToVector(Glow)));
}

// 대기·안개 너머의 벽은 렌더러 참조와 같다. 공중 원근 시작보다 가까우면 대기가 없고, sky 재질은
// 언제나 대기가 없다. 공중 원근의 구간은 카메라 볼륨과 대조한다.
TEST(BakeSkyGeometry_Medium) {
    // 지평선 아래에서도 지면이 바로 보이는 거리다. 더 멀면 볼륨의 구간이 지면에 접해 값이 끊긴다.
    constexpr double RemoteDistance = 1.0e6;
    constexpr double RemoteSize = 2.0e7;
    constexpr double TexelTolerance = 0.03;
    constexpr double VolumeTolerance = 0.1;
    for (const bool hasFog : {false, true}) {
        SkyFixture fixture;
        REQUIRE((fixture.ready && MakeGlow(fixture) &&
                 MakeConstantDome(fixture, OtherId, "/Game/Ignis/M_SkyDome", Glow)));
        const ObjectHandle atmosphere = fixture.AddAtmosphere();
        const ObjectHandle sun = fixture.AddSun(ComponentMobility::Static, 0);
        const ObjectHandle fog = hasFog ? fixture.AddFog(FogHeight,
                                                         [](HeightFogSettings& settings) noexcept {
                                                             DenseFog(settings);
                                                             settings.fogDensity = 0.0005f;
                                                             settings.fogHeightFalloff = 0.001f;
                                                         })
                                        : ObjectHandle{};
        const ObjectHandle remote =
            fixture.AddBox(Vec3d(RemoteDistance + RemoteSize * 0.5, 0.0, 0.0),
                           Vec3d(RemoteSize, RemoteSize, RemoteSize), GlowId);
        REQUIRE((!atmosphere.IsNull() && !sun.IsNull() && !remote.IsNull()));

        const render::RenderLightDesc sunDesc = SunDescOf(fixture, sun);
        const render::RenderLightDesc* const suns[2] = {&sunDesc, nullptr};
        SkyReference reference(fixture.env.allocator);
        REQUIRE(reference.Prepare(AtmosphereDescOf(fixture, atmosphere),
                                  hasFog ? FogDescOf(fixture, fog) : render::RenderHeightFogDesc(),
                                  suns, &sunDesc, Vec3d()));
        BakeExtractResult result;
        REQUIRE(fixture.Extract(result).IsOk());
        const BakeSky* sky = CapturedSky(result);
        REQUIRE(sky != nullptr);
        // 지평선 위와 아래다. 아래쪽 표면은 행성 표면보다 낮다.
        for (const double slope : {0.0, 0.3, -0.3}) {
            const SkyTexel seen = NearestSkyTexel(SkyCubeSize, Vec3d(1.0, 0.0, slope));
            const Vec3d ray = seen.Direction(SkyCubeSize);
            const double reach = RemoteDistance / ray.x;
            CHECK(NearRelative(SkyValue(*sky, seen), reference.Through(ray, reach, ToVector(Glow)),
                               TexelTolerance));
            if (hasFog) {
                continue;
            }

            Vec4d aerial;
            REQUIRE(reference.SampleAerialVolume(ray, reach, aerial));
            CHECK(aerial.w < 1.0);
            CHECK(NearRelative(SkyValue(*sky, seen),
                               Vec3d(aerial.x, aerial.y, aerial.z) + ToVector(Glow) * aerial.w,
                               VolumeTolerance));
        }

        const SkyTexel texel = NearestSkyTexel(SkyCubeSize, Vec3d::UnitX());
        const Vec3d direction = texel.Direction(SkyCubeSize);
        const double distance = RemoteDistance / direction.x;
        CHECK(reference.Through(direction, distance, ToVector(Glow)).x < Glow.r);

        Vec3d domeValue = ToVector(Glow);
        if (hasFog) {
            // 하늘 돔의 안개는 돔의 거리와 관계없다. 가까운 돔에서 두 거리의 값이 크게 다르다.
            REQUIRE(!fixture.AddFarWall(OtherId).IsNull());
            const render::HeightFogSample cover =
                reference.Fog(direction, render::HeightFogSkyDistance);
            CHECK(cover.transmittance <
                  0.75 * reference.Fog(direction, FarDistance / direction.x).transmittance);
            domeValue = cover.color + domeValue * cover.transmittance;
        } else {
            SoftObjectRef<MaterialBase> dome(fixture.env.allocator);
            REQUIRE(dome.TryAssign(OtherId, "").IsOk());
            REQUIRE(
                fixture.Edit<StaticMeshComponent>(remote, [&](StaticMeshComponent& value) noexcept {
                    return value.SetMaterial(0, dome);
                }));
        }

        BakeExtractResult domeResult;
        REQUIRE(fixture.Extract(domeResult).IsOk());
        REQUIRE(CapturedSky(domeResult) != nullptr);
        CHECK(NearRelative(SkyValue(*CapturedSky(domeResult), texel), domeValue, TexelTolerance));

        if (!hasFog) {
            // 시작 거리(기본 100 m)보다 가까운 벽이다.
            REQUIRE(!fixture.AddFarWall(GlowId).IsNull());
            CHECK(ExtractsTo(fixture, ToVector(Glow)));
        }
    }
}

// 하늘 앞의 반투명은 하늘에 더해진다.
TEST(BakeSkyGeometry_TranslucentOverSky) {
    SkyFixture fixture;
    REQUIRE(fixture.ready);
    const ObjectHandle fog = fixture.AddFog(FogHeight, DenseFog);
    REQUIRE(!fog.IsNull());
    BakeExtractResult empty;
    REQUIRE(fixture.Extract(empty).IsOk());
    const Vec3d behind = WallValue(empty);
    REQUIRE(MakeSkyMaterial(
        fixture, GlowId, "/Game/Ignis/M_SkyGlow", LinearColor::Black(), Glow,
        [](Material& material) noexcept { material.traits.blendMode = BlendMode::Additive; }));
    REQUIRE(!fixture.AddFarWall(GlowId).IsNull());
    BakeExtractResult result;
    REQUIRE(fixture.Extract(result).IsOk());
    const Vec3d value = WallValue(result);
    CHECK(value.x > behind.x);

    const render::RenderLightDesc* const none[2] = {nullptr, nullptr};
    SkyReference reference(fixture.env.allocator);
    REQUIRE(reference.Prepare({}, FogDescOf(fixture, fog), none, nullptr, Vec3d()));
    const Vec3d direction = NearestSkyTexel(SkyCubeSize, Vec3d::UnitX()).Direction(SkyCubeSize);
    const double through = reference.Fog(direction, FarDistance / direction.x).transmittance;
    CHECK(NearRelative(value, behind + ToVector(Glow) * through, ValueTolerance));
}

// 레벨 지문은 cube가 아니라 입력으로 만든다: 표면을 평가하지 않아도 같고, 입력을 하나씩 바꾸면
// 다르고, cube를 바꾸지 않는 값은 바꿔도 같다.
TEST(BakeSkyGeometry_Fingerprint) {
    SkyFixture fixture(ComponentMobility::Stationary);
    REQUIRE((fixture.ready && MakeGlow(fixture)));
    const ObjectHandle wall = fixture.AddFarWall(GlowId, ComponentMobility::Movable);
    const ObjectHandle sun = fixture.AddSun(ComponentMobility::Movable, 0);
    const ObjectHandle atmosphere = fixture.AddAtmosphere();
    const ObjectHandle fog = fixture.AddFog(FogHeight, DenseFog);
    REQUIRE((!fixture.AddBox(Vec3d(0.0, 0.0, -30.0), Vec3d(50.0, 50.0, 10.0), Materials.white)
                  .IsNull() &&
             !wall.IsNull() && !sun.IsNull() && !atmosphere.IsNull() && !fog.IsNull()));

    BakeExtractResult last;
    BakeExtractResult full;
    REQUIRE((ExtractLevels(fixture, false, last) && ExtractLevels(fixture, true, full)));
    CHECK(last.levelFingerprints[0] == full.levelFingerprints[0]);
    const auto step = [&](const char* name, bool isChanged, bool isEdited) noexcept {
        BakeExtractResult next;
        const bool passed = isEdited && ExtractLevels(fixture, false, next) &&
                            (last.levelFingerprints[0] == next.levelFingerprints[0]) == !isChanged;
        if (!passed) {
            printf("  %s: edited %d, expected change %d\n", name, isEdited ? 1 : 0,
                   isChanged ? 1 : 0);
        }

        CHECK(passed);
        if (passed) {
            last = Move(next);
        }
    };
    const auto editFog = [&](auto&& change) noexcept {
        return fixture.Edit<HeightFogComponent>(fog, [&](HeightFogComponent& value) noexcept {
            HeightFogSettings settings = value.Settings();
            change(settings);
            return value.SetSettings(settings);
        });
    };
    const auto editWall = [&](auto&& change) noexcept {
        return fixture.Edit<StaticMeshComponent>(wall, [&](StaticMeshComponent& value) noexcept {
            change(value);
            return Result<void>::Success();
        });
    };

    step("threshold", true, fixture.EditSky([](SkyLightComponent& sky) noexcept {
        return sky.SetSkyDistanceThreshold(SkyThreshold * 2.0f);
    }));
    step("position", true, fixture.EditSky([](SkyLightComponent& sky) noexcept {
        return sky.SetRelativeLocation(Vec3d(0.0, 0.0, 1.0));
    }));
    step("lower color", true, fixture.EditSky([](SkyLightComponent& sky) noexcept -> Result<void> {
        if (auto black = sky.SetLowerHemisphereIsBlack(true); !black) {
            return black;
        }

        return sky.SetLowerHemisphereColor(LinearColor(1.0f, 1.0f, 1.0f, 1.0f));
    }));
    step("lower alpha", true, fixture.EditSky([](SkyLightComponent& sky) noexcept {
        return sky.SetLowerHemisphereColor(LinearColor(1.0f, 1.0f, 1.0f, 0.5f));
    }));
    step("fog density", true,
         editFog([](HeightFogSettings& settings) noexcept { settings.fogDensity = 0.01f; }));
    step("volumetric fog", false, editFog([](HeightFogSettings& settings) noexcept {
             settings.volumetricFogExtinctionScale = 3.0f;
         }));
    step("fog hidden", true, editFog([](HeightFogSettings& settings) noexcept {
             settings.visibleInReflectionCaptures = false;
         }));
    step("hidden fog density", false,
         editFog([](HeightFogSettings& settings) noexcept { settings.fogDensity = 0.02f; }));
    step(
        "sun direction", true,
        fixture.Edit<DirectionalLightComponent>(sun, [](DirectionalLightComponent& light) noexcept {
            return light.SetRelativeRotation(Rotator<double>(-40.0, 0.0, 0.0).ToQuaternion());
        }));
    step("atmosphere", true,
         fixture.Edit<SkyAtmosphereComponent>(atmosphere,
                                              [](SkyAtmosphereComponent& value) noexcept {
                                                  SkyAtmosphereSettings settings = value.Settings();
                                                  settings.multiScatteringFactor = 0.5f;
                                                  return value.SetSettings(settings);
                                              }));
    step("movable wall", true, editWall([](StaticMeshComponent& value) noexcept {
             (void)value.SetRelativeLocation(Vec3d(FarDistance * 2.0, 0.0, 0.0));
         }));
    step("wall baked", true, editWall([](StaticMeshComponent& value) noexcept {
             value.SetMobility(ComponentMobility::Static);
         }));
    step("wall hidden", true, editWall([](StaticMeshComponent& value) noexcept {
             value.SetVisibleInReflectionCaptures(false);
         }));
    step("emissive only", true, fixture.EditSky([](SkyLightComponent& sky) noexcept {
        return sky.SetCaptureEmissiveOnly(true);
    }));
}

// 하늘을 바꾸지 않는 Movable 태양은 지문에 없다: 대기도 안개도 하늘에 보이는 표면도 없다.
TEST(BakeSkyGeometry_UnusedSun) {
    SkyFixture fixture(ComponentMobility::Stationary);
    REQUIRE((fixture.ready && MakeGlow(fixture)));
    const ObjectHandle sun = fixture.AddSun(ComponentMobility::Movable, 0);
    REQUIRE((!sun.IsNull() &&
             !fixture.AddBox(Vec3d(0.0, 0.0, -30.0), Vec3d(50.0, 50.0, 10.0), GlowId).IsNull()));
    BakeExtractResult first;
    REQUIRE(ExtractLevels(fixture, false, first));
    REQUIRE(
        fixture.Edit<DirectionalLightComponent>(sun, [](DirectionalLightComponent& light) noexcept {
            return light.SetRelativeRotation(Rotator<double>(-60.0, 0.0, 0.0).ToQuaternion());
        }));
    BakeExtractResult turned;
    REQUIRE(ExtractLevels(fixture, false, turned));
    CHECK(turned.levelFingerprints[0] == first.levelFingerprints[0]);

    REQUIRE(!fixture.AddFarWall(GlowId).IsNull());
    BakeExtractResult lit;
    REQUIRE(ExtractLevels(fixture, false, lit));
    REQUIRE(
        fixture.Edit<DirectionalLightComponent>(sun, [](DirectionalLightComponent& light) noexcept {
            return light.SetRelativeRotation(Rotator<double>(-20.0, 0.0, 0.0).ToQuaternion());
        }));
    BakeExtractResult relit;
    REQUIRE(ExtractLevels(fixture, false, relit));
    CHECK(!(relit.levelFingerprints[0] == lit.levelFingerprints[0]));
}

// Static sky light에서는 Movable 물체를 옮겨도 지문이 같고, 굽는 물체가 하늘에 보이는지는 지문에
// 들어간다. isSky도 들어간다.
TEST(BakeSkyGeometry_StaticFingerprint) {
    SkyFixture fixture;
    REQUIRE((fixture.ready && MakeDomeMaterial(fixture, GlowId, "/Game/Ignis/M_SkyGlow",
                                               [](DomeGraph& dome, Material& material) noexcept {
                                                   material.traits.isSky = false;
                                                   dome.Emit(dome.Color(Glow));
                                               })));
    const ObjectHandle movable = fixture.AddFarWall(GlowId, ComponentMobility::Movable);
    const ObjectHandle wall = fixture.AddFarWall(GlowId);
    REQUIRE((!movable.IsNull() && !wall.IsNull()));
    BakeExtractResult first;
    REQUIRE(ExtractLevels(fixture, false, first));
    REQUIRE(fixture.Edit<StaticMeshComponent>(movable, [](StaticMeshComponent& value) noexcept {
        return value.SetRelativeLocation(Vec3d(0.0, FarDistance, 0.0));
    }));
    BakeExtractResult moved;
    REQUIRE(ExtractLevels(fixture, false, moved));
    CHECK(moved.levelFingerprints[0] == first.levelFingerprints[0]);

    REQUIRE(EditAsset<Material>(fixture, GlowId,
                                [](Material& material) noexcept { material.traits.isSky = true; }));
    BakeExtractResult dome;
    REQUIRE(ExtractLevels(fixture, false, dome));
    CHECK(!(dome.levelFingerprints[0] == first.levelFingerprints[0]));

    REQUIRE(fixture.Edit<StaticMeshComponent>(wall, [](StaticMeshComponent& value) noexcept {
        value.SetVisibleInReflectionCaptures(false);
        return Result<void>::Success();
    }));
    BakeExtractResult hidden;
    REQUIRE(ExtractLevels(fixture, false, hidden));
    CHECK(!(hidden.levelFingerprints[0] == dome.levelFingerprints[0]));
}

// 취소하면 Cancelled이고 결과가 빈다. 그 뒤의 추출은 취소가 없던 것과 같은 하늘을 낸다.
TEST(BakeSkyGeometry_Cancel) {
    SkyFixture fixture;
    REQUIRE((fixture.ready && MakeGlow(fixture)));
    REQUIRE(!fixture.AddFarWall(GlowId).IsNull());
    auto source = CancelSource::Create(fixture.env.allocator);
    REQUIRE(static_cast<bool>(source));
    BakeExtractOptions options = fixture.Options();
    options.cancel = source.Value().Token();
    BakeExtractResult result;
    REQUIRE(ExtractBothWays(fixture.GetWorld(), options, result, fixture.cache).IsOk());
    REQUIRE(CapturedSky(result) != nullptr);
    const BakeSky first = Move(result.scene.sky.Value());

    source.Value().Cancel();
    auto cancelled = ExtractBakeScene(fixture.GetWorld(), options, result);
    REQUIRE(!cancelled);
    CHECK(cancelled.Error() == ErrorCode::Cancelled);
    CHECK(result.scene.instances.IsEmpty());
    CHECK(!result.scene.sky.HasValue());

    REQUIRE(fixture.Extract(result).IsOk());
    REQUIRE(CapturedSky(result) != nullptr);
    CHECK(SameFaces(*CapturedSky(result), first));
}

// 스케줄러가 있어도 없어도 cube와 장면이 byte까지 같다(대기·안개·빛 받는 벽·반투명).
TEST(BakeSkyGeometry_Scheduler) {
    SkyFixture fixture(ComponentMobility::Stationary);
    REQUIRE((fixture.ready &&
             MakeSkyMaterial(fixture, MatteId, "/Game/Ignis/M_SkyMatte", Matte, Glow) &&
             MakeSkyMaterial(fixture, OtherId, "/Game/Ignis/M_SkyVeil", LinearColor::Black(), Glow,
                             [](Material& material) noexcept {
                                 material.traits.blendMode = BlendMode::Additive;
                                 material.traits.twoSided = true;
                             })));
    REQUIRE((!fixture.AddFarWall(MatteId).IsNull() &&
             !fixture
                  .AddBox(Vec3d(0.0, FarDistance, 0.0), Vec3d(900.0, 10.0, 900.0), OtherId,
                          ComponentMobility::Movable)
                  .IsNull() &&
             !fixture.AddSun(ComponentMobility::Movable, 0).IsNull() &&
             !fixture.AddAtmosphere().IsNull() && !fixture.AddFog(FogHeight, DenseFog).IsNull()));
    BakeExtractResult serial;
    REQUIRE(fixture.Extract(serial).IsOk());
    WorkerScheduler workers(fixture.env.allocator);
    WorkerSchedulerConfig config;
    config.workerCount = TestWorkerCount;
    REQUIRE(workers.Start(config));
    BakeExtractOptions options = fixture.Options();
    options.scheduler = &workers;
    BakeExtractResult split;
    REQUIRE(ExtractBothWays(fixture.GetWorld(), options, split, fixture.cache).IsOk());
    REQUIRE(workers.Shutdown());
    REQUIRE((CapturedSky(serial) != nullptr && CapturedSky(split) != nullptr));
    CHECK(SameFaces(*CapturedSky(serial), *CapturedSky(split)));
    CHECK(RevisionOf(serial) == RevisionOf(split));
}

// 찍은 cube를 SpecifiedCubemap 텍스처로 주면 같은 하늘이다: 면의 방향과 texel 배치가 두 경로에서
// 같다.
TEST(BakeSkyGeometry_MatchesSpecifiedCube) {
    SkyFixture fixture;
    REQUIRE((fixture.ready && MakeGlow(fixture)));
    REQUIRE((!fixture.AddBox(Vec3d(FarDistance, 200.0, 300.0), Vec3d(20.0, 300.0, 200.0), GlowId)
                  .IsNull() &&
             !fixture.AddBox(Vec3d(-100.0, -FarDistance, 50.0), Vec3d(400.0, 20.0, 200.0), GlowId)
                  .IsNull() &&
             !fixture.AddBox(Vec3d(150.0, -50.0, FarDistance), Vec3d(300.0, 200.0, 20.0), GlowId)
                  .IsNull() &&
             !fixture.AddFog(FogHeight, DenseFog).IsNull()));
    BakeExtractResult captured;
    REQUIRE(fixture.Extract(captured).IsOk());
    const BakeSky* sky = CapturedSky(captured);
    REQUIRE(sky != nullptr);

    BakeTestTextureSpec spec;
    spec.path = "/Game/Ignis/T_CapturedSky";
    spec.size = SkyCubeSize;
    spec.texels = sky->faces.View();
    auto cube = MakeBakeTestTexture(fixture.set, Seed, spec);
    REQUIRE(static_cast<bool>(cube));
    REQUIRE(fixture.UseSkyCube(cube.Value(), 0.0f, static_cast<int32>(SkyCubeSize)));
    BakeExtractResult specified;
    REQUIRE(fixture.Extract(specified).IsOk());
    const BakeSky* other = CapturedSky(specified);
    REQUIRE(other != nullptr);
    bool same = true;
    ForEachSkyTexel(SkyCubeSize, [&](const SkyTexel& texel) noexcept {
        same = same && NearRelative(SkyValue(*other, texel), SkyValue(*sky, texel), HalfTolerance);
    });
    CHECK(same);
}

} // namespace bake_sky_geometry_tests_file

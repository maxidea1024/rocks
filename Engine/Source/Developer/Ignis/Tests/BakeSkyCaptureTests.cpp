// CapturedScene 하늘의 대기·안개·하반구 시험이다(Docs/Design/Ignis 14.12.4·14.12.8절): cube의
// texel을 렌더러의 CPU 참조를 직접 부른 값과 비교하고, 대기·안개·태양 고르기, 크기 규칙, 진단을
// 본다. 먼 기하는 BakeSkyCaptureGeometryTests.cpp다.
#include "IgnisSkyCaptureFixture.h"

#include <Base/InitializerList.h>
#include <World/Environment/VolumetricCloud.generated.h>
#include <World/Environment/VolumetricCloud.h>
#include <World/Environment/VolumetricCloudComponent.generated.h>
#include <World/Environment/VolumetricCloudComponent.h>

using namespace rocks;
namespace bake_sky_capture_tests_file {

using namespace rocks::editor_set_test;
using namespace rocks::ignis_test;
using namespace rocks::ignis_extract_test;

// 장면 값은 float이고 기준은 double이다.
constexpr double ReferenceTolerance = 2.0e-4;

// 모든 texel이 reference의 하늘과 같은지다.
bool MatchesSky(const BakeSky& sky, const SkyReference& reference) noexcept {
    bool same = true;
    ForEachSkyTexel(sky.resolution, [&](const SkyTexel& texel) noexcept {
        same = same &&
               NearRelative(SkyValue(sky, texel), reference.Sky(texel.Direction(sky.resolution)),
                            ReferenceTolerance);
    });
    return same;
}

// 대기: texel마다 렌더러 참조와 같다. 태양이 Movable이어도 같은 하늘이고, 태양 방향의 texel에
// 원반이 없다(원반 휘도는 산란보다 수천 배 밝다).
TEST(BakeSkyCapture_Atmosphere) {
    SkyFixture fixture;
    REQUIRE(fixture.ready);
    const ObjectHandle atmosphere = fixture.AddAtmosphere();
    const ObjectHandle sun = fixture.AddSun(ComponentMobility::Static, 0);
    REQUIRE((!atmosphere.IsNull() && !sun.IsNull()));
    BakeExtractResult result;
    REQUIRE(fixture.Extract(result).IsOk());
    const BakeSky* sky = CapturedSky(result);
    REQUIRE(sky != nullptr);
    CHECK(sky->resolution == SkyCubeSize);
    CHECK(sky->mobility == BakeLightMobility::Static);

    const render::RenderLightDesc sunDesc = SunDescOf(fixture, sun);
    const render::RenderLightDesc* const suns[2] = {&sunDesc, nullptr};
    SkyReference reference(fixture.env.allocator);
    REQUIRE(reference.Prepare(AtmosphereDescOf(fixture, atmosphere), {}, suns, nullptr, Vec3d()));
    CHECK(MatchesSky(*sky, reference));
    CHECK(SkyValue(*sky, Vec3d::UnitZ()).z > 0.0);
    CHECK(SkyValue(*sky, sunDesc.direction).x < sunDesc.color.x);

    REQUIRE(
        fixture.Edit<DirectionalLightComponent>(sun, [](DirectionalLightComponent& light) noexcept {
            light.SetMobility(ComponentMobility::Movable);
            return Result<void>::Success();
        }));
    BakeExtractResult movable;
    REQUIRE(fixture.Extract(movable).IsOk());
    REQUIRE(CapturedSky(movable) != nullptr);
    CHECK(SameFaces(*CapturedSky(movable), *sky));

    // UE의 반사 capture는 주 pass에서 꺼 둔 하늘도 그린다.
    REQUIRE(fixture.Edit<SkyAtmosphereComponent>(
        atmosphere, [](SkyAtmosphereComponent& value) noexcept {
            SkyAtmosphereSettings settings = value.Settings();
            settings.renderInMainPass = false;
            return value.SetSettings(settings);
        }));
    BakeExtractResult hidden;
    REQUIRE(fixture.Extract(hidden).IsOk());
    REQUIRE(CapturedSky(hidden) != nullptr);
    CHECK(SameFaces(*CapturedSky(hidden), *sky));
}

// 안개만 있는 하늘과 대기 위의 안개다. 관측 높이가 안개보다 위일 때와 아래일 때가 다르다.
TEST(BakeSkyCapture_Fog) {
    for (const bool hasAtmosphere : {false, true}) {
        for (const double height : {FogHeight, -FogHeight}) {
            SkyFixture fixture;
            REQUIRE(fixture.ready);
            const ObjectHandle atmosphere =
                hasAtmosphere ? fixture.AddAtmosphere() : ObjectHandle{};
            const ObjectHandle sun = fixture.AddSun(ComponentMobility::Static, 0);
            const ObjectHandle fog = fixture.AddFog(height, DenseFog);
            REQUIRE((!sun.IsNull() && !fog.IsNull() && atmosphere.IsNull() != hasAtmosphere));
            BakeExtractResult result;
            REQUIRE(fixture.Extract(result).IsOk());
            const BakeSky* sky = CapturedSky(result);
            REQUIRE(sky != nullptr);

            const render::RenderLightDesc sunDesc = SunDescOf(fixture, sun);
            const render::RenderLightDesc* const suns[2] = {&sunDesc, nullptr};
            SkyReference reference(fixture.env.allocator);
            REQUIRE(reference.Prepare(hasAtmosphere ? AtmosphereDescOf(fixture, atmosphere)
                                                    : render::RenderSkyAtmosphereDesc(),
                                      FogDescOf(fixture, fog), suns, &sunDesc, Vec3d()));
            CHECK(MatchesSky(*sky, reference));
            CHECK(SkyValue(*sky, -Vec3d::UnitZ()).z > 0.0);
        }
    }
}

// visibleInReflectionCaptures를 끈 안개는 없고, 주 pass에서만 끈 안개는 있다. 안개뿐이던 장면은 빈
// capture가 된다(IGN035).
TEST(BakeSkyCapture_FogVisibility) {
    SkyFixture fixture;
    REQUIRE(fixture.ready);
    const ObjectHandle fog = fixture.AddFog(FogHeight, DenseFog);
    REQUIRE(!fog.IsNull());
    BakeExtractResult shown;
    REQUIRE(fixture.Extract(shown).IsOk());
    REQUIRE(CapturedSky(shown) != nullptr);
    CHECK(CountCode(shown, IgnisDiagnosticCode::SkyCaptureEmpty) == 0);

    const auto set = [&](bool inMainPass, bool inCaptures) noexcept {
        return fixture.Edit<HeightFogComponent>(fog, [&](HeightFogComponent& value) noexcept {
            HeightFogSettings settings = value.Settings();
            settings.renderInMainPass = inMainPass;
            settings.visibleInReflectionCaptures = inCaptures;
            return value.SetSettings(settings);
        });
    };
    REQUIRE(set(false, true));
    BakeExtractResult captureOnly;
    REQUIRE(fixture.Extract(captureOnly).IsOk());
    REQUIRE(CapturedSky(captureOnly) != nullptr);
    CHECK(SameFaces(*CapturedSky(captureOnly), *CapturedSky(shown)));

    REQUIRE(set(false, false));
    BakeExtractResult hidden;
    REQUIRE(fixture.Extract(hidden).IsOk());
    REQUIRE(CapturedSky(hidden) != nullptr);
    CHECK(NearRelative(SkyValue(*CapturedSky(hidden), Vec3d::UnitX()), Vec3d(), 1.0));
    const BakeDiagnostic* empty = FindCode(hidden, IgnisDiagnosticCode::SkyCaptureEmpty);
    REQUIRE(empty != nullptr);
    CHECK(empty->severity == IgnisDiagnosticSeverity::Warning);
    CHECK(empty->objectKey == fixture.KeyOf(fixture.box.sky));
}

// 안개의 방향광은 대기 광원이 없으면 우선순위가 큰 directional이고, 같으면 키가 작은 것이다.
TEST(BakeSkyCapture_FogSunSelection) {
    constexpr double OtherYaw = 90.0;
    for (const bool prefersSecond : {false, true}) {
        SkyFixture fixture;
        REQUIRE(fixture.ready);
        const ObjectHandle first = fixture.AddSun(ComponentMobility::Static, -1);
        const ObjectHandle second =
            fixture.AddSun(ComponentMobility::Static, -1, SunIntensity, SunPitch, OtherYaw);
        const ObjectHandle fog = fixture.AddFog(FogHeight, DenseFog);
        REQUIRE((!first.IsNull() && !second.IsNull() && !fog.IsNull()));
        REQUIRE(fixture.Edit<DirectionalLightComponent>(
            second, [&](DirectionalLightComponent& light) noexcept {
                return light.SetForwardShadingPriority(prefersSecond ? 1 : 0);
            }));
        BakeExtractResult result;
        REQUIRE(fixture.Extract(result).IsOk());
        const BakeSky* sky = CapturedSky(result);
        REQUIRE(sky != nullptr);

        const bool isFirstSmaller = LightBakeKeyLess(fixture.KeyOf(first), fixture.KeyOf(second));
        const ObjectHandle expected = prefersSecond || !isFirstSmaller ? second : first;
        const render::RenderLightDesc sun = SunDescOf(fixture, expected);
        const render::RenderLightDesc* const none[2] = {nullptr, nullptr};
        SkyReference reference(fixture.env.allocator);
        REQUIRE(reference.Prepare({}, FogDescOf(fixture, fog), none, &sun, Vec3d()));
        CHECK(MatchesSky(*sky, reference));
    }
}

// 대기·안개가 둘이면 키가 작은 것을 쓰고 나머지마다 IGN037이다. 놓는 순서를 바꿔도(같은 GUID) 같은
// cube다.
TEST(BakeSkyCapture_MultipleMedia) {
    BakeExtractResult results[2];
    for (uint32 order = 0; order < 2; ++order) {
        SkyFixture fixture;
        REQUIRE(fixture.ready);
        ObjectHandle atmospheres[2];
        ObjectHandle fogs[2];
        for (uint32 step = 0; step < 2; ++step) {
            const uint32 index = order == 0 ? step : 1 - step;
            fixture.nextObject = 1 + index;
            atmospheres[index] =
                fixture.AddAtmosphere([&](SkyAtmosphereSettings& settings) noexcept {
                    settings.multiScatteringFactor = 1.0f + static_cast<float>(index);
                });
            fixture.nextObject = 3 + index;
            fogs[index] = fixture.AddFog(FogHeight, [&](HeightFogSettings& settings) noexcept {
                DenseFog(settings);
                settings.fogMaxOpacity = index == 0 ? 0.75f : 0.5f;
            });
            REQUIRE((!atmospheres[index].IsNull() && !fogs[index].IsNull()));
        }

        fixture.nextObject = 5;
        REQUIRE(!fixture.AddSun(ComponentMobility::Static, 0).IsNull());
        REQUIRE(fixture.Extract(results[order]).IsOk());
        REQUIRE(CapturedSky(results[order]) != nullptr);
        CHECK(CountCode(results[order], IgnisDiagnosticCode::MultipleSkyMedia) == 2);
        const auto unused = [&](const ObjectHandle(&pair)[2]) noexcept {
            const LightBakeKey a = fixture.KeyOf(pair[0]);
            const LightBakeKey b = fixture.KeyOf(pair[1]);
            return LightBakeKeyLess(a, b) ? b : a;
        };
        CHECK(HasDiagnostic(results[order], IgnisDiagnosticCode::MultipleSkyMedia, 1,
                            IgnisDiagnosticSeverity::Warning, unused(atmospheres)));
        CHECK(HasDiagnostic(results[order], IgnisDiagnosticCode::MultipleSkyMedia, 2,
                            IgnisDiagnosticSeverity::Warning, unused(fogs)));
    }

    CHECK(SameFaces(*CapturedSky(results[0]), *CapturedSky(results[1])));
    CHECK(RevisionOf(results[0]) == RevisionOf(results[1]));
}

// 하반구 색은 z < 0인 texel에만 알파만큼 섞인다.
TEST(BakeSkyCapture_LowerHemisphere) {
    const LinearColor lower(2.0f, 1.0f, 0.5f);
    SkyFixture fixture;
    REQUIRE(fixture.ready);
    REQUIRE(!fixture.AddFog(FogHeight, DenseFog).IsNull());
    BakeExtractResult plain;
    REQUIRE(fixture.Extract(plain).IsOk());
    const BakeSky* base = CapturedSky(plain);
    REQUIRE(base != nullptr);
    for (const float alpha : {0.0f, 0.5f, 1.0f}) {
        REQUIRE(fixture.EditSky([&](SkyLightComponent& sky) noexcept -> Result<void> {
            if (auto black = sky.SetLowerHemisphereIsBlack(true); !black) {
                return black;
            }

            return sky.SetLowerHemisphereColor(LinearColor(lower.r, lower.g, lower.b, alpha));
        }));
        BakeExtractResult result;
        REQUIRE(fixture.Extract(result).IsOk());
        const BakeSky* sky = CapturedSky(result);
        REQUIRE(sky != nullptr);
        bool same = true;
        ForEachSkyTexel(SkyCubeSize, [&](const SkyTexel& texel) noexcept {
            Vec3d expected = SkyValue(*base, texel);
            if (texel.Direction(SkyCubeSize).z < 0.0) {
                expected = expected + (Vec3d(lower.r, lower.g, lower.b) - expected) *
                                          static_cast<double>(alpha);
            }

            same = same && NearRelative(SkyValue(*sky, texel), expected, 1.0e-5);
        });
        CHECK(same);
        CHECK((RevisionOf(result) == RevisionOf(plain)) == false);
    }
}

// 한 변은 2의 거듭제곱으로 올리고 [16, 1024]로 자른다(표면을 평가하지 않아 cube는 만들지 않는다).
TEST(BakeSkyCapture_Resolution) {
    struct Case {
        int32 requested;
        uint32 expected;
    };

    const Case cases[] = {{100, 128}, {8, 16}, {4096, 1024}, {64, 64}};
    SkyFixture fixture;
    REQUIRE(fixture.ready);
    for (const Case& test : cases) {
        REQUIRE(fixture.EditSky([&](SkyLightComponent& sky) noexcept {
            return sky.SetCubemapResolution(test.requested);
        }));
        BakeExtractOptions options = fixture.Options();
        options.evaluateSurfaces = false;
        BakeExtractResult result;
        REQUIRE(ExtractBakeScene(fixture.GetWorld(), options, result).IsOk());
        REQUIRE(result.scene.sky.HasValue());
        CHECK(result.scene.sky.Value().resolution == test.expected);
        CHECK(result.scene.sky.Value().faces.IsEmpty());
    }
}

// 머티리얼이 있는 보이는 구름은 아직 찍지 못한다(IGN008 detail 2). 머티리얼이 없으면 구름은
// 그려지지 않으므로 오류가 아니다. 둘이면 IGN037 detail 3이다.
TEST(BakeSkyCapture_Clouds) {
    SkyFixture fixture;
    REQUIRE(fixture.ready);
    ObjectHandle clouds[2];
    for (ObjectHandle& cloud : clouds) {
        auto actor = fixture.GetWorld().SpawnActor<VolumetricCloud>(fixture.NextSpawn(Transform()));
        REQUIRE(static_cast<bool>(actor));
        cloud = fixture.RootOf(actor.Value());
        REQUIRE(!cloud.IsNull());
    }

    BakeExtractResult without;
    REQUIRE(fixture.Extract(without).IsOk());
    REQUIRE(CapturedSky(without) != nullptr);
    CHECK(CountCode(without, IgnisDiagnosticCode::SkyCaptureSourceMissing) == 0);
    CHECK(CountCode(without, IgnisDiagnosticCode::MultipleSkyMedia) == 1);

    SoftObjectRef<Object> material(fixture.env.allocator);
    REQUIRE(material.TryAssign(Materials.white, "").IsOk());
    for (const ObjectHandle cloud : clouds) {
        REQUIRE(fixture.Edit<VolumetricCloudComponent>(
            cloud,
            [&](VolumetricCloudComponent& value) noexcept { return value.SetMaterial(material); }));
    }

    BakeExtractResult with;
    REQUIRE(fixture.Extract(with).IsOk());
    CHECK(with.status == BakeExtractStatus::Blocked);
    const LightBakeKey first = fixture.KeyOf(clouds[0]);
    const LightBakeKey second = fixture.KeyOf(clouds[1]);
    const bool isFirstSmaller = LightBakeKeyLess(first, second);
    CHECK(HasDiagnostic(with, IgnisDiagnosticCode::SkyCaptureSourceMissing, 2,
                        IgnisDiagnosticSeverity::Error, isFirstSmaller ? first : second));
    CHECK(HasDiagnostic(with, IgnisDiagnosticCode::MultipleSkyMedia, 3,
                        IgnisDiagnosticSeverity::Warning, isFirstSmaller ? second : first));
}

// 하늘을 찍지 않는 장면(sky light 없음 — SpecifiedCubemap)은 안개와 구름을 보지 않는다.
TEST(BakeSkyCapture_OnlyWhenCaptured) {
    SkyFixture fixture;
    REQUIRE(fixture.ready);
    REQUIRE(fixture.EditSky([](SkyLightComponent& sky) noexcept {
        return sky.SetSourceType(SkyLightSourceType::SpecifiedCubemap);
    }));
    REQUIRE((!fixture.AddFog(FogHeight, DenseFog).IsNull() &&
             !fixture.AddFog(FogHeight, DenseFog).IsNull()));
    BakeExtractResult result;
    REQUIRE(fixture.Extract(result).IsOk());
    CHECK(CountCode(result, IgnisDiagnosticCode::MultipleSkyMedia) == 0);
    CHECK(CountCode(result, IgnisDiagnosticCode::SkyCaptureEmpty) == 0);
    CHECK(CountCode(result, IgnisDiagnosticCode::ReferencedTextureMissing) == 1);
}

} // namespace bake_sky_capture_tests_file

// CapturedScene 하늘의 볼륨 구름 추출 시험이다(Docs/Design/Ignis 14.13.7·14.13.8·14.13.10절): 구름
// 고르기, 진단(IGN005·019·033·034·037·038), 대상 스위치, 레벨 지문, 취소, 스케줄러와 무관함. 값의
// 대조는 BakeSkyCloudTests.cpp와 BakeSkyCloudShadowTests.cpp다.
#include "ExtractBothWays.h"
#include "IgnisSkyCloudFixture.h"

#include <Base/InitializerList.h>
#include <Core/CancelToken.h>
#include <MaterialSchema/Nodes/Texture/TextureSampleParameter2DProperties.generated.h>
#include <MaterialSchema/Nodes/Texture/TextureSampleParameter2DProperties.h>
#include <Task/WorkerScheduler.h>

#include <stdio.h>

using namespace rocks;
namespace bake_sky_cloud_extract_tests_file {

using namespace rocks::editor_set_test;
using namespace rocks::ignis_test;
using namespace rocks::ignis_extract_test;

constexpr AssetId OtherCloudId = TestMaterialId(301);
constexpr AssetId MissingCloudId = TestMaterialId(302);
constexpr AssetId EmptyTextureId{Guid{SkyObjectHigh, 0xe0}};

// 원본도 쿠킹 데이터도 없는 텍스처다.
bool MakeEmptyCloudTexture(Fixture& fixture, StringView path) noexcept {
    auto logical = ParseLogicalPath(fixture.env.allocator, path);
    return logical &&
           fixture.set.Create(logical.Value(), GeneratedType<Texture2D>::Id(), EmptyTextureId);
}

// 구름 하나와 대기 광원 0이 있는 장면이다.
struct CloudScene {
    explicit CloudScene(AssetId material = CloudId,
                        ComponentMobility sky = ComponentMobility::Static) noexcept
        : fixture(sky) {
        if (!fixture.ready || !MakeConstantCloud(fixture)) {
            return;
        }

        cloud = fixture.AddCloud(material);
        sun = fixture.AddSun(ComponentMobility::Static, 0);
        ready = !cloud.IsNull() && !sun.IsNull();
    }

    // 구름의 머티리얼을 build가 채운 새 머티리얼로 바꾼다.
    template <typename Build>
    bool Replace(StringView path, Build&& build) noexcept {
        return MakeCloudMaterial(fixture, OtherCloudId, path, build) &&
               fixture.UseCloudMaterial(cloud, OtherCloudId);
    }

    CloudFixture fixture;
    ObjectHandle cloud;
    ObjectHandle sun;
    bool ready = false;
};

// 추출한 하늘이다. 하늘을 찍지 못했으면 비었다.
Optional<BakeSky> SkyOf(SkyFixture& fixture) noexcept {
    BakeExtractResult result;
    if (!fixture.Extract(result) || CapturedSky(result) == nullptr) {
        return {};
    }

    return Optional<BakeSky>(Move(result.scene.sky.Value()));
}

bool SameSky(const Optional<BakeSky>& a, const Optional<BakeSky>& b) noexcept {
    return a.HasValue() && b.HasValue() && SameFaces(a.Value(), b.Value());
}

// 그리지 않는 구름은 하늘을 바꾸지 않고 진단도 없다: 머티리얼 없음, 보이지 않음, 게임에서 숨은
// Actor. 주 pass에서만 뺀 구름은 capture에 보인다. 구름만 있는 하늘은 빈 하늘이 아니다.
TEST(BakeSkyCloudExtract_Visibility) {
    CloudScene scene;
    REQUIRE(scene.ready);
    CloudFixture& fixture = scene.fixture;
    BakeExtractResult visible;
    REQUIRE(fixture.Extract(visible).IsOk());
    REQUIRE(CapturedSky(visible) != nullptr);
    CHECK(visible.status == BakeExtractStatus::Ok);
    CHECK(CountCode(visible, IgnisDiagnosticCode::SkyCaptureEmpty) == 0);
    CHECK(SkyValue(*CapturedSky(visible), Vec3d::UnitZ()).x > 0.0);

    REQUIRE(fixture.EditCloud(scene.cloud, [](VolumetricCloudComponent& cloud) noexcept {
        return cloud.SetRenderInMainPass(false);
    }));
    BakeExtractResult captureOnly;
    REQUIRE(fixture.Extract(captureOnly).IsOk());
    REQUIRE(CapturedSky(captureOnly) != nullptr);
    CHECK(SameFaces(*CapturedSky(captureOnly), *CapturedSky(visible)));

    // 빈 하늘 경고 말고는 구름이 보일 때와 진단이 같다.
    const usize otherDiagnostics = visible.diagnostics.Size();
    const auto isEmpty = [&fixture, otherDiagnostics]() noexcept {
        BakeExtractResult result;
        const bool extracted = fixture.Extract(result).IsOk();
        const BakeSky* sky = extracted ? CapturedSky(result) : nullptr;
        return sky != nullptr && SkyValue(*sky, Vec3d::UnitZ()).x == 0.0 &&
               result.diagnostics.Size() == otherDiagnostics + 1 &&
               CountCode(result, IgnisDiagnosticCode::SkyCaptureEmpty) == 1;
    };
    REQUIRE(fixture.EditCloud(scene.cloud, [](VolumetricCloudComponent& cloud) noexcept {
        cloud.SetVisibility(false);
        return Result<void>::Success();
    }));
    CHECK(isEmpty());
    REQUIRE(fixture.EditCloud(scene.cloud, [](VolumetricCloudComponent& cloud) noexcept {
        cloud.SetVisibility(true);
        return Result<void>::Success();
    }));
    CHECK(!isEmpty());
    REQUIRE(fixture.UseCloudMaterial(scene.cloud, AssetId{}));
    CHECK(isEmpty());
}

// 구름이 둘이면 키가 작은 것을 쓰고 나머지에 IGN037 detail 3을 낸다. 고른 것에 머티리얼이 없으면
// 구름이 없다.
TEST(BakeSkyCloudExtract_Selection) {
    CloudScene scene;
    REQUIRE(scene.ready);
    CloudFixture& fixture = scene.fixture;
    const Optional<BakeSky> one = SkyOf(fixture);
    REQUIRE(one.HasValue());
    const ObjectHandle second = fixture.AddCloud();
    REQUIRE(!second.IsNull());
    const bool isFirstSmaller = LightBakeKeyLess(fixture.KeyOf(scene.cloud), fixture.KeyOf(second));
    const ObjectHandle chosen = isFirstSmaller ? scene.cloud : second;
    const ObjectHandle other = isFirstSmaller ? second : scene.cloud;
    // 쓰지 않는 구름의 값은 하늘을 바꾸지 않는다.
    REQUIRE(fixture.EditCloud(other, [](VolumetricCloudComponent& cloud) noexcept {
        return cloud.SetLayerHeight(CloudHeightKm * 2.0f);
    }));
    BakeExtractResult result;
    REQUIRE(fixture.Extract(result).IsOk());
    REQUIRE(CapturedSky(result) != nullptr);
    CHECK(SameFaces(*CapturedSky(result), one.Value()));
    CHECK(CountCode(result, IgnisDiagnosticCode::MultipleSkyMedia) == 1);
    CHECK(HasDiagnostic(result, IgnisDiagnosticCode::MultipleSkyMedia, 3,
                        IgnisDiagnosticSeverity::Warning, fixture.KeyOf(other)));

    REQUIRE(fixture.UseCloudMaterial(chosen, AssetId{}));
    BakeExtractResult without;
    REQUIRE(fixture.Extract(without).IsOk());
    REQUIRE(CapturedSky(without) != nullptr);
    CHECK(SkyValue(*CapturedSky(without), Vec3d::UnitZ()).x == 0.0);
}

// 같은 Volume 머티리얼을 메시 섹션과 구름이 함께 써도 구름은 메시가 없을 때와 같고, 조합 목록에는
// 메시의 것만 있다.
TEST(BakeSkyCloudExtract_SharedWithMesh) {
    CloudScene scene;
    REQUIRE(scene.ready);
    const Optional<BakeSky> alone = SkyOf(scene.fixture);
    REQUIRE(alone.HasValue());
    REQUIRE(
        !scene.fixture.AddBox(Vec3d(0.0, 0.0, -30.0), Vec3d(50.0, 50.0, 10.0), CloudId).IsNull());
    BakeExtractResult result;
    REQUIRE(scene.fixture.Extract(result).IsOk());
    REQUIRE(CapturedSky(result) != nullptr);
    CHECK(SameFaces(*CapturedSky(result), alone.Value()));
    CHECK(result.scene.materialCombos.Size() == 1);
}

// 렌더러와 다르게 보이는 구름의 경고다: Volume이 아닌 머티리얼(그리지 않음), 불투명 장면의 그림자.
TEST(BakeSkyCloudExtract_PartlyIgnored) {
    CloudScene scene;
    REQUIRE(scene.ready);
    CloudFixture& fixture = scene.fixture;
    // Static 광원은 실시간 그림자가 없어 렌더러도 구름에 드리우지 않는다.
    REQUIRE(fixture.EditSun(scene.sun, [](DirectionalLightComponent& light) noexcept {
        return light.SetCastShadowsOnClouds(true);
    }));
    BakeExtractResult isStatic;
    REQUIRE(fixture.Extract(isStatic).IsOk());
    CHECK(CountCode(isStatic, IgnisDiagnosticCode::SkyCloudPartlyIgnored) == 0);
    REQUIRE(fixture.EditSun(scene.sun, [](DirectionalLightComponent& light) noexcept {
        light.SetMobility(ComponentMobility::Movable);
        return light.SetCastShadowsOnClouds(false);
    }));
    const Optional<BakeSky> plain = SkyOf(fixture);
    REQUIRE(fixture.EditSun(scene.sun, [](DirectionalLightComponent& light) noexcept {
        return light.SetCastShadowsOnClouds(true);
    }));
    BakeExtractResult shadowed;
    REQUIRE(fixture.Extract(shadowed).IsOk());
    REQUIRE(CapturedSky(shadowed) != nullptr);
    CHECK((plain.HasValue() && SameFaces(*CapturedSky(shadowed), plain.Value())));
    CHECK(shadowed.status == BakeExtractStatus::Ok);
    CHECK(CountCode(shadowed, IgnisDiagnosticCode::SkyCloudPartlyIgnored) == 1);
    CHECK(HasDiagnostic(shadowed, IgnisDiagnosticCode::SkyCloudPartlyIgnored, 2,
                        IgnisDiagnosticSeverity::Warning, fixture.KeyOf(scene.sun)));

    REQUIRE(fixture.UseCloudMaterial(scene.cloud, Materials.white));
    BakeExtractResult surface;
    REQUIRE(fixture.Extract(surface).IsOk());
    REQUIRE(CapturedSky(surface) != nullptr);
    CHECK(surface.status == BakeExtractStatus::Ok);
    CHECK(SkyValue(*CapturedSky(surface), Vec3d::UnitZ()).x == 0.0);
    CHECK(CountCode(surface, IgnisDiagnosticCode::SkyCloudPartlyIgnored) == 1);
    CHECK(HasDiagnostic(surface, IgnisDiagnosticCode::SkyCloudPartlyIgnored, 1,
                        IgnisDiagnosticSeverity::Warning, fixture.KeyOf(scene.cloud)));
    const BakeDiagnostic* ignored = FindCode(surface, IgnisDiagnosticCode::SkyCloudPartlyIgnored);
    REQUIRE(ignored != nullptr);
    CHECK(ignored->asset == Materials.white);
}

// 구름 머티리얼의 실패는 굽기를 막는 Error이고 object가 구름이다: 열 수 없음, 번역 오류, 굽기에
// 없는 장면 값, 원본 없는 텍스처.
TEST(BakeSkyCloudExtract_MaterialErrors) {
    const auto failsWith = [](CloudScene& scene, IgnisDiagnosticCode code, AssetId asset,
                              const BakeDiagnostic*& out, BakeExtractResult& result) noexcept {
        if (!scene.fixture.Extract(result)) {
            return false;
        }

        PrintDiagnostics(result);
        out = FindCode(result, code);
        return result.status == BakeExtractStatus::Blocked && CountCode(result, code) == 1 &&
               out != nullptr && out->severity == IgnisDiagnosticSeverity::Error &&
               out->objectKey == scene.fixture.KeyOf(scene.cloud) && out->asset == asset &&
               (!result.scene.sky.HasValue() || result.scene.sky.Value().faces.IsEmpty());
    };
    const BakeDiagnostic* found = nullptr;
    {
        CloudScene scene(MissingCloudId);
        REQUIRE(scene.ready);
        BakeExtractResult result;
        REQUIRE(failsWith(scene, IgnisDiagnosticCode::MaterialTranslationFailed, MissingCloudId,
                          found, result));
        CHECK(found->detail == 4);
    }

    {
        CloudScene scene;
        REQUIRE(scene.ready);
        REQUIRE(
            scene.Replace("/Game/Ignis/M_CloudBroken", [](CloudGraph& cloud, Material&) noexcept {
                cloud.ToCloud(cloud.Node("Material.NoSuchNode"), "Extinction");
            }));
        BakeExtractResult result;
        REQUIRE(failsWith(scene, IgnisDiagnosticCode::MaterialTranslationFailed, OtherCloudId,
                          found, result));
        CHECK(found->detail >= 100);
    }

    {
        CloudScene scene;
        REQUIRE(scene.ready);
        REQUIRE(
            scene.Replace("/Game/Ignis/M_CloudDistance", [](CloudGraph& cloud, Material&) noexcept {
                cloud.ToCloud(cloud.Node("Material.DistanceToNearestSurface"), "Extinction");
            }));
        BakeExtractResult result;
        REQUIRE(failsWith(scene, IgnisDiagnosticCode::MaterialUnsupportedOperation, OtherCloudId,
                          found, result));
    }

    CloudScene scene;
    REQUIRE((scene.ready && MakeEmptyCloudTexture(scene.fixture, "/Game/Ignis/T_CloudEmpty")));
    REQUIRE(scene.Replace("/Game/Ignis/M_CloudTexture", [](CloudGraph& cloud, Material&) noexcept {
        material::TextureSampleParameter2DProperties sample(cloud.graph.registry.ObjectAllocator());
        sample.texture.assetId = EmptyTextureId;
        sample.parameterId = Guid{TestMaterialGraphHigh, 0x998};
        auto name = cloud.graph.registry.Names()->TryIntern("CloudNoise");
        if (!name) {
            cloud.status = Result<void>::Failure(name.Error());
            return;
        }

        sample.parameterName = name.Value();
        cloud.ToCloud(cloud.Node("Material.TextureSampleParameter2D", sample), "Extinction", "RGB");
    }));
    REQUIRE(SyncReferences(scene.fixture, OtherCloudId));
    BakeExtractResult result;
    REQUIRE(
        failsWith(scene, IgnisDiagnosticCode::MaterialTextureMissing, OtherCloudId, found, result));
}

// 그림자 맵까지 담을 예산이 없으면 IGN019다(먼 기하가 있어도 없어도 같다). object는 구름이다.
TEST(BakeSkyCloudExtract_Budget) {
    CloudScene scene;
    REQUIRE(scene.ready);
    CloudFixture& fixture = scene.fixture;
    REQUIRE(fixture.EditSun(scene.sun, [](DirectionalLightComponent& light) noexcept {
        return light.SetCastCloudShadows(true);
    }));
    REQUIRE(fixture.EditSettings([](WorldSettings& settings) noexcept {
        settings.lightBakeSettings.cpuMemoryBudgetMiB = 1;
    }));
    for (const bool hasWall : {false, true}) {
        REQUIRE((!hasWall || !fixture.AddFarWall(Materials.white).IsNull()));
        BakeExtractResult result;
        REQUIRE(fixture.Extract(result).IsOk());
        PrintDiagnostics(result);
        CHECK(result.status == BakeExtractStatus::Blocked);
        const BakeDiagnostic* refused =
            FindCode(result, IgnisDiagnosticCode::CpuMemoryBudgetExceeded);
        REQUIRE(refused != nullptr);
        CHECK(refused->severity == IgnisDiagnosticSeverity::Error);
        CHECK(refused->objectKey == fixture.KeyOf(scene.cloud));
        CHECK(refused->detail > (uint64{1} << 20));
    }
}

// 스위치 노드: 굽기 pass와 GI pass는 보통 쪽, 반사 capture 스위치는 capture 쪽이다. 고르지 않은
// 쪽은 발광이 크다.
TEST(BakeSkyCloudExtract_Switches) {
    struct Case {
        const char* node;
        const char* used;
        const char* unused;
    };

    const Case cases[] = {{"Material.LightBakePassSwitch", "Realtime", "Lightmass"},
                          {"Material.GlobalIlluminationPassSwitch", "Default", "StaticIndirect"},
                          {"Material.ReflectionCaptureSwitch", "Reflection", "Default"}};
    CloudScene scene;
    REQUIRE(scene.ready);
    const Optional<BakeSky> expected = SkyOf(scene.fixture);
    REQUIRE(expected.HasValue());
    uint32 number = 0;
    for (const Case& test : cases) {
        const AssetId id = TestMaterialId(310 + number);
        char path[64];
        (void)snprintf(path, sizeof(path), "/Game/Ignis/M_CloudSwitch%u", number++);
        REQUIRE(
            MakeCloudMaterial(scene.fixture, id, path, [&](CloudGraph& cloud, Material&) noexcept {
                cloud.ToCloud(cloud.Color(CloudExtinction), "Extinction");
                cloud.ToCloud(cloud.Color(CloudAlbedo), "Albedo");
                const Guid pass = cloud.Node(test.node);
                cloud.Link(cloud.Color(CloudEmissive), "Result", pass, test.used);
                cloud.Link(cloud.Color(LinearColor(1.0f, 1.0f, 1.0f)), "Result", pass, test.unused);
                cloud.ToCloud(pass, "EmissiveColor");
            }));
        REQUIRE(scene.fixture.UseCloudMaterial(scene.cloud, id));
        printf("  %s\n", test.node);
        CHECK(SameSky(SkyOf(scene.fixture), expected));
    }
}

// 레벨 지문: 표면을 평가하지 않아도 같고, 하늘을 바꾸는 구름 값마다 다르고, 주 화면만 쓰는 값은
// 바꿔도 같다.
TEST(BakeSkyCloudExtract_Fingerprint) {
    CloudScene scene(CloudId, ComponentMobility::Stationary);
    REQUIRE(scene.ready);
    CloudFixture& fixture = scene.fixture;
    // 지문이 나올 Level 물체다.
    REQUIRE((!fixture.AddBox(Vec3d(0.0, 0.0, -30.0), Vec3d(50.0, 50.0, 10.0), Materials.white)
                  .IsNull() &&
             !fixture.AddAtmosphere().IsNull()));
    const auto extract = [&fixture](bool evaluateSurfaces, BakeExtractResult& out) noexcept {
        BakeExtractOptions options = fixture.Options();
        options.evaluateSurfaces = evaluateSurfaces;
        return ExtractBothWays(fixture.GetWorld(), options, out, fixture.cache).IsOk() &&
               out.status == BakeExtractStatus::Ok && out.levelFingerprints.Size() == 1;
    };
    BakeExtractResult last;
    BakeExtractResult full;
    REQUIRE((extract(false, last) && extract(true, full)));
    CHECK(last.levelFingerprints[0] == full.levelFingerprints[0]);
    const auto step = [&](const char* name, bool isChanged, bool isEdited) noexcept {
        BakeExtractResult next;
        const bool passed = isEdited && extract(false, next) &&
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

    struct FloatField {
        const char* name;
        Result<void> (VolumetricCloudComponent::*set)(float) noexcept;
        float value;
        bool isChanged = true;
    };

    using Cloud = VolumetricCloudComponent;
    const FloatField fields[] = {
        {"bottom", &Cloud::SetLayerBottomAltitude, 2.5f},
        {"height", &Cloud::SetLayerHeight, 4.0f},
        {"start max", &Cloud::SetTracingStartMaxDistance, 300.0f},
        {"start", &Cloud::SetTracingStartDistanceFromCamera, 1.0f},
        {"max", &Cloud::SetTracingMaxDistance, 40.0f},
        {"planet radius", &Cloud::SetPlanetRadius, 6000.0f},
        {"bottom occlusion", &Cloud::SetSkyLightCloudBottomOcclusion, 0.25f},
        {"samples", &Cloud::SetReflectionViewSampleCountScale, 0.5f},
        {"shadow samples", &Cloud::SetShadowReflectionViewSampleCountScale, 0.5f},
        {"shadow distance", &Cloud::SetShadowTracingDistance, 10.0f},
        {"threshold", &Cloud::SetStopTracingTransmittanceThreshold, 0.01f},
        {"rayleigh start", &Cloud::SetAerialPerspectiveRayleighScatteringStartDistance, 1.0f},
        {"rayleigh fade", &Cloud::SetAerialPerspectiveRayleighScatteringFadeDistance, 2.0f},
        {"mie start", &Cloud::SetAerialPerspectiveMieScatteringStartDistance, 1.0f},
        {"mie fade", &Cloud::SetAerialPerspectiveMieScatteringFadeDistance, 2.0f},
        {"view samples", &Cloud::SetViewSampleCountScale, 0.5f, false},
        {"view shadow samples", &Cloud::SetShadowViewSampleCountScale, 0.5f, false}};
    for (const FloatField& field : fields) {
        step(field.name, field.isChanged,
             fixture.EditCloud(scene.cloud, [&](Cloud& cloud) noexcept {
                 return (cloud.*field.set)(field.value);
             }));
    }

    step("distance mode", true, fixture.EditCloud(scene.cloud, [](Cloud& cloud) noexcept {
        const auto mode = cloud.TracingMaxDistanceMode();
        return cloud.SetTracingMaxDistanceMode(
            mode == VolumetricCloudTracingMaxDistanceMode::DistanceFromPointOfView
                ? VolumetricCloudTracingMaxDistanceMode::DistanceFromCloudLayerEntryPoint
                : VolumetricCloudTracingMaxDistanceMode::DistanceFromPointOfView);
    }));
    step("ground", true, fixture.EditCloud(scene.cloud, [](Cloud& cloud) noexcept {
        return cloud.SetGroundAlbedo(Color(10, 20, 30, 255));
    }));
    step("per sample", true, fixture.EditCloud(scene.cloud, [](Cloud& cloud) noexcept {
        return cloud.SetUsePerSampleAtmosphericLightTransmittance(true);
    }));
    step("main pass", false, fixture.EditCloud(scene.cloud, [](Cloud& cloud) noexcept {
        return cloud.SetRenderInMainPass(false);
    }));
    step("holdout", false, fixture.EditCloud(scene.cloud, [](Cloud& cloud) noexcept {
        return cloud.SetHoldout(true);
    }));
    step("real time capture", false, fixture.EditCloud(scene.cloud, [](Cloud& cloud) noexcept {
        return cloud.SetVisibleInRealTimeSkyCaptures(false);
    }));

    using Sun = DirectionalLightComponent;
    step("scattered scale", true, fixture.EditSun(scene.sun, [](Sun& light) noexcept {
        return light.SetCloudScatteredLuminanceScale(LinearColor(0.5f, 0.5f, 0.5f));
    }));
    step("shadow strength without shadows", false,
         fixture.EditSun(scene.sun,
                         [](Sun& light) noexcept { return light.SetCloudShadowStrength(0.5f); }));
    step("cast shadows", true, fixture.EditSun(scene.sun, [](Sun& light) noexcept {
        return light.SetCastCloudShadows(true);
    }));
    step("shadow strength", true, fixture.EditSun(scene.sun, [](Sun& light) noexcept {
        return light.SetCloudShadowStrength(0.75f);
    }));
    step("shadow extent", true, fixture.EditSun(scene.sun, [](Sun& light) noexcept {
        return light.SetCloudShadowExtent(20.0f);
    }));
    step("occlusion strength without occlusion", false,
         fixture.EditSky([](SkyLightComponent& sky) noexcept {
             return sky.SetCloudAmbientOcclusionStrength(0.5f);
         }));
    step("occlusion", true, fixture.EditSky([](SkyLightComponent& sky) noexcept {
        return sky.SetCloudAmbientOcclusion(true);
    }));
    step("occlusion strength", true, fixture.EditSky([](SkyLightComponent& sky) noexcept {
        return sky.SetCloudAmbientOcclusionStrength(0.25f);
    }));

    REQUIRE(MakeCloudMaterial(fixture, OtherCloudId, "/Game/Ignis/M_CloudOther",
                              [](CloudGraph& cloud, Material&) noexcept {
                                  cloud.ToCloud(cloud.Scalar(0.0001f), "Extinction");
                              }));
    step("material", true, fixture.UseCloudMaterial(scene.cloud, OtherCloudId));
    // 그래프는 같고 값만 다르다.
    constexpr AssetId ValueCloudId = TestMaterialId(330);
    REQUIRE(MakeCloudMaterial(fixture, ValueCloudId, "/Game/Ignis/M_CloudValue",
                              [](CloudGraph& cloud, Material&) noexcept {
                                  cloud.ToCloud(cloud.Scalar(0.0002f), "Extinction");
                              }));
    step("material value", true, fixture.UseCloudMaterial(scene.cloud, ValueCloudId));
    step("no material", true, fixture.UseCloudMaterial(scene.cloud, AssetId{}));
    step("height without material", false,
         fixture.EditCloud(scene.cloud,
                           [](Cloud& cloud) noexcept { return cloud.SetLayerHeight(5.0f); }));
}

// 시작 전에 취소하면 Cancelled이고 결과가 빈다. 스케줄러가 있어도 없어도 cube가 byte까지 같다.
TEST(BakeSkyCloudExtract_CancelAndScheduler) {
    CloudScene scene;
    REQUIRE(scene.ready);
    CloudFixture& fixture = scene.fixture;
    REQUIRE(
        (!fixture.AddAtmosphere().IsNull() && !fixture.AddFog(FogHeight, DenseFog).IsNull() &&
         !fixture.AddFarWall(Materials.white).IsNull() &&
         fixture.EditSun(scene.sun, [](DirectionalLightComponent& light) noexcept -> Result<void> {
             if (auto scale = light.SetCloudShadowMapResolutionScale(0.25f); !scale) {
                 return scale;
             }

             return light.SetCastCloudShadows(true);
         })));
    BakeExtractResult serial;
    REQUIRE(fixture.Extract(serial).IsOk());
    WorkerScheduler workers(fixture.env.allocator);
    WorkerSchedulerConfig config;
    config.workerCount = TestWorkerCount;
    REQUIRE(workers.Start(config));
    BakeExtractOptions options = fixture.Options();
    options.scheduler = &workers;
    BakeExtractResult split;
    const bool extracted =
        ExtractBothWays(fixture.GetWorld(), options, split, fixture.cache).IsOk();
    REQUIRE(workers.Shutdown());
    REQUIRE((extracted && CapturedSky(serial) != nullptr && CapturedSky(split) != nullptr));
    CHECK(SameFaces(*CapturedSky(serial), *CapturedSky(split)));

    auto source = CancelSource::Create(fixture.env.allocator);
    REQUIRE(static_cast<bool>(source));
    source.Value().Cancel();
    BakeExtractOptions stopped = fixture.Options();
    stopped.cancel = source.Value().Token();
    BakeExtractResult result;
    auto cancelled = ExtractBakeScene(fixture.GetWorld(), stopped, result);
    REQUIRE(!cancelled);
    CHECK(cancelled.Error() == ErrorCode::Cancelled);
    CHECK(!result.scene.sky.HasValue());
}

} // namespace bake_sky_cloud_extract_tests_file

// CapturedScene 하늘의 볼륨 구름 시험이다(Docs/Design/Ignis 14.13.10절): cube의 texel을 같은 식의
// 매질로 렌더러 참조를 직접 부른 값과 견준다. 고른 매질과 변하는 매질, 고급 출력, 이상한 값, 광원,
// 관측 위치, 공중 원근, 격자 크기다. 그림자와 먼 표면은 BakeSkyCloudShadowTests.cpp, 고르기·진단·
// 지문은 BakeSkyCloudExtractTests.cpp다.
#include "IgnisSkyCloudFixture.h"

#include <Base/InitializerList.h>
#include <MaterialSchema/Nodes/Texture/TextureSampleParameter2DProperties.generated.h>
#include <MaterialSchema/Nodes/Texture/TextureSampleParameter2DProperties.h>
#include <Platform/Clock.h>

#include <math.h>
#include <stdio.h>

using namespace rocks;
namespace bake_sky_cloud_tests_file {

using namespace rocks::editor_set_test;
using namespace rocks::ignis_test;
using namespace rocks::ignis_extract_test;

// world x가 이만큼(cm) 갈 때마다 되풀이하는 무늬다.
constexpr double StripePeriod = 250000.0;
constexpr float InverseStripePeriod = static_cast<float>(1.0 / StripePeriod);

// 비용을 재는 cube의 한 변이다.
constexpr int32 CostSize = 32;

double Fraction(double value) noexcept {
    return value - floor(value);
}

// 구름, 대기 광원 0과 고른 매질이 있는 장면이다.
struct ConstantScene {
    explicit ConstantScene(bool hasAtmosphere = true) noexcept {
        if (!fixture.ready || !MakeConstantCloud(fixture)) {
            return;
        }

        parts.cloud = fixture.AddCloud();
        parts.suns[0] = fixture.AddSun(ComponentMobility::Static, 0);
        if (hasAtmosphere) {
            parts.atmosphere = fixture.AddAtmosphere();
        }

        ready = !parts.cloud.IsNull() && !parts.suns[0].IsNull() &&
                parts.atmosphere.IsNull() != hasAtmosphere;
    }

    CloudFixture fixture;
    CloudSceneParts parts;
    bool ready = false;
};

// 상수만 있는 머티리얼의 cube는 참조와 같다. 대기 없음·있음과 안개 있음이고, 구름은 하늘을 바꾼다.
TEST(BakeSkyCloud_Constant) {
    for (const bool hasAtmosphere : {false, true}) {
        for (const bool hasFog : {false, true}) {
            ConstantScene scene(hasAtmosphere);
            REQUIRE(scene.ready);
            if (hasFog) {
                scene.parts.fog = scene.fixture.AddFog(FogHeight, DenseFog);
                REQUIRE(!scene.parts.fog.IsNull());
            }

            printf("  atmosphere %d fog %d\n", hasAtmosphere ? 1 : 0, hasFog ? 1 : 0);
            CHECK(CaptureMatches(scene.fixture, scene.parts));

            BakeExtractResult with;
            REQUIRE(scene.fixture.Extract(with).IsOk());
            CHECK(CountCode(with, IgnisDiagnosticCode::SkyCaptureEmpty) == 0);
            REQUIRE(scene.fixture.EditCloud(scene.parts.cloud,
                                            [](VolumetricCloudComponent& cloud) noexcept {
                                                cloud.SetVisibility(false);
                                                return Result<void>::Success();
                                            }));
            BakeExtractResult without;
            REQUIRE(scene.fixture.Extract(without).IsOk());
            REQUIRE((CapturedSky(with) != nullptr && CapturedSky(without) != nullptr));
            CHECK(!SameFaces(*CapturedSky(with), *CapturedSky(without)));
        }
    }
}

// 소멸이 층 안의 고도에 비례하고 world x의 띠마다 되풀이한다(한 묶음의 칸마다 값이 다르다).
// 그림자는 광원 쪽으로 행진한다.
TEST(BakeSkyCloud_VaryingMedium) {
    const CloudFormula formula = [](const render::VolumetricCloudMediumPoint& point) noexcept {
        render::VolumetricCloudMediumValue value = ConstantCloudFormula(point);
        value.extinction =
            value.extinction * (point.normAltitude * Fraction(point.worldCm.x / StripePeriod));
        return value;
    };
    ConstantScene scene;
    REQUIRE(scene.ready);
    constexpr AssetId VaryingId = TestMaterialId(301);
    REQUIRE(MakeCloudMaterial(
        scene.fixture, VaryingId, "/Game/Ignis/M_CloudVarying",
        [](CloudGraph& cloud, Material&) noexcept {
            const Guid sample = cloud.Node("Material.CloudSampleAttribute");
            const Guid position = cloud.Node("Material.WorldPosition");
            material::ComponentMaskProperties mask;
            mask.r = true;
            const Guid x = cloud.Node("Material.ComponentMask", mask);
            cloud.Link(position, "XYZ", x, "Input");
            const Guid scaled = cloud.Binary("Material.Multiply", x, "Result",
                                             cloud.Scalar(InverseStripePeriod), "Result");
            const Guid stripe = cloud.Node("Material.Frac");
            cloud.Link(scaled, "Result", stripe, "Input");
            const Guid amount =
                cloud.Binary("Material.Multiply", sample, "NormAltitudeInLayer", stripe, "Result");
            cloud.ToCloud(cloud.Binary("Material.Multiply", amount, "Result",
                                       cloud.Color(CloudExtinction), "Result"),
                          "Extinction");
            cloud.ConstantLook();
            (void)cloud.Node("Material.VolumetricAdvancedOutput",
                             material::VolumetricAdvancedOutputProperties{});
        }));
    REQUIRE(scene.fixture.UseCloudMaterial(scene.parts.cloud, VaryingId));
    CHECK(CaptureMatches(
        scene.fixture, scene.parts, formula,
        [](render::VolumetricCloudTraceInput& input) noexcept {
            input.advanced = true;
            input.clampsMultiScattering = true;
            input.lightTransmittance = render::VolumetricCloudLightTransmittance::RayMarch;
        },
        2.0e-3));

    // 비용을 적는다(14.13.9절 완료 조건). 기계마다 다르므로 견주지 않는다.
    REQUIRE(scene.fixture.EditSky(
        [](SkyLightComponent& sky) noexcept { return sky.SetCubemapResolution(CostSize); }));
    const uint64 start = platform::MonotonicNanoseconds();
    BakeExtractResult result;
    REQUIRE(scene.fixture.Extract(result).IsOk());
    const double elapsed = static_cast<double>(platform::MonotonicNanoseconds() - start);
    constexpr double ColumnCount = 6.0 * CostSize * CostSize;
    printf("  cube %d: %.1f ms, %.1f us per column\n", CostSize,
           elapsed / static_cast<double>(platform::NanosecondsPerMillisecond),
           elapsed / 1.0e3 / ColumnCount);
}

// 소멸에만 닿는 텍스처도 읽는다. 좌표는 world 위치다.
TEST(BakeSkyCloud_ExtinctionTexture) {
    constexpr AssetId TexturedId = TestMaterialId(302);
    constexpr uint32 TextureSide = 4;
    // 모든 texel이 같은 값이라 표본 방식과 관계없이 값이 정해진다.
    constexpr float TexelValue = 0.5f;
    const CloudFormula formula = [](const render::VolumetricCloudMediumPoint& point) noexcept {
        render::VolumetricCloudMediumValue value = ConstantCloudFormula(point);
        value.extinction = value.extinction * static_cast<double>(TexelValue);
        return value;
    };
    ConstantScene scene;
    REQUIRE(scene.ready);
    LinearColor texels[TextureSide * TextureSide];
    for (LinearColor& texel : texels) {
        texel = LinearColor(TexelValue, 1.0f, 2.0f, 1.0f);
    }

    BakeTestTextureSpec spec;
    spec.path = "/Game/Ignis/T_CloudNoise";
    spec.cube = false;
    spec.plainTexture2D = true;
    spec.size = TextureSide;
    spec.slices = 1;
    spec.texels = texels;
    auto texture = MakeBakeTestTexture(scene.fixture.set, Seed, spec);
    REQUIRE(static_cast<bool>(texture));
    REQUIRE(MakeCloudMaterial(
        scene.fixture, TexturedId, "/Game/Ignis/M_CloudTextured",
        [&](CloudGraph& cloud, Material&) noexcept {
            material::TextureSampleParameter2DProperties sample(
                cloud.graph.registry.ObjectAllocator());
            sample.texture.assetId = texture.Value();
            sample.parameterId = Guid{TestMaterialGraphHigh, 0x999};
            auto name = cloud.graph.registry.Names()->TryIntern("CloudNoise");
            if (!name) {
                cloud.status = Result<void>::Failure(name.Error());
                return;
            }

            sample.parameterName = name.Value();
            const Guid node = cloud.Node("Material.TextureSampleParameter2D", sample);
            const Guid position = cloud.Node("Material.WorldPosition");
            cloud.Link(cloud.Binary("Material.Multiply", position, "XY",
                                    cloud.Scalar(InverseStripePeriod), "Result"),
                       "Result", node, "Coordinates");
            cloud.ToCloud(cloud.Binary("Material.Multiply", node, "R", cloud.Color(CloudExtinction),
                                       "Result"),
                          "Extinction");
            cloud.ConstantLook();
        }));
    REQUIRE(SyncReferences(scene.fixture, TexturedId));
    REQUIRE(scene.fixture.UseCloudMaterial(scene.parts.cloud, TexturedId));
    CHECK(CaptureMatches(
        scene.fixture, scene.parts, formula, [](render::VolumetricCloudTraceInput&) noexcept {},
        2.0e-3));
}

constexpr float PhaseG = 0.5f;
constexpr float PhaseG2 = -0.3f;
constexpr float PhaseBlend = 0.25f;
constexpr float MultiContribution = 1.5f;
constexpr float MultiOcclusion = 0.4f;
constexpr float MultiEccentricity = 0.6f;
constexpr float CloudOcclusion = 0.3f;
// 정규 고도가 이보다 낮으면 보수 밀도가 0 이하다.
constexpr float EmptyBelow = 0.4f;

render::VolumetricCloudMediumValue
AdvancedFormula(const render::VolumetricCloudMediumPoint& point) noexcept {
    render::VolumetricCloudMediumValue value = ConstantCloudFormula(point);
    value.ambientOcclusion = CloudOcclusion;
    value.phaseG = PhaseG;
    value.phaseG2 = PhaseG2;
    value.phaseBlend = PhaseBlend;
    value.multiScatteringScattering = MultiContribution;
    value.multiScatteringExtinction = MultiOcclusion;
    value.multiScatteringPhase = MultiEccentricity;
    return value;
}

// 위상과 다중 산란 배율의 핀을 잇는다(AdvancedFormula의 값).
void LinkAdvanced(CloudGraph& cloud, const Guid& output) noexcept {
    cloud.Link(cloud.Scalar(PhaseG), "Result", output, "PhaseG");
    cloud.Link(cloud.Scalar(PhaseG2), "Result", output, "PhaseG2");
    cloud.Link(cloud.Scalar(PhaseBlend), "Result", output, "PhaseBlend");
    cloud.Link(cloud.Scalar(MultiContribution), "Result", output, "MultiScatteringContribution");
    cloud.Link(cloud.Scalar(MultiOcclusion), "Result", output, "MultiScatteringOcclusion");
    cloud.Link(cloud.Scalar(MultiEccentricity), "Result", output, "MultiScatteringEccentricity");
}

// 고급 출력의 갈래마다 참조와 같다: 옥타브 수, 표본마다 위상, 지면 기여, AO로 바꾸는 하늘빛, 산란
// 배율 자르기, 그림자 맵 방식.
TEST(BakeSkyCloud_AdvancedOutputs) {
    struct Case {
        const char* name;
        material::VolumetricAdvancedOutputProperties properties;
        bool overridesOcclusion;
    };

    using Properties = material::VolumetricAdvancedOutputProperties;
    const auto properties = [](auto&& edit) noexcept {
        Properties value;
        edit(value);
        return value;
    };
    const Case cases[] = {
        {"defaults", Properties{}, false},
        {"one octave",
         properties([](Properties& p) noexcept { p.multiScatteringApproximationOctaveCount = 1; }),
         false},
        {"two octaves, no clamp", properties([](Properties& p) noexcept {
             p.multiScatteringApproximationOctaveCount = 2;
             p.clampMultiScatteringContribution = false;
         }),
         true},
        {"per sample phase, ground", properties([](Properties& p) noexcept {
             p.perSamplePhaseEvaluation = true;
             p.groundContribution = true;
         }),
         false},
        {"shadow map", properties([](Properties& p) noexcept { p.rayMarchVolumeShadow = false; }),
         false},
    };
    ConstantScene scene;
    REQUIRE(scene.ready);
    uint64 number = 310;
    char path[] = "/Game/Ignis/M_CloudAdvanced0";
    for (const Case& test : cases) {
        const AssetId id = TestMaterialId(number++);
        REQUIRE(MakeCloudMaterial(
            scene.fixture, id, StringView(path), [&](CloudGraph& cloud, Material&) noexcept {
                cloud.Constant();
                const Guid output =
                    cloud.Node("Material.VolumetricAdvancedOutput", test.properties);
                LinkAdvanced(cloud, output);
                if (test.overridesOcclusion) {
                    cloud.ToCloud(cloud.Scalar(CloudOcclusion), "AmbientOcclusion");
                }
            }));
        ++path[sizeof(path) - 2];
        REQUIRE(scene.fixture.UseCloudMaterial(scene.parts.cloud, id));
        printf("  %s\n", test.name);
        CHECK(CaptureMatches(
            scene.fixture, scene.parts, &AdvancedFormula,
            [&](render::VolumetricCloudTraceInput& input) noexcept {
                input.advanced = true;
                input.octaveCount = test.properties.multiScatteringApproximationOctaveCount;
                input.perSamplePhase = test.properties.perSamplePhaseEvaluation;
                input.groundContribution = test.properties.groundContribution;
                input.clampsMultiScattering = test.properties.clampMultiScatteringContribution;
                input.overridesAmbientOcclusion = test.overridesOcclusion;
                if (test.properties.rayMarchVolumeShadow) {
                    input.lightTransmittance = render::VolumetricCloudLightTransmittance::RayMarch;
                }
            }));
    }
}

// 보수 밀도: 0 이하인 표본은 건너뛰고, 소멸이 그 값을 다시 읽는다(VolumetricAdvancedInput).
// 광선마다 읽는 위상과 산란 배율은 카메라가 층 아래(밀도 0 이하)에 있어도 머티리얼의 값이다. 빈
// 공간 건너뛰기 출력은 읽지 않는다.
TEST(BakeSkyCloud_ConservativeDensity) {
    constexpr AssetId DensityId = TestMaterialId(320);
    constexpr uint32 DensityOctaves = 2;
    const CloudFormula formula = [](const render::VolumetricCloudMediumPoint& point) noexcept {
        render::VolumetricCloudMediumValue value = AdvancedFormula(point);
        value.conservativeDensity = point.normAltitude - static_cast<double>(EmptyBelow);
        value.extinction = value.extinction * value.conservativeDensity;
        return value;
    };
    ConstantScene scene;
    REQUIRE(scene.ready);
    REQUIRE(MakeCloudMaterial(
        scene.fixture, DensityId, "/Game/Ignis/M_CloudDensity",
        [](CloudGraph& cloud, Material&) noexcept {
            const Guid sample = cloud.Node("Material.CloudSampleAttribute");
            const Guid density = cloud.Binary("Material.Add", sample, "NormAltitudeInLayer",
                                              cloud.Scalar(-EmptyBelow), "Result");
            material::VolumetricAdvancedOutputProperties properties;
            properties.multiScatteringApproximationOctaveCount = DensityOctaves;
            const Guid output = cloud.Node("Material.VolumetricAdvancedOutput", properties);
            cloud.Link(density, "Result", output, "ConservativeDensity");
            LinkAdvanced(cloud, output);
            const Guid skipping = cloud.Node("Material.VolumetricCloudEmptySpaceSkippingOutput");
            cloud.Link(cloud.Scalar(0.0f), "Result", skipping, "ContainsMatter");
            const Guid input = cloud.Node("Material.VolumetricAdvancedInput");
            material::ComponentMaskProperties mask;
            mask.r = true;
            const Guid amount = cloud.Node("Material.ComponentMask", mask);
            cloud.Link(input, "ConservativeDensity as Float3", amount, "Input");
            cloud.ToCloud(cloud.Binary("Material.Multiply", amount, "Result",
                                       cloud.Color(CloudExtinction), "Result"),
                          "Extinction");
            cloud.ConstantLook();
        }));
    REQUIRE(scene.fixture.UseCloudMaterial(scene.parts.cloud, DensityId));
    CHECK(CaptureMatches(
        scene.fixture, scene.parts, formula,
        [](render::VolumetricCloudTraceInput& input) noexcept {
            input.advanced = true;
            input.clampsMultiScattering = true;
            input.hasConservativeDensity = true;
            input.octaveCount = DensityOctaves;
            input.lightTransmittance = render::VolumetricCloudLightTransmittance::RayMarch;
        },
        2.0e-3));
}

// NaN과 음수는 0이다: 소멸이면 구름이 없고, albedo·발광이면 그 항만 없다.
TEST(BakeSkyCloud_StrangeValues) {
    struct Case {
        const char* pin;
        bool isNaN;
        CloudFormula formula;
    };

    const CloudFormula noExtinction = [](const render::VolumetricCloudMediumPoint& p) noexcept {
        render::VolumetricCloudMediumValue value = ConstantCloudFormula(p);
        value.extinction = Vec3d();
        return value;
    };
    const CloudFormula noAlbedo = [](const render::VolumetricCloudMediumPoint& p) noexcept {
        render::VolumetricCloudMediumValue value = ConstantCloudFormula(p);
        value.albedo = Vec3d();
        return value;
    };
    const CloudFormula noEmissive = [](const render::VolumetricCloudMediumPoint& p) noexcept {
        render::VolumetricCloudMediumValue value = ConstantCloudFormula(p);
        value.emissive = Vec3d();
        return value;
    };
    const Case cases[] = {
        {"Extinction", true, noExtinction},  {"Albedo", true, noAlbedo},
        {"EmissiveColor", true, noEmissive}, {"Extinction", false, noExtinction},
        {"Albedo", false, noAlbedo},         {"EmissiveColor", false, noEmissive}};
    ConstantScene scene;
    REQUIRE(scene.ready);
    uint64 number = 330;
    char path[] = "/Game/Ignis/M_CloudStrange0";
    for (const Case& test : cases) {
        const AssetId id = TestMaterialId(number++);
        REQUIRE(MakeCloudMaterial(
            scene.fixture, id, StringView(path), [&](CloudGraph& cloud, Material&) noexcept {
                // 정규 고도 − 2는 늘 음수다. 그 제곱근은 NaN이다.
                const Guid sample = cloud.Node("Material.CloudSampleAttribute");
                Guid value = cloud.Binary("Material.Add", sample, "NormAltitudeInLayer",
                                          cloud.Scalar(-2.0f), "Result");
                if (test.isNaN) {
                    const Guid root = cloud.Node("Material.SquareRoot");
                    cloud.Link(value, "Result", root, "Input");
                    value = root;
                }

                const StringView pins[] = {"Extinction", "Albedo", "EmissiveColor"};
                const LinearColor colors[] = {CloudExtinction, CloudAlbedo, CloudEmissive};
                for (uint32 index = 0; index < 3; ++index) {
                    const bool isStrange = pins[index] == StringView(test.pin);
                    cloud.ToCloud(isStrange ? value : cloud.Color(colors[index]), pins[index]);
                }
            }));
        ++path[sizeof(path) - 2];
        REQUIRE(scene.fixture.UseCloudMaterial(scene.parts.cloud, id));
        printf("  %s %s\n", test.pin, test.isNaN ? "NaN" : "negative");
        CHECK(CaptureMatches(scene.fixture, scene.parts, test.formula));
    }
}

// 광원: 태양 둘, Movable 태양, 대기 없는 directional, 산란 배율 0, 표본마다 대기 투과율(낮은 태양).
TEST(BakeSkyCloud_Lights) {
    constexpr double LowPitch = -2.0;
    for (const bool hasAtmosphere : {false, true}) {
        ConstantScene scene(hasAtmosphere);
        REQUIRE(scene.ready);
        CloudFixture& fixture = scene.fixture;
        scene.parts.suns[1] = fixture.AddSun(ComponentMobility::Movable, 1, SunIntensity * 0.5f,
                                             SunPitch * 2.0, 120.0);
        REQUIRE(!scene.parts.suns[1].IsNull());
        printf("  atmosphere %d\n", hasAtmosphere ? 1 : 0);
        CHECK(CaptureMatches(fixture, scene.parts));

        REQUIRE(fixture.EditSun(scene.parts.suns[0], [](DirectionalLightComponent& light) noexcept {
            return light.SetCloudScatteredLuminanceScale(LinearColor::Black());
        }));
        CHECK(CaptureMatches(fixture, scene.parts));

        REQUIRE(fixture.EditSun(
            scene.parts.suns[0], [&](DirectionalLightComponent& light) noexcept -> Result<void> {
                if (auto scale = light.SetCloudScatteredLuminanceScale(LinearColor::White());
                    !scale) {
                    return scale;
                }

                return light.SetRelativeRotation(
                    Rotator<double>(LowPitch, 0.0, 0.0).ToQuaternion());
            }));
        for (const bool isPerSample : {false, true}) {
            REQUIRE(fixture.EditCloud(scene.parts.cloud, [&](VolumetricCloudComponent& c) noexcept {
                return c.SetUsePerSampleAtmosphericLightTransmittance(isPerSample);
            }));
            CHECK(CaptureMatches(fixture, scene.parts));
        }
    }
}

// 관측 위치가 층의 아래·안·위이고, 추적 범위의 설정마다 참조와 같다.
TEST(BakeSkyCloud_ViewAndRange) {
    ConstantScene scene;
    REQUIRE(scene.ready);
    CloudFixture& fixture = scene.fixture;
    for (const double heightKm : {0.5, 3.0, 8.0}) {
        scene.parts.position = Vec3d(1000.0, -2000.0, heightKm * KmToCm);
        REQUIRE(fixture.EditSky([&](SkyLightComponent& sky) noexcept {
            return sky.SetRelativeLocation(scene.parts.position);
        }));
        printf("  height %g km\n", heightKm);
        CHECK(CaptureMatches(fixture, scene.parts));
    }

    REQUIRE(fixture.EditCloud(
        scene.parts.cloud, [](VolumetricCloudComponent& cloud) noexcept -> Result<void> {
            if (auto mode = cloud.SetTracingMaxDistanceMode(
                    VolumetricCloudTracingMaxDistanceMode::DistanceFromPointOfView);
                !mode) {
                return mode;
            }

            if (auto start = cloud.SetTracingStartDistanceFromCamera(4.0f); !start) {
                return start;
            }

            return cloud.SetTracingMaxDistance(12.0f);
        }));
    CHECK(CaptureMatches(fixture, scene.parts));
}

// 공중 원근: 시작 거리가 있으면 Mie와 Rayleigh를 나누고, fade만 있으면 나누지 않는다.
TEST(BakeSkyCloud_AerialPerspective) {
    struct Case {
        float rayleighStart;
        float rayleighFade;
        float mieStart;
        float mieFade;
    };

    const Case cases[] = {
        {3.0f, 0.0f, 0.0f, 0.0f}, {2.0f, 6.0f, 5.0f, 3.0f}, {0.0f, 8.0f, 0.0f, 8.0f}};
    ConstantScene scene;
    REQUIRE(scene.ready);
    BakeExtractResult plain;
    REQUIRE(scene.fixture.Extract(plain).IsOk());
    REQUIRE(CapturedSky(plain) != nullptr);
    for (const Case& test : cases) {
        REQUIRE(scene.fixture.EditCloud(
            scene.parts.cloud, [&](VolumetricCloudComponent& cloud) noexcept -> Result<void> {
                (void)cloud.SetAerialPerspectiveRayleighScatteringStartDistance(test.rayleighStart);
                (void)cloud.SetAerialPerspectiveRayleighScatteringFadeDistance(test.rayleighFade);
                (void)cloud.SetAerialPerspectiveMieScatteringStartDistance(test.mieStart);
                return cloud.SetAerialPerspectiveMieScatteringFadeDistance(test.mieFade);
            }));
        printf("  rayleigh %g/%g mie %g/%g\n", static_cast<double>(test.rayleighStart),
               static_cast<double>(test.rayleighFade), static_cast<double>(test.mieStart),
               static_cast<double>(test.mieFade));
        CHECK(CaptureMatches(scene.fixture, scene.parts));

        BakeExtractResult result;
        REQUIRE(scene.fixture.Extract(result).IsOk());
        REQUIRE(CapturedSky(result) != nullptr);
        const bool isSplit = test.rayleighStart > 0.0f || test.mieStart > 0.0f;
        CHECK(SameFaces(*CapturedSky(result), *CapturedSky(plain)) == !isSplit);
    }
}

// 격자는 min(N, 256)이다. N이 512면 256 격자의 이웃 기둥 넷을 섞은 값이고, 그 아래면 texel마다
// 추적한 값이다. 하늘 꼭대기만 층에 닿게 해 광선을 줄인다.
TEST(BakeSkyCloud_GridSize) {
    constexpr uint32 GridSide = 256;
    constexpr float NarrowDistanceKm = CloudBottomKm * 1.01f;
    ConstantScene scene(false);
    REQUIRE(scene.ready);
    CloudFixture& fixture = scene.fixture;
    REQUIRE(fixture.EditCloud(scene.parts.cloud, [](VolumetricCloudComponent& cloud) noexcept {
        return cloud.SetTracingStartMaxDistance(NarrowDistanceKm);
    }));
    for (const uint32 size : {128u, 512u}) {
        REQUIRE(fixture.EditSky([&](SkyLightComponent& sky) noexcept {
            return sky.SetCubemapResolution(static_cast<int32>(size));
        }));
        BakeExtractResult result;
        REQUIRE(fixture.Extract(result).IsOk());
        const BakeSky* sky = CapturedSky(result);
        REQUIRE(sky != nullptr);
        CloudReference reference(fixture.env.allocator, &ConstantCloudFormula);
        REQUIRE(reference.Prepare(fixture, scene.parts,
                                  [](render::VolumetricCloudTraceInput&) noexcept {}));

        // 위를 보는 면의 가운데 줄과 구름의 가장자리를 지나는 줄이다.
        const uint32 face = NearestSkyTexel(16, Vec3d::UnitZ()).face;
        uint32 lit = 0;
        uint32 dark = 0;
        for (const uint32 y : {size / 2, size / 2 + size / 32, size / 2 + size / 16}) {
            for (uint32 x = 0; x < size; ++x) {
                Vec3d expected;
                if (size <= GridSide) {
                    expected = reference.Sky(SkyTexel{face, x, y}.Direction(size));
                } else {
                    // texel 가운데는 격자 칸의 1/4이나 3/4 자리다.
                    const double gridX = (x + 0.5) * 0.5 - 0.5;
                    const double gridY = (y + 0.5) * 0.5 - 0.5;
                    for (uint32 corner = 0; corner < 4; ++corner) {
                        const double cellX = floor(gridX) + (corner & 1);
                        const double cellY = floor(gridY) + (corner >> 1);
                        const double weight =
                            (1.0 - math::Abs(gridX - cellX)) * (1.0 - math::Abs(gridY - cellY));
                        const auto clampCell = [](double cell) noexcept {
                            return static_cast<uint32>(math::Clamp(cell, 0.0, GridSide - 1.0));
                        };
                        const SkyTexel column{face, clampCell(cellX), clampCell(cellY)};
                        expected = expected + reference.Sky(column.Direction(GridSide)) * weight;
                    }
                }

                const Vec3d value = SkyValue(*sky, SkyTexel{face, x, y});
                (expected.z > 0.0 ? lit : dark) += 1;
                if (!NearRelative(value, expected, CloudTolerance)) {
                    CHECK(false);
                    return;
                }
            }
        }

        CHECK((lit > 0 && dark > 0));
    }
}

} // namespace bake_sky_cloud_tests_file

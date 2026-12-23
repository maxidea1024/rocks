// 구름 용도의 머티리얼 평가 시험이다(Docs/Design/Ignis 14.13.3·14.13.4·14.13.10절 — CPU 단독): 문맥
// 값의 구름 규칙, 표본점 공급, 뿌리와 정의 읽기, 매질(보수 밀도로 고른 점만 평가).
#include "../Private/Material/BakeCloudMedium.h"
#include "../Private/Material/BakeCloudProgram.h"
#include "../Private/Material/BakeCloudSupply.h"
#include "../Private/Material/BakeMaterialScan.h"
#include "BakeMaterialEvalFixture.h"
#include "BakeMaterialSupplyFixture.h"

#include <Base/InitializerList.h>
#include <MaterialSchema/MaterialTraitsDesc.h>
#include <Renderer/VolumetricCloud.h>
#include <Renderer/VolumetricCloudTrace.h>

#include <stdio.h>

using namespace rocks;
namespace bake_cloud_material_tests_file {

using namespace rocks::bake_material;
using namespace rocks::bake_material_test;
using namespace rocks::material;
using render::VolumetricCloudMediumPoint;
using render::VolumetricCloudMediumUse;
using render::VolumetricCloudMediumValue;

namespace {

constexpr uint32 Points = BakeMaterialLanes;
constexpr Vec3d Camera(1000.0, -2000.0, 300.0);
constexpr float UnitTolerance = 1.0e-6f;

// 표본점마다 값이 다르다. 고도는 층 바닥부터 칸마다 100 cm씩 오른다.
struct PointSet {
    PointSet() noexcept {
        for (uint32 index = 0; index < Points; ++index) {
            VolumetricCloudMediumPoint& point = values[index];
            point.worldCm = Camera + Vec3d(0.0, 300.0 * (index + 1), 400.0 * (index + 1));
            point.altitudeInLayerCm = 100.0 * index;
            point.altitudeCm = 50000.0 + point.altitudeInLayerCm;
            point.normAltitude = index / static_cast<double>(Points);
            point.shadowDistanceCm = 10.0 * index;
            point.skippingRadiusCm = 7.0 * index;
        }
    }

    Span<const VolumetricCloudMediumPoint> View(uint32 count = Points) const noexcept {
        return Span<const VolumetricCloudMediumPoint>(values, count);
    }

    VolumetricCloudMediumPoint values[Points];
};

// 구름 규칙의 공급 시험 틀이다. f.Call이 값 하나를 읽는다.
struct CloudSupplyFixture : SupplyFixture {
    CloudSupplyFixture() noexcept {
        CHECK(table.Build(BakeMaterialUse::Cloud).IsOk());
        supply.SetPoints(points.View(), {});
    }

    PointSet points;
    BakeCloudSupply supply{table, values, view, Camera};
};

bool IsInvalidArgument(const Result<void>& result) noexcept {
    return !result && result.Error() == ErrorCode::InvalidArgument;
}

// 구름 매질 시험 틀이다. Add로 결과를 모으고 Build로 모듈과 매질을 만든다.
struct MediumFixture : EvalFixture {
    MediumFixture() noexcept {
        CHECK(table.Build(BakeMaterialUse::Cloud).IsOk());
    }

    IrValueId CloudValue(StringView name, uint8 components = 1) noexcept {
        return Input(name, IrFloat(components), IrFrequency::Pixel);
    }

    IrValueId Color(IrValueId scalar) noexcept {
        return Take(builder.Splat(scalar, 3));
    }

    void Output(uint32 index, IrValueId scalar) noexcept {
        static constexpr StringView Slots[BakeCloudOutputs] = {
            "VolumetricAdvancedMaterialOutput0", "VolumetricAdvancedMaterialOutput1",
            "VolumetricAdvancedMaterialOutput2", "VolumetricAdvancedMaterialOutput3",
            "VolumetricAdvancedMaterialOutput4", "VolumetricAdvancedMaterialOutput5",
            "VolumetricAdvancedMaterialOutput6"};
        Extra(IrEntry::CustomOutput, Slots[index], Take(builder.Splat(scalar, 4)));
    }

    // 고급 출력 0–6이다. 0–5는 0.1 × (번호 + 1)이고 6은 density다.
    void Outputs(IrValueId density) noexcept {
        for (uint32 index = 0; index < BakeCloudConservativeDensity; ++index) {
            Output(index, Float(0.1f * static_cast<float>(index + 1)));
        }

        Output(BakeCloudConservativeDensity, density);
    }

    bool BuildCloud(Span<const IrDefine> defines) noexcept {
        if (!BuildModule({}) || !module.AddDefines(defines)) {
            return false;
        }

        values.constants = Move(constants);
        program.module = &module;
        program.table = &table;
        program.values = &values;
        program.cameraCm = Camera;
        return true;
    }

    Result<void> Link() noexcept {
        return LinkBakeCloudProgram(program, trace);
    }

    BakeMaterialValues values{allocator};
    BakeCloudProgram program;
    render::VolumetricCloudTraceInput trace;
    PointSet points;
};

} // namespace

// 구름 규칙의 짝: 굽기가 못 내는 값은 표면과 같고, 메시·평가기 출처와 인스턴스 값이 없고, 인자
// 없는 값은 모두 공급이 채운다.
TEST(BakeCloudMaterial_RuleTable) {
    CloudSupplyFixture f;
    BakeContextTable surface(f.allocator);
    REQUIRE(surface.Build(BakeMaterialUse::Surface).IsOk());
    const Span<const MaterialContextValue> values = MaterialContextValues();
    REQUIRE((f.table.Size() == values.Size() && f.table.Use() == BakeMaterialUse::Cloud));
    uint32 cloudValues = 0;
    for (usize index = 0; index < values.Size(); ++index) {
        const BakeContextRule& rule = f.table.Rule(index);
        const bool isUnsupported = rule.source == BakeContextSource::Unsupported;
        CHECK(isUnsupported == (surface.Rule(index).source == BakeContextSource::Unsupported));
        CHECK(!rule.instance);
        CHECK((rule.source != BakeContextSource::Geometry &&
               rule.source != BakeContextSource::Primitive &&
               rule.source != BakeContextSource::Evaluator));
        cloudValues += rule.source == BakeContextSource::Cloud ? 1 : 0;
        // IR 형이 없는 값(텍스처 기술자)은 평가기가 Extern으로 읽지 않는다.
        IrType type;
        if (isUnsupported || values[index].argumentCount > 0 ||
            !MaterialContextValueIrType(values[index], type)) {
            continue;
        }

        const auto filled = f.Call(f.supply, values[index].name, f.VertexBatch());
        CHECK(filled.IsOk());
        if (!filled) {
            printf("  %.*s\n", static_cast<int>(values[index].name.ByteCount()),
                   values[index].name.Data());
        }
    }

    // 이름이 문맥 값 테이블에 없으면 여기가 준다.
    CHECK(cloudValues == 23);
}

// 표본점과 관측 위치에서 오는 값이다. 칸마다 자기 점의 값이다.
TEST(BakeCloudMaterial_PointValues) {
    CloudSupplyFixture f;
    const BakeMaterialBatch batch = f.VertexBatch();
    for (const StringView name : {StringView("WorldPosition"), StringView("LocalPosition"),
                                  StringView("CloudEmptySpaceSkippingSphereCenterWorldPosition")}) {
        REQUIRE(f.Call(f.supply, name, batch).IsOk());
        const bool isDouble = f.width == 6;
        for (const uint32 lane : {0u, 5u, Points - 1}) {
            const Vec3d& world = f.points.values[lane].worldCm;
            const float expected[] = {static_cast<float>(world.x), static_cast<float>(world.y),
                                      static_cast<float>(world.z)};
            CHECK((isDouble ? f.MatchesDouble(lane, world) : f.Matches(lane, expected)));
        }
    }

    REQUIRE(f.Call(f.supply, "TranslatedWorldPosition", batch).IsOk());
    const float translated[] = {0.0f, 900.0f, 1200.0f};
    CHECK((f.width == 3 && f.Matches(2, translated)));
    REQUIRE(f.Call(f.supply, "CameraVector", batch).IsOk());
    const float toCamera[] = {0.0f, -0.6f, -0.8f};
    CHECK(f.Matches(2, toCamera, UnitTolerance));
    REQUIRE(f.Call(f.supply, "ReflectionVector", batch).IsOk());
    const float reflected[] = {0.0f, 0.6f, 0.8f};
    CHECK(f.Matches(2, reflected, UnitTolerance));

    struct ScalarCase {
        StringView name;
        double VolumetricCloudMediumPoint::* member;
    };

    const ScalarCase scalars[] = {
        {"CloudSampleAltitude", &VolumetricCloudMediumPoint::altitudeCm},
        {"CloudSampleAltitudeInLayer", &VolumetricCloudMediumPoint::altitudeInLayerCm},
        {"CloudSampleNormAltitudeInLayer", &VolumetricCloudMediumPoint::normAltitude},
        {"CloudSampleShadowSampleDistance", &VolumetricCloudMediumPoint::shadowDistanceCm},
        {"CloudEmptySpaceSkippingSphereRadius", &VolumetricCloudMediumPoint::skippingRadiusCm}};
    for (const ScalarCase& item : scalars) {
        REQUIRE(f.Call(f.supply, item.name, batch).IsOk());
        for (const uint32 lane : {0u, 5u, Points - 1}) {
            CHECK(f.Value(lane) == static_cast<float>(f.points.values[lane].*item.member));
        }
    }

    REQUIRE(f.Call(f.supply, "CameraPosition", batch, true).IsOk());
    CHECK(f.MatchesDouble(0, Camera));
    REQUIRE(f.Call(f.supply, "PreViewTranslation", batch, true).IsOk());
    CHECK(f.MatchesDouble(0, -Camera));
}

// 보수 밀도는 주지 않으면 1이고, 주면 칸마다의 값이다. 길이가 다르면 계약 위반이다.
TEST(BakeCloudMaterial_ConservativeDensityValue) {
    CloudSupplyFixture f;
    REQUIRE(f.Call(f.supply, "VolumeSampleConservativeDensity", f.VertexBatch()).IsOk());
    const float ones[] = {1.0f, 1.0f, 1.0f, 1.0f};
    CHECK((f.width == 4 && f.Matches(Points - 1, ones)));

    Vec4 densities[Points];
    for (uint32 lane = 0; lane < Points; ++lane) {
        densities[lane] = Vec4(static_cast<float>(lane), 1.0f, 2.0f, 3.0f);
    }

    f.supply.SetPoints(f.points.View(), densities);
    REQUIRE(f.Call(f.supply, "VolumeSampleConservativeDensity", f.VertexBatch()).IsOk());
    const float expected[] = {5.0f, 1.0f, 2.0f, 3.0f};
    CHECK(f.Matches(5, expected));

    f.supply.SetPoints(f.points.View(), Span<const Vec4>(densities, Points - 1));
    CHECK(IsInvalidArgument(f.Call(f.supply, "VolumeSampleConservativeDensity", f.VertexBatch())));
}

// 메시도 화면도 없는 값의 상수와, 인자를 받는 값이다.
TEST(BakeCloudMaterial_ConstantValues) {
    struct Expected {
        StringView name;
        uint32 components;
        float values[BakeContextComponents];
    };

    constexpr float RightAngle = 1.57079632679489661923f;
    const Expected expected[] = {{"VertexColor", 4, {1.0f, 1.0f, 1.0f, 1.0f}},
                                 {"VertexNormal", 3, {0.0f, 0.0f, 1.0f}},
                                 {"VertexTangent", 3, {1.0f, 0.0f, 0.0f}},
                                 {"PixelNormal", 3, {0.0f, 0.0f, 1.0f}},
                                 {"TwoSidedSign", 1, {1.0f}},
                                 {"ViewFieldOfView", 2, {RightAngle, RightAngle}},
                                 {"ViewTanHalfFieldOfView", 2, {1.0f, 1.0f}},
                                 {"IsOrthographic", 1, {0.0f}},
                                 {"PerInstanceFadeAmount", 1, {1.0f}},
                                 {"DistanceCullFade", 1, {1.0f}}};
    CloudSupplyFixture f;
    const BakeMaterialBatch batch = f.VertexBatch();
    for (const Expected& item : expected) {
        const bool filled = f.Call(f.supply, item.name, batch, true).IsOk();
        const bool passed = filled && f.width == item.components &&
                            f.Matches(0, Span<const float>(item.values, item.components));
        if (!passed) {
            printf("  %.*s: width %u value %g\n", static_cast<int>(item.name.ByteCount()),
                   item.name.Data(), f.width, static_cast<double>(f.Value(0)));
        }

        CHECK(passed);
    }

    // 굽기 pass가 아니고 반사 capture다.
    REQUIRE(f.Call(f.supply, "LightBakePass", batch, true).IsOk());
    CHECK(f.words[0] == 0);
    REQUIRE(f.Call(f.supply, "ReflectionCapturePass", batch, true).IsOk());
    CHECK(f.words[0] == 1);

    f.SetUIntArgument(0, 1);
    REQUIRE(f.Call(f.supply, "TexCoord", batch, true).IsOk());
    const float origin[] = {0.0f, 0.0f};
    CHECK(f.Matches(0, origin));

    // 접선 기저는 단위 행렬이다. 노멀만 정규화한다.
    const float vector[] = {0.0f, 3.0f, 4.0f};
    f.SetFloatArgument(0, vector);
    REQUIRE(f.Call(f.supply, "TransformTangentVectorToWorld", batch, true).IsOk());
    CHECK(f.Matches(0, vector));
    REQUIRE(f.Call(f.supply, "TransformTangentNormalToWorld", batch, true).IsOk());
    const float unit[] = {0.0f, 0.6f, 0.8f};
    CHECK(f.Matches(0, unit, UnitTolerance));

    // frac(−관측 위치 / 700) × 700이다.
    const float period[] = {700.0f, 700.0f, 700.0f};
    f.SetFloatArgument(0, period);
    REQUIRE(f.Call(f.supply, "PeriodicWorldOrigin", batch, true).IsOk());
    const float wrapped[] = {400.0f, 600.0f, 400.0f};
    CHECK(f.Matches(0, wrapped, 1.0e-3f));
}

// 공급의 계약: 격자 묶음, 점보다 많은 칸, 좁은 칸의 점 값, 표면 용도의 테이블은 거부한다.
TEST(BakeCloudMaterial_SupplyContract) {
    CloudSupplyFixture f;
    CHECK(IsInvalidArgument(f.Call(f.supply, "WorldPosition", f.Grid())));
    CHECK(IsInvalidArgument(f.Call(f.supply, "WorldPosition", f.VertexBatch(), true)));
    CHECK(IsInvalidArgument(f.Call(f.supply, "DistanceToNearestSurface", f.VertexBatch())));
    f.supply.SetPoints(f.points.View(Points - 1), {});
    CHECK(IsInvalidArgument(f.Call(f.supply, "WorldPosition", f.VertexBatch())));
    CHECK(f.supply.Texture(0) == nullptr);

    BakeContextTable surface(f.allocator);
    REQUIRE(surface.Build(BakeMaterialUse::Surface).IsOk());
    BakeCloudSupply wrong(surface, f.values, f.view, Camera);
    wrong.SetPoints(f.points.View(), {});
    CHECK(IsInvalidArgument(f.Call(wrong, "TwoSidedSign", f.VertexBatch())));
}

// 훑기는 구름의 뿌리에 닿는 값만 본다: 구름이 쓰지 않는 결과의 미지원 값은 막지 않는다.
TEST(BakeCloudMaterial_ScanRoots) {
    for (const bool isReached : {false, true}) {
        MediumFixture f;
        const IrValueId distance = f.CloudValue("DistanceToNearestSurface");
        f.Extra(IrEntry::Surface, isReached ? "Emissive" : "Specular",
                isReached ? f.Color(distance) : distance);
        f.Extra(IrEntry::Surface, "SubsurfaceColor", f.Color(f.Float(0.5f)));
        REQUIRE(f.BuildModule({}));
        MaterialTraitsDesc traits;
        traits.domain = MaterialDomain::Volume;
        BakeMaterialScan scan(f.allocator);
        REQUIRE(ScanBakeMaterial(f.module, traits, f.table, scan).IsOk());
        CHECK(scan.unsupported.IsEmpty() != isReached);
    }
}

// 결과가 없는 칸은 셰이더의 기본 속성이고, 소멸만 물으면 소멸만 채운다.
TEST(BakeCloudMaterial_MediumDefaults) {
    MediumFixture f;
    f.Extra(IrEntry::Surface, "BaseColor", f.Color(f.CloudValue("CloudSampleNormAltitudeInLayer")));
    REQUIRE((f.BuildCloud({}) && f.Link().IsOk()));
    CHECK((!f.program.advanced && !f.program.hasConservativeDensity && !f.trace.advanced));
    BakeCloudMedium medium(f.allocator, f.program);
    VolumetricCloudMediumValue values[Points];
    CHECK(
        IsInvalidArgument(medium.Sample(VolumetricCloudMediumUse::Full, f.points.View(), values)));
    REQUIRE(medium.Prepare().IsOk());
    REQUIRE(medium.Sample(VolumetricCloudMediumUse::Full, f.points.View(), values).IsOk());
    for (uint32 lane = 0; lane < Points; ++lane) {
        const VolumetricCloudMediumValue& value = values[lane];
        CHECK(value.extinction == Vec3d(1.0, 1.0, 1.0));
        CHECK(value.albedo.y == f.points.values[lane].normAltitude);
        CHECK((value.emissive == Vec3d() && value.ambientOcclusion == 1.0 &&
               value.conservativeDensity == 1.0));
    }

    VolumetricCloudMediumValue only[3];
    REQUIRE(medium.Sample(VolumetricCloudMediumUse::Extinction, f.points.View(3), only).IsOk());
    CHECK((only[2].extinction == Vec3d(1.0, 1.0, 1.0) && only[2].albedo == Vec3d()));
    CHECK(IsInvalidArgument(medium.Sample(VolumetricCloudMediumUse::Full, f.points.View(2), only)));
    CHECK(IsInvalidArgument(medium.Sample(VolumetricCloudMediumUse::Full, {}, {})));
}

// 보수 밀도가 0 이하이거나 NaN인 점은 나머지를 평가하지 않고, 남은 점은 자기 자리의 값과 밀도를
// 받는다.
TEST(BakeCloudMaterial_MediumDensity) {
    constexpr float Bottom = 350.0f;
    MediumFixture f;
    const IrValueId altitude = f.CloudValue("CloudSampleAltitudeInLayer");
    // 밀도 = 고도 − 350이고, 그림자 거리가 495 cm를 넘으면 NaN이다.
    const IrValueId density = f.Binary(IrOp::Subtract, altitude, f.Float(Bottom));
    const IrValueId hole =
        f.Unary(IrOp::Sqrt, f.Binary(IrOp::Subtract, f.Float(495.0f),
                                     f.CloudValue("CloudSampleShadowSampleDistance")));
    const uint8 first[] = {0};
    const IrValueId given = f.Swizzle(f.CloudValue("VolumeSampleConservativeDensity", 4), first);
    f.Outputs(f.Binary(IrOp::Add, density, f.Binary(IrOp::Multiply, hole, f.Float(0.0f))));
    f.Extra(IrEntry::Surface, "SubsurfaceColor", f.Color(altitude));
    f.Extra(IrEntry::Surface, "BaseColor", f.Color(given));
    const IrDefine defines[] = {{"MATERIAL_VOLUMETRIC_ADVANCED", 1},
                                {"MATERIAL_VOLUMETRIC_ADVANCED_CONSERVATIVE_DENSITY", 1}};
    REQUIRE((f.BuildCloud(defines) && f.Link().IsOk()));
    REQUIRE((f.program.advanced && f.program.hasConservativeDensity));
    BakeCloudMedium medium(f.allocator, f.program);
    REQUIRE(medium.Prepare().IsOk());
    VolumetricCloudMediumValue values[Points];
    REQUIRE(medium.Sample(VolumetricCloudMediumUse::Full, f.points.View(), values).IsOk());
    uint32 kept = 0;
    for (uint32 lane = 0; lane < Points; ++lane) {
        const VolumetricCloudMediumValue& value = values[lane];
        const double altitudeCm = f.points.values[lane].altitudeInLayerCm;
        const bool isKept = altitudeCm > Bottom && f.points.values[lane].shadowDistanceCm < 495.0;
        CHECK((value.conservativeDensity > 0.0) == isKept);
        if (!isKept) {
            CHECK((value.extinction == Vec3d() && value.phaseG == 0.0));
            continue;
        }

        ++kept;
        CHECK(value.conservativeDensity == altitudeCm - Bottom);
        CHECK(value.extinction.x == altitudeCm);
        CHECK(value.albedo.z == altitudeCm - Bottom);
        CHECK((value.phaseG == static_cast<double>(0.1f) &&
               value.multiScatteringPhase == static_cast<double>(0.1f * 6.0f)));
    }

    CHECK((kept > 0 && kept < Points));
    // 광선 값은 밀도가 0 이하여도 읽는다. 밀도는 평가한 그대로 공급된다.
    VolumetricCloudMediumValue ray[1];
    REQUIRE(medium.Sample(VolumetricCloudMediumUse::RayValues, f.points.View(1), ray).IsOk());
    CHECK((ray[0].conservativeDensity <= 0.0 && ray[0].albedo.z == ray[0].conservativeDensity &&
           ray[0].phaseG == static_cast<double>(0.1f) &&
           ray[0].multiScatteringPhase == static_cast<double>(0.1f * 6.0f)));
    // 모두 빈 묶음도 성공한다.
    VolumetricCloudMediumValue empty[2];
    REQUIRE(medium.Sample(VolumetricCloudMediumUse::Extinction, f.points.View(2), empty).IsOk());
    CHECK((empty[1].conservativeDensity == 100.0 - Bottom && empty[1].extinction == Vec3d()));
}

// 정의가 추적 입력의 고급 출력 칸이 된다. 정의가 없으면 그림자 맵 방식이다.
TEST(BakeCloudMaterial_LinkDefines) {
    MediumFixture f;
    f.Outputs(f.Float(1.0f));
    const IrDefine defines[] = {
        {"MATERIAL_VOLUMETRIC_ADVANCED", 1},
        {"MATERIAL_VOLUMETRIC_ADVANCED_PHASE_PERSAMPLE", 1},
        {"MATERIAL_VOLUMETRIC_ADVANCED_MULTISCATTERING_OCTAVE_COUNT", 2},
        {"MATERIAL_VOLUMETRIC_ADVANCED_OVERRIDE_AMBIENT_OCCLUSION", 1},
        {"MATERIAL_VOLUMETRIC_ADVANCED_CLAMP_MULTISCATTERING_CONTRIBUTION", 1},
        {"MATERIAL_VOLUMETRIC_ADVANCED_GROUND_CONTRIBUTION", 1},
        {"MATERIAL_VOLUMETRIC_ADVANCED_RAYMARCH_VOLUME_SHADOW", 1},
        {"MATERIAL_VOLUMETRIC_ADVANCED_CONSERVATIVE_DENSITY", 0}};
    REQUIRE((f.BuildCloud(defines) && f.Link().IsOk()));
    const render::VolumetricCloudTraceInput& trace = f.trace;
    CHECK((trace.advanced && trace.octaveCount == 2 && trace.perSamplePhase &&
           trace.overridesAmbientOcclusion && trace.clampsMultiScattering &&
           trace.groundContribution && !trace.hasConservativeDensity));
    CHECK(trace.lightTransmittance == render::VolumetricCloudLightTransmittance::RayMarch);

    MediumFixture plain;
    plain.Extra(IrEntry::Surface, "SubsurfaceColor", plain.Color(plain.Float(0.5f)));
    REQUIRE((plain.BuildCloud({}) && plain.Link().IsOk()));
    CHECK((!plain.trace.advanced && plain.trace.octaveCount == 0));
    CHECK(plain.trace.lightTransmittance == render::VolumetricCloudLightTransmittance::ShadowMap);
}

// 손상 모듈: 고급 출력을 켰는데 출력이 없거나 뿌리의 형이 다르면 거부한다.
TEST(BakeCloudMaterial_LinkContract) {
    {
        MediumFixture f;
        f.Output(BakeCloudPhaseG, f.Float(0.5f));
        const IrDefine defines[] = {{"MATERIAL_VOLUMETRIC_ADVANCED", 1}};
        REQUIRE(f.BuildCloud(defines));
        CHECK(IsInvalidArgument(f.Link()));
    }

    MediumFixture f;
    f.Extra(IrEntry::Surface, "SubsurfaceColor", f.Float(0.5f));
    REQUIRE(f.BuildCloud({}));
    CHECK(IsInvalidArgument(f.Link()));
}

} // namespace bake_cloud_material_tests_file

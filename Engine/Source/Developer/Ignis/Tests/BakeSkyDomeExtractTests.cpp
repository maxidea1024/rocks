// CapturedScene 하늘의 sky 재질 추출 시험이다(Docs/Design/Ignis 14.14.6·14.14.9절): 진단(IGN005·
// 021·033·034), 조합과의 관계, 레벨 지문, 취소, 스케줄러와 무관함. 값의 대조는
// BakeSkyDomeTests.cpp다.
#include "ExtractBothWays.h"
#include "IgnisSkyDomeFixture.h"

#include <Base/InitializerList.h>
#include <Core/CancelToken.h>
#include <MaterialSchema/Nodes/Texture/TextureSampleParameter2DProperties.generated.h>
#include <MaterialSchema/Nodes/Texture/TextureSampleParameter2DProperties.h>
#include <Task/WorkerScheduler.h>

#include <stdio.h>

using namespace rocks;
namespace bake_sky_dome_extract_tests_file {

using namespace rocks::editor_set_test;
using namespace rocks::ignis_test;
using namespace rocks::ignis_extract_test;

constexpr AssetId OtherId = TestMaterialId(401);
constexpr AssetId EmptyTextureId{Guid{SkyObjectHigh, 0xe1}};
constexpr LinearColor Dim(0.25f, 0.5f, 0.75f);

// 시간은 Static sky light에서 정확한 값(0)이고, 아니면 한 번 알린다. 구운 표면 쪽은 알리지 않는다.
TEST(BakeSkyDomeExtract_Time) {
    for (const ComponentMobility mobility :
         {ComponentMobility::Static, ComponentMobility::Stationary}) {
        DomeFixture fixture(mobility);
        REQUIRE((fixture.ready &&
                 MakeDomeMaterial(fixture, DomeId, "/Game/Ignis/M_DomeTime",
                                  [](DomeGraph& dome, Material&) noexcept {
                                      dome.Emit(dome.Binary("Material.Add",
                                                            dome.Node("Material.Time"), "Result",
                                                            dome.Color(Dim), "Result"));
                                  })));
        const ObjectHandle dome = fixture.AddDome();
        REQUIRE((!dome.IsNull() && !fixture.AddDome(DomeId, Vec3d(), DomeSize * 2.0).IsNull()));
        BakeExtractResult result;
        REQUIRE(fixture.Extract(result).IsOk());
        const BakeSky* sky = CapturedSky(result);
        REQUIRE(sky != nullptr);
        CHECK(NearAbsolute(SkyValue(*sky, Vec3d::UnitX()), ToVec3d(Dim), 1.0e-6));
        const bool isStatic = mobility == ComponentMobility::Static;
        const BakeDiagnostic* found = FindCode(result, IgnisDiagnosticCode::MaterialApproximated);
        CHECK(CountCode(result, IgnisDiagnosticCode::MaterialApproximated) == (isStatic ? 0u : 1u));
        CHECK((found != nullptr) != isStatic);
        if (found != nullptr) {
            CHECK((found->severity == IgnisDiagnosticSeverity::Info && found->asset == DomeId));
        }
    }
}

// 카메라를 읽는 발광은 정확한 값이라 알리지 않는다. 같은 식이 sky가 아니면 근사다.
TEST(BakeSkyDomeExtract_CameraIsExact) {
    DomeFixture fixture;
    REQUIRE((fixture.ready &&
             MakeDomeMaterial(
                 fixture, DomeId, "/Game/Ignis/M_DomeView",
                 [](DomeGraph& dome, Material&) noexcept { dome.Emit(dome.DirectionColor()); }) &&
             !fixture.AddDome().IsNull()));
    BakeExtractResult result;
    REQUIRE(fixture.Extract(result).IsOk());
    REQUIRE(CapturedSky(result) != nullptr);
    CHECK(CountCode(result, IgnisDiagnosticCode::MaterialApproximated) == 0);
    REQUIRE(EditAsset<Material>(
        fixture, DomeId, [](Material& material) noexcept { material.traits.isSky = false; }));
    REQUIRE(fixture.Extract(result).IsOk());
    REQUIRE(CapturedSky(result) != nullptr);
    CHECK(CountCode(result, IgnisDiagnosticCode::MaterialApproximated) == 1);
}

// sky 재질도 물체의 custom primitive data를 읽고, 그 값이 레벨 지문에 든다.
TEST(BakeSkyDomeExtract_CustomPrimitiveData) {
    constexpr uint8 DataIndex = 5;
    DomeFixture fixture;
    REQUIRE((fixture.ready && MakeDomeMaterial(fixture, DomeId, "/Game/Ignis/M_DomeData",
                                               [](DomeGraph& dome, Material&) noexcept {
                                                   dome.Emit(
                                                       dome.Node("Material.ScalarParameter",
                                                                 PrimitiveDataScalar(DataIndex)));
                                               })));
    const ObjectHandle dome = fixture.AddDome();
    REQUIRE(!dome.IsNull());
    const struct {
        usize index;
        float value;
        double expected;
        bool changes;
    } cases[] = {{DataIndex, 0.5f, 0.5, true},
                 {DataIndex + 1, 0.5f, 0.5, false},
                 {DataIndex, 0.25f, 0.25, true}};
    BakeExtractResult last;
    REQUIRE(fixture.Extract(last).IsOk());
    for (const auto& item : cases) {
        REQUIRE(fixture.Edit<StaticMeshComponent>(dome, [&](StaticMeshComponent& mesh) noexcept {
            return mesh.SetCustomPrimitiveDataFloat(item.index, item.value);
        }));
        BakeExtractResult next;
        REQUIRE(fixture.Extract(next).IsOk());
        const BakeSky* sky = CapturedSky(next);
        REQUIRE(sky != nullptr);
        CHECK(NearAbsolute(SkyValue(*sky, Vec3d::UnitX()),
                           Vec3d(item.expected, item.expected, item.expected), 1.0e-6));
        REQUIRE((next.levelFingerprints.Size() == 1 && last.levelFingerprints.Size() == 1));
        CHECK((next.levelFingerprints[0] == last.levelFingerprints[0]) == !item.changes);
        last = Move(next);
    }
}

// sky 재질의 실패는 굽기를 막는 Error다: 번역 오류(Lit이거나 반투명인 sky 재질도 —
// MaterialSystem 6.8절), 굽기에 없는 장면 값, 원본 없는 텍스처.
TEST(BakeSkyDomeExtract_MaterialErrors) {
    const auto failsWith = [](DomeFixture& fixture, IgnisDiagnosticCode code) noexcept {
        BakeExtractResult result;
        if (fixture.AddDome().IsNull() || !fixture.Extract(result)) {
            return false;
        }

        PrintDiagnostics(result);
        const BakeDiagnostic* found = FindCode(result, code);
        return result.status == BakeExtractStatus::Blocked && CountCode(result, code) == 1 &&
               found != nullptr && found->severity == IgnisDiagnosticSeverity::Error &&
               found->asset == DomeId &&
               (!result.scene.sky.HasValue() || result.scene.sky.Value().faces.IsEmpty());
    };
    {
        DomeFixture fixture;
        REQUIRE((fixture.ready && MakeDomeMaterial(fixture, DomeId, "/Game/Ignis/M_DomeBroken",
                                                   [](DomeGraph& dome, Material&) noexcept {
                                                       dome.Emit(dome.Node("Material.NoSuchNode"));
                                                   })));
        CHECK(failsWith(fixture, IgnisDiagnosticCode::MaterialTranslationFailed));
    }

    {
        DomeFixture fixture;
        REQUIRE(
            (fixture.ready &&
             MakeSkyMaterial(fixture, DomeId, "/Game/Ignis/M_DomeLit", LinearColor::Black(), Dim,
                             [](Material& material) noexcept { material.traits.isSky = true; })));
        CHECK(failsWith(fixture, IgnisDiagnosticCode::MaterialTranslationFailed));
    }

    {
        DomeFixture fixture;
        REQUIRE(
            (fixture.ready && MakeDomeMaterial(fixture, DomeId, "/Game/Ignis/M_DomeAdditive",
                                               [](DomeGraph& dome, Material& material) noexcept {
                                                   material.traits.blendMode = BlendMode::Additive;
                                                   dome.Emit(dome.Color(Dim));
                                               })));
        CHECK(failsWith(fixture, IgnisDiagnosticCode::MaterialTranslationFailed));
    }

    {
        DomeFixture fixture;
        REQUIRE((fixture.ready &&
                 MakeDomeMaterial(fixture, DomeId, "/Game/Ignis/M_DomeDistance",
                                  [](DomeGraph& dome, Material&) noexcept {
                                      dome.Emit(dome.Node("Material.DistanceToNearestSurface"));
                                  })));
        CHECK(failsWith(fixture, IgnisDiagnosticCode::MaterialUnsupportedOperation));
    }

    DomeFixture fixture;
    REQUIRE(fixture.ready);
    auto path = ParseLogicalPath(fixture.env.allocator, "/Game/Ignis/T_DomeEmpty");
    REQUIRE(
        (path && fixture.set.Create(path.Value(), GeneratedType<Texture2D>::Id(), EmptyTextureId)));
    REQUIRE(MakeDomeMaterial(
        fixture, DomeId, "/Game/Ignis/M_DomeTexture", [](DomeGraph& dome, Material&) noexcept {
            material::TextureSampleParameter2DProperties sample(
                dome.graph.registry.ObjectAllocator());
            sample.texture.assetId = EmptyTextureId;
            sample.parameterId = Guid{TestMaterialGraphHigh, 0x996};
            auto name = dome.graph.registry.Names()->TryIntern("Dome");
            if (!name) {
                dome.status = Result<void>::Failure(name.Error());
                return;
            }

            sample.parameterName = name.Value();
            dome.Emit(dome.Node("Material.TextureSampleParameter2D", sample), "RGB");
        }));
    REQUIRE(SyncReferences(fixture, DomeId));
    CHECK(failsWith(fixture, IgnisDiagnosticCode::MaterialTextureMissing));
}

// 하늘에 들지 않는 sky 재질(가까운 돔)은 하늘을 바꾸지 않고, 표면 조합의 수는 돔이 있어도 하나다.
TEST(BakeSkyDomeExtract_NearDome) {
    DomeFixture fixture;
    REQUIRE((fixture.ready && MakeConstantDome(fixture, DomeId, "/Game/Ignis/M_Dome", Dim)));
    REQUIRE((!fixture.AddFog(FogHeight, DenseFog).IsNull()));
    const Optional<BakeSky> open = DomeSky(fixture);
    REQUIRE(open.HasValue());
    // 문턱(100 cm)보다 가까운 상자다.
    REQUIRE(!fixture.AddBox(Vec3d(0.0, 0.0, -30.0), Vec3d(50.0, 50.0, 10.0), DomeId).IsNull());
    BakeExtractResult result;
    REQUIRE(fixture.Extract(result).IsOk());
    REQUIRE(CapturedSky(result) != nullptr);
    CHECK(SameFaces(*CapturedSky(result), open.Value()));
    CHECK(result.scene.materialCombos.Size() == 1);
    REQUIRE(!fixture.AddDome().IsNull());
    BakeExtractResult covered;
    REQUIRE(fixture.Extract(covered).IsOk());
    REQUIRE(CapturedSky(covered) != nullptr);
    CHECK(!SameFaces(*CapturedSky(covered), open.Value()));
    CHECK(covered.scene.materialCombos.Size() == 1);
}

// 레벨 지문: 표면을 평가하지 않아도 같고, 재질의 값과 재질이 읽는 광원을 바꾸면 다르다. 읽지 않는
// 광원은 바꿔도 같다.
TEST(BakeSkyDomeExtract_Fingerprint) {
    for (const bool readsLight : {false, true}) {
        // Movable 광원은 굽지 않으므로 하늘로만 지문에 든다.
        DomeFixture fixture(ComponentMobility::Stationary);
        REQUIRE((fixture.ready &&
                 MakeDomeMaterial(fixture, DomeId, "/Game/Ignis/M_DomeRead",
                                  [&](DomeGraph& dome, Material&) noexcept {
                                      if (readsLight) {
                                          dome.Emit(dome.Node("Material.MainDirectionalLight"),
                                                    "Illuminance");
                                      } else {
                                          dome.Emit(dome.DirectionColor());
                                      }
                                  }) &&
                 MakeConstantDome(fixture, OtherId, "/Game/Ignis/M_DomeOther", Dim)));
        const ObjectHandle dome = fixture.AddDome();
        const ObjectHandle sun = fixture.AddSun(ComponentMobility::Movable, -1);
        REQUIRE((!dome.IsNull() && !sun.IsNull()));
        const auto extract = [&fixture](bool evaluateSurfaces, BakeExtractResult& out) noexcept {
            BakeExtractOptions options = fixture.Options();
            options.evaluateSurfaces = evaluateSurfaces;
            return ExtractBothWays(fixture.GetWorld(), options, out, fixture.cache).IsOk() &&
                   out.status == BakeExtractStatus::Ok && out.levelFingerprints.Size() == 1;
        };
        BakeExtractResult first;
        BakeExtractResult full;
        REQUIRE((extract(false, first) && extract(true, full)));
        CHECK(first.levelFingerprints[0] == full.levelFingerprints[0]);

        REQUIRE(fixture.EditSun(sun, [](DirectionalLightComponent& light) noexcept {
            return light.SetIntensity(SunIntensity * 2.0f);
        }));
        BakeExtractResult brighter;
        REQUIRE(extract(false, brighter));
        CHECK((brighter.levelFingerprints[0] == first.levelFingerprints[0]) == !readsLight);

        SoftObjectRef<MaterialBase> other(fixture.env.allocator);
        REQUIRE(other.TryAssign(OtherId, "").IsOk());
        REQUIRE(fixture.Edit<StaticMeshComponent>(dome, [&](StaticMeshComponent& value) noexcept {
            return value.SetMaterial(0, other);
        }));
        BakeExtractResult replaced;
        REQUIRE(extract(false, replaced));
        CHECK(!(replaced.levelFingerprints[0] == brighter.levelFingerprints[0]));
    }
}

// 재질이 앞뒤를 읽으면 양면을 바꿀 때 지문이 다르다.
TEST(BakeSkyDomeExtract_FingerprintTwoSided) {
    DomeFixture fixture;
    REQUIRE((fixture.ready &&
             MakeDomeMaterial(fixture, DomeId, "/Game/Ignis/M_DomeSides",
                              [](DomeGraph& dome, Material&) noexcept {
                                  dome.Emit(dome.Bias(dome.Node("Material.TwoSidedSign"), "Result",
                                                      0.5f));
                              }) &&
             !fixture.AddDome().IsNull()));
    BakeExtractResult oneSided;
    REQUIRE((fixture.Extract(oneSided) && oneSided.levelFingerprints.Size() == 1));
    REQUIRE(EditAsset<Material>(
        fixture, DomeId, [](Material& material) noexcept { material.traits.twoSided = true; }));
    BakeExtractResult twoSided;
    REQUIRE((fixture.Extract(twoSided) && twoSided.levelFingerprints.Size() == 1));
    CHECK(!(oneSided.levelFingerprints[0] == twoSided.levelFingerprints[0]));
}

// 취소하면 Cancelled이고, 그 뒤의 추출은 취소가 없던 것과 같은 하늘을 낸다. 스케줄러가 있어도
// 없어도 byte까지 같다(대기, 안개, 방향과 대기를 읽는 돔, 돔 둘).
TEST(BakeSkyDomeExtract_SchedulerAndCancel) {
    constexpr uint32 WorkerCount = 4;
    DomeFixture fixture;
    REQUIRE((fixture.ready &&
             MakeDomeMaterial(fixture, DomeId, "/Game/Ignis/M_DomeMixed",
                              [](DomeGraph& dome, Material&) noexcept {
                                  dome.Emit(
                                      dome.Binary("Material.Add",
                                                  dome.Node("Material.SkyAtmosphereViewLuminance"),
                                                  "Result", dome.DirectionColor(), "Result"));
                              }) &&
             MakeConstantDome(fixture, OtherId, "/Game/Ignis/M_DomeOther", Dim)));
    REQUIRE((!fixture.AddAtmosphere().IsNull() &&
             !fixture.AddSun(ComponentMobility::Static, 0).IsNull() &&
             !fixture.AddFog(FogHeight, DenseFog).IsNull() && !fixture.AddDome().IsNull() &&
             !fixture.AddDome(OtherId, Vec3d(1000.0, 500.0, 0.0)).IsNull()));
    BakeExtractResult serial;
    REQUIRE(fixture.Extract(serial).IsOk());
    REQUIRE(CapturedSky(serial) != nullptr);

    auto source = CancelSource::Create(fixture.env.allocator);
    REQUIRE(static_cast<bool>(source));
    BakeExtractOptions options = fixture.Options();
    options.cancel = source.Value().Token();
    source.Value().Cancel();
    BakeExtractResult result;
    auto cancelled = ExtractBakeScene(fixture.GetWorld(), options, result);
    REQUIRE(!cancelled);
    CHECK((cancelled.Error() == ErrorCode::Cancelled && !result.scene.sky.HasValue()));

    WorkerScheduler workers(fixture.env.allocator);
    WorkerSchedulerConfig config;
    config.workerCount = WorkerCount;
    REQUIRE(workers.Start(config));
    BakeExtractOptions parallel = fixture.Options();
    parallel.scheduler = &workers;
    REQUIRE(ExtractBothWays(fixture.GetWorld(), parallel, result, fixture.cache).IsOk());
    REQUIRE(workers.Shutdown());
    REQUIRE(CapturedSky(result) != nullptr);
    CHECK(SameFaces(*CapturedSky(result), *CapturedSky(serial)));
}

} // namespace bake_sky_dome_extract_tests_file

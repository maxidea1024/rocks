// 굽기 입력 지문 시험이다(Docs/Design/Ignis 14.9.10절 "지문" — IG4b1): 값마다 항목 지문과 레벨 지문
// 가운데 무엇이 달라지는지, 만드는 순서·품질·seed·−0과 관계없음, 표면을 평가하지 않은 추출과 같음,
// 막힌 추출의 빈 지문, 부분 굽기, Level 인스턴스와 bakedLevels.
#include "ExtractBothWays.h"
#include "../Private/Extract/LightValues.h"
#include "../Private/Fingerprint/BakeFingerprints.h"
#include "AdoptLevelCopy.h"
#include "IgnisMaterialExtractFixture.h"
#include "IgnisSplineMeshFixture.h"

#include <Texture/TextureLightProfile.generated.h>
#include <Texture/TextureLightProfile.h>
#include <World/Level.generated.h>
#include <World/Level.h>
#include <World/LightBake/LightBakePortal.generated.h>
#include <World/LightBake/LightBakePortal.h>
#include <World/LightBake/VolumeLightmapDensityVolume.generated.h>
#include <World/LightBake/VolumeLightmapDensityVolume.h>
#include <World/Lights/DirectionalLightComponent.generated.h>
#include <World/Lights/DirectionalLightComponent.h>
#include <World/Lights/PointLightComponent.generated.h>
#include <World/Lights/PointLightComponent.h>

using namespace rocks;
namespace bake_fingerprint_tests_file {

using namespace rocks::ignis_test;
using namespace rocks::ignis_extract_test;
using namespace rocks::bake_extract;

namespace {

constexpr Vec3d MovedPlace(12.0, 34.0, 56.0);
constexpr LinearColor NewColor(0.25f, 0.5f, 0.75f, 1.0f);
constexpr float NewReal = 3.5f;
constexpr float NewAngle = 40.0f;
constexpr int32 NewResolution = 32;
constexpr int32 NewBounces = 3;
constexpr uint32 IesSide = 4;
constexpr uint32 SkySide = 4;
constexpr uint32 SkyFaces = 6;
constexpr uint64 IesTextureVariant = 7;
constexpr AssetId MainLevelAsset{Guid{0x49474e4c564c0000ull, 1}};
constexpr AssetId SubLevelAsset{Guid{0x49474e4c564c0000ull, 2}};
constexpr AssetId EmptyLevelAsset{Guid{0x49474e4c564c0000ull, 3}};
constexpr uint64 PersistentSeed = OtherSeed + 1;
constexpr Guid FirstPlacement{0x504c414345ull, 1};
constexpr Guid SecondPlacement{0x504c414345ull, 2};

// 값 하나를 바꿨을 때 달라져야 하는 지문이다.
enum class Expect : uint8 {
    // 아무것도 달라지지 않는다.
    Same,
    // 레벨 지문만 달라진다.
    Level,
    // 항목 지문(과 레벨 지문)이 달라진다.
    Item,
};

template <typename T>
bool SameArray(const Array<T>& left, const Array<T>& right) noexcept {
    if (left.Size() != right.Size()) {
        return false;
    }

    for (usize index = 0; index < left.Size(); ++index) {
        if (!(left[index] == right[index])) {
            return false;
        }
    }

    return true;
}

bool SameItems(const BakeExtractResult& left, const BakeExtractResult& right) noexcept {
    return SameArray(left.instanceFingerprints, right.instanceFingerprints) &&
           SameArray(left.lightFingerprints, right.lightFingerprints);
}

bool SameLevels(const BakeExtractResult& left, const BakeExtractResult& right) noexcept {
    return SameArray(left.levelFingerprints, right.levelFingerprints);
}

// 같은 자리의 인스턴스 지문이 다른 수다(길이가 같을 때).
usize ChangedInstances(const BakeExtractResult& left, const BakeExtractResult& right) noexcept {
    usize changed = 0;
    for (usize index = 0; index < left.instanceFingerprints.Size(); ++index) {
        changed += left.instanceFingerprints[index] == right.instanceFingerprints[index] ? 0 : 1;
    }

    return changed;
}

bool CastsShadow(const BakeInstance& instance) noexcept {
    return (instance.flags & BakeInstanceFlagBit(BakeInstanceFlags::CastShadow)) != 0;
}

// 표면을 평가하지 않는 추출이다(지문만 본다).
bool ExtractPrints(Fixture& fixture, TestWorld& target, BakeExtractResult& out) noexcept {
    BakeExtractOptions options = fixture.Options();
    options.evaluateSurfaces = false;
    const bool extracted = ExtractBothWays(*target.world, options, out, fixture.cache).IsOk();
    PrintDiagnostics(out);
    return extracted && out.status == BakeExtractStatus::Ok;
}

// 값을 하나씩 이어서 바꾸며 직전 추출과 견준다.
struct ChangeChain {
    explicit ChangeChain(Fixture& chainFixture) noexcept : fixture(chainFixture) {
        ready = ExtractPrints(fixture, fixture.scene, last);
    }

    template <typename Edit>
    void Step(const char* name, Expect expect, Edit&& edit) noexcept {
        const bool edited = static_cast<bool>(edit());
        BakeExtractResult next;
        const bool extracted = edited && ExtractPrints(fixture, fixture.scene, next);
        const bool sameItems = SameItems(last, next);
        const bool sameLevels = SameLevels(last, next);
        const bool passed = extracted && sameItems == (expect != Expect::Item) &&
                            sameLevels == (expect == Expect::Same);
        if (!passed) {
            printf("  %s: edited %d extracted %d sameItems %d sameLevels %d\n", name,
                   edited ? 1 : 0, extracted ? 1 : 0, sameItems ? 1 : 0, sameLevels ? 1 : 0);
        }

        CHECK(passed);
        last = Move(next);
    }

    Fixture& fixture;
    BakeExtractResult last;
    bool ready = false;
};

const BakeLevelFingerprint* FindLevel(const BakeExtractResult& result, AssetId level) noexcept {
    for (const BakeLevelFingerprint& entry : result.levelFingerprints) {
        if (entry.level == level) {
            return &entry;
        }
    }

    return nullptr;
}

} // namespace

// 지문 배열은 장면과 같은 길이이고 0이 아니며, 표면을 평가한 추출과 평가하지 않은 추출이 같다.
TEST(BakeFingerprint_SameWithoutSurfaces) {
    Fixture fixture;
    REQUIRE(fixture.ready);
    ObjectHandle ism;
    REQUIRE(BuildMixedScene(fixture, ism));
    BakeExtractResult full;
    REQUIRE(fixture.Extract(full).IsOk());
    REQUIRE(full.status == BakeExtractStatus::Ok);
    CHECK(full.surfaceStats.batches > 0);
    REQUIRE(full.instanceFingerprints.Size() == full.scene.instances.Size());
    REQUIRE(full.lightFingerprints.Size() == full.scene.lights.Size());
    const LightBakeKey ismKey = fixture.KeyOf(ism);
    for (usize index = 0; index < full.scene.instances.Size(); ++index) {
        // ISM의 둘째부터와, 할당도 정적 그림자도 없는 인스턴스만 0이다. ISM의 첫째는 모두를
        // 대신한다.
        const BakeInstance& instance = full.scene.instances[index];
        const bool isOther = instance.key == ismKey && instance.subIndex != 0;
        const bool isPublished = instance.allocation != BakeNoAllocation || CastsShadow(instance);
        CHECK((full.instanceFingerprints[index] != 0) == (!isOther && isPublished));
    }

    for (const uint64 fingerprint : full.lightFingerprints) {
        CHECK(fingerprint != 0);
    }

    // 저장하지 않은 Level이라 지문은 빈 id 하나이고 bakedLevels에는 들지 않는다.
    REQUIRE(full.levelFingerprints.Size() == 1);
    CHECK(full.levelFingerprints[0].level.IsNull());
    CHECK(full.levelFingerprints[0].fingerprint != 0);
    CHECK(full.bakedLevels.IsEmpty());

    BakeExtractResult prints;
    REQUIRE(ExtractPrints(fixture, fixture.scene, prints));
    CHECK(prints.surfaceStats.batches == 0);
    CHECK(SameItems(full, prints));
    CHECK(SameLevels(full, prints));
}

// UE가 라이트맵을 떼는 값은 항목 지문을, 나머지 입력은 레벨 지문만 바꾼다(결정 IGD62).
TEST(BakeFingerprint_MeshAndWorldValues) {
    Fixture fixture;
    REQUIRE(fixture.ready);
    CornellBoxOptions options;
    options.skyLight = true;
    REQUIRE(fixture.Build(options));
    Array<LinearColor> texels(fixture.env.allocator);
    for (uint32 index = 0; index < SkySide * SkySide * SkyFaces; ++index) {
        REQUIRE(texels.TryPushBack(LinearColor(static_cast<float>(index), 1.0f, 2.0f, 1.0f)));
    }

    BakeTestTextureSpec cubeSpec;
    cubeSpec.path = "/Game/Ignis/T_FingerprintSky";
    cubeSpec.size = SkySide;
    cubeSpec.slices = SkyFaces;
    cubeSpec.texels = texels.View();
    auto cube = MakeBakeTestTexture(fixture.set, Seed, cubeSpec);
    REQUIRE(static_cast<bool>(cube));
    REQUIRE(fixture.UseSkyCube(cube.Value(), 0.0f, static_cast<int32>(SkySide)));
    ChangeChain chain(fixture);
    REQUIRE(chain.ready);
    World& world = fixture.GetWorld();

    BakeExtractResult before;
    REQUIRE(ExtractPrints(fixture, fixture.scene, before));
    chain.Step("block moved", Expect::Item, [&]() noexcept {
        return fixture.EditPart(CornellPart::ShortBlock, [](StaticMeshComponent& mesh) noexcept {
            return mesh.SetRelativeLocation(MovedPlace);
        });
    });
    // 옮긴 블록 하나만 달라진다(장면 원점이 바뀌어도 나머지는 그대로다).
    REQUIRE(before.instanceFingerprints.Size() == chain.last.instanceFingerprints.Size());
    CHECK(ChangedInstances(before, chain.last) == 1);
    CHECK(SameArray(before.lightFingerprints, chain.last.lightFingerprints));
    chain.Step("component resolution", Expect::Item, [&]() noexcept {
        return fixture.EditPart(CornellPart::Floor, [](StaticMeshComponent& mesh) noexcept {
            return mesh.SetOverriddenLightMapRes(NewResolution);
        });
    });

    chain.Step("material override", Expect::Level, [&]() noexcept {
        return UseMaterial(fixture, CornellPart::Floor, Materials.green);
    });
    chain.Step("material two-sided", Expect::Level, [&]() noexcept {
        return EditAsset<Material>(fixture, Materials.white, [](Material& material) noexcept {
            material.traits.twoSided = true;
        });
    });
    chain.Step("material diffuse boost", Expect::Level, [&]() noexcept {
        return EditAsset<Material>(fixture, Materials.white, [](Material& material) noexcept {
            material.lightBakeSettings.diffuseBoost = NewReal;
        });
    });
    chain.Step("material mask clip", Expect::Level, [&]() noexcept {
        return EditAsset<Material>(fixture, Materials.white, [](Material& material) noexcept {
            material.traits.opacityMaskClipValue = 0.75f;
        });
    });
    chain.Step("component shadow", Expect::Level, [&]() noexcept {
        return fixture.EditPart(CornellPart::TallBlock, [](StaticMeshComponent& mesh) noexcept {
            mesh.SetCastStaticShadow(false);
        });
    });
    chain.Step("component diffuse boost", Expect::Level, [&]() noexcept {
        return fixture.EditPart(CornellPart::Back, [](StaticMeshComponent& mesh) noexcept {
            LightBakePrimitiveSettings settings = mesh.LightBakeSettings();
            settings.diffuseBoost = 0.5f;
            return mesh.SetLightBakeSettings(settings);
        });
    });
    chain.Step("sky color", Expect::Level, [&]() noexcept {
        return fixture.Edit<LightComponentBase>(
            fixture.box.sky,
            [](LightComponentBase& sky) noexcept { return sky.SetLightColor(NewColor); });
    });
    chain.Step("sky cube content", Expect::Level, [&]() noexcept {
        return EditAsset<Texture>(fixture, cube.Value(), [](Texture& texture) noexcept {
            texture.adjustBrightness = 0.5f;
        });
    });
    chain.Step("importance volume moved", Expect::Level, [&]() noexcept {
        auto bounds = world.With<LightBakeImportanceVolume>(
            fixture.box.volumeActor,
            [](LightBakeImportanceVolume& volume) noexcept { return volume.BoundsHandle(); });
        return bounds &&
               fixture.Edit<SceneComponent>(bounds.Value(), [](SceneComponent& component) noexcept {
                   return component.SetRelativeLocation(MovedPlace);
               });
    });
    chain.Step("portal added", Expect::Level, [&]() noexcept {
        return world.SpawnActor<LightBakePortal>(
            SpawnParams::At(Transform::Identity(), fixture.scene.level));
    });
    chain.Step("density volume added", Expect::Level, [&]() noexcept {
        return world.SpawnActor<VolumeLightmapDensityVolume>(
            SpawnParams::At(Transform::Identity(), fixture.scene.level));
    });

    chain.Step("max bounces", Expect::Level, [&]() noexcept {
        return fixture.EditSettings([](WorldSettings& settings) noexcept {
            settings.lightBakeSettings.maxBounces = NewBounces;
        });
    });
    chain.Step("volume lightmap cell size", Expect::Level, [&]() noexcept {
        return fixture.EditSettings([](WorldSettings& settings) noexcept {
            settings.lightBakeSettings.volumeLightmapDetailCellSize = NewReal * 10.0f;
        });
    });
    chain.Step("volume lightmap brick memory", Expect::Level, [&]() noexcept {
        return fixture.EditSettings([](WorldSettings& settings) noexcept {
            settings.lightBakeSettings.volumeLightmapMaximumBrickMemoryMiB = NewReal;
        });
    });
    chain.Step("environment color", Expect::Level, [&]() noexcept {
        return fixture.EditSettings([](WorldSettings& settings) noexcept {
            settings.lightBakeSettings.environmentColor = NewColor;
        });
    });
    chain.Step("environment intensity", Expect::Level, [&]() noexcept {
        return fixture.EditSettings([](WorldSettings& settings) noexcept {
            settings.lightBakeSettings.environmentIntensity = NewReal;
        });
    });
    chain.Step("max ray distance", Expect::Level, [&]() noexcept {
        return fixture.EditSettings([](WorldSettings& settings) noexcept {
            settings.lightBakeSettings.maxRayDistance = 1000.0f;
        });
    });

    // 품질·seed·노이즈 제거는 입력이 아니다(같은 입력을 더 곱게 굽는 값이다).
    chain.Step("quality, seed, denoise", Expect::Same, [&]() noexcept {
        return fixture.EditSettings([](WorldSettings& settings) noexcept {
            settings.lightBakeSettings.quality = LightBakeQuality::Production;
            settings.lightBakeSettings.seed = Seed;
            settings.lightBakeSettings.denoise = LightBakeDenoiseMode::None;
        });
    });
    chain.Step("actor label", Expect::Same, [&]() noexcept {
        return world.With<Actor>(fixture.box.actors[static_cast<usize>(CornellPart::Back)],
                                 [](Actor& actor) noexcept { return actor.SetLabel("Renamed"); });
    });
    chain.Step("movable light added", Expect::Same, [&]() noexcept {
        auto actor = world.SpawnActor<PointLight>(
            SpawnParams::At(Transform::Identity(), fixture.scene.level));
        if (!actor) {
            return false;
        }

        auto component = ignis_test::detail::LightComponentOf(world, actor.Value());
        return component &&
               fixture.Edit<SceneComponent>(component.Value(), [](SceneComponent& light) noexcept {
                   light.SetMobility(ComponentMobility::Movable);
               });
    });

    chain.Step("mesh resolution", Expect::Item, [&]() noexcept {
        return EditAsset<StaticMesh>(fixture, fixture.mesh, [](StaticMesh& mesh) noexcept {
            mesh.lightMapResolution = NewResolution;
        });
    });
    chain.Step("mesh build settings", Expect::Item, [&]() noexcept {
        return EditAsset<StaticMesh>(fixture, fixture.mesh, [](StaticMesh& mesh) noexcept {
            mesh.sourceLods[0].build.useFullPrecisionUVs = true;
        });
    });

    // 볼륨만 굽는 설정이면 라이트맵을 받는 인스턴스가 없다. 빛을 가리는 것만 항목 지문이 남고
    // 광원은 그대로다.
    const uint64 levelBefore = chain.last.levelFingerprints[0].fingerprint;
    const uint64 lightBefore = chain.last.lightFingerprints[0];
    REQUIRE(fixture.EditSettings(
        [](WorldSettings& settings) noexcept { settings.forceVolumeLightmapsOnly = true; }));
    BakeExtractResult volumesOnly;
    REQUIRE(ExtractPrints(fixture, fixture.scene, volumesOnly));
    CHECK(volumesOnly.scene.allocations.IsEmpty());
    for (usize index = 0; index < volumesOnly.scene.instances.Size(); ++index) {
        CHECK((volumesOnly.instanceFingerprints[index] != 0) ==
              CastsShadow(volumesOnly.scene.instances[index]));
    }

    REQUIRE(volumesOnly.lightFingerprints.Size() == 1);
    CHECK(volumesOnly.lightFingerprints[0] == lightBefore);
    CHECK(volumesOnly.levelFingerprints[0].fingerprint != levelBefore);
}

// 광원 값이다: Static은 세기·색도 항목이고, 광원 크기는 레벨에만 든다.
TEST(BakeFingerprint_StaticLightValues) {
    Fixture fixture;
    REQUIRE(fixture.ready);
    CornellBoxOptions options;
    options.light = BakeLightType::Spot;
    REQUIRE(fixture.Build(options));
    ChangeChain chain(fixture);
    REQUIRE(chain.ready);
    const auto light = [&](auto&& edit) noexcept {
        return fixture.Edit<LightComponent>(fixture.box.light, edit);
    };
    const auto point = [&](auto&& edit) noexcept {
        return fixture.Edit<PointLightComponent>(fixture.box.light, edit);
    };
    const auto spot = [&](auto&& edit) noexcept {
        return fixture.Edit<SpotLightComponent>(fixture.box.light, edit);
    };
    chain.Step("moved", Expect::Item, [&]() noexcept {
        return light(
            [](LightComponent& value) noexcept { return value.SetRelativeLocation(MovedPlace); });
    });
    chain.Step("intensity", Expect::Item, [&]() noexcept {
        return light([](LightComponent& value) noexcept { return value.SetIntensity(NewReal); });
    });
    chain.Step("color", Expect::Item, [&]() noexcept {
        return light([](LightComponent& value) noexcept { return value.SetLightColor(NewColor); });
    });
    chain.Step("static shadow", Expect::Item, [&]() noexcept {
        return light(
            [](LightComponent& value) noexcept { return value.SetCastStaticShadows(false); });
    });
    chain.Step("indirect intensity", Expect::Item, [&]() noexcept {
        return light([](LightComponent& value) noexcept {
            return value.SetIndirectLightingIntensity(NewReal);
        });
    });
    chain.Step("indirect saturation", Expect::Item, [&]() noexcept {
        return light([](LightComponent& value) noexcept {
            LightBakeLightSettings settings = value.LightBakeSettings();
            settings.indirectLightingSaturation = 0.5f;
            return value.SetLightBakeSettings(settings);
        });
    });
    chain.Step("attenuation", Expect::Item, [&]() noexcept {
        return point([](PointLightComponent& value) noexcept {
            return value.SetAttenuationRadius(PointRadius);
        });
    });
    chain.Step("falloff", Expect::Item, [&]() noexcept {
        return point([](PointLightComponent& value) noexcept {
            return value.SetUseInverseSquaredFalloff(false);
        });
    });
    chain.Step("falloff exponent", Expect::Item, [&]() noexcept {
        return point([](PointLightComponent& value) noexcept {
            return value.SetLightFalloffExponent(NewReal);
        });
    });
    chain.Step("cone", Expect::Item, [&]() noexcept {
        return spot(
            [](SpotLightComponent& value) noexcept { return value.SetOuterConeAngle(NewAngle); });
    });
    chain.Step("source radius", Expect::Level, [&]() noexcept {
        return point(
            [](PointLightComponent& value) noexcept { return value.SetSourceRadius(NewReal); });
    });
    chain.Step("soft source radius", Expect::Level, [&]() noexcept {
        return point(
            [](PointLightComponent& value) noexcept { return value.SetSoftSourceRadius(NewReal); });
    });
    chain.Step("source length", Expect::Level, [&]() noexcept {
        return point(
            [](PointLightComponent& value) noexcept { return value.SetSourceLength(NewReal); });
    });
    // 굽기에 닿지 않는 동적 값이다.
    chain.Step("specular scale", Expect::Same, [&]() noexcept {
        return light([](LightComponent& value) noexcept { return value.SetSpecularScale(0.5f); });
    });
}

// Stationary의 직접광은 동적이라 세기·색은 레벨에만 든다.
TEST(BakeFingerprint_StationaryLightValues) {
    Fixture fixture;
    REQUIRE(fixture.ready);
    CornellBoxOptions options;
    options.lightMobility = ComponentMobility::Stationary;
    REQUIRE(fixture.Build(options));
    ChangeChain chain(fixture);
    REQUIRE(chain.ready);
    const auto light = [&](auto&& edit) noexcept {
        return fixture.Edit<LightComponent>(fixture.box.light, edit);
    };
    chain.Step("intensity", Expect::Level, [&]() noexcept {
        return light([](LightComponent& value) noexcept { return value.SetIntensity(NewReal); });
    });
    chain.Step("color", Expect::Level, [&]() noexcept {
        return light([](LightComponent& value) noexcept { return value.SetLightColor(NewColor); });
    });
    chain.Step("area shadows", Expect::Item, [&]() noexcept {
        return light([](LightComponent& value) noexcept {
            LightBakeLightSettings settings = value.LightBakeSettings();
            settings.useAreaShadowsForStationaryLight = true;
            return value.SetLightBakeSettings(settings);
        });
    });
    chain.Step("rect width", Expect::Item, [&]() noexcept {
        return fixture.Edit<RectLightComponent>(fixture.box.light,
                                                [](RectLightComponent& value) noexcept {
                                                    return value.SetSourceWidth(CornellLightHeight);
                                                });
    });
    chain.Step("barn door", Expect::Item, [&]() noexcept {
        return fixture.Edit<RectLightComponent>(
            fixture.box.light,
            [](RectLightComponent& value) noexcept { return value.SetBarnDoorAngle(NewAngle); });
    });
    chain.Step("moved", Expect::Item, [&]() noexcept {
        return light(
            [](LightComponent& value) noexcept { return value.SetRelativeLocation(MovedPlace); });
    });
    // 그림자를 끈 광원에 함수를 붙이면 채널 후보가 된다(14.11.2절). 함수 자체는 굽기가 쓰지 않는다.
    chain.Step("shadows off", Expect::Item, [&]() noexcept {
        return light([](LightComponent& value) noexcept { return value.SetCastShadows(false); });
    });
    chain.Step("light function", Expect::Level, [&]() noexcept {
        SoftObjectRef<Object> function(fixture.env.allocator);
        return function.TryAssign(Materials.white, "").IsOk() &&
               light([&](LightComponent& value) noexcept {
                   return value.SetLightFunctionMaterial(function);
               });
    });
    // Mobility도 항목이다.
    chain.Step("mobility", Expect::Item, [&]() noexcept {
        return light(
            [](LightComponent& value) noexcept { value.SetMobility(ComponentMobility::Static); });
    });
}

// 방향 광원은 이동이 결과를 바꾸지 않는다(UE DirectionalLightComponent.cpp:1500).
TEST(BakeFingerprint_DirectionalLightValues) {
    Fixture fixture;
    REQUIRE(fixture.ready);
    CornellBoxOptions options;
    options.light = BakeLightType::Directional;
    REQUIRE(fixture.Build(options));
    ChangeChain chain(fixture);
    REQUIRE(chain.ready);
    const auto sun = [&](auto&& edit) noexcept {
        return fixture.Edit<DirectionalLightComponent>(fixture.box.light, edit);
    };
    chain.Step("moved", Expect::Level, [&]() noexcept {
        return sun([](DirectionalLightComponent& value) noexcept {
            return value.SetRelativeLocation(MovedPlace);
        });
    });
    chain.Step("source angle", Expect::Level, [&]() noexcept {
        return sun([](DirectionalLightComponent& value) noexcept {
            return value.SetLightSourceAngle(NewReal);
        });
    });
    chain.Step("source soft angle", Expect::Item, [&]() noexcept {
        return sun([](DirectionalLightComponent& value) noexcept {
            return value.SetLightSourceSoftAngle(NewReal);
        });
    });
    chain.Step("rotated", Expect::Item, [&]() noexcept {
        return sun([](DirectionalLightComponent& value) noexcept {
            return value.SetRelativeTransform(Transform::Identity());
        });
    });
}

// IES는 에셋이 바뀌면 항목, 내용이 바뀌면 레벨이다.
TEST(BakeFingerprint_IesTexture) {
    Fixture fixture;
    REQUIRE(fixture.ready);
    REQUIRE(fixture.Build());
    Array<LinearColor> texels(fixture.env.allocator);
    for (uint32 index = 0; index < IesSide * IesSide; ++index) {
        REQUIRE(
            texels.TryPushBack(LinearColor(static_cast<float>(index) * 0.0625f, 0.0f, 0.0f, 1.0f)));
    }

    BakeTestTextureSpec spec;
    spec.path = "/Game/Ignis/T_FingerprintIes";
    spec.variant = IesTextureVariant;
    spec.cube = false;
    spec.size = IesSide;
    spec.slices = 1;
    spec.texels = texels.View();
    auto ies = MakeBakeTestTexture(fixture.set, Seed, spec);
    REQUIRE(static_cast<bool>(ies));
    ChangeChain chain(fixture);
    REQUIRE(chain.ready);
    chain.Step("texture assigned", Expect::Item,
               [&]() noexcept { return fixture.UseIes(ies.Value()); });
    chain.Step("texture multiplier", Expect::Level, [&]() noexcept {
        return EditAsset<TextureLightProfile>(
            fixture, ies.Value(),
            [](TextureLightProfile& profile) noexcept { profile.textureMultiplier = 0.5f; });
    });
}

// Volume 도메인은 조명을 막지 않는 요약 하나다. 표면 머티리얼과는 다르고, 그래프는 보지 않는다.
TEST(BakeFingerprint_VolumeDomainMaterial) {
    constexpr uint64 Numbers[] = {80, 81};
    constexpr StringView Paths[] = {"/Game/Ignis/M_FogRed", "/Game/Ignis/M_FogGreen"};
    constexpr LinearColor Colors[] = {CornellRed, CornellGreen};
    Fixture fixture;
    REQUIRE(fixture.ready);
    REQUIRE(fixture.Build());
    for (usize index = 0; index < 2; ++index) {
        REQUIRE(MakeTestMaterial(fixture.set, TestMaterialId(Numbers[index]), Paths[index],
                                 [&](TestMaterialGraph& graph, Material& value) noexcept {
                                     value.traits.domain = MaterialDomain::Volume;
                                     material::Constant3Properties color;
                                     color.constant = Colors[index];
                                     const Guid node = TestMaterialNode(1);
                                     if (auto added = graph.Add(node, "Material.Constant3", color);
                                         !added) {
                                         return added;
                                     }

                                     return graph.ToSurface(node, "BaseColor");
                                 }));
    }

    ChangeChain chain(fixture);
    REQUIRE(chain.ready);
    chain.Step("volume material", Expect::Level, [&]() noexcept {
        return UseMaterial(fixture, CornellPart::Floor, TestMaterialId(Numbers[0]));
    });
    chain.Step("other volume material", Expect::Same, [&]() noexcept {
        return UseMaterial(fixture, CornellPart::Floor, TestMaterialId(Numbers[1]));
    });
}

// 물체를 지우거나 ISM 인스턴스 하나를 옮기면 그 Level의 지문이 달라진다. 다른 인스턴스의 항목은
// 그대로다.
TEST(BakeFingerprint_RemovedAndInstanced) {
    Fixture fixture;
    REQUIRE(fixture.ready);
    ObjectHandle ism;
    REQUIRE(BuildMixedScene(fixture, ism));
    ChangeChain chain(fixture);
    REQUIRE(chain.ready);
    // 어느 인스턴스를 옮겨도 ISM의 항목 하나가 달라진다.
    chain.Step("ISM instance moved", Expect::Item, [&]() noexcept {
        return fixture.Edit<InstancedStaticMeshComponent>(
            ism, [](InstancedStaticMeshComponent& mesh) noexcept {
                return mesh.UpdateInstanceTransform(
                    0, Transform(Quatd::Identity(), MovedPlace, Vec3d(IsmSize, IsmSize, IsmSize)));
            });
    });

    chain.Step("ISM instance added", Expect::Item, [&]() noexcept {
        return fixture.Edit<InstancedStaticMeshComponent>(
            ism, [](InstancedStaticMeshComponent& mesh) noexcept {
                auto added = mesh.AddInstance(Transform::Identity());
                return added ? Result<void>::Success() : Result<void>::Failure(added.Error());
            });
    });

    const LightBakeKey floor = fixture.PartKey(CornellPart::Floor);
    const BakeInstance* kept = FindInstance(chain.last, floor);
    REQUIRE(kept != nullptr);
    const uint64 floorBefore =
        chain.last
            .instanceFingerprints[static_cast<usize>(kept - chain.last.scene.instances.Data())];
    REQUIRE(fixture.GetWorld().DestroyActor(
        fixture.box.actors[static_cast<usize>(CornellPart::ShortBlock)]));
    BakeExtractResult removed;
    REQUIRE(ExtractPrints(fixture, fixture.scene, removed));
    CHECK(removed.instanceFingerprints.Size() == chain.last.instanceFingerprints.Size() - 1);
    CHECK(!SameLevels(removed, chain.last));
    kept = FindInstance(removed, floor);
    REQUIRE(kept != nullptr);
    CHECK(removed.instanceFingerprints[static_cast<usize>(kept - removed.scene.instances.Data())] ==
          floorBefore);
}

// custom primitive data는 머티리얼이 읽는 번호만 레벨 지문을 바꾼다. 라이트맵을 떼는 값은 아니다.
TEST(BakeFingerprint_CustomPrimitiveData) {
    constexpr uint64 MaterialNumber = 62;
    constexpr uint8 DataIndex = 3;
    Fixture fixture;
    REQUIRE(fixture.ready && fixture.Build());
    const AssetId id = TestMaterialId(MaterialNumber);
    REQUIRE(MakePrimitiveDataMaterial(fixture, id, "/Game/Ignis/M_PrimitiveData", DataIndex));
    REQUIRE(UseMaterial(fixture, CornellPart::Floor, id));
    ChangeChain chain(fixture);
    REQUIRE(chain.ready);
    const auto set = [&](CornellPart part, usize index, float value) noexcept {
        return fixture.EditPart(part, [&](StaticMeshComponent& mesh) noexcept {
            return mesh.SetCustomPrimitiveDataFloat(index, value);
        });
    };
    chain.Step("read value", Expect::Level,
               [&]() noexcept { return set(CornellPart::Floor, DataIndex, NewReal); });
    chain.Step("same value", Expect::Same,
               [&]() noexcept { return set(CornellPart::Floor, DataIndex, NewReal); });
    chain.Step("unread value", Expect::Same,
               [&]() noexcept { return set(CornellPart::Floor, DataIndex + 1, NewReal); });
    chain.Step("material without reads", Expect::Same,
               [&]() noexcept { return set(CornellPart::Back, DataIndex, NewReal); });
    chain.Step("read value removed", Expect::Level, [&]() noexcept {
        return fixture.EditPart(CornellPart::Floor, [](StaticMeshComponent& mesh) noexcept {
            mesh.ResetCustomPrimitiveData();
        });
    });
}

// 휘는 메시: 곡선을 정하는 값마다 항목 지문이 달라지고, 정점을 바꾸지 않는 값은 지문도 그대로다.
TEST(BakeFingerprint_SplineMeshValues) {
    Fixture fixture;
    REQUIRE(fixture.ready);
    REQUIRE(fixture.Build());
    const ObjectHandle spline = SpawnSplineMesh(fixture, fixture.scene, RampSpline(), 1);
    REQUIRE(!spline.IsNull());
    ChangeChain chain(fixture);
    REQUIRE(chain.ready);
    BakeExtractResult first;
    REQUIRE(ExtractPrints(fixture, fixture.scene, first));

    const auto step = [&](const char* name, Expect expect, auto&& edit) noexcept {
        chain.Step(name, expect,
                   [&]() noexcept { return fixture.Edit<SplineMeshComponent>(spline, edit); });
    };
    using Spline = SplineMeshComponent;
    step("end position", Expect::Item,
         [](Spline& value) noexcept { return value.SetEndPosition(Vec3d(1200.0, 0.0, 0.0)); });
    // 바뀐 컴포넌트 하나만 다르다.
    REQUIRE(first.instanceFingerprints.Size() == chain.last.instanceFingerprints.Size());
    CHECK(ChangedInstances(first, chain.last) == 1);
    step("start tangent", Expect::Item,
         [](Spline& value) noexcept { return value.SetStartTangent(Vec3d(900.0, 50.0, 0.0)); });
    step("end scale", Expect::Item,
         [](Spline& value) noexcept { return value.SetEndScale(Vec2d(1.5, 1.0)); });
    step("start roll", Expect::Item,
         [](Spline& value) noexcept { return value.SetStartRoll(0.25); });
    step("end offset", Expect::Item,
         [](Spline& value) noexcept { return value.SetEndOffset(Vec2d(0.0, 3.0)); });
    step("up direction", Expect::Item,
         [](Spline& value) noexcept { return value.SetSplineUpDir(Vec3d(0.0, 0.6, 0.8)); });
    step("forward axis", Expect::Item,
         [](Spline& value) noexcept { value.SetForwardAxis(SplineMeshAxis::Y); });
    step("boundaries", Expect::Item,
         [](Spline& value) noexcept { return value.SetSplineBoundaries(-0.25f, 0.25f); });
    step("smoothing", Expect::Item,
         [](Spline& value) noexcept { value.SetSmoothInterpRollScale(true); });
    step("cluster bounds scale", Expect::Same, [](Spline& value) noexcept {
        SplineMeshParams params = value.GetSpline();
        params.polyteClusterBoundsScale = 2.0f;
        return value.SetSpline(params);
    });
    step("no cooked collision", Expect::Same,
         [](Spline& value) noexcept { value.SetNeverNeedsCookedCollisionData(true); });
    step("everything back", Expect::Item, [](Spline& value) noexcept -> Result<void> {
        value.SetForwardAxis(SplineMeshAxis::X);
        value.SetSmoothInterpRollScale(false);
        if (auto up = value.SetSplineUpDir(Vec3d::UnitZ()); !up) {
            return up;
        }

        if (auto boundaries = value.SetSplineBoundaries(0.0f, 0.0f); !boundaries) {
            return boundaries;
        }

        return value.SetSpline(RampSpline());
    });
    CHECK(SameItems(first, chain.last) && SameLevels(first, chain.last));
}

// Actor를 만든 순서와 World가 달라도 같다.
TEST(BakeFingerprint_OrderIndependent) {
    Fixture fixture;
    REQUIRE(fixture.ready);
    CornellBoxOptions options;
    REQUIRE(fixture.Build(options));
    BakeExtractResult first;
    REQUIRE(ExtractPrints(fixture, fixture.scene, first));

    TestWorld other(fixture.env, 2);
    REQUIRE(other.Ready());
    options.reverseOrder = true;
    REQUIRE(fixture.BuildIn(other, options));
    BakeExtractResult second;
    REQUIRE(ExtractPrints(fixture, other, second));
    CHECK(SameItems(first, second));
    CHECK(SameLevels(first, second));
}

// 메시를 저장하고 닫은 뒤 다시 읽어도 같다(모양 키는 원본의 정체성이지 메모리 상태가 아니다).
TEST(BakeFingerprint_SavedAndReopened) {
    TempProject root("ignis-fingerprint");
    REQUIRE(root.made);
    Fixture fixture(&root);
    REQUIRE(fixture.ready);
    AssetDatabaseLock lock;
    REQUIRE(lock.Acquire(fixture.project.layout, 0).IsOk());
    REQUIRE(fixture.Build());
    BakeExtractResult unsaved;
    REQUIRE(ExtractPrints(fixture, fixture.scene, unsaved));
    REQUIRE(fixture.set.Save(fixture.mesh, lock, EditorSaveOptions{}).IsOk());
    REQUIRE(fixture.set.Close(fixture.mesh).IsOk());
    REQUIRE(fixture.set.Find(fixture.mesh) == nullptr);
    BakeExtractResult reopened;
    REQUIRE(ExtractPrints(fixture, fixture.scene, reopened));
    CHECK(SameItems(unsaved, reopened));
    CHECK(SameLevels(unsaved, reopened));
}

// 고른 Level만 구워도 레벨 지문은 전체를 구울 때와 같다(판정 전의 값을 쓴다).
TEST(BakeFingerprint_PartialBuild) {
    Fixture fixture;
    REQUIRE(fixture.ready);
    REQUIRE(fixture.Build());
    auto other = fixture.GetWorld().CreateLevel("Other");
    REQUIRE(static_cast<bool>(other));
    CornellBoxOptions options;
    options.guidSeed = OtherSeed;
    CornellBoxScene extra;
    REQUIRE(ignis_test::detail::SpawnPart(fixture.GetWorld(), other.Value(), fixture.mesh,
                                          Materials, options, CornellPart::Divider, extra)
                .IsOk());
    BakeExtractResult whole;
    REQUIRE(ExtractPrints(fixture, fixture.scene, whole));

    const ObjectHandle levels[] = {fixture.scene.level};
    BakeExtractOptions partialOptions = fixture.Options();
    partialOptions.evaluateSurfaces = false;
    partialOptions.buildLevels = levels;
    BakeExtractResult partial;
    REQUIRE(ExtractBothWays(fixture.GetWorld(), partialOptions, partial, fixture.cache).IsOk());
    REQUIRE(partial.status == BakeExtractStatus::Ok);
    CHECK(SameLevels(whole, partial));
    // 굽지 않는 Level의 인스턴스는 할당이 없다. 직접광을 가리므로 항목 지문은 남고 전체를 구울 때와
    // 같다(9.6절).
    CHECK(partial.scene.allocations.Size() + 1 == whole.scene.allocations.Size());
    CHECK(ChangedInstances(whole, partial) == 0);
}

// 막힌 추출에는 지문이 없다.
TEST(BakeFingerprint_BlockedHasNone) {
    Fixture fixture;
    REQUIRE(fixture.ready);
    REQUIRE(fixture.Build());
    REQUIRE(fixture.EditSettings([](WorldSettings& settings) noexcept {
        settings.lightBakeSettings.packedLightAndShadowMapTextureSize = BadTextureSize;
    }));
    BakeExtractResult result;
    REQUIRE(fixture.Extract(result).IsOk());
    REQUIRE(result.status == BakeExtractStatus::Blocked);
    CHECK(result.instanceFingerprints.IsEmpty() && result.lightFingerprints.IsEmpty());
    CHECK(result.levelFingerprints.IsEmpty() && result.bakedLevels.IsEmpty());
    CHECK(result.bakedLevelInstances.IsEmpty());
}

// Level마다 지문 하나다. Level 인스턴스의 내용은 주 Level 지문에 들고, 인스턴스는 bakedLevels가
// 아니라 bakedLevelInstances에 Guid 순으로 있다.
TEST(BakeFingerprint_LevelInstances) {
    Fixture fixture;
    REQUIRE(fixture.ready);
    TestWorld mainAuthor(fixture.env, 2);
    TestWorld subAuthor(fixture.env, 3);
    TestWorld target(fixture.env, 4);
    REQUIRE(mainAuthor.Ready() && subAuthor.Ready() && target.Ready());
    REQUIRE(fixture.Build());
    REQUIRE(fixture.BuildIn(mainAuthor, CornellBoxOptions{}));
    CornellBoxOptions options;
    options.guidSeed = OtherSeed;
    options.importanceVolume = false;
    REQUIRE(fixture.BuildIn(subAuthor, options));

    World& world = *target.world;
    const ObjectHandle mainLevel =
        AdoptCopy(fixture.env, mainAuthor, world, MainLevelAsset, Guid{}, true);
    REQUIRE(!mainLevel.IsNull());
    REQUIRE(!AdoptCopy(fixture.env, subAuthor, world, SubLevelAsset, Guid{}, false).IsNull());
    BakeExtractResult alone;
    REQUIRE(ExtractPrints(fixture, target, alone));
    const BakeLevelFingerprint* mainAlone = FindLevel(alone, MainLevelAsset);
    const BakeLevelFingerprint* subAlone = FindLevel(alone, SubLevelAsset);
    REQUIRE(mainAlone != nullptr && subAlone != nullptr);
    CHECK(mainAlone->fingerprint != subAlone->fingerprint);
    REQUIRE(alone.bakedLevels.Size() == 2);
    CHECK(alone.bakedLevels[0] == MainLevelAsset && alone.bakedLevels[1] == SubLevelAsset);
    CHECK(alone.bakedLevelInstances.IsEmpty());

    const ObjectHandle first =
        AdoptCopy(fixture.env, subAuthor, world, SubLevelAsset, FirstPlacement, false);
    REQUIRE(!first.IsNull());
    BakeExtractResult one;
    REQUIRE(ExtractPrints(fixture, target, one));
    REQUIRE(FindLevel(one, MainLevelAsset) != nullptr && FindLevel(one, SubLevelAsset) != nullptr);
    CHECK(FindLevel(one, MainLevelAsset)->fingerprint != mainAlone->fingerprint);
    CHECK(FindLevel(one, SubLevelAsset)->fingerprint == subAlone->fingerprint);
    CHECK(SameArray(one.bakedLevels, alone.bakedLevels));
    REQUIRE(one.bakedLevelInstances.Size() == 1);
    CHECK(one.bakedLevelInstances[0] == FirstPlacement);
    CHECK(one.levelFingerprints.Size() == alone.levelFingerprints.Size());

    REQUIRE(
        !AdoptCopy(fixture.env, subAuthor, world, SubLevelAsset, SecondPlacement, false).IsNull());
    BakeExtractResult two;
    REQUIRE(ExtractPrints(fixture, target, two));
    REQUIRE(FindLevel(two, MainLevelAsset) != nullptr);
    CHECK(FindLevel(two, MainLevelAsset)->fingerprint !=
          FindLevel(one, MainLevelAsset)->fingerprint);
    CHECK(FindLevel(two, SubLevelAsset)->fingerprint == subAlone->fingerprint);
    REQUIRE(two.bakedLevelInstances.Size() == 2);
    CHECK(GuidLess(two.bakedLevelInstances[0], two.bakedLevelInstances[1]));
    CHECK((one.bakeFingerprint != 0 && one.bakeFingerprint != alone.bakeFingerprint));
    CHECK(two.bakeFingerprint != one.bakeFingerprint);

    // 저품질 라이트맵 여부는 Level마다의 지문에는 없고 굽기 지문에만 있다.
    BakeExtractOptions extractOptions = fixture.Options();
    extractOptions.evaluateSurfaces = false;
    extractOptions.supportLowQualityLightmaps = !extractOptions.supportLowQualityLightmaps;
    BakeExtractResult other;
    REQUIRE(ExtractBothWays(world, extractOptions, other, fixture.cache));
    CHECK(SameLevels(two, other));
    CHECK(two.bakeFingerprint != other.bakeFingerprint);
}

// 게시할 Level은 굽기 집합의 Level이다. Level 인스턴스는 주 Level과 함께 굽는다.
TEST(BakeFingerprint_PublishLevels) {
    Fixture fixture;
    REQUIRE(fixture.ready);
    TestWorld mainAuthor(fixture.env, 2);
    TestWorld subAuthor(fixture.env, 3);
    TestWorld target(fixture.env, 4);
    REQUIRE(mainAuthor.Ready() && subAuthor.Ready() && target.Ready());
    REQUIRE(fixture.Build());
    REQUIRE(fixture.BuildIn(mainAuthor, CornellBoxOptions{}));
    CornellBoxOptions options;
    options.guidSeed = OtherSeed;
    options.importanceVolume = false;
    REQUIRE(fixture.BuildIn(subAuthor, options));

    World& world = *target.world;
    const ObjectHandle mainLevel =
        AdoptCopy(fixture.env, mainAuthor, world, MainLevelAsset, Guid{}, true);
    const ObjectHandle subLevel =
        AdoptCopy(fixture.env, subAuthor, world, SubLevelAsset, Guid{}, false);
    const ObjectHandle placed =
        AdoptCopy(fixture.env, subAuthor, world, SubLevelAsset, FirstPlacement, false);
    REQUIRE((!mainLevel.IsNull() && !subLevel.IsNull() && !placed.IsNull()));
    const auto extract = [&](Span<const ObjectHandle> levels, BakeExtractResult& out) noexcept {
        BakeExtractOptions extractOptions = fixture.Options();
        extractOptions.evaluateSurfaces = false;
        extractOptions.buildLevels = levels;
        const auto extracted = ExtractBothWays(world, extractOptions, out, fixture.cache);
        return extracted ? ErrorCode::None : extracted.Error();
    };
    // 할당이 있는 인스턴스의 Level이 모두 고른 것인지다.
    const auto hasOnly = [](const BakeExtractResult& result, bool isMain) noexcept {
        for (const BakeAllocation& allocation : result.scene.allocations) {
            const BakeTargetLevel& level = result.instanceLevels[allocation.instance];
            const bool isInMain = level.level == MainLevelAsset || !(level.levelInstance == Guid{});
            if (isInMain != isMain) {
                return false;
            }
        }

        return !result.scene.allocations.IsEmpty();
    };

    BakeExtractResult whole;
    REQUIRE(extract({}, whole) == ErrorCode::None);
    CHECK(whole.mainLevel == MainLevelAsset);
    // 저장한 적 없는 Level은 빈 id다. 영구 Level은 넣지 않는다.
    REQUIRE(whole.publishLevels.Size() == 3);
    CHECK(whole.publishLevels[0].IsNull());
    CHECK((whole.publishLevels[1] == MainLevelAsset && whole.publishLevels[2] == SubLevelAsset));

    const ObjectHandle onlyMain[] = {mainLevel};
    BakeExtractResult mainOnly;
    REQUIRE(extract(onlyMain, mainOnly) == ErrorCode::None);
    CHECK(mainOnly.mainLevel == MainLevelAsset);
    REQUIRE(mainOnly.publishLevels.Size() == 1);
    CHECK(mainOnly.publishLevels[0] == MainLevelAsset);
    CHECK(hasOnly(mainOnly, true));
    CHECK(SameArray(mainOnly.bakedLevels, whole.bakedLevels));

    // Level 번호는 주 Level이 0이고 나머지는 (에셋 id, 인스턴스 Guid) 순이다. 굽기 집합과 관계없이
    // 같고, 게시할 번호만 다르다. 저장한 적 없는 Level이 1이다.
    REQUIRE(whole.levels.Size() == 4);
    CHECK((whole.levels[0] == BakeTargetLevel{MainLevelAsset, Guid{}}));
    CHECK(whole.levels[1] == BakeTargetLevel{});
    CHECK((whole.levels[2] == BakeTargetLevel{SubLevelAsset, Guid{}}));
    CHECK((whole.levels[3] == BakeTargetLevel{SubLevelAsset, FirstPlacement}));
    CHECK(whole.levels == mainOnly.levels);
    REQUIRE(mainOnly.scene.bakedLevels.Size() == 2);
    CHECK((mainOnly.scene.bakedLevels[0] == 0 && mainOnly.scene.bakedLevels[1] == 3));
    for (usize index = 0; index < whole.scene.instances.Size(); ++index) {
        CHECK(whole.levels[whole.scene.instances[index].level] == whole.instanceLevels[index]);
        CHECK(!whole.instanceLevels[index].level.IsNull());
    }

    const ObjectHandle onlySub[] = {subLevel};
    BakeExtractResult subOnly;
    REQUIRE(extract(onlySub, subOnly) == ErrorCode::None);
    CHECK(subOnly.mainLevel == MainLevelAsset);
    REQUIRE(subOnly.publishLevels.Size() == 1);
    CHECK(subOnly.publishLevels[0] == SubLevelAsset);
    REQUIRE(subOnly.scene.bakedLevels.Size() == 1);
    CHECK(subOnly.scene.bakedLevels[0] == 2);
    CHECK(hasOnly(subOnly, false));
    CHECK(mainOnly.scene.allocations.Size() + subOnly.scene.allocations.Size() ==
          whole.scene.allocations.Size());

    const ObjectHandle onlyPlaced[] = {placed};
    BakeExtractResult rejected;
    CHECK(extract(onlyPlaced, rejected) == ErrorCode::InvalidArgument);
    const ObjectHandle onlyPersistent[] = {world.PersistentLevel()};
    CHECK(extract(onlyPersistent, rejected) == ErrorCode::InvalidArgument);

    // 구울 메시가 없는 Level도 게시한다(옛 결과를 지운다). 저장하지 않은 Level은 빈 id로 앞에 온다.
    TestWorld emptyAuthor(fixture.env, 5);
    // World는 같은 EntityId를 두 번 받지 않는다(WorldSettings Actor). 저장본을 둘로 나눈다.
    TestWorld unsavedAuthor(fixture.env, 6);
    REQUIRE((emptyAuthor.Ready() && unsavedAuthor.Ready()));
    const ObjectHandle unlit =
        AdoptCopy(fixture.env, emptyAuthor, world, EmptyLevelAsset, Guid{}, false);
    const ObjectHandle unsaved =
        AdoptCopy(fixture.env, unsavedAuthor, world, AssetId{}, Guid{}, false);
    REQUIRE((!unlit.IsNull() && !unsaved.IsNull()));
    const ObjectHandle emptyLevels[] = {unlit, unsaved};
    BakeExtractResult emptyResult;
    REQUIRE(extract(emptyLevels, emptyResult) == ErrorCode::None);
    CHECK(emptyResult.scene.allocations.IsEmpty());
    REQUIRE(emptyResult.publishLevels.Size() == 2);
    CHECK(
        (emptyResult.publishLevels[0].IsNull() && emptyResult.publishLevels[1] == EmptyLevelAsset));

    // 저장할 에셋이 없는 Level의 물체가 만드는 볼륨 벽돌은 주 Level이 갖는다.
    options.guidSeed = PersistentSeed;
    REQUIRE(BuildCornellBox(world, world.PersistentLevel(), fixture.mesh, Materials, options));
    BakeExtractResult persistent;
    REQUIRE(extract({}, persistent) == ErrorCode::None);
    usize ownerless = 0;
    for (usize index = 0; index < persistent.scene.instances.Size(); ++index) {
        const BakeTargetLevel& level = persistent.instanceLevels[index];
        const uint32 number = persistent.scene.instances[index].level;
        ownerless += level.level.IsNull() ? 1 : 0;
        CHECK((level.level.IsNull() ? number == 0 : persistent.levels[number] == level));
    }

    CHECK(ownerless == CornellInstances);
}

// 지문 함수 자체다: −0과 +0이 같고, override가 아니면 값을 보지 않으며, 굽기 대상이 아니면 0이다.
TEST(BakeFingerprint_Functions) {
    InstanceFingerprintInput instance;
    instance.world = Mat4d::Identity();
    InstanceFingerprintInput negative = instance;
    negative.world.m[12] = -0.0;
    negative.overriddenResolution = NewResolution;
    auto plain = InstanceFingerprint(instance);
    auto same = InstanceFingerprint(negative);
    REQUIRE(plain && same);
    CHECK(plain.Value() != 0 && plain.Value() == same.Value());
    negative.overridesResolution = true;
    auto overridden = InstanceFingerprint(negative);
    REQUIRE(overridden);
    CHECK(overridden.Value() != plain.Value());
    InstanceFingerprintInput lod = instance;
    lod.lod = 1;
    auto other = InstanceFingerprint(lod);
    REQUIRE(other);
    CHECK(other.Value() != plain.Value());

    LightValues light;
    light.bakeable = true;
    light.light.type = BakeLightType::Point;
    light.light.mobility = BakeLightMobility::Static;
    light.intensity = 1.0f;
    light.hasIntensity = true;
    auto lit = LightFingerprint(light);
    REQUIRE(lit);
    CHECK(lit.Value() != 0);
    light.worldPosition.x = -0.0;
    auto zero = LightFingerprint(light);
    REQUIRE(zero);
    CHECK(zero.Value() == lit.Value());

    // 세기 0인 Static은 대상이 아니고, Stationary는 세기와 관계없이 같은 지문이다.
    light.intensity = 0.0f;
    light.hasIntensity = false;
    auto dark = LightFingerprint(light);
    REQUIRE(dark);
    CHECK(dark.Value() == 0);
    light.light.mobility = BakeLightMobility::Stationary;
    auto stationaryDark = LightFingerprint(light);
    light.intensity = NewReal;
    light.hasIntensity = true;
    auto stationary = LightFingerprint(light);
    REQUIRE(stationaryDark && stationary);
    CHECK(stationary.Value() != 0 && stationary.Value() == stationaryDark.Value());
    // source texture 에셋과 배율은 지문에 들어간다.
    light.sourceTexture.value.low = 1;
    auto textured = LightFingerprint(light);
    light.sourceTextureScale.x = 0.5f;
    auto scaled = LightFingerprint(light);
    REQUIRE(textured && scaled);
    CHECK(textured.Value() != stationary.Value() && scaled.Value() != textured.Value());
    light.bakeable = false;
    auto excluded = LightFingerprint(light);
    REQUIRE(excluded);
    CHECK(excluded.Value() == 0);
}

} // namespace bake_fingerprint_tests_file

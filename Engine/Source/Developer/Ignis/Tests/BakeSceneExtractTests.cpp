// 굽기 장면 추출 시험이다(Docs/Design/Ignis 14.8.7절 IG3d): Cornell box 기본 장면의 개수·원점·키·
// 변환·대상 Level 테이블, 결정성(두 번·만드는 순서·seed), 포함 규칙(이동성·ForceSurface·숨김·그림자
// 플래그·광원 조건), 광원 종류별 값 복사, 진단 양성·음성(라이트맵·설정·하늘·볼륨·광원 함수·메시
// 원본), LOD, 부분 굽기, 거울 변환, half UV, 연 패키지 닫기, 텍스처 풀기(하늘 cube 면·회전·상자
// 평균·쿠킹 데이터·IES·IGN030)와 장면 파일 왕복(IG3d3), ISM 가림 인스턴스와 Terrain IGN010(IG3e1).
// Terrain 가림 메시는 IG3e2 시험이다.
#include "ExtractBothWays.h"
#include "AdoptLevelCopy.h"
#include "IgnisExtractFixture.h"

#include <AssetDatabase/AssetDatabaseLock.h>
#include <AssetRuntime/Package.generated.h>
#include <AssetRuntime/Package.h>
#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <ContentHashing/DeriveGuid.h>
#include <Core/Math/Float16.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/UniquePtr.h>
#include <Ignis/BakeExtractOptions.h>
#include <Ignis/BakeExtractResult.h>
#include <Ignis/BakeSceneExtract.h>
#include <LevelAssets/LevelAssetsModule.h>
#include <LevelAssets/LevelInstanceActor.generated.h>
#include <LevelAssets/LevelInstanceActor.h>
#include <LevelAssets/LevelInstanceSubsystem.h>
#include <Material/EngineMaterialIds.h>
#include <Material/MaterialModule.h>
#include <IgnisCore/Scene/BakeSceneFile.h>
#include <Meta/GeneratedType.h>
#include <Object/PathTarget.h>
#include <Object/PropertyPath.h>
#include <Renderer/SkyAtmosphere.h>
#include <ShaderCore/ShaderFormatFacts.h>
#include <StaticLighting/Lightmap/LightmapConstants.h>
#include <StaticLightingTypes/LightBakeWorldSettingsField.h>
#include <StaticLightingWorld/ComponentLightBakeKey.h>
#include <TargetProfiles/TargetProfile.h>
#include <Task/WorkerScheduler.h>
#include <Terrain/Actors/Terrain.generated.h>
#include <Terrain/Actors/Terrain.h>
#include <Terrain/Components/TerrainComponent.generated.h>
#include <Terrain/Components/TerrainComponent.h>
#include <Terrain/TerrainModule.h>
#include <TestSupport/Test.h>
#include <Texture/Texture.generated.h>
#include <Texture/Texture.h>
#include <TextureTools/TextureBuild.h>
#include <TextureTools/TextureBuildPrepare.h>
#include <World/Actor.generated.h>
#include <World/Environment/SkyAtmosphereComponent.generated.h>
#include <World/Environment/SkyAtmosphereComponent.h>
#include <World/Environment/SkyAtmosphereSettings.generated.h>
#include <World/LightBake/LightBakeImportanceVolumeComponent.generated.h>
#include <World/LightBake/LightBakeImportanceVolumeComponent.h>
#include <World/Lights/PointLightComponent.generated.h>
#include <World/Lights/PointLightComponent.h>
#include <World/Lights/DirectionalLight.generated.h>
#include <World/Lights/DirectionalLight.h>
#include <World/Lights/DirectionalLightComponent.generated.h>
#include <World/Lights/DirectionalLightComponent.h>
#include <World/Lights/Light.generated.h>
#include <World/Lights/LightComponent.generated.h>
#include <World/Lights/LightComponent.h>
#include <World/Lights/LightComponentBase.generated.h>
#include <World/Lights/LightProfileBrightness.h>
#include <World/Lights/LocalLightComponent.generated.h>
#include <World/Lights/LocalLightComponent.h>
#include <World/Lights/RectLightComponent.generated.h>
#include <World/Lights/RectLightComponent.h>
#include <World/Lights/SkyLightComponent.generated.h>
#include <World/Lights/SkyLightComponent.h>
#include <World/Lights/SpotLightComponent.generated.h>
#include <World/Lights/SpotLightComponent.h>
#include <World/Primitives/BoxComponent.generated.h>
#include <World/Streaming/WorldStreamingSettings.generated.h>
#include <World/World.h>
#include <World/WorldSettings.generated.h>
#include <World/WorldSettings.h>
#include <WorldIntegration/Components/InstancedStaticMeshComponent.generated.h>
#include <WorldIntegration/Components/InstancedStaticMeshComponent.h>
#include <WorldIntegration/Components/StaticMeshComponent.generated.h>
#include <WorldIntegration/Rendering/RenderSkyAtmosphereReader.h>
#include <WorldIntegration/WorldIntegrationTypes.h>
#include <stdio.h>
#include <string.h>

using namespace rocks;
namespace bake_scene_extract_tests_file {

using namespace rocks::editor_set_test;
using namespace rocks::ignis_test;

using namespace rocks::ignis_extract_test;

// 14.8.7절 IG3d: 기본 장면은 인스턴스 7·할당 7(벽 128·블록 64)·rect 광원 1·메시 1·조합 3·중요도
// 볼륨 1·진단 0이다. 원점 = floor(center + (5, 0, 0)), 키 = MakeLightBakeKey, 변환은 원점 기준이다.
TEST(BakeSceneExtract_CornellBoxDefaultScene) {
    for (const Vec3d center :
         {Vec3d(0.0, 0.0, 0.0), Vec3d(0.5, 0.0, 0.0), Vec3d(100.25, -50.5, 30.0)}) {
        Fixture fixture;
        REQUIRE(fixture.ready);
        CornellBoxOptions options;
        options.center = center;
        options.guidSeed = Seed;
        REQUIRE(fixture.Build(options));
        BakeExtractResult result;
        REQUIRE(fixture.Extract(result).IsOk());
        PrintDiagnostics(result);
        CHECK(result.status == BakeExtractStatus::Ok);
        CHECK(result.diagnostics.IsEmpty());
        const BakeScene& scene = result.scene;
        CHECK(scene.instances.Size() == CornellInstances);
        CHECK(scene.allocations.Size() == CornellInstances);
        CHECK(scene.lights.Size() == 1);
        CHECK(scene.meshes.Size() == 1);
        CHECK(scene.materialCombos.Size() == 3);
        CHECK(scene.importanceVolumes.Size() == 1);
        CHECK(scene.densityVolumes.IsEmpty());
        CHECK(scene.portals.IsEmpty());
        CHECK(!scene.sky);
        const Vec3d origin(math::Floor(center.x + BoundsCenterX), math::Floor(center.y),
                           math::Floor(center.z));
        CHECK(scene.origin == origin);
        REQUIRE(!scene.meshes.IsEmpty());
        CHECK(scene.meshes[0].asset == fixture.mesh);
        CHECK(scene.meshes[0].lod == 0);
        CHECK(!scene.meshes[0].lightmapUvs.IsEmpty());

        // 면마다 키·해상도·머티리얼·변환이다.
        for (usize index = 0; index < CornellInstances; ++index) {
            const CornellPart part = static_cast<CornellPart>(index);
            const BakeInstance* instance = FindInstance(result, fixture.PartKey(part));
            REQUIRE(instance != nullptr);
            CHECK(instance->mesh == 0);
            CHECK(HasFlag(*instance, BakeInstanceFlags::CastShadow));
            CHECK(!HasFlag(*instance, BakeInstanceFlags::NegativeDeterminant));
            const bool block = part == CornellPart::ShortBlock || part == CornellPart::TallBlock;
            CHECK(ResolutionOf(result, *instance) ==
                  static_cast<uint32>(block ? CornellBlockResolution : CornellWallResolution));
            CHECK(result.scene.allocations[instance->allocation].lightmapUvChannel == 1);
            CHECK(FirstMaterialOf(result, *instance) ==
                  ignis_test::detail::CornellPartMaterial(part, Materials));
            const Transform expected = ignis_test::detail::CornellPartTransform(part, center);
            const Vec3d offset = expected.translation - origin;
            CHECK(NearVector(instance->localToWorld.translation, static_cast<float>(offset.x),
                             static_cast<float>(offset.y), static_cast<float>(offset.z)));
        }

        // 바닥은 회전 없이 (565, 575, 10)으로 늘인 단위 정육면체다.
        const BakeInstance* floor = FindInstance(result, fixture.PartKey(CornellPart::Floor));
        REQUIRE(floor != nullptr);
        CHECK(NearVector(floor->localToWorld.axisX, 565.0f, 0.0f, 0.0f));
        CHECK(NearVector(floor->localToWorld.axisY, 0.0f, 575.0f, 0.0f));
        CHECK(NearVector(floor->localToWorld.axisZ, 0.0f, 0.0f, 10.0f));

        // 광원은 천장 바로 아래에서 −Z를 본다.
        REQUIRE(scene.lights.Size() == 1);
        const BakeLight& light = scene.lights[0];
        CHECK(light.key == fixture.KeyOf(fixture.box.light));
        CHECK(light.type == BakeLightType::Rect);
        CHECK(light.mobility == BakeLightMobility::Static);
        CHECK(light.castShadow);
        CHECK(NearVector(light.direction, 0.0f, 0.0f, -1.0f));
        const Vec3d lightAt =
            center + Vec3d(0.0, 0.0, CornellInner * 0.5 - CornellLightDrop) - origin;
        CHECK(NearVector(light.position, static_cast<float>(lightAt.x),
                         static_cast<float>(lightAt.y), static_cast<float>(lightAt.z)));
        CHECK(Near(light.sourceWidth, CornellLightWidth));
        CHECK(Near(light.sourceHeight, CornellLightHeight));
        CHECK(scene.importanceVolumes[0].key == fixture.KeyOf(fixture.box.volume));

        // 대상 Level 테이블은 인스턴스·광원·볼륨과 같은 길이이고 모두 그 Level(패키지 없는
        // Level)이다.
        CHECK(result.instanceLevels.Size() == scene.instances.Size());
        CHECK(result.lightLevels.Size() == scene.lights.Size());
        CHECK(result.volumeLevels.Size() ==
              scene.importanceVolumes.Size() + scene.densityVolumes.Size());
        for (const BakeTargetLevel& level : result.instanceLevels) {
            CHECK(level == BakeTargetLevel{});
        }

        // 쓰기가 추출 결과를 그대로 받는다(정렬·번호 규칙).
        CHECK(static_cast<bool>(BakeSceneRevision(scene)));
    }
}

// 14.8.7절: 같은 World 두 번, 같은 seed로 다른 순서로 만든 장면은 revision이 같고 seed가 다르면
// 다르다.
TEST(BakeSceneExtract_Deterministic) {
    Fixture fixture;
    REQUIRE(fixture.ready);
    CornellBoxOptions options;
    options.guidSeed = Seed;
    REQUIRE(fixture.Build(options));
    BakeExtractResult first;
    BakeExtractResult second;
    REQUIRE(fixture.Extract(first).IsOk());
    REQUIRE(fixture.Extract(second).IsOk());
    const ContentHash revision = RevisionOf(first);
    CHECK(RevisionOf(second) == revision);

    TestWorld reversed(fixture.env, 2);
    REQUIRE(reversed.Ready());
    options.reverseOrder = true;
    REQUIRE(fixture.BuildIn(reversed, options));
    BakeExtractResult other;
    REQUIRE(fixture.ExtractIn(reversed, other).IsOk());
    CHECK(RevisionOf(other) == revision);

    TestWorld reseeded(fixture.env, 3);
    REQUIRE(reseeded.Ready());
    options.reverseOrder = false;
    options.guidSeed = OtherSeed;
    REQUIRE(fixture.BuildIn(reseeded, options));
    BakeExtractResult different;
    REQUIRE(fixture.ExtractIn(reseeded, different).IsOk());
    CHECK(different.status == BakeExtractStatus::Ok);
    CHECK(!(RevisionOf(different) == revision));
}

// 14.8.7절 포함 규칙: 블록 Movable은 빠지고, ForceSurface면 들어가며, 숨긴 벽은 빠진다. 그림자
// 끄기는 CastShadow 플래그를 지운다.
TEST(BakeSceneExtract_MeshInclusionRules) {
    {
        Fixture fixture;
        REQUIRE(fixture.ready);
        CornellBoxOptions options;
        options.blockMobility = ComponentMobility::Movable;
        REQUIRE(fixture.Build(options));
        BakeExtractResult result;
        REQUIRE(fixture.Extract(result).IsOk());
        CHECK(result.scene.instances.Size() == CornellWallCount);
        CHECK(FindInstance(result, fixture.PartKey(CornellPart::ShortBlock)) == nullptr);

        for (const CornellPart block : {CornellPart::ShortBlock, CornellPart::TallBlock}) {
            REQUIRE(fixture.EditPart(block, [](StaticMeshComponent& component) noexcept {
                component.SetLightmapType(LightmapType::ForceSurface);
            }));
        }

        BakeExtractResult forced;
        REQUIRE(fixture.Extract(forced).IsOk());
        CHECK(forced.scene.instances.Size() == CornellInstances);
        CHECK(forced.scene.allocations.Size() == CornellInstances);
    }

    {
        Fixture fixture;
        REQUIRE(fixture.ready);
        REQUIRE(fixture.Build());
        REQUIRE(fixture.EditPart(CornellPart::Back, [](StaticMeshComponent& component) noexcept {
            component.SetVisibility(false);
        }));
        REQUIRE(fixture.EditPart(CornellPart::Left, [](StaticMeshComponent& component) noexcept {
            component.SetCastStaticShadow(false);
        }));
        REQUIRE(fixture.EditPart(CornellPart::Right, [](StaticMeshComponent& component) noexcept {
            component.SetCastShadow(false);
        }));
        BakeExtractResult result;
        REQUIRE(fixture.Extract(result).IsOk());
        CHECK(result.scene.instances.Size() == CornellInstances - 1);
        CHECK(FindInstance(result, fixture.PartKey(CornellPart::Back)) == nullptr);
        const BakeInstance* left = FindInstance(result, fixture.PartKey(CornellPart::Left));
        const BakeInstance* right = FindInstance(result, fixture.PartKey(CornellPart::Right));
        const BakeInstance* floor = FindInstance(result, fixture.PartKey(CornellPart::Floor));
        REQUIRE(left != nullptr);
        REQUIRE(right != nullptr);
        REQUIRE(floor != nullptr);
        CHECK(!HasFlag(*left, BakeInstanceFlags::CastShadow));
        CHECK(!HasFlag(*right, BakeInstanceFlags::CastShadow));
        CHECK(HasFlag(*floor, BakeInstanceFlags::CastShadow));
    }
}

// 14.8.7절 포함 규칙: Movable·세기 0·affectsWorld 거짓 광원은 빠지고(광원·하늘이 없어 IGN001),
// Stationary는 들어가며, castStaticShadows 거짓이면 castShadow가 거짓이다.
TEST(BakeSceneExtract_LightInclusionRules) {
    enum class Change : uint8 {
        Movable,
        ZeroIntensity,
        NotAffectingWorld
    };
    for (const Change change :
         {Change::Movable, Change::ZeroIntensity, Change::NotAffectingWorld}) {
        Fixture fixture;
        REQUIRE(fixture.ready);
        CornellBoxOptions options;
        options.lightMobility =
            change == Change::Movable ? ComponentMobility::Movable : ComponentMobility::Static;
        REQUIRE(fixture.Build(options));
        REQUIRE(fixture.Edit<LightComponentBase>(
            fixture.box.light, [&](LightComponentBase& light) noexcept -> Result<void> {
                if (change == Change::ZeroIntensity) {
                    return light.SetIntensity(0.0f);
                }

                if (change == Change::NotAffectingWorld) {
                    return light.SetAffectsWorld(false);
                }

                return Result<void>::Success();
            }));
        BakeExtractResult result;
        REQUIRE(fixture.Extract(result).IsOk());
        CHECK(result.scene.lights.IsEmpty());
        CHECK(CountCode(result, IgnisDiagnosticCode::NothingToBake) == 1);
        CHECK(result.status == BakeExtractStatus::Ok);
    }

    Fixture fixture;
    REQUIRE(fixture.ready);
    CornellBoxOptions options;
    options.lightMobility = ComponentMobility::Stationary;
    REQUIRE(fixture.Build(options));
    REQUIRE(
        fixture.Edit<LightComponentBase>(fixture.box.light, [](LightComponentBase& light) noexcept {
            return light.SetCastStaticShadows(false);
        }));
    BakeExtractResult result;
    REQUIRE(fixture.Extract(result).IsOk());
    REQUIRE(result.scene.lights.Size() == 1);
    CHECK(result.scene.lights[0].mobility == BakeLightMobility::Stationary);
    CHECK(!result.scene.lights[0].castShadow);
    CHECK(result.diagnostics.IsEmpty());
}

// 14.11.2절: 겹치는 Stationary 광원 다섯이면 하나가 채널을 받지 못하고 그 광원에 IGN007이 난다.
// Actor를 만드는 순서와 관계없이 같은 결과다. 그림자를 끈 광원은 광원 함수가 있을 때만 후보다.
TEST(BakeSceneExtract_ShadowChannels) {
    Fixture fixture;
    REQUIRE(fixture.ready);
    CornellBoxOptions options;
    options.guidSeed = Seed;
    options.lightMobility = ComponentMobility::Stationary;
    REQUIRE(fixture.Build(options));
    constexpr uint64 ExtraLightHigh = 0x1600'0000'0000'0000ull;
    constexpr uint32 ExtraLights = 4;
    const auto addLights = [&](TestWorld& target, bool isReversed) noexcept {
        for (uint32 step = 0; step < ExtraLights; ++step) {
            const uint32 number = isReversed ? ExtraLights - 1 - step : step;
            SpawnParams params = SpawnParams::At(
                Transform(Quatd::Identity(), Vec3d(10.0 * number, 0.0, 0.0), Vec3d::One()),
                target.level);
            params.entityGuid = Guid{ExtraLightHigh | number, Seed};
            auto actor = target.world->SpawnActor<PointLight>(params);
            if (!actor) {
                return false;
            }

            auto component = ignis_test::detail::LightComponentOf(*target.world, actor.Value());
            if (!component || !target.world->With<SceneComponent>(
                                  component.Value(), [](SceneComponent& light) noexcept {
                                      light.SetMobility(ComponentMobility::Stationary);
                                  })) {
                return false;
            }
        }

        return true;
    };
    REQUIRE(addLights(fixture.scene, false));
    BakeExtractResult result;
    REQUIRE(fixture.Extract(result).IsOk());
    CHECK(result.status == BakeExtractStatus::Ok);
    REQUIRE(result.scene.lights.Size() == ExtraLights + 1);
    REQUIRE(result.scene.shadowChannels.Size() == ExtraLights + 1);
    uint32 used = 0;
    usize missing = result.scene.lights.Size();
    for (usize index = 0; index < result.scene.lights.Size(); ++index) {
        const int32 channel = result.scene.shadowChannels[index];
        if (channel == NoShadowMapChannel) {
            missing = index;
            continue;
        }

        used |= 1u << static_cast<uint32>(channel);
    }

    CHECK(used == StaticShadowChannelMaskBits);
    REQUIRE(missing < result.scene.lights.Size());
    CHECK(CountCode(result, IgnisDiagnosticCode::StationaryChannelOverflow) == 1);
    const BakeDiagnostic* overflow =
        FindCode(result, IgnisDiagnosticCode::StationaryChannelOverflow);
    REQUIRE(overflow != nullptr);
    CHECK(overflow->severity == IgnisDiagnosticSeverity::Warning);
    CHECK(overflow->objectKey == result.scene.lights[missing].key);

    // BuildIn은 fixture.box를 새로 만든 상자로 바꾼다.
    const ObjectHandle boxLight = fixture.box.light;
    TestWorld reversed(fixture.env, 2);
    REQUIRE(reversed.Ready());
    REQUIRE(addLights(reversed, true));
    REQUIRE(fixture.BuildIn(reversed, options));
    BakeExtractResult other;
    REQUIRE(fixture.ExtractIn(reversed, other).IsOk());
    CHECK(RevisionOf(other) == RevisionOf(result));

    // 상자 광원의 그림자를 끄면 후보에서 빠져 나머지 넷이 모두 채널을 받는다.
    REQUIRE(fixture.Edit<LightComponentBase>(
        boxLight, [](LightComponentBase& light) noexcept { return light.SetCastShadows(false); }));
    BakeExtractResult four;
    REQUIRE(fixture.Extract(four).IsOk());
    CHECK(CountCode(four, IgnisDiagnosticCode::StationaryChannelOverflow) == 0);

    // 그림자를 꺼도 광원 함수가 있으면 다시 후보다.
    SoftObjectRef<Object> function(fixture.env.allocator);
    REQUIRE(function.TryAssign(Materials.white, "").IsOk());
    REQUIRE(fixture.Edit<LightComponent>(boxLight, [&](LightComponent& light) noexcept {
        return light.SetLightFunctionMaterial(function);
    }));
    BakeExtractResult again;
    REQUIRE(fixture.Extract(again).IsOk());
    CHECK(CountCode(again, IgnisDiagnosticCode::StationaryChannelOverflow) == 1);
}

// 14.8.7절: point·spot·directional·rect마다 위치·방향(원점 기준)·각·크기·감쇠 칸이 컴포넌트 값과
// 같다. spot이 point로 잘못 갈리지 않는다.
TEST(BakeSceneExtract_LightKindValues) {
    for (const BakeLightType type : {BakeLightType::Point, BakeLightType::Spot,
                                     BakeLightType::Directional, BakeLightType::Rect}) {
        Fixture fixture;
        REQUIRE(fixture.ready);
        CornellBoxOptions options;
        options.light = type;
        REQUIRE(fixture.Build(options));
        if (type == BakeLightType::Point || type == BakeLightType::Spot) {
            REQUIRE(fixture.Edit<LocalLightComponent>(
                fixture.box.light, [](LocalLightComponent& light) noexcept {
                    return light.SetAttenuationRadius(PointRadius);
                }));
        }

        if (type == BakeLightType::Spot) {
            REQUIRE(fixture.Edit<SpotLightComponent>(
                fixture.box.light, [](SpotLightComponent& light) noexcept -> Result<void> {
                    if (auto outer = light.SetOuterConeAngle(SpotOuter); !outer) {
                        return outer;
                    }

                    return light.SetInnerConeAngle(SpotInner);
                }));
        }

        BakeExtractResult result;
        REQUIRE(fixture.Extract(result).IsOk());
        REQUIRE(result.scene.lights.Size() == 1);
        const BakeLight& light = result.scene.lights[0];
        CHECK(light.type == type);
        const Vec3d origin = result.scene.origin;
        switch (type) {
        case BakeLightType::Point:
        case BakeLightType::Spot:
        case BakeLightType::Rect: {
            const Vec3d at = Vec3d(0.0, 0.0, CornellInner * 0.5 - CornellLightDrop) - origin;
            CHECK(NearVector(light.position, static_cast<float>(at.x), static_cast<float>(at.y),
                             static_cast<float>(at.z)));
            CHECK(NearVector(light.direction, 0.0f, 0.0f, -1.0f));
            break;
        }
        case BakeLightType::Directional: {
            const double pitch = CornellSunPitch * math::Pi<double> / 180.0;
            CHECK(NearVector(light.direction, static_cast<float>(math::Cos(pitch)), 0.0f,
                             static_cast<float>(math::Sin(pitch))));
            break;
        }
        }

        if (type == BakeLightType::Point || type == BakeLightType::Spot) {
            CHECK(Near(light.attenuationRadius, PointRadius));
        }

        if (type == BakeLightType::Spot) {
            CHECK(Near(light.innerConeAngle, SpotInner));
            CHECK(Near(light.outerConeAngle, SpotOuter));
        }

        if (type == BakeLightType::Rect) {
            CHECK(Near(light.sourceWidth, CornellLightWidth));
            CHECK(Near(light.sourceHeight, CornellLightHeight));
        }
    }
}

// 14.8.7절 라이트맵 진단: UV 채널 없음 IGN002 detail 2, override 0 IGN002 detail 1(할당 없음),
// override 2 IGN015, override −1·5000 IGN004(Blocked), ForceVolumetric + 5000은 진단 없음.
TEST(BakeSceneExtract_LightmapResolutionDiagnostics) {
    struct Case {
        int32 resolution;
        IgnisDiagnosticCode code;
        uint64 detail;
        bool allocated;
        BakeExtractStatus status;
    };

    const Case cases[] = {
        {ZeroResolution, IgnisDiagnosticCode::LightmapUvMissing, 1, false, BakeExtractStatus::Ok},
        {SmallResolution, IgnisDiagnosticCode::LightmapResolutionTooSmall,
         static_cast<uint64>(SmallResolution), true, BakeExtractStatus::Ok},
        {NegativeResolution, IgnisDiagnosticCode::LightmapResolutionOutOfRange,
         static_cast<uint64>(static_cast<int64>(NegativeResolution)), false,
         BakeExtractStatus::Blocked},
        {HugeResolution, IgnisDiagnosticCode::LightmapResolutionOutOfRange,
         static_cast<uint64>(HugeResolution), false, BakeExtractStatus::Blocked},
    };

    for (const Case& item : cases) {
        Fixture fixture;
        REQUIRE(fixture.ready);
        REQUIRE(fixture.Build());
        REQUIRE(fixture.OverrideResolution(CornellPart::Floor, item.resolution));
        BakeExtractResult result;
        REQUIRE(fixture.Extract(result).IsOk());
        PrintDiagnostics(result);
        CHECK(result.status == item.status);
        REQUIRE(result.diagnostics.Size() == 1);
        const BakeDiagnostic& diagnostic = result.diagnostics[0];
        CHECK(diagnostic.code == item.code);
        CHECK(diagnostic.detail == item.detail);
        CHECK(diagnostic.objectKey == fixture.PartKey(CornellPart::Floor));
        if (item.status == BakeExtractStatus::Ok) {
            const BakeInstance* floor = FindInstance(result, fixture.PartKey(CornellPart::Floor));
            REQUIRE(floor != nullptr);
            CHECK((floor->allocation != BakeNoAllocation) == item.allocated);
            CHECK(floor->lightmapResolution ==
                  (item.allocated ? static_cast<uint32>(item.resolution) : 0u));
            CHECK(result.scene.allocations.Size() ==
                  (item.allocated ? CornellInstances : CornellInstances - 1));
        }
    }

    // 볼륨 라이트맵 강제면 해상도를 보지 않는다.
    Fixture fixture;
    REQUIRE(fixture.ready);
    REQUIRE(fixture.Build());
    REQUIRE(fixture.OverrideResolution(CornellPart::Floor, HugeResolution));
    REQUIRE(fixture.EditPart(CornellPart::Floor, [](StaticMeshComponent& component) noexcept {
        component.SetLightmapType(LightmapType::ForceVolumetric);
    }));
    BakeExtractResult result;
    REQUIRE(fixture.Extract(result).IsOk());
    CHECK(result.status == BakeExtractStatus::Ok);
    CHECK(result.diagnostics.IsEmpty());
    CHECK(result.scene.allocations.Size() == CornellInstances - 1);
    const BakeInstance* floor = FindInstance(result, fixture.PartKey(CornellPart::Floor));
    REQUIRE(floor != nullptr);
    CHECK((floor->allocation == BakeNoAllocation && floor->lightmapResolution == 0));
    CHECK(HasFlag(*floor, BakeInstanceFlags::ForceVolumetric));
}

// 14.8.7절 라이트맵 UV 진단: UV 채널이 없는 메시는 컴포넌트마다 IGN002 detail 2(할당 없음), 겹친
// 라이트맵 UV는 (메시, LOD)마다 IGN003 하나, UV가 없어 생성에 실패한 채널(모두 0)은 (메시, LOD)마다
// IGN002 detail 3 하나(할당은 그대로), 좌표 번호 3인 UV 1채널 메시는 IGN031 detail 1과 채널
// 0 굽기다.
TEST(BakeSceneExtract_LightmapUvDiagnostics) {
    {
        Fixture fixture;
        REQUIRE(fixture.ready);
        BakeTestMeshSpec spec;
        spec.uvs = BakeTestUvs::None;
        spec.generateLightmapUvs = false;
        spec.lightMapCoordinateIndex = 0;
        auto made = MakeBakeTestMesh(fixture.set, Seed, spec);
        REQUIRE(static_cast<bool>(made));
        fixture.mesh = made.Value();
        REQUIRE(fixture.BuildIn(fixture.scene, CornellBoxOptions{}));
        BakeExtractResult result;
        REQUIRE(fixture.Extract(result).IsOk());
        PrintDiagnostics(result);
        CHECK(CountCode(result, IgnisDiagnosticCode::LightmapUvMissing) == CornellInstances);
        const BakeDiagnostic* missing = FindCode(result, IgnisDiagnosticCode::LightmapUvMissing);
        REQUIRE(missing != nullptr);
        CHECK(missing->detail == 2);
        CHECK(result.scene.instances.Size() == CornellInstances);
        CHECK(result.scene.allocations.IsEmpty());
        for (const BakeInstance& instance : result.scene.instances) {
            CHECK(instance.lightmapResolution == 0);
        }
    }

    {
        Fixture fixture;
        REQUIRE(fixture.ready);
        BakeTestMeshSpec spec;
        spec.generateLightmapUvs = false;
        spec.lightMapCoordinateIndex = 0;
        auto made = MakeBakeTestMesh(fixture.set, Seed, spec);
        REQUIRE(static_cast<bool>(made));
        fixture.mesh = made.Value();
        REQUIRE(fixture.BuildIn(fixture.scene, CornellBoxOptions{}));
        BakeExtractResult result;
        REQUIRE(fixture.Extract(result).IsOk());
        PrintDiagnostics(result);
        CHECK(result.status == BakeExtractStatus::Ok);
        CHECK(CountCode(result, IgnisDiagnosticCode::LightmapUvOverlap) == 1);
        CHECK(result.scene.allocations.Size() == CornellInstances);
    }

    {
        Fixture fixture;
        REQUIRE(fixture.ready);
        BakeTestMeshSpec spec;
        spec.uvs = BakeTestUvs::None;
        spec.generateLightmapUvs = true;
        spec.lightMapCoordinateIndex = 1;
        auto made = MakeBakeTestMesh(fixture.set, Seed, spec);
        REQUIRE(static_cast<bool>(made));
        fixture.mesh = made.Value();
        CornellBoxOptions options;
        options.guidSeed = Seed;
        REQUIRE(fixture.BuildIn(fixture.scene, options));
        BakeExtractResult result;
        REQUIRE(fixture.Extract(result).IsOk());
        PrintDiagnostics(result);
        CHECK(result.status == BakeExtractStatus::Ok);
        CHECK(CountCode(result, IgnisDiagnosticCode::LightmapUvMissing) == 1);
        CHECK(CountCode(result, IgnisDiagnosticCode::LightmapUvOverlap) == 0);
        const BakeDiagnostic* empty = FindCode(result, IgnisDiagnosticCode::LightmapUvMissing);
        REQUIRE(empty != nullptr);
        CHECK(empty->detail == 3);
        CHECK(result.scene.allocations.Size() == CornellInstances);

        // 메시마다 한 번이라 어느 컴포넌트를 가리키는지는 만든 순서와 무관해야 한다.
        TestWorld reversed(fixture.env, 2);
        REQUIRE(reversed.Ready());
        options.reverseOrder = true;
        REQUIRE(fixture.BuildIn(reversed, options));
        BakeExtractResult other;
        REQUIRE(fixture.ExtractIn(reversed, other).IsOk());
        const BakeDiagnostic* again = FindCode(other, IgnisDiagnosticCode::LightmapUvMissing);
        REQUIRE(again != nullptr);
        CHECK(again->objectKey == empty->objectKey);
    }

    Fixture fixture;
    REQUIRE(fixture.ready);
    BakeTestMeshSpec spec;
    spec.generateLightmapUvs = false;
    spec.lightMapCoordinateIndex = 3;
    auto made = MakeBakeTestMesh(fixture.set, Seed, spec);
    REQUIRE(static_cast<bool>(made));
    fixture.mesh = made.Value();
    REQUIRE(fixture.BuildIn(fixture.scene, CornellBoxOptions{}));
    BakeExtractResult result;
    REQUIRE(fixture.Extract(result).IsOk());
    PrintDiagnostics(result);
    const BakeDiagnostic* adjusted = FindCode(result, IgnisDiagnosticCode::LightmapSettingAdjusted);
    REQUIRE(adjusted != nullptr);
    CHECK(adjusted->detail == 1);
    CHECK(CountCode(result, IgnisDiagnosticCode::LightmapSettingAdjusted) == 1);
    REQUIRE(result.scene.allocations.Size() == CornellInstances);
    for (const BakeAllocation& allocation : result.scene.allocations) {
        CHECK(allocation.lightmapUvChannel == 0);
    }
}

// 14.8.7절 설정·장면 진단: 중요도 볼륨 없음 IGN006, 설정 범위 밖 IGN026(Blocked),
// forceNoPrecomputedLighting은 Disabled·IGN027, forceVolumeLightmapsOnly는 할당 0·ForceVolumetric.
TEST(BakeSceneExtract_SettingDiagnostics) {
    {
        Fixture fixture;
        REQUIRE(fixture.ready);
        CornellBoxOptions options;
        options.importanceVolume = false;
        REQUIRE(fixture.Build(options));
        BakeExtractResult result;
        REQUIRE(fixture.Extract(result).IsOk());
        CHECK(result.status == BakeExtractStatus::Ok);
        REQUIRE(result.diagnostics.Size() == 1);
        CHECK(result.diagnostics[0].code == IgnisDiagnosticCode::ImportanceVolumeMissing);
        CHECK(result.scene.importanceVolumes.IsEmpty());
    }

    {
        Fixture fixture;
        REQUIRE(fixture.ready);
        REQUIRE(fixture.Build());
        REQUIRE(fixture.EditSettings([](WorldSettings& settings) noexcept {
            settings.lightBakeSettings.packedLightAndShadowMapTextureSize = BadTextureSize;
        }));
        BakeExtractResult result;
        REQUIRE(fixture.Extract(result).IsOk());
        CHECK(result.status == BakeExtractStatus::Blocked);
        REQUIRE(result.diagnostics.Size() == 1);
        const BakeDiagnostic& diagnostic = result.diagnostics[0];
        CHECK(diagnostic.code == IgnisDiagnosticCode::SettingOutOfRange);
        CHECK(diagnostic.severity == IgnisDiagnosticSeverity::Error);
        CHECK(diagnostic.detail ==
              static_cast<uint64>(LightBakeWorldSettingsField::PackedLightAndShadowMapTextureSize));
        CHECK(diagnostic.objectKey == fixture.KeyOf(fixture.GetWorld().WorldSettingsActor()));
    }

    {
        Fixture fixture;
        REQUIRE(fixture.ready);
        REQUIRE(fixture.Build());
        REQUIRE(fixture.EditSettings(
            [](WorldSettings& settings) noexcept { settings.forceNoPrecomputedLighting = true; }));
        const usize opened = fixture.set.Count();
        BakeExtractResult result;
        REQUIRE(fixture.Extract(result).IsOk());
        CHECK(result.status == BakeExtractStatus::Disabled);
        REQUIRE(result.diagnostics.Size() == 1);
        CHECK(result.diagnostics[0].code == IgnisDiagnosticCode::PrecomputedLightingDisabled);
        CHECK(result.diagnostics[0].severity == IgnisDiagnosticSeverity::Info);
        CHECK(result.scene.instances.IsEmpty());
        CHECK(result.scene.lights.IsEmpty());
        // 메시를 열지 않았다(집합의 패키지 수가 그대로).
        CHECK(fixture.set.Count() == opened);
    }

    Fixture fixture;
    REQUIRE(fixture.ready);
    REQUIRE(fixture.Build());
    REQUIRE(fixture.EditSettings(
        [](WorldSettings& settings) noexcept { settings.forceVolumeLightmapsOnly = true; }));
    BakeExtractResult result;
    REQUIRE(fixture.Extract(result).IsOk());
    CHECK(result.status == BakeExtractStatus::Ok);
    CHECK(result.scene.settings.forceVolumeLightmapsOnly);
    CHECK(result.scene.allocations.IsEmpty());
    REQUIRE(result.scene.instances.Size() == CornellInstances);
    for (const BakeInstance& instance : result.scene.instances) {
        CHECK(HasFlag(instance, BakeInstanceFlags::ForceVolumetric));
        CHECK(instance.lightmapResolution == 0);
    }
}

// 14.8.7절 하늘 진단: cubemap 없는 SpecifiedCubemap
// IGN030 detail 1(Blocked), 하늘 둘은 키가 큰 쪽에 IGN029.
TEST(BakeSceneExtract_SkyDiagnostics) {
    {
        Fixture fixture;
        REQUIRE(fixture.ready);
        CornellBoxOptions options;
        options.skyLight = true;
        REQUIRE(fixture.Build(options));
        REQUIRE(
            fixture.Edit<SkyLightComponent>(fixture.box.sky, [](SkyLightComponent& sky) noexcept {
                return sky.SetSourceType(SkyLightSourceType::SpecifiedCubemap);
            }));
        BakeExtractResult result;
        REQUIRE(fixture.Extract(result).IsOk());
        PrintDiagnostics(result);
        CHECK(result.status == BakeExtractStatus::Blocked);
        const BakeDiagnostic* diagnostic =
            FindCode(result, IgnisDiagnosticCode::ReferencedTextureMissing);
        REQUIRE(diagnostic != nullptr);
        CHECK(diagnostic->detail == 1);
        CHECK(diagnostic->severity == IgnisDiagnosticSeverity::Error);
        CHECK(diagnostic->objectKey == fixture.KeyOf(fixture.box.sky));
    }

    Fixture fixture;
    REQUIRE(fixture.ready);
    CornellBoxOptions options;
    options.skyLight = true;
    REQUIRE(fixture.Build(options));
    const ObjectHandle first = fixture.box.sky;
    CornellBoxScene secondScene;
    options.guidSeed = OtherSeed;
    REQUIRE(
        ignis_test::detail::SpawnSky(fixture.GetWorld(), fixture.scene.level, options, secondScene)
            .IsOk());
    BakeExtractResult result;
    REQUIRE(fixture.Extract(result).IsOk());
    const BakeDiagnostic* multiple = FindCode(result, IgnisDiagnosticCode::MultipleSkyLights);
    REQUIRE(multiple != nullptr);
    CHECK(CountCode(result, IgnisDiagnosticCode::MultipleSkyLights) == 1);
    const LightBakeKey firstKey = fixture.KeyOf(first);
    const LightBakeKey secondKey = fixture.KeyOf(secondScene.sky);
    const LightBakeKey larger = LightBakeKeyLess(firstKey, secondKey) ? secondKey : firstKey;
    CHECK(multiple->objectKey == larger);
}

// 14.8.7절 볼륨·광원 진단: 부모가 형상이 아닌 볼륨 역할은 IGN028 detail 1, 광원 함수는 IGN011.
TEST(BakeSceneExtract_VolumeAndLightFunctionDiagnostics) {
    Fixture fixture;
    REQUIRE(fixture.ready);
    REQUIRE(fixture.Build());
    World& world = fixture.GetWorld();
    SpawnParams params;
    params.level = fixture.scene.level;
    auto actor = world.SpawnActor<Actor>(params);
    REQUIRE(static_cast<bool>(actor));
    auto role = world.AddComponent<LightBakeImportanceVolumeComponent>(actor.Value());
    REQUIRE(static_cast<bool>(role));

    SoftObjectRef<Object> function(fixture.env.allocator);
    REQUIRE(function.TryAssign(Materials.white, "").IsOk());
    REQUIRE(fixture.Edit<LightComponent>(fixture.box.light, [&](LightComponent& light) noexcept {
        return light.SetLightFunctionMaterial(function);
    }));
    BakeExtractResult result;
    REQUIRE(fixture.Extract(result).IsOk());
    PrintDiagnostics(result);
    const BakeDiagnostic* shape = FindCode(result, IgnisDiagnosticCode::VolumeShapeMissing);
    REQUIRE(shape != nullptr);
    CHECK(shape->detail == 1);
    CHECK(shape->objectKey == fixture.KeyOf(role.Value()));
    const BakeDiagnostic* ignored = FindCode(result, IgnisDiagnosticCode::LightFunctionIgnored);
    REQUIRE(ignored != nullptr);
    CHECK(ignored->objectKey == fixture.KeyOf(fixture.box.light));
    // 광원은 함수 없이 굽는다.
    CHECK(result.scene.lights.Size() == 1);
    CHECK(result.scene.importanceVolumes.Size() == 1);
}

// 14.8.7절 메시 원본: 색인에 없는 메시 id는 IGN032 detail 1(Blocked, 그 인스턴스 없음), 원본 LOD가
// 모두 빈 메시는 IGN032 detail 2다. LOD가 하나도 없는 메시는 진단 없이 빠진다. packages null은
// InvalidArgument다.
TEST(BakeSceneExtract_MeshSourceDiagnostics) {
    {
        Fixture fixture;
        REQUIRE(fixture.ready);
        REQUIRE(fixture.Build());
        SoftObjectRef<StaticMesh> missing(fixture.env.allocator);
        REQUIRE(missing.TryAssign(MissingMesh, "").IsOk());
        REQUIRE(fixture.EditPart(CornellPart::Floor, [&](StaticMeshComponent& component) noexcept {
            return component.SetStaticMesh(missing);
        }));
        BakeExtractResult result;
        REQUIRE(fixture.Extract(result).IsOk());
        PrintDiagnostics(result);
        CHECK(result.status == BakeExtractStatus::Blocked);
        const BakeDiagnostic* unavailable =
            FindCode(result, IgnisDiagnosticCode::MeshSourceUnavailable);
        REQUIRE(unavailable != nullptr);
        CHECK(unavailable->detail == 1);
        CHECK(unavailable->objectKey == fixture.PartKey(CornellPart::Floor));
        CHECK(FindInstance(result, fixture.PartKey(CornellPart::Floor)) == nullptr);
        CHECK(result.scene.instances.Size() == CornellInstances - 1);
    }

    {
        Fixture fixture;
        REQUIRE(fixture.ready);
        BakeTestMeshSpec spec;
        spec.emptySources = true;
        auto made = MakeBakeTestMesh(fixture.set, Seed, spec);
        REQUIRE(static_cast<bool>(made));
        fixture.mesh = made.Value();
        REQUIRE(fixture.BuildIn(fixture.scene, CornellBoxOptions{}));
        BakeExtractResult result;
        REQUIRE(fixture.Extract(result).IsOk());
        PrintDiagnostics(result);
        CHECK(result.status == BakeExtractStatus::Blocked);
        CHECK(CountCode(result, IgnisDiagnosticCode::MeshSourceUnavailable) == 1);
        const BakeDiagnostic* unavailable =
            FindCode(result, IgnisDiagnosticCode::MeshSourceUnavailable);
        REQUIRE(unavailable != nullptr);
        CHECK(unavailable->detail == 2);
        CHECK(result.scene.instances.IsEmpty());
    }

    {
        Fixture fixture;
        REQUIRE(fixture.ready);
        BakeTestMeshSpec spec;
        spec.sourceLods = 0;
        auto made = MakeBakeTestMesh(fixture.set, Seed, spec);
        REQUIRE(static_cast<bool>(made));
        fixture.mesh = made.Value();
        REQUIRE(fixture.BuildIn(fixture.scene, CornellBoxOptions{}));
        BakeExtractResult result;
        REQUIRE(fixture.Extract(result).IsOk());
        PrintDiagnostics(result);
        CHECK(result.status != BakeExtractStatus::Blocked);
        CHECK(CountCode(result, IgnisDiagnosticCode::MeshSourceUnavailable) == 0);
        CHECK(result.scene.instances.IsEmpty());
    }

    Fixture fixture;
    REQUIRE(fixture.ready);
    REQUIRE(fixture.Build());
    BakeExtractOptions options;
    BakeExtractResult result;
    auto extracted = ExtractBakeScene(fixture.GetWorld(), options, result);
    REQUIRE(!extracted);
    CHECK(extracted.Error() == ErrorCode::InvalidArgument);
    CHECK(result.scene.instances.IsEmpty());
}

// 14.8.7절: Blocked일 때 진단이 여럿(IGN004·IGN026·IGN030)이면 모두 나온다.
TEST(BakeSceneExtract_BlockedKeepsAllErrors) {
    Fixture fixture;
    REQUIRE(fixture.ready);
    CornellBoxOptions options;
    options.skyLight = true;
    REQUIRE(fixture.Build(options));
    REQUIRE(fixture.OverrideResolution(CornellPart::Floor, HugeResolution));
    REQUIRE(fixture.EditSettings([](WorldSettings& settings) noexcept {
        settings.lightBakeSettings.packedLightAndShadowMapTextureSize = BadTextureSize;
    }));
    REQUIRE(fixture.Edit<SkyLightComponent>(fixture.box.sky, [](SkyLightComponent& sky) noexcept {
        return sky.SetSourceType(SkyLightSourceType::SpecifiedCubemap);
    }));
    BakeExtractResult result;
    REQUIRE(fixture.Extract(result).IsOk());
    PrintDiagnostics(result);
    CHECK(result.status == BakeExtractStatus::Blocked);
    CHECK(CountCode(result, IgnisDiagnosticCode::LightmapResolutionOutOfRange) == 1);
    CHECK(CountCode(result, IgnisDiagnosticCode::SettingOutOfRange) == 1);
    CHECK(CountCode(result, IgnisDiagnosticCode::ReferencedTextureMissing) == 1);

    // 진단은 (code, object 유무, 키, detail) 순이다.
    for (usize index = 1; index < result.diagnostics.Size(); ++index) {
        CHECK(static_cast<uint16>(result.diagnostics[index - 1].code) <=
              static_cast<uint16>(result.diagnostics[index].code));
    }
}

// 14.8.7절 LOD: 원본 LOD 둘인 메시는 LOD마다 인스턴스·할당(64 → 32)이고, 축소 LOD만 둔 메시는
// LOD 0 인스턴스만이다.
TEST(BakeSceneExtract_LodInstances) {
    {
        Fixture fixture;
        REQUIRE(fixture.ready);
        BakeTestMeshSpec spec;
        spec.sourceLods = 2;
        auto made = MakeBakeTestMesh(fixture.set, Seed, spec);
        REQUIRE(static_cast<bool>(made));
        fixture.mesh = made.Value();
        REQUIRE(fixture.BuildIn(fixture.scene, CornellBoxOptions{}));
        BakeExtractResult result;
        REQUIRE(fixture.Extract(result).IsOk());
        PrintDiagnostics(result);
        CHECK(result.scene.meshes.Size() == 2);
        CHECK(result.scene.instances.Size() == CornellInstances * 2);
        CHECK(result.scene.allocations.Size() == CornellInstances * 2);
        // LOD가 달라도 컴포넌트는 하나이므로 객체 참조를 함께 쓴다.
        CHECK(result.bakedObjects.Size() == CornellInstances);
        // 메시도 LOD와 관계없이 하나다.
        REQUIRE(result.lightmapMeshes.Size() == 1);
        CHECK((result.lightmapMeshes[0].mesh == result.scene.meshes[0].asset &&
               !(result.lightmapMeshes[0].uvKey == ContentHash{})));
        REQUIRE(result.allocationObjects.Size() == CornellInstances * 2);
        for (usize a = 0; a < result.scene.allocations.Size(); ++a) {
            for (usize b = 0; b < a; ++b) {
                const BakeInstance& left =
                    result.scene.instances[result.scene.allocations[a].instance];
                const BakeInstance& right =
                    result.scene.instances[result.scene.allocations[b].instance];
                CHECK((left.key == right.key) ==
                      (result.allocationObjects[a] == result.allocationObjects[b]));
            }
        }

        const LightBakeKey key = fixture.PartKey(CornellPart::ShortBlock);
        const BakeInstance* lod0 = FindInstance(result, key, 0);
        const BakeInstance* lod1 = FindInstance(result, key, 1);
        REQUIRE(lod0 != nullptr);
        REQUIRE(lod1 != nullptr);
        CHECK(ResolutionOf(result, *lod0) == static_cast<uint32>(CornellBlockResolution));
        CHECK(ResolutionOf(result, *lod1) == static_cast<uint32>(CornellBlockResolution / 2));
        CHECK(lod0->mesh != lod1->mesh);
    }

    Fixture fixture;
    REQUIRE(fixture.ready);
    BakeTestMeshSpec spec;
    spec.reducedLods = 1;
    auto made = MakeBakeTestMesh(fixture.set, Seed, spec);
    REQUIRE(static_cast<bool>(made));
    fixture.mesh = made.Value();
    REQUIRE(fixture.BuildIn(fixture.scene, CornellBoxOptions{}));
    BakeExtractResult result;
    REQUIRE(fixture.Extract(result).IsOk());
    CHECK(result.scene.meshes.Size() == 1);
    CHECK(result.scene.instances.Size() == CornellInstances);
    CHECK(InstanceCount(result, fixture.PartKey(CornellPart::Floor)) == 1);
    CHECK(CountCode(result, IgnisDiagnosticCode::LodLightmapUvMismatch) == 0);
}

// 14.8.4절 5항: 크게 줄인 LOD의 라이트맵 UV가 LOD 0과 2 texel 넘게 어긋나면 메시·LOD마다 한 번
// 알린다. 굽기는 그대로 LOD 0만 한다.
TEST(BakeSceneExtract_ReducedLodUvMismatch) {
    Fixture fixture;
    REQUIRE(fixture.ready);
    BakeTestMeshSpec spec;
    spec.uvs = BakeTestUvs::Sphere;
    spec.reducedLods = 1;
    spec.reducedPercent = 0.05f;
    spec.lightMapResolution = StaticMeshComponent::MaxOverriddenLightMapRes;
    auto made = MakeBakeTestMesh(fixture.set, Seed, spec);
    REQUIRE(static_cast<bool>(made));
    fixture.mesh = made.Value();
    REQUIRE(fixture.BuildIn(fixture.scene, CornellBoxOptions{}));
    BakeExtractResult result;
    REQUIRE(fixture.Extract(result).IsOk());
    CHECK(result.scene.meshes.Size() == 1);
    CHECK(result.scene.instances.Size() == CornellInstances);
    REQUIRE(CountCode(result, IgnisDiagnosticCode::LodLightmapUvMismatch) == 1);
    for (const auto& diagnostic : result.diagnostics) {
        if (diagnostic.code == IgnisDiagnosticCode::LodLightmapUvMismatch) {
            CHECK(diagnostic.severity == IgnisDiagnosticSeverity::Warning);
            CHECK(diagnostic.detail == 1);
        }
    }
}

// 14.8.7절 부분 굽기: buildLevels = 주 Level이면 다른 Level 메시는 OccluderOnly·할당 없음이고 그
// Level 광원은 들어간다.
TEST(BakeSceneExtract_PartialBuild) {
    Fixture fixture;
    REQUIRE(fixture.ready);
    REQUIRE(fixture.Build());
    World& world = fixture.GetWorld();
    auto other = world.CreateLevel("Other");
    REQUIRE(static_cast<bool>(other));
    CornellBoxOptions options;
    options.light = BakeLightType::Point;
    options.guidSeed = OtherSeed;
    CornellBoxScene extra;
    REQUIRE(ignis_test::detail::SpawnPart(world, other.Value(), fixture.mesh, Materials, options,
                                          CornellPart::Divider, extra)
                .IsOk());
    REQUIRE(ignis_test::detail::SpawnLight(world, other.Value(), options, extra).IsOk());

    const ObjectHandle levels[] = {fixture.scene.level};
    BakeExtractResult result;
    REQUIRE(fixture.Extract(result, levels).IsOk());
    PrintDiagnostics(result);
    CHECK(result.scene.instances.Size() == CornellInstances + 1);
    CHECK(result.scene.allocations.Size() == CornellInstances);
    const BakeInstance* occluder =
        FindInstance(result, fixture.KeyOf(extra.meshes[static_cast<usize>(CornellPart::Divider)]));
    REQUIRE(occluder != nullptr);
    CHECK(HasFlag(*occluder, BakeInstanceFlags::OccluderOnly));
    CHECK(occluder->allocation == BakeNoAllocation);
    CHECK(result.scene.lights.Size() == 2);
    CHECK(result.lightLevels.Size() == 2);

    // 볼륨 라이트맵의 벽돌을 정하는 값은 굽기 집합과 관계없이 같다. 받을 수 있는 해상도만 있고
    // 할당이 없다.
    BakeExtractResult whole;
    REQUIRE(fixture.Extract(whole).IsOk());
    REQUIRE(whole.scene.instances.Size() == result.scene.instances.Size());
    for (usize index = 0; index < whole.scene.instances.Size(); ++index) {
        const BakeInstance& instance = whole.scene.instances[index];
        CHECK((instance.lightmapResolution > 0 && instance.allocation != BakeNoAllocation));
        CHECK(result.scene.instances[index].lightmapResolution == instance.lightmapResolution);
        CHECK(result.scene.instances[index].level == instance.level);
    }

    CHECK(whole.levels == result.levels);
    // 굽기 집합 밖의 인스턴스도 받을 수 없으면 0이다.
    const ObjectHandle outside = extra.meshes[static_cast<usize>(CornellPart::Divider)];
    const auto setType = [&](LightmapType type) noexcept {
        return fixture.Edit<StaticMeshComponent>(
            outside,
            [&](StaticMeshComponent& component) noexcept { component.SetLightmapType(type); });
    };
    REQUIRE(setType(LightmapType::ForceVolumetric));
    BakeExtractResult volumetric;
    REQUIRE(fixture.Extract(volumetric, levels).IsOk());
    const BakeInstance* divider = FindInstance(volumetric, fixture.KeyOf(outside));
    REQUIRE(divider != nullptr);
    CHECK(divider->lightmapResolution == 0);
    REQUIRE(setType(LightmapType::Default));

    // 다른 Level만 골라도 같다.
    const ObjectHandle others[] = {other.Value()};
    BakeExtractResult rest;
    REQUIRE(fixture.Extract(rest, others).IsOk());
    REQUIRE(rest.scene.instances.Size() == whole.scene.instances.Size());
    for (usize index = 0; index < whole.scene.instances.Size(); ++index) {
        CHECK(rest.scene.instances[index].lightmapResolution ==
              whole.scene.instances[index].lightmapResolution);
    }
}

// 인스턴스마다 주인을 적는다(14.17.3절): 저장 Actor는 World 안 Entity Guid, 배치로 펼친 Actor는
// 배치의 Guid다. 레벨 인스턴스 안에서는 둘 다 그 인스턴스의 Guid로 감싼 값이다.
TEST(BakeSceneExtract_InstanceOwners) {
    constexpr AssetId InnerAsset{Guid{0x494e4e4552ull, 1}};
    static constexpr Guid PlacedInstance{0x504c4143ull, 7};
    constexpr Guid LevelInstance{0x4c564c49ull, 3};
    struct Hook {
        static LevelPlacementMember Of(World&, ObjectHandle actor, void* user) noexcept {
            const Hook& hook = *static_cast<const Hook*>(user);
            LevelPlacementMember member;
            if (actor == hook.outer || actor == hook.inner) {
                member.instance = PlacedInstance;
            }

            return member;
        }

        static Result<uint32> Spawn(World&, ObjectHandle, Span<const uint32>, void*) noexcept {
            return Result<uint32>::Success(0);
        }

        ObjectHandle outer;
        ObjectHandle inner;
    };

    Hook hook;
    Fixture fixture;
    REQUIRE(fixture.ready);
    REQUIRE(fixture.Build());
    World& world = fixture.GetWorld();
    const CornellBoxScene main = fixture.box;
    TestWorld author(fixture.env, 2);
    REQUIRE(author.Ready());
    CornellBoxOptions options;
    options.guidSeed = OtherSeed;
    options.importanceVolume = false;
    REQUIRE(fixture.BuildIn(author, options));
    const Guid innerFloor =
        author.world->GetEntityId(fixture.box.actors[static_cast<usize>(CornellPart::Floor)]);
    const Guid innerCeiling =
        author.world->GetEntityId(fixture.box.actors[static_cast<usize>(CornellPart::Ceiling)]);
    REQUIRE(!AdoptCopy(fixture.env, author, world, InnerAsset, LevelInstance, false).IsNull());
    const auto wrap = [&](const Guid& local) noexcept {
        return DeriveGuid(World::LevelInstanceEntityDomain, LevelInstance, local);
    };
    hook.outer = main.actors[static_cast<usize>(CornellPart::Floor)];
    hook.inner = world.FindActorByEntityId(wrap(innerFloor));
    REQUIRE(!hook.inner.IsNull());
    LevelPlacementHooks table;
    table.spawn = &Hook::Spawn;
    table.memberOf = &Hook::Of;
    table.user = &hook;
    // 원소의 형은 이 시험에 뜻이 없다.
    REQUIRE(world.BindLevelPlacementHooks(GeneratedType<WorldStreamingSettings>::Id(), table));

    BakeExtractResult result;
    REQUIRE(fixture.Extract(result).IsOk());
    REQUIRE(result.instanceOwners.Size() == result.scene.instances.Size());
    CHECK(result.allocationGroups.IsEmpty());
    const auto ownerOf = [&](const LightBakeKey& key) noexcept {
        const BakeInstance* found = FindInstance(result, key);
        CHECK(found != nullptr);
        return found == nullptr
                   ? BakeInstanceOwner{}
                   : result
                         .instanceOwners[static_cast<usize>(found - result.scene.instances.Data())];
    };
    for (usize part = 0; part < CornellInstances; ++part) {
        const bool isFloor = part == static_cast<usize>(CornellPart::Floor);
        const BakeInstanceOwner expected{
            isFloor ? PlacedInstance : world.GetEntityId(main.actors[part]), isFloor};
        CHECK(ownerOf(fixture.KeyOf(main.meshes[part])) == expected);
    }

    uint32 placed = 0;
    uint32 ceilings = 0;
    for (usize index = 0; index < result.instanceOwners.Size(); ++index) {
        const BakeInstanceOwner& owner = result.instanceOwners[index];
        if (result.instanceLevels[index].levelInstance == LevelInstance) {
            placed += owner == BakeInstanceOwner{wrap(PlacedInstance), true} ? 1 : 0;
            ceilings += owner == BakeInstanceOwner{wrap(innerCeiling), false} ? 1 : 0;
        }
    }

    CHECK((placed == 1 && ceilings == 1));
    REQUIRE(world.UnbindLevelPlacementHooks(GeneratedType<WorldStreamingSettings>::Id()));
}

// 게임에서 따로 읽는 레벨 인스턴스의 결과에는 주인이 없다. 그 안에 든 인스턴스도 같고, 셀에 나뉘어
// 드는 인스턴스는 주인이 있다.
TEST(BakeSceneExtract_StandaloneInstancesHaveNoOwner) {
    constexpr AssetId InnerAsset{Guid{0x494e4e4552ull, 1}};
    enum class Placing : uint8 {
        Embedded,
        Standalone,
        ExpandedByPlacement
    };

    struct Hook {
        static LevelPlacementMember Of(World&, ObjectHandle actor, void* user) noexcept {
            LevelPlacementMember member;
            if (actor == *static_cast<const ObjectHandle*>(user)) {
                member.instance = Guid{0x504c4143ull, 7};
            }

            return member;
        }

        static Result<uint32> Spawn(World&, ObjectHandle, Span<const uint32>, void*) noexcept {
            return Result<uint32>::Success(0);
        }
    };

    for (const Placing placing :
         {Placing::Embedded, Placing::Standalone, Placing::ExpandedByPlacement}) {
        const bool isStandalone = placing != Placing::Embedded;
        Fixture fixture;
        REQUIRE(fixture.ready);
        REQUIRE(RegisterLevelAssetsTypes(fixture.env.modules).IsOk());
        REQUIRE(fixture.Build());
        World& world = fixture.GetWorld();
        SpawnParams params;
        params.level = fixture.scene.level;
        auto placed = world.SpawnActor<LevelInstanceActor>(params);
        REQUIRE(placed);
        REQUIRE(
            world.With<LevelInstanceActor>(placed.Value(), [&](LevelInstanceActor& actor) noexcept {
                actor.runtimeBehavior = placing == Placing::Standalone
                                            ? LevelInstanceRuntimeBehavior::Standalone
                                            : LevelInstanceRuntimeBehavior::Embedded;
            }));

        ObjectHandle expanded = placed.Value();
        LevelPlacementHooks table;
        table.spawn = &Hook::Spawn;
        table.memberOf = &Hook::Of;
        table.user = &expanded;
        if (placing == Placing::ExpandedByPlacement) {
            // 원소의 형은 이 시험에 뜻이 없다.
            REQUIRE(
                world.BindLevelPlacementHooks(GeneratedType<WorldStreamingSettings>::Id(), table));
        }

        // 안쪽 레벨에는 셀에 나뉘어 드는 인스턴스가 하나 더 있다.
        TestWorld author(fixture.env, 2);
        REQUIRE(author.Ready());
        CornellBoxOptions options;
        options.guidSeed = OtherSeed;
        options.importanceVolume = false;
        REQUIRE(fixture.BuildIn(author, options));
        params.level = author.level;
        auto nested = author.world->SpawnActor<LevelInstanceActor>(params);
        REQUIRE(nested);
        const Guid outer =
            LevelInstanceSubsystem::DeriveLevelInstanceGuid(world.GetEntityId(placed.Value()));
        const Guid inner = LevelInstanceSubsystem::DeriveLevelInstanceGuid(DeriveGuid(
            World::LevelInstanceEntityDomain, outer, author.world->GetEntityId(nested.Value())));
        for (const Guid& instance : {outer, inner}) {
            REQUIRE(!AdoptCopy(fixture.env, author, world, InnerAsset, instance, false).IsNull());
        }

        BakeExtractResult result;
        REQUIRE(fixture.Extract(result).IsOk());
        REQUIRE(result.instanceOwners.Size() == result.scene.instances.Size());
        uint32 insideCount = 0;
        for (usize index = 0; index < result.instanceOwners.Size(); ++index) {
            const Guid& instance = result.instanceLevels[index].levelInstance;
            const bool isInside = instance == outer || instance == inner;
            insideCount += isInside ? 1 : 0;
            CHECK((result.instanceOwners[index] == BakeInstanceOwner{}) ==
                  (isInside && isStandalone));
        }

        CHECK(insideCount == 2 * CornellInstances);
        if (placing == Placing::ExpandedByPlacement) {
            REQUIRE(world.UnbindLevelPlacementHooks(GeneratedType<WorldStreamingSettings>::Id()));
        }
    }
}

#if ROCKS_WITH_EDITOR_DATA
// 끌어 놓기의 미리보기 Actor는 굽지 않는다(RocksStrata 42.10절 6). 같은 Actor를 미리보기가 아니게
// 놓으면 하나 는다.
TEST(BakeSceneExtract_SkipsEditorPreview) {
    for (const bool preview : {true, false}) {
        Fixture fixture;
        REQUIRE(fixture.ready);
        REQUIRE(fixture.Build());
        SpawnParams params = SpawnParams::At(
            Transform(Quatd::Identity(), Vec3d(0.0, 0.0, 0.0), Vec3d(50.0, 50.0, 50.0)),
            fixture.scene.level);
        params.editorPreview = preview;
        auto actor = fixture.GetWorld().SpawnActor<StaticMeshActor>(params);
        REQUIRE(actor);
        auto component = fixture.GetWorld().With<StaticMeshActor>(
            actor.Value(),
            [](StaticMeshActor& value) noexcept { return value.StaticMeshComponentHandle(); });
        REQUIRE(component);
        SoftObjectRef<StaticMesh> mesh(fixture.env.allocator);
        REQUIRE(mesh.TryAssign(fixture.mesh, ""));
        REQUIRE(fixture.Edit<StaticMeshComponent>(component.Value(),
                                                  [&](StaticMeshComponent& value) noexcept {
                                                      value.SetMobility(ComponentMobility::Static);
                                                      return value.SetStaticMesh(mesh);
                                                  }));
        BakeExtractResult result;
        REQUIRE(fixture.Extract(result));
        CHECK(result.scene.instances.Size() == CornellInstances + (preview ? 0u : 1u));
    }
}
#endif

// 14.8.7절 변환·UV: 거울 변환(축척 −1) 인스턴스는 NegativeDeterminant이고, useFullPrecisionUVs가
// 거짓(기본)이면 담긴 라이트맵 UV가 half로 나타낼 수 있는 값이다.
TEST(BakeSceneExtract_MirroredAndHalfUvs) {
    Fixture fixture;
    REQUIRE(fixture.ready);
    REQUIRE(fixture.Build());
    World& world = fixture.GetWorld();
    SpawnParams params = SpawnParams::At(
        Transform(Quatd::Identity(), Vec3d(0.0, 0.0, 0.0), Vec3d(-50.0, 50.0, 50.0)),
        fixture.scene.level);
    params.entityGuid = Guid{0x4d4952524f520000ull, Seed};
    auto actor = world.SpawnActor<StaticMeshActor>(params);
    REQUIRE(static_cast<bool>(actor));
    auto component =
        world.With<StaticMeshActor>(actor.Value(), [](StaticMeshActor& value) noexcept {
            return value.StaticMeshComponentHandle();
        });
    REQUIRE(static_cast<bool>(component));
    SoftObjectRef<StaticMesh> meshRef(fixture.env.allocator);
    REQUIRE(meshRef.TryAssign(fixture.mesh, "").IsOk());
    REQUIRE(fixture.Edit<StaticMeshComponent>(component.Value(),
                                              [&](StaticMeshComponent& value) noexcept {
                                                  value.SetMobility(ComponentMobility::Static);
                                                  return value.SetStaticMesh(meshRef);
                                              }));

    BakeExtractResult result;
    REQUIRE(fixture.Extract(result).IsOk());
    const BakeInstance* mirrored = FindInstance(result, fixture.KeyOf(component.Value()));
    REQUIRE(mirrored != nullptr);
    CHECK(HasFlag(*mirrored, BakeInstanceFlags::NegativeDeterminant));
    const BakeInstance* floor = FindInstance(result, fixture.PartKey(CornellPart::Floor));
    REQUIRE(floor != nullptr);
    CHECK(!HasFlag(*floor, BakeInstanceFlags::NegativeDeterminant));

    REQUIRE(result.scene.meshes.Size() == 1);
    const Array<Vec2>& uvs = result.scene.meshes[0].lightmapUvs;
    REQUIRE(!uvs.IsEmpty());
    for (const Vec2& uv : uvs) {
        CHECK(Float16::FromFloat(uv.x).ToFloat() == uv.x);
        CHECK(Float16::FromFloat(uv.y).ToFloat() == uv.y);
    }
}

// 14.8.7절: 추출이 연 패키지는 끝나면 닫혀 있고, 미리 열어 둔 패키지는 열린 채다.
TEST(BakeSceneExtract_ClosesPackagesItOpened) {
    TempProject root("ignis-extract");
    REQUIRE(root.made);
    Fixture fixture(&root);
    REQUIRE(fixture.ready);
    AssetDatabaseLock lock;
    REQUIRE(lock.Acquire(fixture.project.layout, 0).IsOk());
    REQUIRE(fixture.Build());
    REQUIRE(fixture.set.Save(fixture.mesh, lock, EditorSaveOptions{}).IsOk());
    REQUIRE(fixture.set.Close(fixture.mesh).IsOk());
    REQUIRE(fixture.set.Find(fixture.mesh) == nullptr);

    // 다른 메시는 열어 둔다(저장하지 않은 새 패키지).
    BakeTestMeshSpec spec;
    spec.path = "/Game/Ignis/OpenCube";
    spec.variant = 1;
    auto open = MakeBakeTestMesh(fixture.set, Seed, spec);
    REQUIRE(static_cast<bool>(open));

    BakeExtractResult result;
    REQUIRE(fixture.Extract(result).IsOk());
    PrintDiagnostics(result);
    CHECK(result.status == BakeExtractStatus::Ok);
    CHECK(result.scene.instances.Size() == CornellInstances);
    CHECK(fixture.set.Find(fixture.mesh) == nullptr);
    CHECK(fixture.set.Find(open.Value()) != nullptr);
}

namespace {

// 하늘 cube 시험 면 색이다(+X·−X·+Y·−Y·+Z·−Z 순서 — half로 정확히 나타나는 값).
constexpr usize CubeFaces = 6;
constexpr LinearColor FaceColors[CubeFaces] = {
    LinearColor(1.0f, 0.0f, 0.0f, 1.0f),   LinearColor(0.0f, 1.0f, 0.0f, 1.0f),
    LinearColor(0.0f, 0.0f, 1.0f, 1.0f),   LinearColor(0.5f, 0.5f, 0.0f, 1.0f),
    LinearColor(0.0f, 0.25f, 0.75f, 1.0f), LinearColor(2.0f, 4.0f, 0.125f, 1.0f)};

// Z축 90° 회전에서 목표 면마다 보이는 원본 면이다((x, y) → (−y, x) — +X는 +Y를 본다).
constexpr usize RotatedSource[CubeFaces] = {2, 3, 1, 0, 4, 5};
constexpr float QuarterTurn = 90.0f;

// 하늘 cube 한 변(원본 = 목표)과 첫 mip bilinear 시험의 원본·목표 한 변이다.
constexpr uint32 SkySize = 8;
constexpr uint32 LargeSkySize = 64;
constexpr uint32 SmallSkyTarget = 16;
// 목표 texel 하나가 덮는 원본 texel 수(한 축)다.
constexpr uint32 BoxSpan = LargeSkySize / SmallSkyTarget;
// half 반올림 허용 오차다(상대 2^-11 — 값 4 이하).
constexpr float HalfTolerance = 4.0f / 2048.0f;

// IES 텍스처 한 변이다.
constexpr uint32 IesSize = 4;

constexpr StringView SkyPath = "/Game/Ignis/SkyCube";
constexpr StringView IesPath = "/Game/Ignis/IesProfile";
constexpr uint64 IesVariant = 1;

// 면마다 단색인 cube texel이다.
Array<LinearColor> SolidCube(Allocator& allocator, uint32 size) noexcept {
    Array<LinearColor> texels(allocator);
    for (usize face = 0; face < CubeFaces; ++face) {
        for (uint32 index = 0; index < size * size; ++index) {
            CHECK(texels.TryPushBack(FaceColors[face]).IsOk());
        }
    }

    return texels;
}

// 값이 texel 자리인 cube다(r = x, g = y, b = 면 번호).
Array<LinearColor> PositionCube(Allocator& allocator, uint32 size) noexcept {
    Array<LinearColor> texels(allocator);
    for (usize face = 0; face < CubeFaces; ++face) {
        for (uint32 y = 0; y < size; ++y) {
            for (uint32 x = 0; x < size; ++x) {
                CHECK(texels
                          .TryPushBack(LinearColor(static_cast<float>(x), static_cast<float>(y),
                                                   static_cast<float>(face), 1.0f))
                          .IsOk());
            }
        }
    }

    return texels;
}

// 면마다 바둑판인 cube다((x + y)가 짝수면 0, 홀수면 1). 상자 축소 한 번이면 모두 0.5다.
Array<LinearColor> CheckerCube(Allocator& allocator, uint32 size) noexcept {
    Array<LinearColor> texels(allocator);
    for (usize face = 0; face < CubeFaces; ++face) {
        for (uint32 y = 0; y < size; ++y) {
            for (uint32 x = 0; x < size; ++x) {
                const float value = static_cast<float>((x + y) % 2);
                CHECK(texels.TryPushBack(LinearColor(value, value, value, 1.0f)).IsOk());
            }
        }
    }

    return texels;
}

// IES 값이다(첫 채널 = 번호 / 16, 나머지 채널은 다르게 — 첫 채널만 쓰는지 본다).
Array<LinearColor> IesTexels(Allocator& allocator) noexcept {
    Array<LinearColor> texels(allocator);
    for (uint32 index = 0; index < IesSize * IesSize; ++index) {
        const float value = static_cast<float>(index) / static_cast<float>(IesSize * IesSize);
        CHECK(texels.TryPushBack(LinearColor(value, 1.0f - value, 0.5f, 1.0f)).IsOk());
    }

    return texels;
}

BakeTestTextureSpec CubeSpec(const Array<LinearColor>& texels, uint32 size) noexcept {
    BakeTestTextureSpec spec;
    spec.path = SkyPath;
    spec.size = size;
    spec.slices = static_cast<uint32>(CubeFaces);
    spec.texels = texels.View();
    return spec;
}

BakeTestTextureSpec IesSpec(const Array<LinearColor>& texels) noexcept {
    BakeTestTextureSpec spec;
    spec.path = IesPath;
    spec.variant = IesVariant;
    spec.cube = false;
    spec.size = IesSize;
    spec.slices = 1;
    spec.texels = texels.View();
    return spec;
}

bool NearColor(const LinearColor& value, const LinearColor& expected) noexcept {
    return Near(value.r, expected.r) && Near(value.g, expected.g) && Near(value.b, expected.b) &&
           Near(value.a, expected.a);
}

// 하늘 면 하나가 모두 color인지다.
bool FaceIs(const BakeSky& sky, usize face, const LinearColor& color) noexcept {
    const usize texels = static_cast<usize>(sky.resolution) * sky.resolution;
    for (usize index = 0; index < texels; ++index) {
        if (!NearColor(sky.faces[face * texels + index], color)) {
            printf("  face %zu texel %zu\n", face, index);
            return false;
        }
    }

    return true;
}

// IGN030처럼 detail 위 32bit에 원인을 두는 진단이 아래 32bit(종류)로 있는지다.
bool HasDiagnosticKind(const BakeExtractResult& result, IgnisDiagnosticCode code, uint64 kind,
                       IgnisDiagnosticSeverity severity, const LightBakeKey& object) noexcept {
    constexpr uint64 KindMask = 0xffffffffull;
    for (const BakeDiagnostic& diagnostic : result.diagnostics) {
        if (diagnostic.code == code && (diagnostic.detail & KindMask) == kind &&
            diagnostic.severity == severity && diagnostic.objectKey == object) {
            return true;
        }
    }

    return false;
}

// code 진단 첫째의 원인(detail 위 32bit — AssetDiagnosticCode 값)이다. 없으면 UINT64_MAX다.
uint64 DiagnosticCause(const BakeExtractResult& result, IgnisDiagnosticCode code) noexcept {
    constexpr uint32 CauseShift = 32;
    for (const BakeDiagnostic& diagnostic : result.diagnostics) {
        if (diagnostic.code == code) {
            return diagnostic.detail >> CauseShift;
        }
    }

    return ~uint64{0};
}

} // namespace

// 14.8.7절: 위도·경도 원본 cube(slice 1 — HDRI 하늘)도 IGN030 없이 읽는다(빌드 첫 단계가 6면으로
// 바꾼다). 한 색 원본이면 모든 면이 그 색이다.
TEST(BakeSceneExtract_SkyLongLat) {
    const LinearColor color(0.5f, 0.25f, 2.0f, 1.0f);
    Fixture fixture;
    REQUIRE(fixture.ready);
    CornellBoxOptions options;
    options.skyLight = true;
    REQUIRE(fixture.Build(options));
    Array<LinearColor> texels(fixture.env.allocator);
    for (uint32 index = 0; index < SkySize * SkySize; ++index) {
        REQUIRE(texels.TryPushBack(color).IsOk());
    }

    BakeTestTextureSpec spec = CubeSpec(texels, SkySize);
    spec.slices = 1;
    auto cube = MakeBakeTestTexture(fixture.set, Seed, spec);
    REQUIRE(static_cast<bool>(cube));
    REQUIRE(fixture.UseSkyCube(cube.Value(), 0.0f, static_cast<int32>(SkySize)));
    BakeExtractResult result;
    REQUIRE(fixture.Extract(result).IsOk());
    PrintDiagnostics(result);
    CHECK(result.status == BakeExtractStatus::Ok);
    CHECK(CountCode(result, IgnisDiagnosticCode::ReferencedTextureMissing) == 0);
    REQUIRE(result.scene.sky.HasValue());
    for (usize face = 0; face < CubeFaces; ++face) {
        CHECK(FaceIs(result.scene.sky.Value(), face, color));
    }
}

// 14.8.7절 텍스처 풀기: 면마다 단색인 cube 원본이면 faces가 그 색이다. sourceCubemapAngle 90°면
// 옆면 색이 돈다(+X에 +Y — UE CopyCubemapToCubeFaceColorPS). IES가 없으면 iesProfile도 없다.
TEST(BakeSceneExtract_SkyCubeFaces) {
    for (const float angle : {0.0f, QuarterTurn}) {
        Fixture fixture;
        REQUIRE(fixture.ready);
        CornellBoxOptions options;
        options.skyLight = true;
        REQUIRE(fixture.Build(options));
        const Array<LinearColor> texels = SolidCube(fixture.env.allocator, SkySize);
        auto cube = MakeBakeTestTexture(fixture.set, Seed, CubeSpec(texels, SkySize));
        REQUIRE(static_cast<bool>(cube));
        REQUIRE(fixture.UseSkyCube(cube.Value(), angle, static_cast<int32>(SkySize)));
        BakeExtractResult result;
        REQUIRE(fixture.Extract(result).IsOk());
        PrintDiagnostics(result);
        CHECK(result.status == BakeExtractStatus::Ok);
        CHECK(CountCode(result, IgnisDiagnosticCode::TextureSourceMissing) == 0);
        REQUIRE(result.scene.sky.HasValue());
        const BakeSky& sky = result.scene.sky.Value();
        CHECK(sky.resolution == SkySize);
        REQUIRE(sky.faces.Size() == CubeFaces * SkySize * SkySize);
        for (usize face = 0; face < CubeFaces; ++face) {
            const usize source = angle == 0.0f ? face : RotatedSource[face];
            CHECK(FaceIs(sky, face, FaceColors[source]));
        }

        REQUIRE(result.scene.lights.Size() == 1);
        CHECK(!result.scene.lights[0].iesProfile);
    }
}

// 14.8.7절: 원본 한 변 64·목표 16이면 첫 mip을 bilinear로 읽은 값이다(상자 축소 없음 — 목표
// texel 중심은 원본 4x + 1.5 자리라 r·g는 두 texel의 가운데, b는 면 번호. UE
// CopyCubemapToCubeFaceColorPS는 TextureCubeSampleLevel(…, 0)이다).
TEST(BakeSceneExtract_SkyFirstMipBilinear) {
    Fixture fixture;
    REQUIRE(fixture.ready);
    CornellBoxOptions options;
    options.skyLight = true;
    REQUIRE(fixture.Build(options));
    const Array<LinearColor> texels = PositionCube(fixture.env.allocator, LargeSkySize);
    auto cube = MakeBakeTestTexture(fixture.set, Seed, CubeSpec(texels, LargeSkySize));
    REQUIRE(static_cast<bool>(cube));
    REQUIRE(fixture.UseSkyCube(cube.Value(), 0.0f, static_cast<int32>(SmallSkyTarget)));
    BakeExtractResult result;
    REQUIRE(fixture.Extract(result).IsOk());
    REQUIRE(result.scene.sky.HasValue());
    const BakeSky& sky = result.scene.sky.Value();
    REQUIRE(sky.resolution == SmallSkyTarget);
    REQUIRE(sky.faces.Size() == CubeFaces * SmallSkyTarget * SmallSkyTarget);
    const float blockCenter = static_cast<float>(BoxSpan - 1) * 0.5f;
    bool same = true;
    for (usize face = 0; face < CubeFaces && same; ++face) {
        for (uint32 y = 0; y < SmallSkyTarget && same; ++y) {
            for (uint32 x = 0; x < SmallSkyTarget && same; ++x) {
                const LinearColor expected(static_cast<float>(x * BoxSpan) + blockCenter,
                                           static_cast<float>(y * BoxSpan) + blockCenter,
                                           static_cast<float>(face), 1.0f);
                same = NearColor(sky.faces[(face * SmallSkyTarget + y) * SmallSkyTarget + x],
                                 expected);
            }
        }
    }

    CHECK(same);
}

// 14.8.7절: 원본 없는 cube·IES는 IGN023(detail 1 하늘·2 IES)이고 쿠킹 데이터에서 같은 값을
// 푼다(비압축 RGBA32F·RGBA16F — 값은 half로 정확히 나타난다).
TEST(BakeSceneExtract_CookedTextures) {
    for (const graphics::PixelFormat format :
         {graphics::PixelFormat::RGBA32Float, graphics::PixelFormat::RGBA16Float}) {
        Fixture fixture;
        REQUIRE(fixture.ready);
        CornellBoxOptions options;
        options.skyLight = true;
        REQUIRE(fixture.Build(options));
        const Array<LinearColor> cubeTexels = SolidCube(fixture.env.allocator, SkySize);
        BakeTestTextureSpec cubeSpec = CubeSpec(cubeTexels, SkySize);
        cubeSpec.cooked = true;
        cubeSpec.cookedFormat = format;
        auto cube = MakeBakeTestTexture(fixture.set, Seed, cubeSpec);
        REQUIRE(static_cast<bool>(cube));
        const Array<LinearColor> iesTexels = IesTexels(fixture.env.allocator);
        BakeTestTextureSpec iesSpec = IesSpec(iesTexels);
        iesSpec.cooked = true;
        iesSpec.cookedFormat = format;
        auto ies = MakeBakeTestTexture(fixture.set, Seed, iesSpec);
        REQUIRE(static_cast<bool>(ies));
        REQUIRE(fixture.UseSkyCube(cube.Value(), 0.0f, static_cast<int32>(SkySize)));
        REQUIRE(fixture.UseIes(ies.Value()));
        BakeExtractResult result;
        REQUIRE(fixture.Extract(result).IsOk());
        PrintDiagnostics(result);
        CHECK(result.status == BakeExtractStatus::Ok);
        CHECK(CountCode(result, IgnisDiagnosticCode::TextureSourceMissing) == 2);
        CHECK(HasDiagnostic(result, IgnisDiagnosticCode::TextureSourceMissing, 1,
                            IgnisDiagnosticSeverity::Warning, fixture.KeyOf(fixture.box.sky)));
        CHECK(HasDiagnostic(result, IgnisDiagnosticCode::TextureSourceMissing, 2,
                            IgnisDiagnosticSeverity::Warning, fixture.KeyOf(fixture.box.light)));
        REQUIRE(result.scene.sky.HasValue());
        for (usize face = 0; face < CubeFaces; ++face) {
            CHECK(FaceIs(result.scene.sky.Value(), face, FaceColors[face]));
        }

        REQUIRE(result.scene.lights.Size() == 1);
        REQUIRE(result.scene.lights[0].iesProfile.HasValue());
        const BakeIesProfile& profile = result.scene.lights[0].iesProfile.Value();
        REQUIRE(profile.values.Size() == iesTexels.Size());
        for (usize index = 0; index < iesTexels.Size(); ++index) {
            CHECK(Near(profile.values[index], iesTexels[index].r));
        }
    }
}

// 14.8.7절: IES 텍스처 원본이면 iesProfile이 width × height 첫 채널 테이블이다(IGN023 없음).
TEST(BakeSceneExtract_IesProfile) {
    Fixture fixture;
    REQUIRE(fixture.ready);
    REQUIRE(fixture.Build());
    const Array<LinearColor> texels = IesTexels(fixture.env.allocator);
    auto ies = MakeBakeTestTexture(fixture.set, Seed, IesSpec(texels));
    REQUIRE(static_cast<bool>(ies));
    REQUIRE(fixture.UseIes(ies.Value()));
    BakeExtractResult result;
    REQUIRE(fixture.Extract(result).IsOk());
    PrintDiagnostics(result);
    CHECK(result.status == BakeExtractStatus::Ok);
    CHECK(CountCode(result, IgnisDiagnosticCode::TextureSourceMissing) == 0);
    REQUIRE(result.scene.lights.Size() == 1);
    REQUIRE(result.scene.lights[0].iesProfile.HasValue());
    const BakeIesProfile& profile = result.scene.lights[0].iesProfile.Value();
    CHECK(profile.width == IesSize);
    CHECK(profile.height == IesSize);
    REQUIRE(profile.values.Size() == texels.Size());
    for (usize index = 0; index < texels.Size(); ++index) {
        CHECK(Near(profile.values[index], texels[index].r));
    }
}

// 14.8.7절: 타입이 다른 참조(하늘에 Texture2D, IES에 TextureCube)·slice 수 불일치·지원하지 않는
// 쿠킹 형식·없는 에셋은 Error IGN030(detail 1 하늘·2 IES)이고 굽기가 막힌다(IGN023은 없다).
TEST(BakeSceneExtract_TextureDiagnostics) {
    enum class Case : uint8 {
        SkyIsTexture2D,
        IesIsCube,
        SkySlices,
        SkyFormat,
        SkyMissing
    };

    for (const Case which : {Case::SkyIsTexture2D, Case::IesIsCube, Case::SkySlices,
                             Case::SkyFormat, Case::SkyMissing}) {
        Fixture fixture;
        REQUIRE(fixture.ready);
        CornellBoxOptions options;
        options.skyLight = which != Case::IesIsCube;
        REQUIRE(fixture.Build(options));
        Array<LinearColor> texels(fixture.env.allocator);
        BakeTestTextureSpec spec;
        spec.path = SkyPath;
        spec.size = SkySize;
        switch (which) {
        case Case::SkyIsTexture2D:
            spec.cube = false;
            spec.slices = 1;
            break;
        case Case::IesIsCube:
        case Case::SkyMissing:
            spec.slices = static_cast<uint32>(CubeFaces);
            break;
        case Case::SkySlices:
            // slice 1은 위도·경도 원본이라 받는다 — 2는 cube 규칙 위반이다.
            spec.slices = 2;
            break;
        case Case::SkyFormat:
            spec.slices = static_cast<uint32>(CubeFaces);
            spec.cooked = true;
            spec.cookedFormat = graphics::PixelFormat::R8Sint;
            break;
        }

        for (uint32 index = 0; index < spec.size * spec.size * spec.slices; ++index) {
            REQUIRE(texels.TryPushBack(FaceColors[0]).IsOk());
        }

        spec.texels = texels.View();
        auto texture = MakeBakeTestTexture(fixture.set, Seed, spec);
        REQUIRE(static_cast<bool>(texture));
        const AssetId used = which == Case::SkyMissing ? MissingMesh : texture.Value();
        if (which == Case::IesIsCube) {
            REQUIRE(fixture.UseIes(used));
        } else {
            REQUIRE(fixture.UseSkyCube(used, 0.0f, static_cast<int32>(SkySize)));
        }

        BakeExtractResult result;
        REQUIRE(fixture.Extract(result).IsOk());
        PrintDiagnostics(result);
        CHECK(result.status == BakeExtractStatus::Blocked);
        CHECK(CountCode(result, IgnisDiagnosticCode::ReferencedTextureMissing) == 1);
        CHECK(CountCode(result, IgnisDiagnosticCode::TextureSourceMissing) == 0);
        const bool ies = which == Case::IesIsCube;
        CHECK(HasDiagnosticKind(result, IgnisDiagnosticCode::ReferencedTextureMissing, ies ? 2 : 1,
                                IgnisDiagnosticSeverity::Error,
                                fixture.KeyOf(ies ? fixture.box.light : fixture.box.sky)));
        // 원인: 빌드가 거부한 slice 수는 그 진단 코드(0 아님)이고, 열기·형·풀기 실패는 0이다.
        const uint64 cause = DiagnosticCause(result, IgnisDiagnosticCode::ReferencedTextureMissing);
        if (which == Case::SkySlices) {
            CHECK(cause != 0);
            CHECK(cause != ~uint64{0});
        } else {
            CHECK(cause == 0);
        }
    }
}

// 14.8.7절: 합성 참조(compositeTexture)가 있는 텍스처는 같은 설정 BuildTexture의 합성을 거친
// 값이다. 참조 원본은 에디터 패키지 집합이 연 다른 패키지에 있다. 기대값은 같은
// 준비(PrepareTextureBuild· DescribeTextureComposite)로 BuildTextureLinear를 직접 돌린 첫 채널이다.
// 법선이 바둑판이면 roughness가 바뀌어 원본 R과 다르다.
TEST(BakeSceneExtract_CompositeTexture) {
    constexpr StringView NormalPath = "/Game/Ignis/CompositeNormal";
    constexpr uint64 NormalVariant = 2;
    // 법선 (±0.6, 0, 0.8)을 [0, 1]로 담은 값이다.
    const LinearColor plus(0.8f, 0.5f, 0.9f, 1.0f);
    const LinearColor minus(0.2f, 0.5f, 0.9f, 1.0f);
    Fixture fixture;
    REQUIRE(fixture.ready);
    REQUIRE(fixture.Build());
    Array<LinearColor> normals(fixture.env.allocator);
    for (uint32 y = 0; y < IesSize; ++y) {
        for (uint32 x = 0; x < IesSize; ++x) {
            REQUIRE(normals.TryPushBack((x + y) % 2 == 0 ? plus : minus).IsOk());
        }
    }

    BakeTestTextureSpec normalSpec;
    normalSpec.path = NormalPath;
    normalSpec.variant = NormalVariant;
    normalSpec.cube = false;
    normalSpec.plainTexture2D = true;
    normalSpec.size = IesSize;
    normalSpec.slices = 1;
    normalSpec.texels = normals.View();
    auto normal = MakeBakeTestTexture(fixture.set, Seed, normalSpec);
    REQUIRE(static_cast<bool>(normal));
    const Array<LinearColor> texels = IesTexels(fixture.env.allocator);
    auto ies = MakeBakeTestTexture(fixture.set, Seed, IesSpec(texels));
    REQUIRE(static_cast<bool>(ies));

    ObjectRegistry& registry = fixture.set.Registry();
    const ObjectAccessContext access = fixture.set.Access();
    auto normalPackage = fixture.set.Open(normal.Value());
    REQUIRE(static_cast<bool>(normalPackage));
    auto normalObject = registry.FindChild(access, normalPackage.Value(), "");
    REQUIRE(static_cast<bool>(normalObject));
    auto iesPackage = fixture.set.Open(ies.Value());
    REQUIRE(static_cast<bool>(iesPackage));
    auto iesObject = registry.FindChild(access, iesPackage.Value(), "");
    REQUIRE(static_cast<bool>(iesObject));
    {
        auto borrowed = registry.ResolveForWrite<Texture>(access, iesObject.Value());
        REQUIRE(static_cast<bool>(borrowed));
        auto texture = borrowed.Value().Get();
        REQUIRE(static_cast<bool>(texture));
        REQUIRE(registry
                    .SetReference(access, iesObject.Value(), texture.Value()->compositeTexture,
                                  normalObject.Value())
                    .IsOk());
        texture.Value()->compositeTextureMode = TextureCompositeMode::NormalRoughnessToRed;
    }

    REQUIRE(fixture.UseIes(ies.Value()));
    BakeExtractResult result;
    REQUIRE(fixture.Extract(result).IsOk());
    PrintDiagnostics(result);
    CHECK(result.status == BakeExtractStatus::Ok);
    REQUIRE(result.scene.lights.Size() == 1);
    REQUIRE(result.scene.lights[0].iesProfile.HasValue());
    const BakeIesProfile& profile = result.scene.lights[0].iesProfile.Value();

    // 기대값: 같은 준비로 직접 빌드한다.
    TextureBuildPreparation prepared;
    REQUIRE(PrepareTextureBuild(fixture.env.allocator, registry, access, iesObject.Value(),
                                fixture.profile, prepared)
                .IsOk());
    REQUIRE(prepared.settings.compositeMode == TextureCompositeMode::NormalRoughnessToRed);
    REQUIRE(DescribeTextureComposite(registry, access, prepared).IsOk());
    REQUIRE(prepared.settings.compositeMode == TextureCompositeMode::NormalRoughnessToRed);
    Array<uint8> sourceBytes(fixture.env.allocator);
    Array<uint8> compositeBytes(fixture.env.allocator);
    {
        auto iesBorrow = registry.Resolve<Package>(access, iesPackage.Value());
        REQUIRE(static_cast<bool>(iesBorrow));
        auto iesValue = iesBorrow.Value().Get();
        REQUIRE(static_cast<bool>(iesValue));
        auto textureBorrow = registry.Resolve<Texture>(access, iesObject.Value());
        REQUIRE(static_cast<bool>(textureBorrow));
        auto textureValue = textureBorrow.Value().Get();
        REQUIRE(static_cast<bool>(textureValue));
        auto read = iesValue.Value()->BulkBytes(textureValue.Value()->source.bulk);
        REQUIRE(static_cast<bool>(read));
        REQUIRE(sourceBytes.TryAppend(read.Value()).IsOk());
        auto normalBorrow = registry.Resolve<Package>(access, normalPackage.Value());
        REQUIRE(static_cast<bool>(normalBorrow));
        auto normalValue = normalBorrow.Value().Get();
        REQUIRE(static_cast<bool>(normalValue));
        auto composite = normalValue.Value()->BulkBytes(prepared.compositeBulk);
        REQUIRE(static_cast<bool>(composite));
        REQUIRE(compositeBytes.TryAppend(composite.Value()).IsOk());
    }

    TextureBuildResult built(fixture.env.allocator);
    const TextureCompositeSource compositeSource{compositeBytes.View()};
    REQUIRE(BuildTextureLinear(fixture.env.allocator, prepared.settings, sourceBytes.View(), built,
                               {}, &compositeSource)
                .IsOk());
    REQUIRE(!built.mips.IsEmpty());
    constexpr usize TexelFloats = 4;
    const TextureBuiltMip& first = built.mips[0];
    REQUIRE(first.bytes.Size() == texels.Size() * TexelFloats * sizeof(float));
    REQUIRE(profile.values.Size() == texels.Size());
    bool changed = false;
    for (usize index = 0; index < texels.Size(); ++index) {
        float expected = 0.0f;
        memcpy(&expected, first.bytes.Data() + index * TexelFloats * sizeof(float), sizeof(float));
        CHECK(profile.values[index] == expected);
        changed = changed || !Near(expected, texels[index].r);
    }

    CHECK(changed);
}

// 14.8.7절: 면 경계·꼭짓점은 이웃 면과 섞인다(D3D10 이후 cube 표본). 원본 한 변 4·목표 8이면
// +X 면 texel (0, 0)의 bilinear 네 자리는 (−1, −1)·(0, −1)·(−1, 0)·(0, 0)이고 무게는 1/16·3/16·
// 3/16·9/16이다. +X의 왼쪽(u < −1)은 +Z, 위쪽(v < −1)은 +Y이고, 꼭짓점은 세 면 평균이다.
TEST(BakeSceneExtract_SkySeamlessEdges) {
    constexpr uint32 Source = 4;
    constexpr uint32 Target = 8;
    constexpr usize PlusX = 0;
    constexpr usize PlusY = 2;
    constexpr usize PlusZ = 4;
    Fixture fixture;
    REQUIRE(fixture.ready);
    CornellBoxOptions options;
    options.skyLight = true;
    REQUIRE(fixture.Build(options));
    const Array<LinearColor> texels = SolidCube(fixture.env.allocator, Source);
    auto cube = MakeBakeTestTexture(fixture.set, Seed, CubeSpec(texels, Source));
    REQUIRE(static_cast<bool>(cube));
    REQUIRE(fixture.UseSkyCube(cube.Value(), 0.0f, static_cast<int32>(Target)));
    BakeExtractResult result;
    REQUIRE(fixture.Extract(result).IsOk());
    PrintDiagnostics(result);
    REQUIRE(result.scene.sky.HasValue());
    const BakeSky& sky = result.scene.sky.Value();
    REQUIRE(sky.resolution == Target);
    const LinearColor& self = FaceColors[PlusX];
    const LinearColor& up = FaceColors[PlusY];
    const LinearColor& left = FaceColors[PlusZ];
    constexpr float Corner = 1.0f / 16.0f;
    constexpr float Side = 3.0f / 16.0f;
    constexpr float Center = 9.0f / 16.0f;
    const auto expected = [&](float a, float b, float c) noexcept {
        return Corner * (a + b + c) / 3.0f + Side * b + Side * c + Center * a;
    };

    const LinearColor& texel = sky.faces[0];
    CHECK(Near(texel.r, expected(self.r, up.r, left.r), HalfTolerance));
    CHECK(Near(texel.g, expected(self.g, up.g, left.g), HalfTolerance));
    CHECK(Near(texel.b, expected(self.b, up.b, left.b), HalfTolerance));
    CHECK(texel.a == 1.0f);
}

// 14.8.7절: 하반구 검정(lowerHemisphereIsBlack)이면 z < 0 방향 texel이 하반구 색이다(−Z 면 전부,
// +Z 면은 그대로). 색 a = 0.5면 반씩 섞인다(UE lerp(rgb, Lower.rgb, Lower.a)).
TEST(BakeSceneExtract_SkyLowerHemisphere) {
    constexpr usize PlusZ = 4;
    constexpr usize MinusZ = 5;
    const LinearColor lower(0.25f, 0.5f, 1.0f, 1.0f);
    for (const float alpha : {1.0f, 0.5f}) {
        Fixture fixture;
        REQUIRE(fixture.ready);
        CornellBoxOptions options;
        options.skyLight = true;
        REQUIRE(fixture.Build(options));
        const Array<LinearColor> texels = SolidCube(fixture.env.allocator, SkySize);
        auto cube = MakeBakeTestTexture(fixture.set, Seed, CubeSpec(texels, SkySize));
        REQUIRE(static_cast<bool>(cube));
        const LinearColor color(lower.r, lower.g, lower.b, alpha);
        REQUIRE(fixture.UseSkyCube(cube.Value(), 0.0f, static_cast<int32>(SkySize), true, color));
        BakeExtractResult result;
        REQUIRE(fixture.Extract(result).IsOk());
        REQUIRE(result.scene.sky.HasValue());
        const BakeSky& sky = result.scene.sky.Value();
        const LinearColor& source = FaceColors[MinusZ];
        const LinearColor mixed(source.r + (lower.r - source.r) * alpha,
                                source.g + (lower.g - source.g) * alpha,
                                source.b + (lower.b - source.b) * alpha, 1.0f);
        CHECK(FaceIs(sky, MinusZ, mixed));
        CHECK(FaceIs(sky, PlusZ, FaceColors[PlusZ]));
    }
}

// 14.8.7절: 빌드 값이다 — 보정(adjustBrightness)이 반영되고, LOD 편향이 켜져도 한 변이 줄지
// 않으며(쿠킹 편향 제외 — UE 에디터 자원), maxTextureSize는 반영된다. 편향·최대 크기는 바둑판
// 원본으로 본다 — 목표 한 변이 원본과 같으면 첫 mip이 그대로일 때 texel 값이 0·1이고, 반으로
// 줄었으면(상자 축소) 모두 0.5다.
TEST(BakeSceneExtract_TextureBuildValues) {
    enum class Case : uint8 {
        Brightness,
        LodBias,
        MaxSize
    };

    constexpr float Brightness = 0.5f;
    constexpr int32 Bias = 1;
    constexpr int32 MaxSize = SkySize / 2;
    for (const Case which : {Case::Brightness, Case::LodBias, Case::MaxSize}) {
        Fixture fixture;
        REQUIRE(fixture.ready);
        CornellBoxOptions options;
        options.skyLight = true;
        REQUIRE(fixture.Build(options));
        const bool solid = which == Case::Brightness;
        const Array<LinearColor> texels = solid ? SolidCube(fixture.env.allocator, SkySize)
                                                : CheckerCube(fixture.env.allocator, SkySize);
        BakeTestTextureSpec spec = CubeSpec(texels, SkySize);
        spec.adjustBrightness = which == Case::Brightness ? Brightness : 1.0f;
        spec.lodBias = which == Case::LodBias ? Bias : 0;
        spec.maxTextureSize = which == Case::MaxSize ? MaxSize : 0;
        auto cube = MakeBakeTestTexture(fixture.set, Seed, spec);
        REQUIRE(static_cast<bool>(cube));
        // 목표 한 변은 원본과 같다.
        REQUIRE(fixture.UseSkyCube(cube.Value(), 0.0f, static_cast<int32>(SkySize)));
        BakeExtractResult result;
        REQUIRE(fixture.Extract(result).IsOk());
        PrintDiagnostics(result);
        CHECK(result.status == BakeExtractStatus::Ok);
        REQUIRE(result.scene.sky.HasValue());
        const BakeSky& sky = result.scene.sky.Value();
        REQUIRE(sky.resolution == SkySize);
        // 면 가운데 texel(이웃 면과 섞이지 않는 자리)을 본다. (x + y)가 짝수·홀수인 두 자리다.
        const usize even = (SkySize / 2) * SkySize + SkySize / 2;
        const usize odd = even + 1;
        if (solid) {
            const LinearColor& source = FaceColors[0];
            CHECK(
                NearColor(sky.faces[even], LinearColor(source.r * Brightness, source.g * Brightness,
                                                       source.b * Brightness, 1.0f)));
            continue;
        }

        const bool halved = which == Case::MaxSize;
        constexpr float Mixed = 0.5f;
        const float evenValue = halved ? Mixed : 0.0f;
        const float oddValue = halved ? Mixed : 1.0f;
        CHECK(NearColor(sky.faces[even], LinearColor(evenValue, evenValue, evenValue, 1.0f)));
        CHECK(NearColor(sky.faces[odd], LinearColor(oddValue, oddValue, oddValue, 1.0f)));
    }
}

// 14.8.7절: 원본 형식 범위다 — HDR_F32(32F) 하늘의 65504 초과는 잘리지 않고(UE 렌더러 배율
// 되돌림), 16F(HDR) 하늘은 [0, 65504]로 잘린다. 음수는 0이다.
TEST(BakeSceneExtract_SkyHdrRange) {
    constexpr float Huge = 131072.0f;
    for (const bool singleFloat : {true, false}) {
        Fixture fixture;
        REQUIRE(fixture.ready);
        CornellBoxOptions options;
        options.skyLight = true;
        REQUIRE(fixture.Build(options));
        Array<LinearColor> texels(fixture.env.allocator);
        for (usize index = 0; index < CubeFaces * SkySize * SkySize; ++index) {
            REQUIRE(texels.TryPushBack(LinearColor(Huge, -1.0f, 1.0f, 1.0f)).IsOk());
        }

        BakeTestTextureSpec spec = CubeSpec(texels, SkySize);
        spec.compression =
            singleFloat ? TextureCompressionSettings::HDR_F32 : TextureCompressionSettings::HDR;
        auto cube = MakeBakeTestTexture(fixture.set, Seed, spec);
        REQUIRE(static_cast<bool>(cube));
        REQUIRE(fixture.UseSkyCube(cube.Value(), 0.0f, static_cast<int32>(SkySize)));
        BakeExtractResult result;
        REQUIRE(fixture.Extract(result).IsOk());
        PrintDiagnostics(result);
        REQUIRE(result.scene.sky.HasValue());
        const LinearColor& texel = result.scene.sky.Value().faces[0];
        CHECK(Near(texel.r, singleFloat ? Huge : 65504.0f, Huge * HalfTolerance));
        CHECK(texel.g == 0.0f);
        CHECK(Near(texel.b, 1.0f, HalfTolerance));
        CHECK(texel.a == 1.0f);
    }
}

// 14.10.3절: 굽는 밝기는 IES 텍스처의 밝기까지 넣은 런타임 밝기다(ComputeLightBrightness).
// Directional은 런타임처럼 IES를 쓰지 않아, 풀 수 없는 IES 텍스처를 이어도 진단이 없고 밝기가
// 그대로다.
TEST(BakeSceneExtract_IesBrightness) {
    constexpr float Brightness = 1500.0f;
    constexpr float Multiplier = 2.0f;
    constexpr float Scale = 0.5f;
    for (const BakeLightType type : {BakeLightType::Rect, BakeLightType::Directional}) {
        const bool isDirectional = type == BakeLightType::Directional;
        Fixture fixture;
        REQUIRE(fixture.ready);
        CornellBoxOptions options;
        options.light = type;
        REQUIRE(fixture.Build(options));
        const Array<LinearColor> texels = IesTexels(fixture.env.allocator);
        BakeTestTextureSpec spec = IesSpec(texels);
        spec.iesBrightness = Brightness;
        spec.iesTextureMultiplier = Multiplier;
        if (isDirectional) {
            spec.cooked = true;
            spec.cookedFormat = graphics::PixelFormat::R8Sint;
        }

        auto ies = MakeBakeTestTexture(fixture.set, Seed, spec);
        REQUIRE(static_cast<bool>(ies));
        REQUIRE(fixture.UseIes(ies.Value()));
        for (const bool useBrightness : {false, true}) {
            float expected = 0.0f;
            REQUIRE(fixture.Edit<LightComponent>(
                fixture.box.light, [&](LightComponent& light) noexcept -> Result<void> {
                    if (auto use = light.SetUseIesBrightness(useBrightness); !use) {
                        return use;
                    }

                    if (auto scaled = light.SetIesBrightnessScale(Scale); !scaled) {
                        return scaled;
                    }

                    LightProfileBrightness profile;
                    if (!isDirectional) {
                        profile.present = true;
                        profile.brightness = Brightness;
                        profile.textureMultiplier = Multiplier;
                    }

                    expected = light.ComputeLightBrightness(profile);
                    return Result<void>::Success();
                }));
            BakeExtractResult result;
            REQUIRE(fixture.Extract(result).IsOk());
            PrintDiagnostics(result);
            CHECK(result.status == BakeExtractStatus::Ok);
            CHECK(CountCode(result, IgnisDiagnosticCode::ReferencedTextureMissing) == 0);
            CHECK(CountCode(result, IgnisDiagnosticCode::TextureSourceMissing) == 0);
            REQUIRE(result.scene.lights.Size() == 1);
            const BakeLight& light = result.scene.lights[0];
            CHECK(expected > 0.0f);
            CHECK(light.brightness == expected);
            CHECK(light.iesProfile.HasValue() == !isDirectional);
        }
    }
}

// 14.10.3절: 색온도는 런타임처럼 색에 곱하고, EV 단위는 세기가 음수여도 굽으며, spot 원뿔 각은
// 런타임이 자른 값이다.
TEST(BakeSceneExtract_LightRuntimeValues) {
    constexpr float Kelvin = 3000.0f;
    constexpr float NegativeEv = -2.0f;
    constexpr float WideInner = 60.0f;
    constexpr float NarrowOuter = 30.0f;
    Fixture fixture;
    REQUIRE(fixture.ready);
    CornellBoxOptions options;
    options.light = BakeLightType::Spot;
    REQUIRE(fixture.Build(options));
    LinearColor color;
    REQUIRE(fixture.Edit<SpotLightComponent>(
        fixture.box.light, [&](SpotLightComponent& light) noexcept -> Result<void> {
            color = light.LinearLightColor() * LinearColor::FromColorTemperature(Kelvin);
            if (auto kelvin = light.SetTemperature(Kelvin); !kelvin) {
                return kelvin;
            }

            if (auto use = light.SetUseTemperature(true); !use) {
                return use;
            }

            if (auto units = light.SetIntensityUnits(LightUnits::EV); !units) {
                return units;
            }

            if (auto inner = light.SetInnerConeAngle(WideInner); !inner) {
                return inner;
            }

            if (auto outer = light.SetOuterConeAngle(NarrowOuter); !outer) {
                return outer;
            }

            return light.SetIntensity(NegativeEv);
        }));
    BakeExtractResult result;
    REQUIRE(fixture.Extract(result).IsOk());
    REQUIRE(result.scene.lights.Size() == 1);
    const BakeLight& light = result.scene.lights[0];
    CHECK(light.brightness > 0.0f);
    CHECK(NearColor(light.color, color));
    CHECK(light.color.b < light.color.r);
    // 런타임은 바깥 각을 안쪽 각보다 조금(0.001 rad) 크게 둔다.
    constexpr float ConeGap = 0.1f;
    CHECK((light.outerConeAngle > WideInner && light.outerConeAngle < WideInner + ConeGap));
    CHECK(light.innerConeAngle <= light.outerConeAngle);
}

// 14.15.7절: 정적 그림자의 반그림자 폭은 UE GetUniformPenumbraSize다. 종류마다 크기에서 구하고,
// 면적 그림자를 쓰면 1이다.
TEST(BakeSceneExtract_LightPenumbraWidth) {
    struct Case {
        BakeLightType type = BakeLightType::Point;
        // point의 반지름(cm), directional의 각(°), rect의 폭(cm — 높이는 Cornell 값)이다.
        float size = 0.0f;
        float expected = 0.0f;
        bool hasAreaShadow = false;
    };

    const float rectSize = math::Sqrt(8.0f * CornellLightHeight) * 0.005f;
    const Case cases[] = {
        {BakeLightType::Point, 0.0f, 0.05f},         {BakeLightType::Point, 40.0f, 0.2f},
        {BakeLightType::Spot, 1000.0f, 1.0f},        {BakeLightType::Directional, 2.0f, 0.1f},
        {BakeLightType::Directional, 0.0f, 0.0001f}, {BakeLightType::Rect, 8.0f, rectSize},
        {BakeLightType::Point, 40.0f, 1.0f, true}};
    for (const Case& test : cases) {
        Fixture fixture;
        REQUIRE(fixture.ready);
        CornellBoxOptions options;
        options.light = test.type;
        options.lightMobility = ComponentMobility::Stationary;
        REQUIRE(fixture.Build(options));
        const ObjectHandle light = fixture.box.light;
        if (test.type == BakeLightType::Directional) {
            REQUIRE(fixture.Edit<DirectionalLightComponent>(
                light, [&](DirectionalLightComponent& value) noexcept {
                    return value.SetLightSourceAngle(test.size);
                }));
        } else if (test.type == BakeLightType::Rect) {
            REQUIRE(
                fixture.Edit<RectLightComponent>(light, [&](RectLightComponent& value) noexcept {
                    return value.SetSourceWidth(test.size);
                }));
        } else {
            REQUIRE(
                fixture.Edit<PointLightComponent>(light, [&](PointLightComponent& value) noexcept {
                    return value.SetSourceRadius(test.size);
                }));
        }

        REQUIRE(fixture.Edit<LightComponent>(light, [&](LightComponent& value) noexcept {
            LightBakeLightSettings settings = value.LightBakeSettings();
            settings.useAreaShadowsForStationaryLight = test.hasAreaShadow;
            return value.SetLightBakeSettings(settings);
        }));
        BakeExtractResult result;
        REQUIRE(fixture.Extract(result).IsOk());
        REQUIRE(result.scene.lights.Size() == 1);
        CHECK(Near(result.scene.lights[0].uniformPenumbraSize, test.expected));
    }
}

// 14.15.3절: LQ 라이트맵을 만드는지는 부르는 쪽이 프로젝트 설정에서 읽어 넘긴다.
TEST(BakeSceneExtract_LowQualityFollowsOption) {
    Fixture fixture;
    REQUIRE((fixture.ready && fixture.Build(CornellBoxOptions{})));
    BakeExtractOptions options = fixture.Options();
    for (const bool isSupported : {true, false}) {
        options.supportLowQualityLightmaps = isSupported;
        BakeExtractResult result;
        REQUIRE(ExtractBothWays(fixture.GetWorld(), options, result, fixture.cache));
        CHECK(result.scene.settings.supportLowQualityLightmaps == isSupported);
    }
}

// 결정 IGD79: 대기 태양의 색에 지면 투과율을 곱한다. 같은 번호에 더 밝은 Movable 태양이 있으면
// 렌더러가 그쪽을 고르므로 Static 태양에는 곱하지 않는다. 대기 값은 레벨 지문을 바꾼다.
TEST(BakeSceneExtract_AtmosphereSun) {
    constexpr float BrighterScale = 10.0f;
    constexpr double SunsetPitch = -5.0;
    Fixture fixture;
    REQUIRE(fixture.ready);
    CornellBoxOptions options;
    options.light = BakeLightType::Directional;
    REQUIRE(fixture.Build(options));
    float intensity = 0.0f;
    REQUIRE(fixture.Edit<DirectionalLightComponent>(
        fixture.box.light, [&](DirectionalLightComponent& light) noexcept -> Result<void> {
            intensity = light.Intensity();
            if (auto turned = light.SetRelativeRotation(
                    Rotator<double>(SunsetPitch, 0.0, 0.0).ToQuaternion());
                !turned) {
                return turned;
            }

            return light.SetAtmosphereSunLight(true);
        }));
    BakeExtractResult without;
    REQUIRE(fixture.Extract(without).IsOk());
    REQUIRE(without.scene.lights.Size() == 1);
    const LinearColor base = without.scene.lights[0].color;

    World& world = fixture.GetWorld();
    SpawnParams params;
    params.level = fixture.scene.level;
    auto actor = world.SpawnActor<Actor>(params);
    REQUIRE(static_cast<bool>(actor));
    auto component = world.AddComponent<SkyAtmosphereComponent>(actor.Value());
    REQUIRE(static_cast<bool>(component));
    render::RenderSkyAtmosphereDesc desc;
    REQUIRE(fixture.Edit<SkyAtmosphereComponent>(component.Value(),
                                                 [&](SkyAtmosphereComponent& atmosphere) noexcept {
                                                     desc = MakeRenderSkyAtmosphereDesc(atmosphere);
                                                     return Result<void>::Success();
                                                 }));
    BakeExtractResult with;
    REQUIRE(fixture.Extract(with).IsOk());
    REQUIRE(with.scene.lights.Size() == 1);
    const BakeLight& sun = with.scene.lights[0];
    const Vec3d transmittance =
        render::ComputeSkyTransmittanceAtGround(desc, -Vec3d(sun.direction));
    CHECK(NearColor(sun.color, LinearColor(base.r * static_cast<float>(transmittance.x),
                                           base.g * static_cast<float>(transmittance.y),
                                           base.b * static_cast<float>(transmittance.z), base.a)));
    // 해가 낮으면 파랑이 빨강보다 많이 줄어든다.
    CHECK(sun.color.b / base.b < sun.color.r / base.r);
    CHECK(!(RevisionOf(with) == RevisionOf(without)));

    SpawnParams movable;
    movable.level = fixture.scene.level;
    auto other = world.SpawnActor<DirectionalLight>(movable);
    REQUIRE(static_cast<bool>(other));
    ObjectHandle otherLight;
    REQUIRE(fixture.Edit<Actor>(other.Value(), [&](Actor& value) noexcept {
        otherLight = value.RootComponent();
        return Result<void>::Success();
    }));
    REQUIRE(fixture.Edit<DirectionalLightComponent>(
        otherLight, [&](DirectionalLightComponent& light) noexcept -> Result<void> {
            light.SetMobility(ComponentMobility::Movable);
            if (auto bright = light.SetIntensity(intensity * BrighterScale); !bright) {
                return bright;
            }

            return light.SetAtmosphereSunLight(true);
        }));
    BakeExtractResult replaced;
    REQUIRE(fixture.Extract(replaced).IsOk());
    REQUIRE(replaced.scene.lights.Size() == 1);
    CHECK(NearColor(replaced.scene.lights[0].color, base));
}

// 14.10.7절: rect 광원의 source texture는 첫 mip의 선형 RGB와 UV 배율·offset으로 담는다. 형이
// Texture2D가 아니면 IGN030 detail 3이다.
TEST(BakeSceneExtract_RectSourceTexture) {
    const Vec2 scale(0.5f, 0.25f);
    const Vec2 offset(0.125f, 0.5f);
    for (const bool isTexture2D : {true, false}) {
        Fixture fixture;
        REQUIRE(fixture.ready);
        REQUIRE(fixture.Build());
        const Array<LinearColor> texels = isTexture2D ? IesTexels(fixture.env.allocator)
                                                      : SolidCube(fixture.env.allocator, SkySize);
        BakeTestTextureSpec spec = IesSpec(texels);
        spec.plainTexture2D = isTexture2D;
        if (!isTexture2D) {
            spec.cube = true;
            spec.size = SkySize;
            spec.slices = static_cast<uint32>(CubeFaces);
        }

        auto texture = MakeBakeTestTexture(fixture.set, Seed, spec);
        REQUIRE(static_cast<bool>(texture));
        SoftObjectRef<Object> reference(fixture.env.allocator);
        REQUIRE(reference.TryAssign(texture.Value(), "").IsOk());
        REQUIRE(fixture.Edit<RectLightComponent>(
            fixture.box.light, [&](RectLightComponent& light) noexcept -> Result<void> {
                if (auto assigned = light.SetSourceTexture(reference); !assigned) {
                    return assigned;
                }

                if (auto scaled = light.SetSourceTextureScale(scale); !scaled) {
                    return scaled;
                }

                return light.SetSourceTextureOffset(offset);
            }));
        BakeExtractResult result;
        REQUIRE(fixture.Extract(result).IsOk());
        PrintDiagnostics(result);
        if (!isTexture2D) {
            CHECK(result.status == BakeExtractStatus::Blocked);
            CHECK(HasDiagnosticKind(result, IgnisDiagnosticCode::ReferencedTextureMissing, 3,
                                    IgnisDiagnosticSeverity::Error,
                                    fixture.KeyOf(fixture.box.light)));
            continue;
        }

        CHECK(result.status == BakeExtractStatus::Ok);
        REQUIRE(result.scene.lights.Size() == 1);
        REQUIRE(result.scene.lights[0].sourceTexture.HasValue());
        const BakeLightImage& image = result.scene.lights[0].sourceTexture.Value();
        CHECK(image.width == IesSize && image.height == IesSize);
        CHECK(image.scale.x == scale.x && image.scale.y == scale.y);
        CHECK(image.offset.x == offset.x && image.offset.y == offset.y);
        REQUIRE(image.texels.Size() == texels.Size());
        for (usize index = 0; index < texels.Size(); ++index) {
            CHECK(
                NearVector(image.texels[index], texels[index].r, texels[index].g, texels[index].b));
        }
    }
}

// 14.8.7절: IES에 TextureLightProfile이 아닌 Texture2D·cube 크기 상한을 넘는 cubemapResolution은
// IGN030이다. profile이 null이면 InvalidArgument다.
TEST(BakeSceneExtract_TextureLimits) {
    {
        Fixture fixture;
        REQUIRE(fixture.ready);
        CornellBoxOptions options;
        options.skyLight = true;
        REQUIRE(fixture.Build(options));
        const Array<LinearColor> texels = SolidCube(fixture.env.allocator, SkySize);
        auto cube = MakeBakeTestTexture(fixture.set, Seed, CubeSpec(texels, SkySize));
        REQUIRE(static_cast<bool>(cube));
        // 6 t² × 16 byte가 4 GiB를 넘는 한 변이다.
        constexpr int32 TooLarge = 8192;
        REQUIRE(fixture.UseSkyCube(cube.Value(), 0.0f, TooLarge));
        BakeExtractResult result;
        REQUIRE(fixture.Extract(result).IsOk());
        CHECK(result.status == BakeExtractStatus::Blocked);
        CHECK(HasDiagnostic(result, IgnisDiagnosticCode::ReferencedTextureMissing, 1,
                            IgnisDiagnosticSeverity::Error, fixture.KeyOf(fixture.box.sky)));
    }

    {
        Fixture fixture;
        REQUIRE(fixture.ready);
        REQUIRE(fixture.Build());
        const Array<LinearColor> texels = IesTexels(fixture.env.allocator);
        BakeTestTextureSpec spec = IesSpec(texels);
        spec.plainTexture2D = true;
        auto plain = MakeBakeTestTexture(fixture.set, Seed, spec);
        REQUIRE(static_cast<bool>(plain));
        REQUIRE(fixture.UseIes(plain.Value()));
        BakeExtractResult result;
        REQUIRE(fixture.Extract(result).IsOk());
        CHECK(result.status == BakeExtractStatus::Blocked);
        CHECK(HasDiagnostic(result, IgnisDiagnosticCode::ReferencedTextureMissing, 2,
                            IgnisDiagnosticSeverity::Error, fixture.KeyOf(fixture.box.light)));
    }

    {
        Fixture fixture;
        REQUIRE(fixture.ready);
        REQUIRE(fixture.Build());
        BakeExtractOptions options;
        options.packages = &fixture.set;
        BakeExtractResult result;
        auto extracted = ExtractBakeScene(fixture.GetWorld(), options, result);
        REQUIRE(!extracted);
        CHECK(extracted.Error() == ErrorCode::InvalidArgument);
    }
}

// 14.8.7절: scheduler가 있으면 텍스처 단위로 나눠 돌고 결과는 없을 때와 같다.
TEST(BakeSceneExtract_TextureScheduler) {
    Fixture fixture;
    REQUIRE(fixture.ready);
    CornellBoxOptions options;
    options.skyLight = true;
    REQUIRE(fixture.Build(options));
    const Array<LinearColor> cubeTexels = PositionCube(fixture.env.allocator, SkySize);
    auto cube = MakeBakeTestTexture(fixture.set, Seed, CubeSpec(cubeTexels, SkySize));
    REQUIRE(static_cast<bool>(cube));
    const Array<LinearColor> iesTexels = IesTexels(fixture.env.allocator);
    auto ies = MakeBakeTestTexture(fixture.set, Seed, IesSpec(iesTexels));
    REQUIRE(static_cast<bool>(ies));
    REQUIRE(fixture.UseSkyCube(cube.Value(), QuarterTurn, static_cast<int32>(SmallSkyTarget)));
    REQUIRE(fixture.UseIes(ies.Value()));
    BakeExtractResult serial;
    REQUIRE(fixture.Extract(serial).IsOk());
    WorkerScheduler workers(fixture.env.allocator);
    WorkerSchedulerConfig config;
    config.workerCount = TestWorkerCount;
    REQUIRE(workers.Start(config));
    BakeExtractOptions parallel = fixture.Options();
    parallel.scheduler = &workers;
    BakeExtractResult split;
    REQUIRE(ExtractBothWays(fixture.GetWorld(), parallel, split, fixture.cache).IsOk());
    REQUIRE(workers.Shutdown());
    REQUIRE(serial.scene.sky.HasValue() && split.scene.sky.HasValue());
    const Array<LinearColor>& a = serial.scene.sky.Value().faces;
    const Array<LinearColor>& b = split.scene.sky.Value().faces;
    REQUIRE(a.Size() == b.Size());
    bool same = true;
    for (usize index = 0; index < a.Size() && same; ++index) {
        same = a[index] == b[index];
    }

    CHECK(same);
    REQUIRE(split.scene.lights.Size() == 1 && split.scene.lights[0].iesProfile.HasValue());
    const Array<float>& serialIes = serial.scene.lights[0].iesProfile.Value().values;
    const Array<float>& splitIes = split.scene.lights[0].iesProfile.Value().values;
    REQUIRE(serialIes.Size() == splitIes.Size());
    for (usize index = 0; index < serialIes.Size(); ++index) {
        CHECK(serialIes[index] == splitIes[index]);
    }
}

// 14.8.7절: 추출한 Cornell box(하늘 cube·IES 포함)를 WriteBakeScene → ReadBakeScene하면 같은
// 장면이다(revision이 같다 — IG3c 파일과 IG3d 추출 연결).
TEST(BakeSceneExtract_SceneFileRoundTrip) {
    Fixture fixture;
    REQUIRE(fixture.ready);
    CornellBoxOptions options;
    options.skyLight = true;
    REQUIRE(fixture.Build(options));
    const Array<LinearColor> cubeTexels = SolidCube(fixture.env.allocator, SkySize);
    auto cube = MakeBakeTestTexture(fixture.set, Seed, CubeSpec(cubeTexels, SkySize));
    REQUIRE(static_cast<bool>(cube));
    const Array<LinearColor> iesTexels = IesTexels(fixture.env.allocator);
    auto ies = MakeBakeTestTexture(fixture.set, Seed, IesSpec(iesTexels));
    REQUIRE(static_cast<bool>(ies));
    REQUIRE(fixture.UseSkyCube(cube.Value(), QuarterTurn, static_cast<int32>(SkySize)));
    REQUIRE(fixture.UseIes(ies.Value()));
    BakeExtractResult result;
    REQUIRE(fixture.Extract(result).IsOk());
    PrintDiagnostics(result);
    REQUIRE(result.status == BakeExtractStatus::Ok);

    Array<uint8> bytes(fixture.env.allocator);
    REQUIRE(WriteBakeScene(result.scene, bytes).IsOk());
    BakeScene loaded(fixture.env.allocator);
    REQUIRE(ReadBakeScene(bytes.View(), loaded).IsOk());
    auto revision = BakeSceneRevision(loaded);
    REQUIRE(static_cast<bool>(revision));
    CHECK(revision.Value() == RevisionOf(result));
    CHECK(loaded.instances.Size() == CornellInstances);
    REQUIRE(loaded.sky.HasValue());
    CHECK(loaded.sky.Value().resolution == SkySize);
    REQUIRE(loaded.lights.Size() == 1);
    CHECK(loaded.lights[0].iesProfile.HasValue());
}

namespace {

// ISM 시험 자리(cm — Cornell box에서 +X로 멀리)와 인스턴스 축척·지역 자리다. 셋째 인스턴스는
// X 축척이 음수(거울)다.
constexpr Vec3d IsmLocation(3000.0, 0.0, 0.0);
constexpr double IsmScale = 10.0;
constexpr usize IsmInstanceCount = 3;
constexpr Vec3d IsmOffsets[IsmInstanceCount] = {Vec3d(0.0, 0.0, 0.0), Vec3d(100.0, 0.0, 0.0),
                                                Vec3d(0.0, 100.0, 0.0)};
constexpr usize MirroredInstance = 2;

// 비균일 scale 컴포넌트(X 2배) 아래 yaw 45° 인스턴스의 손 계산 행렬이다. 곱의 행은
// X = (2c, s, 0), Y = (−2s, c, 0)(c = s = √½)이고, Gram-Schmidt가 Y −= (Y·X / X·X)X = Y + 0.6X로
// shear를 없앤다: X = (√2, √½, 0), Y = (−0.4√2, 1.6√½, 0), Z = (0, 0, 1).
constexpr double ShearYaw = 45.0;
constexpr Vec3d ShearComponentScale(2.0, 1.0, 1.0);
constexpr float Sqrt2 = 1.41421356f;
constexpr float SqrtHalf = 0.70710678f;
constexpr float ShearAxisYX = -0.4f * Sqrt2;
constexpr float ShearAxisYY = 1.6f * SqrtHalf;

// ISM 시험의 다른 메시(원본 LOD 둘 — LOD마다 라이트맵, 공유가 아님)다.
constexpr StringView LodMeshPath = "/Game/Ignis/LodCube";
constexpr uint64 LodMeshVariant = 2;
constexpr uint32 LodMeshLods = 2;

// ISM 인스턴스 지역 변환이다.
void IsmTransforms(Transform (&out)[IsmInstanceCount]) noexcept {
    for (usize index = 0; index < IsmInstanceCount; ++index) {
        const double scaleX = index == MirroredInstance ? -IsmScale : IsmScale;
        out[index] =
            Transform(Quatd::Identity(), IsmOffsets[index], Vec3d(scaleX, IsmScale, IsmScale));
    }
}

Span<const Transform> IsmSpan(const Transform (&instances)[IsmInstanceCount]) noexcept {
    return Span<const Transform>(instances, IsmInstanceCount);
}

// 키와 subIndex의 인스턴스다(LOD 무관 — 첫 것).
const BakeInstance* FindSubInstance(const BakeExtractResult& result, const LightBakeKey& key,
                                    uint32 subIndex) noexcept {
    for (const BakeInstance& instance : result.scene.instances) {
        if (instance.key == key && instance.subIndex == subIndex) {
            return &instance;
        }
    }

    return nullptr;
}

} // namespace

// 14.8.7절 IG3e1: ISM 인스턴스 셋은 가림 인스턴스 셋(subIndex 0–2, LOD 0, OccluderOnly, 할당 없음,
// 변환 = 인스턴스 × 컴포넌트, 메시는 Static 메시와 공유)이고 IGN010 detail 1이 하나다. 거울
// 인스턴스만 NegativeDeterminant다. 원점은 인스턴스 경계를 따르고, Static 메시의 할당·진단은
// 그대로다.
TEST(BakeSceneExtract_IsmOccluders) {
    Fixture fixture;
    REQUIRE(fixture.ready);
    REQUIRE(fixture.Build());
    BakeExtractResult baseline;
    REQUIRE(fixture.Extract(baseline).IsOk());

    Transform instances[IsmInstanceCount];
    IsmTransforms(instances);
    const ObjectHandle ism = fixture.SpawnIsm(fixture.scene.level, IsmLocation, IsmSpan(instances));
    REQUIRE(!ism.IsNull());
    BakeExtractResult result;
    REQUIRE(fixture.Extract(result).IsOk());
    PrintDiagnostics(result);
    CHECK(result.status == BakeExtractStatus::Ok);
    CHECK(result.scene.instances.Size() == CornellInstances + IsmInstanceCount);
    CHECK(result.scene.allocations.Size() == baseline.scene.allocations.Size());
    CHECK(result.scene.meshes.Size() == baseline.scene.meshes.Size());
    CHECK(result.diagnostics.Size() == baseline.diagnostics.Size() + 1);
    CHECK(CountCode(result, IgnisDiagnosticCode::LightmapUvOverlap) ==
          CountCode(baseline, IgnisDiagnosticCode::LightmapUvOverlap));

    const LightBakeKey key = fixture.KeyOf(ism);
    CHECK(InstanceCount(result, key) == IsmInstanceCount);
    CHECK(CountCode(result, IgnisDiagnosticCode::TargetNotBakedYet) == 1);
    CHECK(HasDiagnostic(result, IgnisDiagnosticCode::TargetNotBakedYet, 1,
                        IgnisDiagnosticSeverity::Info, key));
    const BakeInstance* floor = FindInstance(result, fixture.PartKey(CornellPart::Floor));
    REQUIRE(floor != nullptr);
    const Vec3d origin = result.scene.origin;
    for (uint32 index = 0; index < IsmInstanceCount; ++index) {
        const BakeInstance* instance = FindSubInstance(result, key, index);
        REQUIRE(instance != nullptr);
        CHECK(instance->lod == 0);
        CHECK(HasFlag(*instance, BakeInstanceFlags::OccluderOnly));
        CHECK(HasFlag(*instance, BakeInstanceFlags::CastShadow));
        CHECK(!HasFlag(*instance, BakeInstanceFlags::ForceVolumetric));
        CHECK((instance->allocation == BakeNoAllocation && instance->lightmapResolution == 0));
        CHECK(instance->mesh == floor->mesh);
        CHECK(HasFlag(*instance, BakeInstanceFlags::NegativeDeterminant) ==
              (index == MirroredInstance));
        const Vec3d world = IsmLocation + IsmOffsets[index];
        CHECK(NearVector(instance->localToWorld.translation, static_cast<float>(world.x - origin.x),
                         static_cast<float>(world.y - origin.y),
                         static_cast<float>(world.z - origin.z)));
        const float scaleX = static_cast<float>(index == MirroredInstance ? -IsmScale : IsmScale);
        CHECK(NearVector(instance->localToWorld.axisX, scaleX, 0.0f, 0.0f));
        CHECK(NearVector(instance->localToWorld.axisZ, 0.0f, 0.0f, static_cast<float>(IsmScale)));
    }

    // 멀리 둔 인스턴스로 경계 상자가 +X로 넓어져 원점이 움직인다.
    CHECK(result.scene.origin.x > baseline.scene.origin.x);
}

// 저장하지 않는 Actor(지형의 grass)는 인스턴스에도 원점에도 진단에도 들지 않는다.
TEST(BakeSceneExtract_SkipsTransientActors) {
    Fixture fixture;
    REQUIRE(fixture.ready);
    REQUIRE(fixture.Build());
    BakeExtractResult baseline;
    REQUIRE(fixture.Extract(baseline).IsOk());

    Transform instances[IsmInstanceCount];
    IsmTransforms(instances);
    const ObjectHandle grass =
        fixture.SpawnIsm(fixture.scene.level, IsmLocation, IsmSpan(instances),
                         ComponentMobility::Static, Vec3d::One(), {}, true);
    REQUIRE(!grass.IsNull());
    BakeExtractResult result;
    REQUIRE(fixture.Extract(result).IsOk());
    CHECK(result.status == BakeExtractStatus::Ok);
    CHECK(result.scene.instances.Size() == CornellInstances);
    CHECK(result.scene.origin == baseline.scene.origin);
    CHECK(result.diagnostics.Size() == baseline.diagnostics.Size());
}

// 14.8.7절 IG3e1: 행렬식은 인스턴스 world 행렬로 정한다(컴포넌트 −1 × 인스턴스 −1은 거울 아님),
// 비균일 scale 컴포넌트 아래 회전 인스턴스는 곱 → Gram-Schmidt 값이고, 컴포넌트 플래그가
// 인스턴스로 옮겨지며, 여러 LOD 메시의 ISM도 인스턴스마다 LOD 0 하나다.
TEST(BakeSceneExtract_IsmMatricesAndFlags) {
    Fixture fixture;
    REQUIRE(fixture.ready);
    REQUIRE(fixture.Build());
    Transform instances[IsmInstanceCount];
    IsmTransforms(instances);
    // 컴포넌트 X 축척 −1: 셋째(인스턴스 −1)는 거울이 아니고 나머지는 거울이다.
    const ObjectHandle mirrored =
        fixture.SpawnIsm(fixture.scene.level, IsmLocation, IsmSpan(instances),
                         ComponentMobility::Static, Vec3d(-1.0, 1.0, 1.0));
    const Transform rotated[] = {Transform(Rotator<double>(0.0, ShearYaw, 0.0).ToQuaternion(),
                                           Vec3d(0.0, 0.0, 0.0), Vec3d::One())};
    const ObjectHandle sheared =
        fixture.SpawnIsm(fixture.scene.level, IsmLocation, Span<const Transform>(rotated, 1),
                         ComponentMobility::Static, ShearComponentScale);
    BakeTestMeshSpec spec;
    spec.path = LodMeshPath;
    spec.variant = LodMeshVariant;
    spec.sourceLods = LodMeshLods;
    auto lodMesh = MakeBakeTestMesh(fixture.set, Seed, spec);
    REQUIRE(static_cast<bool>(lodMesh));
    const ObjectHandle lods =
        fixture.SpawnIsm(fixture.scene.level, IsmLocation, IsmSpan(instances),
                         ComponentMobility::Static, Vec3d::One(), lodMesh.Value());
    REQUIRE(!mirrored.IsNull());
    REQUIRE(!sheared.IsNull());
    REQUIRE(!lods.IsNull());
    REQUIRE(fixture.Edit<InstancedStaticMeshComponent>(
        lods, [](InstancedStaticMeshComponent& ism) noexcept { ism.SetCastShadow(false); }));

    BakeExtractResult result;
    REQUIRE(fixture.Extract(result).IsOk());
    PrintDiagnostics(result);
    CHECK(result.status == BakeExtractStatus::Ok);
    const LightBakeKey mirroredKey = fixture.KeyOf(mirrored);
    for (uint32 index = 0; index < IsmInstanceCount; ++index) {
        const BakeInstance* instance = FindSubInstance(result, mirroredKey, index);
        REQUIRE(instance != nullptr);
        CHECK(HasFlag(*instance, BakeInstanceFlags::NegativeDeterminant) ==
              (index != MirroredInstance));
    }

    const BakeInstance* shear = FindSubInstance(result, fixture.KeyOf(sheared), 0);
    REQUIRE(shear != nullptr);
    CHECK(NearVector(shear->localToWorld.axisX, Sqrt2, SqrtHalf, 0.0f));
    CHECK(NearVector(shear->localToWorld.axisY, ShearAxisYX, ShearAxisYY, 0.0f));
    CHECK(NearVector(shear->localToWorld.axisZ, 0.0f, 0.0f, 1.0f));
    CHECK(Near(Dot(shear->localToWorld.axisX, shear->localToWorld.axisY), 0.0f));

    const LightBakeKey lodKey = fixture.KeyOf(lods);
    CHECK(InstanceCount(result, lodKey) == IsmInstanceCount);
    for (const BakeInstance& instance : result.scene.instances) {
        if (instance.key == lodKey) {
            CHECK(instance.lod == 0);
            CHECK(!HasFlag(instance, BakeInstanceFlags::CastShadow));
        }
    }

    CHECK(CountCode(result, IgnisDiagnosticCode::TargetNotBakedYet) == 3);
}

// 14.8.7절 IG3e1: 인스턴스 0개·Movable·보이지 않는·숨긴 Actor의 ISM은 빠지고, Movable +
// ForceSurface는 들어가며, 굽기 집합 밖 ISM은 가림 인스턴스가 있고 IGN010이 없다. override 해상도가
// −1이어도 IGN004로 막지 않는다.
TEST(BakeSceneExtract_IsmInclusion) {
    Fixture fixture;
    REQUIRE(fixture.ready);
    REQUIRE(fixture.Build());
    World& world = fixture.GetWorld();
    auto other = world.CreateLevel("Other");
    REQUIRE(static_cast<bool>(other));
    Transform instances[IsmInstanceCount];
    IsmTransforms(instances);
    const ObjectHandle level = fixture.scene.level;
    const ObjectHandle empty = fixture.SpawnIsm(level, IsmLocation, Span<const Transform>());
    const ObjectHandle movable =
        fixture.SpawnIsm(level, IsmLocation, IsmSpan(instances), ComponentMobility::Movable);
    const ObjectHandle forced =
        fixture.SpawnIsm(level, IsmLocation, IsmSpan(instances), ComponentMobility::Movable);
    const ObjectHandle invisible = fixture.SpawnIsm(level, IsmLocation, IsmSpan(instances));
    const ObjectHandle hidden = fixture.SpawnIsm(level, IsmLocation, IsmSpan(instances));
    const ObjectHandle badResolution = fixture.SpawnIsm(level, IsmLocation, IsmSpan(instances));
    const ObjectHandle outside = fixture.SpawnIsm(other.Value(), IsmLocation, IsmSpan(instances));
    for (const ObjectHandle made :
         {empty, movable, forced, invisible, hidden, badResolution, outside}) {
        REQUIRE(!made.IsNull());
    }

    REQUIRE(fixture.Edit<InstancedStaticMeshComponent>(
        forced, [](InstancedStaticMeshComponent& ism) noexcept {
            ism.SetLightmapType(LightmapType::ForceSurface);
        }));
    REQUIRE(fixture.Edit<InstancedStaticMeshComponent>(
        invisible, [](InstancedStaticMeshComponent& ism) noexcept { ism.SetVisibility(false); }));
    auto owner = world.With<InstancedStaticMeshComponent>(
        hidden, [](InstancedStaticMeshComponent& ism) noexcept { return ism.GetOwner(); });
    REQUIRE(static_cast<bool>(owner));
    REQUIRE(fixture.Edit<Actor>(
        owner.Value(), [](Actor& actor) noexcept { return actor.SetActorHiddenInGame(true); }));
    REQUIRE(fixture.Edit<InstancedStaticMeshComponent>(
        badResolution,
        [](InstancedStaticMeshComponent& ism) noexcept { ism.SetOverrideLightMapRes(true); }));
    REQUIRE(fixture.RawWriteIntOn<InstancedStaticMeshComponent>(
        badResolution, "overriddenLightMapRes", NegativeResolution));

    const ObjectHandle levels[] = {level};
    BakeExtractResult result;
    REQUIRE(fixture.Extract(result, levels).IsOk());
    PrintDiagnostics(result);
    CHECK(result.status == BakeExtractStatus::Ok);
    CHECK(CountCode(result, IgnisDiagnosticCode::LightmapResolutionOutOfRange) == 0);
    CHECK(InstanceCount(result, fixture.KeyOf(empty)) == 0);
    CHECK(InstanceCount(result, fixture.KeyOf(movable)) == 0);
    CHECK(InstanceCount(result, fixture.KeyOf(invisible)) == 0);
    CHECK(InstanceCount(result, fixture.KeyOf(hidden)) == 0);
    CHECK(InstanceCount(result, fixture.KeyOf(forced)) == IsmInstanceCount);
    CHECK(InstanceCount(result, fixture.KeyOf(badResolution)) == IsmInstanceCount);
    CHECK(InstanceCount(result, fixture.KeyOf(outside)) == IsmInstanceCount);
    const BakeInstance* occluder = FindSubInstance(result, fixture.KeyOf(outside), 0);
    REQUIRE(occluder != nullptr);
    CHECK(HasFlag(*occluder, BakeInstanceFlags::OccluderOnly));
    CHECK(occluder->allocation == BakeNoAllocation);
    // IGN010은 굽기 집합의 들어간 ISM 둘(forced·badResolution)만이다.
    CHECK(CountCode(result, IgnisDiagnosticCode::TargetNotBakedYet) == 2);
    CHECK(HasDiagnostic(result, IgnisDiagnosticCode::TargetNotBakedYet, 1,
                        IgnisDiagnosticSeverity::Info, fixture.KeyOf(forced)));
    CHECK(HasDiagnostic(result, IgnisDiagnosticCode::TargetNotBakedYet, 1,
                        IgnisDiagnosticSeverity::Info, fixture.KeyOf(badResolution)));
}

// 14.8.7절 IG3e1: ISM만 쓰는 메시의 원본이 없으면 IGN032(object = ISM)로 막고 인스턴스·IGN010이
// 없다.
TEST(BakeSceneExtract_IsmMeshSourceMissing) {
    Fixture fixture;
    REQUIRE(fixture.ready);
    REQUIRE(fixture.Build());
    Transform instances[IsmInstanceCount];
    IsmTransforms(instances);
    const ObjectHandle ism = fixture.SpawnIsm(fixture.scene.level, IsmLocation, IsmSpan(instances),
                                              ComponentMobility::Static, Vec3d::One(), MissingMesh);
    REQUIRE(!ism.IsNull());
    BakeExtractResult result;
    REQUIRE(fixture.Extract(result).IsOk());
    PrintDiagnostics(result);
    CHECK(result.status == BakeExtractStatus::Blocked);
    const LightBakeKey key = fixture.KeyOf(ism);
    CHECK(HasDiagnostic(result, IgnisDiagnosticCode::MeshSourceUnavailable, 1,
                        IgnisDiagnosticSeverity::Error, key));
    CHECK(CountCode(result, IgnisDiagnosticCode::TargetNotBakedYet) == 0);
}

// 14.8.7절 IG3e1: Terrain component는 IG3e2 전에는 IGN010 detail 2 하나만 내고 인스턴스가 없다.
TEST(BakeSceneExtract_TerrainNotYetExtracted) {
    Fixture fixture;
    REQUIRE(fixture.ready);
    REQUIRE(fixture.Build());
    World& world = fixture.GetWorld();
    SpawnParams params;
    params.level = fixture.scene.level;
    auto terrain = world.SpawnActorDeferred<Terrain>(params);
    REQUIRE(static_cast<bool>(terrain));
    auto component = world.AddComponent<TerrainComponent>(terrain.Value());
    REQUIRE(static_cast<bool>(component));
    REQUIRE(world.FinishSpawning(terrain.Value()).IsOk());
    REQUIRE(!world.IsPendingDestroy(component.Value()));

    BakeExtractResult result;
    REQUIRE(fixture.Extract(result).IsOk());
    PrintDiagnostics(result);
    CHECK(result.status == BakeExtractStatus::Ok);
    CHECK(result.scene.instances.Size() == CornellInstances);
    CHECK(CountCode(result, IgnisDiagnosticCode::TargetNotBakedYet) == 1);
    CHECK(HasDiagnostic(result, IgnisDiagnosticCode::TargetNotBakedYet, 2,
                        IgnisDiagnosticSeverity::Info, fixture.KeyOf(component.Value())));
}

} // namespace bake_scene_extract_tests_file

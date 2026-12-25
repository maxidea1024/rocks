#include <Base/Compiler.h>
#include <TestSupport/Test.h>
#include <World/Environment/BoxReflectionCaptureComponent.generated.h>
#include <World/Environment/BoxReflectionCaptureComponent.h>
#include <World/Environment/DecalComponent.generated.h>
#include <World/Environment/DecalComponent.h>
#include <World/Environment/HeightFogComponent.generated.h>
#include <World/Environment/HeightFogComponent.h>
#include <World/Environment/HeterogeneousVolumeComponent.generated.h>
#include <World/Environment/HeterogeneousVolumeComponent.h>
#include <World/Environment/LocalFogVolumeComponent.generated.h>
#include <World/Environment/LocalFogVolumeComponent.h>
#include <World/Environment/PlaneReflectionCaptureComponent.generated.h>
#include <World/Environment/PlaneReflectionCaptureComponent.h>
#include <World/Environment/SkyAtmosphereComponent.generated.h>
#include <World/Environment/SkyAtmosphereComponent.h>
#include <World/Environment/SphereReflectionCaptureComponent.generated.h>
#include <World/Environment/SphereReflectionCaptureComponent.h>
#include <World/Environment/VolumetricCloudComponent.generated.h>
#include <World/Environment/VolumetricCloudComponent.h>
#include <World/LightBake/VolumeLightmapDensityVolumeComponent.generated.h>
#include <World/LightBake/VolumeLightmapDensityVolumeComponent.h>
#include <World/PostProcess/PostProcessAssets.generated.h>
#include <World/PostProcess/PostProcessAssets.h>
#include <World/PostProcess/PostProcessComponent.generated.h>
#include <World/PostProcess/PostProcessComponent.h>
#include <World/Tests/ComponentEditRig.h>
#include <World/Tests/ComponentEditTestSupport.h>
#include <World/World.h>

// 환경, 후처리, 굽기 밀도 필드 편집 시험이다(Docs/Design/EngineRuntime 27.9절 — CR8, ERD185):
// 필드마다 setter, 렌더 갱신, 범위 맞춤, 스파스 볼륨이 막고 함께 바꾸는 필드.
#if ROCKS_WITH_EDITOR_DATA
using namespace rocks;
namespace world_environment_edit_tests_file {

using namespace component_edit_test_support;

namespace {

// 쓸 때 읽어 Apply가 없는 필드다(Primitive의 다섯은 24.3.10절).
constexpr const char* FieldsWithoutApply[] = {"canCharacterStepUpOn_",
                                              "ignoreRadialImpulse_",
                                              "ignoreRadialForce_",
                                              "returnMaterialOnMove_",
                                              "traceComplexOnMove_",
                                              "startFrame_",
                                              "endFrame_",
                                              "destroyOwnerAfterFade_",
                                              "allowedMipLevelMin_",
                                              "allowedMipLevelMax_",
                                              "settings_",
                                              "assets_",
                                              "priority_",
                                              "blendRadius_",
                                              "blendWeight_",
                                              "postProcessEnabled_",
                                              "unbound_"};

// 렌더 항목이 있는 T를 편집하고 다시 만든 항목 수와 값 dirty 수를 돌려준다.
struct RenderChange {
    uint32 recreated = 0;
    uint32 dirty = 0;
};

template <class T, class Value>
RenderChange EditedRender(StringView field, Value value) noexcept {
    RenderChange change;
    ComponentEditRig rig;
    const bool shown = rig.ready && rig.Add<T>() && rig.Frame() && rig.scene.added == 1;
    const uint32 dirty = rig.scene.dirty;
    if (!shown || !rig.Edit(field, value) || !rig.Frame()) {
        test::RecordFailure("render item edit failed", __FILE__, __LINE__);
        return change;
    }

    change.recreated = rig.scene.added - 1;
    change.dirty = rig.scene.dirty - dirty;
    return change;
}

} // namespace

TEST(EnvironmentEdit_EveryEditFieldHasASetter) {
    ComponentEditRig rig;
    REQUIRE(rig.ready);
    CHECK(BrokenEditFields<DecalComponent>(rig, FieldsWithoutApply) == 0);
    CHECK(BrokenEditFields<HeightFogComponent>(rig) == 0);
    CHECK(BrokenEditFields<SkyAtmosphereComponent>(rig) == 0);
    CHECK(BrokenEditFields<LocalFogVolumeComponent>(rig) == 0);
    CHECK(BrokenEditFields<VolumetricCloudComponent>(rig) == 0);
    CHECK(BrokenEditFields<BoxReflectionCaptureComponent>(rig) == 0);
    CHECK(BrokenEditFields<SphereReflectionCaptureComponent>(rig) == 0);
    CHECK(BrokenEditFields<PlaneReflectionCaptureComponent>(rig) == 0);
    CHECK(BrokenEditFields<HeterogeneousVolumeComponent>(rig, FieldsWithoutApply) == 0);
    CHECK(BrokenEditFields<PostProcessComponent>(rig, FieldsWithoutApply) == 0);
    CHECK(BrokenEditFields<VolumeLightmapDensityVolumeComponent>(rig, FieldsWithoutApply) == 0);
}

TEST(EnvironmentEdit_UpdatesTheRenderItem) {
    // 값만 다시 보낸다.
    const RenderChange local = EditedRender<LocalFogVolumeComponent>("fogPhaseG", 0.5f);
    CHECK(local.recreated == 0 && local.dirty == 1);
    const RenderChange cloud = EditedRender<VolumetricCloudComponent>("layerHeight", 4.0f);
    CHECK(cloud.recreated == 0 && cloud.dirty == 1);
    const RenderChange frame = EditedRender<HeterogeneousVolumeComponent>("frame", 2.0f);
    CHECK(frame.recreated == 0 && frame.dirty == 1);
    const RenderChange capture =
        EditedRender<SphereReflectionCaptureComponent>("influenceRadius", 50.0f);
    CHECK(capture.recreated == 0 && capture.dirty == 1);
    // 정수 프레임이 그대로면 보내지 않는다.
    CHECK(EditedRender<HeterogeneousVolumeComponent>("frame", 0.5f).dirty == 0);

    // 항목을 다시 만든다.
    CHECK(EditedRender<HeightFogComponent>("settings.fogDensity", 0.5f).recreated == 1);
    CHECK(EditedRender<SkyAtmosphereComponent>("settings.atmosphereHeight", 80.0f).recreated == 1);
    CHECK(EditedRender<HeterogeneousVolumeComponent>("stepFactor", 3.0f).recreated == 1);
}

TEST(EnvironmentEdit_FogAndSkyClamp) {
    {
        ComponentEditRig rig;
        REQUIRE(rig.ready && rig.Add<HeightFogComponent>());
        using Fog = HeightFogComponent;
        CHECK(Settles<Fog>(rig, "settings.fogDensity", -1.0f, 0.0f,
                           [](const Fog& fog) noexcept { return fog.Settings().fogDensity; }));
        CHECK(Settles<Fog>(rig, "settings.fogMaxOpacity", 4.0f, 1.0f,
                           [](const Fog& fog) noexcept { return fog.Settings().fogMaxOpacity; }));
    }

    {
        ComponentEditRig rig;
        REQUIRE(rig.ready && rig.Add<SkyAtmosphereComponent>());
        REQUIRE(rig.Edit("settings.atmosphereHeight", -5.0f));
        REQUIRE(rig.Edit("settings.mieAnisotropy", 7.0f));
        CHECK(rig.Of<SkyAtmosphereComponent>([](const SkyAtmosphereComponent& sky) noexcept {
            return IsValidSkyAtmosphereSettings(sky.Settings()) &&
                   sky.Settings().atmosphereHeight > 0.0f && sky.Settings().mieAnisotropy < 1.0f;
        }));
    }

    {
        ComponentEditRig rig;
        REQUIRE(rig.ready && rig.Add<LocalFogVolumeComponent>());
        using Fog = LocalFogVolumeComponent;
        CHECK(Settles<Fog>(rig, "fogPhaseG", 2.0f, Fog::MaxFogPhaseG,
                           [](const Fog& fog) noexcept { return fog.FogPhaseG(); }));
        CHECK(Settles<Fog>(rig, "fogSortPriority", 500, Fog::MaxFogSortPriority,
                           [](const Fog& fog) noexcept { return fog.FogSortPriority(); }));
    }

    {
        ComponentEditRig rig;
        REQUIRE(rig.ready && rig.Add<VolumetricCloudComponent>());
        using Cloud = VolumetricCloudComponent;
        CHECK(Settles<Cloud>(rig, "layerHeight", 0.0f, Cloud::MinLayerHeight,
                             [](const Cloud& cloud) noexcept { return cloud.LayerHeight(); }));
        CHECK(Settles<Cloud>(
            rig, "skyLightCloudBottomOcclusion", 9.0f, 1.0f,
            [](const Cloud& cloud) noexcept { return cloud.SkyLightCloudBottomOcclusion(); }));
    }
}

TEST(EnvironmentEdit_PostProcessAndDensityClamp) {
    {
        ComponentEditRig rig;
        REQUIRE(rig.ready && rig.Add<PostProcessComponent>());
        using Volume = PostProcessComponent;
        CHECK(Settles<Volume>(rig, "blendRadius", -1.0f, 0.0f,
                              [](const Volume& volume) noexcept { return volume.BlendRadius(); }));
        CHECK(Settles<Volume>(
            rig, "settings.bloomIntensity", -2.0f, 0.0f,
            [](const Volume& volume) noexcept { return volume.Settings().bloomIntensity; }));
        CHECK(Settles<Volume>(
            rig, "settings.motionBlurAmount", 3.0f, 1.0f,
            [](const Volume& volume) noexcept { return volume.Settings().motionBlurAmount; }));
        CHECK(Settles<Volume>(
            rig, "settings.blueCorrection", 3.0f, 1.0f,
            [](const Volume& volume) noexcept { return volume.Settings().blueCorrection; }));
        CHECK(Settles<Volume>(
            rig, "assets.colorGradingIntensity", 2.5f, 1.0f,
            [](const Volume& volume) noexcept { return volume.Assets().colorGradingIntensity; }));
        CHECK(Settles<Volume>(
            rig, "assets.ambientCubemapIntensity", -1.0f, 0.0f,
            [](const Volume& volume) noexcept { return volume.Assets().ambientCubemapIntensity; }));
        REQUIRE(rig.Of<Volume>([&rig](Volume& volume) noexcept {
            PostProcessAssets assets(*rig.allocator);
            return assets.weightedBlendables.TryPushBack(WeightedBlendable(*rig.allocator)) &&
                   volume.SetAssets(assets);
        }));
        CHECK(Settles<Volume>(rig, "assets.weightedBlendables[0].weight", 7.0f, 1.0f,
                              [](const Volume& volume) noexcept {
                                  return volume.Assets().weightedBlendables[0].weight;
                              }));
    }

    // 편집한 쪽을 다른 쪽에 맞춘다.
    ComponentEditRig rig;
    REQUIRE(rig.ready && rig.Add<VolumeLightmapDensityVolumeComponent>());
    using Density = VolumeLightmapDensityVolumeComponent;
    const auto minimum = [](const Density& density) noexcept {
        return density.AllowedMipLevelMin();
    };
    const auto maximum = [](const Density& density) noexcept {
        return density.AllowedMipLevelMax();
    };
    REQUIRE(rig.Edit("allowedMipLevelMax", 2));
    CHECK(Settles<Density>(rig, "allowedMipLevelMin", 9, 2, minimum));
    CHECK(Settles<Density>(rig, "allowedMipLevelMax", 9, Density::MaxMipLevel, maximum));
    CHECK(Settles<Density>(rig, "allowedMipLevelMin", -4, 0, minimum));
}

TEST(EnvironmentEdit_DecalSizeMovesTheBounds) {
    ComponentEditRig rig;
    REQUIRE(rig.ready && rig.Add<DecalComponent>());
    const auto extent = [](const DecalComponent& decal) noexcept {
        return decal.Bounds().boxExtent.x;
    };
    const double initial = rig.Of<DecalComponent>(extent);
    EditRecorder recorder(rig);
    REQUIRE(rig.Edit("decalSize.x", 4.0 * initial));
    CHECK(rig.Of<DecalComponent>(extent) == 4.0 * initial);
    REQUIRE(recorder.Undo());
    CHECK(rig.Of<DecalComponent>(extent) == initial);
}

TEST(EnvironmentEdit_SparseVolumeOwnsTheGrid) {
    ComponentEditRig rig;
    REQUIRE(rig.ready && rig.Add<HeterogeneousVolumeComponent>());
    using Volume = HeterogeneousVolumeComponent;
    CHECK(rig.CanEdit("volumeResolution") && rig.CanEdit("frameTransform"));
    CHECK(Settles<Volume>(rig, "stepFactor", -1.0f, Volume::MinEditedFactor,
                          [](const Volume& volume) noexcept { return volume.StepFactor(); }));
    REQUIRE(rig.Of<Volume>([](Volume& volume) noexcept {
        HeterogeneousVolumeSparseVolumeInfo info;
        info.sparseVolumeTexture = AssetId{Guid{1, 2}};
        info.volumeResolution = IntVec3(32, 16, 8);
        info.frameCount = 8;
        return volume.ApplySparseVolumeTexture(&info).IsOk();
    }));
    CHECK(!rig.CanEdit("volumeResolution") && !rig.CanEdit("frameTransform"));

    // 시작 프레임이 지금 프레임을 옮기고, undo는 둘 다 되돌린다.
    const auto frame = [](const Volume& volume) noexcept { return volume.Frame(); };
    const auto start = [](const Volume& volume) noexcept { return volume.StartFrame(); };
    CHECK(Settles<Volume>(rig, "frame", 90.0f, 7.0f, frame));
    REQUIRE(rig.Edit("frame", 1.0f));
    EditRecorder recorder(rig);
    REQUIRE(rig.Edit("startFrame", 3.0f));
    CHECK(recorder.ready && recorder.count == 2);
    CHECK(rig.Of<Volume>(frame) == 3.0f);
    REQUIRE(recorder.Undo());
    CHECK(rig.Of<Volume>(frame) == 1.0f && rig.Of<Volume>(start) == 0.0f);
}

} // namespace world_environment_edit_tests_file
#endif

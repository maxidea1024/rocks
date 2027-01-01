#include "RenderScenePreviewTestSupport.h"

#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <WorldIntegration/Rendering/RenderSceneStaticLighting.h>

// 미리보기가 켜진 동안 장면이 바뀌는 시험이다(Docs/Design/Ignis 14.20.6절): 늦게 온 볼륨, 되살아난
// 광원, Mobility 변경, 내려가는 Level, 굽지 않는 Level의 새 자료, 연결의 할당 실패.
#if ROCKS_WITH_EDITOR_DATA

using namespace rocks;
namespace render_scene_lightmap_preview_change_tests {

using namespace rocks::render_scene_preview_test;

// frames 프레임 동안 화면이 미리보기를 벗어나지 않고 물체를 다시 놓지도 않는다.
bool StaysPreviewed(PreviewRig& rig, uint32 frames) noexcept {
    const uint32 before = rig.replacements;
    for (uint32 frame = 0; frame < frames; ++frame) {
        if (!rig.Advance() || !rig.IsShown() || !rig.LooksPreviewed() ||
            rig.replacements != before) {
            return false;
        }
    }

    return true;
}

// 볼륨 없이 켜진 뒤에 첫 볼륨이 와도 켜진 채로 준비를 기다린다. 끝내는 중에도 같다.
TEST(WorldIntegration_FirstLateVolumeKeepsPreviewShown) {
    for (const bool isFinishing : {false, true}) {
        AssetEnv env;
        REQUIRE(RegisterPreviewTypes(env));
        PreviewRig rig(env);
        REQUIRE((rig.Begin(true) && rig.Show()));
        rig.answersVolumes = false;
        rig.Preview()->SetVolume(rig.MakeVolume());
        if (isFinishing) {
            PublishedLevelLighting published;
            published.level = rig.level;
            published.publishId = LitPublishId(LitAId, 1);
            rig.lit.scene.registry->FinishPreview(
                Span<const PublishedLevelLighting>(&published, 1));
        }

        CHECK(StaysPreviewed(rig, 4));
        PreviewRig::Volume* volume = rig.LastPreviewVolume();
        REQUIRE((volume != nullptr && !volume->isUsed));
        volume->status->PublishReady();
        CHECK(StaysPreviewed(rig, 2));
        CHECK(rig.UsedVolumes(true) == 1u);
        REQUIRE(rig.Detach());
    }
}

// 구운 뒤 지운 광원이 같은 키로 돌아오면 동적으로 그리고, 그 빛이 닿는 항목은 쓰지 않는다.
TEST(WorldIntegration_PreviewBlocksRevivedLight) {
    AssetEnv env;
    REQUIRE(RegisterPreviewTypes(env));
    PreviewRig rig(env);
    REQUIRE(rig.Begin(true));
    LightBakeKey key;
    ObjectHandle lampLevel = rig.AdoptLamp(key);
    World& world = *rig.lit.scene.world;
    REQUIRE((!lampLevel.IsNull() && world.DestroyLevel(lampLevel) && world.Settle()));
    REQUIRE((rig.BeginPreview(key) && rig.CompleteInitial() && rig.AdvanceUntilShown()));
    REQUIRE((rig.LooksPreviewed() && rig.Preview()->Display().blockedEntries == 0u));

    lampLevel = rig.AdoptLampAgain();
    REQUIRE((!lampLevel.IsNull() && rig.Advance()));
    CHECK((rig.StaticLamps() == 1u && rig.atlas.IsNull()));
    CHECK(rig.Preview()->Display().blockedEntries == 1u);

    REQUIRE((world.DestroyLevel(lampLevel) && world.Settle() && rig.Advance()));
    CHECK((rig.LooksPreviewed() && rig.Preview()->Display().blockedEntries == 0u));
    REQUIRE(rig.Detach());
}

// 굽는 중에 Static 광원을 Movable로 바꾸면 동적으로 그리므로 그 빛이 닿는 항목은 쓰지 않는다.
TEST(WorldIntegration_PreviewFollowsLightMobility) {
    AssetEnv env;
    REQUIRE(RegisterPreviewTypes(env));
    PreviewRig rig(env);
    REQUIRE((rig.Begin(true) && rig.Show()));
    World& world = *rig.lit.scene.world;
    const ObjectHandle lamp = rig.lit.scene.FindComponent(rig.spec.lightKey);
    for (const ComponentMobility mobility :
         {ComponentMobility::Movable, ComponentMobility::Static}) {
        const bool isStatic = mobility == ComponentMobility::Static;
        REQUIRE(world.With<SceneComponent>(
            lamp, [mobility](SceneComponent& value) noexcept { value.SetMobility(mobility); }));
        REQUIRE((world.Tick(1.0 / 60.0) && rig.Advance() && rig.IsShown()));
        CHECK(rig.atlas.IsNull() == !isStatic);
        CHECK(rig.Preview()->Display().blockedEntries == (isStatic ? 0u : 1u));
        CHECK(rig.lights.Size() == (isStatic ? 1u : 2u));
    }

    CHECK(rig.LooksPreviewed());
    REQUIRE(rig.Detach());
}

// 내려가는 Level의 광원도 켜고 끄는 packet을 함께 따른다. 구운 그림자를 쥔 채 남으면 미리보기
// 물체에서 그 빛이 사라진다.
TEST(WorldIntegration_LeavingLevelFollowsPreview) {
    AssetEnv env;
    REQUIRE(RegisterPreviewTypes(env));
    PreviewRig rig(env);
    REQUIRE((rig.Begin(true) && rig.BeginPreview() && WriteWholePreview(*rig.Preview())));
    for (uint32 frame = 0; frame < 4; ++frame) {
        REQUIRE(rig.Advance());
    }

    World& world = *rig.lit.scene.world;
    REQUIRE((world.DestroyLevel(rig.otherLevel) && world.HasLevel(rig.otherLevel)));
    REQUIRE((rig.Advance() && rig.UsesBakedShadow() && !rig.IsShown()));
    rig.Preview()->CompleteInitial({});
    REQUIRE((rig.Advance() && rig.IsShown() && world.HasLevel(rig.otherLevel)));
    CHECK((rig.LooksPreviewed() && rig.lights.Size() == 1u));
    REQUIRE((world.Settle() && rig.Advance()));
    CHECK((rig.LooksPreviewed() && rig.lights.IsEmpty()));
    REQUIRE(rig.Detach());
}

// 저품질로 게시된 Level을 다시 구우면 미리보기는 고품질이다. Stationary sky light를 라이트맵이
// 담았다고 보면 빛이 빠진다.
TEST(WorldIntegration_PreviewHidesLowQualityLighting) {
    AssetEnv env;
    REQUIRE(RegisterPreviewTypes(env));
    PreviewRig rig(env);
    rig.isPublishedLowQuality = true;
    rig.skyMobility = ComponentMobility::Stationary;
    REQUIRE(rig.Begin(true));
    REQUIRE((!rig.atlas.IsNull() && rig.diffuse == render::RenderSkyLightDiffuse::BakedInLightmap));
    REQUIRE(rig.Show());
    CHECK(rig.diffuse == render::RenderSkyLightDiffuse::OccludedInLightmap);
    rig.lit.scene.registry->EndPreview();
    REQUIRE(rig.Advance());
    CHECK(rig.diffuse == render::RenderSkyLightDiffuse::BakedInLightmap);
    REQUIRE(rig.Detach());
}

// 굽지 않는 Level의 자료는 켜진 동안에도 화면에 있다. 바뀌면 반사 capture가 다시 찍게 알린다.
TEST(WorldIntegration_PreviewReportsOtherLevelChanges) {
    AssetEnv env;
    REQUIRE(RegisterPreviewTypes(env));
    PreviewRig rig(env);
    REQUIRE((rig.Begin(true) && rig.lit.subsystem->AttachConnection(nullptr)));
    World& world = *rig.lit.scene.world;
    LevelLightingRegistry& registry = *rig.lit.scene.registry;
    RenderSceneStaticLighting lighting(rig.lit.allocator);
    const auto prepare = [&]() noexcept {
        const RenderSceneLightingChange change = lighting.Prepare(world, *rig.lit.connection);
        CHECK(rig.lit.Frame(rig.frame));
        return change.usedLevels;
    };
    (void)prepare();
    REQUIRE((rig.BeginPreview() && rig.CompleteInitial()));
    for (uint32 frame = 0; frame < 4; ++frame) {
        (void)prepare();
    }

    REQUIRE((rig.IsShown() && !prepare()));
    LitSpec spec = rig.otherSpec;
    spec.round = 1;
    LitVersion next;
    for (const uint64 texture :
         {LitNextTextureIds[0], LitNextTextureIds[2], LitNextTextureIds[3]}) {
        SetTextureState(rig.lit.resources, texture, TextureRenderState::Ready);
    }

    REQUIRE((next.Write(spec) && rig.lit.scene.Save(next.scene, {spec.id}) &&
             rig.lit.scene.SettleChanges() && registry.UpdateValidity()));
    CHECK((prepare() && rig.IsShown()));
    CHECK(!prepare());
    lighting.Clear(&world, *rig.lit.connection);
}

// 연결의 어느 할당이 실패해도 앞 조명이 남거나 미리보기가 온전히 켜지고, 잡은 것은 모두 돌려준다.
TEST(WorldIntegration_PreviewSurvivesConnectionFailures) {
    AssetEnv env;
    REQUIRE(RegisterPreviewTypes(env));
    SystemAllocator system;
    FailingAllocator allocator(system);
    PreviewRig rig(env);
    rig.lit.connectionAllocator = &allocator;
    REQUIRE((rig.Begin(true) && rig.lit.subsystem->AttachConnection(nullptr)));
    World& world = *rig.lit.scene.world;
    const ObjectHandle mesh = rig.lit.scene.FindComponent(rig.spec.instanceKey);
    bool hasFailed = true;
    uint32 failures = 0;
    uint32 shown = 0;
    for (uint64 failAt = 1; hasFailed; ++failAt) {
        RenderSceneStaticLighting lighting(rig.lit.allocator);
        (void)lighting.Prepare(world, *rig.lit.connection);
        REQUIRE((rig.lit.Frame(rig.frame) && lighting.HasUsedLevels()));
        REQUIRE((rig.BeginPreview() && rig.CompleteInitial()));
        allocator.allocations = 0;
        allocator.failAt = failAt;
        for (uint32 frame = 0; frame < 8; ++frame) {
            (void)lighting.Prepare(world, *rig.lit.connection);
            // 실패한 프레임은 다음에 다시 만든다.
            (void)rig.lit.Frame(rig.frame);
        }

        hasFailed = allocator.allocations >= failAt;
        failures += hasFailed ? 1u : 0u;
        allocator.failAt = 0;
        const RenderSceneInstanceLighting found =
            lighting.FindInstance(world, mesh, 0, 0, MeshAsset);
        const LightmapPreviewDisplay& display = rig.Preview()->Display();
        CHECK(display.isShown == (display.error == ErrorCode::None));
        CHECK(RenderSceneStaticLighting::IsPreviewed(found) == display.isShown);
        CHECK(!found.desc.atlas.IsNull());
        CHECK((!display.isShown || rig.Preview()->ChangedBlocks() == 0u));
        shown += display.isShown ? 1u : 0u;
        lighting.Clear(&world, *rig.lit.connection);
        rig.lit.scene.registry->EndPreview();
        REQUIRE((rig.lit.Frame(rig.frame) && rig.lit.SettleLane()));
        CHECK(rig.lit.connection->LiveLaneLightmapAtlases() == 0u);
        CHECK(rig.lit.connection->PendingReleases() == 0u);
        REQUIRE(failAt < 300u);
    }

    CHECK((failures > 3u && shown > 0u));
}

} // namespace render_scene_lightmap_preview_change_tests

#endif

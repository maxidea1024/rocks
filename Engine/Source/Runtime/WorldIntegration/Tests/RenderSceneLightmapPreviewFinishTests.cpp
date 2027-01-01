#include "RenderScenePreviewTestSupport.h"

#include <Base/Compiler.h>
#include <Base/InitializerList.h>

// 끝난 굽기의 미리보기가 게시한 판으로 바뀌는 시험이다(Docs/Design/Ignis 14.20.6절 "끄기"): 새 판의
// 텍스처와 볼륨이 준비될 때까지 켜져 있고, 굽지 않은 모습이 중간에 보이지 않으며, 오지 않는 판은
// 기다리지 않는다.
#if ROCKS_WITH_EDITOR_DATA

using namespace rocks;
namespace render_scene_lightmap_preview_finish_tests {

using namespace rocks::render_scene_preview_test;

PublishedLevelLighting PublishedAs(ObjectHandle level, uint64 id, uint64 round) noexcept {
    PublishedLevelLighting published;
    published.level = level;
    published.publishId = LitPublishId(id, round);
    return published;
}

void MakeNextTexturesReady(PreviewRig& rig, TextureRenderState first) noexcept {
    SetTextureState(rig.lit.resources, LitNextTextureIds[0], first);
    SetTextureState(rig.lit.resources, LitNextTextureIds[2], TextureRenderState::Ready);
    SetTextureState(rig.lit.resources, LitNextTextureIds[3], TextureRenderState::Ready);
}

// spec을 round번 다시 구워 저장한다.
bool SaveRebaked(PreviewRig& rig, LitVersion& version, LitSpec spec, uint64 round,
                 bool isBroken = false) noexcept {
    spec.round = round;
    spec.corrupt = isBroken;
    return version.Write(spec) && rig.lit.scene.Save(version.scene, {spec.id});
}

// 미리보기가 켜진 채 frames 프레임을 지난다.
bool StaysPreviewed(PreviewRig& rig, uint32 frames, bool settles = true) noexcept {
    for (uint32 frame = 0; frame < frames; ++frame) {
        if (!rig.Advance() || !rig.IsShown() || !rig.LooksPreviewed() ||
            !(rig.atlas == rig.previewAtlas) || (settles && !rig.lit.scene.rig.Settle())) {
            return false;
        }
    }

    return true;
}

// 다시 구운 Level과 처음 구운 Level 모두 새 텍스처가 준비된 프레임에 새 라이트맵으로 바뀐다.
TEST(WorldIntegration_PreviewHandsOverToPublishedLighting) {
    for (const bool isRebake : {true, false}) {
        AssetEnv env;
        REQUIRE(RegisterPreviewTypes(env));
        PreviewRig rig(env);
        REQUIRE(rig.Begin(isRebake));
        const render::RenderLightmapAtlasId old = rig.atlas;
        REQUIRE(rig.Show());
        const uint32 before = rig.replacements;
        LitVersion next;
        const uint64 round = isRebake ? 1 : 0;
        if (isRebake) {
            REQUIRE(SaveRebaked(rig, next, rig.spec, round));
        } else {
            REQUIRE(rig.lit.scene.world->SetLevelLightingData(rig.level, FixedId(LitAId)));
            REQUIRE(rig.lit.scene.world->SetLevelLightingData(rig.otherLevel, FixedId(LitBId)));
        }

        const PublishedLevelLighting published[] = {PublishedAs(rig.level, LitAId, round)};
        rig.lit.scene.registry->FinishPreview(Span<const PublishedLevelLighting>(published));
        // 읽기가 늦어도 켜져 있다.
        CHECK(StaysPreviewed(rig, 3, false));
        // 자료는 올라왔지만 텍스처가 아직이다.
        CHECK(StaysPreviewed(rig, 4));
        CHECK(rig.lit.scene.registry->IsRegistered(rig.level));

        if (isRebake) {
            MakeNextTexturesReady(rig, TextureRenderState::Ready);
        } else {
            MakeTexturesReady(rig.lit.resources);
        }

        REQUIRE(rig.Advance(true));
        CHECK((rig.Preview() == nullptr && rig.LooksPublished(true)));
        CHECK((!(rig.atlas == old) && rig.replacements == before + 1));
        REQUIRE((rig.Advance() && rig.replacements == before + 1 && rig.pendingLoads == 0u));
        REQUIRE(rig.Detach());
    }
}

// Level 둘을 구웠으면 마지막 것까지 기다린다.
TEST(WorldIntegration_PreviewWaitsForEveryPublishedLevel) {
    AssetEnv env;
    REQUIRE(RegisterPreviewTypes(env));
    PreviewRig rig(env);
    REQUIRE((rig.Begin(true) && rig.Show()));
    LitVersion first;
    REQUIRE(SaveRebaked(rig, first, rig.spec, 1));
    MakeNextTexturesReady(rig, TextureRenderState::Ready);
    const PublishedLevelLighting published[] = {PublishedAs(rig.level, LitAId, 1),
                                                PublishedAs(rig.otherLevel, LitBId, 1)};
    rig.lit.scene.registry->FinishPreview(Span<const PublishedLevelLighting>(published));
    CHECK(StaysPreviewed(rig, 6));
    LitVersion second;
    REQUIRE(SaveRebaked(rig, second, rig.otherSpec, 1));
    for (uint32 frame = 0; frame < 6 && rig.Preview() != nullptr; ++frame) {
        REQUIRE((rig.lit.scene.rig.Settle() && rig.Advance()));
        CHECK(!rig.atlas.IsNull());
    }

    CHECK((rig.Preview() == nullptr && rig.LooksPublished(true)));
    REQUIRE(rig.Detach());
}

// 게시한 판의 볼륨이 정해질 때까지 기다린다. 거부되어도 정해진 것이다.
TEST(WorldIntegration_PreviewWaitsForPublishedVolume) {
    for (const bool isRejected : {false, true}) {
        AssetEnv env;
        REQUIRE(RegisterPreviewTypes(env));
        PreviewRig rig(env);
        rig.hasPublishedVolume = true;
        REQUIRE((rig.Begin(true) && rig.Show()));
        rig.answersVolumes = false;
        LitVersion next;
        REQUIRE(SaveRebaked(rig, next, rig.spec, 1));
        MakeNextTexturesReady(rig, TextureRenderState::Ready);
        const PublishedLevelLighting published[] = {PublishedAs(rig.level, LitAId, 1)};
        rig.lit.scene.registry->FinishPreview(Span<const PublishedLevelLighting>(published));
        CHECK(StaysPreviewed(rig, 6));
        REQUIRE(rig.volumes.Size() == 1u);
        if (isRejected) {
            rig.volumes[0].status->PublishRejected(ErrorCode::CapacityExceeded);
        } else {
            rig.volumes[0].status->PublishReady();
        }

        REQUIRE(rig.Advance());
        CHECK((rig.Preview() == nullptr && rig.LooksPublished(true)));
        CHECK(rig.UsedVolumes(false) == (isRejected ? 0u : 1u));
        REQUIRE(rig.Detach());
    }
}

// 주 Level이 아닌 Level의 볼륨은 조각이다. 그것이 정해질 때까지도 기다린다.
TEST(WorldIntegration_PreviewWaitsForPublishedVolumePart) {
    AssetEnv env;
    REQUIRE(RegisterPreviewTypes(env));
    PreviewRig rig(env);
    rig.hasPublishedVolume = true;
    REQUIRE((rig.Begin(true) && rig.Show() && rig.volumes.Size() == 1u));
    rig.answersVolumes = false;
    LitSpec spec = rig.otherSpec;
    spec.ownVolume = true;
    spec.hasVolumeBricks = true;
    spec.isOwnVolumePart = true;
    LitVersion next;
    REQUIRE(SaveRebaked(rig, next, spec, 1));
    MakeNextTexturesReady(rig, TextureRenderState::Ready);
    const PublishedLevelLighting published[] = {PublishedAs(rig.otherLevel, LitBId, 1)};
    rig.lit.scene.registry->FinishPreview(Span<const PublishedLevelLighting>(published));
    CHECK(StaysPreviewed(rig, 6));
    REQUIRE(rig.volumes.Size() == 2u);
    rig.volumes[1].status->PublishReady();
    REQUIRE(rig.Advance());
    CHECK((rig.Preview() == nullptr && rig.LooksPublished(true) && rig.UsedVolumes(false) == 2u));
    REQUIRE(rig.Detach());
}

// 오지 않는 판은 기다리지 않는다.
TEST(WorldIntegration_PreviewEndsWithoutPublishedLighting) {
    enum class Loss : uint8 {
        TextureFails,
        LevelLeaves,
        ReadFails,
        NeverSaved
    };
    for (const Loss loss :
         {Loss::TextureFails, Loss::LevelLeaves, Loss::ReadFails, Loss::NeverSaved}) {
        AssetEnv env;
        REQUIRE(RegisterPreviewTypes(env));
        PreviewRig rig(env);
        REQUIRE(rig.Begin(true));
        const render::RenderLightmapAtlasId old = rig.atlas;
        REQUIRE(rig.Show());
        const bool isOther = loss == Loss::LevelLeaves;
        const PublishedLevelLighting published[] = {isOther ? PublishedAs(rig.otherLevel, LitBId, 1)
                                                            : PublishedAs(rig.level, LitAId, 1)};
        LevelLightingRegistry& registry = *rig.lit.scene.registry;
        registry.FinishPreview(Span<const PublishedLevelLighting>(published));
        CHECK(StaysPreviewed(rig, 3));
        LitVersion next;
        World& world = *rig.lit.scene.world;
        switch (loss) {
        case Loss::TextureFails:
            MakeNextTexturesReady(rig, TextureRenderState::Failed);
            REQUIRE(SaveRebaked(rig, next, rig.spec, 1));
            break;
        case Loss::LevelLeaves:
            REQUIRE((world.DestroyLevel(rig.otherLevel) && world.Settle()));
            break;
        case Loss::ReadFails:
            REQUIRE(SaveRebaked(rig, next, rig.spec, 1, true));
            break;
        case Loss::NeverSaved:
            for (uint32 update = 0; update < LevelLightingRegistry::MaxOutdatedUpdates; ++update) {
                REQUIRE(registry.UpdateValidity());
            }

            break;
        }

        for (uint32 frame = 0; frame < 6 && rig.Preview() != nullptr; ++frame) {
            REQUIRE((rig.lit.scene.rig.Settle() && rig.Advance()));
        }

        REQUIRE(rig.Preview() == nullptr);
        if (loss == Loss::TextureFails) {
            // 새 자료의 텍스처가 없어 굽지 않은 모습이다.
            CHECK((rig.atlas.IsNull() && rig.StaticLamps() == 1u));
        } else {
            CHECK((rig.atlas == old && rig.StaticLamps() == 0u));
        }

        REQUIRE(rig.Detach());
    }
}

// 보이지 않는 미리보기는 기다리지 않고 놓는다. 끝내던 중에 연결이 떨어지면 그때 놓는다.
TEST(WorldIntegration_UnseenPreviewEndsAtOnce) {
    AssetEnv env;
    REQUIRE(RegisterPreviewTypes(env));
    PreviewRig rig(env);
    REQUIRE((rig.Begin(true) && rig.Show()));
    LevelLightingRegistry& registry = *rig.lit.scene.registry;
    const PublishedLevelLighting published[] = {PublishedAs(rig.level, LitAId, 1)};
    const Span<const PublishedLevelLighting> levels(published);
    registry.FinishPreview(levels);
    CHECK(StaysPreviewed(rig, 2));
    // 기다리는 중에 숨긴다.
    rig.Preview()->SetHidden(true);
    REQUIRE(rig.Advance());
    CHECK((rig.Preview() == nullptr && rig.LooksPublished(true)));

    REQUIRE(rig.Show());
    registry.FinishPreview(levels);
    CHECK((rig.Preview() != nullptr && registry.IsPreviewFinishing()));
    REQUIRE(rig.Detach());
    CHECK((rig.Preview() == nullptr && !registry.IsPreviewFinishing()));

    // 연결이 없으면 켜진 적이 없다.
    REQUIRE((rig.BeginPreview() && rig.CompleteInitial()));
    registry.FinishPreview(levels);
    CHECK(rig.Preview() == nullptr);
}

} // namespace render_scene_lightmap_preview_finish_tests

#endif

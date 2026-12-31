#include "../../RenderBase/Tests/LogErrorCapture.h"
#include "RenderScenePreviewTestSupport.h"

#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <Base/NumericLimits.h>
#include <WorldIntegration/Rendering/RenderSceneStaticLighting.h>

// 굽는 동안 장면을 고쳐 다시 굽는 때에, 화면의 미리보기를 다음 미리보기로 바꾸는 규칙의 시험이다
// (Docs/Design/Ignis 14.20.9절, Renderer 30.7.15절).
#if ROCKS_WITH_EDITOR_DATA

using namespace rocks;
namespace render_scene_lightmap_preview_switch_tests {

using namespace rocks::render_scene_preview_test;
using render::testing::RecordingDevice;

// 볼륨이 있는 미리보기를 켜 두고, 거기서 Static 광원을 지운 다음 미리보기로 바꾼다. 게시한 조명이
// 없어 지운 광원은 동적으로 그려진다. 그래서 라이트맵, 광원, 볼륨이 언제 바뀌는지가 모두 보인다.
struct SwitchRig : PreviewRig {
    using PreviewRig::PreviewRig;

    bool ShowFirst(bool hasVolume = true) noexcept {
        if (!Begin(false) || !BeginPreview() ||
            !CompleteInitial(hasVolume ? MakeVolume() : SharedPtr<const LightmapPreviewVolume>{}) ||
            !AdvanceUntilShown()) {
            return false;
        }

        previewAtlas = atlas;
        firstVolume = hasVolume ? LastPreviewVolume()->id : render::RenderVolumeLightmapId{};
        return LooksFirst();
    }

    LightmapPreview* Next() noexcept {
        return lit.scene.registry->NextPreview();
    }

    bool HasFirstVolume() const noexcept {
        for (const Volume& volume : volumes) {
            if (volume.id == firstVolume) {
                return true;
            }
        }

        return false;
    }

    bool UsesFirstVolume() const noexcept {
        for (const Volume& volume : volumes) {
            if (volume.id == firstVolume) {
                return volume.isUsed;
            }
        }

        return false;
    }

    // 앞의 미리보기만으로 그려지고 있는가다.
    bool LooksFirst() const noexcept {
        return atlas == previewAtlas && LooksPreviewed() &&
               UsesFirstVolume() == !firstVolume.IsNull();
    }

    // 다음 미리보기만으로 그려지고 있는가다. 앞의 볼륨은 남아 있지 않다.
    bool LooksSecond(bool usesVolume) const noexcept {
        return !atlas.IsNull() && !(atlas == previewAtlas) && StaticLamps() == 1u &&
               !HasFirstVolume() && UsedVolumes(true) == (usesVolume ? 1u : 0u);
    }

    // 다음 것으로 바뀔 때까지 돌린다. 그동안 프레임마다 앞의 것이거나 다음 것이다.
    bool AdvanceUntilSwitched(bool usesVolume, bool isRejectedFirst = false) noexcept {
        constexpr uint32 MaximumFrames = 16;
        for (uint32 count = 0; count < MaximumFrames; ++count) {
            if (!Advance(isRejectedFirst)) {
                return false;
            }

            if (LooksSecond(usesVolume)) {
                return Next() == nullptr && IsShown();
            }

            if (!LooksFirst() || Next() == nullptr) {
                return false;
            }
        }

        return false;
    }

    // 놓은 텍스처가 모두 회수될 때까지 돌린다.
    bool SettleTextures() noexcept {
        return Advance() && lit.SettleLane() && Advance() && lit.SettleLane();
    }

    render::RenderVolumeLightmapId firstVolume;
};

// 준비하는 동안 앞의 것이 그대로이고, 한 packet에서 라이트맵, 광원, 볼륨이 함께 바뀐다. 초벌이 다
// 오지 않으면 바뀌지 않는다. 거부된 packet은 다시 온다.
TEST(WorldIntegration_NextPreviewSwitchesAtOnce) {
    for (const bool isRejected : {false, true}) {
        for (const bool hasVolume : {false, true}) {
            AssetEnv env;
            REQUIRE(RegisterPreviewTypes(env));
            SwitchRig rig(env);
            REQUIRE(rig.ShowFirst());
            LightmapPreview* next = rig.BeginNext(false);
            REQUIRE((next != nullptr && next == rig.Next()));
            for (uint32 frame = 0; frame < 4; ++frame) {
                REQUIRE(rig.Advance(isRejected));
                CHECK((rig.LooksFirst() && rig.IsShown() && !next->Display().isShown));
            }

            // 앞의 것도 아직 올라간다.
            REQUIRE(WriteWholePreview(*rig.Preview()));
            REQUIRE(rig.Complete(*next, hasVolume ? rig.MakeVolume()
                                                  : SharedPtr<const LightmapPreviewVolume>{}));
            REQUIRE(rig.AdvanceUntilSwitched(hasVolume, isRejected));
            CHECK((rig.Preview() == next && next->Display().isShown));
            REQUIRE((rig.Advance() && rig.LooksSecond(hasVolume)));
            CHECK(rig.lit.connection->LiveLaneLightmapAtlases() == 1u);

            // 다시 한 번 바꿔도 같다.
            REQUIRE(rig.SettleTextures());
            const render::RenderLightmapAtlasId second = rig.atlas;
            next = rig.BeginNext(true);
            REQUIRE((next != nullptr && rig.Complete(*next)));
            for (uint32 frame = 0; frame < 16 && rig.Next() != nullptr; ++frame) {
                REQUIRE(rig.Advance(isRejected));
            }

            CHECK((rig.LooksPreviewed() && !(rig.atlas == second)));
            CHECK(rig.UsedVolumes(true) == 0u);
            REQUIRE(rig.Detach());
        }
    }
}

// 새 볼륨은 라이트맵보다 먼저 켜지지 않고, 준비될 때까지 바꾸지 않는다. 거부되면 앞의 볼륨도 같은
// packet에서 내린다.
TEST(WorldIntegration_NextPreviewWaitsForItsVolume) {
    texture_cache_test::LogErrorCapture logs("WorldIntegration.RenderScene");
    REQUIRE(logs.started);
    for (const bool isRejected : {false, true}) {
        const uint32 warnings = logs.Warnings();
        AssetEnv env;
        REQUIRE(RegisterPreviewTypes(env));
        SwitchRig rig(env);
        REQUIRE(rig.ShowFirst());
        rig.answersVolumes = false;
        LightmapPreview* next = rig.BeginNext(false);
        REQUIRE((next != nullptr && rig.Complete(*next, rig.MakeVolume())));
        for (uint32 frame = 0; frame < 8; ++frame) {
            REQUIRE(rig.Advance());
            CHECK((rig.LooksFirst() && rig.Next() == next));
        }

        PreviewRig::Volume* volume = rig.LastPreviewVolume();
        REQUIRE((volume != nullptr && !(volume->id == rig.firstVolume) && !volume->isUsed));
        if (isRejected) {
            volume->status->PublishRejected(ErrorCode::InvalidArgument);
        } else {
            volume->status->PublishReady();
        }

        REQUIRE(rig.Advance(true));
        CHECK(rig.LooksSecond(!isRejected));
        CHECK(logs.Warnings() == warnings + (isRejected ? 1u : 0u));
        REQUIRE(rig.Detach());
    }
}

// 앞의 볼륨이 쓰는 자리 때문에 거부된 볼륨은, 바꾸는 packet에서 앞의 것을 내리며 다시 올린다. 한
// 번만 다시 올린다.
TEST(WorldIntegration_NextPreviewVolumeTakesFreedPlace) {
    texture_cache_test::LogErrorCapture logs("WorldIntegration.RenderScene");
    REQUIRE(logs.started);
    for (const bool fits : {true, false}) {
        const uint32 warnings = logs.Warnings();
        AssetEnv env;
        REQUIRE(RegisterPreviewTypes(env));
        SwitchRig rig(env);
        REQUIRE(rig.ShowFirst());
        rig.answersVolumes = false;
        LightmapPreview* next = rig.BeginNext(false);
        REQUIRE((next != nullptr && rig.Complete(*next, rig.MakeVolume())));
        const auto hasNewVolume = [&rig]() noexcept {
            const PreviewRig::Volume* volume = rig.LastPreviewVolume();
            return volume != nullptr && !(volume->id == rig.firstVolume);
        };
        for (uint32 frame = 0; frame < 8 && !hasNewVolume(); ++frame) {
            REQUIRE(rig.Advance());
        }

        REQUIRE(hasNewVolume());
        const render::RenderVolumeLightmapId refused = rig.LastPreviewVolume()->id;
        rig.LastPreviewVolume()->status->PublishRejected(ErrorCode::CapacityExceeded);
        REQUIRE(rig.Advance(true));
        // 다시 준비될 때까지는 게시된 볼륨을 쓴다.
        CHECK(rig.LooksSecond(false));
        CHECK(logs.Warnings() == warnings);
        REQUIRE((hasNewVolume() && !(rig.LastPreviewVolume()->id == refused)));
        if (fits) {
            rig.LastPreviewVolume()->status->PublishReady();
        } else {
            rig.LastPreviewVolume()->status->PublishRejected(ErrorCode::CapacityExceeded);
        }

        REQUIRE((rig.Advance() && rig.Advance()));
        CHECK(rig.LooksSecond(fits));
        CHECK((rig.LastPreviewVolume() != nullptr) == fits);
        CHECK(logs.Warnings() == warnings + (fits ? 0u : 1u));
        REQUIRE(rig.Detach());
    }
}

// 앞의 것이 볼륨을 잇는 중이어도 다음 볼륨이 밀리지 않고, 준비 중인 볼륨은 더 새것에 자리를 준다.
TEST(WorldIntegration_NextPreviewVolumeDropsOldSuccessor) {
    AssetEnv env;
    REQUIRE(RegisterPreviewTypes(env));
    SwitchRig rig(env);
    REQUIRE(rig.ShowFirst());
    rig.answersVolumes = false;
    rig.Preview()->SetVolume(rig.MakeVolume());
    REQUIRE((rig.Advance() && rig.volumes.Size() == 2u));
    LightmapPreview* next = rig.BeginNext(false);
    REQUIRE((next != nullptr && rig.Complete(*next, rig.MakeVolume())));
    for (uint32 frame = 0; frame < 8; ++frame) {
        REQUIRE(rig.Advance());
        CHECK((rig.LooksFirst() && rig.volumes.Size() == 2u));
    }

    // 다음 것의 볼륨 둘과 화면의 것이다. 셋째는 둘째에게 자리를 받는다.
    const render::RenderVolumeLightmapId waiting = rig.LastPreviewVolume()->id;
    next->SetVolume(rig.MakeVolume());
    REQUIRE((rig.Advance() && rig.Advance() && rig.volumes.Size() == 3u));
    CHECK(rig.LooksFirst());
    next->SetVolume(rig.MakeVolume());
    REQUIRE((rig.Advance() && rig.Advance() && rig.volumes.Size() == 3u));
    for (PreviewRig::Volume& volume : rig.volumes) {
        if (volume.id == waiting) {
            volume.status->PublishReady();
        }
    }

    REQUIRE(rig.Advance());
    CHECK(rig.LooksSecond(true));
    REQUIRE(rig.Detach());
}

// 화면의 것이 잇던 볼륨을 다음 것에 내준 뒤 다음 것이 바뀌지 않고 없어지면, 그 볼륨을 다시 올린다.
TEST(WorldIntegration_PreviewTakesBackItsVolume) {
    for (const bool isReplaced : {false, true}) {
        AssetEnv env;
        REQUIRE(RegisterPreviewTypes(env));
        SwitchRig rig(env);
        REQUIRE(rig.ShowFirst());
        rig.answersVolumes = false;
        rig.Preview()->SetVolume(rig.MakeVolume());
        REQUIRE((rig.Advance() && rig.volumes.Size() == 2u));
        const render::RenderVolumeLightmapId yielded = rig.LastPreviewVolume()->id;
        auto cancel = CancelSource::Create(env.allocator);
        REQUIRE(cancel);
        rig.cancel = cancel.Value().Token();
        LightmapPreview* next = rig.BeginNext(false);
        REQUIRE((next != nullptr && rig.Complete(*next, rig.MakeVolume())));
        for (uint32 frame = 0; frame < 8; ++frame) {
            REQUIRE(rig.Advance());
            CHECK((rig.LooksFirst() && rig.volumes.Size() == 2u));
        }

        // 다음 것의 볼륨이 있는 동안에는 되찾지 않는다.
        const render::RenderVolumeLightmapId taken = rig.LastPreviewVolume()->id;
        REQUIRE((!(taken == yielded) && !(taken == rig.firstVolume)));
        if (isReplaced) {
            REQUIRE(rig.BeginNext(false) != nullptr);
        } else {
            cancel.Value().Cancel();
        }

        REQUIRE((rig.Advance() && rig.Advance() && rig.LooksFirst()));
        PreviewRig::Volume* volume = rig.LastPreviewVolume();
        REQUIRE((volume != nullptr && !(volume->id == rig.firstVolume)));
        CHECK((!(volume->id == yielded) && !(volume->id == taken) && rig.volumes.Size() == 2u));
        const render::RenderVolumeLightmapId back = volume->id;
        volume->status->PublishReady();
        REQUIRE((rig.Advance() && rig.Advance()));
        volume = rig.LastPreviewVolume();
        CHECK((volume != nullptr && volume->id == back && volume->isUsed));
        CHECK((!rig.HasFirstVolume() && rig.volumes.Size() == 1u && rig.IsShown()));
        REQUIRE(rig.Detach());
    }
}

// 준비하는 동안 또 바꾸면 앞에 준비하던 것을 놓고 새로 준비한다. 화면은 그대로다.
TEST(WorldIntegration_NextPreviewIsReplaced) {
    AssetEnv env;
    REQUIRE(RegisterPreviewTypes(env));
    SwitchRig rig(env);
    REQUIRE(rig.ShowFirst());
    LightmapPreview* dropped = rig.BeginNext(true);
    REQUIRE(dropped != nullptr);
    for (uint32 frame = 0; frame < 4; ++frame) {
        REQUIRE((rig.Advance() && rig.LooksFirst()));
    }

    CHECK(rig.lit.connection->LiveLaneLightmapAtlases() == 2u);
    LightmapPreview* next = rig.BeginNext(false);
    REQUIRE((next != nullptr && rig.Complete(*next, rig.MakeVolume())));
    REQUIRE((rig.Advance() && rig.LooksFirst()));
    // 놓은 텍스처가 회수되기 전에는 새것을 만들지 않는다.
    CHECK(rig.lit.connection->LiveLaneLightmapAtlases() == 1u);
    REQUIRE((rig.lit.SettleLane() && rig.AdvanceUntilSwitched(true)));
    CHECK(rig.Preview() == next);
    REQUIRE(rig.Detach());
}

// 숨긴 동안에도 바뀌고, 다시 보이면 새것이 보인다.
TEST(WorldIntegration_NextPreviewSwitchesWhileHidden) {
    AssetEnv env;
    REQUIRE(RegisterPreviewTypes(env));
    SwitchRig rig(env);
    REQUIRE(rig.ShowFirst());
    LightmapPreview* next = rig.BeginNext(false);
    REQUIRE(next != nullptr);
    rig.Preview()->SetHidden(true);
    next->SetHidden(true);
    REQUIRE((rig.Advance() && rig.LooksPublished(false) && rig.UsedVolumes(true) == 0u));
    REQUIRE(rig.Complete(*next, rig.MakeVolume()));
    for (uint32 frame = 0; frame < 16 && rig.Next() != nullptr; ++frame) {
        REQUIRE(rig.Advance());
        CHECK((rig.LooksPublished(false) && rig.UsedVolumes(true) == 0u));
    }

    REQUIRE((rig.Preview() == next && !rig.IsShown()));
    next->SetHidden(false);
    REQUIRE(rig.Advance());
    CHECK((rig.IsShown() && rig.LooksSecond(true)));
    REQUIRE(rig.Detach());
}

// 둘이 상한에 들지 않으면 앞의 것을 먼저 끈다. 앞의 텍스처가 회수된 뒤에 새것을 만들고, 그동안은
// 게시된 조명이다.
TEST(WorldIntegration_NextPreviewWaitsForMemory) {
    AssetEnv env;
    REQUIRE(RegisterPreviewTypes(env));
    SwitchRig rig(env);
    REQUIRE(rig.ShowFirst());
    const uint64 bytes = LightmapPreview::ImageBytes(rig.Preview()->Desc());
    LightmapPreview* next = rig.BeginNext(false, bytes * 2 - 1);
    REQUIRE((next != nullptr && rig.Preview() == next && rig.Next() == nullptr));
    REQUIRE((rig.Complete(*next, rig.MakeVolume()) && rig.Advance()));
    CHECK((rig.LooksPublished(false) && rig.UsedVolumes(true) == 0u));
    CHECK(rig.lit.connection->LiveLaneLightmapAtlases() == 0u);
    REQUIRE((rig.lit.SettleLane() && rig.AdvanceUntilShown()));
    CHECK(rig.LooksSecond(true));
    REQUIRE(rig.Detach());
}

// 다음 것의 텍스처를 만들지 못하면 앞의 것을 끄고 한 번 더 해 본다. 그래도 안 되면 까닭을 남기고
// 게시된 조명으로 돌아간다.
TEST(WorldIntegration_NextPreviewRetriesFailedTextures) {
    texture_cache_test::LogErrorCapture logs("WorldIntegration.RenderScene");
    REQUIRE(logs.started);
    for (const bool recovers : {true, false}) {
        const uint32 warnings = logs.Warnings();
        AssetEnv env;
        REQUIRE(RegisterPreviewTypes(env));
        SwitchRig rig(env);
        REQUIRE((rig.ShowFirst() && rig.lit.Settle()));
        rig.lit.device.SetCreateTextureError(ErrorCode::OutOfMemory);
        LightmapPreview* next = rig.BeginNext(false);
        REQUIRE((next != nullptr && rig.Complete(*next, rig.MakeVolume())));
        for (uint32 frame = 0; frame < 16 && rig.Next() != nullptr; ++frame) {
            CHECK(rig.LooksFirst());
            REQUIRE((rig.Advance() && rig.lit.SettleLane()));
        }

        // 앞의 것이 비운 메모리로 만들 수 있는 장치다.
        REQUIRE((rig.Preview() == next && !rig.IsShown() && rig.LooksPublished(false)));
        CHECK((next->Display().error == ErrorCode::None && logs.Warnings() == warnings));
        rig.lit.device.SetCreateTextureError(recovers ? ErrorCode::None : ErrorCode::OutOfMemory);
        for (uint32 frame = 0; frame < 12; ++frame) {
            REQUIRE((rig.Advance() && rig.lit.SettleLane()));
        }

        CHECK(rig.IsShown() == recovers);
        CHECK((next->Display().error == ErrorCode::None) == recovers);
        CHECK(recovers ? rig.LooksSecond(true) : rig.LooksPublished(false));
        CHECK(logs.Warnings() == warnings + (recovers ? 0u : 1u));
        rig.lit.device.SetCreateTextureError(ErrorCode::None);
        REQUIRE(rig.Detach());
    }
}

// 전환 전에 굽기가 끝나면 다음 것의 텍스처를 놓고, 화면의 것이 게시한 판을 기다린다.
TEST(WorldIntegration_FinishedBakeDropsNextPreview) {
    AssetEnv env;
    REQUIRE(RegisterPreviewTypes(env));
    SwitchRig rig(env);
    REQUIRE(rig.ShowFirst());
    LightmapPreview* next = rig.BeginNext(false);
    REQUIRE(next != nullptr);
    for (uint32 frame = 0; frame < 4; ++frame) {
        REQUIRE((rig.Advance() && rig.LooksFirst()));
    }

    CHECK(rig.lit.connection->LiveLaneLightmapAtlases() == 2u);
    LevelLightingRegistry& registry = *rig.lit.scene.registry;
    registry.FinishPreview({});
    CHECK((rig.Preview() != nullptr && rig.Next() == nullptr));
    REQUIRE((rig.Advance() && rig.Advance()));
    CHECK((rig.Preview() == nullptr && rig.LooksPublished(false)));
    CHECK(rig.lit.connection->LiveLaneLightmapAtlases() == 0u);
    REQUIRE(rig.Detach());
}

// 준비하는 동안 연결을 떼었다 붙이면 둘 다 CPU 그림에서 다시 올려 이어 간다.
TEST(WorldIntegration_NextPreviewSurvivesReattach) {
    for (const bool isComplete : {false, true}) {
        AssetEnv env;
        REQUIRE(RegisterPreviewTypes(env));
        SwitchRig rig(env);
        REQUIRE(rig.ShowFirst());
        LightmapPreview* next = rig.BeginNext(false);
        REQUIRE((next != nullptr && WriteWholePreview(*next)));
        REQUIRE((rig.Advance() && rig.Advance() && rig.LooksFirst()));
        if (isComplete) {
            next->CompleteInitial(rig.MakeVolume());
        }

        REQUIRE((rig.Detach() && !rig.IsShown() && rig.Next() == next));
        REQUIRE((rig.Attach() && rig.lit.scene.world->Tick(1.0 / 60.0) && rig.AdvanceUntilShown()));
        if (!isComplete) {
            CHECK((rig.LooksPreviewed() && rig.UsedVolumes(true) == 1u && rig.Next() == next));
            next->CompleteInitial(rig.MakeVolume());
        }

        for (uint32 frame = 0; frame < 16 && rig.Next() != nullptr; ++frame) {
            REQUIRE(rig.Advance());
        }

        CHECK((rig.Preview() == next && rig.LooksSecond(true) && rig.volumes.Size() == 1u));
        REQUIRE(rig.Detach());
    }
}

// 앞의 굽기만 취소되면 준비하던 텍스처를 그대로 이어 쓴다.
TEST(WorldIntegration_NextPreviewOutlivesCancelledOne) {
    AssetEnv env;
    REQUIRE(RegisterPreviewTypes(env));
    auto cancel = CancelSource::Create(env.allocator);
    REQUIRE(cancel);
    SwitchRig rig(env);
    rig.cancel = cancel.Value().Token();
    REQUIRE(rig.ShowFirst());
    rig.cancel = CancelToken{};
    LightmapPreview* next = rig.BeginNext(false);
    REQUIRE(next != nullptr);
    for (uint32 frame = 0; frame < 4; ++frame) {
        REQUIRE((rig.Advance() && rig.LooksFirst()));
    }

    cancel.Value().Cancel();
    REQUIRE(rig.Advance());
    CHECK((rig.Preview() == next && !rig.IsShown() && rig.LooksPublished(false)));
    CHECK((rig.UsedVolumes(true) == 0u && !rig.HasFirstVolume()));
    CHECK(rig.lit.connection->LiveLaneLightmapAtlases() == 1u);
    REQUIRE((rig.Complete(*next, rig.MakeVolume()) && rig.AdvanceUntilShown()));
    CHECK(rig.LooksSecond(true));
    REQUIRE(rig.Detach());
}

// 다른 메시나 다른 UV 채널을 쓰는 물체와 라이트맵 UV가 바뀐 메시는 미리보기를 쓰지 않고, 되돌리면
// 다시 쓴다. 광원은 그대로다.
TEST(WorldIntegration_PreviewSkipsChangedMeshes) {
    AssetEnv env;
    REQUIRE(RegisterPreviewTypes(env));
    SwitchRig rig(env);
    REQUIRE(rig.ShowFirst());
    const AssetId other{Guid{0x52534d4553480000ull, 0x77}};
    LightmapPreview& preview = *rig.Preview();
    REQUIRE((preview.SetChangedMeshes(Span<const AssetId>(&other, 1)) && rig.Advance()));
    CHECK(rig.LooksFirst());
    REQUIRE((preview.SetChangedMeshes(Span<const AssetId>(&MeshAsset, 1)) && rig.Advance(true)));
    CHECK((rig.atlas.IsNull() && rig.StaticLamps() == 0u && rig.IsShown()));
    CHECK(rig.Preview()->Display().blockedEntries == 0u);
    REQUIRE((preview.SetChangedMeshes({}) && rig.Advance(true)));
    CHECK(rig.LooksFirst());

    // 숨긴 동안 바뀐 것은 다시 켤 때 본다.
    preview.SetHidden(true);
    REQUIRE((preview.SetChangedMeshes(Span<const AssetId>(&MeshAsset, 1)) && rig.Advance()));
    preview.SetHidden(false);
    REQUIRE((rig.Advance() && rig.IsShown() && rig.atlas.IsNull()));
    REQUIRE((preview.SetChangedMeshes({}) && rig.Advance() && rig.LooksFirst()));

    World& world = *rig.lit.scene.world;
    const ObjectHandle component = rig.lit.scene.FindComponent(rig.spec.instanceKey);
    RenderSceneStaticLighting lighting(rig.lit.allocator);
    REQUIRE(rig.Detach());
    for (uint32 frame = 0; frame < 6; ++frame) {
        (void)lighting.Prepare(world, *rig.lit.connection);
        REQUIRE(rig.lit.Frame(rig.frame));
        if (frame == 3) {
            preview.SetVolume({});
        }
    }

    REQUIRE(rig.IsShown());
    CHECK(!lighting.FindInstance(world, component, 0, 0, MeshAsset).desc.atlas.IsNull());
    CHECK(lighting.FindInstance(world, component, 0, 0, other).desc.atlas.IsNull());
    CHECK(lighting.FindInstance(world, component, 0, 1, MeshAsset).desc.atlas.IsNull());
    lighting.Clear(&world, *rig.lit.connection);
    REQUIRE((rig.lit.Frame(rig.frame) && rig.lit.SettleLane()));
}

// 화면의 것이 먼저 올리고, 둘을 더해 한 프레임의 상한을 지킨다.
TEST(WorldIntegration_PreviewsShareUploadBudget) {
    constexpr uint32 Width = 512;
    constexpr uint32 Height = 512;
    constexpr uint64 Budget = 4096 * 1024;
    constexpr uint64 TexelBytes = 2 * LightmapPreview::CoefficientTexelBytes + sizeof(Color);
    constexpr uint64 BlockBytes =
        TexelBytes * LightmapPreview::BlockSize * LightmapPreview::BlockSize;
    constexpr usize Blocks =
        usize{Width / LightmapPreview::BlockSize} * (Height / LightmapPreview::BlockSize);
    AssetEnv env;
    REQUIRE(RegisterPreviewTypes(env));
    SwitchRig rig(env);
    REQUIRE((rig.Begin(false) && rig.BeginPreview({}, Width, Height) && rig.CompleteInitial() &&
             rig.AdvanceUntilShown()));
    LightmapPreview* next = rig.BeginNext(false, 0, Width, Height);
    REQUIRE(next != nullptr);
    for (uint32 frame = 0; frame < 6; ++frame) {
        REQUIRE(rig.Advance());
    }

    REQUIRE((next->ChangedBlocks() == 0u && rig.Next() == next));
    REQUIRE((rig.CompleteInitial() && WriteWholePreview(*next)));
    REQUIRE((rig.Preview()->ChangedBlocks() == Blocks && next->ChangedBlocks() == Blocks));
    constexpr usize BlocksPerFrame = (Budget + BlockBytes - 1) / BlockBytes;
    static_assert(BlocksPerFrame < Blocks && Blocks < 2 * BlocksPerFrame);
    REQUIRE(rig.Advance());
    CHECK(rig.Preview()->ChangedBlocks() == Blocks - BlocksPerFrame);
    CHECK(next->ChangedBlocks() == Blocks);
    REQUIRE(rig.Advance());
    CHECK(rig.Preview()->ChangedBlocks() == 0u);
    CHECK(next->ChangedBlocks() == 2 * Blocks - 2 * BlocksPerFrame);
    REQUIRE(rig.Detach());
}

// 어느 할당이 실패해도 앞의 것이나 다음 것이나 게시된 조명 가운데 하나로 온전히 그려지고, 잡은
// 것은 모두 돌려준다.
TEST(WorldIntegration_NextPreviewSurvivesAllocationFailures) {
    AssetEnv env;
    REQUIRE(RegisterPreviewTypes(env));
    SwitchRig rig(env);
    REQUIRE(rig.Begin(false));
    World& world = *rig.lit.scene.world;
    const ObjectHandle mesh = rig.lit.scene.FindComponent(rig.spec.instanceKey);
    REQUIRE(rig.lit.subsystem->AttachConnection(nullptr));
    bool hasFailed = true;
    uint32 failures = 0;
    for (uint64 failAt = 1; hasFailed; ++failAt) {
        FailingAllocator allocator(rig.lit.allocator);
        RenderSceneStaticLighting lighting(allocator);
        const auto run = [&](uint32 frames) noexcept {
            bool isRun = true;
            for (uint32 frame = 0; frame < frames; ++frame) {
                (void)lighting.Prepare(world, *rig.lit.connection);
                isRun = isRun && rig.lit.Frame(rig.frame) && rig.lit.SettleLane();
            }

            return isRun;
        };
        REQUIRE((rig.BeginPreview() && rig.CompleteInitial() && run(6) && rig.IsShown()));
        const LightmapPreview* first = rig.Preview();
        allocator.allocations = 0;
        allocator.failAt = failAt;
        LightmapPreview* next = rig.BeginNext(false);
        REQUIRE((next != nullptr && rig.Complete(*next, rig.MakeVolume()) && run(6)));
        // 장면이 없어 packet이 없으므로 볼륨은 준비되지 않는다.
        rig.lit.scene.registry->FindPreview(next->Serial())->SetVolume({});
        REQUIRE(run(6));
        hasFailed = allocator.allocations >= failAt;
        failures += hasFailed ? 1u : 0u;
        allocator.failAt = 0;
        CHECK((rig.Preview() == next && rig.Next() == nullptr && first != next));
        const RenderSceneInstanceLighting found =
            lighting.FindInstance(world, mesh, 0, 0, MeshAsset);
        const LightmapPreviewDisplay& display = next->Display();
        CHECK(display.isShown == (display.error == ErrorCode::None));
        CHECK(RenderSceneStaticLighting::IsPreviewed(found) == display.isShown);
        CHECK(found.desc.atlas.IsNull() == !display.isShown);
        lighting.Clear(&world, *rig.lit.connection);
        rig.lit.scene.registry->EndPreview();
        REQUIRE((rig.lit.Frame(rig.frame) && rig.lit.SettleLane()));
        CHECK(rig.lit.connection->LiveLaneLightmapAtlases() == 0u);
        CHECK(rig.lit.connection->PendingReleases() == 0u);
        REQUIRE(failAt < 200u);
    }

    CHECK(failures > 5u);
}

} // namespace render_scene_lightmap_preview_switch_tests

#endif

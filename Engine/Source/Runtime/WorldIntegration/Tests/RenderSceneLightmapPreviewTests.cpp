#include "../../RenderBase/Tests/LogErrorCapture.h"
#include "RenderScenePreviewTestSupport.h"

#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <Base/NumericLimits.h>
#include <WorldIntegration/Rendering/RenderSceneStaticLighting.h>

// 렌더 장면이 굽는 중의 미리보기를 켜고 끄는 규칙의 시험이다(Docs/Design/Ignis 14.20.6절, Renderer
// 30.7.15절). 끝난 굽기가 게시한 판으로 바뀌는 것은 RenderSceneLightmapPreviewFinishTests.cpp가
// 본다.
#if ROCKS_WITH_EDITOR_DATA

using namespace rocks;
namespace render_scene_lightmap_preview_tests {

using namespace rocks::render_scene_preview_test;
using render::testing::RecordingDevice;

// 초벌이 다 오기 전에는 아무것도 바뀌지 않는다. 다 오면 라이트맵, Static 광원, Stationary 광원의
// 그림자, sky light가 한 packet에서 바뀌고, 놓으면 한 packet에서 되돌아온다. 거부된 packet은 다시
// 온다. 등록부의 답은 그대로다.
TEST(WorldIntegration_PreviewReplacesLightingAtOnce) {
    for (const bool isBaked : {true, false}) {
        AssetEnv env;
        REQUIRE(RegisterPreviewTypes(env));
        PreviewRig rig(env);
        REQUIRE(rig.Begin(isBaked));
        LevelLightingRegistry& registry = *rig.lit.scene.registry;
        const ObjectHandle mesh = rig.lit.scene.FindComponent(rig.spec.instanceKey);
        REQUIRE(rig.LooksPublished(isBaked));
        const render::RenderLightmapAtlasId published = rig.atlas;
        const uint32 before = rig.replacements;

        REQUIRE((rig.BeginPreview() && WriteWholePreview(*rig.Preview())));
        constexpr uint32 Frames = 4;
        for (uint32 frame = 0; frame < Frames; ++frame) {
            REQUIRE(rig.Advance());
            CHECK((rig.LooksPublished(isBaked) && rig.replacements == before && !rig.IsShown()));
        }

        // 그림을 모두 올렸으므로 초벌이 끝난 프레임에 켜진다.
        rig.Preview()->CompleteInitial({});
        REQUIRE(rig.Advance(true));
        REQUIRE((rig.IsShown() && rig.replacements == before + 1));
        CHECK((rig.LooksPreviewed() && !(rig.atlas == published)));
        const render::RenderInstanceId shown = rig.instance;
        CHECK(registry.FindValidInstance(mesh, 0).IsFound() == isBaked);
        CHECK(rig.Preview()->Display().blockedEntries == 0u);

        // 다음 그림은 물체를 다시 놓지 않는다.
        REQUIRE(WriteWholePreview(*rig.Preview(), 1));
        for (uint32 frame = 0; frame < Frames; ++frame) {
            REQUIRE(rig.Advance());
            CHECK((rig.LooksPreviewed() && rig.instance == shown));
        }

        CHECK(rig.Preview()->ChangedBlocks() == 0u);
        registry.EndPreview();
        REQUIRE(rig.Advance(true));
        CHECK((rig.LooksPublished(isBaked) && rig.replacements == before + 2));
        CHECK(rig.atlas == published);
        REQUIRE(rig.Advance());
        CHECK(rig.replacements == before + 2);
        REQUIRE((rig.lit.SettleLane() && rig.lit.connection->PendingReleases() == 0u));
        CHECK(rig.lit.connection->LiveLaneLightmapAtlases() == 0u);
        REQUIRE(rig.Detach());
    }
}

// 굽던 중에 새 굽기를 시작하면 게시된 조명으로 돌아가 새 초벌을 기다린다.
TEST(WorldIntegration_NewPreviewStartsOver) {
    AssetEnv env;
    REQUIRE(RegisterPreviewTypes(env));
    PreviewRig rig(env);
    REQUIRE((rig.Begin(true) && rig.Show() && rig.BeginPreview()));
    for (uint32 frame = 0; frame < 3; ++frame) {
        REQUIRE(rig.Advance());
        CHECK((rig.LooksPublished(true) && !rig.IsShown()));
    }

    REQUIRE((rig.CompleteInitial() && rig.AdvanceUntilShown()));
    CHECK((rig.LooksPreviewed() && !(rig.atlas == rig.previewAtlas)));
    REQUIRE(rig.Detach());
}

// 굽는 장면에 없던 Static 광원은 동적으로 그린다. 항목에 닿는 것이면 두 번 비추므로 그 항목은 굽지
// 않은 것으로 그리고, 광원이 사라지면 미리보기를 쓴다.
TEST(WorldIntegration_PreviewAvoidsDoubleLighting) {
    for (const bool isTouching : {false, true}) {
        AssetEnv env;
        REQUIRE(RegisterPreviewTypes(env));
        PreviewRig rig(env);
        REQUIRE(rig.Begin(true));
        LightBakeKey key;
        const ObjectHandle lampLevel = rig.AdoptLamp(key);
        REQUIRE((!lampLevel.IsNull() && rig.Advance() && rig.StaticLamps() == 1u));
        REQUIRE((rig.BeginPreview(isTouching ? key : LightBakeKey{}) && rig.CompleteInitial() &&
                 rig.AdvanceUntilShown()));
        CHECK(rig.StaticLamps() == 1u);
        CHECK(rig.atlas.IsNull() == isTouching);
        CHECK(rig.Preview()->Display().blockedEntries == (isTouching ? 1u : 0u));

        World& world = *rig.lit.scene.world;
        REQUIRE((world.DestroyLevel(lampLevel) && world.Settle() && rig.Advance()));
        CHECK((rig.LooksPreviewed() && rig.Preview()->Display().blockedEntries == 0u));
        REQUIRE(rig.Detach());
    }
}

// 켜진 뒤에 들어온 광원도 같다.
TEST(WorldIntegration_PreviewNoticesNewLights) {
    AssetEnv env;
    REQUIRE(RegisterPreviewTypes(env));
    PreviewRig rig(env);
    REQUIRE(rig.Begin(true));
    LightBakeKey key;
    ObjectHandle lampLevel = rig.AdoptLamp(key);
    World& world = *rig.lit.scene.world;
    REQUIRE((!lampLevel.IsNull() && world.DestroyLevel(lampLevel) && world.Settle()));
    REQUIRE((rig.BeginPreview(key) && rig.CompleteInitial() && rig.AdvanceUntilShown()));
    CHECK(rig.LooksPreviewed());
    LightBakeKey other;
    lampLevel = rig.AdoptLamp(other);
    REQUIRE((!lampLevel.IsNull() && !(other == key) && rig.Advance()));
    CHECK((rig.StaticLamps() == 1u && !rig.atlas.IsNull()));
    REQUIRE(rig.Detach());
}

// 볼륨이 준비될 때까지 켜지 않고, 켜기와 볼륨 켜기가 한 packet이다. 완성 볼륨은 준비된 뒤에 앞의
// 것을 대신한다. 게시된 볼륨은 뒤에 남아 끈 뒤 그대로 쓰인다.
TEST(WorldIntegration_PreviewWaitsForItsVolume) {
    AssetEnv env;
    REQUIRE(RegisterPreviewTypes(env));
    PreviewRig rig(env);
    rig.hasPublishedVolume = true;
    REQUIRE(rig.Begin(true));
    REQUIRE((rig.LooksPublished(true) && rig.UsedVolumes(false) == 1u));
    rig.answersVolumes = false;
    REQUIRE((rig.BeginPreview() && rig.CompleteInitial(rig.MakeVolume())));
    for (uint32 frame = 0; frame < 4; ++frame) {
        REQUIRE(rig.Advance());
        CHECK((!rig.IsShown() && rig.LooksPublished(true)));
    }

    PreviewRig::Volume* first = rig.LastPreviewVolume();
    REQUIRE(first != nullptr);
    CHECK(rig.UsedVolumes(true) == 0u);
    first->status->PublishReady();
    REQUIRE(rig.Advance(true));
    CHECK((rig.IsShown() && rig.LooksPreviewed() && rig.UsedVolumes(true) == 1u));

    const render::RenderVolumeLightmapId initial = rig.LastPreviewVolume()->id;
    rig.Preview()->SetVolume(rig.MakeVolume());
    for (uint32 frame = 0; frame < 3; ++frame) {
        REQUIRE(rig.Advance());
        CHECK((rig.LooksPreviewed() && rig.UsedVolumes(true) == 1u));
    }

    PreviewRig::Volume* completed = rig.LastPreviewVolume();
    CHECK((!(completed->id == initial) && !completed->isUsed));
    completed->status->PublishReady();
    REQUIRE((rig.Advance(true) && rig.Advance()));
    CHECK((rig.LastPreviewVolume()->isUsed && rig.UsedVolumes(true) == 1u));
    CHECK(rig.volumes.Size() == 2u);

    rig.lit.scene.registry->EndPreview();
    REQUIRE(rig.Advance(true));
    CHECK((rig.LooksPublished(true) && rig.LastPreviewVolume() == nullptr));
    CHECK((rig.UsedVolumes(false) == 1u && rig.volumes.Size() == 1u));
    REQUIRE(rig.Detach());
}

// 거부된 볼륨은 켜기를 막지 않는다. 완성 볼륨이 거부되면 초벌 볼륨을 계속 쓴다.
TEST(WorldIntegration_RejectedPreviewVolumeIsSkipped) {
    texture_cache_test::LogErrorCapture logs("WorldIntegration.RenderScene");
    REQUIRE(logs.started);
    AssetEnv env;
    REQUIRE(RegisterPreviewTypes(env));
    PreviewRig rig(env);
    REQUIRE(rig.Begin(true));
    rig.answersVolumes = false;
    REQUIRE((rig.BeginPreview() && rig.CompleteInitial(rig.MakeVolume()) && rig.Advance()));
    while (rig.LastPreviewVolume() == nullptr) {
        REQUIRE(rig.Advance());
    }

    rig.LastPreviewVolume()->status->PublishRejected(ErrorCode::CapacityExceeded);
    REQUIRE(rig.AdvanceUntilShown());
    CHECK((rig.LooksPreviewed() && rig.UsedVolumes(true) == 0u && logs.Warnings() == 1u));

    rig.answersVolumes = true;
    rig.Preview()->SetVolume(rig.MakeVolume());
    REQUIRE((rig.Advance() && rig.Advance()));
    const PreviewRig::Volume* kept = rig.LastPreviewVolume();
    REQUIRE((kept != nullptr && kept->isUsed));
    const render::RenderVolumeLightmapId id = kept->id;
    rig.answersVolumes = false;
    rig.Preview()->SetVolume(rig.MakeVolume());
    REQUIRE(rig.Advance());
    rig.LastPreviewVolume()->status->PublishRejected(ErrorCode::CapacityExceeded);
    REQUIRE((rig.Advance() && rig.Advance()));
    CHECK((rig.LooksPreviewed() && rig.UsedVolumes(true) == 1u && logs.Warnings() == 2u));
    CHECK(rig.LastPreviewVolume()->id == id);
    REQUIRE(rig.Detach());
}

// 텍스처를 만들지 못하면 Warning을 한 번 내고 켜지 않는다. 다음 미리보기는 다시 해 본다.
TEST(WorldIntegration_PreviewReportsFailedTextures) {
    texture_cache_test::LogErrorCapture logs("WorldIntegration.RenderScene");
    REQUIRE(logs.started);
    AssetEnv env;
    REQUIRE(RegisterPreviewTypes(env));
    PreviewRig rig(env);
    REQUIRE((rig.Begin(true) && rig.lit.Settle()));
    rig.lit.device.SetCreateTextureError(ErrorCode::OutOfMemory);
    REQUIRE((rig.BeginPreview() && rig.CompleteInitial()));
    for (uint32 frame = 0; frame < 4; ++frame) {
        REQUIRE(rig.Advance());
        CHECK((rig.LooksPublished(true) && !rig.IsShown()));
    }

    CHECK(rig.Preview()->Display().error != ErrorCode::None);
    CHECK(logs.Warnings() == 1u);
    REQUIRE(rig.lit.Settle());
    rig.lit.device.SetCreateTextureError(ErrorCode::None);
    REQUIRE(rig.Show());
    CHECK((rig.LooksPreviewed() && rig.Preview()->Display().error == ErrorCode::None));
    REQUIRE(rig.Detach());
}

// 연결을 떼었다 붙이면 CPU 그림에서 다시 올려 켠다.
TEST(WorldIntegration_PreviewSurvivesReattach) {
    AssetEnv env;
    REQUIRE(RegisterPreviewTypes(env));
    PreviewRig rig(env);
    REQUIRE((rig.Begin(true) && rig.Show() && rig.Detach()));
    REQUIRE((rig.Preview() != nullptr && !rig.IsShown()));
    // 컴포넌트는 다음 Tick에 다시 나온다.
    REQUIRE((rig.Attach() && rig.lit.scene.world->Tick(1.0 / 60.0)));
    REQUIRE((rig.AdvanceUntilShown() && rig.Advance()));
    CHECK(rig.LooksPreviewed());
    REQUIRE(rig.Detach());
}

// 숨긴 동안에도 받은 그림을 올리므로 다시 보이면 바로 켜진다.
TEST(WorldIntegration_HiddenPreviewKeepsUploading) {
    AssetEnv env;
    REQUIRE(RegisterPreviewTypes(env));
    PreviewRig rig(env);
    REQUIRE((rig.Begin(true) && rig.Show()));
    rig.Preview()->SetHidden(true);
    REQUIRE(rig.Advance());
    CHECK((rig.LooksPublished(true) && !rig.IsShown()));
    REQUIRE((WriteWholePreview(*rig.Preview(), 1) && rig.Advance() && rig.Advance()));
    CHECK((rig.LooksPublished(true) && rig.Preview()->ChangedBlocks() == 0u));
    rig.Preview()->SetHidden(false);
    REQUIRE(rig.Advance());
    CHECK((rig.LooksPreviewed() && rig.atlas == rig.previewAtlas));
    REQUIRE(rig.Detach());
}

// 화면에 있는 미리보기를 고친 프레임만 다시 그리게 알린다. packet에는 바뀜이 없기 때문이다.
TEST(WorldIntegration_PreviewUploadsAskForRedraw) {
    AssetEnv env;
    REQUIRE(RegisterPreviewTypes(env));
    PreviewRig rig(env);
    REQUIRE((rig.Begin(true) && rig.Show()));
    RenderSceneSubsystem& scene = *rig.lit.subsystem;
    // 켜지기 전에 올린 것은 packet의 바뀜으로 보인다.
    CHECK(!scene.TakeLightmapPreviewUploaded());
    REQUIRE(rig.Advance());
    CHECK(!scene.TakeLightmapPreviewUploaded());
    REQUIRE((WriteWholePreview(*rig.Preview(), 1) && rig.Advance()));
    CHECK((scene.TakeLightmapPreviewUploaded() && !scene.TakeLightmapPreviewUploaded()));

    rig.Preview()->SetHidden(true);
    REQUIRE(rig.Advance());
    REQUIRE((WriteWholePreview(*rig.Preview(), 2) && rig.Advance() && rig.Advance()));
    CHECK(!scene.TakeLightmapPreviewUploaded());

    // 놓은 미리보기의 알림은 남지 않는다.
    rig.Preview()->SetHidden(false);
    REQUIRE(rig.Advance());
    REQUIRE((WriteWholePreview(*rig.Preview(), 3) && rig.Advance()));
    rig.lit.scene.registry->EndPreview();
    REQUIRE(rig.Advance(true));
    CHECK(!scene.TakeLightmapPreviewUploaded());
    REQUIRE(rig.Detach());
}

// 고품질 라이트맵을 쓰지 않는 연결은 미리보기를 만들지 않는다.
TEST(WorldIntegration_LowQualityConnectionHasNoPreview) {
    AssetEnv env;
    REQUIRE(RegisterPreviewTypes(env));
    PreviewRig rig(env);
    REQUIRE((rig.Begin(true, false) && rig.BeginPreview() && rig.CompleteInitial()));
    for (uint32 frame = 0; frame < 4; ++frame) {
        REQUIRE(rig.Advance());
        CHECK((!rig.IsShown() && rig.StaticLamps() == 0u && rig.UsesBakedShadow()));
    }

    CHECK(rig.lit.connection->LiveLaneLightmapAtlases() == 0u);
    REQUIRE(rig.Detach());
}

// 한 프레임에 정한 만큼만 올리고, 모두 올린 뒤에 켠다.
TEST(WorldIntegration_PreviewUploadsWithinBudget) {
    constexpr uint32 Width = 512;
    constexpr uint32 Height = 1024;
    constexpr uint64 Budget = 4096 * 1024;
    constexpr uint64 TexelBytes = 2 * LightmapPreview::CoefficientTexelBytes + sizeof(Color);
    constexpr uint64 BlockBytes =
        TexelBytes * LightmapPreview::BlockSize * LightmapPreview::BlockSize;
    AssetEnv env;
    REQUIRE(RegisterPreviewTypes(env));
    PreviewRig rig(env);
    REQUIRE(rig.Begin(true));
    REQUIRE((rig.BeginPreview({}, Width, Height) && rig.CompleteInitial()));
    uint64 uploaded = 0;
    uint32 uploadFrames = 0;
    usize seenCalls = rig.lit.device.Calls().Size();
    while (!rig.IsShown()) {
        REQUIRE(rig.Advance());
        const Span<const RecordingDevice::Call> calls = rig.lit.device.Calls();
        REQUIRE(calls.Size() < RecordingDevice::MaxCalls);
        uint64 bytes = 0;
        for (; seenCalls < calls.Size(); ++seenCalls) {
            const RecordingDevice::Call& call = calls[seenCalls];
            bytes += call.op == RecordingDevice::Op::UpdateTextureRegion
                         ? call.value & NumericLimits<uint32>::Max()
                         : 0;
        }

        CHECK(bytes < Budget + BlockBytes);
        uploaded += bytes;
        uploadFrames += bytes != 0 ? 1u : 0u;
        CHECK(rig.IsShown() == (uploaded == Width * Height * TexelBytes));
        REQUIRE(uploadFrames < 8u);
    }

    CHECK(uploadFrames == (Width * Height * TexelBytes + Budget - 1) / Budget);
    CHECK(rig.LooksPreviewed());
    REQUIRE(rig.Detach());
}

// 어느 할당이 실패해도 앞 조명이 남거나 미리보기가 온전히 켜지고, 잡은 것은 모두 돌려준다.
TEST(WorldIntegration_PreviewSurvivesAllocationFailures) {
    AssetEnv env;
    REQUIRE(RegisterPreviewTypes(env));
    PreviewRig rig(env);
    REQUIRE(rig.Begin(true));
    World& world = *rig.lit.scene.world;
    const ObjectHandle mesh = rig.lit.scene.FindComponent(rig.spec.instanceKey);
    const ObjectHandle lamp = rig.lit.scene.FindComponent(rig.spec.lightKey);
    REQUIRE(rig.lit.subsystem->AttachConnection(nullptr));
    bool hasFailed = true;
    uint32 failures = 0;
    for (uint64 failAt = 1; hasFailed; ++failAt) {
        FailingAllocator allocator(rig.lit.allocator);
        RenderSceneStaticLighting lighting(allocator);
        (void)lighting.Prepare(world, *rig.lit.connection);
        REQUIRE(rig.lit.Frame(rig.frame));
        REQUIRE(lighting.HasUsedLevels());
        allocator.allocations = 0;
        allocator.failAt = failAt;
        // 장면이 없어 packet이 없으므로 볼륨은 준비되지 않는다. 없는 것으로 바꾸면 켜진다.
        REQUIRE((rig.BeginPreview() && rig.CompleteInitial(rig.MakeVolume())));
        constexpr uint32 Frames = 8;
        for (uint32 frame = 0; frame < Frames; ++frame) {
            if (frame == Frames / 2) {
                rig.Preview()->SetVolume({});
            }

            (void)lighting.Prepare(world, *rig.lit.connection);
            REQUIRE(rig.lit.Frame(rig.frame));
        }

        hasFailed = allocator.allocations >= failAt;
        failures += hasFailed ? 1u : 0u;
        allocator.failAt = 0;
        const RenderSceneInstanceLighting found =
            lighting.FindInstance(world, mesh, 0, 0, MeshAsset);
        const LightmapPreviewDisplay& display = rig.Preview()->Display();
        CHECK(display.isShown == (display.error == ErrorCode::None));
        if (display.isShown) {
            CHECK((RenderSceneStaticLighting::IsPreviewed(found) && !found.desc.atlas.IsNull()));
        } else {
            CHECK((!RenderSceneStaticLighting::IsPreviewed(found) && !found.desc.atlas.IsNull()));
            CHECK(lighting.FindLight(world, lamp).isValid);
        }

        lighting.Clear(&world, *rig.lit.connection);
        rig.lit.scene.registry->EndPreview();
        REQUIRE((rig.lit.Frame(rig.frame) && rig.lit.SettleLane()));
        CHECK(rig.lit.connection->LiveLaneLightmapAtlases() == 0u);
        CHECK(rig.lit.connection->PendingReleases() == 0u);
        REQUIRE(failAt < 200u);
    }

    CHECK(failures > 5u);
}

} // namespace render_scene_lightmap_preview_tests

#endif

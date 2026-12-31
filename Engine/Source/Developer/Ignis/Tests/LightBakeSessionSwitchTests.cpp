// 굽는 동안 고쳐 다시 띄운 굽기가 화면의 미리보기를 이어 가는 시험이다(Docs/Design/Ignis
// 14.20.9·14.20.10절 IG-V6c). 렌더 장면이 없으므로 켜기와 바꾸기는 시험이 대신한다.
#include "LightBakePreviewFixture.h"

#include <Base/Compiler.h>
#include <Base/InitializerList.h>

#if ROCKS_WITH_EDITOR_DATA

namespace rocks::light_bake_session_switch_tests_file {

namespace {

using namespace rocks::light_bake_preview_test;

// 메시 하나를 옮긴 x다(cm).
constexpr double MovedX = 11.0;
// 시험이 도는 동안 다 구울 수 없는 표본의 수다.
constexpr int32 EndlessSamples = 65536;
// UV를 다시 만들게 하는 해상도다.
constexpr int32 OtherResolution = 128;

struct SwitchScene : PreviewScene {
    explicit SwitchScene(const char* tag) noexcept : PreviewScene(tag) {
    }

    LightBakeRequest FollowRequest() noexcept {
        LightBakeRequest request = Request();
        request.preview = true;
        request.followEdits = true;
        request.editDelayMilliseconds = 0;
        request.showsPreviewBars = true;
        return request;
    }

    bool SetSamples(int32 samples) noexcept {
        return EditSettings([samples](WorldSettings& settings) noexcept {
            settings.lightBakeSettings.giSamples = samples;
        });
    }

    // 굽기를 시작해 화면에 켠다. 저장은 하지 않는다.
    bool ShowFirst(LightBakeSession& session) noexcept {
        // 처음 장면은 끌기가 끝나야 읽는다.
        if (!session.Start(GetWorld(), FollowRequest()) ||
            !PumpUntil(session, LightBakeState::Baking)) {
            return false;
        }

        session.SetEditing(true);
        if (!PumpUntilReady(session)) {
            return false;
        }

        NoteShown();
        return session.Update(&GetWorld()).IsOk() && session.PreviewStatus().isShown;
    }

    bool PumpUntilReady(LightBakeSession& session) noexcept {
        while (session.IsRunning() &&
               session.PreviewStatus().state != LightBakePreviewState::Ready) {
            if (!session.Update(&GetWorld())) {
                return false;
            }

            platform::SleepFor(1);
        }

        return session.IsRunning();
    }

    // 고친 장면의 worker를 띄울 때까지 부른다. 다시 띄운 뒤에도 저장하지 않는다.
    bool Restart(LightBakeSession& session) noexcept {
        const uint32 restarts = session.EditStatus().restarts;
        session.SetEditing(false);
        if (!session.FlushEdits(GetWorld())) {
            return false;
        }

        while (session.IsRunning() && session.EditStatus().restarts == restarts) {
            if (!session.Update(&GetWorld())) {
                return false;
            }

            platform::SleepFor(1);
        }

        session.SetEditing(true);
        return session.IsRunning();
    }

    // 화면의 미리보기가 굽는 Level인지다.
    bool IsBakedLevel(ObjectHandle level) noexcept {
        bool isBaked = false;
        for (const ObjectHandle baked : Preview()->Levels()) {
            isBaked = isBaked || baked == level;
        }

        return isBaked;
    }

    bool SetMinimumUvResolution(int32 resolution) noexcept {
        return static_cast<bool>(EditAsset<StaticMesh>(
            service.Packages(), mesh, [resolution](StaticMesh& value) noexcept {
                value.sourceLods[0].build.minLightmapResolution = resolution;
            }));
    }
};

} // namespace

// 앞의 미리보기는 새것을 바꿔 켤 때까지 그대로다. 숨기기는 둘에 걸리고, 바꾼 뒤에 끝나면 새것이
// 게시된 판을 기다린다.
TEST(LightBakeSessionSwitch_KeepsOldUntilSwitched) {
    SwitchScene scene("LightBakeSwitch");
    REQUIRE(scene.ready);
    LightBakeSession session;
    REQUIRE(scene.ShowFirst(session));
    const uint64 first = scene.Preview()->Serial();
    CHECK(scene.Registry()->NextPreview() == nullptr);
    REQUIRE((scene.MoveFirstMesh(scene.mainLevel, MovedX) && scene.Restart(session)));
    LevelLightingRegistry& registry = *scene.Registry();
    REQUIRE((registry.Preview() != nullptr && registry.NextPreview() != nullptr));
    const uint64 second = registry.NextPreview()->Serial();
    CHECK((registry.Preview()->Serial() == first && second != first));
    CHECK((registry.NextPreview()->Levels().Size() == 1 &&
           registry.NextPreview()->Levels()[0] == scene.mainLevel));
    CHECK(session.PreviewObjects().Size() == CornellInstances);

    session.SetPreviewHidden(true);
    REQUIRE(session.Update(&scene.GetWorld()));
    CHECK((registry.Preview()->IsHidden() && registry.NextPreview()->IsHidden()));
    session.SetPreviewHidden(false);
    REQUIRE(scene.PumpUntilReady(session));
    REQUIRE((registry.NextPreview() != nullptr && registry.Preview()->Serial() == first));
    CHECK((registry.NextPreview()->IsInitialComplete() && !registry.NextPreview()->IsHidden()));
    // 화면에 있는 것은 아직 앞의 것이다.
    CHECK(session.PreviewStatus().isShown);

    registry.SwitchPreview();
    REQUIRE(session.Update(&scene.GetWorld()));
    CHECK(!session.PreviewStatus().isShown);
    scene.NoteShown();
    session.SetEditing(false);
    CHECK(scene.Finish(session) == LightBakeResult::Succeeded);
    REQUIRE(scene.Preview() != nullptr);
    CHECK((scene.Preview()->Serial() == second && registry.IsPreviewFinishing()));
}

// 바꾸기 전에 끝나면 앞의 것이 게시된 판을 기다린다. 취소, 세션 버리기, worker의 실패는 둘 다
// 놓는다.
TEST(LightBakeSessionSwitch_EndsBeforeSwitch) {
    enum class Reason : uint8 {
        Finish,
        Cancel,
        Drop,
        WorkerStopped
    };
    SwitchScene scene("LightBakeSwitchEnd");
    REQUIRE(scene.ready);
    double x = MovedX;
    for (const Reason reason :
         {Reason::Finish, Reason::Cancel, Reason::Drop, Reason::WorkerStopped}) {
        auto session = UniquePtr<LightBakeSession>::TryMake(scene.env.allocator);
        REQUIRE((session && scene.ShowFirst(*session.Value())));
        LightBakeSession& running = *session.Value();
        LevelLightingRegistry& registry = *scene.Registry();
        const uint64 first = registry.Preview()->Serial();
        REQUIRE((scene.MoveFirstMesh(scene.mainLevel, x) && scene.Restart(running)));
        x += 7.0;
        REQUIRE((registry.Preview()->Serial() == first && registry.NextPreview() != nullptr));
        if (reason == Reason::Finish) {
            running.SetEditing(false);
            CHECK(scene.Finish(running) == LightBakeResult::Succeeded);
            REQUIRE(registry.Preview() != nullptr);
            CHECK((registry.Preview()->Serial() == first && registry.NextPreview() == nullptr));
            CHECK((registry.IsPreviewFinishing() && scene.FinishedPublishes() == 1));
            registry.EndPreview();
            continue;
        }

        if (reason == Reason::Cancel) {
            running.Cancel();
            REQUIRE(running.Update(&scene.GetWorld()));
        } else if (reason == Reason::Drop) {
            session.Value().Reset();
            REQUIRE(registry.UpdateValidity());
        } else {
            // 준비 중인 것의 텍스처를 만들지 못했다.
            LightmapPreviewDisplay display;
            display.error = ErrorCode::NotReady;
            registry.NextPreview()->NoteDisplay(display);
            REQUIRE(running.Update(&scene.GetWorld()));
            CHECK(running.PreviewStatus().state == LightBakePreviewState::Stopped);
            running.Cancel();
        }

        CHECK((registry.Preview() == nullptr && registry.NextPreview() == nullptr));
        if (reason != Reason::Drop) {
            CHECK(scene.Finish(running) == LightBakeResult::Cancelled);
        }
    }
}

// 앞의 worker가 물러나는 동안에도, 켜지지 않은 것을 또 바꿔도 화면의 것은 남는다.
TEST(LightBakeSessionSwitch_ReplacesPreparing) {
    SwitchScene scene("LightBakeSwitchTwice");
    REQUIRE(scene.ready);
    LightBakeSession session;
    REQUIRE(scene.ShowFirst(session));
    LevelLightingRegistry& registry = *scene.Registry();
    const uint64 first = registry.Preview()->Serial();
    REQUIRE((scene.SetSamples(EndlessSamples) && scene.Restart(session)));
    REQUIRE(registry.NextPreview() != nullptr);
    const uint64 second = registry.NextPreview()->Serial();
    REQUIRE((scene.SetSamples(1) && scene.Restart(session)));
    REQUIRE((registry.Preview() != nullptr && registry.NextPreview() != nullptr));
    CHECK((registry.Preview()->Serial() == first && registry.NextPreview()->Serial() != second));
    CHECK(registry.FindPreview(second) == nullptr);

    // 켜지 않은 것뿐이면 바로 대신한다.
    registry.SwitchPreview();
    const uint64 third = registry.Preview()->Serial();
    REQUIRE((scene.MoveFirstMesh(scene.mainLevel, MovedX) && scene.Restart(session)));
    REQUIRE(registry.Preview() != nullptr);
    CHECK((registry.Preview()->Serial() != third && registry.NextPreview() == nullptr));
    session.Cancel();
    CHECK(scene.Finish(session) == LightBakeResult::Cancelled);
}

// 메시의 UV를 고치면 끌기 중에도 그 메시만 빠지고, 되돌리면 돌아온다. 해상도만 고친 것은 그대로다.
// 다시 구운 미리보기에서는 고친 메시가 맞다.
TEST(LightBakeSessionSwitch_LeavesOutChangedMeshes) {
    SwitchScene scene("LightBakeSwitchMesh");
    REQUIRE((scene.ready && scene.SetSamples(EndlessSamples)));
    LightBakeSession session;
    REQUIRE(session.Start(scene.GetWorld(), scene.FollowRequest()));
    REQUIRE(scene.PumpUntil(session, LightBakeState::Baking));
    session.SetEditing(true);
    LevelLightingRegistry& registry = *scene.Registry();
    REQUIRE(registry.Preview() != nullptr);
    for (const LightmapPreviewEntry& entry : registry.Preview()->Desc().entries) {
        CHECK(entry.mesh == scene.mesh);
    }

    scene.NoteShown();
    const auto isChanged = [&](LightmapPreview* preview) noexcept {
        CHECK(session.Update(&scene.GetWorld()));
        return preview != nullptr && preview->IsChangedMesh(scene.mesh);
    };
    CHECK(!isChanged(registry.Preview()));
    int32 original = 0;
    REQUIRE(EditAsset<StaticMesh>(scene.service.Packages(), scene.mesh,
                                  [&](StaticMesh& value) noexcept {
                                      original = value.sourceLods[0].build.minLightmapResolution;
                                      value.lightMapResolution = OtherResolution;
                                  }));
    CHECK(!isChanged(registry.Preview()));
    REQUIRE(original != OtherResolution);
    REQUIRE(scene.SetMinimumUvResolution(OtherResolution));
    CHECK(isChanged(registry.Preview()));
    REQUIRE(scene.SetMinimumUvResolution(original));
    CHECK(!isChanged(registry.Preview()));

    REQUIRE((scene.SetMinimumUvResolution(OtherResolution) && scene.Restart(session)));
    REQUIRE(registry.NextPreview() != nullptr);
    CHECK((isChanged(registry.Preview()) && !isChanged(registry.NextPreview())));
    REQUIRE(scene.SetMinimumUvResolution(original));
    CHECK((!isChanged(registry.Preview()) && isChanged(registry.NextPreview())));
    session.Cancel();
    CHECK(scene.Finish(session) == LightBakeResult::Cancelled);
}

// 다시 읽은 뒤 새 worker를 띄우기 전에 고친 메시도 새 미리보기에서 빠진다.
TEST(LightBakeSessionSwitch_NoticesMeshEditedBeforeLaunch) {
    SwitchScene scene("LightBakeSwitchLate");
    REQUIRE((scene.ready && scene.SetSamples(EndlessSamples)));
    LightBakeSession session;
    REQUIRE(session.Start(scene.GetWorld(), scene.FollowRequest()));
    REQUIRE(scene.PumpUntil(session, LightBakeState::Baking));
    REQUIRE((scene.MoveFirstMesh(scene.mainLevel, MovedX) && session.FlushEdits(scene.GetWorld())));
    REQUIRE(scene.SetMinimumUvResolution(OtherResolution));
    while (session.IsRunning() && session.EditStatus().restarts == 0) {
        REQUIRE(session.Update(&scene.GetWorld()));
        platform::SleepFor(1);
    }

    REQUIRE((session.Update(&scene.GetWorld()) && scene.Preview() != nullptr));
    CHECK(scene.Preview()->IsChangedMesh(scene.mesh));
    session.Cancel();
    CHECK(scene.Finish(session) == LightBakeResult::Cancelled);
}

// 장면이 같은 편집은 worker와 미리보기를 두고, 메시의 키와 Level의 handle만 새것으로 바꾼다.
TEST(LightBakeSessionSwitch_SameSceneRefreshesPreview) {
    SwitchScene scene("LightBakeSwitchSame");
    REQUIRE((scene.ready && scene.SetSamples(EndlessSamples)));
    LightBakeRequest request = scene.FollowRequest();
    request.buildLevels = scene.BothRequest().buildLevels;
    LightBakeSession session;
    REQUIRE(session.Start(scene.GetWorld(), request));
    REQUIRE(scene.PumpUntil(session, LightBakeState::Baking));
    LightmapPreview* preview = scene.Preview();
    REQUIRE((preview != nullptr && preview->Levels().Size() == 2));
    session.SetEditing(true);
    // 거리장 설정은 굽는 모양에 닿지 않지만 빌드 설정이라 키는 달라진다.
    REQUIRE(
        EditAsset<StaticMesh>(scene.service.Packages(), scene.mesh, [](StaticMesh& value) noexcept {
            value.sourceLods[0].build.distanceFieldResolutionScale = 2.0f;
        }));
    REQUIRE(session.Update(&scene.GetWorld()));
    CHECK(preview->IsChangedMesh(scene.mesh));

    CornellBoxOptions options;
    options.guidSeed = OtherSeed;
    options.center = Vec3d(SubLevelOffset, 0.0, 0.0);
    const ObjectHandle removed = scene.subLevel;
    REQUIRE(scene.GetWorld().DestroyLevel(removed));
    scene.subLevel = scene.BuildLevel(4, options, FixedId(SubLevelId), false);
    REQUIRE((!scene.subLevel.IsNull() && !(scene.subLevel == removed)));
    CHECK(!scene.IsBakedLevel(scene.subLevel));
    session.SetEditing(false);
    REQUIRE((session.FlushEdits(scene.GetWorld()) && session.Update(&scene.GetWorld())));
    CHECK((session.EditStatus() == LightBakeEditStatus{LightBakeEditState::Current}));
    REQUIRE(scene.Preview() == preview);
    CHECK((preview->Levels().Size() == 2 && scene.IsBakedLevel(scene.subLevel)));
    CHECK(!preview->IsChangedMesh(scene.mesh));
    session.Cancel();
    CHECK(scene.Finish(session) == LightBakeResult::Cancelled);
}

} // namespace rocks::light_bake_session_switch_tests_file

#endif

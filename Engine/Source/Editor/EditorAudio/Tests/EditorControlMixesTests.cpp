#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "EditorControlMixesTestSupport.h"

#include "../../GraphView/Tests/GraphViewTestLogs.h"

#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <TestSupport/Test.h>

// 에디터의 컨트롤 믹스 시험이다(Docs/Design/AudioSystem 3.60c.4절): 네 명령이 미리듣기와 도는
// Tryout에 닿고, 편집, undo, 버리기, 지우기가 두 엔진의 도는 값에 반영된다. 소리가 없어도 attack이
// 끝까지 가고 그 뒤 프레임이 멈춘다.
namespace editor_control_mixes_tests_file {

using namespace rocks;
using namespace rocks::control_mix_test;

// 고친 값을 도는 소리에 넣지 못했을 때의 기록이다.
constexpr StringView KeptValuesWarning =
    "The edits of {Asset} could not be applied to the running sounds ({Error}); "
    "they keep the previous values";

TEST(EditorAudio_ControlMixesReachBothEngines) {
    MixScene scene("EditorMixReach", "EditorMixReachEngine");
    REQUIRE(scene.made);
    editor::EditorControlMixes& mixes = scene.mixes;
    const AssetId mix = FixedId(MixId);
    const AssetId other = FixedId(OtherMixId);
    CHECK(!mixes.IsActive(mix) && scene.Preview() == nullptr);

    // 소리 없이 켜도 엔진이 생기고 attack이 끝까지 간 뒤 쉰다. 읽으려고 연 패키지는 닫는다.
    REQUIRE(mixes.Activate(mix));
    CHECK(mixes.IsActive(mix) && scene.Packages().Count() == 0);
    CHECK(scene.preview.player.NeedsFrames());
    REQUIRE(scene.preview.RunUntilIdle());
    CHECK(MixScene::BusIs(scene.Preview(), MixValue));

    // 미리듣기에 켠 믹스는 새 Tryout에 켜지 않는다. 다시 켜면 둘 다 켜진다.
    REQUIRE(scene.tryout.Start(scene.preview.extensions));
    AudioEngineSubsystem* const tryout = scene.tryout.Audio();
    REQUIRE(tryout != nullptr && scene.tryoutAudio.Audio() == tryout);
    CHECK(!tryout->IsControlMixActive(AudioObjectKey(mix)));
    REQUIRE(mixes.Activate(mix));
    scene.Frames(FadeFrames);
    CHECK(MixScene::BusIs(tryout, MixValue) && MixScene::BusIs(scene.Preview(), MixValue));

    // Solo는 다른 믹스를 끈다.
    REQUIRE(mixes.Solo(other));
    CHECK(mixes.IsActive(other) && !mixes.IsActive(mix));
    CHECK(tryout->IsControlMixActive(AudioObjectKey(other)));

    // Tryout에서만 켜져 있어도(게임이 켠 믹스) Deactivate Mix가 끈다.
    REQUIRE(scene.Preview()->DeactivateControlMix(AudioObjectKey(other)));
    CHECK(mixes.IsActive(other));
    mixes.Deactivate(other);
    CHECK(!mixes.IsActive(other));
    REQUIRE(mixes.Activate(mix));
    REQUIRE(scene.Preview()->DeactivateControlMix(AudioObjectKey(mix)));
    CHECK(mixes.IsActive(mix));
    mixes.DeactivateAll();
    CHECK(!mixes.IsActive(mix) && !tryout->IsControlMixActive(AudioObjectKey(mix)));
    CHECK(scene.list->Count() == 0);

    // 플레이어가 둘이면 두 게임에 모두 닿는다.
    REQUIRE(scene.tryout.StartSecond(scene.preview.extensions));
    AudioEngineSubsystem* const second = scene.tryout.SecondAudio();
    REQUIRE(second != nullptr);
    REQUIRE(mixes.Activate(mix));
    CHECK(tryout->IsControlMixActive(AudioObjectKey(mix)));
    CHECK(second->IsControlMixActive(AudioObjectKey(mix)));
    mixes.DeactivateAll();
    CHECK(!second->IsControlMixActive(AudioObjectKey(mix)));

    // 끝난 Tryout에는 닿지 않는다.
    REQUIRE(mixes.Activate(mix));
    REQUIRE(scene.tryout.Stop(scene.preview.extensions));
    CHECK(mixes.IsActive(mix));
    mixes.Deactivate(mix);
    CHECK(!mixes.IsActive(mix) && scene.list->Count() == 0);
}

TEST(EditorAudio_ControlMixesFollowMixEdits) {
    MixScene scene("EditorMixEdits", "EditorMixEditsEngine");
    REQUIRE(scene.made);
    REQUIRE(scene.tryout.Start(scene.preview.extensions));
    const AudioEngineSubsystem* const tryout = scene.tryout.Audio();
    const auto bothAre = [&](float value) noexcept {
        scene.Frames(FadeFrames);
        return MixScene::BusIs(scene.Preview(), value) && MixScene::BusIs(tryout, value);
    };

    // 켜지 않은 믹스를 고치는 것만으로 엔진을 만들지 않는다. 켤 때 저장하지 않은 값을 쓴다.
    REQUIRE(scene.SetStageValue(0.4f));
    scene.Frames(2);
    CHECK(scene.Preview() == nullptr);
    REQUIRE(scene.mixes.Activate(FixedId(MixId)));
    CHECK(bothAre(0.4f));
    REQUIRE(scene.SetStageValue(0.2f));
    CHECK(scene.mixes.NeedsFrames());
    CHECK(bothAre(0.2f));
    CHECK(!scene.mixes.NeedsFrames());
    REQUIRE(scene.Undo(MixId));
    CHECK(bothAre(0.4f));

    // 같은 버스를 두 번 쓰는 도중에는 앞 값을 지키고, 고칠 때마다 되풀이해 알리지 않는다. 되돌리면
    // 다시 따른다.
    editor::test::GraphViewTestLogs logs;
    LogInstallScope installed(logs.logs);
    REQUIRE(scene.Edit<ControlMix>(
        MixId, "stages",
        [&](ObjectRegistry& objects, const ObjectAccessContext& access, ObjectHandle handle,
            ControlMix& mix) noexcept { return scene.AddStage(objects, access, handle, mix); }));
    CHECK(bothAre(0.4f));
    REQUIRE(scene.SetStageValue(0.7f));
    CHECK(bothAre(0.4f));
    logs.logs.Flush();
    CHECK(logs.capture.Count(LogLevel::Warning, KeptValuesWarning) == 1);
    REQUIRE(scene.Undo(MixId));
    REQUIRE(scene.Undo(MixId));
    REQUIRE(scene.SetStageValue(0.3f));
    CHECK(bothAre(0.3f));

    // 단계를 지우면 버스가 기본값(1)으로 돌아가거나, 쓰는 곳이 없어 엔진에서 빠진다.
    REQUIRE(
        scene.Edit<ControlMix>(MixId, "stages",
                               [](ObjectRegistry& objects, const ObjectAccessContext& access,
                                  ObjectHandle handle, ControlMix& mix) noexcept {
                                   return objects.ClearElements(access, handle, mix.stages).IsOk();
                               }));
    scene.Frames(FadeFrames);
    const auto isBack = [](const AudioEngineSubsystem* audio) noexcept {
        return !MixScene::BusValue(audio) || MixScene::BusIs(audio, 1.0f);
    };
    CHECK(isBack(scene.Preview()) && isBack(tryout));

    // 끈 믹스는 고쳐도 다시 켜지지 않는다.
    scene.mixes.Deactivate(FixedId(MixId));
    REQUIRE(scene.Undo(MixId));
    scene.Frames(2);
    CHECK(!scene.mixes.IsActive(FixedId(MixId)));
}

TEST(EditorAudio_ControlMixesFollowModulatorEdits) {
    MixScene scene("EditorMixModulators", "EditorMixModulatorsEngine");
    REQUIRE(scene.made);
    REQUIRE(scene.tryout.Start(scene.preview.extensions));
    const AudioEngineSubsystem* const tryout = scene.tryout.Audio();
    REQUIRE(scene.mixes.Activate(FixedId(MixId)));
    scene.Frames(FadeFrames);
    REQUIRE(MixScene::BusIs(scene.Preview(), MixValue) && MixScene::BusIs(tryout, MixValue));

    // 버스의 생성기를 고치면 믹스를 다시 켜지 않아도 버스 값이 움직인다.
    REQUIRE(scene.SetLfoBypass(false));
    scene.Frames(2);
    CHECK(!MixScene::BusIs(scene.Preview(), MixValue) && !MixScene::BusIs(tryout, MixValue));
    REQUIRE(scene.Undo(LfoId));
    scene.Frames(2);
    CHECK(MixScene::BusIs(scene.Preview(), MixValue) && MixScene::BusIs(tryout, MixValue));
}

// Tryout이 잠깐 명령을 받지 못해도 편집은 사라지지 않는다. 오래 못 받으면 한 번 알리고 그만둔다.
TEST(EditorAudio_ControlMixesRetryWhileTryoutIsBusy) {
    MixScene scene("EditorMixBusy", "EditorMixBusyEngine");
    REQUIRE(scene.made);
    REQUIRE(scene.tryout.Start(scene.preview.extensions));
    const AudioEngineSubsystem* const tryout = scene.tryout.Audio();
    REQUIRE(scene.mixes.Activate(FixedId(MixId)));
    scene.Frames(FadeFrames);
    REQUIRE(MixScene::BusIs(tryout, MixValue));

    editor::test::GraphViewTestLogs logs;
    LogInstallScope installed(logs.logs);
    scene.tryout.busy = true;
    REQUIRE(scene.SetStageValue(0.2f));
    scene.Frames(2);
    CHECK(MixScene::BusIs(tryout, MixValue));
    scene.tryout.busy = false;
    scene.Frames(FadeFrames);
    CHECK(MixScene::BusIs(tryout, 0.2f) && MixScene::BusIs(scene.Preview(), 0.2f));
    logs.logs.Flush();
    CHECK(logs.capture.Count(LogLevel::Warning, KeptValuesWarning) == 0);

    scene.tryout.busy = true;
    REQUIRE(scene.SetStageValue(0.3f));
    scene.Frames(FadeFrames);
    logs.logs.Flush();
    CHECK(logs.capture.Count(LogLevel::Warning, KeptValuesWarning) == 1);
    scene.tryout.busy = false;
    REQUIRE(scene.SetStageValue(0.4f));
    scene.Frames(FadeFrames);
    CHECK(MixScene::BusIs(tryout, 0.4f));
}

// 쿠킹은 저장된 파일을 읽는다. 저장하지 않은 값은 시작할 때 건다.
TEST(EditorAudio_ControlMixesGiveTryoutUnsavedValues) {
    MixScene scene("EditorMixTryout", "EditorMixTryoutEngine");
    REQUIRE(scene.made);
    REQUIRE(scene.Packages().Open(FixedId(BusId)));
    ObjectRegistry& objects = scene.Packages().Registry();
    const ObjectAccessContext access = scene.Packages().Access();
    ControlModulatorRef saved;
    {
        auto bus = objects.Resolve<ControlBus>(access, RepresentativeOf(scene.Packages(), BusId));
        REQUIRE(bus && bus.Value().Get());
        // 다시 연 패키지와 엔진이 쓰는 키가 같다.
        CHECK(bus.Value().Get().Value()->Key() == AudioObjectKey(FixedId(BusId)));
        auto made = bus.Value().Get().Value()->MakeRef(scene.allocator, objects, access);
        REQUIRE(made);
        saved = made.Value();
    }

    REQUIRE(scene.SetLfoBypass(false));
    REQUIRE(scene.tryout.Start(scene.preview.extensions));
    AudioEngineSubsystem* const tryout = scene.tryout.Audio();
    // 게임이 저장된 에셋으로 만든 스냅숏이다.
    REQUIRE(tryout->RetainControlModulator(saved));
    scene.Frames(3);
    const Optional<float> edited = MixScene::BusValue(tryout);
    REQUIRE(edited);
    CHECK(edited.Value() < 1.0f);

    // 편집을 버리면 저장된 값으로 돌아간다.
    REQUIRE(scene.Packages().Close(FixedId(BusId)));
    REQUIRE(scene.editing.ClosePackage(FixedId(LfoId), true));
    scene.Frames(3);
    CHECK(MixScene::BusIs(tryout, 1.0f));
}

TEST(EditorAudio_ControlMixesFollowPackages) {
    MixScene scene("EditorMixPackages", "EditorMixPackagesEngine");
    REQUIRE(scene.made);
    const AssetId mix = FixedId(MixId);

    // 저장하지 않고 닫으면 파일의 값으로 돌아간다. 창을 닫아도 믹스는 켜져 있다.
    REQUIRE(scene.SetStageValue(0.2f));
    REQUIRE(scene.mixes.Activate(mix));
    scene.Frames(FadeFrames);
    REQUIRE(MixScene::BusIs(scene.Preview(), 0.2f));
    REQUIRE(scene.editing.ClosePackage(mix, true));
    scene.Frames(FadeFrames);
    CHECK(scene.mixes.IsActive(mix) && MixScene::BusIs(scene.Preview(), MixValue));

    // 한 번도 저장하지 않은 믹스도 켜진다. 버리면 꺼진다.
    constexpr uint64 NewId = 3650;
    auto path = ParseLogicalPath(scene.allocator, "/Game/Sounds/NewMix");
    REQUIRE(path);
    REQUIRE(scene.Packages().Open(FixedId(BusId)));
    REQUIRE(scene.Packages().Create(path.Value(), GeneratedType<ControlMix>::Id(), FixedId(NewId)));
    REQUIRE(scene.preview.sounds.Write<ControlMix>(
        NewId, [&](ObjectRegistry& objects, ObjectHandle handle, ControlMix& value) noexcept {
            return scene.AddStage(objects, objects.OwnerAccess(), handle, value);
        }));
    REQUIRE(scene.tryout.Start(scene.preview.extensions));
    REQUIRE(scene.mixes.Activate(FixedId(NewId)));
    scene.Frames(2);
    CHECK(scene.tryout.Audio()->IsControlMixActive(AudioObjectKey(FixedId(NewId))));
    REQUIRE(scene.editing.ClosePackage(FixedId(NewId), true));
    scene.Frames(2);
    CHECK(!scene.mixes.IsActive(FixedId(NewId)));
    CHECK(scene.mixes.IsActive(mix));

    // 디스크에서 다시 읽으면 파일의 값이다.
    REQUIRE(scene.SetStageValue(0.2f));
    scene.Frames(FadeFrames);
    REQUIRE(MixScene::BusIs(scene.Preview(), 0.2f));
    REQUIRE(scene.editing.Reload(mix, true));
    scene.Frames(FadeFrames);
    CHECK(MixScene::BusIs(scene.Preview(), MixValue));

    // 지운 믹스는 두 엔진에서 꺼진다.
    const AssetId other = FixedId(OtherMixId);
    REQUIRE(scene.mixes.Activate(other));
    scene.Frames(2);
    REQUIRE(scene.tryout.Audio()->IsControlMixActive(AudioObjectKey(other)));
    editor::AssetOperationReport report(scene.allocator);
    REQUIRE(scene.preview.sounds.scene.session.Delete(OtherMixPath, editor::AssetDeleteMode::Force,
                                                      report));
    scene.Frames(2);
    CHECK(!scene.mixes.IsActive(other) && scene.mixes.IsActive(mix));

    // 세션이 끝나면 미리듣기 엔진과 함께 꺼진다. 그 뒤의 편집은 듣지 않는다.
    scene.mixes.CloseSession();
    scene.preview.player.CloseSession();
    CHECK(!scene.mixes.IsActive(mix) && !scene.mixes.NeedsFrames());
    REQUIRE(scene.SetStageValue(0.1f));
    CHECK(!scene.mixes.NeedsFrames());
}

TEST(EditorAudio_ControlMixesReportFailures) {
    MixScene scene("EditorMixFailures", "EditorMixFailuresEngine");
    REQUIRE(scene.made);
    constexpr uint64 MissingMixId = 3660;
    CHECK(!scene.mixes.Activate(FixedId(MissingMixId)));
    CHECK(scene.list->Count() == 1 && !scene.mixes.IsActive(FixedId(MissingMixId)));
    // 다른 종류의 에셋이다.
    CHECK(scene.mixes.Solo(FixedId(BusId)).Error() == ErrorCode::TypeMismatch);
    CHECK(scene.list->Count() == 2);

    // 켜지 않은 것을 끄는 일은 실패가 아니다.
    scene.mixes.Deactivate(FixedId(MixId));
    scene.mixes.DeactivateAll();
    CHECK(scene.list->Count() == 2);

    scene.preview.extensions.AttachAssetSession(nullptr);
    CHECK(scene.mixes.Activate(FixedId(MixId)).Error() == ErrorCode::NotReady);
    scene.preview.extensions.AttachAssetSession(&scene.preview.sounds.scene.session);
}

} // namespace editor_control_mixes_tests_file

#endif // ROCKS_WITH_EDITOR_DATA

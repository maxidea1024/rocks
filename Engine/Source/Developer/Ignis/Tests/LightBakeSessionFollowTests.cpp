// 굽는 동안 고친 것을 따라가는 세션의 시험이다(Docs/Design/Ignis 14.20.9·14.20.10절 IG-V6b).
// worker는 진짜 프로세스다. 상태는 Update에서만 바뀌므로, worker가 얼마나 빨리 끝나는지는 결과와
// 무관하다.
#include "../Private/Session/BakeSessionFolder.h"
#include "../Private/Session/CheckPublishLevels.h"
#include "IgnisMaterialExtractFixture.h"
#include "LightBakePreviewFixture.h"

#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <Core/Text/StringBuilder.h>
#include <Platform/Sync.h>
#include <Progress/ProgressHub.h>
#include <Progress/ProgressSnapshot.h>

#if ROCKS_WITH_EDITOR_DATA

namespace rocks::light_bake_session_follow_tests_file {

namespace {

using namespace rocks::light_bake_preview_test;

constexpr StringView ExitEarly[] = {"--test-hooks", "--test-exit-after=1"};
// 메시 하나를 옮긴 x다(cm).
constexpr double FirstX = 11.0;
constexpr double SecondX = 37.0;
// 시험하는 동안 지나지 않는 시간이다.
constexpr uint32 LongDelayMilliseconds = 3'600'000;
// 아무것도 하지 않아야 하는 동안 Update를 부르는 횟수다.
constexpr uint32 WaitingFrames = 50;
// 10 ms씩 기다리는 가장 많은 횟수다.
constexpr uint32 LongWaits = 6000;
// 뒤 스레드가 하던 일을 마치게 두는 시간이다. 얼마를 쉬든 답은 같아야 하고, 쉬면 Update가 끝난 일을
// 한꺼번에 보는 길을 지난다.
constexpr uint32 SettleMilliseconds = 200;
// 프레임 사이에 뒤 스레드가 다음 창구의 일까지 가게 두는 시간이다.
constexpr uint32 FrameMilliseconds = 20;
// 시험이 도는 동안 다 구울 수 없는 표본의 수다.
constexpr int32 EndlessSamples = 65536;
constexpr usize MaximumOutputBytes = 64u * 1024u * 1024u;

// 따라가는 굽기를 할 때마다 하는 일이다.
enum class Stage : uint8 {
    // 처음 장면을 읽는다.
    FirstRead,
    // 굽는 동안 고친 장면을 읽는다.
    Reading,
    // 고친 장면을 구울 수 없다.
    Blocked,
    // 앞의 worker가 끝나기를 기다린다.
    Retiring,
};

constexpr Stage Stages[] = {Stage::FirstRead, Stage::Reading, Stage::Blocked, Stage::Retiring};

// 붙잡는 동안 굽기 스레드가 끝나지 않게 한다. 다 구운 시도도 물러나는 중에 머문다.
class BakeThreadGate {
public:
    // LightBakeRequest::bakeThreadEnding이다.
    static void Pass(void* context) noexcept {
        auto& self = *static_cast<BakeThreadGate*>(context);
        platform::LockGuard lock(self.mutex_);
        while (self.isHeld_) {
            (void)self.changed_.Wait(self.mutex_);
        }
    }

    void SetHeld(bool isHeld) noexcept {
        {
            platform::LockGuard lock(mutex_);
            isHeld_ = isHeld;
        }

        changed_.NotifyAll();
    }

private:
    platform::Mutex mutex_;
    platform::ConditionVariable changed_;
    bool isHeld_ = false;
};

// 사는 동안 gate를 붙잡는다. 세션보다 늦게 만들어, 시험이 중간에 끝나도 세션보다 먼저 놓는다.
class BakeThreadHold {
public:
    explicit BakeThreadHold(BakeThreadGate& gate) noexcept : gate_(gate) {
        gate_.SetHeld(true);
    }

    ~BakeThreadHold() {
        gate_.SetHeld(false);
    }

    BakeThreadHold(const BakeThreadHold&) = delete;
    BakeThreadHold& operator=(const BakeThreadHold&) = delete;

private:
    BakeThreadGate& gate_;
};

// path에서 앞의 folder를 뺀 것이다.
StringView SuffixOf(StringView path, StringView folder) noexcept {
    return path.SliceBytes(folder.ByteCount(), path.ByteCount() - folder.ByteCount());
}

struct FollowScene : PreviewScene {
    explicit FollowScene(const char* tag) noexcept : PreviewScene(tag) {
    }

    // 고치면 다음 Update에 바로 읽는 요청이다.
    LightBakeRequest FollowRequest() noexcept {
        LightBakeRequest request = Request();
        request.preview = true;
        request.followEdits = true;
        request.editDelayMilliseconds = 0;
        request.bakeThreadEnding = &BakeThreadGate::Pass;
        request.bakeThreadEndingContext = &gate;
        return request;
    }

    bool SetBackend(LightBakeBackend backend) noexcept {
        return EditSettings([backend](WorldSettings& settings) noexcept {
            settings.lightBakeSettings.backend = backend;
        });
    }

    bool SetSamples(int32 samples) noexcept {
        return EditSettings([samples](WorldSettings& settings) noexcept {
            settings.lightBakeSettings.giSamples = samples;
        });
    }

    // Main의 첫 메시가 쓰는 머티리얼을 바꾼다.
    bool SetFirstMaterial(AssetId material) noexcept {
        SoftObjectRef<MaterialBase> reference(env.allocator);
        return reference.TryAssign(material, "").IsOk() &&
               static_cast<bool>(GetWorld().With<StaticMeshComponent>(
                   FindFirstMesh(mainLevel), [&](StaticMeshComponent& component) noexcept {
                       return component.SetMaterial(0, reference);
                   }));
    }

    // World의 Level을 모두 따라간다. 저장하지 않은 빈 Level은 없앤다.
    LightBakeRequest AllLevelsRequest() noexcept {
        CHECK(GetWorld().DestroyLevel(target.level));
        LightBakeRequest request = FollowRequest();
        request.buildLevels = {};
        return request;
    }

    // 없앤 Sub를 다시 연다.
    bool AddSubLevel() noexcept {
        CornellBoxOptions options;
        options.guidSeed = OtherSeed;
        options.center = Vec3d(SubLevelOffset, 0.0, 0.0);
        subLevel = BuildLevel(4, options, FixedId(SubLevelId), false);
        return !subLevel.IsNull();
    }

    bool Move(LightBakeSession& session, double x) noexcept {
        return MoveFirstMesh(mainLevel, x) && session.FlushEdits(GetWorld()).IsOk();
    }

    // 처음 구울 때까지 부른다. 그 바로 뒤에 고치면 worker가 이미 끝났어도 저장하기 전이다.
    bool StartBaking(LightBakeSession& session, const LightBakeRequest& request) noexcept {
        const bool isBaking = session.Start(GetWorld(), request).IsOk() &&
                              session.State() == LightBakeState::Extracting &&
                              PumpUntil(session, LightBakeState::Baking);
        if (!isBaking) {
            PrintProblems(session.Outcome());
        }

        return isBaking;
    }

    // 굽기를 시작해 stage에 이른다. 앞의 시험이 장면을 고쳤어도 된다.
    bool Reach(LightBakeSession& session, Stage stage, double x) noexcept {
        const LightBakeRequest request = FollowRequest();
        if (!SetBackend(LightBakeBackend::Cpu)) {
            return false;
        }

        if (stage == Stage::FirstRead) {
            return session.Start(GetWorld(), request).IsOk() &&
                   session.State() == LightBakeState::Extracting &&
                   session.EditStatus().state == LightBakeEditState::Updating;
        }

        if (!StartBaking(session, request) ||
            session.EditStatus().state != LightBakeEditState::Current) {
            return false;
        }

        if (stage == Stage::Blocked) {
            return SetBackend(LightBakeBackend::Gpu) && session.FlushEdits(GetWorld()).IsOk() &&
                   session.EditStatus().state == LightBakeEditState::Blocked;
        }

        if (stage == Stage::Retiring) {
            const BakeThreadHold hold(gate);
            return Move(session, x) && session.State() == LightBakeState::Baking &&
                   session.EditStatus() == LightBakeEditStatus{LightBakeEditState::Updating};
        }

        if (!MoveFirstMesh(mainLevel, x)) {
            return false;
        }

        session.NoteEdited();
        return session.Update(&GetWorld()).IsOk() && session.State() == LightBakeState::Baking &&
               session.EditStatus() == LightBakeEditStatus{LightBakeEditState::Updating};
    }

    String OutputPath(StringView name) noexcept {
        auto path = TryFormat(env.allocator, "{}/{}", project.layout.IntermediateDirectory(), name);
        CHECK(path);
        return path ? rocks::Move(path.Value()) : String(env.allocator);
    }

    Array<String> FilesIn(StringView path) noexcept {
        Array<String> files(env.allocator);
        bool exists = false;
        CHECK(ListDirectoryFiles(platform::PhysicalFileSystem(), path, "", files, exists));
        return files;
    }

    // 두 폴더에 같은 이름의 같은 파일들이 있는지다.
    bool SameFolders(StringView left, StringView right) noexcept {
        const Array<String> names = FilesIn(left);
        if (names.IsEmpty() || names.Size() != FilesIn(right).Size()) {
            return false;
        }

        for (const String& name : names) {
            auto other = TryFormat(env.allocator, "{}{}", right, SuffixOf(name.View(), left));
            CHECK(other);
            if (!SameBytes(Read(name.View()).View(), Read(other.Value().View()).View())) {
                return false;
            }
        }

        return true;
    }

    Array<uint8> Read(StringView path) noexcept {
        Array<uint8> bytes(env.allocator);
        bool exists = false;
        CHECK(
            ReadWholeFile(platform::PhysicalFileSystem(), path, MaximumOutputBytes, bytes, exists));
        CHECK((exists && !bytes.IsEmpty()));
        return bytes;
    }

    // 남아 있는 장면 폴더의 이름이다.
    Array<String> Revisions() noexcept {
        auto root = TryFormat(env.allocator, "{}/Ignis/{}", project.layout.IntermediateDirectory(),
                              FixedId(MainLevelId).value);
        CHECK(root);
        return FoldersIn(root.Value().View());
    }

    // revision 폴더에 있는 것의 경로다.
    String RevisionPath(StringView revision, StringView name) noexcept {
        auto path =
            TryFormat(env.allocator, "{}/Ignis/{}/{}/{}", project.layout.IntermediateDirectory(),
                      FixedId(MainLevelId).value, revision, name);
        CHECK(path);
        return path ? rocks::Move(path.Value()) : String(env.allocator);
    }

    bool HasResult(StringView revision) noexcept {
        const String path = RevisionPath(revision, "out/result.rigr");
        bool exists = false;
        return platform::PhysicalFileSystem().FileExists(path.Data(), path.ByteCount(), exists) &&
               exists;
    }

    // 미리보기가 켜지고 worker가 결과를 다 쓸 때까지 부른다. 그동안 저장하지 않는다.
    bool BakeWithoutSaving(LightBakeSession& session, StringView revision) noexcept {
        session.SetEditing(true);
        while (session.PreviewStatus().state != LightBakePreviewState::Ready ||
               !HasResult(revision)) {
            if (!session.Update(&GetWorld()) || !session.IsRunning()) {
                return false;
            }

            platform::SleepFor(1);
        }

        session.SetEditing(false);
        return true;
    }

    // worker가 결과를 다 쓴 뒤에도 저장을 시작하지 않는지다.
    bool WaitsAfterComputing(LightBakeSession& session) noexcept {
        const Array<String> revisions = Revisions();
        if (revisions.Size() != 1) {
            return false;
        }

        for (uint32 frame = 0; frame < WaitingFrames;) {
            if (!session.Update(&GetWorld()) || session.State() != LightBakeState::Baking ||
                session.NeedsLock()) {
                return false;
            }

            frame += HasResult(revisions[0].View()) ? 1u : 0u;
            platform::SleepFor(1);
        }

        return true;
    }

    // worker를 restarts번 다시 띄울 때까지 부른다.
    bool PumpUntilRestarts(LightBakeSession& session, uint32 restarts) noexcept {
        while (session.IsRunning() && session.EditStatus().restarts < restarts) {
            if (!session.Update(&GetWorld())) {
                return false;
            }

            platform::SleepFor(1);
        }

        return session.EditStatus().restarts == restarts;
    }

    BakeThreadGate gate;
};

// 진행 표시의 최상위 작업이다. 문구는 message에 적는다.
ProgressTaskId TopTask(FollowScene& scene, String& message) noexcept {
    ProgressSnapshot snapshot(scene.env.allocator);
    uint64 cursor = 0;
    if (!ProgressHub::Get().Snapshot(snapshot, cursor)) {
        return NoProgressTask;
    }

    for (const ProgressTaskView& task : snapshot.tasks) {
        if (task.parent == NoProgressTask) {
            CHECK(message.TryAssign(task.DisplayMessage().SourcePattern()));
            return task.id;
        }
    }

    return NoProgressTask;
}

} // namespace

// 굽는 동안 옮긴 물체는 옮긴 장면을 처음부터 구운 것과 byte까지 같은 결과가 된다.
TEST(LightBakeSessionFollow_MovedObjectMatchesFreshBake) {
    FollowScene scene("LightBakeFollowMoved");
    REQUIRE(scene.ready);
    const String before = scene.OutputPath("Before");
    const String followed = scene.OutputPath("Followed");
    const String fresh = scene.OutputPath("Fresh");
    LightBakeRequest request = scene.Request();
    LightBakeSession session;
    request.outputDirectory = before.View();
    REQUIRE(session.Start(scene.GetWorld(), request));
    REQUIRE(scene.Finish(session) == LightBakeResult::Succeeded);
    CHECK(session.EditStatus() == LightBakeEditStatus{});

    LightBakeRequest following = scene.FollowRequest();
    following.outputDirectory = followed.View();
    REQUIRE(scene.StartBaking(session, following));
    {
        const BakeThreadHold hold(scene.gate);
        REQUIRE(scene.Move(session, FirstX));
        CHECK(session.EditStatus().state == LightBakeEditState::Updating);
    }

    REQUIRE(scene.Finish(session) == LightBakeResult::Succeeded);
    CHECK(session.Outcome().restarts == 1);
    CHECK((session.Outcome().longestJob.nanoseconds > 0 &&
           !session.Outcome().longestJob.name.IsEmpty()));
    CHECK(session.EditStatus() == LightBakeEditStatus{});

    request.outputDirectory = fresh.View();
    REQUIRE(session.Start(scene.GetWorld(), request));
    REQUIRE(scene.Finish(session) == LightBakeResult::Succeeded);
    CHECK(session.Outcome().restarts == 0);
    CHECK(scene.SameFolders(followed.View(), fresh.View()));
    CHECK(!scene.SameFolders(before.View(), fresh.View()));
}

// 장면은 그대로이고 지문만 달라지는 편집은 worker를 다시 띄우지 않고 새 지문으로 저장한다.
TEST(LightBakeSessionFollow_SameSceneKeepsWorker) {
    FollowScene scene("LightBakeFollowSame");
    REQUIRE(scene.ready);
    const auto setOverride = [&](bool isOverridden) noexcept {
        return static_cast<bool>(scene.GetWorld().With<StaticMeshComponent>(
            scene.FindFirstMesh(scene.mainLevel), [&](StaticMeshComponent& component) noexcept {
                component.SetOverrideLightMapRes(isOverridden);
            }));
    };
    REQUIRE(scene.EditFirstMesh(scene.mainLevel, StaticMeshDefaultLightMapResolution));
    LightBakeSession session;
    REQUIRE(scene.StartBaking(session, scene.FollowRequest()));
    REQUIRE(setOverride(false));
    REQUIRE(session.FlushEdits(scene.GetWorld()));
    CHECK(session.EditStatus().state == LightBakeEditState::Current);
    REQUIRE(scene.Finish(session) == LightBakeResult::Succeeded);
    CHECK(session.Outcome().restarts == 0);

    LightBakeRequest request = scene.Request();
    request.skipIfCurrent = true;
    REQUIRE(session.Start(scene.GetWorld(), request));
    CHECK(session.Outcome().result == LightBakeResult::UpToDate);
    // 따라가는 굽기도 처음 장면이 최신이면 굽지 않는다.
    LightBakeRequest following = scene.FollowRequest();
    following.skipIfCurrent = true;
    REQUIRE(session.Start(scene.GetWorld(), following));
    CHECK(scene.Finish(session) == LightBakeResult::UpToDate);
    // 되돌리면 지문이 다르다.
    REQUIRE(setOverride(true));
    REQUIRE(session.Start(scene.GetWorld(), request));
    REQUIRE(session.State() == LightBakeState::Baking);
    session.Cancel();
    CHECK(scene.Finish(session) == LightBakeResult::Cancelled);
}

// 구울 수 없게 고치면 앞의 장면을 계속 굽지만 저장하지 않는다. 되돌리면 이어서 저장한다.
TEST(LightBakeSessionFollow_BlockedEditWaits) {
    FollowScene scene("LightBakeFollowBlocked");
    REQUIRE(scene.ready);
    LightBakeRequest request = scene.FollowRequest();
    request.lock = nullptr;
    LightBakeSession session;
    REQUIRE(scene.StartBaking(session, request));
    CHECK(session.EditDiagnostics().IsEmpty());
    // 시작 검사가 막는다.
    REQUIRE(scene.SetBackend(LightBakeBackend::Gpu));
    REQUIRE(session.FlushEdits(scene.GetWorld()));
    CHECK((session.EditStatus() ==
           LightBakeEditStatus{.state = LightBakeEditState::Blocked, .blocks = 1}));
    CHECK(session.EditDiagnostics().Size() == 1);
    REQUIRE(scene.SetBackend(LightBakeBackend::Cpu));
    REQUIRE(session.FlushEdits(scene.GetWorld()));
    CHECK((session.EditStatus() ==
           LightBakeEditStatus{.state = LightBakeEditState::Current, .blocks = 1}));
    CHECK(session.EditDiagnostics().IsEmpty());

    // 추출이 막는다: 없는 머티리얼이다.
    AssetId used;
    REQUIRE(scene.GetWorld().With<StaticMeshComponent>(
        scene.FindFirstMesh(scene.mainLevel), [&](StaticMeshComponent& component) noexcept {
            used = component.OverrideMaterial(0)->asset;
        }));
    REQUIRE(scene.SetFirstMaterial(AssetId{Guid{0x4c4f5354u, 1}}));
    REQUIRE(session.FlushEdits(scene.GetWorld()));
    CHECK(session.EditStatus().state == LightBakeEditState::Blocked);
    CHECK(!session.EditDiagnostics().IsEmpty());
    CHECK(scene.WaitsAfterComputing(session));

    REQUIRE(scene.SetFirstMaterial(used));
    session.NoteEdited();
    while (session.IsRunning() && !session.NeedsLock()) {
        REQUIRE(session.Update(&scene.GetWorld()));
        platform::SleepFor(1);
    }

    REQUIRE(session.SetLock(scene.project.lock));
    CHECK(scene.Finish(session) == LightBakeResult::Succeeded);
    CHECK((session.Outcome().restarts == 0 && session.EditDiagnostics().IsEmpty()));

    // 처음 장면을 구울 수 없으면 따라가지 않는 굽기처럼 끝난다.
    REQUIRE(scene.SetBackend(LightBakeBackend::Gpu));
    REQUIRE(session.Start(scene.GetWorld(), scene.FollowRequest()));
    CHECK((!session.IsRunning() && session.Outcome().result == LightBakeResult::Blocked));
    REQUIRE((scene.SetBackend(LightBakeBackend::Cpu) &&
             scene.SetFirstMaterial(AssetId{Guid{0x4c4f5354u, 1}})));
    REQUIRE(session.Start(scene.GetWorld(), scene.FollowRequest()));
    CHECK(scene.PumpUntil(session, LightBakeState::Finished));
    CHECK(session.Outcome().result == LightBakeResult::Blocked);
    CHECK(!session.Outcome().diagnostics.IsEmpty());
}

// 편집을 알린 뒤 조용해질 때까지, 끌기가 끝날 때까지 읽지도 저장하지도 않는다.
TEST(LightBakeSessionFollow_WaitsForQuiet) {
    FollowScene scene("LightBakeFollowQuiet");
    REQUIRE(scene.ready);
    LightBakeRequest request = scene.FollowRequest();
    request.editDelayMilliseconds = LongDelayMilliseconds;
    LightBakeSession session;
    CHECK(session.FlushEdits(scene.GetWorld()).Error() == ErrorCode::InvalidArgument);
    REQUIRE(scene.StartBaking(session, request));
    session.NoteEdited();
    CHECK(scene.WaitsAfterComputing(session));
    CHECK(session.EditStatus() == LightBakeEditStatus{LightBakeEditState::Waiting});
    // 달라진 것이 없으면 그대로 이어 간다.
    REQUIRE(session.FlushEdits(scene.GetWorld()));
    CHECK(session.EditStatus() == LightBakeEditStatus{LightBakeEditState::Current});

    session.SetEditing(true);
    REQUIRE(scene.MoveFirstMesh(scene.mainLevel, FirstX));
    CHECK(session.FlushEdits(scene.GetWorld()).Error() == ErrorCode::Busy);
    CHECK(scene.WaitsAfterComputing(session));
    CHECK(session.EditStatus() == LightBakeEditStatus{LightBakeEditState::Waiting});
    session.SetEditing(false);
    REQUIRE(session.Update(&scene.GetWorld()));
    CHECK(session.EditStatus() == LightBakeEditStatus{LightBakeEditState::Waiting});
    {
        const BakeThreadHold hold(scene.gate);
        REQUIRE(session.FlushEdits(scene.GetWorld()));
        CHECK(session.EditStatus() == LightBakeEditStatus{LightBakeEditState::Updating});
    }

    CHECK(scene.Finish(session) == LightBakeResult::Succeeded);
    CHECK(session.Outcome().restarts == 1);
    CHECK(session.FlushEdits(scene.GetWorld()).Error() == ErrorCode::InvalidArgument);
}

// 알리지 않은 에셋 편집도 저장하기 전에 알아낸다.
TEST(LightBakeSessionFollow_NoticesAssetEdits) {
    FollowScene scene("LightBakeFollowAsset");
    REQUIRE(scene.ready);
    LightBakeSession session;
    REQUIRE(scene.StartBaking(session, scene.FollowRequest()));
    REQUIRE(EditAsset<Material>(
        scene.service.Packages(), Materials.white,
        [](Material& material) noexcept { material.lightBakeSettings.diffuseBoost = 0.5f; }));
    CHECK(scene.Finish(session) == LightBakeResult::Succeeded);
    CHECK(session.Outcome().restarts == 1);
}

// 프레임마다 조금씩 봐도, 저장하기 전에는 에셋을 모두 본다.
TEST(LightBakeSessionFollow_ChecksEveryAssetBeforeSaving) {
    FollowScene scene("LightBakeFollowRound");
    REQUIRE(scene.ready);
    LightBakeRequest request = scene.FollowRequest();
    LightBakeSession session;
    request.assetChecksPerUpdate = 0;
    CHECK(session.Start(scene.GetWorld(), request).Error() == ErrorCode::InvalidArgument);
    request.assetChecksPerUpdate = 1;
    // 어느 에셋을 먼저 보는지 모르므로 저마다 고쳐 본다.
    float boost = 0.0f;
    for (const AssetId& material : {Materials.white, Materials.red, Materials.green}) {
        REQUIRE(scene.StartBaking(session, request));
        const Array<String> revisions = scene.Revisions();
        REQUIRE(revisions.Size() == 1);
        // 다 구울 때까지 Update를 부르지 않는다.
        for (uint32 wait = 0; wait < LongWaits && !scene.HasResult(revisions[0].View()); ++wait) {
            platform::SleepFor(10);
        }

        REQUIRE(scene.HasResult(revisions[0].View()));
        platform::SleepFor(SettleMilliseconds);
        boost += 0.25f;
        REQUIRE(EditAsset<Material>(
            scene.service.Packages(), material,
            [boost](Material& value) noexcept { value.lightBakeSettings.diffuseBoost = boost; }));
        CHECK(scene.Finish(session) == LightBakeResult::Succeeded);
        CHECK(session.Outcome().restarts == 1);
    }
}

// 고친 것이 남아 있으면 worker가 실패해도 끝내지 않는다. 고친 장면의 worker도 실패하면 끝난다.
TEST(LightBakeSessionFollow_EditOutlivesWorkerFailure) {
    FollowScene scene("LightBakeFollowFailure");
    REQUIRE(scene.ready);
    LightBakeRequest request = scene.FollowRequest();
    request.editDelayMilliseconds = LongDelayMilliseconds;
    request.extraWorkerArguments = Span<const StringView>(ExitEarly);
    LightBakeSession session;
    REQUIRE(scene.StartBaking(session, request));
    REQUIRE(scene.MoveFirstMesh(scene.mainLevel, FirstX));
    session.NoteEdited();
    // worker가 언제 끝나든 세션은 계속 돈다.
    for (uint32 frame = 0; frame < WaitingFrames * 10; ++frame) {
        REQUIRE((session.Update(&scene.GetWorld()) && session.IsRunning()));
        platform::SleepFor(1);
    }

    REQUIRE(session.FlushEdits(scene.GetWorld()));
    CHECK(scene.PumpUntil(session, LightBakeState::Finished));
    CHECK(session.Outcome().result == LightBakeResult::ComputeFailed);
    CHECK(session.Outcome().restarts == 1);
}

// 초벌까지 끝난 장면을 고쳤다가 되돌리면 그 폴더의 끝난 단위를 이어 쓴다. 앞의 worker가
// 아직 물러나는 중이든, 물러나 고친 장면의 worker가 이미 떴든 같다.
TEST(LightBakeSessionFollow_UndoResumesOldFolder) {
    for (const bool isRetiring : {true, false}) {
        // 앞의 반복이 다 구운 폴더를 이어 쓰지 않게 장면을 새로 만든다.
        FollowScene scene("LightBakeFollowUndo");
        REQUIRE(scene.ready);
        REQUIRE(scene.MoveFirstMesh(scene.mainLevel, FirstX));
        LightBakeSession session;
        REQUIRE(scene.StartBaking(session, scene.FollowRequest()));
        const Array<String> first = scene.Revisions();
        REQUIRE(first.Size() == 1);
        const String units = scene.RevisionPath(first[0].View(), "out/units");
        REQUIRE(scene.BakeWithoutSaving(session, first[0].View()));
        const usize done = scene.FilesIn(units.View()).Size();
        CHECK(done > 0);
        {
            const BakeThreadHold hold(scene.gate);
            REQUIRE(scene.Move(session, SecondX));
            CHECK((session.EditStatus().restarts == 0 && scene.Revisions().Size() == 2));
            if (isRetiring) {
                REQUIRE(scene.Move(session, FirstX));
                CHECK(session.EditStatus().restarts == 0);
                // 뜬 적이 없는 장면의 폴더는 지운다.
                const Array<String> last = scene.Revisions();
                CHECK((last.Size() == 1 && last[0].View() == first[0].View()));
            }
        }

        if (!isRetiring) {
            REQUIRE(scene.PumpUntilRestarts(session, 1));
            REQUIRE(scene.Move(session, FirstX));
        }

        const uint32 restarts = isRetiring ? 1u : 2u;
        REQUIRE(scene.PumpUntilRestarts(session, restarts));
        CHECK(scene.FilesIn(units.View()).Size() >= done);
        CHECK(scene.Finish(session) == LightBakeResult::Succeeded);
        CHECK(session.Outcome().restarts == restarts);
    }
}

// 미리보기가 켜졌던 장면의 폴더는, 그 뒤의 장면이 미리보기까지 가지 못하고 물러나도 남는다.
TEST(LightBakeSessionFollow_KeepsLastPreviewedFolder) {
    FollowScene scene("LightBakeFollowKept");
    REQUIRE(scene.ready);
    REQUIRE(scene.MoveFirstMesh(scene.mainLevel, FirstX));
    LightBakeSession session;
    REQUIRE(scene.StartBaking(session, scene.FollowRequest()));
    const Array<String> first = scene.Revisions();
    REQUIRE((first.Size() == 1 && scene.BakeWithoutSaving(session, first[0].View())));
    const String units = scene.RevisionPath(first[0].View(), "out/units");
    const usize done = scene.FilesIn(units.View()).Size();
    CHECK(done > 0);
    // 다 굽지 못할 장면이다. worker를 띄운 Update 뒤에는 Update를 부르지 않아 미리보기도 없다.
    REQUIRE(scene.SetSamples(EndlessSamples));
    session.NoteEdited();
    while (session.IsRunning() && session.EditStatus().restarts == 0) {
        REQUIRE(session.Update(&scene.GetWorld()));
        platform::SleepFor(1);
    }

    {
        const BakeThreadHold hold(scene.gate);
        REQUIRE((scene.SetSamples(1) && scene.Move(session, SecondX)));
        CHECK(scene.Revisions().Size() == 3);
        CHECK(scene.FilesIn(units.View()).Size() == done);
        REQUIRE(scene.Move(session, FirstX));
    }

    CHECK(scene.Finish(session) == LightBakeResult::Succeeded);
    CHECK(session.Outcome().restarts == 2);
}

// 굽던 Level이 없어지면 고친 장면은 구울 수 없다. 따라가기를 끄면 앞의 결과를 파일로 저장한다.
TEST(LightBakeSessionFollow_RemovedLevelBlocks) {
    FollowScene scene("LightBakeFollowRemoved");
    REQUIRE(scene.ready);
    LightBakeRequest request = scene.FollowRequest();
    request.buildLevels = Span<const ObjectHandle>(&scene.subLevel, 1);
    LightBakeSession session;
    REQUIRE(scene.StartBaking(session, request));
    REQUIRE(scene.GetWorld().DestroyLevel(scene.subLevel));
    REQUIRE(session.FlushEdits(scene.GetWorld()));
    CHECK((session.EditStatus() ==
           LightBakeEditStatus{.state = LightBakeEditState::Blocked, .blocks = 1}));
    REQUIRE(session.EditDiagnostics().Size() == 1);
    CHECK(session.EditDiagnostics()[0].code == IgnisDiagnosticCode::BakeRefused);
    CHECK(session.EditDiagnostics()[0].detail ==
          static_cast<uint64>(bake_session::BakeRefusal::NoLevels));
    session.SetFollowingEdits(false);
    CHECK(scene.Finish(session) == LightBakeResult::Succeeded);
    CHECK(scene.project.files.Has(SubDataFile));
}

// 모든 Level을 굽는 동안 Level을 빼고 되돌리면 그때의 Level들을 굽는다.
TEST(LightBakeSessionFollow_LevelSetFollows) {
    FollowScene scene("LightBakeFollowLevels");
    REQUIRE(scene.ready);
    LightBakeRequest request = scene.AllLevelsRequest();
    LightBakeSession session;
    REQUIRE(scene.StartBaking(session, request));
    REQUIRE(scene.GetWorld().DestroyLevel(scene.subLevel));
    REQUIRE(session.FlushEdits(scene.GetWorld()));
    while (session.IsRunning() && session.EditStatus().restarts == 0) {
        REQUIRE(session.Update(&scene.GetWorld()));
        platform::SleepFor(1);
    }

    CHECK(session.PreviewObjects().Size() == CornellInstances);
    REQUIRE(scene.AddSubLevel());
    REQUIRE(session.FlushEdits(scene.GetWorld()));
    CHECK(scene.Finish(session) == LightBakeResult::Succeeded);
    CHECK((session.Outcome().restarts == 2 && session.Outcome().levels.Size() == 2));
    CHECK((scene.project.files.Has(MainDataFile) && scene.project.files.Has(SubDataFile)));
}

// 다른 곳에서 굽고 있는 Level이 들어오면 막힌다. 놓으면 고치지 않아도 이어 간다.
TEST(LightBakeSessionFollow_BusyLevelIsRetried) {
    FollowScene scene("LightBakeFollowBusy");
    REQUIRE((scene.ready && scene.GetWorld().DestroyLevel(scene.subLevel)));
    LightBakeRequest request = scene.AllLevelsRequest();
    LightBakeSession session;
    REQUIRE(scene.StartBaking(session, request));
    REQUIRE(scene.AddSubLevel());
    {
        const AssetId sub = FixedId(SubLevelId);
        AssetId busy;
        bake_session::BakeSessionFolder other;
        REQUIRE(other.Lock(request.intermediateDirectory, Span<const AssetId>(&sub, 1), sub, busy));
        REQUIRE((other.IsLocked() && busy.IsNull()));
        REQUIRE(session.FlushEdits(scene.GetWorld()));
        CHECK((session.EditStatus() ==
               LightBakeEditStatus{.state = LightBakeEditState::Blocked, .blocks = 1}));
        REQUIRE(session.EditDiagnostics().Size() == 1);
        CHECK(session.EditDiagnostics()[0].detail ==
              static_cast<uint64>(bake_session::BakeRefusal::AlreadyBaking));
        CHECK(session.State() == LightBakeState::Baking);
    }

    CHECK(scene.Finish(session) == LightBakeResult::Succeeded);
    CHECK((session.Outcome().restarts == 1 && session.Outcome().levels.Size() == 2));
}

// 고친 장면의 폴더를 쓰지 못해도 도는 worker는 남는다. 쓸 수 있게 되면 이어 간다.
TEST(LightBakeSessionFollow_FolderFailureIsRetried) {
    FollowScene scene("LightBakeFollowFolder");
    REQUIRE(scene.ready);
    // 옮긴 장면의 폴더 이름을 알아낸다.
    String moved(scene.env.allocator);
    LightBakeSession session;
    {
        LightBakeRequest request = scene.Request();
        REQUIRE(scene.MoveFirstMesh(scene.mainLevel, SecondX));
        REQUIRE(session.Start(scene.GetWorld(), request));
        const Array<String> revisions = scene.Revisions();
        REQUIRE(revisions.Size() == 1);
        REQUIRE(moved.TryAssign(revisions[0].View()));
        session.Cancel();
        REQUIRE(scene.Finish(session) == LightBakeResult::Cancelled);
    }

    REQUIRE(scene.MoveFirstMesh(scene.mainLevel, FirstX));
    REQUIRE(scene.StartBaking(session, scene.FollowRequest()));
    // 장면 파일의 자리에 폴더가 있으면 쓸 수 없다.
    const String blocker = scene.RevisionPath(moved.View(), "scene.risc/taken");
    platform::FileSystem& files = platform::PhysicalFileSystem();
    REQUIRE(platform::MakeDirectoryTree(files, blocker.Data(), blocker.ByteCount()));
    REQUIRE(scene.Move(session, SecondX));
    CHECK(session.EditStatus().state == LightBakeEditState::Blocked);
    CHECK((session.EditStatus().error != ErrorCode::None && session.EditDiagnostics().IsEmpty()));
    CHECK((session.State() == LightBakeState::Baking && session.EditStatus().restarts == 0));
    const String scenePath = scene.RevisionPath(moved.View(), "scene.risc");
    REQUIRE(platform::DeleteDirectoryTree(files, scenePath.Data(), scenePath.ByteCount()));
    CHECK(scene.Finish(session) == LightBakeResult::Succeeded);
    CHECK((session.Outcome().restarts == 1 && session.Outcome().error == ErrorCode::None));
}

// 읽지 못한 까닭이 잠깐의 것이면 고치지 않아도 다시 읽는다.
TEST(LightBakeSessionFollow_BusyAssetIsRetried) {
    FollowScene scene("LightBakeFollowHeld");
    REQUIRE(scene.ready);
    const AssetId held{Guid{0x48454c44u, 1}};
    EditorPackageSet& packages = scene.service.Packages();
    REQUIRE(scene.project.files.AddDirectory("Content/Ignis"));
    REQUIRE(MakeConstantLitMaterial(packages, held, "/Game/Ignis/M_Held",
                                    LinearColor(0.2f, 0.3f, 0.4f, 1.0f)));
    REQUIRE((packages.Save(held, scene.project.lock, EditorSaveOptions{}) && packages.Close(held)));
    LightBakeSession session;
    REQUIRE(scene.StartBaking(session, scene.FollowRequest()));
    MemoryFaults& faults = scene.project.files.faults;
    faults.openRead = MemoryBusy;
    faults.readSuffix = "M_Held.rasset";
    REQUIRE(scene.SetFirstMaterial(held));
    REQUIRE(session.FlushEdits(scene.GetWorld()));
    CHECK((session.EditStatus() ==
           LightBakeEditStatus{.state = LightBakeEditState::Blocked, .blocks = 1}));
    CHECK(!session.EditDiagnostics().IsEmpty());
    faults.openRead = platform::FileStatus{};
    faults.readSuffix = nullptr;
    CHECK(scene.Finish(session) == LightBakeResult::Succeeded);
    CHECK(session.Outcome().restarts == 1);
}

// 따라가지 않고 시작했어도, Level을 뺀 뒤 따라가기를 켜면 남은 Level을 모두 굽는다.
TEST(LightBakeSessionFollow_LateFollowKeepsLevels) {
    FollowScene scene("LightBakeFollowLate");
    REQUIRE(scene.ready);
    LightBakeRequest request = scene.FollowRequest();
    request.followEdits = false;
    // 빠지는 Level이 목록의 앞이다.
    const ObjectHandle levels[] = {scene.subLevel, scene.mainLevel};
    request.buildLevels = Span<const ObjectHandle>(levels);
    LightBakeSession session;
    REQUIRE(session.Start(scene.GetWorld(), request));
    REQUIRE(scene.GetWorld().DestroyLevel(scene.subLevel));
    session.SetFollowingEdits(true);
    {
        const BakeThreadHold hold(scene.gate);
        REQUIRE(session.FlushEdits(scene.GetWorld()));
        CHECK(session.EditStatus() == LightBakeEditStatus{LightBakeEditState::Updating});
    }

    REQUIRE(scene.AddSubLevel());
    REQUIRE(session.FlushEdits(scene.GetWorld()));
    CHECK(scene.Finish(session) == LightBakeResult::Succeeded);
    CHECK(session.Outcome().levels.Size() == 2);
}

// 처음 장면을 읽는 동안 고치거나 Level을 바꿔도 고친 장면을 굽는다. 옛 장면으로 끝내지 않는다.
TEST(LightBakeSessionFollow_EditsDuringFirstRead) {
    FollowScene scene("LightBakeFollowFirst");
    REQUIRE(scene.ready);
    LightBakeRequest request = scene.FollowRequest();
    const ObjectHandle levels[] = {scene.mainLevel, scene.subLevel};
    request.buildLevels = Span<const ObjectHandle>(levels);
    LightBakeSession session;
    REQUIRE(scene.SetFirstMaterial(AssetId{Guid{0x4c4f5354u, 1}}));
    // 어디까지 읽었든 고친 뒤의 답은 같아야 한다. Update를 0번, 1번, … 부른 뒤에 저마다 고쳐 본다.
    bool hasEnded = false;
    for (uint32 frames = 0; !hasEnded; ++frames) {
        REQUIRE(session.Start(scene.GetWorld(), request));
        for (uint32 frame = 0; frame < frames && session.IsRunning(); ++frame) {
            platform::SleepFor(FrameMilliseconds);
            REQUIRE(session.Update(&scene.GetWorld()));
        }

        hasEnded = !session.IsRunning();
        if (!hasEnded) {
            platform::SleepFor(FrameMilliseconds);
            session.NoteEdited();
            REQUIRE(session.Update(&scene.GetWorld()));
            REQUIRE(session.IsRunning());
            session.Cancel();
            REQUIRE(scene.Finish(session) == LightBakeResult::Cancelled);
        }
    }

    REQUIRE(session.Start(scene.GetWorld(), request));
    REQUIRE(
        (scene.SetFirstMaterial(Materials.white) && scene.GetWorld().DestroyLevel(scene.subLevel)));
    session.NoteEdited();
    CHECK(scene.Finish(session) == LightBakeResult::Succeeded);
    CHECK((session.Outcome().restarts == 0 && session.Outcome().levels.Size() == 1));
}

// 물러난 굽기의 것이 구울 수 없는 장면의 보고에 섞이지 않는다.
TEST(LightBakeSessionFollow_BlockedReportIsItsOwn) {
    FollowScene scene("LightBakeFollowReport");
    REQUIRE(scene.ready);
    LightBakeSession session;
    REQUIRE(scene.Reach(session, Stage::Retiring, FirstX));
    REQUIRE(scene.SetBackend(LightBakeBackend::Gpu));
    session.NoteEdited();
    while (session.IsRunning() && session.EditStatus().state != LightBakeEditState::Blocked) {
        REQUIRE(session.Update(&scene.GetWorld()));
        platform::SleepFor(1);
    }

    session.SetFollowingEdits(false);
    CHECK(scene.PumpUntil(session, LightBakeState::Finished));
    CHECK(session.Outcome().result == LightBakeResult::Blocked);
    CHECK((session.Outcome().diagnostics.Size() == 1 && session.Outcome().bakedObjects == 0));
    CHECK((session.Outcome().bakeNanoseconds > 0 && session.EditDiagnostics().IsEmpty()));
    CHECK((scene.Preview() == nullptr && scene.PreviewFolderCount() == 0));
}

// 어느 상태에서 취소해도 끝나고, 조명은 굽기 전 그대로다.
TEST(LightBakeSessionFollow_CancelsInEveryStage) {
    FollowScene scene("LightBakeFollowCancel");
    REQUIRE(scene.ready);
    double x = FirstX;
    for (const Stage stage : Stages) {
        LightBakeSession session;
        REQUIRE(scene.Reach(session, stage, x += 1.0));
        session.Cancel();
        CHECK(scene.Finish(session) == LightBakeResult::Cancelled);
        CHECK((scene.Preview() == nullptr && scene.PreviewFolderCount() == 0));
        CHECK(session.EditStatus() == LightBakeEditStatus{});
        CHECK(scene.LightingOf(scene.mainLevel).IsNull());
    }
}

// 어느 상태에서 세션을 부숴도 worker와 추출이 함께 끝난다.
TEST(LightBakeSessionFollow_DropsInEveryStage) {
    FollowScene scene("LightBakeFollowDrop");
    REQUIRE(scene.ready);
    double x = FirstX;
    for (const Stage stage : Stages) {
        {
            LightBakeSession session;
            REQUIRE(scene.Reach(session, stage, x += 1.0));
        }

        CHECK(scene.PreviewFolderCount() == 0);
        REQUIRE(scene.Registry()->UpdateValidity());
        CHECK(scene.Preview() == nullptr);
    }
}

// 어느 상태에서 따라가기를 꺼도 도는 굽기나 이미 읽던 장면으로 끝난다.
TEST(LightBakeSessionFollow_StopsFollowingInEveryStage) {
    FollowScene scene("LightBakeFollowStop");
    REQUIRE(scene.ready);
    double x = FirstX;
    for (const Stage stage : Stages) {
        LightBakeSession session;
        REQUIRE(scene.Reach(session, stage, x += 1.0));
        session.SetFollowingEdits(false);
        CHECK(session.FlushEdits(scene.GetWorld()).Error() == ErrorCode::InvalidArgument);
        // 끈 뒤에 고친 것은 저장을 막지 않는다. 다 읽지 못한 장면만 끌기가 끝난 뒤 다시 읽는다.
        session.SetEditing(true);
        if (stage == Stage::FirstRead) {
            for (uint32 frame = 0; frame < WaitingFrames; ++frame) {
                REQUIRE(session.Update(&scene.GetWorld()));
                CHECK(session.State() == LightBakeState::Extracting);
                platform::SleepFor(1);
            }

            session.SetEditing(false);
        }

        CHECK(scene.Finish(session) == LightBakeResult::Succeeded);
        CHECK(session.Outcome().restarts == (stage == Stage::Retiring ? 1u : 0u));
        CHECK(!scene.LightingOf(scene.mainLevel).IsNull());
    }
}

// 어느 상태에서 World가 없어져도 끝난다. 구울 장면을 이미 읽었으면 파일로 저장한다.
TEST(LightBakeSessionFollow_LosesWorldInEveryStage) {
    FollowScene scene("LightBakeFollowWorld");
    REQUIRE(scene.ready);
    double x = FirstX;
    for (const Stage stage : Stages) {
        LightBakeSession session;
        REQUIRE(scene.Reach(session, stage, x += 1.0));
        while (session.IsRunning()) {
            REQUIRE(session.Update(nullptr));
            platform::SleepFor(1);
        }

        const LightBakeOutcome& outcome = session.Outcome();
        if (stage == Stage::FirstRead) {
            CHECK((outcome.result == LightBakeResult::Blocked &&
                   outcome.error == ErrorCode::NotFound));
            CHECK(!scene.project.files.Has(MainDataFile));
        } else {
            CHECK(outcome.result == LightBakeResult::Succeeded);
            CHECK(outcome.restarts == (stage == Stage::Retiring ? 1u : 0u));
            CHECK(scene.project.files.Has(MainDataFile));
        }

        CHECK(scene.LightingOf(scene.mainLevel).IsNull());
        REQUIRE(scene.Registry()->UpdateValidity());
    }

    // 다른 World가 온 것도 같다. 그 World에는 아무것도 하지 않는다.
    FollowScene other("LightBakeFollowOther");
    REQUIRE(other.ready);
    LightBakeSession session;
    REQUIRE(scene.Reach(session, Stage::Retiring, x + 1.0));
    while (session.IsRunning() && session.State() == LightBakeState::Baking) {
        REQUIRE(session.Update(&other.GetWorld()));
        CHECK(other.Preview() == nullptr);
        platform::SleepFor(1);
    }

    CHECK((session.EditStatus().state == LightBakeEditState::Off &&
           session.EditStatus().restarts == 1));
    session.Cancel();
    CHECK(scene.PumpUntil(session, LightBakeState::Finished));
}

// 다시 굽는 동안의 문구가 보이고, 새로 연 진행 작업에서도 취소할 수 있다.
TEST(LightBakeSessionFollow_ReportsProgress) {
    FollowScene scene("LightBakeFollowProgress");
    REQUIRE(scene.ready);
    ProgressHub& hub = ProgressHub::Get();
    REQUIRE(hub.Initialize(scene.env.allocator, {}));
    {
        String message(scene.env.allocator);
        LightBakeSession session;
        REQUIRE(scene.Reach(session, Stage::Retiring, FirstX));
        const ProgressTaskId first = TopTask(scene, message);
        REQUIRE(first != NoProgressTask);
        CHECK(message.View() == StringView("Updating the scene"));
        while (session.IsRunning() && session.EditStatus().restarts == 0) {
            REQUIRE(session.Update(&scene.GetWorld()));
            platform::SleepFor(1);
        }

        const ProgressTaskId second = TopTask(scene, message);
        REQUIRE((second != NoProgressTask && second != first));
        CHECK(message.View() == StringView("Preparing preview"));
        REQUIRE(hub.RequestCancel(second));
        CHECK(session.IsCancelRequested());
        CHECK(scene.Finish(session) == LightBakeResult::Cancelled);
        CHECK(TopTask(scene, message) == NoProgressTask);

        // 앞 작업에서 누른 취소는 새 작업을 열기 바로 앞이어도 잃지 않는다.
        REQUIRE(scene.Reach(session, Stage::Retiring, SecondX));
        REQUIRE(hub.RequestCancel(TopTask(scene, message)));
        CHECK(scene.Finish(session) == LightBakeResult::Cancelled);
        CHECK(session.Outcome().restarts == 0);
    }

    hub.Shutdown();
}

} // namespace rocks::light_bake_session_follow_tests_file

#endif

// 진짜 worker로 구우면서 받는 미리보기의 시험이다(Docs/Design/Ignis 14.20.7·14.20.10절): 초벌에서
// 게시한 판까지, 먼저 구울 물체, 취소, worker의 실패, 미리보기만 멈춘 굽기.
#include "../Private/Session/BakeSessionProgress.h"
#include "LightBakePreviewFixture.h"

#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <Ignis/LightBakePreviewObject.h>
#include <Progress/ProgressHub.h>
#include <Progress/ProgressSnapshot.h>
#include <StaticLighting/LevelLightingData.h>

#if ROCKS_WITH_EDITOR_DATA

namespace rocks::light_bake_session_preview_tests_file {

namespace {

using namespace rocks::light_bake_preview_test;

// 첫 미리보기 파일을 쓴 뒤 먼저 구울 물체의 목록이나 취소를 기다린다.
constexpr StringView WaitForPriority[] = {"--test-hooks", "--test-wait-priority-after-previews=1"};
constexpr StringView ExitEarly[] = {"--test-hooks", "--test-exit-after=1"};
constexpr StringView FailPreview[] = {"--test-hooks", "--test-fail-preview-write=1"};

bool HasPreviewDiagnostic(const LightBakeOutcome& outcome) noexcept {
    for (const BakeDiagnostic& diagnostic : outcome.diagnostics) {
        if (diagnostic.code == IgnisDiagnosticCode::PreviewStopped) {
            return true;
        }
    }

    return false;
}

const LightmapInstanceEntry* FindInstance(const LevelLightingData& data,
                                          const LightmapPreviewEntry& entry) noexcept {
    for (const LightmapInstanceEntry& instance : data.instances) {
        if (instance.key == entry.key && instance.lod == entry.lod) {
            return &instance;
        }
    }

    return nullptr;
}

// 진행 표시에 보이는 굽기의 문구가 message인지다.
bool ShowsMessage(ProgressSnapshot& snapshot, StringView message) noexcept {
    uint64 cursor = 0;
    if (!ProgressHub::Get().Snapshot(snapshot, cursor)) {
        return false;
    }

    for (const ProgressTaskView& task : snapshot.tasks) {
        if (task.parent == NoProgressTask) {
            return task.DisplayMessage().SourcePattern() == message;
        }
    }

    return false;
}

} // namespace

// 초벌이 다 오면 켤 수 있고, 게시한 판을 등록부에 넘길 때까지 남아 있다. 자리는 게시한 결과와 같다.
TEST(LightBakeSessionPreview_LastsUntilPublished) {
    PreviewScene scene("LightBakePreview");
    REQUIRE(scene.ready);
    LightBakeRequest request = scene.BothRequest();
    request.preview = true;
    request.extraWorkerArguments = Span<const StringView>(WaitForPriority);
    LightBakeSession session;
    CHECK(session.PreviewStatus().state == LightBakePreviewState::Off);
    REQUIRE(session.Start(scene.GetWorld(), request));
    CHECK(session.PreviewStatus().state == LightBakePreviewState::Preparing);
    LightmapPreview* preview = scene.Preview();
    REQUIRE(preview != nullptr);
    const uint64 serial = preview->Serial();
    CHECK((preview->Levels().Size() == 2 && preview->Desc().staticLights.Size() == 2));
    REQUIRE(preview->Desc().entries.Size() == CornellInstances * 2);
    Array<LightmapPreviewEntry> entries(scene.env.allocator);
    for (const LightmapPreviewEntry& entry : preview->Desc().entries) {
        LightmapPreviewEntry copy(scene.env.allocator);
        copy.key = entry.key;
        copy.lod = entry.lod;
        copy.coordinateScaleBias = entry.coordinateScaleBias;
        REQUIRE(entries.TryPushBack(Move(copy)));
    }

    const LightBakeKey objects[] = {LightBakeKey{1, 1}, entries[3].key, entries[1].key};
    bool wasReady = false;
    while (session.IsRunning()) {
        // worker는 첫 파일을 쓴 뒤에 온 목록이 있어야 이어서 굽는다. 모르는 물체는 건너뛴다.
        REQUIRE(session.SetPreviewPriority(Span<const LightBakeKey>(objects)));
        REQUIRE(session.Update(&scene.GetWorld()));
        REQUIRE((scene.Preview() != nullptr && scene.Preview()->Serial() == serial));
        const bool isReady = session.PreviewStatus().state == LightBakePreviewState::Ready;
        CHECK((!isReady || scene.Preview()->IsInitialComplete()));
        // 켠 뒤에는 굽지 않은 모습으로 돌아가지 않는다.
        CHECK((!wasReady || isReady || !session.IsRunning()));
        wasReady = wasReady || isReady;
        if (isReady) {
            CHECK(scene.Preview()->Volume());
            scene.NoteShown();
        }

        platform::SleepFor(1);
    }

    CHECK(wasReady);
    const LightBakeOutcome& outcome = session.Outcome();
    REQUIRE(outcome.result == LightBakeResult::Succeeded);
    CHECK(!HasPreviewDiagnostic(outcome));
    CHECK(session.PreviewStatus() == LightBakePreviewStatus{});
    // 화면은 게시한 판을 기다린다.
    CHECK((scene.Registry()->IsPreviewFinishing() && scene.FinishedPublishes() == 2));
    CHECK(scene.IntermediateCount() == 0);
    usize matched = 0;
    for (const BakePublishLevelResult& level : outcome.levels) {
        const auto* data = OpenValue<LevelLightingData>(scene.service, level.data);
        REQUIRE(data != nullptr);
        CHECK((data->publishId == level.publishId && !(level.publishId == Guid{})));
        for (const LightmapPreviewEntry& entry : entries) {
            if (const LightmapInstanceEntry* instance = FindInstance(*data, entry)) {
                ++matched;
                CHECK(instance->lightmapCoordinateScaleBias == entry.coordinateScaleBias);
            }
        }
    }

    CHECK(matched == entries.Size());
}

// 취소하면 worker가 끝나기를 기다리지 않고 앞의 모습으로 돌아간다. 요청하지 않은 굽기는 미리보기를
// 만들지 않는다.
TEST(LightBakeSessionPreview_CancelReturnsAtOnce) {
    PreviewScene scene("LightBakePreviewCancel");
    REQUIRE(scene.ready);
    LightBakeRequest request = scene.Request();
    request.preview = true;
    request.extraWorkerArguments = Span<const StringView>(WaitForPriority);
    LightBakeSession session;
    REQUIRE(session.Start(scene.GetWorld(), request));
    REQUIRE(scene.Preview() != nullptr);
    // 굽지 않는 Level의 광원은 등록부의 답대로 그린다. 그래서 목록에 없다.
    const LightmapPreviewDesc& desc = scene.Preview()->Desc();
    CHECK((scene.Preview()->Levels().Size() == 1 && desc.entries.Size() == CornellInstances));
    CHECK(desc.staticLights.Size() == 1);
    CHECK(session.PreviewObjects().Size() == CornellInstances);
    session.Cancel();
    REQUIRE(session.Update(&scene.GetWorld()));
    CHECK(session.PreviewObjects().IsEmpty());
    CHECK(scene.Preview() == nullptr);
    CHECK(session.PreviewStatus().state == LightBakePreviewState::Stopped);
    CHECK(session.PreviewStatus().error == ErrorCode::None);
    CHECK(scene.Finish(session) == LightBakeResult::Cancelled);

    request.preview = false;
    REQUIRE(session.Start(scene.GetWorld(), request));
    CHECK((scene.Preview() == nullptr &&
           session.PreviewStatus().state == LightBakePreviewState::Off));
    CHECK((session.SetPreviewPriority({}) && session.PreviewObjects().IsEmpty()));
    session.Cancel();
    CHECK(scene.Finish(session) == LightBakeResult::Cancelled);
}

// 굽는 중에 세션을 버리면 미리보기의 파일도 남지 않는다. 화면은 등록부가 되돌린다.
TEST(LightBakeSessionPreview_DroppedSessionLeavesNoFiles) {
    PreviewScene scene("LightBakePreviewDrop");
    REQUIRE(scene.ready);
    LightBakeRequest request = scene.Request();
    request.preview = true;
    request.extraWorkerArguments = Span<const StringView>(WaitForPriority);
    {
        LightBakeSession session;
        REQUIRE(session.Start(scene.GetWorld(), request));
        while (session.IsRunning() && scene.PreviewFolderCount() == 0) {
            REQUIRE(session.Update(&scene.GetWorld()));
            platform::SleepFor(1);
        }

        REQUIRE((session.IsRunning() && scene.IntermediateCount() == 1));
    }

    // 이어 굽는 단위는 남는다.
    CHECK((scene.IntermediateCount() == 1 && scene.PreviewFolderCount() == 0));
    REQUIRE(scene.Registry()->UpdateValidity());
    CHECK(scene.Preview() == nullptr);
}

// 켜질 준비가 될 때까지 진행 문구가 미리보기를 준비한다고 말하고, 그 뒤에는 제목으로 돌아온다.
// 짧은 굽기는 초벌의 끝과 worker의 끝이 한 Update에 올 수 있어, 문구만 따로도 본다.
TEST(LightBakeSessionPreview_ProgressSaysPreparing) {
    constexpr StringView Preparing = "Preparing preview";
    constexpr StringView Building = "Building lighting";
    PreviewScene scene("LightBakePreviewText");
    REQUIRE(scene.ready);
    REQUIRE(ProgressHub::Get().Initialize(scene.env.allocator, {}));
    {
        ProgressSnapshot snapshot(scene.env.allocator);
        LightBakeRequest request = scene.Request();
        LightBakeSession session;
        REQUIRE(session.Start(scene.GetWorld(), request));
        CHECK(ShowsMessage(snapshot, Building));
        session.Cancel();
        CHECK(scene.Finish(session) == LightBakeResult::Cancelled);

        request.preview = true;
        request.overrides.seed = 78;
        REQUIRE(session.Start(scene.GetWorld(), request));
        CHECK(ShowsMessage(snapshot, Preparing));
        while (session.IsRunning()) {
            REQUIRE(session.Update(&scene.GetWorld()));
            const LightBakePreviewState state = session.PreviewStatus().state;
            if (session.State() == LightBakeState::Baking) {
                const bool isPreparing = state == LightBakePreviewState::Preparing;
                CHECK(ShowsMessage(snapshot, isPreparing ? Preparing : Building));
            } else if (session.IsRunning()) {
                CHECK(!ShowsMessage(snapshot, Preparing));
            }

            platform::SleepFor(1);
        }

        CHECK(session.Outcome().result == LightBakeResult::Succeeded);

        bake_session::BakeSessionProgress progress;
        (void)progress.BeginExtract(CancelToken());
        (void)progress.BeginBake(CancelToken());
        CHECK(ShowsMessage(snapshot, Building));
        progress.ShowMessage(bake_session::BakeProgressMessage::PreparingPreview);
        CHECK(ShowsMessage(snapshot, Preparing));
        progress.ShowMessage(bake_session::BakeProgressMessage::None);
        CHECK(ShowsMessage(snapshot, Building));
        (void)progress.Finish(ProgressOutcome::Cancelled);
    }

    ProgressHub::Get().Shutdown();
}

// worker가 죽으면 앞의 모습으로 돌아간다. 미리보기만 실패하면 굽기는 끝까지 간다.
TEST(LightBakeSessionPreview_FailuresReturnToOldLighting) {
    PreviewScene scene("LightBakePreviewFail");
    REQUIRE(scene.ready);
    LightBakeRequest request = scene.Request();
    request.preview = true;
    request.extraWorkerArguments = Span<const StringView>(ExitEarly);
    LightBakeSession session;
    REQUIRE(session.Start(scene.GetWorld(), request));
    REQUIRE(scene.Preview() != nullptr);
    CHECK(scene.PumpUntil(session, LightBakeState::Finished));
    CHECK(session.Outcome().result == LightBakeResult::ComputeFailed);
    CHECK(scene.Preview() == nullptr);

    // 남은 단위를 이어 굽지 않도록 새 씨앗으로 굽는다.
    request.overrides.seed = 77;
    request.extraWorkerArguments = Span<const StringView>(FailPreview);
    REQUIRE(session.Start(scene.GetWorld(), request));
    REQUIRE(scene.Preview() != nullptr);
    bool wasStopped = false;
    while (session.IsRunning()) {
        REQUIRE(session.Update(&scene.GetWorld()));
        const bool isStopped = session.PreviewStatus().state == LightBakePreviewState::Stopped;
        CHECK((!isStopped || scene.Preview() == nullptr));
        wasStopped = wasStopped || isStopped;
        platform::SleepFor(1);
    }

    CHECK((wasStopped && scene.Preview() == nullptr));
    CHECK(session.Outcome().result == LightBakeResult::Succeeded);
    CHECK(HasPreviewDiagnostic(session.Outcome()));
}

} // namespace rocks::light_bake_session_preview_tests_file

#endif

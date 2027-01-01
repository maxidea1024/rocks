#include "../Private/Shell/ShellSparksProject.h"
#include "ShellSparksEditBench.h"

#include <Base/Compiler.h>
#include <EditorBackend/AssetEditing/AssetOperationReport.h>
#include <LevelAssetsEditor/LevelEditing.h>
#include <LevelAssetsEditor/TryoutLevelCopy.h>
#include <WorldTestFixtures/NativeEditDataFixture.generated.h>
#include <WorldTestFixtures/SaveFixture.generated.h>

// 레벨 편집 Sparks 소유자 시험이다(Docs/Design/ScriptRuntime/38-EI6f3b.ko.md 32.128절 EI6f3b1):
// 실제 레벨 세션(EditorBackend 시험 장면)에 셸 바깥 subsystem 표와 World 끝 hook을 잇고, 임시
// 폴더의 프로그램 목록으로 session을 세운다. 레벨 World 묶기·풀기, 저장 compile 뒤 reload 적용과
// 기록부·선택 remap, 거래가 열린 동안 미룸, 적용할 수 없는 바뀜의 다시 세우기(레벨 있음·없음),
// 묶기 실패 알림(액션·에셋 리터럴), drain 불완전의 기록부 비우기, reload 실패 알림, 종료 중 다시
// 세우지 않음을 본다.
#if ROCKS_WITH_EDITOR_DATA
namespace shell_sparks_edit_scripts_tests_file {

using namespace rocks;
using namespace rocks::editor;
using namespace rocks::editor_level_session_test;
using namespace rocks::test::script_runtime;
using rocks::test::script_game::ProgramFolderFiles;
using rocks::test::script_world::Logs;
using namespace rocks::shell_sparks_edit_test;

namespace {

// 시험 프로젝트의 ScriptPack 에셋 id다(`/Game/P1`·`/Game/P2`).
constexpr uint64 EditPackAsset = 7301;
constexpr uint64 EditHeldAsset = 7302;

} // namespace

// 재료 없음(b-D1): 프로젝트에 Sparks 프로그램이 없으면 session·알림 없이 끝이다. 두 번째 시작은
// Warning 뒤 무시한다.
TEST(ShellSparksEditScripts_NoMaterialNoSession) {
    Logs logs;
    EditBench bench("none");
    REQUIRE(bench.Make());
    bench.edit.Start(ShellTryoutScripts{}, bench.scene.base.session.Layout(), bench.plugins,
                     bench.Assets(), bench.Level());
    CHECK(bench.edit.Session() == nullptr);
    CHECK(!bench.edit.RebuildPending());
    CHECK(bench.outer.Lookup().find(bench.outer.Lookup().context,
                                    SubsystemKeyOf<ScriptSession>()) == nullptr);
    CHECK(logs.Warnings() == 0);
    bench.Start();
    CHECK(bench.edit.Session() == nullptr);
    CHECK(logs.Contains("started twice"));
    REQUIRE(bench.Open());
    bench.Tick();
    CHECK(bench.list->Count() == 0);
}

// 목록 없음(b-D1): 빈 프로그램 session을 세워 표에 넣는다(알림 없음 — 첫 저장 compile이 더한다).
TEST(ShellSparksEditScripts_MissingProgramGivesEmptySession) {
    Logs logs;
    EditBench bench("missing");
    REQUIRE(bench.Make());
    bench.Start();
    ScriptSession* session = bench.edit.Session();
    REQUIRE(session != nullptr);
    CHECK(session->ModuleCount() == 0);
    CHECK(bench.outer.Lookup().find(bench.outer.Lookup().context,
                                    SubsystemKeyOf<ScriptSession>()) == session);
    REQUIRE(bench.Open());
    bench.Tick();
    CHECK(bench.list->Count() == 0);
    CHECK(!bench.edit.RebuildPending());
    CHECK(logs.Warnings() == 0);
}

// 깨진 목록(b-D3): 빈 프로그램으로 바꾸지 않는다 — session 없음, 실패 알림 하나(Show Log 링크),
// 다시 세움 표지.
TEST(ShellSparksEditScripts_BrokenProgramNotifies) {
    Logs logs;
    EditBench bench("broken");
    REQUIRE(bench.Make());
    REQUIRE(bench.folder.WriteList(EditBrokenList));
    bench.Start();
    CHECK(bench.edit.Session() == nullptr);
    CHECK(bench.edit.RebuildPending());
    CHECK(bench.list->Count() == 1);
    CHECK(bench.LastNoticeIs(EditLoadFailedText, ui::NotificationCompletionState::Fail));
    CHECK(bench.list->Item(0)->HyperlinkElement() != nullptr);
    CHECK(logs.Contains("could not be read"));
}

// 묶기·풀기(b-D4): 레벨을 열면 그 World가 session에 묶이고 Marker를 놓을 수 있다. 레벨을 닫으면
// World 끝 hook이 묶음을 풀고 Sparks 객체가 남지 않는다.
TEST(ShellSparksEditScripts_BindsLevelWorldAndEndsOnClose) {
    Logs logs;
    EditBench bench("bind");
    REQUIRE(bench.Make());
    REQUIRE(bench.Write(bench.firstModule));
    bench.Start();
    ScriptSession* session = bench.edit.Session();
    REQUIRE(session != nullptr);
    CHECK(session->ModuleCount() == 1);
    REQUIRE(bench.Open());
    CHECK(session->BoundWorld() == &bench.LevelWorld());
    const ObjectHandle marker = bench.SpawnMarker();
    REQUIRE(!marker.IsNull());
    CHECK(bench.Read(marker, EditSeededId) == 7);
    REQUIRE(session->Runtime() != nullptr);
    CHECK(session->Runtime()->AttachedInstanceCount() == 1);
    bench.Tick();
    CHECK(bench.list->Count() == 0);

    REQUIRE(bench.scene.levels->Close(true));
    CHECK(session->BoundWorld() == nullptr);
    CHECK(session->Runtime()->AttachedInstanceCount() == 0);
    CHECK(bench.edit.Session() == session);
    CHECK(logs.Warnings() == 0);
}

// 적용 구간(rm-D1): R2는 제자리 교체라 handle·선택이 그대로이고 새 필드가 초기값이다. R3은 같은
// Entity의 새 Actor로 바꾸며 선택과 기록이 새 handle로 옮겨 간다(undo가 새 Actor를 지운다).
TEST(ShellSparksEditScripts_AppliesReloadAndRemaps) {
    Logs logs;
    EditBench bench("apply");
    REQUIRE(bench.Make());
    REQUIRE(bench.Write(bench.firstModule));
    bench.Start();
    REQUIRE(bench.Open());
    const ObjectHandle marker = bench.SpawnMarker();
    REQUIRE(!marker.IsNull());
    REQUIRE(bench.Select(marker));
    World& world = bench.LevelWorld();
    const Guid entity = world.GetEntityId(marker);
    ScriptSession& session = *bench.edit.Session();

    REQUIRE(bench.Write(bench.addedModule));
    bench.SaveCompiled();
    CHECK(!session.ReloadPending());
    CHECK(session.LastReload().error == ErrorCode::None);
    CHECK(bench.Read(marker, EditAddedId) == 5);
    CHECK(bench.Document().Selection().Contains(marker));

    REQUIRE(bench.Write(bench.rebasedModule));
    bench.SaveCompiled();
    CHECK(session.LastReload().error == ErrorCode::None);
    CHECK(session.LastReload().report.regenerated == 1);
    const ObjectHandle fresh = world.FindActorByEntityId(entity);
    REQUIRE(!fresh.IsNull());
    CHECK(fresh != marker);
    CHECK(bench.Read(fresh, EditLevelId) == 3);
    SelectionSet& selection = bench.Document().Selection();
    CHECK(selection.Count() == 1);
    CHECK(selection.Contains(fresh));
    CHECK(!selection.Contains(marker));
    CHECK(bench.list->Count() == 0);

    TransactionHistory& history = bench.Document().History();
    REQUIRE(history.UndoCount() != 0);
    while (history.UndoCount() != 0) {
        REQUIRE(history.Undo());
    }

    CHECK(world.FindActorByEntityId(entity).IsNull());
    CHECK(logs.Warnings() == 0);
}

// 거래가 열린 동안(N3): 적용·프레임 끝·정리를 모두 미루고, 닫힌 뒤 첫 Tick이 적용한다.
TEST(ShellSparksEditScripts_SkipsWhileHistoryBusy) {
    Logs logs;
    EditBench bench("busy");
    REQUIRE(bench.Make());
    REQUIRE(bench.Write(bench.firstModule));
    bench.Start();
    REQUIRE(bench.Open());
    const ObjectHandle marker = bench.SpawnMarker();
    REQUIRE(!marker.IsNull());
    ScriptSession& session = *bench.edit.Session();

    auto token = bench.Document().History().BeginToken("Drag");
    REQUIRE(token);
    REQUIRE(bench.Write(bench.addedModule));
    bench.SaveCompiled();
    CHECK(session.ReloadPending());
    CHECK(bench.Read(marker, EditAddedId) == -1);
    bench.Tick();
    CHECK(session.ReloadPending());

    REQUIRE(token.Value().End());
    bench.Tick();
    CHECK(!session.ReloadPending());
    CHECK(session.LastReload().error == ErrorCode::None);
    CHECK(bench.Read(marker, EditAddedId) == 5);
    CHECK(logs.Warnings() == 0);
}

// 적용할 수 없는 바뀜(f3-D9): 모듈 없는 목록은 표지와 "다시 열기" 알림(Pending, 남음)이다. 레벨을
// 닫으면 World 끝 hook이 새 host를 세우고(새 목록 — 모듈 없음) 알림을 닫는다.
TEST(ShellSparksEditScripts_RebuildsAfterUnsupportedReload) {
    Logs logs;
    EditBench bench("unsupported");
    REQUIRE(bench.Make());
    REQUIRE(bench.Write(bench.firstModule));
    bench.Start();
    REQUIRE(bench.Open());
    REQUIRE(!bench.SpawnMarker().IsNull());
    const ScriptSession* before = bench.edit.Session();

    REQUIRE(bench.folder.WriteList(EditEmptyList));
    bench.SaveCompiled();
    CHECK(bench.edit.RebuildPending());
    CHECK(bench.edit.Session() == before);
    CHECK(bench.OpenNotices() == 1);
    CHECK(bench.LastNoticeIs(EditReopenText, ui::NotificationCompletionState::Pending));
    // 같은 원인이 되풀이돼도 열린 알림은 하나다.
    bench.SaveCompiled();
    CHECK(bench.list->Count() == 1);

    REQUIRE(bench.scene.levels->Close(true));
    CHECK(!bench.edit.RebuildPending());
    REQUIRE(bench.edit.Session() != nullptr);
    CHECK(bench.edit.Session()->ModuleCount() == 0);
    CHECK(bench.OpenNotices() == 0);
    // 경고는 모듈 없는 목록의 reload 거부(두 번)뿐이다.
    CHECK(logs.Warnings() == 2);
    CHECK(logs.Contains("has no modules"));
}

// 레벨 없을 때 다시 세우기(S2): 깨진 목록(session 없음·표지) → 고친 목록 → compile 성공에 그
// 자리에서 다시 세우고 실패 알림을 닫는다. 레벨 없이 온 Unsupported도 그 자리에서 다시 세운다
// ("다시 열기" 알림 없음).
TEST(ShellSparksEditScripts_RebuildsWithoutLevel) {
    Logs logs;
    EditBench bench("nolevel");
    REQUIRE(bench.Make());
    REQUIRE(bench.folder.WriteList(EditBrokenList));
    bench.Start();
    CHECK(bench.edit.Session() == nullptr);
    CHECK(bench.OpenNotices() == 1);

    REQUIRE(bench.Write(bench.firstModule));
    bench.SaveCompiled();
    CHECK(!bench.edit.RebuildPending());
    REQUIRE(bench.edit.Session() != nullptr);
    CHECK(bench.edit.Session()->ModuleCount() == 1);
    CHECK(bench.OpenNotices() == 0);

    REQUIRE(bench.folder.WriteList(EditEmptyList));
    bench.SaveCompiled();
    CHECK(!bench.edit.RebuildPending());
    REQUIRE(bench.edit.Session() != nullptr);
    CHECK(bench.edit.Session()->ModuleCount() == 0);
    CHECK(bench.OpenNotices() == 0);

    // 다시 세운 session에 레벨 World가 묶인다.
    REQUIRE(bench.Write(bench.firstModule));
    bench.SaveCompiled();
    REQUIRE(bench.Open());
    CHECK(bench.edit.Session()->BoundWorld() == &bench.LevelWorld());
    CHECK(!bench.SpawnMarker().IsNull());
}

// 묶기 실패(b-D7): 빈 셸 사전이면 액션 리터럴 링크가 거부되어 레벨 World가 묶이지 않은 채 열린다.
// 실패 알림은 World마다 하나이고 표지가 선다. 색인에 없는 경로의 에셋 리터럴도 같다 — 그 에셋을
// 만들고 레벨을 다시 열면 묶인다(51장 ea-D5).
TEST(ShellSparksEditScripts_BindFailureNotifiesOnce) {
    {
        Logs logs;
        EditBench bench("bindaction");
        REQUIRE(bench.Make());
        REQUIRE(bench.WriteSpecial(EditProgramAction, EditActionManifest));
        bench.Start();
        REQUIRE(bench.edit.Session() != nullptr);
        REQUIRE(bench.Open());
        CHECK(bench.edit.Session()->BoundWorld() == nullptr);
        bench.Tick();
        CHECK(bench.edit.RebuildPending());
        CHECK(bench.list->Count() == 1);
        CHECK(bench.LastNoticeIs(EditLoadFailedText, ui::NotificationCompletionState::Fail));
        bench.Tick();
        bench.Tick();
        CHECK(bench.list->Count() == 1);
    }

    Logs logs;
    EditBench bench("bindasset");
    REQUIRE(bench.Make());
    REQUIRE(bench.WriteSpecial(EditProgramAsset, EditAssetManifest));
    bench.Start();
    REQUIRE(bench.Open());
    CHECK(bench.edit.Session()->BoundWorld() == nullptr);
    bench.Tick();
    CHECK(bench.list->Count() == 1);
    CHECK(bench.LastNoticeIs(EditLoadFailedText, ui::NotificationCompletionState::Fail));
    CHECK(logs.Contains("no asset has the path '/Game/P1'"));
    CHECK(logs.Errors() == 1);
    CHECK(bench.edit.RebuildPending());

    REQUIRE(bench.CreatePack("/Game/P1", EditPackAsset));
    REQUIRE(bench.scene.levels->Close(true));
    CHECK(!bench.edit.RebuildPending());
    REQUIRE(bench.Open());
    REQUIRE(bench.edit.Session() != nullptr);
    CHECK(bench.edit.Session()->BoundWorld() == &bench.LevelWorld());
    CHECK(logs.Errors() == 1);
}

// 에셋 값의 저장·다시 열기(51장 ea-D3·ea-D5): 셸 AssetManager 없이 에셋 리터럴 기본값이 그 id이고,
// 하드 필드에 쓴 상주하지 않은 에셋이 저장·닫기·다시 열기 뒤에도 같으며 레벨은 읽기 전용이 아니다.
TEST(ShellSparksEditScripts_AssetFieldsSurviveReopen) {
    Logs logs;
    EditBench bench("assetfields");
    REQUIRE(bench.Make());
    REQUIRE(bench.CreatePack("/Game/P1", EditPackAsset));
    REQUIRE(bench.CreatePack("/Game/P2", EditHeldAsset));
    REQUIRE(bench.WriteSpecial(EditProgramAsset, EditAssetManifest));
    bench.Start();
    REQUIRE(bench.Open());
    REQUIRE(bench.edit.Session()->BoundWorld() == &bench.LevelWorld());
    const ObjectHandle packed = bench.SpawnType(EditPackedType);
    REQUIRE(!packed.IsNull());
    CHECK(bench.AssetIs(packed, EditPackId, EditPackAsset));
    CHECK(bench.AssetIs(packed, EditHeldId, 0));
    REQUIRE(bench.WriteAsset(packed, EditHeldId, EditHeldAsset));
    CHECK(bench.AssetIs(packed, EditHeldId, EditHeldAsset));
    const Guid entity = bench.LevelWorld().GetEntityId(packed);
    REQUIRE(entity != Guid{});
    REQUIRE(bench.scene.SaveSettled());

    REQUIRE(bench.scene.levels->Close());
    REQUIRE(bench.Open());
    CHECK(!bench.scene.levels->IsReadOnly());
    const ObjectHandle reopened = bench.LevelWorld().FindActorByEntityId(entity);
    REQUIRE(!reopened.IsNull());
    CHECK(bench.AssetIs(reopened, EditPackId, EditPackAsset));
    CHECK(bench.AssetIs(reopened, EditHeldId, EditHeldAsset));
    bench.Tick();
    CHECK(bench.list->Count() == 0);
    CHECK(logs.Warnings() == 0);
}

// drain 불완전(rm-D2): drain 전에 적용이 두 번이면(시험이 session에 직접 적용) 기록부가 비고
// 선택이 Reinstanced로 비며 Warning 한 줄이다.
TEST(ShellSparksEditScripts_IncompleteResetsHistory) {
    Logs logs;
    EditBench bench("incomplete");
    REQUIRE(bench.Make());
    REQUIRE(bench.Write(bench.firstModule));
    bench.Start();
    REQUIRE(bench.Open());
    const ObjectHandle marker = bench.SpawnMarker();
    REQUIRE(!marker.IsNull());
    REQUIRE(bench.Select(marker));
    TransactionHistory& history = bench.Document().History();
    CHECK(history.UndoCount() != 0);
    ScriptSession& session = *bench.edit.Session();

    const sparks::BytecodeModule* const addedProgram[] = {bench.addedModule};
    const sparks::BytecodeModule* const firstProgram[] = {bench.firstModule};
    REQUIRE(session.RequestReload(addedProgram, sparks::VmReloadExecutions::Cancel));
    (void)session.ApplyPendingReload();
    REQUIRE(session.RequestReload(firstProgram, sparks::VmReloadExecutions::Cancel));
    (void)session.ApplyPendingReload();
    CHECK(session.LastReload().error == ErrorCode::None);
    const uint32 warnings = logs.Warnings();

    bench.Tick();
    CHECK(history.UndoCount() == 0);
    CHECK(bench.Document().Selection().Count() == 0);
    CHECK(logs.Contains("the undo history was reset"));
    CHECK(logs.Warnings() == warnings + 1);
    // 다음 drain은 깨끗하다.
    bench.Tick();
    CHECK(logs.Warnings() == warnings + 1);
}

// 열린 레벨 없는 적용(b-D6 1·N1): 묶이지 않은 session에 적용하고, 레벨을 열면 새 목록의 형으로
// 묶인다.
TEST(ShellSparksEditScripts_ReloadWithoutLevel) {
    Logs logs;
    EditBench bench("reloadnolevel");
    REQUIRE(bench.Make());
    REQUIRE(bench.Write(bench.firstModule));
    bench.Start();
    ScriptSession& session = *bench.edit.Session();
    REQUIRE(bench.Write(bench.addedModule));
    bench.SaveCompiled();
    CHECK(!session.ReloadPending());
    CHECK(session.LastReload().error == ErrorCode::None);
    CHECK(bench.list->Count() == 0);

    REQUIRE(bench.Open());
    CHECK(session.BoundWorld() == &bench.LevelWorld());
    const ObjectHandle marker = bench.SpawnMarker();
    REQUIRE(!marker.IsNull());
    CHECK(bench.Read(marker, EditAddedId) == 5);
    CHECK(logs.Warnings() == 0);
}

// 셸의 SparksProject는 한 알림을 여러 명령에 나누고, 없어지면 session 소유자에서 떨어진다
// (Docs/Design/LevelScript 11.10절 LS4c5).
TEST(ShellSparksEditScripts_ProjectSharesProgramChanges) {
    Logs logs;
    EditBench bench("project");
    REQUIRE(bench.Make());
    REQUIRE(bench.Write(bench.firstModule));
    bench.Start();
    REQUIRE(bench.Open());
    usize applied = 0;
    usize all = 0;
    {
        ShellSparksProject project(bench.env.allocator, {}, bench.edit);
        auto first = project.OnProgramChanged().TryAddLambda(
            [&applied](SparksProgramChange change) noexcept {
                applied += change == SparksProgramChange::Applied ? 1 : 0;
            });
        auto second = project.OnProgramChanged().TryAddLambda(
            [&all](SparksProgramChange) noexcept { ++all; });
        REQUIRE(first);
        REQUIRE(second);
        REQUIRE(bench.Write(bench.addedModule));
        bench.SaveCompiled();
        CHECK(applied == 1);
        CHECK(all == 1);

        CHECK(project.OnProgramChanged().Remove(second.Value()));
        bench.edit.OnCompileFinished(ProjectRebuildState::Failed, bench.scene.levels.Get());
        bench.Tick();
        CHECK(applied == 1);
        CHECK(all == 1);
    }

    bench.edit.OnCompileFinished(ProjectRebuildState::Failed, bench.scene.levels.Get());
    bench.Tick();
    CHECK(all == 1);
}

// 열린 레벨의 객체가 바뀔 때마다 알린다. 빌려 쓰던 객체는 적용보다 늦게 바뀌고, 그때도 알린다.
TEST(ShellSparksEditScripts_NotifiesChangedObjects) {
    Logs logs;
    EditBench bench("objects");
    REQUIRE(bench.Make());
    REQUIRE(bench.Write(bench.firstModule));
    bench.Start();
    REQUIRE(bench.Open());
    const ObjectHandle marker = bench.SpawnMarker();
    REQUIRE(!marker.IsNull());
    bench.Tick();
    uint32 changed = 0;
    bench.edit.SetObjectsListener([](void* count) noexcept { ++*static_cast<uint32*>(count); },
                                  &changed);
    bench.Tick();
    CHECK(changed == 0);
    // 실패한 컴파일은 객체를 바꾸지 않는다.
    bench.edit.OnCompileFinished(ProjectRebuildState::Failed, bench.scene.levels.Get());
    bench.Tick();
    CHECK(changed == 0);

    {
        World& world = bench.LevelWorld();
        auto held = world.Objects().Resolve<Actor>(world.Access(), marker);
        REQUIRE(held);
        REQUIRE(bench.Write(bench.addedModule));
        bench.SaveCompiled();
        CHECK(changed == 1);
        CHECK(bench.edit.Session()->Runtime()->PendingReplacements() == 1);
        bench.Tick();
        CHECK(changed == 1);
    }

    bench.Tick();
    CHECK(bench.edit.Session()->Runtime()->PendingReplacements() == 0);
    CHECK(changed == 2);
    bench.Tick();
    CHECK(changed == 2);
    CHECK(bench.Read(marker, EditAddedId) == 5);

    bench.edit.SetObjectsListener(nullptr, nullptr);
    REQUIRE(bench.Write(bench.rebasedModule));
    bench.SaveCompiled();
    CHECK(changed == 2);
}

// 받은 알림을 차례로 모은다. transactions는 받은 자리에서 Transaction을 연 수다.
struct EditChangeLog {
    EditBench* bench = nullptr;
    SparksProgramChange changes[16] = {};
    usize count = 0;
    usize transactions = 0;

    static void Receive(void* context, SparksProgramChange change) noexcept {
        EditChangeLog& log = *static_cast<EditChangeLog*>(context);
        REQUIRE(log.count < 16);
        log.changes[log.count++] = change;
        if (log.bench->scene.levels->GetWorld() != nullptr) {
            auto token = log.bench->Document().History().BeginToken("Assign");
            log.transactions += token ? 1 : 0;
            CHECK(token && token.Value().End());
        }
    }
};

// 프로그램 변화 알림(SparksLevelScriptCommands 3.4절): 적용·컴파일 실패·적용 거부·막힘·다시 세움을
// 구별해 Tick 끝에 한 번 알린다. 알림을 받은 자리에서 Transaction을 열 수 있다.
TEST(ShellSparksEditScripts_NotifiesProgramChanges) {
    Logs logs;
    EditBench bench("changes");
    REQUIRE(bench.Make());
    REQUIRE(bench.Write(bench.firstModule));
    bench.Start();
    REQUIRE(bench.Open());
    EditChangeLog log;
    log.bench = &bench;
    bench.edit.SetChangeListener(&EditChangeLog::Receive, &log);
    bench.Tick();
    CHECK(log.count == 0);

    // 거래가 열린 동안은 적용도 알림도 미룬다.
    auto drag = bench.Document().History().BeginToken("Drag");
    REQUIRE(drag);
    REQUIRE(bench.Write(bench.addedModule));
    bench.SaveCompiled();
    CHECK(log.count == 0);
    REQUIRE(drag.Value().End());
    bench.Tick();
    REQUIRE(log.count == 1);
    CHECK(log.changes[0] == SparksProgramChange::Applied);
    CHECK(log.transactions == 1);
    bench.Tick();
    CHECK(log.count == 1);

    bench.edit.OnCompileFinished(ProjectRebuildState::Failed, bench.scene.levels.Get());
    bench.Tick();
    REQUIRE(log.count == 2);
    CHECK(log.changes[1] == SparksProgramChange::CompileFailed);

    // 취소한 컴파일은 다시 돌므로 알리지 않는다.
    bench.edit.OnCompileFinished(ProjectRebuildState::Cancelled, bench.scene.levels.Get());
    bench.Tick();
    CHECK(log.count == 2);

    REQUIRE(bench.folder.WriteList(EditBrokenList));
    bench.SaveCompiled();
    REQUIRE(log.count == 3);
    CHECK(log.changes[2] == SparksProgramChange::Refused);

    // 모듈 없는 목록은 레벨을 닫아야 적용된다. 닫을 때 새로 세운 것은 다음 Tick이 알린다.
    REQUIRE(bench.folder.WriteList(EditEmptyList));
    bench.SaveCompiled();
    REQUIRE(log.count == 4);
    CHECK(log.changes[3] == SparksProgramChange::Blocked);
    REQUIRE(bench.scene.levels->Close(true));
    CHECK(log.count == 4);
    bench.Tick();
    REQUIRE(log.count == 5);
    CHECK(log.changes[4] == SparksProgramChange::Rebuilt);
    CHECK(log.transactions == 4);

    // 새로 세울 프로그램이 깨졌으면 session이 없다고 알리고, 고친 저장이 다시 세운다.
    REQUIRE(bench.Write(bench.firstModule));
    bench.SaveCompiled();
    REQUIRE(bench.Open());
    bench.Tick();
    log.count = 0;
    REQUIRE(bench.folder.WriteList(EditEmptyList));
    bench.SaveCompiled();
    REQUIRE(log.count == 1);
    CHECK(log.changes[0] == SparksProgramChange::Blocked);
    REQUIRE(bench.folder.WriteList(EditBrokenList));
    REQUIRE(bench.scene.levels->Close(true));
    bench.Tick();
    REQUIRE(log.count == 2);
    CHECK(log.changes[1] == SparksProgramChange::Unavailable);
    CHECK(bench.edit.Session() == nullptr);
    REQUIRE(bench.Write(bench.firstModule));
    bench.SaveCompiled();
    REQUIRE(log.count == 3);
    CHECK(log.changes[2] == SparksProgramChange::Rebuilt);

    // 거래 때문에 미룬 적용과 뒤 컴파일의 실패가 한 Tick에 겹치면 실패를 알린다.
    REQUIRE(bench.Open());
    bench.Tick();
    auto held = bench.Document().History().BeginToken("Drag");
    REQUIRE(held);
    REQUIRE(bench.Write(bench.addedModule));
    bench.SaveCompiled();
    REQUIRE(held.Value().End());
    log.count = 0;
    bench.edit.OnCompileFinished(ProjectRebuildState::Failed, bench.scene.levels.Get());
    bench.Tick();
    REQUIRE(log.count == 1);
    CHECK(log.changes[0] == SparksProgramChange::CompileFailed);
    CHECK(!bench.edit.Session()->ReloadPending());

    // session이 없는 채 레벨이 열려 있으면, 고친 저장은 레벨을 다시 열어야 한다고 알린다.
    REQUIRE(bench.folder.WriteList(EditEmptyList));
    bench.SaveCompiled();
    REQUIRE(bench.folder.WriteList(EditBrokenList));
    REQUIRE(bench.scene.levels->Close(true));
    bench.Tick();
    CHECK(bench.edit.Session() == nullptr);
    REQUIRE(bench.Open());
    REQUIRE(bench.Write(bench.firstModule));
    log.count = 0;
    bench.SaveCompiled();
    REQUIRE(log.count == 1);
    CHECK(log.changes[0] == SparksProgramChange::Blocked);
    CHECK(bench.HasOpenNotice(EditReopenText));
    REQUIRE(bench.scene.levels->Close(true));
    bench.Tick();
    REQUIRE(log.count == 2);
    CHECK(log.changes[1] == SparksProgramChange::Rebuilt);

    // 셸이 닫히기 시작하면 알리지 않는다.
    log.count = 3;
    bench.edit.OnCompileFinished(ProjectRebuildState::Failed, bench.scene.levels.Get());
    bench.edit.BeginShutdown();
    bench.Tick();
    CHECK(log.count == 3);
    bench.edit.SetChangeListener(nullptr, nullptr);
}

// reload 요청 실패(b-D7): 읽을 수 없는 새 목록은 앞 프로그램을 유지하고 실패 알림이다. 실패가
// 이어져도 열린 실패 알림은 하나다(새 실패가 앞 알림을 바꾼다).
TEST(ShellSparksEditScripts_ReloadFailureNotifiesOnce) {
    Logs logs;
    EditBench bench("reloadfail");
    REQUIRE(bench.Make());
    REQUIRE(bench.Write(bench.firstModule));
    bench.Start();
    const ScriptSession* session = bench.edit.Session();
    REQUIRE(session != nullptr);
    REQUIRE(bench.folder.WriteList(EditBrokenList));
    bench.SaveCompiled();
    CHECK(bench.list->Count() == 1);
    CHECK(bench.LastNoticeIs(EditReloadFailedText, ui::NotificationCompletionState::Fail));
    CHECK(bench.list->Item(0)->SubTextLabel() != nullptr);

    bench.SaveCompiled();
    CHECK(bench.list->Count() == 2);
    CHECK(bench.OpenNotices() == 1);
    CHECK(bench.LastNoticeIs(EditReloadFailedText, ui::NotificationCompletionState::Fail));
    CHECK(bench.edit.Session() == session);
    CHECK(session->ModuleCount() == 1);
    CHECK(!bench.edit.RebuildPending());
}

// 막힌 다시 세우기(S3·리뷰 S1·S2): 옛 클래스 해제가 Busy(시험이 그 형 lease를 쥔다)면 옛 host를
// 닫는 중으로 쥐고 표에서 뺀다 — "다시 열기" 알림을 닫고 막힘 알림 하나를 띄우며 표지는 남는다.
// lease를 놓은 뒤 다음 기회(레벨 없는 저장 compile)가 옛 host를 닫고 새 host를 세운다(같은 TypeId
// 다시 등록).
TEST(ShellSparksEditScripts_BlockedRebuildRetries) {
    Logs logs;
    EditBench bench("blocked");
    REQUIRE(bench.Make());
    REQUIRE(bench.Write(bench.firstModule));
    bench.Start();
    REQUIRE(bench.Open());
    REQUIRE(!bench.SpawnMarker().IsNull());
    REQUIRE(bench.folder.WriteList(EditEmptyList));
    bench.SaveCompiled();
    REQUIRE(bench.edit.RebuildPending());
    CHECK(bench.HasOpenNotice(EditReopenText));

    {
        auto lease = bench.env.types.Acquire(EditMarkerType);
        REQUIRE(lease);
        REQUIRE(bench.scene.levels->Close(true));
        CHECK(bench.edit.RebuildPending());
        CHECK(bench.edit.Session() == nullptr);
        CHECK(bench.outer.Lookup().find(bench.outer.Lookup().context,
                                        SubsystemKeyOf<ScriptSession>()) == nullptr);
        CHECK(bench.OpenNotices() == 1);
        CHECK(bench.HasOpenNotice(EditRebuildBlockedText));
        CHECK(!bench.HasOpenNotice(EditReopenText));
        CHECK(logs.Contains("could not be rebuilt"));
        // 막힌 동안 다시 해 봐도 알림은 하나다.
        bench.SaveCompiled();
        CHECK(bench.OpenNotices() == 1);
        CHECK(bench.edit.Session() == nullptr);
    }

    REQUIRE(bench.Write(bench.firstModule));
    bench.SaveCompiled();
    CHECK(!bench.edit.RebuildPending());
    REQUIRE(bench.edit.Session() != nullptr);
    CHECK(bench.edit.Session()->ModuleCount() == 1);
    CHECK(bench.OpenNotices() == 0);
    REQUIRE(bench.Open());
    CHECK(bench.edit.Session()->BoundWorld() == &bench.LevelWorld());
    CHECK(!bench.SpawnMarker().IsNull());
}

// 종료(f3-D9): 셸이 닫히기 시작한 뒤의 World 끝은 표지가 있어도 다시 세우지 않는다.
TEST(ShellSparksEditScripts_ShutdownDoesNotRebuild) {
    Logs logs;
    EditBench bench("shutdown");
    REQUIRE(bench.Make());
    REQUIRE(bench.Write(bench.firstModule));
    bench.Start();
    REQUIRE(bench.Open());
    const ScriptSession* before = bench.edit.Session();
    REQUIRE(bench.folder.WriteList(EditEmptyList));
    bench.SaveCompiled();
    REQUIRE(bench.edit.RebuildPending());

    bench.edit.BeginShutdown();
    REQUIRE(bench.scene.levels->Close(true));
    CHECK(bench.edit.RebuildPending());
    CHECK(bench.edit.Session() == before);
    CHECK(before->BoundWorld() == nullptr);
}

// 레벨 사본 binder(32.129절 c-D2·c-D3·R4·R5): Start가 타입 등록소에 binder를 건다(목록이 깨져
// host가 없어도 — 묶지 않은 성공이라 Marker는 모르는 형). 다시 세우면 binder가 새 host를 쓴다.
// 레벨 World가 묶여 있으면 합류만 한다(등록 수 그대로). binder가 묶인 동안 Tick은 적용 구간을
// 건너뛰고(대기 reload 그대로), 레벨 없이 다시 세우기는 막힌다. 풀면 둘 다 진행한다.
TEST(ShellSparksEditScripts_RegistersLevelBinder) {
    Logs logs;
    EditBench bench("binder");
    REQUIRE(bench.Make());
    REQUIRE(bench.folder.WriteList(EditBrokenList));
    bench.Start();
    REQUIRE(bench.edit.LevelBinder() != nullptr);
    const TemporaryRegistryBinder* binder = bench.FoundBinder();
    REQUIRE(binder != nullptr);
    CHECK(binder == static_cast<const TemporaryRegistryBinder*>(bench.edit.LevelBinder()));
    uint64 round = 1;
    {
        ObjectRegistry registry(bench.env.allocator, bench.env.types, {EditBinderContext, round++});
        REQUIRE(binder->Bind(registry));
        CHECK(bench.edit.LevelBinder()->BoundCount() == 1);
        CHECK(!registry.NewObject<Actor>(registry.OwnerAccess(), EditMarkerType));
        REQUIRE(registry.Shutdown(registry.OwnerAccess()));
        binder->Release(registry);
    }

    // 다시 세운 host를 binder가 쓴다(레벨 없음 — 합류 host가 직접 등록한다).
    REQUIRE(bench.Write(bench.firstModule));
    bench.SaveCompiled();
    REQUIRE(bench.edit.Session() != nullptr);
    CHECK(bench.FoundBinder() == binder);
    {
        ObjectRegistry registry(bench.env.allocator, bench.env.types, {EditBinderContext, round++});
        REQUIRE(binder->Bind(registry));
        CHECK(bench.edit.LevelBinder()->BoundCount() == 1);
        {
            auto marker = registry.NewObject<Actor>(registry.OwnerAccess(), EditMarkerType);
            REQUIRE(marker);
        }

        REQUIRE(registry.Shutdown(registry.OwnerAccess()));
        binder->Release(registry);
        CHECK(bench.edit.LevelBinder()->BoundCount() == 0);
    }

    // 레벨 World가 묶이면 합류만 한다. 묶인 동안 Tick은 대기 reload를 적용하지 않는다(R4).
    REQUIRE(bench.Open());
    ScriptSession* session = bench.edit.Session();
    REQUIRE(session->BoundWorld() == &bench.LevelWorld());
    {
        const uint32 registered = bench.env.types.Stats().registeredTypes;
        ObjectRegistry registry(bench.env.allocator, bench.env.types, {EditBinderContext, round++});
        REQUIRE(binder->Bind(registry));
        CHECK(bench.env.types.Stats().registeredTypes == registered);
        {
            auto marker = registry.NewObject<Actor>(registry.OwnerAccess(), EditMarkerType);
            REQUIRE(marker);
        }

        REQUIRE(bench.Write(bench.addedModule));
        bench.edit.OnCompileFinished(ProjectRebuildState::Succeeded, bench.scene.levels.Get());
        CHECK(session->ReloadPending());
        bench.Tick();
        CHECK(session->ReloadPending());
        REQUIRE(registry.Shutdown(registry.OwnerAccess()));
        binder->Release(registry);
    }

    bench.Tick();
    CHECK(!session->ReloadPending());
    REQUIRE(bench.scene.levels->Close(true));

    // 묶인 동안 레벨 없는 다시 세우기는 막힌다(R5 — 옛 host를 닫지 않는다). 풀면 다시 세운다.
    {
        ObjectRegistry registry(bench.env.allocator, bench.env.types, {EditBinderContext, round++});
        REQUIRE(binder->Bind(registry));
        REQUIRE(bench.folder.WriteList(EditEmptyList));
        bench.SaveCompiled();
        CHECK(bench.edit.RebuildPending());
        CHECK(bench.edit.Session() == session);
        CHECK(bench.HasOpenNotice(EditRebuildBlockedText));
        CHECK(logs.Contains("a temporary registry is still bound"));
        REQUIRE(registry.Shutdown(registry.OwnerAccess()));
        binder->Release(registry);
    }

    bench.SaveCompiled();
    CHECK(!bench.edit.RebuildPending());
    REQUIRE(bench.edit.Session() != nullptr);
    CHECK(bench.edit.Session()->ModuleCount() == 0);
    CHECK(bench.FoundBinder() == binder);
}

// 셸 binder의 레벨 사본(Docs/Design/LevelPackage/03-SaveLoad.ko.md 3.7절 LP8b2, 32.129절
// c-D4): session이 레벨 World에 묶인 채 Marker와 native payload Actor를 둔 레벨을 저장하면, 셸 에셋
// 세션 복제(복제 hook 임시 Registry)가 셸 binder로 묶여 성공한다. ShellTryout과 같은 Encode(타입
// 등록소에 걸린 binder)는 성공하고 native 노드가 하나이며 binder가 풀려 있다. binder가 없으면
// native 노드 확인 다시 쓰기가 Marker를 만들지 못해 WrongContext다.
TEST(ShellSparksEditScripts_LevelCopiesUseShellBinder) {
    Logs logs;
    EditBench bench("level-copies");
    REQUIRE(bench.Make());
    REQUIRE(bench.Write(bench.firstModule));
    bench.Start();
    REQUIRE(bench.edit.Session() != nullptr);
    REQUIRE(bench.Open());
    World& world = bench.LevelWorld();
    REQUIRE(bench.edit.Session()->BoundWorld() == &world);
    REQUIRE(!bench.SpawnMarker().IsNull());

    SpawnParams params;
    params.level = bench.scene.levels->Level();
    auto holder = world.SpawnActorDeferred<world_fixture::SaveActor>(params);
    REQUIRE(holder);
    auto payload = world.AddComponent<world_fixture::NativePayloadComponent>(holder.Value());
    REQUIRE(payload);
    const uint8 bytes[] = {0x53, 0x42};
    REQUIRE(world.With<world_fixture::NativePayloadComponent>(
        payload.Value(), [&](world_fixture::NativePayloadComponent& value) noexcept {
            return value.payload.TryAppend(Span<const uint8>(bytes, sizeof(bytes))).IsOk();
        }));
    REQUIRE(world.FinishSpawning(holder.Value()));
    REQUIRE(bench.scene.SaveSettled());

    const TemporaryRegistryBinder* binder = bench.FoundBinder();
    REQUIRE(binder != nullptr);
    AssetOperationReport report(bench.env.allocator);
    REQUIRE(bench.scene.base.session.Duplicate(MainLevelPath, report));
    CHECK(!report.path.IsEmpty());
    CHECK(bench.edit.LevelBinder()->BoundCount() == 0);
    // 합류 host가 임시 Registry를 묶고 풀어도 레벨 World 묶음은 그대로다.
    CHECK(bench.edit.Session()->BoundWorld() == &world);

    REQUIRE(SyncLevelsForTryout(world));
    TryoutLevelBody body(bench.env.allocator);
    REQUIRE(EncodeLevelForTryout(bench.env.allocator, world, bench.scene.levels->Level(), body));
    CHECK(body.nativeNodes.Size() == 1);
    CHECK(bench.edit.LevelBinder()->BoundCount() == 0);
    CHECK(bench.edit.Session()->BoundWorld() == &world);
    CHECK(logs.Warnings() == 0);

    REQUIRE(bench.env.types.SetTemporaryRegistryBinder(nullptr));
    TryoutLevelBody refused(bench.env.allocator);
    CHECK(EncodeLevelForTryout(bench.env.allocator, world, bench.scene.levels->Level(), refused)
              .Error() == ErrorCode::WrongContext);
    REQUIRE(bench.env.types.SetTemporaryRegistryBinder(binder));
    CHECK(refused.bytes.IsEmpty());
    CHECK(logs.Contains("can only be made in the World its script session is bound to"));
    // Warning: Sparks 객체 거절 하나. Error: native 노드 확인·native 복사 실패.
    CHECK(logs.Warnings() == 3);
    CHECK(logs.Errors() == 2);
}

} // namespace shell_sparks_edit_scripts_tests_file
#endif

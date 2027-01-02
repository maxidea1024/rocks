#include "../../../Developer/AssetDatabase/Tests/AssetDatabaseTestSupport.h"
#include "../../../Developer/AssetDatabase/Tests/EditorPackageSetTestSupport.h"

#include <Base/Compiler.h>
#include <AssetDatabase/AssetDatabaseLock.h>
#include <AssetDatabase/EditorPackageSet.h>
#include <AssetDatabase/LogicalPath.h>
#include <AssetRuntime/AssetDiagnosticCode.h>
#include <AssetRuntime/AssetTypeHooks.h>
#include <AssetTestFixtures/EditableAssets.generated.h>
#include <AssetTestFixtures/EditableAssets.h>
#include <AssetTestFixtures/TestAssets.generated.h>
#include <AssetTestFixtures/TestAssets.h>
#include <Core/Hash/ContentHash.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Text/Json.h>
#include <Core/Time/TimeSpan.h>
#include <EditorBackend/AssetEditing/AssetEditing.h>
#include <EditorBackend/Commands/EditCommands.h>
#include <EditorBackend/Documents/AutosaveService.h>
#include <EditorBackend/Documents/EditDocuments.h>
#include <EditorBackend/Transactions/TransactionScope.h>
#include <LevelAssets/LevelAsset.generated.h>
#include <LevelAssets/LevelAsset.h>
#include <LevelAssets/LevelAssetsModule.h>
#include <Object/PropertyPath.h>
#include <TestSupport/Test.h>
#include <World/World.h>

// 자동 저장 시험이다(Docs/Design/RocksStrata/19-EditDocuments.ko.md 19.7절 "ST4e4b 구현 세부"):
// 시각을 넘기는 Tick으로 마감 전·사본 쓰기·같은 세대 다시 쓰지 않기·조작·끌기·Transaction·셸 표시
// 미룸, 저장·닫기 뒤 정리와 ForgetPackage, 복구 표 JSON 내용, 정상 종료의 restoreEnabled 거짓, 사본
// 실패의 LastFailure와 다음 주기 다시 쓰기.
#if ROCKS_WITH_EDITOR_DATA

using namespace rocks;

namespace autosave_service_tests_file {

using namespace rocks::asset_test;
using namespace rocks::asset_database_test;
using namespace rocks::editor_set_test;
using asset_fixture::EditableAsset;
using asset_fixture::TestAsset;
using editor::AnyRevision;
using editor::AssetDocument;
using editor::AssetEditing;
using editor::AutosaveEntry;
using editor::AutosaveRestoreOutcome;
using editor::AutosaveService;
using editor::AutosaveTickResult;
using editor::AutosaveTickState;
using editor::CommandHeader;
using editor::CommandResult;
using editor::CommandStatus;
using editor::EditCommands;
using editor::EditDocuments;
using editor::LoadingSavingSettings;
using editor::TransactionScope;

namespace {

constexpr uint64 HeroAutosaveId = 2960;
constexpr uint64 OtherAutosaveId = 2961;
constexpr uint64 FreshAutosaveId = 2962;
constexpr uint64 LevelAutosaveId = 2963;
// 다시 열기 사슬(ChainA → ChainB → ChainC Hard 참조, id 순)이다.
constexpr uint64 ChainAAutosaveId = 2964;
constexpr uint64 ChainBAutosaveId = 2965;
constexpr uint64 ChainCAutosaveId = 2966;
// 시험 주기·미룸(초)이다.
constexpr uint32 TestIntervalMinutes = 1;
constexpr uint32 TestIntervalSeconds = TestIntervalMinutes * editor::AutosaveSecondsPerMinute;
constexpr uint32 TestDelaySeconds = 15;
constexpr uint32 TestWarningSeconds = 10;
// 시험 시작 시각(Unix 초 — 2026-12-08T00:00:00Z)이다.
constexpr int64 TestStartUnixSeconds = 1796688000;

TimeSpan Seconds(int64 seconds) noexcept {
    return TimeSpan::FromTicks(seconds * TimeSpan::TicksPerSecond);
}

FieldValue Int32Value(Allocator& allocator, int32 value) noexcept {
    FieldValue field(allocator);
    field.kind = ValueKind::Int32;
    field.signedInteger = value;
    return field;
}

LoadingSavingSettings TestSettings() noexcept {
    LoadingSavingSettings settings;
    settings.intervalMinutes = TestIntervalMinutes;
    settings.interactionDelaySeconds = TestDelaySeconds;
    settings.warningSeconds = TestWarningSeconds;
    return settings;
}

// 자동 저장 장면이다: 디스크 임시 루트(잠금), 메모리 파일 시스템(Content·Saved), 저장한
// EditableAsset 패키지 둘(Hero·Other), 시작한 AssetEditing, 참여자를 건 시작한 AutosaveService.
struct Scene {
    explicit Scene(AssetEnv& env) noexcept
        : allocator(env.allocator), root("autosave"), project(env.allocator, root.Root()),
          hooks(env.allocator, env.types), documents(env.allocator),
          commands(env.allocator, documents) {
    }

    // startService가 거짓이면 AutosaveService를 만들지 않는다(복구 시험이 직접 만든다).
    bool Start(AssetEnv& env, bool startService = true) noexcept {
        if (!project.ready || !project.files.Ready() || !project.Rebuild() || !root.made ||
            !RegisterWorldTypes(env.modules) || !RegisterLevelAssetsTypes(env.modules)) {
            return false;
        }

        EditorPackageSetConfig config = Config(env, project);
        config.hooks = &hooks;
        auto made = UniquePtr<EditorPackageSet>::TryMake(allocator, allocator, config);
        if (!made || !made.Value()->Initialize() || !lock.Acquire(project.layout, 0)) {
            return false;
        }

        set = Move(made.Value());
        if (!CreateSaved(env, "/Game/Auto/Hero", HeroAutosaveId) ||
            !CreateSaved(env, "/Game/Auto/Other", OtherAutosaveId)) {
            return false;
        }

        auto editingMade = UniquePtr<AssetEditing>::TryMake(allocator, allocator, *set, documents);
        if (!editingMade || !editingMade.Value()->Start()) {
            return false;
        }

        editing = Move(editingMade.Value());
        start = DateTime::TryFromUnixSeconds(TestStartUnixSeconds).Value();
        heroCopy = CopyName("/Game/Auto/Hero", HeroAutosaveId);
        otherCopy = CopyName("/Game/Auto/Other", OtherAutosaveId);
        return !startService || (MakeService() && autosave->Start(start));
    }

    // 새 AutosaveService를 만들어 참여자를 건다(Start는 하지 않는다 — 앞 서비스는 부순다).
    bool MakeService() noexcept {
        autosave.Reset();
        auto autosaveMade = UniquePtr<AutosaveService>::TryMake(
            allocator, allocator, *set, project.files, project.layout, TestSettings());
        if (!autosaveMade) {
            return false;
        }

        autosave = Move(autosaveMade.Value());
        return static_cast<bool>(autosave->AddParticipant(editing->Autosave()));
    }

    // 사본 상대 경로다("Autosaves<논리 경로>.<id>.rasset").
    String CopyName(StringView logical, uint64 id) noexcept {
        char bytes[64] = {};
        FixedStringBuilder text(Span<char>(bytes, sizeof(bytes)));
        (void)text.TryAppendFormat("{}", FixedId(id));
        String name(allocator);
        (void)(name.TryAssign("Autosaves") && name.TryAppend(logical) && name.TryAppend(".") &&
               name.TryAppend(text.View()) && name.TryAppend(".rasset"));
        return name;
    }

    bool CreateSaved(AssetEnv& env, StringView text, uint64 id) noexcept {
        auto path = ParseLogicalPath(env.allocator, text);
        return path && set->Create(path.Value(), GeneratedType<EditableAsset>::Id(), FixedId(id)) &&
               set->Save(FixedId(id), lock, EditorSaveOptions{});
    }

    DateTime At(int64 seconds) const noexcept {
        return start + Seconds(seconds);
    }

    AutosaveTickResult Tick(int64 seconds) noexcept {
        auto ticked = autosave->Tick(At(seconds));
        if (!ticked) {
            AutosaveTickResult failed;
            failed.state = AutosaveTickState::Disabled;
            failed.failed = ~uint32{0};
            return failed;
        }

        return ticked.Value();
    }

    // Saved 기준 상대 경로의 절대 경로다.
    String Saved(StringView relative) noexcept {
        String path(allocator);
        (void)(path.TryAssign(project.layout.SavedDirectory()) && path.TryAppend("/") &&
               path.TryAppend(relative));
        return path;
    }

    bool Exists(StringView relative) noexcept {
        const String path = Saved(relative);
        return project.files.Has(path.View());
    }

    ObjectHandle Representative(uint64 id) noexcept {
        return RepresentativeOf(*set, id);
    }

    AssetDocument* Open(uint64 id) noexcept {
        auto opened = editing->OpenDocument(FixedId(id));
        return opened ? opened.Value() : nullptr;
    }

    CommandHeader Header(const AssetDocument& document, uint64 transaction = 0) noexcept {
        CommandHeader header;
        header.requestId = ++requests;
        header.document = document.Id();
        header.expectedRevision = AnyRevision;
        header.transactionId = transaction;
        return header;
    }

    // id의 대표 에셋 level을 명령으로 value로 쓴다(dirty·세대가 오른다).
    bool SetLevel(AssetDocument& document, uint64 id, int32 value) noexcept {
        PropertyPathBuffer path;
        if (!ParsePropertyPath(set->Registry(), set->Access(), Representative(id), "level", path)) {
            return false;
        }

        const ObjectHandle targets[] = {Representative(id)};
        return commands
            .SetProperty(Header(document), targets, path.View(), Int32Value(allocator, value))
            .IsSuccess();
    }

    Allocator& allocator;
    TempProject root;
    Project project;
    AssetTypeHookTable hooks;
    AssetDatabaseLock lock;
    UniquePtr<EditorPackageSet> set;
    EditDocuments documents;
    EditCommands commands;
    UniquePtr<AssetEditing> editing;
    UniquePtr<AutosaveService> autosave;
    String heroCopy{allocator};
    String otherCopy{allocator};
    DateTime start{};
    uint64 requests = 0;
};

constexpr StringView RestoreTable = "Autosaves/PackageRestoreData.json";

// Saved 기준 relative 파일을 text로 둔다(조상 디렉터리를 만든다 — 표 시험).
bool PutSaved(Scene& scene, StringView relative, StringView text) noexcept {
    MemoryFileSystem& files = scene.project.files;
    const String path = scene.Saved(relative);
    const StringView full = path.View();
    const usize savedBytes = scene.project.layout.SavedDirectory().ByteCount();
    for (usize at = savedBytes; at <= full.ByteCount(); ++at) {
        if (at == full.ByteCount() || full.Data()[at] != '/') {
            continue;
        }

        platform::FileInfo info;
        if (!files.Stat(full.Data(), at, info) && !files.MakeDirectory(full.Data(), at)) {
            return false;
        }
    }

    platform::File file;
    return file.Open(files, full.Data(), full.ByteCount(), platform::FileOpenMode::CreateAlways) &&
           file.WriteAll(text.Data(), text.ByteCount()).status && file.Close();
}

// 복구 표를 읽는다(없으면 parsed 거짓).
struct TableView {
    explicit TableView(Allocator& allocator) noexcept : document(allocator) {
    }

    JsonDocument document;
    bool parsed = false;
};

void ReadTable(Scene& scene, TableView& out) noexcept {
    const String path = scene.Saved(RestoreTable);
    if (!scene.project.files.Has(path.View())) {
        return;
    }

    const Span<const uint8> bytes = scene.project.files.Bytes(path.View());
    out.parsed =
        out.document.Parse(StringView(reinterpret_cast<const char*>(bytes.Data()), bytes.Size()))
            .Succeeded();
}

} // namespace

// 마감 전은 NotDue, 마감 뒤 dirty 패키지의 사본을 쓰고(깨끗한 패키지는 쓰지 않는다) 표를 쓴다. 같은
// 세대는 다음 주기에 다시 쓰지 않고, 다시 고치면 다시 쓴다. 집합은 그대로다(dirty·세대·저장 수).
TEST(AutosaveService_WritesDirtyCopies) {
    AssetEnv env;
    REQUIRE(env.Ready());
    Scene scene(env);
    REQUIRE(scene.Start(env));
    AssetDocument* hero = scene.Open(HeroAutosaveId);
    REQUIRE(hero != nullptr);
    REQUIRE(scene.SetLevel(*hero, HeroAutosaveId, 4));
    const EditorPackageInfo& info = *scene.set->Find(FixedId(HeroAutosaveId));
    const uint64 generation = info.generation;
    CHECK(info.dirty);

    CHECK(scene.Tick(TestIntervalSeconds - 1).state == AutosaveTickState::NotDue);
    CHECK(!scene.autosave->IsWarningDue(scene.At(0)));
    CHECK(scene.autosave->IsWarningDue(scene.At(TestIntervalSeconds - TestWarningSeconds)));
    const AutosaveTickResult ran = scene.Tick(TestIntervalSeconds);
    CHECK(ran.state == AutosaveTickState::Ran && ran.written == 1 && ran.failed == 0);
    CHECK(scene.Exists(scene.heroCopy.View()) && !scene.Exists(scene.otherCopy.View()) &&
          scene.Exists(RestoreTable));
    CHECK(info.dirty && info.generation == generation && info.saves == 1);
    REQUIRE(scene.autosave->EntryCount() == 1);
    const AutosaveEntry& entry = scene.autosave->EntryAt(0);
    CHECK(entry.asset == FixedId(HeroAutosaveId) && entry.generation == generation);
    CHECK(entry.logicalPath.View() == "/Game/Auto/Hero" &&
          entry.autosaveFile.View() == scene.heroCopy.View());
    CHECK(entry.hasOriginal && entry.original == info.fingerprint && !entry.carried);
    CHECK(entry.savedAt == scene.At(TestIntervalSeconds));
    CHECK(scene.autosave->NextDue() == scene.At(2 * TestIntervalSeconds));

    // 같은 세대는 다시 쓰지 않는다. 쓸 것이 없으므로 알리지도 않는다.
    CHECK(!scene.autosave->IsWarningDue(scene.At(2 * TestIntervalSeconds)));
    const AutosaveTickResult again = scene.Tick(2 * TestIntervalSeconds);
    CHECK(again.state == AutosaveTickState::Ran && again.written == 0);
    CHECK(scene.autosave->EntryAt(0).savedAt == scene.At(TestIntervalSeconds));

    // 다시 고치면 다시 쓴다.
    REQUIRE(scene.SetLevel(*hero, HeroAutosaveId, 6));
    CHECK(scene.autosave->IsWarningDue(scene.At(3 * TestIntervalSeconds)));
    const AutosaveTickResult changed = scene.Tick(3 * TestIntervalSeconds);
    CHECK(changed.written == 1 && scene.autosave->EntryAt(0).generation == info.generation);
    CHECK(scene.autosave->EntryAt(0).savedAt == scene.At(3 * TestIntervalSeconds));
    CHECK(scene.autosave->LastFailure().code == AssetDiagnosticCode::None &&
          scene.autosave->LastFailure().error == ErrorCode::None);
}

// 고친 것이 없으면 마감이 가까워도 지나도 알리지 않는다(UE DoPackagesNeedAutoSave). 마감은 다음
// 주기로 넘어간다.
TEST(AutosaveService_DoesNotWarnWithoutChanges) {
    AssetEnv env;
    REQUIRE(env.Ready());
    Scene scene(env);
    REQUIRE(scene.Start(env));
    CHECK(!scene.autosave->IsWarningDue(scene.At(TestIntervalSeconds)));
    AssetDocument* hero = scene.Open(HeroAutosaveId);
    REQUIRE(hero != nullptr);
    CHECK(!scene.autosave->IsWarningDue(scene.At(TestIntervalSeconds - 1)));
    CHECK(!scene.autosave->IsWarningDue(scene.At(TestIntervalSeconds)));
    const AutosaveTickResult ran = scene.Tick(TestIntervalSeconds);
    CHECK(ran.state == AutosaveTickState::Ran && ran.written == 0);
    CHECK(scene.autosave->NextDue() == scene.At(2 * TestIntervalSeconds));
}

// 쓰기 보호 패키지(MaterialEditor 5.7절 ME1b4 — `/Engine` 콘텐츠)는 dirty여도 사본을 쓰지 않는다
// (까닭 Info, 실패 아님 — 항목·사본 없음).
TEST(AutosaveService_SkipsWriteProtected) {
    AssetEnv env;
    REQUIRE(env.Ready());
    Scene scene(env);
    REQUIRE(scene.Start(env));
    AssetDocument* hero = scene.Open(HeroAutosaveId);
    REQUIRE(hero != nullptr);
    REQUIRE(scene.SetLevel(*hero, HeroAutosaveId, 4));
    REQUIRE(scene.set->MarkWriteProtected(FixedId(HeroAutosaveId)));
    CHECK(scene.set->Find(FixedId(HeroAutosaveId))->dirty);
    CHECK(!scene.autosave->IsWarningDue(scene.At(TestIntervalSeconds)));

    const AutosaveTickResult ran = scene.Tick(TestIntervalSeconds);
    CHECK(ran.state == AutosaveTickState::Ran && ran.written == 0 && ran.failed == 0);
    CHECK(scene.autosave->EntryCount() == 0 && !scene.Exists(scene.heroCopy.View()));
}

// 미룸: 셸 표시·열린 Transaction·문서 끌기는 DeferredBusy, 최근 조작은 DeferredInteraction(경고를
// 띄운 뒤에는 보지 않는다). 미뤄도 마감은 그대로라 풀리면 바로 쓴다. 꺼진 설정은 Disabled다.
TEST(AutosaveService_Defers) {
    AssetEnv env;
    REQUIRE(env.Ready());
    Scene scene(env);
    REQUIRE(scene.Start(env));
    AssetDocument* hero = scene.Open(HeroAutosaveId);
    REQUIRE(hero != nullptr);
    REQUIRE(scene.SetLevel(*hero, HeroAutosaveId, 4));
    const int64 due = TestIntervalSeconds;

    scene.autosave->SetShellBusy(true);
    CHECK(scene.Tick(due).state == AutosaveTickState::DeferredBusy);
    scene.autosave->SetShellBusy(false);
    {
        TransactionScope scope(scene.editing->History(), "Open");
        REQUIRE(scope.IsOpen());
        CHECK(scene.Tick(due).state == AutosaveTickState::DeferredBusy);
        REQUIRE(scope.Cancel());
    }

    PropertyPathBuffer path;
    REQUIRE(ParsePropertyPath(scene.set->Registry(), scene.set->Access(),
                              scene.Representative(HeroAutosaveId), "level", path));
    const ObjectHandle targets[] = {scene.Representative(HeroAutosaveId)};
    auto begun = scene.commands.BeginInteractive(scene.Header(*hero), targets, path.View());
    REQUIRE(begun.IsSuccess());
    CommandHeader drag = scene.Header(*hero, begun.transactionId);
    REQUIRE(scene.commands.UpdateInteractive(drag, Int32Value(scene.allocator, 9)).IsSuccess());
    CHECK(scene.Tick(due).state == AutosaveTickState::DeferredBusy);
    REQUIRE(scene.commands.CommitInteractive(drag, Int32Value(scene.allocator, 9)).IsSuccess());
    CHECK(scene.autosave->EntryCount() == 0 && !scene.Exists(scene.heroCopy.View()));

    scene.autosave->NoteInteraction(scene.At(due));
    CHECK(scene.Tick(due + TestDelaySeconds - 1).state == AutosaveTickState::DeferredInteraction);
    scene.autosave->NoteWarningShown();
    CHECK(scene.Tick(due + TestDelaySeconds - 1).state == AutosaveTickState::Ran);
    CHECK(scene.Exists(scene.heroCopy.View()));

    // 경고 표시는 쓰기 뒤 지워진다 — 다시 조작으로 미룬다.
    REQUIRE(scene.SetLevel(*hero, HeroAutosaveId, 5));
    const int64 next = due + TestDelaySeconds - 1 + TestIntervalSeconds;
    scene.autosave->NoteInteraction(scene.At(next));
    CHECK(scene.Tick(next).state == AutosaveTickState::DeferredInteraction);
    CHECK(scene.Tick(next + TestDelaySeconds).state == AutosaveTickState::Ran);

    LoadingSavingSettings off = TestSettings();
    off.enabled = false;
    scene.autosave->SetSettings(off);
    CHECK(scene.Tick(next + 10 * TestIntervalSeconds).state == AutosaveTickState::Disabled);
    CHECK(!scene.autosave->IsWarningDue(scene.At(next + 10 * TestIntervalSeconds)));

    // assets 거짓은 에셋 패키지를 쓰지 않는다.
    LoadingSavingSettings noAssets = TestSettings();
    noAssets.assets = false;
    scene.autosave->SetSettings(noAssets);
    REQUIRE(scene.SetLevel(*hero, HeroAutosaveId, 7));
    CHECK(!scene.autosave->IsWarningDue(scene.At(next + 11 * TestIntervalSeconds)));
    const AutosaveTickResult skipped = scene.Tick(next + 11 * TestIntervalSeconds);
    CHECK(skipped.state == AutosaveTickState::Ran && skipped.written == 0);
}

// 경고 알림 단추(32장 세부 2): Postpone은 마감을 지금 + 주기로 미루고 경고 표지를 지운다(다시
// 조작으로 미룬다). RequestNow는 마감 전에도 쓰고 조작 미룸을 건너뛰지만 셸 바쁨은 미룸이다. 쓰기를
// 마치면 표지가 지워진다. Start 전에는 둘 다 아무것도 하지 않는다.
TEST(AutosaveService_PostponeAndRequestNow) {
    AssetEnv env;
    REQUIRE(env.Ready());
    Scene scene(env);
    REQUIRE(scene.Start(env, false));
    REQUIRE(scene.MakeService());
    scene.autosave->RequestNow();
    scene.autosave->Postpone(scene.At(30));
    REQUIRE(scene.autosave->Start(scene.At(0)));
    CHECK(scene.autosave->NextDue() == scene.At(TestIntervalSeconds));
    AssetDocument* hero = scene.Open(HeroAutosaveId);
    REQUIRE(hero != nullptr);
    REQUIRE(scene.SetLevel(*hero, HeroAutosaveId, 4));
    CHECK(scene.Tick(1).state == AutosaveTickState::NotDue);

    // 미룸: 마감이 지금 + 주기다.
    scene.autosave->Postpone(scene.At(30));
    CHECK(scene.autosave->NextDue() == scene.At(30 + TestIntervalSeconds));
    CHECK(scene.Tick(TestIntervalSeconds).state == AutosaveTickState::NotDue);

    // 바로: 마감 전이어도 쓰고 조작으로 미루지 않는다. 셸 바쁨은 미룬다.
    const int64 now = TestIntervalSeconds + 1;
    scene.autosave->RequestNow();
    scene.autosave->SetShellBusy(true);
    CHECK(scene.Tick(now).state == AutosaveTickState::DeferredBusy);
    scene.autosave->SetShellBusy(false);
    scene.autosave->NoteInteraction(scene.At(now));
    CHECK(scene.Tick(now).state == AutosaveTickState::Ran);
    CHECK(scene.Exists(scene.heroCopy.View()));
    CHECK(scene.autosave->NextDue() == scene.At(now + TestIntervalSeconds));
    REQUIRE(scene.SetLevel(*hero, HeroAutosaveId, 5));
    CHECK(scene.Tick(now + 1).state == AutosaveTickState::NotDue);

    // 미룸은 경고 표지도 지운다: 경고 뒤 미루면 마감에 조작으로 다시 미룬다.
    scene.autosave->NoteWarningShown();
    scene.autosave->Postpone(scene.At(now + 1));
    const int64 due = now + 1 + TestIntervalSeconds;
    scene.autosave->NoteInteraction(scene.At(due));
    CHECK(scene.Tick(due).state == AutosaveTickState::DeferredInteraction);
    CHECK(scene.Tick(due + TestDelaySeconds).state == AutosaveTickState::Ran);
}

// 마감 판정(32장 개정 7): Start 전은 거짓, 마감 전 거짓·마감부터 참, RequestNow는 마감 전에도 참,
// 쓰기를 마치면 다시 거짓, 꺼지면 거짓이다.
TEST(AutosaveService_IsDueFollowsDeadline) {
    AssetEnv env;
    REQUIRE(env.Ready());
    Scene scene(env);
    REQUIRE(scene.Start(env, false));
    REQUIRE(scene.MakeService());
    CHECK(!scene.autosave->IsDue(scene.At(TestIntervalSeconds)));
    REQUIRE(scene.autosave->Start(scene.At(0)));
    CHECK(!scene.autosave->IsDue(scene.At(TestIntervalSeconds - 1)));
    CHECK(scene.autosave->IsDue(scene.At(TestIntervalSeconds)));
    scene.autosave->RequestNow();
    CHECK(scene.autosave->IsDue(scene.At(1)));
    CHECK(scene.Tick(1).state == AutosaveTickState::Ran);
    CHECK(!scene.autosave->IsDue(scene.At(2)));
    LoadingSavingSettings off = scene.autosave->Settings();
    off.enabled = false;
    scene.autosave->SetSettings(off);
    CHECK(!scene.autosave->IsDue(scene.At(10 * TestIntervalSeconds)));
}

// 정리: 저장(깨끗해짐)·버리고 닫기 뒤 Tick이 사본·항목을 지우고 표를 다시 쓴다(미룸·마감과
// 관계없이). ForgetPackage는 바로 지운다. 표는 항목 id 순의 JSON이고 정상 종료는
// restoreEnabled 거짓이다(사본은 남는다). 종료 뒤 Tick·ForgetPackage는 NotReady다.
TEST(AutosaveService_CleanupAndTable) {
    AssetEnv env;
    REQUIRE(env.Ready());
    Scene scene(env);
    REQUIRE(scene.Start(env));
    AssetDocument* hero = scene.Open(HeroAutosaveId);
    AssetDocument* other = scene.Open(OtherAutosaveId);
    REQUIRE(hero != nullptr && other != nullptr);
    REQUIRE(scene.SetLevel(*hero, HeroAutosaveId, 4));
    REQUIRE(scene.SetLevel(*other, OtherAutosaveId, 8));
    auto freshPath = ParseLogicalPath(env.allocator, "/Game/Auto/Fresh");
    REQUIRE(freshPath);
    REQUIRE(scene.set->Create(freshPath.Value(), GeneratedType<EditableAsset>::Id(),
                              FixedId(FreshAutosaveId)));
    CHECK(scene.Tick(TestIntervalSeconds).written == 3);
    REQUIRE(scene.autosave->EntryCount() == 3);

    {
        TableView table(env.allocator);
        ReadTable(scene, table);
        REQUIRE(table.parsed);
        const JsonValue root = table.document.Root();
        CHECK(root.Find("restoreEnabled").IsBool() && root.Find("restoreEnabled").GetBool());
        const JsonValue items = root.Find("items");
        REQUIRE(items.IsArray() && items.Size() == 3);
        for (usize index = 0; index < items.Size(); ++index) {
            const AutosaveEntry& entry = scene.autosave->EntryAt(index);
            const JsonValue item = items.At(index);
            auto asset = AssetId::TryParse(item.Find("asset").GetString());
            REQUIRE(asset);
            CHECK(asset.Value() == entry.asset);
            CHECK(item.Find("logicalPath").GetString() == entry.logicalPath.View());
            CHECK(item.Find("autosaveFile").GetString() == entry.autosaveFile.View());
            auto savedAt = TryParseIso8601(item.Find("savedAt").GetString());
            REQUIRE(savedAt);
            CHECK(savedAt.Value() == scene.At(TestIntervalSeconds));
            const StringView original = item.Find("originalFingerprint").GetString();
            if (entry.hasOriginal) {
                auto parsed = ContentHash::ParseHex(original);
                REQUIRE(parsed);
                CHECK(parsed.Value() == entry.original.digest);
            } else {
                CHECK(original.IsEmpty() && entry.asset == FixedId(FreshAutosaveId));
                CHECK(entry.logicalPath.View() == "/Game/Auto/Fresh");
            }
        }
    }

    // 저장하면 다음 Tick(마감 전이어도)이 그 사본을 지운다.
    REQUIRE(scene.editing->Save(FixedId(HeroAutosaveId), scene.lock));
    CHECK(scene.Tick(TestIntervalSeconds + 1).state == AutosaveTickState::NotDue);
    CHECK(!scene.Exists(scene.heroCopy.View()) &&
          scene.autosave->FindEntry(FixedId(HeroAutosaveId)) == nullptr);
    CHECK(scene.autosave->EntryCount() == 2);

    // 버리고 닫은 새 패키지도 지운다.
    REQUIRE(scene.editing->ClosePackage(FixedId(FreshAutosaveId), true));
    scene.autosave->SetShellBusy(true);
    (void)scene.Tick(TestIntervalSeconds + 2);
    scene.autosave->SetShellBusy(false);
    CHECK(scene.autosave->FindEntry(FixedId(FreshAutosaveId)) == nullptr &&
          !scene.Exists(scene.CopyName("/Game/Auto/Fresh", FreshAutosaveId).View()));

    // ForgetPackage는 바로 지운다(없는 id는 아무것도 않는다).
    REQUIRE(scene.autosave->ForgetPackage(FixedId(HeroAutosaveId)));
    REQUIRE(scene.autosave->ForgetPackage(FixedId(OtherAutosaveId)));
    CHECK(scene.autosave->EntryCount() == 0 && !scene.Exists(scene.otherCopy.View()));
    {
        TableView table(env.allocator);
        ReadTable(scene, table);
        REQUIRE(table.parsed);
        CHECK(table.document.Root().Find("items").Size() == 0);
    }

    // 다시 쓰고 정상 종료: restoreEnabled 거짓, 사본은 남는다.
    REQUIRE(scene.SetLevel(*other, OtherAutosaveId, 9));
    CHECK(scene.Tick(2 * TestIntervalSeconds).written == 1);
    REQUIRE(scene.autosave->Shutdown(true));
    {
        TableView table(env.allocator);
        ReadTable(scene, table);
        REQUIRE(table.parsed);
        CHECK(!table.document.Root().Find("restoreEnabled").GetBool());
        CHECK(table.document.Root().Find("items").Size() == 1);
    }

    CHECK(scene.Exists(scene.otherCopy.View()) && !scene.autosave->IsStarted());
    CHECK(!scene.autosave->Tick(scene.At(3 * TestIntervalSeconds)) &&
          scene.autosave->Tick(scene.At(3 * TestIntervalSeconds)).Error() == ErrorCode::NotReady);
    CHECK(scene.autosave->ForgetPackage(FixedId(OtherAutosaveId)).Error() == ErrorCode::NotReady);
    CHECK(scene.autosave->Shutdown(true).Error() == ErrorCode::NotReady);
}

// 사본 실패(디렉터리를 만들 수 없다)는 Tick의 오류가 아니라 failed·LastFailure다. 항목은 생기지
// 않고 다음 주기에 다시 쓴다. 시작 전 Tick은 NotReady, 두 번째 Start는 InvalidArgument, 같은 참여자
// 두 번은 InvalidArgument다.
TEST(AutosaveService_FailureRetries) {
    AssetEnv env;
    REQUIRE(env.Ready());
    Scene scene(env);
    REQUIRE(scene.Start(env));
    CHECK(scene.autosave->Start(scene.At(0)).Error() == ErrorCode::InvalidArgument);
    CHECK(scene.autosave->AddParticipant(scene.editing->Autosave()).Error() ==
          ErrorCode::InvalidArgument);
    {
        AutosaveService idle(env.allocator, *scene.set, scene.project.files, scene.project.layout);
        CHECK(idle.Tick(scene.At(0)).Error() == ErrorCode::NotReady);
        CHECK(idle.ForgetPackage(FixedId(HeroAutosaveId)).Error() == ErrorCode::NotReady);
    }

    AssetDocument* hero = scene.Open(HeroAutosaveId);
    REQUIRE(hero != nullptr);
    REQUIRE(scene.SetLevel(*hero, HeroAutosaveId, 4));
    scene.project.files.faults.makeDirectory = MemoryError;
    const AutosaveTickResult failed = scene.Tick(TestIntervalSeconds);
    CHECK(failed.state == AutosaveTickState::Ran && failed.written == 0 && failed.failed == 1);
    CHECK(scene.autosave->LastFailure().error != ErrorCode::None &&
          scene.autosave->EntryCount() == 0 && !scene.Exists(scene.heroCopy.View()));
    CHECK(!scene.Exists(RestoreTable));

    scene.project.files.faults.makeDirectory = {};
    const AutosaveTickResult retried = scene.Tick(2 * TestIntervalSeconds);
    CHECK(retried.written == 1 && retried.failed == 0 && scene.Exists(scene.heroCopy.View()));
    CHECK(scene.autosave->EntryCount() == 1);
}

// 레벨 패키지는 그것을 쓰는 참여자가 없으면 쓰지 않는다(Info 한 번 — 저장 필드가 사본 모드에만
// 있다). 지난 세션 표가 있으면 Start가 그것을 알아 항목이 없어도 정상 종료가 restoreEnabled 거짓을
// 쓴다. 사본을 지우지 못하면 항목을 남기고 다음 Tick이 다시 지운다.
TEST(AutosaveService_LevelsTableAndDeleteFailure) {
    AssetEnv env;
    REQUIRE(env.Ready());
    Scene scene(env);
    REQUIRE(scene.Start(env, false));
    REQUIRE(PutSaved(scene, RestoreTable, "{\"restoreEnabled\": true, \"items\": []}\n"));
    REQUIRE(scene.MakeService());
    REQUIRE(scene.autosave->Start(scene.start));

    auto levelPath = ParseLogicalPath(env.allocator, "/Game/Auto/Level");
    REQUIRE(levelPath);
    REQUIRE(scene.set->Create(levelPath.Value(), GeneratedType<LevelAsset>::Id(),
                              FixedId(LevelAutosaveId)));
    CHECK(scene.set->Find(FixedId(LevelAutosaveId))->dirty);
    const AutosaveTickResult level = scene.Tick(TestIntervalSeconds);
    CHECK(level.state == AutosaveTickState::Ran && level.written == 0 && level.failed == 0);
    CHECK(scene.autosave->EntryCount() == 0);
    REQUIRE(scene.editing->ClosePackage(FixedId(LevelAutosaveId), true));

    // 사본을 지우지 못하면 항목이 남는다.
    AssetDocument* hero = scene.Open(HeroAutosaveId);
    REQUIRE(hero != nullptr);
    REQUIRE(scene.SetLevel(*hero, HeroAutosaveId, 4));
    CHECK(scene.Tick(2 * TestIntervalSeconds).written == 1);
    REQUIRE(scene.editing->Save(FixedId(HeroAutosaveId), scene.lock));
    scene.project.files.faults.remove = MemoryBusy;
    REQUIRE(scene.autosave->ForgetPackage(FixedId(HeroAutosaveId)));
    CHECK(scene.autosave->EntryCount() == 1 && scene.Exists(scene.heroCopy.View()));
    (void)scene.Tick(2 * TestIntervalSeconds + 1);
    CHECK(scene.autosave->EntryCount() == 1);
    scene.project.files.faults.remove = {};
    (void)scene.Tick(2 * TestIntervalSeconds + 2);
    CHECK(scene.autosave->EntryCount() == 0 && !scene.Exists(scene.heroCopy.View()));

    REQUIRE(scene.autosave->Shutdown(true));
    TableView table(env.allocator);
    ReadTable(scene, table);
    REQUIRE(table.parsed);
    CHECK(!table.document.Root().Find("restoreEnabled").GetBool());
}

// 복구: 비정상 종료가 남긴 표를 새 서비스가 읽어(이어받은 항목) 고른 것을 사본으로 연다. 원래
// 파일이 있던 패키지는 그 파일 이름·지문으로, 새 패키지는 논리 경로로 열리고 dirty다. 성공 항목은
// 열린 패키지의 자동 저장 항목이 되어 다음 Tick이 다시 쓰지 않고, 저장하면 정리된다. 열려 있는
// 패키지는 AlreadyExists, 이어받지 않은 id는 NotFound다.
TEST(AutosaveService_Restore) {
    AssetEnv env;
    REQUIRE(env.Ready());
    Scene scene(env);
    REQUIRE(scene.Start(env));
    AssetDocument* hero = scene.Open(HeroAutosaveId);
    REQUIRE(hero != nullptr);
    REQUIRE(scene.SetLevel(*hero, HeroAutosaveId, 4));
    auto freshPath = ParseLogicalPath(env.allocator, "/Game/Auto/Fresh");
    REQUIRE(freshPath);
    REQUIRE(scene.set->Create(freshPath.Value(), GeneratedType<EditableAsset>::Id(),
                              FixedId(FreshAutosaveId)));
    CHECK(scene.Tick(TestIntervalSeconds).written == 2);
    REQUIRE(scene.autosave->Shutdown(false));
    // 비정상 종료 뒤 새 세션처럼 패키지를 버리고 닫는다(표·사본은 그대로).
    REQUIRE(scene.editing->ClosePackage(FixedId(HeroAutosaveId), true));
    REQUIRE(scene.editing->ClosePackage(FixedId(FreshAutosaveId), true));
    REQUIRE(scene.Exists(scene.heroCopy.View()));

    REQUIRE(scene.MakeService());
    auto pending = scene.autosave->LoadRestoreTable();
    REQUIRE(pending && pending.Value());
    REQUIRE(scene.autosave->EntryCount() == 2);
    CHECK(scene.autosave->EntryAt(0).carried && scene.autosave->EntryAt(1).carried);
    CHECK(scene.autosave->LoadRestoreTable().Error() == ErrorCode::InvalidArgument);

    // Other는 이어받은 항목이 아니다(NotFound).
    REQUIRE(scene.set->Open(FixedId(OtherAutosaveId)));
    const AssetId ids[] = {FixedId(FreshAutosaveId), FixedId(HeroAutosaveId),
                           FixedId(OtherAutosaveId)};
    Array<AutosaveRestoreOutcome> outcomes(env.allocator);
    REQUIRE(scene.autosave->Restore(Span<const AssetId>(ids, 3), outcomes));
    REQUIRE(outcomes.Size() == 3);
    CHECK(outcomes[0].error == ErrorCode::None && outcomes[1].error == ErrorCode::None);
    CHECK(outcomes[2].error == ErrorCode::NotFound);
    const EditorPackageInfo* restoredHero = scene.set->Find(FixedId(HeroAutosaveId));
    const EditorPackageInfo* restoredFresh = scene.set->Find(FixedId(FreshAutosaveId));
    REQUIRE(restoredHero != nullptr && restoredFresh != nullptr);
    CHECK(restoredHero->dirty && !restoredHero->unsaved);
    CHECK(restoredFresh->dirty && restoredFresh->unsaved &&
          restoredFresh->logicalPath.View() == "/Game/Auto/Fresh");
    int32 level = -1;
    (void)WithBorrow<EditableAsset>(scene.set->Registry(), scene.Representative(HeroAutosaveId),
                                    [&](EditableAsset& asset) noexcept {
                                        level = asset.level;
                                        return true;
                                    });
    CHECK(level == 4);
    const AutosaveEntry* heroEntry = scene.autosave->FindEntry(FixedId(HeroAutosaveId));
    REQUIRE(heroEntry != nullptr);
    CHECK(!heroEntry->carried && heroEntry->generation == restoredHero->generation &&
          heroEntry->package == restoredHero->package);

    // 다시 고르면 이미 이어받은 항목이 아니라 NotFound다.
    REQUIRE(scene.autosave->Restore(Span<const AssetId>(ids, 1), outcomes));
    CHECK(outcomes.Size() == 1 && outcomes[0].error == ErrorCode::NotFound);

    REQUIRE(scene.autosave->Start(scene.At(0)));
    CHECK(scene.Tick(TestIntervalSeconds).written == 0);
    REQUIRE(scene.editing->Save(FixedId(HeroAutosaveId), scene.lock));
    (void)scene.Tick(TestIntervalSeconds + 1);
    CHECK(scene.autosave->FindEntry(FixedId(HeroAutosaveId)) == nullptr &&
          !scene.Exists(scene.heroCopy.View()));
}

// 복구 거부·버리기: 원래 파일이 자동 저장 뒤 바뀌었으면 StaleAutosave로 거부하고 항목을 남긴다.
// 이어받은 항목이 있는 동안 같은 패키지를 고쳐도 그 사본을 덮지 않는다. Discard는 사본과 항목을
// 지운다. 열려 있는 패키지는 AlreadyExists다.
TEST(AutosaveService_RestoreStaleAndDiscard) {
    AssetEnv env;
    REQUIRE(env.Ready());
    Scene scene(env);
    REQUIRE(scene.Start(env));
    AssetDocument* hero = scene.Open(HeroAutosaveId);
    AssetDocument* other = scene.Open(OtherAutosaveId);
    REQUIRE(hero != nullptr && other != nullptr);
    REQUIRE(scene.SetLevel(*hero, HeroAutosaveId, 4));
    REQUIRE(scene.SetLevel(*other, OtherAutosaveId, 8));
    CHECK(scene.Tick(TestIntervalSeconds).written == 2);
    REQUIRE(scene.autosave->Shutdown(false));
    // 그 뒤 Hero는 원래 파일에 저장되었다(자동 저장 때와 다른 파일).
    REQUIRE(scene.SetLevel(*hero, HeroAutosaveId, 5));
    REQUIRE(scene.editing->Save(FixedId(HeroAutosaveId), scene.lock));
    REQUIRE(scene.Exists(scene.heroCopy.View()));

    REQUIRE(scene.MakeService());
    auto pending = scene.autosave->LoadRestoreTable();
    REQUIRE(pending && pending.Value());
    const AssetId otherIds[] = {FixedId(OtherAutosaveId)};
    Array<AutosaveRestoreOutcome> outcomes(env.allocator);
    REQUIRE(scene.autosave->Restore(Span<const AssetId>(otherIds, 1), outcomes));
    CHECK(outcomes.Size() == 1 && outcomes[0].error == ErrorCode::AlreadyExists);
    REQUIRE(scene.editing->ClosePackage(FixedId(HeroAutosaveId), true));
    const AssetId heroIds[] = {FixedId(HeroAutosaveId)};
    REQUIRE(scene.autosave->Restore(Span<const AssetId>(heroIds, 1), outcomes));
    REQUIRE(outcomes.Size() == 1);
    CHECK(outcomes[0].error == ErrorCode::StaleHandle &&
          outcomes[0].failure.code == AssetDiagnosticCode::StaleAutosave);
    CHECK(scene.set->Find(FixedId(HeroAutosaveId)) == nullptr &&
          scene.autosave->FindEntry(FixedId(HeroAutosaveId))->carried);

    // 이어받은 항목이 있는 동안 Other를 고쳐도 사본을 덮지 않는다.
    REQUIRE(scene.autosave->Start(scene.At(0)));
    REQUIRE(scene.SetLevel(*other, OtherAutosaveId, 9));
    CHECK(scene.Tick(TestIntervalSeconds).written == 0);
    CHECK(scene.autosave->FindEntry(FixedId(OtherAutosaveId))->carried);

    const AssetId both[] = {FixedId(HeroAutosaveId), FixedId(OtherAutosaveId)};
    auto discarded = scene.autosave->Discard(Span<const AssetId>(both, 2));
    REQUIRE(discarded);
    CHECK(discarded.Value() == 0);
    CHECK(scene.autosave->EntryCount() == 0 && !scene.Exists(scene.heroCopy.View()) &&
          !scene.Exists(scene.otherCopy.View()));
    // 버린 뒤에는 Other를 쓴다.
    CHECK(scene.Tick(2 * TestIntervalSeconds).written == 1);
}

// 표 읽기: 없으면 거짓, 정상 종료 표는 사본을 지우고 빈 표를 쓰고 거짓, 모양·값이 어긋나거나
// Autosaves 밖·제어 문자 경로를 가리키거나 pending 표지가 없거나 두 항목이 같은 사본을 가리키면
// CorruptData(항목 없음, 파일 그대로), Start 뒤는 InvalidArgument다.
TEST(AutosaveService_LoadRestoreTableRules) {
    AssetEnv env;
    REQUIRE(env.Ready());
    Scene scene(env);
    REQUIRE(scene.Start(env, false));
    REQUIRE(scene.MakeService());
    auto none = scene.autosave->LoadRestoreTable();
    CHECK(none && !none.Value());

    const String cleanName = scene.CopyName("/Game/Auto/Hero", HeroAutosaveId);
    REQUIRE(PutSaved(scene, cleanName.View(), "copy"));
    String clean(env.allocator);
    REQUIRE(clean.TryAssign("{\"restoreEnabled\": false, \"items\": [{\"asset\": "
                            "\"5e570000-a55e-7000-0000-000000000b90\", \"logicalPath\": "
                            "\"/Game/Auto/Hero\", \"autosaveFile\": \"") &&
            clean.TryAppend(cleanName.View()) &&
            clean.TryAppend("\", \"originalFingerprint\": \"\", \"savedAt\": "
                            "\"2026-12-08T00:00:00Z\", \"pending\": false}]}\n"));
    REQUIRE(PutSaved(scene, RestoreTable, clean.View()));
    REQUIRE(scene.MakeService());
    auto cleaned = scene.autosave->LoadRestoreTable();
    CHECK(cleaned && !cleaned.Value() && !scene.Exists(cleanName.View()));
    {
        TableView table(env.allocator);
        ReadTable(scene, table);
        REQUIRE(table.parsed);
        CHECK(table.document.Root().Find("items").Size() == 0);
    }

    const StringView corrupt[] = {
        "not json",
        "{\"restoreEnabled\": true}",
        "{\"restoreEnabled\": true, \"items\": [{\"asset\": \"x\", \"logicalPath\": "
        "\"/Game/A\", \"autosaveFile\": \"Autosaves/Game/A.rasset\", \"originalFingerprint\": "
        "\"\", \"savedAt\": \"2026-12-08T00:00:00Z\", \"pending\": false}]}",
        "{\"restoreEnabled\": true, \"items\": [{\"asset\": "
        "\"5e570000-a55e-7000-0000-000000000b90\", \"logicalPath\": \"/Game/A\", "
        "\"autosaveFile\": \"Autosaves/../Config/A.rasset\", \"originalFingerprint\": \"\", "
        "\"savedAt\": \"2026-12-08T00:00:00Z\", \"pending\": false}]}",
        "{\"restoreEnabled\": true, \"items\": [{\"asset\": "
        "\"5e570000-a55e-7000-0000-000000000b90\", \"logicalPath\": \"/Game/A\", "
        "\"autosaveFile\": \"Autosaves/Game/A.rasset\", \"originalFingerprint\": \"abc\", "
        "\"savedAt\": \"2026-12-08T00:00:00Z\", \"pending\": false}]}",
        // pending 표지가 없다.
        "{\"restoreEnabled\": true, \"items\": [{\"asset\": "
        "\"5e570000-a55e-7000-0000-000000000b90\", \"logicalPath\": \"/Game/A\", "
        "\"autosaveFile\": \"Autosaves/Game/A.rasset\", \"originalFingerprint\": \"\", "
        "\"savedAt\": \"2026-12-08T00:00:00Z\"}]}",
        // 사본 경로에 제어 문자가 있다.
        "{\"restoreEnabled\": true, \"items\": [{\"asset\": "
        "\"5e570000-a55e-7000-0000-000000000b90\", \"logicalPath\": \"/Game/A\", "
        "\"autosaveFile\": \"Autosaves/Game/\\u0001A.rasset\", \"originalFingerprint\": \"\", "
        "\"savedAt\": \"2026-12-08T00:00:00Z\", \"pending\": false}]}",
        // 서로 다른 두 항목이 같은 사본을 가리킨다.
        "{\"restoreEnabled\": true, \"items\": [{\"asset\": "
        "\"5e570000-a55e-7000-0000-000000000b90\", \"logicalPath\": \"/Game/A\", "
        "\"autosaveFile\": \"Autosaves/Game/A.rasset\", \"originalFingerprint\": \"\", "
        "\"savedAt\": \"2026-12-08T00:00:00Z\", \"pending\": false}, {\"asset\": "
        "\"5e570000-a55e-7000-0000-000000000b91\", \"logicalPath\": \"/Game/B\", "
        "\"autosaveFile\": \"Autosaves/Game/A.rasset\", \"originalFingerprint\": \"\", "
        "\"savedAt\": \"2026-12-08T00:00:00Z\", \"pending\": false}]}",
    };
    for (StringView text : corrupt) {
        REQUIRE(PutSaved(scene, RestoreTable, text));
        REQUIRE(scene.MakeService());
        auto read = scene.autosave->LoadRestoreTable();
        CHECK(!read && read.Error() == ErrorCode::CorruptData);
        CHECK(scene.autosave->EntryCount() == 0 &&
              scene.autosave->LastFailure().error == ErrorCode::CorruptData);
    }

    REQUIRE(scene.MakeService());
    REQUIRE(scene.autosave->Start(scene.start));
    CHECK(scene.autosave->LoadRestoreTable().Error() == ErrorCode::InvalidArgument);
}

// 사슬 복구 장면: 새 패키지 ChainA·ChainB·ChainC(TestAsset)를 만들어 links(from, to — Hard
// 참조)로 잇고 자동 저장한 뒤 비정상 종료·버리고 닫기(참조하는 쪽부터)를 거쳐 새 서비스로 셋을 모두
// 복구한다. 모든 항목이 열리고 미해결 import가 없고 참조가 대상의 새 대표 에셋을 가리켜야 한다.
void CheckRestoredChain(AssetEnv& env, Span<const uint64> links) noexcept {
    Scene scene(env);
    REQUIRE(scene.Start(env));
    const uint64 chain[] = {ChainAAutosaveId, ChainBAutosaveId, ChainCAutosaveId};
    const StringView paths[] = {"/Game/Auto/ChainA", "/Game/Auto/ChainB", "/Game/Auto/ChainC"};
    for (usize index = 0; index < 3; ++index) {
        auto path = ParseLogicalPath(env.allocator, paths[index]);
        REQUIRE(path);
        REQUIRE(
            scene.set->Create(path.Value(), GeneratedType<TestAsset>::Id(), FixedId(chain[index])));
    }

    ObjectRegistry& registry = scene.set->Registry();
    const ObjectAccessContext access = scene.set->Access();
    for (usize index = 0; index + 1 < links.Size(); index += 2) {
        const ObjectHandle from = scene.Representative(links[index]);
        const ObjectHandle to = scene.Representative(links[index + 1]);
        REQUIRE(WithBorrow<TestAsset>(registry, from, [&](TestAsset& asset) noexcept {
            return static_cast<bool>(registry.SetReference(access, from, asset.hard, to));
        }));
    }

    CHECK(scene.Tick(TestIntervalSeconds).written == 3);
    REQUIRE(scene.autosave->Shutdown(false));
    // 참조하는 쪽부터 닫는다(참조받는 패키지의 닫기는 막힌다 — 막히면 다음 회차).
    for (usize round = 0; round < 3; ++round) {
        for (uint64 id : chain) {
            if (scene.set->Find(FixedId(id)) != nullptr) {
                (void)scene.editing->ClosePackage(FixedId(id), true);
            }
        }
    }

    for (uint64 id : chain) {
        REQUIRE(scene.set->Find(FixedId(id)) == nullptr);
    }

    REQUIRE(scene.MakeService());
    auto pending = scene.autosave->LoadRestoreTable();
    REQUIRE(pending && pending.Value());
    const AssetId ids[] = {FixedId(ChainAAutosaveId), FixedId(ChainBAutosaveId),
                           FixedId(ChainCAutosaveId)};
    Array<AutosaveRestoreOutcome> outcomes(env.allocator);
    REQUIRE(scene.autosave->Restore(Span<const AssetId>(ids, 3), outcomes));
    REQUIRE(outcomes.Size() == 3);
    for (usize index = 0; index < 3; ++index) {
        CHECK(outcomes[index].error == ErrorCode::None);
        const EditorPackageInfo* info = scene.set->Find(FixedId(chain[index]));
        REQUIRE(info != nullptr);
        CHECK(info->openUnresolved.IsEmpty());
        CHECK(!scene.autosave->FindEntry(FixedId(chain[index]))->carried);
    }

    for (usize index = 0; index + 1 < links.Size(); index += 2) {
        ObjectHandle target{};
        (void)WithBorrow<TestAsset>(registry, scene.Representative(links[index]),
                                    [&](TestAsset& asset) noexcept {
                                        target = asset.hard.Handle();
                                        return true;
                                    });
        CHECK(target == scene.Representative(links[index + 1]));
    }
}

// 다시 열기 사슬(id 순): A → B → C를 모두 복구하면 처음 열 때 A·B의 import가 미해결이고, 다시
// 열기가 대상 먼저(C, B, A) 연다.
TEST(AutosaveService_RestoreReopensChain) {
    AssetEnv env;
    REQUIRE(env.Ready());
    const uint64 links[] = {ChainAAutosaveId, ChainBAutosaveId, ChainBAutosaveId, ChainCAutosaveId};
    CheckRestoredChain(env, Span<const uint64>(links, 4));
}

// 다시 열기 사슬(머리가 중간을 먼저 해석): B → A → C(id A < B < C)면 처음 열 때 B는 이미 연 A를
// 해석해 참조하고 A만 C를 기다린다 — A의 닫기가 B 때문에 막히므로 B까지 닫고 대상 먼저 다시 연다
// (리뷰 필수 1의 둘째 장면).
TEST(AutosaveService_RestoreReopensReferencedChain) {
    AssetEnv env;
    REQUIRE(env.Ready());
    const uint64 links[] = {ChainBAutosaveId, ChainAAutosaveId, ChainAAutosaveId, ChainCAutosaveId};
    CheckRestoredChain(env, Span<const uint64>(links, 4));
}

// 결정 미룸: 고르지 않은 이어받은 항목은 ForgetPackage가 지우지 않고(Discard만), 정상 종료 표에
// pending: true로 남아 다음 세션이 다시 이어받는다. 그 세션에서 쓴 보통 항목의 사본은 정상 종료
// 뒤 다음 세션 표 읽기가 지운다.
TEST(AutosaveService_PendingSurvivesCleanShutdown) {
    AssetEnv env;
    REQUIRE(env.Ready());
    Scene scene(env);
    REQUIRE(scene.Start(env));
    AssetDocument* hero = scene.Open(HeroAutosaveId);
    AssetDocument* other = scene.Open(OtherAutosaveId);
    REQUIRE(hero != nullptr && other != nullptr);
    REQUIRE(scene.SetLevel(*hero, HeroAutosaveId, 4));
    REQUIRE(scene.SetLevel(*other, OtherAutosaveId, 8));
    CHECK(scene.Tick(TestIntervalSeconds).written == 2);
    REQUIRE(scene.autosave->Shutdown(false));

    // 둘째 세션: 고르지 않고 시작한다. Hero를 버리고 닫아 ForgetPackage를 불러도 남는다.
    REQUIRE(scene.MakeService());
    auto pending = scene.autosave->LoadRestoreTable();
    REQUIRE(pending && pending.Value());
    REQUIRE(scene.autosave->Start(scene.At(0)));
    REQUIRE(scene.editing->ClosePackage(FixedId(HeroAutosaveId), true));
    REQUIRE(scene.autosave->ForgetPackage(FixedId(HeroAutosaveId)));
    const AutosaveEntry* kept = scene.autosave->FindEntry(FixedId(HeroAutosaveId));
    CHECK(kept != nullptr && kept->carried && scene.Exists(scene.heroCopy.View()));
    auto freshPath = ParseLogicalPath(env.allocator, "/Game/Auto/Fresh");
    REQUIRE(freshPath);
    REQUIRE(scene.set->Create(freshPath.Value(), GeneratedType<EditableAsset>::Id(),
                              FixedId(FreshAutosaveId)));
    CHECK(scene.Tick(TestIntervalSeconds).written == 1);
    const String freshCopy = scene.CopyName("/Game/Auto/Fresh", FreshAutosaveId);
    REQUIRE(scene.Exists(freshCopy.View()));
    REQUIRE(scene.autosave->Shutdown(true));
    {
        TableView table(env.allocator);
        ReadTable(scene, table);
        REQUIRE(table.parsed);
        const JsonValue items = table.document.Root().Find("items");
        REQUIRE(items.Size() == 3);
        uint32 marked = 0;
        for (usize index = 0; index < items.Size(); ++index) {
            marked += items.At(index).Find("pending").GetBool() ? 1u : 0u;
        }

        CHECK(marked == 2 && !table.document.Root().Find("restoreEnabled").GetBool());
    }

    // 셋째 세션: pending 둘을 다시 이어받고 Fresh 사본은 지운다.
    REQUIRE(scene.MakeService());
    auto again = scene.autosave->LoadRestoreTable();
    REQUIRE(again && again.Value());
    REQUIRE(scene.autosave->EntryCount() == 2);
    CHECK(scene.autosave->EntryAt(0).carried && scene.autosave->EntryAt(1).carried);
    CHECK(scene.Exists(scene.heroCopy.View()) && scene.Exists(scene.otherCopy.View()) &&
          !scene.Exists(freshCopy.View()));
    const AssetId both[] = {FixedId(HeroAutosaveId), FixedId(OtherAutosaveId)};
    auto discarded = scene.autosave->Discard(Span<const AssetId>(both, 2));
    REQUIRE(discarded);
    CHECK(discarded.Value() == 0 && scene.autosave->EntryCount() == 0);
}

} // namespace autosave_service_tests_file

#endif

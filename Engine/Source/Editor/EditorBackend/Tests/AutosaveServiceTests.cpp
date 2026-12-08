#include "../../../Developer/AssetDatabase/Tests/AssetDatabaseTestSupport.h"
#include "../../../Developer/AssetDatabase/Tests/EditorPackageSetTestSupport.h"

#include <AssetDatabase/AssetDatabaseLock.h>
#include <AssetDatabase/EditorPackageSet.h>
#include <AssetDatabase/LogicalPath.h>
#include <AssetRuntime/AssetTypeHooks.h>
#include <AssetTestFixtures/EditableAssets.generated.h>
#include <AssetTestFixtures/EditableAssets.h>
#include <Core/Hash/ContentHash.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Text/Json.h>
#include <Core/Time/TimeSpan.h>
#include <EditorBackend/AssetEditing/AssetEditing.h>
#include <EditorBackend/Commands/EditCommands.h>
#include <EditorBackend/Documents/AutosaveService.h>
#include <EditorBackend/Documents/EditDocuments.h>
#include <EditorBackend/Transactions/TransactionScope.h>
#include <Object/PropertyPath.h>
#include <TestSupport/Test.h>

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
using editor::AnyRevision;
using editor::AssetDocument;
using editor::AssetEditing;
using editor::AutosaveEntry;
using editor::AutosaveService;
using editor::AutosaveSettings;
using editor::AutosaveTickResult;
using editor::AutosaveTickState;
using editor::CommandHeader;
using editor::CommandResult;
using editor::CommandStatus;
using editor::EditCommands;
using editor::EditDocuments;
using editor::TransactionScope;

namespace {

constexpr uint64 HeroAutosaveId = 2960;
constexpr uint64 OtherAutosaveId = 2961;
constexpr uint64 FreshAutosaveId = 2962;
// 시험 주기·미룸(초)이다.
constexpr uint32 TestIntervalSeconds = 60;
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

AutosaveSettings TestSettings() noexcept {
    AutosaveSettings settings;
    settings.intervalSeconds = TestIntervalSeconds;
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

    bool Start(AssetEnv& env) noexcept {
        if (!project.ready || !project.files.Ready() || !project.Rebuild() || !root.made) {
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
        auto autosaveMade = UniquePtr<AutosaveService>::TryMake(
            allocator, allocator, *set, project.files, project.layout, TestSettings());
        if (!autosaveMade) {
            return false;
        }

        autosave = Move(autosaveMade.Value());
        start = DateTime::TryFromUnixSeconds(TestStartUnixSeconds).Value();
        return autosave->AddParticipant(editing->Autosave()) && autosave->Start(start);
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
    DateTime start{};
    uint64 requests = 0;
};

constexpr StringView HeroCopy = "Autosaves/Game/Auto/Hero.rasset";
constexpr StringView OtherCopy = "Autosaves/Game/Auto/Other.rasset";
constexpr StringView RestoreTable = "Autosaves/PackageRestoreData.json";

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
    CHECK(scene.Exists(HeroCopy) && !scene.Exists(OtherCopy) && scene.Exists(RestoreTable));
    CHECK(info.dirty && info.generation == generation && info.saves == 1);
    REQUIRE(scene.autosave->EntryCount() == 1);
    const AutosaveEntry& entry = scene.autosave->EntryAt(0);
    CHECK(entry.asset == FixedId(HeroAutosaveId) && entry.generation == generation);
    CHECK(entry.logicalPath.View() == "/Game/Auto/Hero" && entry.autosaveFile.View() == HeroCopy);
    CHECK(entry.hasOriginal && entry.original == info.fingerprint && !entry.carried);
    CHECK(entry.savedAt == scene.At(TestIntervalSeconds));
    CHECK(scene.autosave->NextDue() == scene.At(2 * TestIntervalSeconds));

    // 같은 세대는 다시 쓰지 않는다.
    const AutosaveTickResult again = scene.Tick(2 * TestIntervalSeconds);
    CHECK(again.state == AutosaveTickState::Ran && again.written == 0);
    CHECK(scene.autosave->EntryAt(0).savedAt == scene.At(TestIntervalSeconds));

    // 다시 고치면 다시 쓴다.
    REQUIRE(scene.SetLevel(*hero, HeroAutosaveId, 6));
    const AutosaveTickResult changed = scene.Tick(3 * TestIntervalSeconds);
    CHECK(changed.written == 1 && scene.autosave->EntryAt(0).generation == info.generation);
    CHECK(scene.autosave->EntryAt(0).savedAt == scene.At(3 * TestIntervalSeconds));
    CHECK(scene.autosave->LastFailure().code == AssetDiagnosticCode::None &&
          scene.autosave->LastFailure().error == ErrorCode::None);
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
    CHECK(scene.autosave->EntryCount() == 0 && !scene.Exists(HeroCopy));

    scene.autosave->NoteInteraction(scene.At(due));
    CHECK(scene.Tick(due + TestDelaySeconds - 1).state == AutosaveTickState::DeferredInteraction);
    scene.autosave->NoteWarningShown();
    CHECK(scene.Tick(due + TestDelaySeconds - 1).state == AutosaveTickState::Ran);
    CHECK(scene.Exists(HeroCopy));

    // 경고 표시는 쓰기 뒤 지워진다 — 다시 조작으로 미룬다.
    REQUIRE(scene.SetLevel(*hero, HeroAutosaveId, 5));
    const int64 next = due + TestDelaySeconds - 1 + TestIntervalSeconds;
    scene.autosave->NoteInteraction(scene.At(next));
    CHECK(scene.Tick(next).state == AutosaveTickState::DeferredInteraction);
    CHECK(scene.Tick(next + TestDelaySeconds).state == AutosaveTickState::Ran);

    AutosaveSettings off = TestSettings();
    off.enabled = false;
    scene.autosave->SetSettings(off);
    CHECK(scene.Tick(next + 10 * TestIntervalSeconds).state == AutosaveTickState::Disabled);
    CHECK(!scene.autosave->IsWarningDue(scene.At(next + 10 * TestIntervalSeconds)));

    // assets 거짓은 에셋 패키지를 쓰지 않는다.
    AutosaveSettings noAssets = TestSettings();
    noAssets.assets = false;
    scene.autosave->SetSettings(noAssets);
    REQUIRE(scene.SetLevel(*hero, HeroAutosaveId, 7));
    const AutosaveTickResult skipped = scene.Tick(next + 11 * TestIntervalSeconds);
    CHECK(skipped.state == AutosaveTickState::Ran && skipped.written == 0);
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
    CHECK(!scene.Exists(HeroCopy) && scene.autosave->FindEntry(FixedId(HeroAutosaveId)) == nullptr);
    CHECK(scene.autosave->EntryCount() == 2);

    // 버리고 닫은 새 패키지도 지운다.
    REQUIRE(scene.editing->ClosePackage(FixedId(FreshAutosaveId), true));
    scene.autosave->SetShellBusy(true);
    (void)scene.Tick(TestIntervalSeconds + 2);
    scene.autosave->SetShellBusy(false);
    CHECK(scene.autosave->FindEntry(FixedId(FreshAutosaveId)) == nullptr &&
          !scene.Exists("Autosaves/Game/Auto/Fresh.rasset"));

    // ForgetPackage는 바로 지운다(없는 id는 아무것도 않는다).
    REQUIRE(scene.autosave->ForgetPackage(FixedId(HeroAutosaveId)));
    REQUIRE(scene.autosave->ForgetPackage(FixedId(OtherAutosaveId)));
    CHECK(scene.autosave->EntryCount() == 0 && !scene.Exists(OtherCopy));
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

    CHECK(scene.Exists(OtherCopy) && !scene.autosave->IsStarted());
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
          scene.autosave->EntryCount() == 0 && !scene.Exists(HeroCopy));
    CHECK(!scene.Exists(RestoreTable));

    scene.project.files.faults.makeDirectory = {};
    const AutosaveTickResult retried = scene.Tick(2 * TestIntervalSeconds);
    CHECK(retried.written == 1 && retried.failed == 0 && scene.Exists(HeroCopy));
    CHECK(scene.autosave->EntryCount() == 1);
}

} // namespace autosave_service_tests_file

#endif

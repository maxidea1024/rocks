#include "../../../Developer/AssetDatabase/Tests/AssetImportInspectTestSupport.h"
#include "../../../Developer/AssetDatabase/Tests/PluginTypeTestSupport.h"
#include "../../EditorBackend/Tests/EditorAssetImportTestSupport.h"
#include "../Private/Shell/ShellAssetEditing.h"
#include "../Private/Shell/ShellAssetReimport.h"
#include "ImportDialogTestSupport.h"
#include "ShellNotificationTestSupport.h"

#include <AssetRuntime/AssetDiagnostic.h>
#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <EditorBackend/AssetEditing/AssetDocument.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <EditorBackend/WorldEditing/EditorLevelSession.h>
#include <EditorFramework/Notifications/EditorNotifications.h>
#include <Localization/TextContext.h>
#include <TestSupport/Test.h>
#include <UiCore/ManualClock.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Layout/Overlay.h>

// 에셋 창 재임포트의 셸 흐름 시험이다(Docs/Design/MeshEditor 10.13절 3–6): 기록된 원본이 있으면
// 묻지 않고 열린 객체를 고치고 알린다, 원본이 없거나 새 파일을 청하면 그 타입의 파일을 묻는다,
// 취소는 아무것도 바꾸지 않는다, 실패는 까닭을 창으로 알린다, 자기 기록이 없거나 쓸 수 없는 에셋은
// 꺼져 있다, 놓은 뒤에는 늦은 결과를 버린다.
#if ROCKS_WITH_EDITOR_DATA

namespace shell_asset_reimport_tests_file {

using namespace rocks;
using namespace rocks::editor_import_test;
using namespace rocks::import_dialog_test;
using namespace rocks::shell_notification_test;
using editor::AssetReimportMode;
using editor::EditorLevelSession;
using editor::EditorLevelSessionConfig;
using editor::EditorNotifications;
using editor::ShellAssetEditing;
using editor::ShellAssetReimport;

namespace {

constexpr StringView RockPath = "/Game/Rock";
constexpr StringView ExtraPath = "/Game/Rock_extra";
constexpr Vec2 ReimportArea{800, 600};

template <class T>
ErrorCode ErrorOf(const Result<T>& result) noexcept {
    return result ? ErrorCode::None : result.Error();
}

// 실패 창에 띄운 글이다(원문 문맥으로 푼다).
struct ShownErrors {
    explicit ShownErrors(Allocator& allocator) noexcept : title(allocator), message(allocator) {
    }

    void Show(const Text& titleText, const Text& messageText) noexcept {
        ++count;
        SourceTextContextProvider source;
        auto shownTitle = ResolveText(titleText, source.Acquire());
        auto shownMessage = ResolveText(messageText, source.Acquire());
        CHECK(shownTitle && shownMessage && title.TryAssign(shownTitle.Value().value.View()) &&
              message.TryAssign(shownMessage.Value().value.View()));
    }

    int count = 0;
    String title;
    String message;
};

// `/Game/Rock`(value=3, 추가 출력 extra)을 임포트해 연 셸 편집 세션과, 그 창의 재임포트다.
struct ReimportBench {
    ReimportBench(AssetEnv& env, const char* projectTag, const char* engineTag) noexcept
        : allocator(env.allocator), app(env.allocator), scene(env, projectTag, engineTag),
          script(env.allocator), errors(env.allocator) {
        auto shaper = SharedPtr<NotificationTestShaper>::TryMake(allocator, allocator);
        auto overlay = SharedPtr<ui::Overlay>::TryMake(allocator, allocator);
        auto service = SharedPtr<QueuedSystemModal>::TryMake(allocator, allocator);
        if (!shaper || !overlay || !service || !scene.ready ||
            !scene.PutSource("Rock.trock", "value=3\noutputs=extra\n")) {
            return;
        }

        root = overlay.Value();
        modal = service.Value();
        auto made = SharedPtr<ui::NotificationList>::TryMake(
            allocator, allocator, SharedPtr<ui::TextShaper>(shaper.Value()), ui::Platform{});
        if (!made || !root->TryAddSlot(made.Value(), 0)) {
            return;
        }

        list = made.Value();
        app.SetClock(clock.Function());
        app.SetRoot(root);
        app.SetNotificationList(list);
        app.BeginFrame();
        notifications.Attach(list, {});
        if (!app.SetSystemModalService(SharedPtr<ui::SystemModalService>(modal)) ||
            !app.UpdatePaintCache(ui::Geometry::Root(ReimportArea, {}), 1)) {
            return;
        }

        editor::AssetOperationReport report(allocator);
        const String source = scene.SourcePath("Rock.trock");
        if (!Session().Import(source.View(), RockPath, report)) {
            return;
        }

        rock = report.id;
        const AssetIndexEntry* entry = scene.scene.Entry(ExtraPath);
        EditorLevelSessionConfig levelConfig;
        levelConfig.assets = &Session();
        levelConfig.types = &env.types;
        auto madeLevels = UniquePtr<EditorLevelSession>::TryMake(allocator, allocator, levelConfig);
        if (entry == nullptr || !madeLevels) {
            return;
        }

        extra = entry->id;
        levels = Move(madeLevels.Value());
        auto madeEditing =
            UniquePtr<ShellAssetEditing>::TryMake(allocator, allocator, Session(), *levels);
        if (!madeEditing || !madeEditing.Value()->Start() || !madeEditing.Value()->Open(rock)) {
            return;
        }

        editing = Move(madeEditing.Value());
        editing->SetNotifications(&notifications);
        auto madeReimport = MakeReimport(rock);
        if (!madeReimport) {
            return;
        }

        reimport = Move(madeReimport.Value());
        reimport->SetElement(SharedPtr<ui::Element>(root));
        reimport->SetPresenter(script.Presenter());
        ready = true;
    }

    ~ReimportBench() noexcept {
        reimport.Reset();
        notifications.Detach();
    }

    Result<UniquePtr<ShellAssetReimport>> MakeReimport(AssetId id) noexcept {
        ShownErrors* shown = &errors;
        return UniquePtr<ShellAssetReimport>::TryMake(
            allocator, allocator, *editing, id, IdOf<TestAsset>(),
            ShellAssetReimport::ErrorPresenter::CreateLambda(
                [shown](const ui::Element& from, const Text& title, const Text& message) noexcept {
                    (void)from;
                    shown->Show(title, message);
                }));
    }

    editor::EditorAssetSession& Session() noexcept {
        return scene.scene.session;
    }

    const EditorPackageInfo& Info(AssetId id) noexcept {
        return *Session().Packages().Find(id);
    }

    int32 Value() noexcept {
        return scene.ValueOf(rock);
    }

    // 맡긴 파일 대화상자를 name을 고르는 것으로 돌린다(비면 취소).
    bool Pick(StringView name) noexcept {
        script.pick = String(allocator);
        const String path = scene.SourcePath(name);
        if (!name.IsEmpty() && !script.pick.TryAssign(path.View())) {
            return false;
        }

        modal->RunAll();
        return true;
    }

    // 멤버는 선언의 역순으로 부서진다: 재임포트 → 편집 세션 → 레벨 세션 → 장면.
    Allocator& allocator;
    ui::ManualClock clock;
    ui::Application app;
    SharedPtr<ui::Overlay> root;
    SharedPtr<QueuedSystemModal> modal;
    SharedPtr<ui::NotificationList> list;
    EditorNotifications notifications;
    ImportSessionScene scene;
    ScriptedFileDialog script;
    ShownErrors errors;
    UniquePtr<EditorLevelSession> levels;
    UniquePtr<ShellAssetEditing> editing;
    UniquePtr<ShellAssetReimport> reimport;
    AssetId rock{};
    AssetId extra{};
    bool ready = false;
};

} // namespace

// 기록된 원본이 있으면 묻지 않고 바로 고친다: 저장하지 않고, 실행 취소 하나로 되돌아가고, 알림에
// 이름·타입·파일이 있다. 경고가 나면 수를 아랫글로 알린다.
TEST(ShellAssetReimport_RecordedSource) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ReimportBench bench(env, "shell-reimport-project", "shell-reimport-engine");
    REQUIRE(bench.ready);
    CHECK(bench.reimport->CanReimport());
    REQUIRE(bench.scene.PutSource("Rock.trock", "value=5\noutputs=extra\n"));
    REQUIRE(bench.reimport->Request(AssetReimportMode::Recorded));
    CHECK(bench.Value() == 5 && bench.Info(bench.rock).dirty && bench.script.shown == 0 &&
          bench.modal->Count() == 0 && bench.errors.count == 0);
    REQUIRE(bench.list->Count() == 1);
    CHECK(NoticeText(*bench.list, 0) ==
          "Successfully Reimported: Rock (TestAsset) from file (Rock.trock)");
    CHECK(NoticeSubText(*bench.list, 0).IsEmpty());

    editor::TransactionHistory& history = bench.editing->Editing().History();
    CHECK(history.UndoCount() == 1);
    REQUIRE(history.Undo());
    CHECK(bench.Value() == 3 && !bench.Info(bench.rock).dirty && bench.reimport->CanReimport());

    StringBuilder<64> text(env.allocator);
    REQUIRE(text.TryAppendFormat("value=6\noutputs=extra\nwarn={}\n",
                                 static_cast<uint32>(AssetDiagnosticCode::UvOutOfRange)));
    REQUIRE(bench.scene.PutSource("Rock.trock", text.View()));
    REQUIRE(bench.reimport->Request(AssetReimportMode::Recorded));
    REQUIRE(bench.list->Count() == 2);
    CHECK(bench.Value() == 6 && NoticeSubText(*bench.list, 1) == "1 warning. See the log.");
}

// 원본이 여럿이면 문서 이름 뒤에 나머지 수를 적는다.
TEST(ShellAssetReimport_ManySources) {
    AssetEnv env;
    REQUIRE(env.Ready());
    SceneImporter importer(false);
    ReimportBench bench(env, "shell-reimport-many-project", "shell-reimport-many-engine");
    REQUIRE(bench.ready);
    auto token = bench.scene.importers.Register(importer);
    REQUIRE(token);
    REQUIRE(bench.scene.PutSource("Set.tscene", "value=2\nparts=a.bin,b.bin\n") &&
            bench.scene.PutSource("a.bin", "a") && bench.scene.PutSource("b.bin", "b"));
    editor::AssetOperationReport report(env.allocator);
    const String source = bench.scene.SourcePath("Set.tscene");
    REQUIRE(bench.Session().Import(source.View(), "/Game/Set", report));
    const AssetId id = report.id;
    REQUIRE(bench.editing->Open(id));
    auto reimport = bench.MakeReimport(id);
    REQUIRE(reimport);
    REQUIRE(bench.scene.PutSource("Set.tscene", "value=6\nparts=a.bin,b.bin\n"));
    REQUIRE(reimport.Value()->Request(AssetReimportMode::Recorded));
    REQUIRE(bench.list->Count() == 1);
    CHECK(bench.scene.ValueOf(id) == 6 &&
          NoticeText(*bench.list, 0) ==
              "Successfully Reimported: Set (TestAsset) from file (Set.tscene) and 2 more");
}

// 원본이 없으면 그 이름을 제목에 넣어 묻고, 고른 파일로 고친다. 새 파일을 청하면 원본이 있어도
// 묻는다. 묻는 동안은 꺼져 있고 두 번째 요청은 Busy다. 취소는 아무것도 바꾸지 않는다.
TEST(ShellAssetReimport_AsksForFile) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ReimportBench bench(env, "shell-reimport-ask-project", "shell-reimport-ask-engine");
    REQUIRE(bench.ready);
    REQUIRE(bench.scene.RemoveSource("Rock.trock") &&
            bench.scene.PutSource("Stone.trock", "value=8\noutputs=extra\n"));
    REQUIRE(bench.reimport->Request(AssetReimportMode::Recorded));
    CHECK(bench.modal->Count() == 1 && !bench.reimport->CanReimport() &&
          ErrorOf(bench.reimport->Request(AssetReimportMode::NewFile)) == ErrorCode::Busy);
    REQUIRE(bench.Pick({}));
    CHECK(bench.script.shown == 1 && bench.script.filters == 1 && !bench.script.multiple &&
          bench.script.title.View() == "Reimport 'Rock': 'Rock.trock' was not found" &&
          bench.script.directory.View().EndsWith("SourceArt"));
    CHECK(bench.Value() == 3 && !bench.Info(bench.rock).dirty && bench.list->Count() == 0 &&
          bench.errors.count == 0 && bench.reimport->CanReimport());

    REQUIRE(bench.reimport->Request(AssetReimportMode::Recorded));
    REQUIRE(bench.Pick("Stone.trock"));
    CHECK(bench.Value() == 8 && bench.list->Count() == 1 &&
          NoticeText(*bench.list, 0) ==
              "Successfully Reimported: Rock (TestAsset) from file (Stone.trock)");

    // 기록이 고른 파일로 바뀌었으므로 다음에는 묻지 않는다.
    REQUIRE(bench.scene.PutSource("Stone.trock", "value=9\noutputs=extra\n"));
    REQUIRE(bench.reimport->Request(AssetReimportMode::Recorded));
    CHECK(bench.Value() == 9 && bench.modal->Count() == 0);

    REQUIRE(bench.scene.PutSource("Rock.trock", "value=4\noutputs=extra\n"));
    REQUIRE(bench.reimport->Request(AssetReimportMode::NewFile));
    CHECK(bench.modal->Count() == 1);
    REQUIRE(bench.Pick("Rock.trock"));
    CHECK(bench.Value() == 4 && bench.script.title.View() == "Reimport 'Rock'" &&
          bench.errors.count == 0);
}

// 주 원본의 파일과 그 파일이 있는지다. 다시 임포트하면 새 파일이고, 자기 기록이 없는 에셋은 빈
// 글이다. 놓은 뒤에는 NotReady다.
TEST(ShellAssetReimport_SourceFile) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ReimportBench bench(env, "shell-reimport-file-project", "shell-reimport-file-engine");
    REQUIRE(bench.ready);
    String file(env.allocator);
    bool exists = false;
    REQUIRE(bench.reimport->SourceFile(file, exists));
    CHECK(exists && file.View().EndsWith("/SourceArt/Rock.trock"));
    REQUIRE(bench.scene.PutSource("Stone.trock", "value=8\noutputs=extra\n"));
    REQUIRE(bench.reimport->Request(AssetReimportMode::NewFile));
    REQUIRE(bench.Pick("Stone.trock"));
    REQUIRE(bench.reimport->SourceFile(file, exists));
    CHECK(exists && file.View().EndsWith("/SourceArt/Stone.trock"));
    REQUIRE(bench.scene.RemoveSource("Stone.trock"));
    REQUIRE(bench.reimport->SourceFile(file, exists));
    CHECK(!exists && file.View().EndsWith("Stone.trock"));

    auto extra = bench.MakeReimport(bench.extra);
    REQUIRE(extra);
    exists = true;
    REQUIRE(extra.Value()->SourceFile(file, exists));
    CHECK(!exists && file.IsEmpty());

    bench.reimport->Release();
    CHECK(ErrorOf(bench.reimport->SourceFile(file, exists)) == ErrorCode::NotReady);
}

// 열린 편집·임포트 오류·대화상자 오류는 까닭을 창으로 알리고 값은 그대로다.
TEST(ShellAssetReimport_Failures) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ReimportBench bench(env, "shell-reimport-fail-project", "shell-reimport-fail-engine");
    REQUIRE(bench.ready);
    editor::TransactionHistory& history = bench.editing->Editing().History();
    auto open = history.Begin("Drag");
    REQUIRE(open);
    REQUIRE(bench.reimport->Request(AssetReimportMode::Recorded));
    CHECK(bench.errors.count == 1 && bench.errors.title.View() == "Reimport" &&
          bench.errors.message.View() ==
              "'Rock' could not be reimported: another edit is still in progress.");
    REQUIRE(history.Cancel(open.Value()));

    StringBuilder<64> text(env.allocator);
    REQUIRE(text.TryAppendFormat("value=9\noutputs=extra\nedit={}\n", FixedId(0xDEAD)));
    REQUIRE(bench.scene.PutSource("Rock.trock", text.View()));
    REQUIRE(bench.reimport->Request(AssetReimportMode::Recorded));
    CHECK(bench.errors.count == 2 &&
          bench.errors.message.View().StartsWith("'Rock' could not be reimported: NotFound"));

    bench.script.fail = ErrorCode::IoError;
    REQUIRE(bench.reimport->Request(AssetReimportMode::NewFile));
    REQUIRE(bench.Pick({}));
    CHECK(bench.errors.count == 3 &&
          bench.errors.message.View() == "'Rock' could not be reimported: IoError.");
    bench.modal->fail = ErrorCode::OutOfMemory;
    REQUIRE(bench.reimport->Request(AssetReimportMode::NewFile));
    CHECK(bench.errors.count == 4 && bench.reimport->CanReimport());
    CHECK(bench.Value() == 3 && !bench.Info(bench.rock).dirty && bench.list->Count() == 0 &&
          history.UndoCount() == 0);
}

// 임포터가 없으면 원본이 없어도 파일을 묻지 않고 까닭을 알린다(Docs/Design/BuildTargets 3.15절
// BD69).
TEST(ShellAssetReimport_MissingImporter) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ReimportBench bench(env, "shell-reimport-importer-project", "shell-reimport-importer-engine");
    REQUIRE(bench.ready);
    plugin_type_test::PluginTypeScene stones(env.allocator, "shell-reimport-importer-plugin",
                                             GeneratedType<TestImportOptions>::Id(),
                                             PluginTypeState::Disabled);
    REQUIRE(stones.ready);
    bench.Session().SetPlugins(stones.plugins, *stones.loader);
    bench.scene.token = AssetImporterRegistration{};
    REQUIRE(bench.scene.RemoveSource("Rock.trock"));
    int done = 0;
    REQUIRE(bench.reimport->Request(
        AssetReimportMode::Recorded,
        ShellAssetReimport::DoneCallback::CreateLambda([&done](bool reimported) noexcept {
            CHECK(!reimported);
            ++done;
        })));
    CHECK(done == 1 && bench.modal->Count() == 0 && bench.errors.count == 1 &&
          bench.errors.title.View() == "Reimport");
    CHECK(bench.errors.message.View() ==
          "'Rock' could not be reimported: it needs the Stones and Moss plugin, which this project "
          "turns off.");

    // 새 파일을 고르려 해도 같다.
    REQUIRE(bench.reimport->Request(AssetReimportMode::NewFile));
    CHECK(bench.modal->Count() == 0 && bench.errors.count == 2 && bench.reimport->CanReimport() &&
          bench.Value() == 3);
}

// 확장자를 알리지 않는 임포터의 에셋은 파일을 묻지 않는다: 새 파일을 청하면 까닭을 알리고, 원본이
// 없으면 재임포트가 없는 원본을 알린다(Docs/Design/BuildTargets 3.15절 BD69).
TEST(ShellAssetReimport_SourceNotPickable) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ReimportBench bench(env, "shell-reimport-bundle-project", "shell-reimport-bundle-engine");
    REQUIRE(bench.ready);
    AssetImporterInfo info = TestImporterInfo();
    info.extensions = {};
    TestImporter bundle(info);
    bench.scene.token = AssetImporterRegistration{};
    auto token = bench.scene.importers.Register(bundle);
    REQUIRE(token);
    REQUIRE(bench.reimport->Request(AssetReimportMode::NewFile));
    CHECK(bench.modal->Count() == 0 && bench.errors.count == 1);
    CHECK(bench.errors.message.View() ==
          "'Rock' could not be reimported: its importer (TestImporter) reads a set of files "
          "written by a tool, not one chosen file.");

    REQUIRE(bench.scene.RemoveSource("Rock.trock"));
    REQUIRE(bench.reimport->Request(AssetReimportMode::Recorded));
    CHECK(bench.modal->Count() == 0 && bench.errors.count == 2 && bundle.calls == 0 &&
          bench.errors.message.View().Contains("MissingSource") && bench.Value() == 3);

    // 원본이 있으면 기록된 원본으로 고친다.
    REQUIRE(bench.scene.PutSource("Rock.trock", "value=7\noutputs=extra\n"));
    REQUIRE(bench.reimport->Request(AssetReimportMode::Recorded));
    CHECK(bench.Value() == 7 && bench.errors.count == 2 && bundle.calls == 1);
}

// 다른 에셋의 추가 출력, 임포트하지 않은 에셋, 쓸 수 없는 에셋은 꺼져 있다. 파일을 고르는 동안 쓸
// 수 없게 되면 고른 뒤 알린다. 놓은 뒤에는 요청이 NotReady이고 떠 있던 물음의 결과를 버린다.
TEST(ShellAssetReimport_Availability) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ReimportBench bench(env, "shell-reimport-state-project", "shell-reimport-state-engine");
    REQUIRE(bench.ready);
    REQUIRE(bench.editing->Open(bench.extra));
    auto extra = bench.MakeReimport(bench.extra);
    REQUIRE(extra);
    CHECK(!extra.Value()->CanReimport() &&
          ErrorOf(extra.Value()->Request(AssetReimportMode::Recorded)) ==
              ErrorCode::InvalidArgument);

    const AssetId made = FixedId(0x5EE);
    auto path = ParseLogicalPath(env.allocator, "/Game/Made");
    REQUIRE(path);
    REQUIRE(bench.Session().Packages().Create(path.Value(), IdOf<TestAsset>(), made));
    REQUIRE(bench.editing->Open(made));
    auto unrecorded = bench.MakeReimport(made);
    REQUIRE(unrecorded);
    CHECK(!unrecorded.Value()->CanReimport());

    REQUIRE(bench.reimport->Request(AssetReimportMode::NewFile));
    REQUIRE(bench.Session().Packages().MarkWriteProtected(bench.rock));
    REQUIRE(bench.Pick("Rock.trock"));
    CHECK(bench.errors.count == 1 && bench.Value() == 3 && !bench.reimport->CanReimport() &&
          ErrorOf(bench.reimport->Request(AssetReimportMode::Recorded)) ==
              ErrorCode::InvalidArgument);
}

// 기록 없는 에셋은 그 타입을 채우는 임포터가 있을 때만 켜지고, 어느 방식으로 청해도 넣을 파일을
// 묻는다. 넣기는 실행 취소 하나이고, 되돌리면 다시 처음 넣기다.
TEST(ShellAssetReimport_FirstImport) {
    AssetEnv env;
    REQUIRE(env.Ready());
    AssetImporterInfo info = TestImporterInfo();
    info.id = PlainImporterId;
    info.name = "Filler";
    info.extensions = {};
    info.fillsExistingAsset = true;
    TestImporter filler(info);
    ReimportBench bench(env, "shell-reimport-first-project", "shell-reimport-first-engine");
    REQUIRE(bench.ready);
    const AssetId plain = FixedId(0x5EE);
    {
        auto path = ParseLogicalPath(env.allocator, "/Game/Plain");
        auto scope = bench.Session().BeginWrite();
        REQUIRE(path && scope);
        EditorPackageSet& packages = bench.Session().Packages();
        REQUIRE(packages.Create(path.Value(), IdOf<TestAsset>(), plain) &&
                packages.Save(plain, scope.Value().Lock(), EditorSaveOptions{}));
    }

    REQUIRE(bench.editing->Open(plain));
    auto made = bench.MakeReimport(plain);
    REQUIRE(made);
    ShellAssetReimport& reimport = *made.Value();
    reimport.SetElement(SharedPtr<ui::Element>(bench.root));
    reimport.SetPresenter(bench.script.Presenter());
    CHECK(!reimport.CanReimport());
    auto token = bench.scene.importers.Register(filler);
    REQUIRE(token);
    CHECK(reimport.CanReimport());

    const int32 before = bench.scene.ValueOf(plain);
    REQUIRE(reimport.Request(AssetReimportMode::Recorded));
    REQUIRE(bench.Pick({}));
    CHECK(bench.script.shown == 1 && bench.script.title.View() == "Import 'Plain'" &&
          filler.calls == 0 && bench.errors.count == 0 && bench.scene.ValueOf(plain) == before);
    bench.script.fail = ErrorCode::IoError;
    REQUIRE(reimport.Request(AssetReimportMode::NewFile));
    REQUIRE(bench.Pick({}));
    CHECK(bench.errors.count == 1 && bench.errors.title.View() == "Import" &&
          bench.errors.message.View() == "'Plain' could not be imported: IoError.");
    bench.script.fail = ErrorCode::None;

    REQUIRE(bench.scene.PutSource("Plain.trock", "value=12\n"));
    REQUIRE(reimport.Request(AssetReimportMode::Recorded));
    REQUIRE(bench.Pick("Plain.trock"));
    editor::TransactionHistory& history = bench.editing->Editing().History();
    CHECK(filler.calls == 1 && bench.scene.ValueOf(plain) == 12 && history.UndoCount() == 1);
    REQUIRE(bench.list->Count() == 1);
    CHECK(NoticeText(*bench.list, 0) ==
          "Successfully Imported: Plain (TestAsset) from file (Plain.trock)");

    // 이제 기록이 있어 묻지 않는다.
    REQUIRE(bench.scene.PutSource("Plain.trock", "value=13\n"));
    REQUIRE(reimport.Request(AssetReimportMode::Recorded));
    CHECK(bench.modal->Count() == 0 && bench.scene.ValueOf(plain) == 13);
    REQUIRE(bench.list->Count() == 2);
    CHECK(NoticeText(*bench.list, 1) ==
          "Successfully Reimported: Plain (TestAsset) from file (Plain.trock)");

    REQUIRE(history.Undo());
    REQUIRE(history.Undo());
    CHECK(bench.scene.ValueOf(plain) == before && reimport.CanReimport());
    REQUIRE(reimport.Request(AssetReimportMode::Recorded));
    CHECK(bench.modal->Count() == 1);
    REQUIRE(bench.Pick({}));
    CHECK(bench.script.title.View() == "Import 'Plain'");
}

// 편집기가 원본·옵션·임포터를 정해 바로 넣는다(Docs/Design/Font 17.6절): 묻지 않고, 채우는 임포터가
// 없는 타입에도 처음 넣는다. 기록이 생긴 뒤에는 원본 없이 다시 한다.
TEST(ShellAssetReimport_Import) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ReimportBench bench(env, "shell-reimport-import-project", "shell-reimport-import-engine");
    REQUIRE(bench.ready);
    const AssetId plain = FixedId(0x5EE);
    {
        auto path = ParseLogicalPath(env.allocator, "/Game/Plain");
        auto scope = bench.Session().BeginWrite();
        REQUIRE(path && scope);
        EditorPackageSet& packages = bench.Session().Packages();
        REQUIRE(packages.Create(path.Value(), IdOf<TestAsset>(), plain) &&
                packages.Save(plain, scope.Value().Lock(), EditorSaveOptions{}));
    }

    REQUIRE(bench.editing->Open(plain));
    auto made = bench.MakeReimport(plain);
    REQUIRE(made);
    ShellAssetReimport& reimport = *made.Value();
    reimport.SetElement(SharedPtr<ui::Element>(bench.root));
    REQUIRE(bench.scene.PutSource("Plain.trock", "value=4\n"));
    const String source = bench.scene.SourcePath("Plain.trock");
    int ended = 0;
    int reimported = 0;
    const auto done = [&]() noexcept {
        return editor::AssetWindowReimport::DoneCallback::CreateLambda(
            [&ended, &reimported](bool changed) noexcept {
                ++ended;
                reimported += changed ? 1 : 0;
            });
    };

    // 기록이 없으면 원본과 임포터를 모두 정해야 한다.
    CHECK(!reimport.CanReimport());
    CHECK(ErrorOf(reimport.Import({.source = source.View()}, done())) ==
          ErrorCode::InvalidArgument);
    CHECK(ErrorOf(reimport.Import({.change = {.importer = "TestImporter"}}, done())) ==
          ErrorCode::InvalidArgument);
    CHECK(ended == 0);

    reflection_text::TextAssignment scale;
    scale.path = "scale";
    scale.value = "3";
    editor::AssetWindowImport import{.source = source.View(),
                                     .options =
                                         Span<const reflection_text::TextAssignment>(&scale, 1),
                                     .change = {.importer = "TestImporter", .title = "Set Up"}};
    REQUIRE(reimport.Import(import, done()));
    editor::TransactionHistory& history = bench.editing->Editing().History();
    CHECK(ended == 1 && reimported == 1 && bench.scene.ValueOf(plain) == 12 &&
          bench.modal->Count() == 0 && bench.errors.count == 0 &&
          history.NextUndoTitle() == "Set Up");
    REQUIRE(bench.list->Count() == 1);
    CHECK(NoticeText(*bench.list, 0) ==
          "Successfully Imported: Plain (TestAsset) from file (Plain.trock)");

    // 기록한 옵션이 남는다.
    REQUIRE(bench.scene.PutSource("Plain.trock", "value=5\n"));
    REQUIRE(reimport.Import({}, done()));
    CHECK(ended == 2 && reimported == 2 && bench.scene.ValueOf(plain) == 15);

    // 시작한 뒤의 실패는 창으로 알린다.
    REQUIRE(reimport.Import({.change = {.importer = "NoSuchImporter"}}, done()));
    CHECK(ended == 3 && reimported == 2 && bench.errors.count == 1 &&
          bench.errors.title.View() == "Reimport" && bench.scene.ValueOf(plain) == 15);
    reimport.Release();
    CHECK(ErrorOf(reimport.Import({}, done())) == ErrorCode::NotReady && ended == 3);
}

// 끝 알림은 시작한 재임포트마다 한 번이다: 고쳤으면 참, 실패·취소·대화상자 오류면 거짓이고, 그
// 안에서 다시 청할 수 있다. 시작하지 못했거나 놓았으면 부르지 않는다.
TEST(ShellAssetReimport_Done) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ReimportBench bench(env, "shell-reimport-done-project", "shell-reimport-done-engine");
    REQUIRE(bench.ready);
    int succeeded = 0;
    int failed = 0;
    const auto count = [&]() noexcept {
        return ShellAssetReimport::DoneCallback::CreateLambda(
            [&succeeded, &failed](bool reimported) noexcept {
                ++(reimported ? succeeded : failed);
            });
    };
    REQUIRE(bench.scene.PutSource("Rock.trock", "value=5\noutputs=extra\n"));
    REQUIRE(bench.reimport->Request(AssetReimportMode::Recorded, count()));
    CHECK(succeeded == 1 && failed == 0 && bench.Value() == 5);

    REQUIRE(bench.reimport->Request(AssetReimportMode::NewFile, count()));
    CHECK(succeeded == 1 && failed == 0);
    CHECK(ErrorOf(bench.reimport->Request(AssetReimportMode::Recorded, count())) ==
          ErrorCode::Busy);
    REQUIRE(bench.Pick({}));
    CHECK(succeeded == 1 && failed == 1);
    REQUIRE(bench.reimport->Request(AssetReimportMode::NewFile, count()));
    REQUIRE(bench.Pick("Rock.trock"));
    CHECK(succeeded == 2 && failed == 1);

    bench.script.fail = ErrorCode::IoError;
    REQUIRE(bench.reimport->Request(AssetReimportMode::NewFile, count()));
    REQUIRE(bench.Pick({}));
    bench.script.fail = ErrorCode::None;
    bench.modal->fail = ErrorCode::OutOfMemory;
    REQUIRE(bench.reimport->Request(AssetReimportMode::NewFile, count()));
    bench.modal->fail = ErrorCode::None;
    CHECK(succeeded == 2 && failed == 3);

    editor::TransactionHistory& history = bench.editing->Editing().History();
    auto open = history.Begin("Drag");
    REQUIRE(open);
    REQUIRE(bench.reimport->Request(AssetReimportMode::Recorded, count()));
    CHECK(succeeded == 2 && failed == 4);
    REQUIRE(history.Cancel(open.Value()));

    // 끝 알림 안에서는 앞 재임포트가 끝나 있다.
    ShellAssetReimport* reimport = bench.reimport.Get();
    REQUIRE(reimport->Request(
        AssetReimportMode::Recorded,
        ShellAssetReimport::DoneCallback::CreateLambda([reimport, &count](bool) noexcept {
            CHECK(reimport->Request(AssetReimportMode::Recorded, count()));
        })));
    CHECK(succeeded == 3 && failed == 4);

    REQUIRE(reimport->Request(AssetReimportMode::NewFile, count()));
    reimport->Release();
    REQUIRE(bench.Pick("Rock.trock"));
    CHECK(succeeded == 3 && failed == 4);
}

// 끝 알림 안에서 놓거나 부수어도 된다(바로 끝나는 것과 파일을 물은 뒤 모두).
TEST(ShellAssetReimport_DoneReleases) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ReimportBench bench(env, "shell-reimport-free-project", "shell-reimport-free-engine");
    REQUIRE(bench.ready);
    REQUIRE(bench.scene.PutSource("Rock.trock", "value=5\noutputs=extra\n"));
    int calls = 0;
    for (const AssetReimportMode mode : {AssetReimportMode::Recorded, AssetReimportMode::NewFile}) {
        for (const bool destroy : {false, true}) {
            auto made = bench.MakeReimport(bench.rock);
            REQUIRE(made);
            UniquePtr<ShellAssetReimport> reimport = Move(made.Value());
            reimport->SetElement(SharedPtr<ui::Element>(bench.root));
            reimport->SetPresenter(bench.script.Presenter());
            REQUIRE(reimport->Request(mode, ShellAssetReimport::DoneCallback::CreateLambda(
                                                [&reimport, &calls, destroy](bool done) noexcept {
                                                    calls += done ? 1 : 0;
                                                    if (destroy) {
                                                        reimport.Reset();
                                                    } else {
                                                        reimport->Release();
                                                    }
                                                })));
            if (mode == AssetReimportMode::NewFile) {
                REQUIRE(bench.Pick("Rock.trock"));
            }

            CHECK(destroy ? !reimport : !reimport->CanReimport());
        }
    }

    CHECK(calls == 4 && bench.errors.count == 0 && bench.Value() == 5);
}

TEST(ShellAssetReimport_Release) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ReimportBench bench(env, "shell-reimport-end-project", "shell-reimport-end-engine");
    REQUIRE(bench.ready);
    REQUIRE(bench.scene.PutSource("Rock.trock", "value=5\noutputs=extra\n"));
    REQUIRE(bench.reimport->Request(AssetReimportMode::NewFile));

    // 대화상자가 떠 있는 동안 창이 닫힌 경우다.
    ShellAssetReimport* reimport = bench.reimport.Get();
    bench.script.whileOpen =
        Delegate<void()>::CreateLambda([reimport]() noexcept { reimport->Release(); });
    REQUIRE(bench.Pick("Rock.trock"));
    CHECK(bench.script.shown == 1 && bench.Value() == 3 && bench.errors.count == 0 &&
          bench.list->Count() == 0);
    CHECK(!reimport->CanReimport() &&
          ErrorOf(reimport->Request(AssetReimportMode::Recorded)) == ErrorCode::NotReady);
}

} // namespace shell_asset_reimport_tests_file

#endif

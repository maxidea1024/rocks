#include "../../EditorBackend/Tests/EditorAssetImportTestSupport.h"
#include "ImportDialogTestSupport.h"

#include <Base/Compiler.h>
#include <AssetDatabase/AssetImporter.h>
#include <EditorFramework/Import/ImportFileDialog.h>
#include <Localization/Loc.h>
#include <Platform/File.h>
#include <TestSupport/Test.h>
#include <UiCore/Element.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Layout/Overlay.h>

// 임포트 파일 열기 대화상자 시험이다(Docs/Design/RocksStrata 23.5절 세부 3, Docs/Design/MeshEditor
// 10.13절 6): "All Import Files" 다음 출력 타입마다 필터 하나(같은 출력 타입은 확장자를 합침,
// 확장자 없는 임포터는 뺌), 타입으로 좁히면 그 하나뿐, 타입을 풀지 못하면 임포터 이름, 표가 없으면
// 필터 없음. 요청은 하나씩이고 결과는 범위를 닫은 뒤 온다. 처음 폴더는 있는 폴더일 때만 쓰고 없으면
// 마지막에 고른 폴더다.
#if ROCKS_WITH_EDITOR_DATA

using namespace rocks;

namespace import_file_dialog_tests_file {

using namespace rocks::asset_test;
using namespace rocks::import_test;
using namespace rocks::import_dialog_test;
using editor::ImportFileDialog;

namespace {

// 확장자 없이 이름으로만 고르는 임포터 id다(필터에서 빠진다).
constexpr Guid QuietImporterId{0x494d50540001ull, 90};

AssetImporterInfo QuietImporterInfo() noexcept {
    AssetImporterInfo info = TestImporterInfo();
    info.id = QuietImporterId;
    info.name = "QuietImporter";
    info.extensions = {};
    return info;
}

template <usize Count>
bool HasExtensions(const desktop_dialogs::FileDialogFilter& filter,
                   const StringView (&expected)[Count]) noexcept {
    if (filter.extensions.Size() != Count) {
        return false;
    }

    usize at = 0;
    for (const StringView extension : expected) {
        if (filter.extensions[at++] != extension) {
            return false;
        }
    }

    return true;
}

} // namespace

TEST(ImportFileDialog_Filters) {
    AssetEnv env;
    REQUIRE(env.Ready());
    // 글자를 푸는 요소다(트리 밖이라 원문 문맥).
    ui::Element textOwner(env.allocator);
    AssetImporterTable table(env.allocator, env.types);
    TestImporter rock(TestImporterInfo());
    TestImporter quiet(QuietImporterInfo());
    TestImporter cube(CubeImporterInfo());
    auto rockToken = table.Register(rock);
    auto quietToken = table.Register(quiet);
    auto cubeToken = table.Register(cube);
    REQUIRE(rockToken && quietToken && cubeToken);

    // 같은 출력 타입(TestAsset)의 둘은 한 필터로 합치고, 확장자 없는 임포터는 뺀다.
    ImportFileDialog dialog(env.allocator, &table, &env.types);
    REQUIRE(dialog.BuildFilters(textOwner));
    const auto filters = dialog.Filters();
    REQUIRE(filters.Size() == 2);
    CHECK(filters[0].name == "All Import Files" && HasExtensions(filters[0], {"trock", "tcube"}));
    CHECK(HasExtensions(filters[1], {"trock", "tcube"}));
    CHECK(!filters[1].name.IsEmpty() && filters[1].name != "TestImporter");

    // 다시 만들어도 같다(재료를 비우고 채운다).
    REQUIRE(dialog.BuildFilters(textOwner));
    CHECK(dialog.Filters().Size() == 2);

    // 타입으로 좁히면 그 타입의 필터 하나뿐이고, 맞는 임포터가 없으면 필터가 없다.
    REQUIRE(dialog.BuildFilters(textOwner, TestImporterInfo().outputType));
    REQUIRE(dialog.Filters().Size() == 1);
    CHECK(HasExtensions(dialog.Filters()[0], {"trock", "tcube"}));
    // 읽을 수 있는 확장자는 타입으로 좁혔을 때만 보이고, 이미 있는 것은 더하지 않는다.
    AssetImporterInfo readerInfo = QuietImporterInfo();
    readerInfo.id = Guid{0x494d50540001ull, 91};
    readerInfo.name = "ReaderImporter";
    constexpr StringView Readable[] = {"tcube", "tmask"};
    readerInfo.readableExtensions = Readable;
    TestImporter reader(readerInfo);
    auto readerToken = table.Register(reader);
    REQUIRE(readerToken);
    REQUIRE(dialog.BuildFilters(textOwner, readerInfo.outputType));
    REQUIRE(dialog.Filters().Size() == 1);
    CHECK(HasExtensions(dialog.Filters()[0], {"trock", "tcube", "tmask"}));
    REQUIRE(dialog.BuildFilters(textOwner));
    REQUIRE(dialog.Filters().Size() == 2);
    CHECK(HasExtensions(dialog.Filters()[0], {"trock", "tcube"}));
    readerToken.Value().Release();
    REQUIRE(dialog.BuildFilters(textOwner, TypeId{0x77, 0x1}));
    CHECK(dialog.Filters().IsEmpty());

    // 타입 등록부가 없으면 임포터 이름이다(Warning).
    ImportFileDialog unnamed(env.allocator, &table, nullptr);
    REQUIRE(unnamed.BuildFilters(textOwner));
    REQUIRE(unnamed.Filters().Size() == 2);
    CHECK(unnamed.Filters()[1].name == "TestImporter");

    // 임포터 표가 없으면 필터가 없다(모든 파일).
    ImportFileDialog empty(env.allocator, nullptr, &env.types);
    REQUIRE(empty.BuildFilters(textOwner));
    CHECK(empty.Filters().IsEmpty());
}

TEST(ImportFileDialog_Requests) {
    AssetEnv env;
    REQUIRE(env.Ready());
    auto root = SharedPtr<ui::Overlay>::TryMake(env.allocator, env.allocator);
    auto modal = SharedPtr<QueuedSystemModal>::TryMake(env.allocator, env.allocator);
    auto dialog =
        SharedPtr<ImportFileDialog>::TryMake(env.allocator, env.allocator, nullptr, nullptr);
    REQUIRE(root && modal && dialog);
    ui::Application app(env.allocator);
    app.SetRoot(root.Value());
    app.BeginFrame();
    const auto open = [&](StringView directory = {}, bool multiple = false) noexcept {
        return ImportFileDialog::Open(
            dialog.Value(), *root.Value(),
            {.title = Invariant("Pick"), .directory = directory, .multiple = multiple});
    };
    const auto errorOf = [](const Result<void>& result) noexcept {
        return result ? ErrorCode::None : result.Error();
    };

    // 제목이 없거나 창이 시스템 모달을 주지 않으면 요청이 남지 않는다.
    CHECK(errorOf(ImportFileDialog::Open(dialog.Value(), *root.Value(), {})) ==
          ErrorCode::InvalidArgument);
    CHECK(errorOf(open()) == ErrorCode::Unsupported && !dialog.Value()->IsPending());
    REQUIRE(app.SetSystemModalService(SharedPtr<ui::SystemModalService>(modal.Value())));
    modal.Value()->fail = ErrorCode::OutOfMemory;
    CHECK(errorOf(open()) == ErrorCode::OutOfMemory && !dialog.Value()->IsPending());
    modal.Value()->fail = ErrorCode::None;

    ScriptedFileDialog script(env.allocator);
    dialog.Value()->SetPresenter(script.Presenter());
    struct Picked {
        int calls = 0;
        bool chosen = false;
        ErrorCode error = ErrorCode::None;
        usize files = 0;
    } picked;
    Picked* log = &picked;
    dialog.Value()->SetOnPicked(ImportFileDialog::PickedCallback::CreateLambda(
        [log](const Result<bool>& chosen, Span<const String> files) noexcept {
            ++log->calls;
            log->chosen = chosen && chosen.Value();
            log->error = chosen ? ErrorCode::None : chosen.Error();
            log->files = files.Size();
        }));

    // 열리기 전 두 번째 요청은 Busy이고, 결과는 돌린 뒤 한 번 온다.
    REQUIRE(open("C:/NoSuchFolder/Rocks", true));
    CHECK(dialog.Value()->IsPending() && errorOf(open()) == ErrorCode::Busy && picked.calls == 0);
    modal.Value()->RunAll();
    CHECK(picked.calls == 1 && !picked.chosen && picked.error == ErrorCode::None &&
          !dialog.Value()->IsPending());
    CHECK(script.title.View() == "Pick" && script.multiple && script.directory.IsEmpty() &&
          dialog.Value()->LastDirectory().IsEmpty());

    // 고른 폴더를 기억해 폴더를 주지 않거나 없는 폴더를 주면 쓴다.
    asset_database_test::TempProject folder("import-file-dialog");
    asset_database_test::TempProject given("import-file-dialog-given");
    REQUIRE(folder.made && given.made);
    REQUIRE(script.pick.TryAssign(folder.Root()) && script.pick.TryAppend("/Rock.trock"));
    REQUIRE(open());
    modal.Value()->RunAll();
    CHECK(picked.calls == 2 && picked.chosen && picked.files == 1 && !script.multiple &&
          dialog.Value()->LastDirectory() == folder.Root());
    REQUIRE(open("C:/NoSuchFolder/Rocks"));
    modal.Value()->RunAll();
    CHECK(script.directory.View() == folder.Root());

    // 있는 폴더를 주면 기억한 폴더보다 앞선다.
    script.pick = String(env.allocator);
    REQUIRE(open(given.Root()));
    modal.Value()->RunAll();
    CHECK(script.directory.View() == given.Root() &&
          dialog.Value()->LastDirectory() == folder.Root());

    // 대화상자 오류는 그대로 넘어온다.
    script.fail = ErrorCode::IoError;
    REQUIRE(open());
    modal.Value()->RunAll();
    CHECK(picked.calls == 5 && picked.error == ErrorCode::IoError);

    // 확장자를 주면 임포터 표 대신 그 필터 하나다. 이름이 없으면 거절하고, 다음 요청에는 남지
    // 않는다.
    script.fail = ErrorCode::None;
    constexpr StringView Extensions[] = {"gltf", "glb"};
    CHECK(errorOf(ImportFileDialog::Open(dialog.Value(), *root.Value(),
                                         {.title = Invariant("Pick"), .extensions = Extensions})) ==
          ErrorCode::InvalidArgument);
    CHECK(!dialog.Value()->IsPending());
    REQUIRE(ImportFileDialog::Open(dialog.Value(), *root.Value(),
                                   {.title = Invariant("Pick"),
                                    .extensions = Extensions,
                                    .filterName = Invariant("Mesh Files")}));
    dialog.Value()->SetPresenter(ImportFileDialog::Presenter::CreateLambda(
        [&script](Allocator&, const desktop_dialogs::OpenFileDialogArgs& args,
                  Array<String>&) noexcept -> Result<bool> {
            ++script.shown;
            script.filters = args.filters.Size();
            CHECK(args.filters.Size() == 1 && args.filters[0].name == "Mesh Files" &&
                  HasExtensions(args.filters[0], {"gltf", "glb"}));
            return Result<bool>::Success(false);
        }));
    modal.Value()->RunAll();
    CHECK(picked.calls == 6 && script.shown == 6 && script.filters == 1);
    dialog.Value()->SetPresenter(script.Presenter());
    REQUIRE(open());
    modal.Value()->RunAll();
    CHECK(picked.calls == 7 && script.filters == 0);

    // 쥔 쪽이 놓으면 맡긴 task는 돌지 않는다.
    REQUIRE(open());
    dialog.Value().Reset();
    modal.Value()->RunAll();
    CHECK(picked.calls == 7 && script.shown == 7);
    app.Shutdown();
}

} // namespace import_file_dialog_tests_file

#endif

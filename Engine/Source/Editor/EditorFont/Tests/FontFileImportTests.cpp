#include "../../EditorFramework/Tests/ImportDialogTestSupport.h"
#include "../Private/FontFileImport.h"
#include "FontTestBench.h"

#include <Base/Compiler.h>
#include <EditorFramework/Shell/AssetKindRegistry.h>
#include <EditorFramework/Shell/NewAssetDialogs.h>
#include <EditorFramework/Shell/ShellPathDialogArgs.h>
#include <Object/NativeClass.h>
#include <TestSupport/Test.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Layout/Overlay.h>

// 조합 글꼴의 "파일 고르기"다(Docs/Design/Font 17.5절): 새 FontFace를 만들어 entry에 넣고 그 창을
// 연다. 짝 Font는 만들지 않는다. 그사이 entry가 바뀌었으면 에셋만 남는다.
#if ROCKS_WITH_EDITOR_DATA

namespace font_file_import_tests_file {

using namespace rocks;
using asset_test::AssetEnv;
using editor::FontFileImport;
using editor::TypefaceEntryRef;
using font_test::FontBench;

namespace {

// 경로 창의 물음을 적어 두고 시험이 답하게 하며, 오류 창의 수를 세는 대화상자다.
class CountedDialogs final : public editor::NewAssetDialogs {
public:
    explicit CountedDialogs(Allocator& allocator) noexcept : folder(allocator), name(allocator) {
    }

    Result<void> AskPath(const ui::Element&, const editor::ShellPathDialogArgs& args,
                         editor::PathDialogCallback&& done) noexcept override {
        ++asked;
        if (!folder.TryAssign(args.defaultFolder) || !name.TryAssign(args.defaultName)) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        if (fail != ErrorCode::None) {
            return Result<void>::Failure(fail);
        }

        answer = Move(done);
        return Result<void>::Success();
    }

    // 사용자가 path로 확인했다. 창처럼 콜백을 놓고 부른다.
    void Confirm(StringView path) noexcept {
        editor::PathDialogCallback done = Move(answer);
        (void)done.ExecuteIfBound(path);
    }

    Result<void> ShowError(const ui::Element&, Text&&) noexcept override {
        ++errors;
        return Result<void>::Success();
    }

    String folder;
    String name;
    editor::PathDialogCallback answer;
    ErrorCode fail = ErrorCode::None;
    int asked = 0;
    int errors = 0;
};

struct ImportBench {
    ImportBench(AssetEnv& env, const char* projectTag, const char* engineTag) noexcept
        : font(env, projectTag, engineTag), kinds(env.allocator, &env.types) {
        ImportBench* self = this;
        auto counted = SharedPtr<CountedDialogs>::TryMake(env.allocator, env.allocator);
        auto kind = kinds.Register(
            {.type = ObjectTypeIdOf<FontFace>(),
             .displayName = Text(Invariant("Font Face")),
             .open = Delegate<Result<void>(AssetId)>::CreateLambda([self](AssetId id) noexcept {
                 self->opened = id;
                 return Result<void>::Success();
             })});
        if (!font.ready || !counted || !kind) {
            return;
        }

        dialogs = counted.Value();
        kindToken = Move(kind.Value());
        auto made = SharedPtr<FontFileImport>::TryMake(
            env.allocator, env.allocator,
            editor::FontFileImportArgs{
                .assets = &font.faces.Session(),
                .font = font.asset,
                .kinds = &kinds,
                .dialogs = SharedPtr<editor::NewAssetDialogs>(dialogs),
                .assign =
                    Delegate<Result<void>(const TypefaceEntryRef&, ObjectHandle)>::CreateLambda(
                        [self](const TypefaceEntryRef& entry, ObjectHandle face) noexcept {
                            self->assigned = face;
                            self->entry = entry;
                            return self->refusal == ErrorCode::None
                                       ? Result<void>::Success()
                                       : Result<void>::Failure(self->refusal);
                        })});
        if (made) {
            import = Move(made.Value());
            ready = true;
        }
    }

    ~ImportBench() noexcept {
        if (import) {
            import->Release();
        }
    }

    FontBench font;
    editor::AssetKindRegistry kinds;
    editor::AssetKindToken kindToken;
    SharedPtr<CountedDialogs> dialogs;
    SharedPtr<FontFileImport> import;
    ObjectHandle assigned{};
    AssetId opened{};
    TypefaceEntryRef entry{};
    // None이 아니면 entry에 넣기가 이 오류로 실패한다.
    ErrorCode refusal = ErrorCode::None;
    bool ready = false;
};

// 물음을 여는 창까지 갖춘 장면이다. OS 대화상자는 script가 답한다.
struct RequestBench {
    RequestBench(AssetEnv& env, const char* projectTag, const char* engineTag) noexcept
        : at(env, projectTag, engineTag), app(env.allocator), script(env.allocator) {
        auto root = SharedPtr<ui::Overlay>::TryMake(env.allocator, env.allocator);
        auto queued =
            SharedPtr<import_dialog_test::QueuedSystemModal>::TryMake(env.allocator, env.allocator);
        if (!at.ready || !root || !queued) {
            return;
        }

        from = SharedPtr<ui::Element>(root.Value());
        modal = Move(queued.Value());
        app.SetRoot(from);
        app.BeginFrame();
        ready =
            static_cast<bool>(app.SetSystemModalService(SharedPtr<ui::SystemModalService>(modal)));
        at.import->SetPresenter(script.Presenter());
    }

    ~RequestBench() noexcept {
        app.SetRoot({});
        app.Shutdown();
    }

    ImportBench at;
    ui::Application app;
    import_dialog_test::ScriptedFileDialog script;
    SharedPtr<import_dialog_test::QueuedSystemModal> modal;
    SharedPtr<ui::Element> from;
    bool ready = false;
};

} // namespace

TEST(FontFileImport_CreatesAndAssigns) {
    AssetEnv env;
    ImportBench at(env, "font-file-import", "font-file-import-engine");
    REQUIRE(at.ready && at.import->CanRequest());
    REQUIRE(at.font.faces.Put(font_import_test::OpenTypePath, "Extra.otf"));
    const String file = at.font.faces.scene.SourcePath("Extra.otf");
    const usize undoCount = at.font.faces.editing.History().UndoCount();
    REQUIRE(at.import->ImportTo(file.View(), "/Game/Extra"));
    const AssetIndexEntry* const entry = at.font.faces.scene.scene.Entry("/Game/Extra");
    REQUIRE(entry != nullptr);
    CHECK(entry->type == ObjectTypeIdOf<FontFace>() && at.opened == entry->id);
    CHECK(at.font.faces.scene.scene.Entry("/Game/Extra_Font") == nullptr);
    const FontFace* const face =
        asset_test::Pointer<FontFace>(at.font.faces.Registry(), at.assigned);
    CHECK(face != nullptr && face->subFaceCount == 1 && !face->sourceData.IsEmpty());
    // 새 에셋은 다른 창의 실행 취소 기록을 건드리지 않는다.
    CHECK(at.font.faces.editing.History().UndoCount() == undoCount);
}

TEST(FontFileImport_ReportsFailures) {
    AssetEnv env;
    ImportBench at(env, "font-file-import-errors", "font-file-import-errors-engine");
    REQUIRE(at.ready && at.font.faces.Put(font_import_test::OpenTypePath, "Extra.otf"));
    const String file = at.font.faces.scene.SourcePath("Extra.otf");
    // 있는 에셋은 덮지 않는다.
    CHECK(!at.import->ImportTo(file.View(), "/Game/Title") && at.assigned.IsNull());
    // 글꼴이 아닌 파일이다.
    REQUIRE(at.font.faces.scene.PutSource("Broken.ttf", "not a font"));
    CHECK(
        !at.import->ImportTo(at.font.faces.scene.SourcePath("Broken.ttf").View(), "/Game/Broken"));
    CHECK(at.font.faces.scene.scene.Entry("/Game/Broken") == nullptr && at.assigned.IsNull());

    // 그사이 entry가 바뀌었으면 에셋만 남고, 그 창도 열지 않는다.
    CHECK(at.dialogs->errors == 0);
    at.refusal = ErrorCode::NotFound;
    CHECK(!at.import->ImportTo(file.View(), "/Game/Late"));
    CHECK(at.font.faces.scene.scene.Entry("/Game/Late") != nullptr && at.opened.IsNull());

    at.import->Release();
    CHECK(!at.import->CanRequest() && !at.import->ImportTo(file.View(), "/Game/After"));
    CHECK(at.font.faces.scene.scene.Entry("/Game/After") == nullptr);
}

// 단추에서 끝까지다: 파일을 고르고, 둘 곳을 묻고, 가져와 그때의 entry에 넣는다.
TEST(FontFileImport_AsksForFileAndPath) {
    AssetEnv env;
    RequestBench bench(env, "font-file-import-ask", "font-file-import-ask-engine");
    ImportBench& at = bench.at;
    REQUIRE(bench.ready && at.font.faces.Put(font_import_test::OpenTypePath, "Extra.otf"));
    const TypefaceEntryRef entry{.index = 7};

    // 파일 창을 취소하면 묻지 않고, 다시 청할 수 있다.
    at.import->Request(bench.from, entry);
    CHECK(!at.import->CanRequest() && bench.modal->Count() == 1);
    at.import->Request(bench.from, {});
    CHECK(bench.modal->Count() == 1);
    bench.modal->RunAll();
    CHECK(bench.script.shown == 1 && !bench.script.multiple && at.dialogs->asked == 0 &&
          at.dialogs->errors == 0 && at.import->CanRequest());

    // Font와 같은 폴더에 파일 이름으로 두자고 권한다. 둘 곳을 취소하면(답이 없으면) 그대로다.
    REQUIRE(bench.script.pick.TryAssign(at.font.faces.scene.SourcePath("Extra.otf").View()));
    at.import->Request(bench.from, entry);
    bench.modal->RunAll();
    CHECK(at.dialogs->asked == 1 && at.dialogs->folder.View() == "/Game" &&
          at.dialogs->name.View() == "Extra");
    CHECK(at.assigned.IsNull() && at.import->CanRequest());

    at.import->Request(bench.from, entry);
    bench.modal->RunAll();
    REQUIRE(at.dialogs->asked == 2);
    at.dialogs->Confirm("/Game/Picked");
    CHECK(at.font.faces.scene.scene.Entry("/Game/Picked") != nullptr && !at.assigned.IsNull() &&
          at.entry.index == 7 && at.dialogs->errors == 0);
}

// 물음의 실패는 오류 창으로 알린다. 놓은 뒤에 온 답은 버린다.
TEST(FontFileImport_ShowsRequestErrors) {
    AssetEnv env;
    RequestBench bench(env, "font-file-import-ask-errors", "font-file-import-ask-errors-engine");
    ImportBench& at = bench.at;
    REQUIRE(bench.ready && at.font.faces.Put(font_import_test::OpenTypePath, "Extra.otf"));
    REQUIRE(bench.script.pick.TryAssign(at.font.faces.scene.SourcePath("Extra.otf").View()));

    bench.modal->fail = ErrorCode::OutOfMemory;
    at.import->Request(bench.from, {});
    CHECK(at.dialogs->errors == 1 && at.import->CanRequest());
    bench.modal->fail = ErrorCode::None;

    bench.script.fail = ErrorCode::IoError;
    at.import->Request(bench.from, {});
    bench.modal->RunAll();
    CHECK(at.dialogs->errors == 2 && at.dialogs->asked == 0);
    bench.script.fail = ErrorCode::None;

    at.dialogs->fail = ErrorCode::Unsupported;
    at.import->Request(bench.from, {});
    bench.modal->RunAll();
    CHECK(at.dialogs->errors == 3 && at.dialogs->asked == 1);
    at.dialogs->fail = ErrorCode::None;

    // 이미 있는 이름, 그사이 바뀐 entry, 그 밖의 거절이다.
    const auto choose = [&](StringView path) noexcept {
        at.import->Request(bench.from, {});
        bench.modal->RunAll();
        at.dialogs->Confirm(path);
    };
    choose("/Game/Title");
    CHECK(at.dialogs->errors == 4 && at.assigned.IsNull());
    at.refusal = ErrorCode::NotFound;
    choose("/Game/Late");
    CHECK(at.dialogs->errors == 5);
    at.refusal = ErrorCode::PermissionDenied;
    choose("/Game/Denied");
    CHECK(at.dialogs->errors == 6 && at.opened.IsNull());

    at.import->Request(bench.from, {});
    bench.modal->RunAll();
    at.import->Release();
    at.dialogs->Confirm("/Game/After");
    CHECK(at.font.faces.scene.scene.Entry("/Game/After") == nullptr && at.dialogs->errors == 6);
}

} // namespace font_file_import_tests_file

#endif // ROCKS_WITH_EDITOR_DATA

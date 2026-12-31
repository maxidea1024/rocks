#include "../Private/FontFileImport.h"
#include "FontTestBench.h"

#include <Base/Compiler.h>
#include <EditorFramework/Shell/AssetKindRegistry.h>
#include <EditorFramework/Shell/NewAssetDialogs.h>
#include <Object/NativeClass.h>
#include <TestSupport/Test.h>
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

// 오류 창의 수를 세는 대화상자다.
class CountedDialogs final : public editor::NewAssetDialogs {
public:
    Result<void> AskPath(const ui::Element&, const editor::ShellPathDialogArgs&,
                         editor::PathDialogCallback&&) noexcept override {
        ++asked;
        return Result<void>::Success();
    }

    Result<void> ShowError(const ui::Element&, Text&&) noexcept override {
        ++errors;
        return Result<void>::Success();
    }

    int asked = 0;
    int errors = 0;
};

struct ImportBench {
    ImportBench(AssetEnv& env, const char* projectTag, const char* engineTag) noexcept
        : font(env, projectTag, engineTag), kinds(env.allocator, &env.types) {
        ImportBench* self = this;
        auto counted = SharedPtr<CountedDialogs>::TryMake(env.allocator);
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
                .assign = Delegate<bool(const TypefaceEntryRef&, ObjectHandle)>::CreateLambda(
                    [self](const TypefaceEntryRef&, ObjectHandle face) noexcept {
                        self->assigned = face;
                        return self->accepts;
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
    bool accepts = true;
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
    at.accepts = false;
    CHECK(!at.import->ImportTo(file.View(), "/Game/Late"));
    CHECK(at.font.faces.scene.scene.Entry("/Game/Late") != nullptr && at.opened.IsNull());

    at.import->Release();
    CHECK(!at.import->CanRequest() && !at.import->ImportTo(file.View(), "/Game/After"));
    CHECK(at.font.faces.scene.scene.Entry("/Game/After") == nullptr);
}

} // namespace font_file_import_tests_file

#endif // ROCKS_WITH_EDITOR_DATA

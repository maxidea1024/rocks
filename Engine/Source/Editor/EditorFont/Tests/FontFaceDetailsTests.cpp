#include "../Private/EditedFontFiles.h"
#include "../Private/FontFaceDetailsLayout.h"
#include "FontFaceTestBench.h"

#include <Base/Compiler.h>
#include <Inspector/InspectorLayoutBuilder.h>
#include <TestSupport/Test.h>
#include <UiFramework/Text/TextLabel.h>

// FontFace 세부의 위쪽 행이다(Docs/Design/Font 17.11절): 원본 파일과 face 목록, 비트맵뿐인 글꼴의
// 경고, 글꼴 파일이 달라졌을 때만 다시 짓기.
#if ROCKS_WITH_EDITOR_DATA

namespace font_face_details_tests_file {

using namespace rocks;
using asset_test::AssetEnv;
using editor::FontFaceDetailsLayout;
using editor::InspectorLayoutBuilder;
using font_face_test::FontFaceBench;
using font_face_test::ShowsText;

namespace {

struct DetailsBench {
    DetailsBench(AssetEnv& env, const char* projectTag, const char* engineTag, const char* fontPath,
                 StringView name) noexcept
        : bench(env, projectTag, engineTag), files(env.allocator), layout(env.allocator),
          rows(env.allocator) {
        auto made = SharedPtr<editor::InspectorRefreshSignal>::TryMake(env.allocator);
        ready = made && bench.ready && bench.OpenTitle(fontPath, name);
        if (!ready) {
            return;
        }

        signal = Move(made.Value());
        DetailsBench* self = this;
        signal->request = Delegate<void()>::CreateLambda([self]() noexcept { ++self->refreshes; });
        layout.Attach({.document = bench.document,
                       .face = bench.face,
                       .asset = bench.asset,
                       .packages = &bench.Packages(),
                       .files = &files});
    }

    // 세부 보기처럼 배치 함수를 부르고 행을 가져온다.
    bool Build() noexcept {
        const ObjectAccessContext access = bench.Packages().Access();
        auto type = bench.Registry().AcquireType(access, bench.face);
        if (!type) {
            return false;
        }

        const ObjectHandle targets[] = {bench.face};
        InspectorLayoutBuilder builder(bench.allocator, type.Value(), targets, bench.Registry(),
                                       access);
        editor::InspectorRowUi rowUi;
        rowUi.shaper = bench.shaper;
        rowUi.fontSize = 10.0f;
        builder.SetRowUi(rowUi);
        builder.SetRefreshSignal(WeakPtr<editor::InspectorRefreshSignal>(signal));
        const editor::InspectorInstanceLayout instance = layout.MakeLayout();
        rows.Clear();
        const bool built = static_cast<bool>(instance.customize.Execute(builder));
        hidesCount = builder.IsFieldHidden("subFaceCount");
        return built && builder.TakeCustoms(rows);
    }

    // 값 칸의 첫 레이블이 보이는 글이다.
    bool ValueShows(usize row, StringView expected) noexcept {
        auto made = rows[row].row.makeValue.Execute(bench.allocator);
        if (!made) {
            return false;
        }

        const auto* const label = ui::ElementCast<ui::TextLabel>(made.Value().Get());
        return label != nullptr && label->GetText() == expected;
    }

    FontFaceBench bench;
    editor::EditedFontFiles files;
    SharedPtr<editor::InspectorRefreshSignal> signal;
    FontFaceDetailsLayout layout;
    Array<InspectorLayoutBuilder::Custom> rows;
    int refreshes = 0;
    bool hidesCount = false;
    bool ready = false;
};

} // namespace

TEST(FontFaceDetails_ListsTheFaces) {
    AssetEnv env;
    DetailsBench at(env, "font-details-faces", "font-details-faces-engine",
                    font_import_test::CollectionPath, "Title.ttc");
    REQUIRE(at.ready && at.Build());
    // 원본 줄, 묶음, face 둘이다.
    REQUIRE(at.rows.Size() == 4);
    CHECK(at.rows[0].category.View() == "Font Face" && at.rows[0].tag.View() == "SourceFile");
    CHECK(at.rows[1].group && at.rows[1].tag.View() == "Faces");
    CHECK(at.rows[2].parent == 1 && at.rows[2].tag.View() == "Face0" &&
          at.rows[3].tag.View() == "Face1");
    CHECK(at.layout.FaceRowCount() == 2 && at.hidesCount);
    CHECK(ShowsText(at.rows[3].row.name, "Face 1"));

    auto file = at.files.Open(at.bench.Packages(), at.bench.asset, at.bench.Face()->sourceData);
    REQUIRE(file && file.Value()->faces.Size() == 2);
    CHECK(file.Value()->faces[1].family.View() == "Noto Naskh Arabic");
    // 수는 문화권의 자릿수 묶음으로 보인다.
    CHECK(file.Value()->faces[1].glyphCount == 1719);
    auto expected =
        TryFormat(env.allocator, "{} {} (1,719 glyphs)", file.Value()->faces[1].family.View(),
                  file.Value()->faces[1].style.View());
    REQUIRE(expected);
    CHECK(at.ValueShows(3, expected.Value().View()));

    // 재임포트 서비스가 없는 창에서는 원본을 모른다. 자료는 에셋에 있다.
    CHECK(ShowsText(at.layout.SourceText(), "Unknown"));
    auto value = at.rows[0].row.makeValue.Execute(env.allocator);
    CHECK(value && value.Value());
}

TEST(FontFaceDetails_WarnsAboutBitmapOnlyFonts) {
    AssetEnv env;
    DetailsBench at(env, "font-details-bitmap", "font-details-bitmap-engine",
                    font_import_test::EmojiPath, "Title.ttf");
    REQUIRE(at.ready && at.Build());
    REQUIRE(at.rows.Size() == 4 && at.layout.FaceRowCount() == 1);
    CHECK(at.rows[3].inPlace && at.rows[3].field.View() == "distanceField.enabled" &&
          ShowsText(at.rows[3].row.nameWarning,
                    "This font has only bitmap glyphs, so it cannot be drawn from distance "
                    "fields."));

    // 윤곽이 있는 글꼴로 바꾸면 경고가 없다.
    REQUIRE(at.bench.Reimport(font_import_test::RobotoPath, "Other.ttf"));
    at.layout.OnDocumentChanged();
    CHECK(at.refreshes == 1);
    REQUIRE(at.Build());
    CHECK(at.rows.Size() == 3);
}

// 다시 지으면 끌던 슬라이더가 끊기므로, 설정만 고친 편집은 다시 짓지 않는다.
TEST(FontFaceDetails_RebuildsOnlyForTheFile) {
    AssetEnv env;
    DetailsBench at(env, "font-details-refresh", "font-details-refresh-engine",
                    font_import_test::RobotoPath, "Title.ttf");
    REQUIRE(at.ready && at.Build());
    REQUIRE(at.bench.SetInteger("strikeHeightPercent", 40));
    at.layout.OnDocumentChanged();
    REQUIRE(at.bench.SetBool("distanceField.enabled", true));
    at.layout.OnDocumentChanged();
    CHECK(at.refreshes == 0);

    REQUIRE(at.bench.Reimport(font_import_test::CollectionPath, "Other.ttc"));
    at.layout.OnDocumentChanged();
    CHECK(at.refreshes == 1);
    REQUIRE(at.Build());
    CHECK(at.layout.FaceRowCount() == 2);
    at.layout.OnDocumentChanged();
    CHECK(at.refreshes == 1);

    REQUIRE(at.bench.Undo());
    at.layout.OnDocumentChanged();
    CHECK(at.refreshes == 2);

    // 놓은 뒤에는 문서를 보지 않고 행도 더하지 않는다.
    at.layout.Detach();
    at.layout.OnDocumentChanged();
    at.layout.Refresh();
    CHECK(at.refreshes == 2);
    REQUIRE(at.Build());
    CHECK(at.rows.IsEmpty());
}

} // namespace font_face_details_tests_file

#endif // ROCKS_WITH_EDITOR_DATA

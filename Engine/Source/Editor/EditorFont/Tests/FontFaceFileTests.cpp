#include "../Private/EditedFontFiles.h"
#include "../Private/FontFaceExport.h"
#include "../Private/FontFaceSource.h"
#include "FontFaceTestBench.h"

#include <Base/Compiler.h>
#include <EditorFramework/Shell/AssetWindowReimport.h>
#include <TestSupport/Test.h>

// 열린 FontFace의 글꼴 파일이다(Docs/Design/Font 17.9절 2·17.11절): 쥔 동안 다시 읽지 않는다, 같은
// 오류를 되풀이한다, 하위 face, 내보낸 파일의 이름과 내용.
#if ROCKS_WITH_EDITOR_DATA

namespace font_face_file_tests_file {

using namespace rocks;
using asset_test::AssetEnv;
using asset_test::SameBytes;
using editor::EditedFontFiles;
using editor::FontFaceExport;
using editor::FontFaceExportArgs;
using font_face_test::FontFaceBench;
using font_face_test::ReadBytes;

namespace {

// 원본 파일의 이름만 답하는 재임포트다.
class NamedSource final : public editor::AssetWindowReimport {
public:
    explicit NamedSource(StringView file) noexcept : file_(file) {
    }

    bool CanReimport() const noexcept override {
        return false;
    }

    bool IsBusy() const noexcept override {
        return false;
    }

    Result<void> Request(editor::AssetReimportMode, DoneCallback&&) noexcept override {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    Result<void> SourceFile(String& out, bool& exists) const noexcept override {
        exists = false;
        return out.TryAssign(file_);
    }

private:
    StringView file_;
};

BulkDataRef SourceOf(FontFaceBench& bench) noexcept {
    const auto source = editor::ReadFontFaceSource(*bench.document, bench.face);
    return source ? source.Value() : BulkDataRef{};
}

FontFaceExportArgs ExportArgs(FontFaceBench& bench, EditedFontFiles& files) noexcept {
    return {.document = bench.document,
            .face = bench.face,
            .asset = bench.asset,
            .packages = &bench.Packages(),
            .files = &files};
}

} // namespace

TEST(EditedFontFiles_ReadsOnceWhileHeld) {
    AssetEnv env;
    FontFaceBench bench(env, "font-files-held", "font-files-held-engine");
    REQUIRE(bench.ready && bench.OpenTitle(font_import_test::CollectionPath, "Title.ttc"));
    EditedFontFiles files(env.allocator);
    const BulkDataRef source = SourceOf(bench);
    REQUIRE(!source.IsEmpty());
    auto first = files.Open(bench.Packages(), bench.asset, source);
    REQUIRE(first);
    CHECK(first.Value()->kind == text::FontFileKind::TrueTypeCollection &&
          first.Value()->faces.Size() == 2 && first.Value()->faces[0].scalable);
    auto again = files.Open(bench.Packages(), bench.asset, source);
    CHECK(again && again.Value().Get() == first.Value().Get());

    // 설정만 고치면 같은 파일이다.
    REQUIRE(bench.SetInteger("strikeHeightPercent", 40));
    CHECK(SourceOf(bench).SameContent(source));

    // 다시 임포트하면 새 파일이고, 되돌리면 앞의 내용이다.
    REQUIRE(bench.Reimport(font_import_test::OpenTypePath, "Other.otf"));
    const BulkDataRef changed = SourceOf(bench);
    CHECK(!changed.SameContent(source));
    auto other = files.Open(bench.Packages(), bench.asset, changed);
    REQUIRE(other);
    CHECK(other.Value()->kind == text::FontFileKind::OpenType && other.Value()->faces.Size() == 1);
    REQUIRE(bench.Undo());
    CHECK(SourceOf(bench).SameContent(source));
    auto undone = files.Open(bench.Packages(), bench.asset, SourceOf(bench));
    CHECK(undone && undone.Value()->faces.Size() == 2);
}

TEST(EditedFontFiles_Errors) {
    AssetEnv env;
    FontFaceBench bench(env, "font-files-errors", "font-files-errors-engine");
    REQUIRE(bench.ready && bench.OpenTitle(font_import_test::RobotoPath, "Title.ttf"));
    EditedFontFiles files(env.allocator);
    const BulkDataRef source = SourceOf(bench);
    CHECK(files.Open(bench.Packages(), bench.asset, {}).Error() == ErrorCode::NotFound);
    CHECK(files.Open(bench.Packages(), AssetId{Guid{0x1714, 1}}, source).Error() ==
          ErrorCode::NotFound);
    // 열리지 않은 패키지의 오류는 기억하지 않는다.
    CHECK(files.Open(bench.Packages(), bench.asset, source));
}

// 고른 파일에 원본의 byte가 그대로 나간다. 저장하지 않은 재임포트도 나가고, 읽기 전용이어도 된다.
TEST(FontFaceExport_WritesTheFontFile) {
    AssetEnv env;
    FontFaceBench bench(env, "font-export", "font-export-engine");
    REQUIRE(bench.ready && bench.OpenTitle(font_import_test::RobotoPath, "Title.ttf"));
    EditedFontFiles files(env.allocator);
    FontFaceExport exporter(env.allocator, ExportArgs(bench, files));
    CHECK(exporter.CanExport());
    REQUIRE(bench.Packages().MarkReadOnly(bench.asset));
    CHECK(exporter.CanExport());

    const String path = bench.scene.SourcePath("Exported.ttf");
    REQUIRE(exporter.WriteTo(path.View()));
    Array<uint8> written(env.allocator);
    REQUIRE(ReadBytes(path.View(), written));
    CHECK(SameBytes(written.View(), bench.bytes.View()));

    // 있는 파일은 바꾼다.
    REQUIRE(bench.scene.PutSource("Exported.ttf", "old"));
    REQUIRE(exporter.WriteTo(path.View()));
    REQUIRE(ReadBytes(path.View(), written));
    CHECK(SameBytes(written.View(), bench.bytes.View()));

    CHECK(exporter.WriteTo("").Error() == ErrorCode::InvalidArgument);
    exporter.Release();
    CHECK(!exporter.CanExport() && exporter.WriteTo(path.View()).Error() == ErrorCode::NotReady &&
          exporter.SuggestedFileName().Error() == ErrorCode::NotReady);
}

TEST(FontFaceExport_UsesTheUnsavedReimport) {
    AssetEnv env;
    FontFaceBench bench(env, "font-export-reimport", "font-export-reimport-engine");
    REQUIRE(bench.ready && bench.OpenTitle(font_import_test::RobotoPath, "Title.ttf"));
    REQUIRE(bench.Reimport(font_import_test::OpenTypePath, "Other.otf"));
    EditedFontFiles files(env.allocator);
    FontFaceExport exporter(env.allocator, ExportArgs(bench, files));
    const auto name = exporter.SuggestedFileName();
    CHECK(name && name.Value().View() == "Title.otf");
    const String path = bench.scene.SourcePath("Exported.otf");
    REQUIRE(exporter.WriteTo(path.View()));
    Array<uint8> written(env.allocator);
    REQUIRE(ReadBytes(path.View(), written));
    // Reimport가 둔 새 파일의 내용이다.
    CHECK(SameBytes(written.View(), bench.bytes.View()));
}

// 확장자는 기록된 원본의 것이고, 글꼴의 확장자가 아니면 내용으로 정한다.
TEST(FontFaceExport_SuggestedName) {
    AssetEnv env;
    FontFaceBench bench(env, "font-export-name", "font-export-name-engine");
    REQUIRE(bench.ready && bench.OpenTitle(font_import_test::CollectionPath, "Title.ttc"));
    EditedFontFiles files(env.allocator);
    struct Case {
        StringView recorded;
        StringView expected;
    };
    const Case cases[] = {{"C:/Fonts/Many.OTC", "Title.otc"},
                          {"Fonts/Many.ttc", "Title.ttc"},
                          {"C:/Fonts/Many.bin", "Title.ttc"},
                          {"C:/Fonts/Many", "Title.ttc"},
                          {"", "Title.ttc"}};
    for (const Case& at : cases) {
        const NamedSource recorded(at.recorded);
        FontFaceExportArgs args = ExportArgs(bench, files);
        args.reimport = &recorded;
        const FontFaceExport exporter(env.allocator, args);
        const auto name = exporter.SuggestedFileName();
        CHECK(name && name.Value().View() == at.expected);
    }
}

} // namespace font_face_file_tests_file

#endif // ROCKS_WITH_EDITOR_DATA

#include "../Private/AssetImportInspect.h"
#include "AssetImportSequenceTestSupport.h"

#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Core/Memory/SystemAllocator.h>
#include <Localization/TextContext.h>
#include <TestSupport/NFailAllocator.h>

// 임포트 창이 쓰는 미리 보기 시험이다(Docs/Design/AssetSystem 7.1절 29 A2n): 무엇으로 가져올지,
// 고를 것과 처음 값, 고른 값이 임포트와 기록에 남는지, 오류, 등록 규칙.
using namespace rocks;
namespace asset_import_preview_tests_file {

using namespace rocks::import_sequence_test;
using asset_fixture::TestImportOptions;
using reflection_text::TextAssignment;

namespace {

AssetImporterInfo PreviewInfo(bool sequence) noexcept {
    AssetImporterInfo info = FrameInfo(sequence);
    info.optionsType = GeneratedType<TestImportOptions>::Id();
    info.previewsOptions = true;
    info.sequenceImporter = sequence ? StringView() : SequenceImporterName;
    return info;
}

// SourceArt/Seq/<name>에 text를 둔다.
bool PutText(SequenceScene& scene, StringView name, StringView text) noexcept {
    StringBuilder<64> path(scene.env.allocator);
    return path.TryAppendFormat("SourceArt/Seq/{}", name) &&
           scene.base.PutSource(path.View(), text);
}

} // namespace

// 확장자와 끝 번호를 뗀 줄기다.
TEST(AssetImportPreview_Stem) {
    using asset_database_detail::NumberedFileStem;
    CHECK(NumberedFileStem("Smoke_0012.vdb") == "Smoke_" &&
          NumberedFileStem("Smoke.vdb") == "Smoke" && NumberedFileStem("0012.vdb").IsEmpty() &&
          NumberedFileStem("v1.5.vdb") == "v1." && NumberedFileStem("Smoke12") == "Smoke" &&
          NumberedFileStem("a1b.vdb") == "a1b");
}

// 원본에서 온 글은 비었거나 UTF-8이 아니면 대신할 글이고, 길면 글자 경계에서 자른다.
TEST(AssetImportPreview_SourceText) {
    SystemAllocator allocator;
    SourceTextContextProvider source;
    const Text fallback = Text::FromValue("-");
    const auto shown = [&](StringView value) noexcept {
        auto resolved = ResolveText(ImportSourceText(value, fallback), source.Acquire());
        CHECK(resolved);
        return resolved ? Move(resolved.Value().value) : String(allocator);
    };
    CHECK(shown("Roboto {0}").View() == "Roboto {0}" && shown({}).View() == "-" &&
          shown("bad\xff").View() == "-");

    constexpr usize MaxBytes = 512;
    String ascii(allocator);
    String korean(allocator);
    for (usize at = 0; at < MaxBytes; ++at) {
        REQUIRE(ascii.TryAppend("a") && korean.TryAppend("한"));
    }

    CHECK(shown(ascii.View()).View() == ascii.View());
    REQUIRE(ascii.TryAppend("b"));
    CHECK(shown(ascii.View()).View() == ascii.View().SliceBytes(0, MaxBytes));
    // 세 byte 글자는 170개(510 byte)까지 들어간다.
    CHECK(shown(korean.View()).View() == korean.View().SliceBytes(0, MaxBytes - 2));
}

// 파일 하나·여럿·없는 짝마다 임포터와 이어지는 파일들이다. FindImporter는 같은 답이다.
TEST(AssetImportPreview_Importers) {
    AssetEnv env;
    REQUIRE(env.Ready());
    Sources sources(env.allocator);
    REQUIRE(MakeSources(env, sources));
    SequenceScene scene(env, sources, "preview-importers", PreviewInfo(false), PreviewInfo(true));
    REQUIRE(scene.ready && scene.Put("a1.tframe", 1) && scene.Put("a2.tframe", 2) &&
            scene.Put("b.tframe", 3));
    AssetService service(env.allocator, scene.base.layout, scene.base.Config(env));
    REQUIRE(service.Initialize());
    AssetImportPreview preview(env.allocator);

    const String many = scene.Path("a2.tframe");
    REQUIRE(service.PreviewImport(many.View(), preview));
    CHECK(preview.importer == &scene.sequence && preview.single == &scene.single &&
          preview.sequence == &scene.sequence && preview.numberedStem == "a");
    REQUIRE(preview.numberedFiles.Size() == 2);
    CHECK(preview.numberedFiles[0].number == 1 && preview.numberedFiles[1].number == 2 &&
          preview.numberedFiles[1].path.View() == many.View());
    CHECK(service.FindImporter(many.View()) == &scene.sequence);

    const String one = scene.Path("b.tframe");
    REQUIRE(service.PreviewImport(one.View(), preview));
    CHECK(preview.importer == &scene.single && preview.single == &scene.single &&
          preview.sequence == &scene.sequence && preview.numberedFiles.Size() == 1 &&
          preview.numberedStem == "b");
    CHECK(service.FindImporter(one.View()) == &scene.single);

    // 모르는 확장자면 앞의 답도 비운다.
    CHECK(service.PreviewImport("C:/Nowhere/a.unknown", preview).Error() == ErrorCode::NotFound);
    CHECK(preview.importer == nullptr && preview.sequence == nullptr &&
          preview.numberedFiles.IsEmpty());

    // 폴더를 읽지 못하면 확장자의 임포터만 안다.
    REQUIRE(service.PreviewImport("C:/Nowhere/a1.tframe", preview));
    CHECK(preview.importer == &scene.single && preview.single == nullptr &&
          preview.sequence == nullptr);
    CHECK(scene.single.previews == 0 && scene.sequence.previews == 0);

    // 짝이 표에 없거나 옵션이 다르면 짝이 없다.
    scene.sequenceToken.Release();
    REQUIRE(service.PreviewImport(one.View(), preview));
    CHECK(preview.importer == &scene.single && preview.single == nullptr &&
          preview.sequence == nullptr);
    scene.sequence.info_.optionsType = TypeId{};
    scene.sequence.info_.previewsOptions = false;
    auto again = scene.base.importers.Register(scene.sequence);
    REQUIRE(again);
    REQUIRE(service.PreviewImport(many.View(), preview));
    CHECK(preview.importer == &scene.sequence && preview.single == nullptr &&
          preview.sequence == nullptr && preview.numberedFiles.Size() == 2);
    again.Value().Release();
}

// 고를 것과 처음 값이다. 고른 값은 임포트에 들어가 기록에 남고 재임포트가 다시 쓴다.
TEST(AssetImportPreview_Options) {
    AssetEnv env;
    REQUIRE(env.Ready());
    Sources sources(env.allocator);
    REQUIRE(MakeSources(env, sources));
    SequenceScene scene(env, sources, "preview-options", PreviewInfo(false), PreviewInfo(true));
    REQUIRE(scene.ready && PutText(scene, "a.tframe", "value=1\nlayers=4,9"));
    AssetService service(env.allocator, scene.base.layout, scene.base.Config(env));
    REQUIRE(service.Initialize());
    const String file = scene.Path("a.tframe");
    AssetImportOptionPreview options(env.allocator);
    AssetDiagnostic failure;
    REQUIRE(service.PreviewImportOptions(file.View(), scene.single, {}, options, &failure));
    REQUIRE(options.rows.Size() == 2 && options.choiceLists.Size() == 1 &&
            options.choiceLists[0].choices.Size() == 3);
    CHECK(options.rows[0].selected == 1 && options.rows[1].selected == 1 && options.CanImport());

    options.rows[0].selected = 0;
    options.rows[1].selected = 2;
    // 데이터를 고르는 칸이 비었다(다른 칸은 세지 않는다).
    CHECK(!options.CanImport());
    options.Reset();
    CHECK(options.rows[0].selected == 1 && options.rows[1].selected == 1);
    options.rows[0].selected = 2;
    Array<TextAssignment> chosen(env.allocator);
    REQUIRE(options.Assignments(chosen));
    REQUIRE(chosen.Size() == 2);
    CHECK(chosen[0].path == "scale" && chosen[0].value == "9" && chosen[1].path == "failAt" &&
          chosen[1].value == "4" && chosen[1].sourceIndex == 1);

    const AssetImportSourceInput inputs[] = {{DefaultImportSourceRole, file.View()}};
    auto imported =
        scene.Remember(service.Import(scene.base.lock, "/Game/A", inputs, scene.single.Info().name,
                                      chosen.View(), scene.diagnostics, scene.result));
    REQUIRE(imported);
    CHECK(scene.single.lastScale == 9);
    REQUIRE(scene.Reimport(service, "/Game/A"));
    CHECK(scene.single.lastScale == 9 && scene.single.calls == 2);

    // 칸이 없는 답은 언제나 가져올 수 있다.
    AssetImportOptionPreview empty(env.allocator);
    CHECK(empty.CanImport() && empty.IsValid() && empty.Assignments(chosen) && chosen.IsEmpty());
    REQUIRE(empty.table.cells.TryPushBack(Text()));
    CHECK(!empty.IsValid());
    REQUIRE(empty.table.columns.TryPushBack(Text()) && empty.table.columns.TryPushBack(Text()));
    CHECK(!empty.IsValid());
    REQUIRE(empty.table.cells.TryPushBack(Text()));
    CHECK(empty.IsValid() && empty.table.RowCount() == 1);
}

// 고른 파일에 고를 것이 없으면 번호 순으로 다음 파일을 본다. 실패는 out을 바꾸지 않는다.
TEST(AssetImportPreview_EmptyFilesAndErrors) {
    AssetEnv env;
    REQUIRE(env.Ready());
    Sources sources(env.allocator);
    REQUIRE(MakeSources(env, sources));
    SequenceScene scene(env, sources, "preview-errors", PreviewInfo(false), PreviewInfo(true));
    REQUIRE(scene.ready && scene.Put("a1.tframe", 1) && scene.Put("a2.tframe", 2) &&
            PutText(scene, "a3.tframe", "layers=7") && PutText(scene, "a4.tframe", "layers=8") &&
            PutText(scene, "bad.tframe", "error=corrupt") &&
            PutText(scene, "old.tframe", "error=unsupported"));
    AssetService service(env.allocator, scene.base.layout, scene.base.Config(env));
    REQUIRE(service.Initialize());
    AssetImportPreview preview(env.allocator);
    AssetImportOptionPreview options(env.allocator);
    AssetDiagnostic failure;
    const String second = scene.Path("a2.tframe");
    REQUIRE(service.PreviewImport(second.View(), preview));
    REQUIRE(preview.importer == &scene.sequence && preview.numberedFiles.Size() == 4);
    REQUIRE(service.PreviewImportOptions(second.View(), *preview.importer,
                                         preview.numberedFiles.View(), options, &failure));
    // 고른 a2, 그다음 a1·a3이다(고른 파일을 두 번 읽지 않는다).
    CHECK(scene.sequence.previews == 3 && scene.sequence.lastPreviewNumber == 3 &&
          options.choiceLists[0].choices[1].value.View() == "7");

    const auto fails = [&](StringView name, AssetDiagnosticCode code, ErrorCode error) noexcept {
        const String path = scene.Path(name);
        failure = {};
        auto read = service.PreviewImportOptions(path.View(), scene.single, {}, options, &failure);
        return !read && read.Error() == error && failure.code == code && failure.error == error &&
               options.choiceLists.Size() == 1;
    };
    CHECK(fails("a1.tframe", AssetDiagnosticCode::InvalidSource, ErrorCode::NotFound));
    CHECK(fails("gone.tframe", AssetDiagnosticCode::MissingSource, ErrorCode::NotFound));
    CHECK(fails("bad.tframe", AssetDiagnosticCode::InvalidSource, ErrorCode::CorruptData));
    CHECK(
        fails("old.tframe", AssetDiagnosticCode::UnsupportedSourceFormat, ErrorCode::Unsupported));
    scene.single.info_.maxSourceBytes = 4;
    CHECK(fails("a3.tframe", AssetDiagnosticCode::InvalidSource, ErrorCode::CapacityExceeded));
    scene.single.info_.maxSourceBytes = MaxImportSourceBytes;
    // 맞지 않는 답과 답하지 않는 임포터다.
    scene.single.brokenPreview = true;
    CHECK(fails("a3.tframe", AssetDiagnosticCode::None, ErrorCode::InvalidArgument));
    scene.single.brokenPreview = false;
    scene.single.info_.previewsOptions = false;
    CHECK(fails("a3.tframe", AssetDiagnosticCode::None, ErrorCode::InvalidArgument));
}

TEST(AssetImportPreview_OutOfMemory) {
    AssetEnv env;
    REQUIRE(env.Ready());
    Sources sources(env.allocator);
    REQUIRE(MakeSources(env, sources));
    SequenceScene scene(env, sources, "preview-memory", PreviewInfo(false), PreviewInfo(true));
    REQUIRE(scene.ready && scene.Put("a1.tframe", 1) && PutText(scene, "a2.tframe", "layers=7,8"));
    const String file = scene.Path("a1.tframe");
    test::NFailAllocator failing(env.allocator);
    AssetService service(failing, scene.base.layout, scene.base.Config(env));
    REQUIRE(service.Initialize());
    bool finished = false;
    for (uint32 attempt = 1; attempt < 400 && !finished; ++attempt) {
        AssetImportPreview preview(failing);
        AssetImportOptionPreview options(failing);
        AssetDiagnostic failure;
        failing.FailOnAttempt(attempt);
        auto read = service.PreviewImport(file.View(), preview);
        if (read) {
            read = service.PreviewImportOptions(file.View(), scene.sequence,
                                                preview.numberedFiles.View(), options, &failure);
        }

        failing.DisableFailure();
        finished = static_cast<bool>(read);
        CHECK(finished ? options.rows.Size() == 2 : read.Error() == ErrorCode::OutOfMemory);
    }

    CHECK(finished);
}

// 짝은 번호를 찾는 임포터만, 고를 것은 옵션이 있는 임포터만 답한다.
TEST(AssetImportPreview_Registration) {
    AssetEnv env;
    REQUIRE(env.Ready());
    AssetImporterTable table(env.allocator, env.types);
    AssetImporterInfo info = PreviewInfo(false);
    info.findsNumberedFiles = false;
    FrameImporter unnumbered(info);
    CHECK(table.Register(unnumbered).Error() == ErrorCode::InvalidArgument);
    info = PreviewInfo(false);
    info.optionsType = TypeId{};
    FrameImporter withoutOptions(info);
    CHECK(table.Register(withoutOptions).Error() == ErrorCode::InvalidArgument);
    FrameImporter valid(PreviewInfo(false));
    CHECK(table.Register(valid));
}

} // namespace asset_import_preview_tests_file

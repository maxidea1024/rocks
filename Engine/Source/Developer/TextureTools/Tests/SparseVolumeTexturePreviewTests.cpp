#include "SparseVolumeImportTestSupport.h"

#include <AssetDatabase/AssetImportPreview.h>
#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Base/InitializerList.h>
#include <TestSupport/NFailAllocator.h>

// VDB 임포트 창의 내용 시험이다(Docs/Design/Renderer 48.11절 8·9 SVT5e): 후보 이름, 처음 값이 자동
// 배정과 같은지, grid 표, 빈 파일, 고른 값이 임포트와 기록에 남는지.
using namespace rocks;
namespace sparse_volume_texture_preview_tests_file {

using namespace rocks::sparse_volume_import_test;
using graphics::PixelFormat;

namespace {

constexpr usize FormatRowA = 0;
constexpr usize FirstChannelA = 1;
constexpr usize FormatRowB = 5;
constexpr usize FirstChannelB = 6;
constexpr usize TableColumns = 4;

struct PreviewScene : ImportScene {
    explicit PreviewScene(const char* tag) noexcept : ImportScene(tag), options(allocator) {
    }

    Result<void> Preview(StringView name) noexcept {
        StringBuilder<256> file(allocator);
        CHECK(file.TryAppendFormat("{}/SourceArt/{}", layout.Root(), name));
        AssetImportPreview preview(allocator);
        if (auto found = service->PreviewImport(file.View(), preview); !found) {
            return found;
        }

        sequence = preview.importer == preview.sequence;
        failure = {};
        return service->PreviewImportOptions(file.View(), *preview.importer,
                                             preview.numberedFiles.View(), options, &failure);
    }

    // row에서 지금 고른 값이다.
    StringView Chosen(usize row) const noexcept {
        const AssetImportOptionRow& one = options.rows[row];
        return options.choiceLists[one.choiceList].choices[one.selected].value.View();
    }

    // 창에서 고른 그대로 가져온다.
    Result<void> ImportChosen(StringView target, StringView name, StringView importer) noexcept {
        StringBuilder<256> file(allocator);
        CHECK(file.TryAppendFormat("{}/SourceArt/{}", layout.Root(), name));
        const AssetImportSourceInput inputs[] = {{DefaultImportSourceRole, file.View()}};
        Array<reflection_text::TextAssignment> chosen(allocator);
        CHECK(options.Assignments(chosen));
        warnings.Clear();
        failure = {};
        auto imported = service->Import(lock, target, inputs, importer, chosen.View(), diagnostics,
                                        result, &warnings, &failure);
        asset = imported ? result.id : asset;
        return imported;
    }

    AssetImportOptionPreview options;
    bool sequence = false;
};

bool Shows(const Text& text, StringView expected) noexcept {
    return text.SourcePattern() == expected;
}

} // namespace

// density가 있는 파일이다. 읽을 수 없는 grid는 표에만 있다.
TEST(SparseVolumePreview_Contents) {
    PreviewScene scene("svt-preview");
    REQUIRE(scene.ready);
    TestGrid ids(scene.allocator, "ids");
    ids.typeName = "Tree_int32_5_4_3";
    TestGrid heat(scene.allocator, "heat");
    heat.Voxel(IntVec3(-2, 0, 5), 1.0f).Voxel(IntVec3(7, 3, 5), 1.0f);
    TestGrid density(scene.allocator, "density");
    density.Voxel(IntVec3(0, 0, 0), 1.0f);
    TestGrid empty(scene.allocator, "heat");
    const TestGrid* grids[] = {&ids, &heat, &density, &empty};
    REQUIRE(scene.PutGrids("smoke.vdb", grids) && scene.Preview("smoke.vdb"));
    const AssetImportOptionPreview& options = scene.options;
    CHECK(!scene.sequence && Shows(options.title, "OpenVDB Import Options"));
    CHECK(Shows(scene.importerSet.single.OptionsHeading(), "Import static OpenVDB") &&
          Shows(scene.importerSet.sequence.OptionsHeading(), "Import OpenVDB animation"));
    REQUIRE(options.groups.Size() == 2 && options.rows.Size() == 10 &&
            options.choiceLists.Size() == 2);
    CHECK(Shows(options.groups[0].title, "Attributes A") && options.groups[0].firstRow == 0 &&
          Shows(options.groups[1].title, "Attributes B") &&
          options.groups[1].firstRow == FormatRowB && options.groups[1].rowCount == 5);
    CHECK(options.rows[FormatRowA].label.IsEmpty() && !options.rows[FormatRowA].carriesData &&
          Shows(options.rows[FirstChannelB].label, "R") && options.rows[FirstChannelB].carriesData);

    const Array<AssetImportChoice>& names = options.choiceLists[1].choices;
    REQUIRE(names.Size() == 4);
    CHECK(names[0].value.View().IsEmpty() && Shows(names[0].label, "<None>") &&
          names[1].value.View() == "heat" && Shows(names[1].label, "1. heat") &&
          Shows(names[2].label, "2. density") && names[3].value.View() == "heat[1]" &&
          Shows(names[3].label, "3. heat[1]"));
    CHECK(scene.Chosen(FormatRowA) == "Unorm8" && scene.Chosen(FirstChannelA) == "density" &&
          scene.Chosen(FirstChannelA + 1).IsEmpty() && scene.Chosen(FormatRowB) == "Float16" &&
          scene.Chosen(FirstChannelB) == "heat" && scene.Chosen(FirstChannelB + 1) == "heat[1]" &&
          scene.Chosen(FirstChannelB + 2).IsEmpty() && options.CanImport());

    REQUIRE(options.table.columns.Size() == TableColumns && options.table.RowCount() == 4);
    const auto cell = [&options](usize row, usize column) noexcept {
        return options.table.cells[row * TableColumns + column].SourcePattern();
    };
    CHECK(cell(0, 0) == "0." && cell(0, 1) == "ids" && cell(0, 2) == "Tree_int32_5_4_3" &&
          cell(0, 3) == "-");
    CHECK(cell(1, 1) == "heat" && cell(1, 2) == "Tree_float_5_4_3" && cell(1, 3) == "10 x 4 x 1");
    CHECK(cell(2, 3) == "1 x 1 x 1" && cell(3, 3) == "0 x 0 x 0");
}

// density가 없으면 파일 순서로 A부터 채우고, 여덟을 넘는 성분은 후보에만 있다. 이름이 길거나
// UTF-8이 아니어도 보인다.
TEST(SparseVolumePreview_ManySourcesAndNames) {
    PreviewScene scene("svt-preview-many");
    REQUIRE(scene.ready);
    TestGrid vector(scene.allocator, "v", 4);
    vector.Voxel(IntVec3(0, 0, 0), 1.0f, 2.0f, 3.0f, 4.0f);
    const TestGrid* many[] = {&vector, &vector, &vector};
    REQUIRE(scene.PutGrids("many.vdb", many) && scene.Preview("many.vdb"));
    CHECK(scene.options.choiceLists[1].choices.Size() == 13 &&
          scene.Chosen(FirstChannelA) == "v.X" && scene.Chosen(FirstChannelB) == "v.X[1]" &&
          scene.Chosen(FirstChannelB + 3) == "v.W[1]" && scene.Chosen(FormatRowA) == "Float16");

    // 세 byte 글자가 상한에 걸친다.
    String longName(scene.allocator);
    for (usize at = 0; at < 400; ++at) {
        REQUIRE(longName.TryAppend("\xEA\xB0\x80"));
    }

    TestGrid longest(scene.allocator, longName.View());
    longest.Voxel(IntVec3(0, 0, 0), 1.0f);
    TestGrid broken(scene.allocator, StringView("\xFF\xFE", 2));
    broken.Voxel(IntVec3(0, 0, 0), 1.0f);
    const TestGrid* odd[] = {&longest, &broken};
    REQUIRE(scene.PutGrids("odd.vdb", odd) && scene.Preview("odd.vdb"));
    CHECK(scene.Chosen(FirstChannelA) == longName.View() &&
          scene.Chosen(FirstChannelA + 1) == "[1]");
    const StringView shown = scene.options.table.cells[1].SourcePattern();
    CHECK(shown.ByteCount() == 510 && longName.View().StartsWith(shown) &&
          scene.options.table.cells[TableColumns + 1].SourcePattern() == "-");
}

// 처음 값으로 가져온 것은 옵션 없이 가져온 것과 같은 데이터이고, 창에서 본 이름이 기록에 남아
// grid가 늘어도 재임포트가 같은 것을 고른다.
TEST(SparseVolumePreview_ChosenValues) {
    PreviewScene scene("svt-preview-chosen");
    REQUIRE(scene.ready);
    TestGrid heat(scene.allocator, "heat");
    heat.Voxel(IntVec3(0, 0, 0), 3.0f);
    TestGrid density(scene.allocator, "density");
    density.Voxel(IntVec3(0, 0, 0), 1.0f);
    const TestGrid* grids[] = {&heat, &density};
    REQUIRE(scene.PutGrids("t.vdb", grids) && scene.Preview("t.vdb"));
    REQUIRE(scene.ImportChosen("/Game/T", "t.vdb", SparseVolumeImporterName));
    const auto check = [&scene](PixelFormat a, PixelFormat b, float first, float second) noexcept {
        const SparseVolumeTexture* texture = scene.Open();
        SparseVolumeTextureSource source(scene.allocator);
        REQUIRE(texture != nullptr && scene.Decode(*texture, 0, source));
        CHECK(FormatOf(texture->formatA) == a && FormatOf(texture->formatB) == b);
        CHECK(Sample(source, IntVec3(0, 0, 0), 0) == first &&
              Sample(source, IntVec3(0, 0, 0), 4) == second);
        scene.Close();
    };
    check(PixelFormat::R8Unorm, PixelFormat::R16Float, 1.0f, 3.0f);

    // 앞에 grid가 늘면 자동 배정은 달라지지만 기록한 이름은 그대로다.
    TestGrid more(scene.allocator, "flames", 4);
    more.Voxel(IntVec3(0, 0, 0), 5.0f, 5.0f, 5.0f, 5.0f);
    const TestGrid* grown[] = {&more, &heat, &density};
    REQUIRE(scene.PutGrids("t.vdb", grown) && scene.Reimport("/Game/T"));
    check(PixelFormat::R8Unorm, PixelFormat::R16Float, 1.0f, 3.0f);

    // 고른 값: 형식은 32비트, A.x는 heat, 나머지는 모두 비운다.
    REQUIRE(scene.PutGrids("t.vdb", grids) && scene.Preview("t.vdb"));
    for (AssetImportOptionRow& row : scene.options.rows) {
        row.selected = 0;
    }

    CHECK(!scene.options.CanImport());
    scene.options.rows[FirstChannelA].selected = 1;
    REQUIRE(scene.options.CanImport() &&
            scene.ImportChosen("/Game/U", "t.vdb", SparseVolumeImporterName));
    check(PixelFormat::R32Float, PixelFormat::Unknown, 3.0f, 0.0f);
}

// 시퀀스의 앞 파일에 grid가 없으면 다음 파일을 본다. 모두 비었거나 읽을 수 없으면 실패한다.
TEST(SparseVolumePreview_Sequence) {
    PreviewScene scene("svt-preview-sequence");
    REQUIRE(scene.ready);
    TestGrid density(scene.allocator, "density");
    density.Voxel(IntVec3(0, 0, 0), 1.0f);
    const TestGrid* grids[] = {&density};
    REQUIRE(scene.PutGrids("s_1.vdb", {}) && scene.PutGrids("s_2.vdb", {}) &&
            scene.PutGrids("s_3.vdb", grids));
    REQUIRE(scene.Preview("s_1.vdb"));
    CHECK(scene.sequence && scene.Chosen(FirstChannelA) == "density" &&
          scene.options.table.RowCount() == 1);
    REQUIRE(scene.ImportChosen("/Game/S", "s_1.vdb", SparseVolumeSequenceImporterName));
    const SparseVolumeTexture* texture = scene.Open();
    REQUIRE(texture != nullptr);
    CHECK(texture->sourceFrames.Size() == 3);

    REQUIRE(scene.PutGrids("s_3.vdb", {}));
    CHECK(scene.Failed(scene.Preview("s_2.vdb"), AssetDiagnosticCode::InvalidSource,
                       ErrorCode::NotFound));
    TestGrid ids(scene.allocator, "ids");
    ids.typeName = "Tree_int32_5_4_3";
    const TestGrid* unreadable[] = {&ids};
    REQUIRE(scene.PutGrids("ids.vdb", unreadable));
    CHECK(scene.Failed(scene.Preview("ids.vdb"), AssetDiagnosticCode::UnsupportedSourceFormat,
                       ErrorCode::Unsupported));
    const uint8 junk[] = {1, 2, 3, 4, 5, 6, 7, 8, 9, 10};
    REQUIRE(scene.Put("junk.vdb", junk));
    CHECK(scene.Failed(scene.Preview("junk.vdb"), AssetDiagnosticCode::InvalidSource,
                       ErrorCode::CorruptData));
}

TEST(SparseVolumePreview_OutOfMemory) {
    PreviewScene scene("svt-preview-memory");
    REQUIRE(scene.ready);
    TestGrid heat(scene.allocator, "a rather long grid name that does not fit in place");
    heat.Voxel(IntVec3(0, 0, 0), 3.0f);
    const TestGrid* grids[] = {&heat, &heat};
    const Array<uint8> file = MakeVdb(scene.allocator, grids);
    test::NFailAllocator failing(scene.allocator);
    AssetImportSource source;
    source.path = "a.vdb";
    source.bytes = file.View();
    bool finished = false;
    for (uint32 attempt = 1; attempt < 400 && !finished; ++attempt) {
        AssetImportOptionPreview options(failing);
        failing.FailOnAttempt(attempt);
        auto read = scene.importerSet.single.PreviewOptions(source, options);
        failing.DisableFailure();
        finished = static_cast<bool>(read);
        CHECK(finished ? options.IsValid() && options.rows.Size() == 10
                       : read.Error() == ErrorCode::OutOfMemory);
    }

    CHECK(finished);
}

} // namespace sparse_volume_texture_preview_tests_file

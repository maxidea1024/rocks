#include "../Private/EditedFontSource.h"
#include "FontFaceTestBench.h"

#include <Base/Compiler.h>
#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiWindowHost/Text/FontTextShaper.h>

// 열어 고치는 글꼴의 소스다(Docs/Design/Font 17.9절): 달라진 때만 새 판을 내고, 되돌린 값도 새
// 판이며, 창 여럿이 하나를 나눠 쓰고, 쓰는 글자가 있는 줄은 그 글자가 놓을 때 사라진다.
#if ROCKS_WITH_EDITOR_DATA

namespace edited_font_source_tests_file {

using namespace rocks;
using editor::EditedFontSource;
using font_face_test::ShellText;

namespace {

constexpr ui::UiAssetKey TitleRow{Guid{0x1709, 1}};
constexpr ui::UiAssetKey OtherRow{Guid{0x1709, 2}};
constexpr float LabelSize = 12.0f;

// Roboto 자료 하나를 쓰는 face다.
struct SourceBench {
    SourceBench() noexcept : first(allocator), second(allocator), source(allocator) {
        Array<uint8> bytes(allocator);
        if (!textlayouttest::ReadTestFile(ui::fonttexttest::RobotoPath, bytes)) {
            return;
        }

        auto data = text::FontFaceData::TryCreate(allocator, bytes.View());
        if (data) {
            face.data = Move(data.Value());
            ready = first.ready && second.ready;
        }
    }

    // text를 key로 쓴 글자다.
    SharedPtr<ui::TextLabel> Label(ui::UiFontSourceId id, StringView text,
                                   ui::UiAssetKey key) noexcept {
        auto shaper = SharedPtr<ui::FontTextShaper>::TryMake(allocator, allocator, first.font, id);
        if (!shaper) {
            return {};
        }

        auto label = ui::MakeStyledLabel(allocator, SharedPtr<ui::TextShaper>(shaper.Value()),
                                         Text::FromValue(text), {.size = LabelSize, .font = key});
        return label ? label.Value() : SharedPtr<ui::TextLabel>{};
    }

    SystemAllocator allocator;
    ShellText first;
    ShellText second;
    text::FontFaceDesc face;
    EditedFontSource source;
    bool ready = false;
};

} // namespace

TEST(EditedFontSource_RevisionFollowsTheValue) {
    SourceBench bench;
    REQUIRE(bench.ready);
    EditedFontSource& source = bench.source;
    CHECK(source.SetRow({}, bench.face).Error() == ErrorCode::InvalidArgument);
    CHECK(source.SetRow(TitleRow, {}).Error() == ErrorCode::InvalidArgument);
    CHECK(source.RowCount() == 0);

    const uint64 empty = source.Revision();
    REQUIRE(source.SetRow(TitleRow, bench.face));
    const uint64 first = source.Revision();
    CHECK(first != empty);
    REQUIRE(source.SetRow(TitleRow, bench.face));
    CHECK(source.Revision() == first);

    REQUIRE(source.Acquire(TitleRow));
    CHECK(source.Find(TitleRow).status == ui::UiAssetStatus::Ready);
    const uint64 version = source.Find(TitleRow).version;

    text::FontFaceDesc changed = bench.face;
    changed.hinting = text::FontHinting::None;
    REQUIRE(source.SetRow(TitleRow, changed));
    const uint64 second = source.Revision();
    CHECK(second != first && source.Find(TitleRow).version != version);

    // 되돌린 값도 앞 판의 번호를 다시 쓰지 않는다.
    REQUIRE(source.SetRow(TitleRow, bench.face));
    CHECK(source.Revision() != first && source.Revision() != second &&
          source.Find(TitleRow).version != version);
    const text::CompositeFontSpec* const spec = source.Find(TitleRow).spec;
    REQUIRE(spec != nullptr && spec->defaultTypeface.Size() == 1);
    CHECK(spec->defaultTypeface[0].face == bench.face && spec->subTypefaces.IsEmpty());

    // 다른 줄은 이 줄의 판을 바꾸지 않는다.
    const uint64 kept = source.Find(TitleRow).version;
    REQUIRE(source.SetRow(OtherRow, bench.face));
    CHECK(source.RowCount() == 2 && source.Find(TitleRow).version == kept);
    source.Release(TitleRow);
    source.RemoveRow(TitleRow);
    source.RemoveRow(OtherRow);
    source.RemoveRow(OtherRow);
    CHECK(source.RowCount() == 0);
}

// 정하지 않은 글꼴은 오류가 아니라 Failed 상태다. 나중에 정하면 준비된다.
TEST(EditedFontSource_UnknownRow) {
    SourceBench bench;
    REQUIRE(bench.ready);
    EditedFontSource& source = bench.source;
    REQUIRE(source.Acquire(TitleRow));
    CHECK(source.Find(TitleRow).status == ui::UiAssetStatus::Failed);
    REQUIRE(source.SetRow(TitleRow, bench.face));
    CHECK(source.Find(TitleRow).status == ui::UiAssetStatus::Ready);
    // 쓰는 동안에는 줄이 남는다.
    source.RemoveRow(TitleRow);
    CHECK(source.RowCount() == 1 && source.Find(TitleRow).spec != nullptr);
    source.Release(TitleRow);
    CHECK(source.RowCount() == 0 && source.Find(TitleRow).status == ui::UiAssetStatus::Failed);
}

// 창 여럿이 번호 하나를 나눠 쓰고, 마지막 창이 뗀다. 다른 글자 그리기에는 함께 붙이지 못한다.
TEST(EditedFontSource_WindowsShareOneSource) {
    SourceBench bench;
    REQUIRE(bench.ready);
    EditedFontSource& source = bench.source;
    auto first = source.Attach(bench.first.font);
    auto second = source.Attach(bench.first.font);
    REQUIRE(first && second);
    CHECK(first.Value() == second.Value() && source.AttachedWindows() == 2);
    CHECK(source.Attach(bench.second.font).Error() == ErrorCode::InvalidArgument);
    CHECK(source.AttachedWindows() == 2);

    REQUIRE(source.SetRow(TitleRow, bench.face));
    auto label = bench.Label(first.Value(), "Hi", TitleRow);
    REQUIRE(label);
    CHECK(!label->IsTextPending() && label->ShapedGlyphs().Size() == 2);
    source.Detach();
    CHECK(source.AttachedWindows() == 1 &&
          source.Find(TitleRow).status == ui::UiAssetStatus::Ready);

    // 창이 하는 차례대로 레이블을 먼저 놓는다. 떼면 글꼴이 쥔 줄도 풀린다.
    label = {};
    source.RemoveRow(TitleRow);
    source.Detach();
    CHECK(source.AttachedWindows() == 0 && source.RowCount() == 0);

    // 모두 뗀 뒤에는 다른 곳에 붙일 수 있다.
    REQUIRE(source.Attach(bench.second.font));
    source.Detach();
}

// 고친 글꼴은 다음 프레임에 이미 만든 글자에 나타난다.
TEST(EditedFontSource_EditsReachTheText) {
    SourceBench bench;
    REQUIRE(bench.ready);
    EditedFontSource& source = bench.source;
    auto id = source.Attach(bench.first.font);
    REQUIRE(id && source.SetRow(TitleRow, bench.face));
    auto label = bench.Label(id.Value(), "H", TitleRow);
    REQUIRE(label && label->ShapedGlyphs().Size() == 1);
    CHECK(label->ShapedGlyphs()[0].glyph.distanceField.mode == ui::PaintDistanceFieldMode::None);

    text::FontFaceDesc fixed = bench.face;
    fixed.distanceField.isFixed = true;
    fixed.distanceField.fixedRaster = {text::FontRasterMode::Msdf, 40};
    REQUIRE(source.SetRow(TitleRow, fixed));
    CHECK(bench.first.font.BeginFrame());
    REQUIRE(label->RefreshText(TextContextSnapshot::Source()));
    REQUIRE(label->ShapedGlyphs().Size() == 1);
    CHECK(label->ShapedGlyphs()[0].glyph.distanceField.mode == ui::PaintDistanceFieldMode::Msdf);
    CHECK(!bench.first.font.BeginFrame());

    label = {};
    source.RemoveRow(TitleRow);
    source.Detach();
    CHECK(source.RowCount() == 0);
}

} // namespace edited_font_source_tests_file

#endif // ROCKS_WITH_EDITOR_DATA

#include "../Private/Instances/MaterialInstanceRow.h"
#include "../Private/Instances/MaterialInstanceValueText.h"

#include <Base/Compiler.h>
#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>

// 인스턴스 창의 묶음이 복사하고 붙이는 글의 시험이다(Docs/Design/MaterialEditor 15.5절 7): 칸마다의
// 글, 다시 읽기, 겹친 이름, 읽지 못하는 값, 다른 도구가 쓴 글을 본다.
#if ROCKS_WITH_EDITOR_DATA

namespace material_instance_value_text_test {

namespace {

using namespace rocks;
using editor::HasMaterialInstanceValues;
using editor::MaterialInstanceAssetText;
using editor::MaterialInstanceCell;
using editor::MaterialInstanceRow;
using editor::MaterialInstanceValueEdits;
using editor::ReadMaterialInstanceValues;
using editor::WriteMaterialInstanceValues;

constexpr AssetId RockTexture{Guid{0x5654, 1}};
constexpr AssetId WarmCurve{Guid{0x5654, 2}};
constexpr AssetId ColdCurve{Guid{0x5654, 3}};
constexpr AssetId MossTexture{Guid{0x5654, 4}};
constexpr AssetId GoneTexture{Guid{0x5654, 5}};
constexpr StringView MossText = "Texture2D'/Game/바위/T_이끼 \"젖음\"'";
constexpr StringView RockText = "Texture2D'/Game/T_Rock'";
constexpr AssetId CaptionFont{Guid{0x5654, 6}};
// 페이지를 가르는 글자가 경로에도 있다.
constexpr StringView CaptionText = "Font'/Game/F_Caption,FontPage=7)'";
constexpr StringView WarmText = "ColorCurveAsset'/Game/C_Warm'";

// 텍스처 하나와 커브 하나를 아는 글 바꾸기다.
MaterialInstanceAssetText KnownAssets() noexcept {
    MaterialInstanceAssetText assets;
    assets.write = Delegate<Result<void>(AssetId, String&)>::CreateLambda(
        [](AssetId asset, String& out) noexcept {
            return asset == GoneTexture ? Result<void>::Failure(ErrorCode::NotFound)
                                        : out.TryAppend(asset == RockTexture   ? RockText
                                                        : asset == MossTexture ? MossText
                                                        : asset == CaptionFont ? CaptionText
                                                                               : WarmText);
        });
    assets.read = Delegate<Result<AssetId>(StringView, MaterialInstanceCell)>::CreateLambda(
        [](StringView text, MaterialInstanceCell cell) noexcept {
            const bool isMoss = text == MossText;
            const bool isTexture =
                cell == MaterialInstanceCell::Texture && (isMoss || text == RockText);
            if (cell == MaterialInstanceCell::Font && text == CaptionText) {
                return Result<AssetId>::Success(CaptionFont);
            }

            const bool isCurve = cell == MaterialInstanceCell::Curve && text == WarmText;
            return isTexture || isCurve
                       ? Result<AssetId>::Success(isTexture ? (isMoss ? MossTexture : RockTexture)
                                                            : WarmCurve)
                       : Result<AssetId>::Failure(ErrorCode::NotFound);
        });
    return assets;
}

struct ValueRows {
    explicit ValueRows(Allocator& allocator) noexcept : rows(allocator), chosen(allocator) {
    }

    MaterialInstanceRow* Add(StringView name, MaterialInstanceCell cell,
                             bool isOverridden = true) noexcept {
        MaterialInstanceRow row(rows.GetAllocator());
        row.cell = cell;
        row.own.isOverridden = isOverridden;
        const usize index = rows.Size();
        if (!row.parameter.name.TryAssign(name) || !rows.TryPushBack(Move(row)) ||
            !chosen.TryPushBack(index)) {
            return nullptr;
        }

        return &rows.Last();
    }

    bool SetNumbers(usize index, double x, double y = 0.0, double z = 0.0,
                    double w = 0.0) noexcept {
        double (&numbers)[material::MaterialParameterComponents] = rows[index].own.value.numbers;
        numbers[0] = x;
        numbers[1] = y;
        numbers[2] = z;
        numbers[3] = w;
        return true;
    }

    String Write() noexcept {
        String text(rows.GetAllocator());
        const Result<usize> written =
            WriteMaterialInstanceValues(rows.View(), chosen.View(), KnownAssets(), text);
        CHECK(written && written.Value() == unwritten);
        return text;
    }

    Array<MaterialInstanceRow> rows;
    Array<usize> chosen;
    // 글을 만들지 못할 줄의 수다.
    usize unwritten = 0;
};

} // namespace

// 칸마다의 글이다. 끈 줄은 값을 적지 않고, 칸이 없는 줄은 빠진다.
TEST(MaterialInstanceValueText_WritesEachCell) {
    SystemAllocator allocator;
    ValueRows rig(allocator);
    REQUIRE(rig.Add("Gloss", MaterialInstanceCell::Scalar) && rig.SetNumbers(0, 0.5));
    REQUIRE(rig.Add("Tint", MaterialInstanceCell::Color) && rig.SetNumbers(1, 1, 0.25, 0, 1));
    REQUIRE(rig.Add("Use Detail", MaterialInstanceCell::Toggle) && rig.SetNumbers(2, 1));
    REQUIRE(rig.Add("Channels", MaterialInstanceCell::Mask) && rig.SetNumbers(3, 1, 0, 0, 1));
    REQUIRE(rig.Add("Shade", MaterialInstanceCell::Scalar, false));
    REQUIRE(rig.Add("Glyphs", MaterialInstanceCell::None));
    CHECK(rig.Write().View() == "Gloss.Override=True,Gloss.Value=\"0.5\","
                                "Tint.Override=True,Tint.Value=\"(R=1,G=0.25,B=0,A=1)\","
                                "Use Detail.Override=True,Use Detail.Value=\"True\","
                                "Channels.Override=True,Channels.Value=\"(R=True,G=False,B=False,"
                                "A=True)\",Shade.Override=False");
}

// 쓴 글을 읽으면 같은 값이다. 에셋의 따옴표도 돌아온다.
TEST(MaterialInstanceValueText_ReadsWhatItWrote) {
    SystemAllocator allocator;
    ValueRows source(allocator);
    REQUIRE(source.Add("Gloss", MaterialInstanceCell::Scalar) &&
            source.SetNumbers(0, static_cast<double>(0.3f)));
    REQUIRE(source.Add("Offset", MaterialInstanceCell::Vector) &&
            source.SetNumbers(1, -1.5, 1.0 / 3.0, 1e9, 0));
    REQUIRE(source.Add("Albedo", MaterialInstanceCell::Texture));
    source.rows[2].own.value.asset = RockTexture.value;
    REQUIRE(source.Add("Detail", MaterialInstanceCell::Texture));
    REQUIRE(source.Add("Mode", MaterialInstanceCell::Number) && source.SetNumbers(4, -3));
    REQUIRE(source.Add("Ramp", MaterialInstanceCell::Curve) && source.SetNumbers(5, 1));
    REQUIRE(source.rows[5].curves.TryPushBack(ColdCurve) &&
            source.rows[5].curves.TryPushBack(WarmCurve));
    REQUIRE(source.Add("Shade", MaterialInstanceCell::Scalar, false));
    const String text = source.Write();
    CHECK(HasMaterialInstanceValues(text.View()));

    // 받는 쪽의 atlas는 행이 다르다. 번호가 아니라 커브로 찾는다.
    ValueRows target(allocator);
    for (const MaterialInstanceRow& row : source.rows) {
        REQUIRE(target.Add(row.parameter.name.View(), row.cell, !row.own.isOverridden));
    }

    target.rows[6].inherited.numbers[0] = 0.75;
    REQUIRE(target.rows[5].curves.TryPushBack(WarmCurve));
    MaterialInstanceValueEdits read(allocator);
    REQUIRE(ReadMaterialInstanceValues(target.rows.View(), target.chosen.View(), text.View(),
                                       KnownAssets(), read));
    REQUIRE(read.edits.Size() == 7 && read.unreadable == 0);
    CHECK(read.edits[0].value.value.numbers[0] == static_cast<double>(0.3f));
    CHECK(read.edits[1].value.value.numbers[1] == 1.0 / 3.0);
    CHECK(read.edits[1].value.value.numbers[2] == 1e9);
    CHECK(read.edits[2].value.value.asset == RockTexture.value);
    CHECK(read.edits[3].value.value.asset == Guid{});
    CHECK(read.edits[4].value.value.numbers[0] == -3.0);
    CHECK(read.edits[5].value.value.numbers[0] == 0.0);
    CHECK(!read.edits[6].value.isOverridden && read.edits[6].value.value.numbers[0] == 0.75);
}

// 한글 이름과 경로도 그대로 돌아온다. 경로의 따옴표는 역슬래시로 적힌다.
TEST(MaterialInstanceValueText_KeepsKorean) {
    SystemAllocator allocator;
    ValueRows source(allocator);
    REQUIRE(source.Add("바탕 색", MaterialInstanceCell::Texture));
    source.rows[0].own.value.asset = MossTexture.value;
    const String text = source.Write();
    CHECK(text.View() == "바탕 색.Override=True,바탕 색.Value=\"Texture2D\\'/Game/바위/T_이끼 "
                         "\\\"젖음\\\"\\'\"");
    source.rows[0].own.value.asset = {};
    MaterialInstanceValueEdits read(allocator);
    REQUIRE(ReadMaterialInstanceValues(source.rows.View(), source.chosen.View(), text.View(),
                                       KnownAssets(), read));
    REQUIRE(read.edits.Size() == 1 && read.unreadable == 0);
    CHECK(read.edits[0].value.value.asset == MossTexture.value);
}

// 글꼴은 에셋과 페이지를 함께 적고 읽는다. 하나라도 없으면 읽지 않는다.
TEST(MaterialInstanceValueText_KeepsFontPages) {
    SystemAllocator allocator;
    ValueRows source(allocator);
    REQUIRE(source.Add("Caption", MaterialInstanceCell::Font));
    source.rows[0].own.value.asset = CaptionFont.value;
    source.rows[0].own.value.fontPage = 2;
    const String text = source.Write();
    CHECK(text.View() == "Caption.Override=True,Caption.Value=\"(FontValue=Font\\'/Game/"
                         "F_Caption,FontPage=7)\\',FontPage=2)\"");
    source.rows[0].own.value = {};
    MaterialInstanceValueEdits read(allocator);
    REQUIRE(ReadMaterialInstanceValues(source.rows.View(), source.chosen.View(), text.View(),
                                       KnownAssets(), read));
    REQUIRE(read.edits.Size() == 1 && read.unreadable == 0);
    CHECK(read.edits[0].value.value.asset == CaptionFont.value);
    CHECK(read.edits[0].value.value.fontPage == 2);

    const struct {
        StringView value;
        bool isRead;
    } cases[] = {{"(FontValue=None,FontPage=1)", true},
                 {"(FontValue=None)", false},
                 {"(FontPage=1)", false},
                 {"(FontValue=None,FontPage=x)", false},
                 {"(FontValue=None,FontPage=1", false},
                 {"None", false}};
    for (const auto& item : cases) {
        String written(allocator);
        REQUIRE(written.TryAppend("Caption.Override=True,Caption.Value=\"") &&
                written.TryAppend(item.value) && written.TryAppend("\""));
        MaterialInstanceValueEdits result(allocator);
        REQUIRE(ReadMaterialInstanceValues(source.rows.View(), source.chosen.View(), written.View(),
                                           KnownAssets(), result));
        CHECK(result.edits.Size() == (item.isRead ? 1u : 0u));
        CHECK(result.unreadable == (item.isRead ? 0u : 1u));
    }
}

// 지운 에셋의 줄은 빠지고 세어진다. 나머지 줄은 그대로 복사한다.
TEST(MaterialInstanceValueText_LeavesOutMissingAssets) {
    SystemAllocator allocator;
    ValueRows source(allocator);
    REQUIRE(source.Add("Albedo", MaterialInstanceCell::Texture));
    source.rows[0].own.value.asset = GoneTexture.value;
    REQUIRE(source.Add("Gloss", MaterialInstanceCell::Scalar) && source.SetNumbers(1, 0.5));
    source.unwritten = 1;
    CHECK(source.Write().View() == "Gloss.Override=True,Gloss.Value=\"0.5\"");
}

// 같은 이름은 순서대로 짝짓고, 글에 없는 줄은 그대로다. 이름의 대소문자는 가리지 않는다.
TEST(MaterialInstanceValueText_PairsRepeatedNames) {
    SystemAllocator allocator;
    ValueRows target(allocator);
    REQUIRE(target.Add("tint", MaterialInstanceCell::Scalar, false));
    REQUIRE(target.Add("Other", MaterialInstanceCell::Scalar, false));
    REQUIRE(target.Add("Tint", MaterialInstanceCell::Scalar, false));
    REQUIRE(target.Add("Tint", MaterialInstanceCell::Scalar, false));
    MaterialInstanceValueEdits read(allocator);
    REQUIRE(ReadMaterialInstanceValues(
        target.rows.View(), target.chosen.View(),
        "Tint.Override=True,Tint.Value=\"1\",Tint.Override=True,Tint.Value=\"2\"", KnownAssets(),
        read));
    REQUIRE(read.edits.Size() == 2);
    CHECK(read.edits[0].row == 0 && read.edits[0].value.value.numbers[0] == 1.0);
    CHECK(read.edits[1].row == 2 && read.edits[1].value.value.numbers[0] == 2.0);
}

// 종류가 다른 값, 값이 없는 켠 줄, 없는 에셋, atlas에 없는 커브, float에 담지 못하는 색은 세기만
// 한다. 뒤의 줄은 읽는다.
TEST(MaterialInstanceValueText_CountsUnreadableValues) {
    SystemAllocator allocator;
    ValueRows target(allocator);
    REQUIRE(target.Add("Gloss", MaterialInstanceCell::Scalar));
    REQUIRE(target.Add("Shade", MaterialInstanceCell::Scalar));
    REQUIRE(target.Add("Albedo", MaterialInstanceCell::Texture));
    REQUIRE(target.Add("Ramp", MaterialInstanceCell::Curve));
    REQUIRE(target.Add("Tint", MaterialInstanceCell::Color));
    REQUIRE(target.Add("Bright", MaterialInstanceCell::Scalar));
    REQUIRE(target.Add("Use Detail", MaterialInstanceCell::Toggle));
    REQUIRE(target.Add("Sun", MaterialInstanceCell::Color));
    MaterialInstanceValueEdits read(allocator);
    REQUIRE(ReadMaterialInstanceValues(
        target.rows.View(), target.chosen.View(),
        "Gloss.Override=True,Gloss.Value=\"(R=1,G=1,B=1,A=1)\",Shade.Override=True,"
        "Albedo.Override=True,Albedo.Value=\"Texture2D\\'/Game/T_Gone\\'\","
        "Ramp.Override=True,Ramp.Value=\"7\",Tint.Override=True,Tint.Value=\"(R=1,G=1,B=1)\","
        "Bright.Override=True,Bright.Value=\"nan\",Use Detail.Override=True,"
        "Use Detail.Value=\"True\",Sun.Override=True,Sun.Value=\"(R=1,G=1e300,B=0,A=1)\"",
        KnownAssets(), read));
    CHECK(read.unreadable == 7);
    REQUIRE(read.edits.Size() == 1);
    CHECK(read.edits[0].row == 6 && read.edits[0].value.value.numbers[0] == 1.0);
}

// 다른 글에는 붙일 것이 없다. 잘린 글은 온전한 항목까지만 읽는다.
TEST(MaterialInstanceValueText_IgnoresOtherText) {
    SystemAllocator allocator;
    CHECK(!HasMaterialInstanceValues(""));
    CHECK(!HasMaterialInstanceValues("(R=1,G=0,B=0,A=1)"));
    CHECK(!HasMaterialInstanceValues("Gloss.Override=Maybe"));
    CHECK(!HasMaterialInstanceValues(".Override=True"));
    ValueRows target(allocator);
    REQUIRE(target.Add("Gloss", MaterialInstanceCell::Scalar));
    REQUIRE(target.Add("Shade", MaterialInstanceCell::Scalar));
    MaterialInstanceValueEdits read(allocator);
    REQUIRE(ReadMaterialInstanceValues(target.rows.View(), target.chosen.View(),
                                       "Gloss.Override=True,Gloss.Value=\"0.5\",Shade.Override="
                                       "True,Shade.Value=\"0.2\\",
                                       KnownAssets(), read));
    CHECK(read.edits.Size() == 1 && read.unreadable == 1);
}

} // namespace material_instance_value_text_test

#endif // ROCKS_WITH_EDITOR_DATA

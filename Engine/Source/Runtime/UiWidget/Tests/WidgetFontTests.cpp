#include "RichTextWidgetTestSupport.h"

#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>
#include <UiFramework/Controls/EditableTextBox.h>
#include <UiFramework/Text/Markdown/MarkdownView.h>
#include <UiWidget/Core/UserWidget.generated.h>
#include <UiWidget/Core/WidgetAsset.generated.h>
#include <UiWidget/Core/WidgetTree.generated.h>
#include <UiWidget/Text/EditableTextBoxWidget.generated.h>
#include <UiWidget/Text/EditableTextWidget.generated.h>
#include <UiWidget/Text/MarkdownWidget.generated.h>
#include <UiWidget/Text/RichTextBlockWidget.generated.h>
#include <UiWidget/Text/TextLabelWidget.generated.h>
#include <UiWidget/Text/WidgetFont.h>

// 글자 위젯의 글꼴 속성 시험이다(Docs/Design/UiToolkit/53-Ut6Completion/53.21-FontAssets.ko.md
// 53.21.7절): 저장 값의 변환, 네 위젯이 셰이퍼에 주는 글꼴, 서식 스타일이 덮는 차례, 에셋 왕복.

namespace rocks::ui::widget_font_tests {

using test::RichBench;
using test::RunShaper;

constexpr AssetId TitleFont{Guid{0x464f4e54, 0x1}};
constexpr AssetId OtherFont{Guid{0x464f4e54, 0x2}};
constexpr UiAssetKey TitleKey{TitleFont.value};
constexpr UiAssetKey OtherKey{OtherFont.value};
constexpr int32 Spacing = 50;
constexpr float Skew = 0.25f;

// asset·typeface에 자간과 기울임을 넣은 글꼴이다(실패하면 거짓).
bool MakeFont(WidgetFont& font, AssetId asset, StringView typeface) noexcept {
    font.letterSpacing = Spacing;
    font.skew = Skew;
    return font.asset.TryAssign(asset, {}) && font.typeface.TryAssign(typeface);
}

// 트리에 T 위젯 하나를 root로 둔 화면이다.
template <class T>
struct FontBench {
    FontBench() noexcept : types(allocator), modules(types, allocator) {
    }

    bool Build(uint32 seed) noexcept {
        if (!RegisterWidgetTypes(modules)) {
            return false;
        }

        auto made = UniquePtr<ObjectRegistry>::TryMake(allocator, allocator, types,
                                                       ContextId{0x464f4e, seed});
        auto shaping = SharedPtr<RunShaper>::TryMake(allocator, allocator);
        if (!made || !shaping) {
            return false;
        }

        objects = Move(made.Value());
        shaper = shaping.Value();
        const auto access = objects->OwnerAccess();
        ObjectAccessScope scope(access);
        auto created = objects->NewObject<WidgetTree>(access, GeneratedType<WidgetTree>::Id());
        if (!created) {
            return false;
        }

        root = Move(created.Value());
        auto tree = objects->ResolveForWrite<WidgetTree>(access, root.Handle());
        if (!tree) {
            return false;
        }

        WidgetTree& widgets = *tree.Value().Get().Value();
        widgets.SetTextShaper(shaper);
        auto widget = widgets.ConstructWidget(*objects, GeneratedType<T>::Id(), "Text");
        if (!widget) {
            return false;
        }

        handle = widget.Value().Handle();
        return static_cast<bool>(widgets.SetRoot(*objects, handle));
    }

    // 마지막 셰이핑의 첫 run 글꼴이다.
    FontStyle LastFont() const noexcept {
        return shaper->shapedRuns.IsEmpty() ? FontStyle{} : shaper->shapedRuns[0].font;
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    UniquePtr<ObjectRegistry> objects;
    SharedPtr<RunShaper> shaper;
    RootRef<WidgetTree> root;
    ObjectHandle handle;
};

// 기본값은 호스트 기본 글꼴의 Regular다. 이름은 대소문자를 가리지 않고, "None"은 첫 entry다.
TEST(UiWidget_WidgetFontConvertsToFontStyle) {
    SystemAllocator allocator;
    WidgetFont font(allocator);
    auto plain = ToFontStyle(font, 12);
    REQUIRE(plain);
    CHECK(plain.Value() == FontStyle{.size = 12});

    REQUIRE(MakeFont(font, TitleFont, "boldITALIC"));
    auto bold = ToFontStyle(font, 24);
    REQUIRE(bold);
    CHECK((bold.Value() == FontStyle{.typeface = Typeface::BoldItalic,
                                     .size = 24,
                                     .letterSpacing = Spacing,
                                     .skew = Skew,
                                     .font = TitleKey}));

    REQUIRE(font.typeface.TryAssign("None"));
    auto first = ToFontStyle(font, 24);
    REQUIRE(first);
    CHECK(first.Value().typeface == Typeface::First);

    REQUIRE(font.typeface.TryAssign("Widget Font Heading"));
    auto named = ToFontStyle(font, 24);
    REQUIRE(named);
    CHECK(TypefaceName(named.Value().typeface) == "Widget Font Heading");

    CHECK(ToFontStyle(font, 0).Error() == ErrorCode::InvalidArgument);
    CHECK(ToFontStyle(font, platform::PlatformMath::QuietNaN<float>()).Error() ==
          ErrorCode::InvalidArgument);
    font.skew = platform::PlatformMath::QuietNaN<float>();
    CHECK(ToFontStyle(font, 24).Error() == ErrorCode::InvalidArgument);
}

// 복사가 실패하면 값은 그대로다. 같음은 네 값을 모두 본다.
TEST(UiWidget_WidgetFontCopyKeepsValueOnFailure) {
    SystemAllocator allocator;
    rocks::test::NFailAllocator failing(allocator);
    WidgetFont source(allocator);
    REQUIRE(MakeFont(source, TitleFont, "Widget Font Name Longer Than Any Inline Storage"));
    WidgetFont copy(failing);
    REQUIRE(copy.asset.TryAssign(OtherFont, {}));
    failing.FailFromAttempt(1);
    CHECK(copy.TryAssign(source).Error() == ErrorCode::OutOfMemory);
    CHECK(copy.asset.asset == OtherFont && copy.typeface.View().IsEmpty());
    CHECK(copy.letterSpacing == 0 && copy.skew == 0);
    failing.DisableFailure();
    REQUIRE(copy.TryAssign(source));
    CHECK(copy == source);
    copy.letterSpacing = 0;
    CHECK(!(copy == source));
    copy.letterSpacing = source.letterSpacing;
    copy.skew = 0;
    CHECK(!(copy == source));
    copy.skew = source.skew;
    REQUIRE(copy.typeface.TryAssign("Bold"));
    CHECK(!(copy == source));
}

// 레이블은 글꼴을 바꾸면 다시 셰이핑하고, 크기를 바꿔도 글꼴이 남는다. 말줄임표도 같은 글꼴이다.
TEST(UiWidget_TextLabelWidgetShapesWithItsFont) {
    FontBench<TextLabelWidget> bench;
    REQUIRE(bench.Build(1));
    const auto access = bench.objects->OwnerAccess();
    ObjectAccessScope scope(access);
    auto borrowed = bench.objects->ResolveForWrite<TextLabelWidget>(access, bench.handle);
    REQUIRE(borrowed);
    TextLabelWidget& widget = *borrowed.Value().Get().Value();
    REQUIRE(widget.SetText(Text::FromValue("AB")));
    REQUIRE(widget.SetFontSize(10));
    WidgetFont font(bench.allocator);
    REQUIRE(MakeFont(font, TitleFont, "Bold"));
    // 화면에 붙기 전에 넣은 글꼴로 처음부터 셰이핑한다.
    REQUIRE(widget.SetFont(font));
    CHECK(widget.GetFont() == font);
    auto element = widget.TakeElement(*bench.objects);
    REQUIRE(element);
    FontStyle expected{.typeface = Typeface::Bold,
                       .size = 10,
                       .letterSpacing = Spacing,
                       .skew = Skew,
                       .font = TitleKey};
    CHECK(bench.LastFont() == expected);

    REQUIRE(widget.SetFontSize(20));
    expected.size = 20;
    CHECK(bench.LastFont() == expected);

    // 실패하면 앞 글꼴이 남고, 그 뒤의 글자도 앞 글꼴이다.
    WidgetFont other(bench.allocator);
    REQUIRE(MakeFont(other, OtherFont, "Light"));
    bench.shaper->failStyled = true;
    CHECK(widget.SetFont(other).Error() == ErrorCode::IoError);
    bench.shaper->failStyled = false;
    CHECK(widget.GetFont() == font);
    REQUIRE(widget.SetText(Text::FromValue("ABC")));
    CHECK(bench.LastFont() == expected);
    other.skew = platform::PlatformMath::QuietNaN<float>();
    CHECK(widget.SetFont(other).Error() == ErrorCode::InvalidArgument);
    CHECK(widget.GetFont() == font);
    other.skew = Skew;

    // 말줄임을 켜면 표지만 셰이핑한다.
    REQUIRE(widget.SetEllipsis(true));
    CHECK(bench.LastFont() == expected);
    REQUIRE(bench.shaper->shapedRuns.Size() == 1);
    CHECK(bench.shaper->shapedRuns[0].byteEnd == StringView("…").ByteCount());

    REQUIRE(widget.SetFont(other));
    CHECK(bench.LastFont().font == OtherKey && bench.LastFont().typeface == Typeface::Light);
    widget.ReleaseElements();
}

// 편집 칸은 상자가 있든 없든 처음 글자부터 위젯의 글꼴을 쓰고, 바꾸면 바로 반영한다.
template <class T>
void CheckEditableFont(uint32 seed) noexcept {
    FontBench<T> bench;
    REQUIRE(bench.Build(seed));
    const auto access = bench.objects->OwnerAccess();
    ObjectAccessScope scope(access);
    auto borrowed = bench.objects->template ResolveForWrite<T>(access, bench.handle);
    REQUIRE(borrowed);
    EditableTextWidget& widget = *borrowed.Value().Get().Value();
    REQUIRE(widget.SetText("AB"));
    REQUIRE(widget.SetFontSize(10));
    WidgetFont font(bench.allocator);
    REQUIRE(MakeFont(font, TitleFont, "Bold"));
    REQUIRE(widget.SetFont(font));
    auto element = widget.TakeElement(*bench.objects);
    REQUIRE(element);
    auto* box = ElementCast<EditableTextBox>(element.Value().Get());
    const EditableText& editor =
        box != nullptr ? box->Editor() : StaticElementCast<EditableText>(*element.Value());
    auto expected = ToFontStyle(font, 10);
    REQUIRE(expected);
    CHECK(editor.Font() == expected.Value());

    REQUIRE(widget.SetFontSize(20));
    expected = ToFontStyle(font, 20);
    REQUIRE(expected);
    CHECK(editor.Font() == expected.Value());

    WidgetFont other(bench.allocator);
    REQUIRE(MakeFont(other, OtherFont, "Light"));
    bench.shaper->failStyled = true;
    CHECK(widget.SetFont(other).Error() == ErrorCode::IoError);
    bench.shaper->failStyled = false;
    CHECK(widget.GetFont() == font && editor.Font() == expected.Value());
    REQUIRE(widget.SetFont(other));
    CHECK(widget.GetFont() == other);
    CHECK(editor.Font().font == OtherKey && editor.Font().typeface == Typeface::Light);
    CHECK(editor.GetText() == "AB");
    widget.ReleaseElements();
}

TEST(UiWidget_EditableTextWidgetUsesItsFont) {
    CheckEditableFont<EditableTextWidget>(2);
}

TEST(UiWidget_EditableTextBoxWidgetUsesItsFont) {
    CheckEditableFont<EditableTextBoxWidget>(3);
}

// 마크다운은 문서 글꼴의 Bold(제목)와 Mono(코드)를 쓴다.
TEST(UiWidget_MarkdownWidgetUsesItsFontForEveryBlock) {
    FontBench<MarkdownWidget> bench;
    REQUIRE(bench.Build(4));
    const auto access = bench.objects->OwnerAccess();
    ObjectAccessScope scope(access);
    auto borrowed = bench.objects->ResolveForWrite<MarkdownWidget>(access, bench.handle);
    REQUIRE(borrowed);
    MarkdownWidget& widget = *borrowed.Value().Get().Value();
    REQUIRE(widget.SetFontSize(10));
    REQUIRE(widget.SetText(Text::FromValue("A `B`")));
    auto element = widget.TakeElement(*bench.objects);
    REQUIRE(element);
    const auto& runs = bench.shaper->shapedRuns;
    REQUIRE(runs.Size() == 2);
    CHECK(runs[0].font == FontStyle{.size = 10});

    WidgetFont font(bench.allocator);
    REQUIRE(MakeFont(font, TitleFont, "Light"));
    REQUIRE(widget.SetFont(font));
    auto body = ToFontStyle(font, 10);
    REQUIRE(body);
    REQUIRE(runs.Size() == 2);
    CHECK(runs[0].font == body.Value());
    CHECK(runs[1].font.font == TitleKey && runs[1].font.typeface == Typeface::Mono);

    REQUIRE(widget.SetFontSize(12));
    CHECK(runs[0].font.font == TitleKey && runs[0].font.size == 12);
    REQUIRE(widget.SetText(Text::FromValue("# H")));
    REQUIRE(runs.Size() == 1);
    CHECK(runs[0].font.font == TitleKey && runs[0].font.typeface == Typeface::Bold);

    WidgetFont other(bench.allocator);
    REQUIRE(MakeFont(other, OtherFont, "Light"));
    bench.shaper->failNext = true;
    CHECK(widget.SetFont(other).Error() == ErrorCode::IoError);
    bench.shaper->failNext = false;
    CHECK(widget.GetFont() == font);
    REQUIRE(widget.RefreshText());
    CHECK(runs[0].font.font == TitleKey);
    widget.ReleaseElements();
}

// 스타일의 글꼴은 바깥 글꼴을 통째로 바꾸고, typeface와 기울임은 그 뒤에 덮는다. 끄면 위젯의
// 글꼴을 잇는다.
TEST(UiWidget_RichTextStyleFontOverridesInOrder) {
    RichBench bench;
    REQUIRE(bench.Build(11, "A<font>B</><face>C</><plain>D</><slant>E</>"));
    const auto access = bench.objects->OwnerAccess();
    ObjectAccessScope scope(access);
    auto borrowed = bench.objects->ResolveForWrite<RichTextBlockWidget>(access, bench.handle);
    REQUIRE(borrowed);
    RichTextBlockWidget& widget = *borrowed.Value().Get().Value();
    REQUIRE(widget.SetFontSize(10));
    WidgetFont font(bench.allocator);
    REQUIRE(MakeFont(font, TitleFont, "Black"));
    REQUIRE(widget.SetFont(font));

    Array<RichTextStyle> rows(bench.allocator);
    const StringView names[] = {"font", "face", "plain", "slant"};
    for (const StringView name : names) {
        auto row = rows.TryEmplaceBack(bench.allocator);
        REQUIRE(row);
        REQUIRE(row.Value()->name.TryAssign(name));
    }

    // 글꼴만 덮는다. 자간과 기울임도 이 글꼴의 값(0)이 된다.
    rows[0].overrideFont = true;
    REQUIRE(rows[0].font.asset.TryAssign(OtherFont, {}));
    REQUIRE(rows[0].font.typeface.TryAssign("Light"));
    // typeface가 글꼴보다 뒤다.
    rows[1].overrideFont = true;
    REQUIRE(MakeFont(rows[1].font, OtherFont, "Light"));
    rows[1].overrideTypeface = true;
    rows[1].typeface = WidgetTypeface::Medium;
    // 끈 글꼴은 값이 있어도 쓰지 않는다.
    REQUIRE(MakeFont(rows[2].font, OtherFont, "Light"));
    // 비운 글꼴은 호스트 기본 글꼴의 Regular로 되돌리고, 기울임은 그 짝이다.
    rows[3].overrideFont = true;
    rows[3].overrideItalic = true;
    rows[3].italic = true;
    REQUIRE(widget.SetStyles(rows.View()));

    auto element = widget.TakeElement(*bench.objects);
    REQUIRE(element);
    const auto& runs = bench.shaper->shapedRuns;
    REQUIRE(runs.Size() == 5);
    auto base = ToFontStyle(font, 10);
    REQUIRE(base);
    CHECK(runs[0].font == base.Value());
    CHECK((runs[1].font == FontStyle{.typeface = Typeface::Light, .size = 10, .font = OtherKey}));
    CHECK((runs[2].font == FontStyle{.typeface = Typeface::Medium,
                                     .size = 10,
                                     .letterSpacing = Spacing,
                                     .skew = Skew,
                                     .font = OtherKey}));
    CHECK(runs[3].font == base.Value());
    CHECK((runs[4].font == FontStyle{.typeface = Typeface::Italic, .size = 10}));

    // 잘못된 글꼴은 켠 행에서만 거부한다.
    rows[0].font.skew = platform::PlatformMath::QuietNaN<float>();
    CHECK(widget.SetStyles(rows.View()).Error() == ErrorCode::InvalidArgument);
    rows[0].overrideFont = false;
    CHECK(widget.SetStyles(rows.View()));
    widget.ReleaseElements();
}

// 시트의 Default 행이 글꼴도 typeface도 덮지 않으면 위젯의 글꼴을 따른다. 글꼴을 덮으면 태그 없는
// 글자와 그 안의 태그가 모두 그 글꼴이다.
TEST(UiWidget_RichTextDefaultRowFollowsWidgetFont) {
    RichBench bench;
    REQUIRE(bench.Build(12, "A<upright>B</>"));
    const auto access = bench.objects->OwnerAccess();
    ObjectAccessScope scope(access);
    auto borrowed = bench.objects->ResolveForWrite<RichTextBlockWidget>(access, bench.handle);
    REQUIRE(borrowed);
    RichTextBlockWidget& widget = *borrowed.Value().Get().Value();
    REQUIRE(widget.SetFontSize(10));
    WidgetFont font(bench.allocator);
    REQUIRE(MakeFont(font, TitleFont, "Black"));
    REQUIRE(widget.SetFont(font));

    Array<RichTextStyle> rows(bench.allocator);
    const StringView names[] = {RichTextStyleSheetData::DefaultStyleName, "upright"};
    for (const StringView name : names) {
        auto row = rows.TryEmplaceBack(bench.allocator);
        REQUIRE(row);
        REQUIRE(row.Value()->name.TryAssign(name));
    }

    rows[0].overrideItalic = true;
    rows[0].italic = true;
    rows[1].overrideItalic = true;
    rows[1].italic = false;
    auto italic = RichTextStyleSheetData::TryCreate(rows.View(), bench.allocator);
    REQUIRE(italic);
    REQUIRE(widget.SetStyleSheet(italic.Value()));
    auto element = widget.TakeElement(*bench.objects);
    REQUIRE(element);
    const auto& runs = bench.shaper->shapedRuns;
    REQUIRE(runs.Size() == 2);
    CHECK(runs[0].font.font == TitleKey && runs[0].font.typeface == Typeface::BlackItalic);
    CHECK(runs[1].font.font == TitleKey && runs[1].font.typeface == Typeface::Black);
    CHECK(runs[0].font.letterSpacing == Spacing && runs[0].font.skew == Skew);

    // 위젯의 글꼴을 바꾸면 Default 행도 따라 바뀐다.
    REQUIRE(font.typeface.TryAssign("Bold"));
    REQUIRE(widget.SetFont(font));
    REQUIRE(runs.Size() == 2);
    CHECK(runs[0].font.typeface == Typeface::BoldItalic);
    CHECK(runs[1].font.typeface == Typeface::Bold);

    rows[0].overrideFont = true;
    REQUIRE(rows[0].font.asset.TryAssign(OtherFont, {}));
    auto replaced = RichTextStyleSheetData::TryCreate(rows.View(), bench.allocator);
    REQUIRE(replaced);
    REQUIRE(widget.SetStyleSheet(replaced.Value()));
    REQUIRE(runs.Size() == 2);
    CHECK((runs[0].font == FontStyle{.typeface = Typeface::Italic, .size = 10, .font = OtherKey}));
    CHECK((runs[1].font == FontStyle{.size = 10, .font = OtherKey}));

    // 셰이핑이 실패하면 앞 글꼴과 화면을 유지한다.
    REQUIRE(widget.SetOverrideDefaultStyle(true));
    WidgetFont other(bench.allocator);
    REQUIRE(MakeFont(other, OtherFont, "Light"));
    bench.shaper->failNext = true;
    CHECK(widget.SetFont(other).Error() == ErrorCode::IoError);
    CHECK(widget.GetFont() == font);
    REQUIRE(widget.RefreshText());
    CHECK(runs[0].font.font == TitleKey && runs[0].font.typeface == Typeface::Bold);
    widget.ReleaseElements();
}

// 글꼴 속성은 에셋(template byte)에 저장되고 화면의 레이블에 간다. 정하지 않은 에셋(이 속성이 없던
// 옛 에셋과 같다)은 기본값이다.
TEST(UiWidget_WidgetFontSurvivesTheTemplate) {
    SystemAllocator allocator;
    TypeRegistry types(allocator);
    ModuleRegistration modules(types, allocator);
    REQUIRE(RegisterWidgetTypes(modules));
    ObjectRegistry objects(allocator, types, {0x464f4e, 20});
    const auto access = objects.OwnerAccess();
    ObjectAccessScope scope(access);
    WidgetFont font(allocator);
    REQUIRE(MakeFont(font, TitleFont, "Bold"));
    const WidgetFont unset(allocator);
    for (const bool assigned : {false, true}) {
        auto made = objects.NewObject<WidgetAsset>(access, GeneratedType<WidgetAsset>::Id());
        REQUIRE(made);
        auto borrowed = objects.ResolveForWrite<WidgetAsset>(access, made.Value().Handle());
        REQUIRE(borrowed);
        WidgetAsset& asset = *borrowed.Value().Get().Value();
        REQUIRE(asset.Initialize(objects));
        auto treeBorrow = objects.ResolveForWrite<WidgetTree>(access, asset.Tree());
        REQUIRE(treeBorrow);
        WidgetTree& tree = *treeBorrow.Value().Get().Value();
        auto created =
            tree.ConstructWidget(objects, GeneratedType<RichTextBlockWidget>::Id(), "Title");
        REQUIRE(created);
        REQUIRE(tree.SetRoot(objects, created.Value().Handle()));
        auto source =
            objects.ResolveForWrite<RichTextBlockWidget>(access, created.Value().Handle());
        REQUIRE(source);
        RichTextBlockWidget& authored = *source.Value().Get().Value();
        REQUIRE(authored.SetText(Text::FromValue("<title>A</>B")));
        if (assigned) {
            REQUIRE(authored.SetFont(font));
            RichTextStyle style(allocator);
            REQUIRE(style.name.TryAssign("title"));
            style.overrideFont = true;
            REQUIRE(style.font.asset.TryAssign(OtherFont, {}));
            REQUIRE(authored.SetStyles({&style, 1}));
        }

        auto compiled = asset.Compile(objects, allocator);
        REQUIRE(compiled);
        auto instance = compiled.Value().Instantiate(objects);
        REQUIRE(instance);
        auto screen = objects.Resolve<UserWidget>(access, instance.Value().Handle());
        REQUIRE(screen);
        auto copyTree =
            objects.ResolveForWrite<WidgetTree>(access, screen.Value().Get().Value()->Tree());
        REQUIRE(copyTree);
        WidgetTree& widgets = *copyTree.Value().Get().Value();
        auto shaper = SharedPtr<RunShaper>::TryMake(allocator, allocator);
        REQUIRE(shaper);
        widgets.SetTextShaper(shaper.Value());
        auto copy = objects.ResolveForWrite<RichTextBlockWidget>(access, widgets.RootWidget());
        REQUIRE(copy);
        RichTextBlockWidget& rich = *copy.Value().Get().Value();
        CHECK(rich.GetFont() == (assigned ? font : unset));

        // 화면의 글자도 저장한 글꼴과 스타일로 셰이핑한다(정하지 않았으면 모르는 태그라 run
        // 하나다).
        auto element = rich.TakeElement(objects);
        REQUIRE(element);
        const auto& runs = shaper.Value()->shapedRuns;
        REQUIRE(runs.Size() == (assigned ? 2u : 1u));
        CHECK(runs[0].font.font == (assigned ? OtherKey : UiAssetKey{}));
        CHECK(runs[0].font.typeface == Typeface::Regular);
        CHECK(runs[runs.Size() - 1].font.font == (assigned ? TitleKey : UiAssetKey{}));
        rich.ReleaseElements();
    }
}

} // namespace rocks::ui::widget_font_tests

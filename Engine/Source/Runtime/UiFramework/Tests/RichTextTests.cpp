#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>
#include <UiCore/PaintList.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Text/RichText/RichText.h>

#include "RichTextTestSupport.h"
#include "TextContextTestSupport.h"

// RichText 시험이다(Docs/Design/UiToolkit 27.3–27.5·27.9절 UW4r3): 글꼴이 바뀌는 곳에서만 run을
// 나눔, 중첩 합성(Italic + Bold → BoldItalic), 색·바탕 장식, 알 수 없는 태그, 아이콘 객체
// 자리·가운데 맞춤, 인라인 Element 자식·크기 변화, 접근 글자(alt), 말줄임으로 숨은 객체, 창의
// 언어로 다시 분석(Docs/Design/Localization 9.2b절 LZ2b4b1).

namespace rocks::ui {

namespace {

// 언어 전환 시험의 문구다(번역문의 닫히지 않은 태그는 글자 그대로다).
constexpr TextId RichLanguageId{0x4C5A323442315254ULL, 1};
constexpr uint64 RichLanguageRevision = 1;
constexpr char RichLanguageSource[] = "<b>Hello</> world";
constexpr char RichLanguageGerman[] = "<b>Hallo Welt";
constexpr Vec2 RichLanguageViewport{400, 100};

// <widget/>을 고정 크기 버튼으로 바꾼다(기준선에 아래를 맞춘다).
class RichTestWidgetDecorator final : public RichTextDecorator {
public:
    bool Supports(const RichTextTagView& tag) const noexcept override {
        return tag.Name() == "widget";
    }

    Result<RichTextDecoration> Decorate(Allocator& allocator, const RichTextTagView&,
                                        const FontStyle&) noexcept override {
        auto made = SharedPtr<Button>::TryMake(allocator, allocator);
        if (!made) {
            return Result<RichTextDecoration>::Failure(made.Error());
        }

        button = made.Value();
        button->SetDesiredSize({30, 12});
        RichTextDecoration decoration;
        decoration.object = true;
        decoration.kind = RichTextObjectKind::Element;
        decoration.element = button;
        decoration.baselineOffset = 0.0f;
        decoration.alt = "[button]";
        return Result<RichTextDecoration>::Success(Move(decoration));
    }

    SharedPtr<Button> button;
};

} // namespace

// 색만 바뀌는 곳은 run을 나누지 않고, 글꼴(크기·굵기)이 바뀌는 곳만 나눈다. 중첩은 안쪽이 정한
// 항목만 덮는다 — Italic 안 Bold는 BoldItalic이다.
TEST(UiFramework_RichTextSplitsRunsOnlyWhereTheFontChanges) {
    SystemAllocator allocator;
    RichBench bench(allocator);
    REQUIRE(bench.Make());
    REQUIRE(bench.Set("ab<Warning>cd</>ef<Italic>g<Bold>h</></>"));
    CHECK(bench.rich->GetPlainText() == "abcdefgh");
    const auto runs = bench.shaper->runs.View();
    REQUIRE(runs.Size() == 3);
    CHECK(runs[0].byteEnd == 6 && runs[0].font.typeface == Typeface::Regular);
    CHECK(runs[1].byteEnd == 7 && runs[1].font.typeface == Typeface::Italic);
    CHECK(runs[2].byteEnd == 8 && runs[2].font.typeface == Typeface::BoldItalic);
    // 색은 클러스터 장식이다(Warning 슬롯 — 레이블 색 대신).
    const auto decorations = bench.rich->Label()->Decorations();
    REQUIRE(decorations.Size() == 8);
    CHECK(!decorations[0].color);
    CHECK(decorations[2].color == Optional<ColorRef>(ColorRef::FromTheme(ThemeSlot::Warning)));
    // Code는 Mono + Input 바탕이다.
    REQUIRE(bench.Set("<Code>x</>"));
    CHECK(bench.shaper->runs[0].font.typeface == Typeface::Mono);
    CHECK(bench.rich->Label()->Decorations()[0].highlight ==
          Optional<ColorRef>(ColorRef::FromTheme(ThemeSlot::Input)));
    // 앱 스타일을 더하고 다시 만든다.
    REQUIRE(bench.rich->Styles().Set("Big", {.size = 20.0f, .underline = true}));
    REQUIRE(bench.Set("a<Big>b</>"));
    CHECK(bench.shaper->runs.Size() == 2 && bench.shaper->runs[1].font.size == 20.0f);
    CHECK(bench.rich->Label()->Decorations()[1].underline == LabelUnderline::Solid);
}

// 알 수 없는 범위 태그는 내용만 바깥 스타일로 남고, 알 수 없는 자체 닫힘은 아무것도 넣지 않는다.
TEST(UiFramework_RichTextKeepsUnknownTagContent) {
    SystemAllocator allocator;
    RichBench bench(allocator);
    REQUIRE(bench.Make());
    REQUIRE(bench.Set("<Bold>a<nope>b</>c</><gone/>d"));
    CHECK(bench.rich->GetPlainText() == "abcd");
    REQUIRE(bench.shaper->runs.Size() == 2);
    CHECK(bench.shaper->runs[0].byteEnd == 3 &&
          bench.shaper->runs[0].font.typeface == Typeface::Bold);
}

// 아이콘은 U+FFFC 객체 클러스터이고 글자 상자 가운데에 놓인다. 접근 글자는 alt다.
TEST(UiFramework_RichTextPlacesIconsOnTheTextMiddle) {
    SystemAllocator allocator;
    RichBench bench(allocator);
    REQUIRE(bench.Make());
    REQUIRE(
        bench.Set("a<icon src=\"Common/Settings\" size=\"8\" color=\"Primary\" alt=\"gear\"/>b"));
    CHECK(bench.rich->GetPlainText() == "a\xEF\xBF\xBC"
                                        "b");
    CHECK(bench.rich->DefaultAccessibleText().SourcePattern() == "agearb");
    REQUIRE(bench.rich->ObjectCount() == 1);
    CHECK(bench.rich->ObjectKind(0) == RichTextObjectKind::Icon);
    REQUIRE(bench.Layout({200, 40}));
    const Optional<Box2<float>> bounds = bench.rich->ObjectBounds(0);
    REQUIRE(bounds);
    // 문단 A = 10, D = 12.5 − 10 = 2.5: 가운데 = 기준선 − (A − D)/2 = 10 − 3.75. 높이 8 아이콘은
    // 그 가운데 ±4다. 줄 기준선은 최대 ascent(글자 10)다.
    CHECK(math::Abs(bounds->min.x - 5) < 0.001f && math::Abs(bounds->max.x - 13) < 0.001f);
    CHECK(math::Abs(bounds->min.y - (10 - 3.75f - 4)) < 0.001f);
    CHECK(math::Abs(bounds->max.y - (10 - 3.75f + 4)) < 0.001f);
    // 벡터 이미지 해석기가 없는 목록에는 아이콘을 기록하지 않지만 그리기는 성공한다.
    PaintList paint(allocator);
    REQUIRE(bench.rich->Paint(paint, 0));
    // src가 없으면 데코레이터 실패 — 경고 뒤 알 수 없는 태그처럼(아무것도 넣지 않음)이다.
    REQUIRE(bench.Set("a<icon size=\"8\"/>b"));
    CHECK(bench.rich->GetPlainText() == "ab" && bench.rich->ObjectCount() == 0);
}

// 인라인 Element는 자식이 되어 그 자리에 놓이고, 원하는 크기가 바뀌면 다시 셰이핑 없이 줄을 다시
// 나눈다. 말줄임으로 숨으면 크기 0이다.
TEST(UiFramework_RichTextInlineElementsFollowTheirDesiredSize) {
    SystemAllocator allocator;
    RichBench bench(allocator);
    REQUIRE(bench.Make());
    auto decorator = SharedPtr<RichTestWidgetDecorator>::TryMake(allocator);
    REQUIRE(decorator);
    REQUIRE(bench.rich->AddDecorator(decorator.Value()));
    REQUIRE(bench.Set("ab<widget/>c"));
    REQUIRE(decorator.Value()->button);
    CHECK(bench.rich->ChildCount() == 2);
    CHECK(bench.rich->DefaultAccessibleText().SourcePattern() == "ab[button]c");
    REQUIRE(bench.Layout({200, 40}));
    REQUIRE(bench.Layout({200, 40}));
    const Geometry& placed = decorator.Value()->button->GetGeometry();
    // a·b(폭 5씩) 뒤, 아래가 기준선에 붙는다 — 버튼(12)이 글자(10)보다 높아 줄 기준선이 12라 위는
    // 0이다.
    CHECK(math::Abs(placed.layout.Apply({}).x - 10) < 0.001f);
    CHECK(math::Abs(placed.layout.Apply({}).y) < 0.001f);
    CHECK(placed.size == Vec2(30, 12));
    const usize shaped = bench.shaper->runs.Size();
    decorator.Value()->button->SetDesiredSize({50, 12});
    REQUIRE(bench.Layout({200, 40}));
    REQUIRE(bench.Layout({200, 40}));
    CHECK(decorator.Value()->button->GetGeometry().size == Vec2(50, 12));
    CHECK(bench.shaper->runs.Size() == shaped);
    // 끝 말줄임으로 객체가 잘리면 크기 0으로 놓는다.
    REQUIRE(bench.rich->SetOverflow(TextOverflow::End));
    REQUIRE(bench.Layout({20, 40}));
    CHECK(!bench.rich->ObjectBounds(0));
    CHECK(decorator.Value()->button->GetGeometry().size == Vec2(0, 0));
}

// 붙은 창의 언어로 풀어 분석하고, 언어가 바뀌면 다시 분석한다(푼 글자가 같으면 하지 않는다).
// 번역문 마크업이 틀려도 실패가 아니다(글자 그대로 — RichTextMarkup 규칙).
TEST(UiFramework_RichTextFollowsTheHostLanguage) {
    // 공급자는 Application보다 오래 산다(먼저 선언).
    SystemAllocator providerAllocator;
    SwitchingTextContextProvider provider(providerAllocator);
    SystemAllocator allocator;
    RichBench bench(allocator);
    REQUIRE(bench.Make());
    REQUIRE(bench.rich->SetText(
        MakeTestLocalizedText(RichLanguageId, RichLanguageRevision, RichLanguageSource)));
    CHECK(bench.rich->GetPlainText() == "Hello world");
    Application app(allocator);
    app.SetTextContextProvider(&provider);
    app.SetRoot(bench.rich);
    const Geometry viewport = Geometry::Root(RichLanguageViewport, {});
    REQUIRE(app.PrepareLayout(viewport, 1));
    CHECK(bench.rich->GetPlainText() == "Hello world");

    // 번역이 없는 언어로 바뀌면 푼 글자가 같아 다시 셰이핑하지 않는다.
    uint32 shaped = bench.shaper->shapeCalls;
    provider.Set(MakeTestTextContext("fr", {}));
    REQUIRE(app.PrepareLayout(viewport, 1));
    CHECK(bench.shaper->shapeCalls == shaped);
    // 글꼴 언어가 바뀌었으면(셰이퍼 세대) 같은 글자도 다시 만든다(Localization 9.3절 LZ3f1).
    bench.shaper->generation = 1;
    provider.Set(MakeTestTextContext("fr", {}));
    REQUIRE(app.PrepareLayout(viewport, 1));
    CHECK(bench.shaper->shapeCalls > shaped);
    CHECK(bench.rich->GetPlainText() == "Hello world");
    shaped = bench.shaper->shapeCalls;
    provider.Set(MakeTestTextContext("fr", {}));
    REQUIRE(app.PrepareLayout(viewport, 1));
    CHECK(bench.shaper->shapeCalls == shaped);

    const CatalogEntry entries[] = {{RichLanguageId, RichLanguageRevision, RichLanguageGerman}};
    provider.Set(MakeTestTextContext("de", Span<const CatalogEntry>(entries)));
    REQUIRE(app.PrepareLayout(viewport, 1));
    CHECK(bench.rich->GetPlainText() == RichLanguageGerman);
    CHECK(bench.shaper->shapeCalls > shaped);
    // 붙은 채 다시 맡기면 그 창의 언어로 바로 풀고, 다음 측정은 다시 셰이핑하지 않는다.
    REQUIRE(bench.rich->SetText(
        MakeTestLocalizedText(RichLanguageId, RichLanguageRevision, RichLanguageSource)));
    CHECK(bench.rich->GetPlainText() == RichLanguageGerman);
    const uint32 rebound = bench.shaper->shapeCalls;
    REQUIRE(app.PrepareLayout(viewport, 1));
    CHECK(bench.shaper->shapeCalls == rebound);
    // 원문 문맥으로 돌아오면 다시 원문이다.
    provider.Set(TextContextSnapshot::Source());
    REQUIRE(app.PrepareLayout(viewport, 1));
    CHECK(bench.rich->GetPlainText() == "Hello world");
}

// 언어 전환의 다시 분석이 레이블을 바꾼 뒤 실패하면 Error 로그와 함께 마지막으로 보인 글자로
// 되돌리고, 다음 전환에 다시 시도한다(보인 글자 기록이 그대로라).
TEST(UiFramework_RichTextKeepsItsTextWhenTheLanguageRebuildFails) {
    SystemAllocator providerAllocator;
    SwitchingTextContextProvider provider(providerAllocator);
    SystemAllocator allocator;
    RichBench bench(allocator);
    REQUIRE(bench.Make());
    REQUIRE(bench.rich->SetText(
        MakeTestLocalizedText(RichLanguageId, RichLanguageRevision, RichLanguageSource)));
    Application app(allocator);
    app.SetTextContextProvider(&provider);
    app.SetRoot(bench.rich);
    const Geometry viewport = Geometry::Root(RichLanguageViewport, {});
    REQUIRE(app.PrepareLayout(viewport, 1));

    const CatalogEntry entries[] = {{RichLanguageId, RichLanguageRevision, RichLanguageGerman}};
    bench.shaper->failAfterShaping = 1;
    provider.Set(MakeTestTextContext("de", Span<const CatalogEntry>(entries)));
    REQUIRE(app.PrepareLayout(viewport, 1));
    CHECK(bench.shaper->failAfterShaping == 0);
    CHECK(bench.rich->GetPlainText() == "Hello world");
    CHECK(bench.shaper->last.View() == "Hello world");

    provider.Set(MakeTestTextContext("de", Span<const CatalogEntry>(entries)));
    REQUIRE(app.PrepareLayout(viewport, 1));
    CHECK(bench.rich->GetPlainText() == RichLanguageGerman);
    CHECK(bench.shaper->last.View() == StringView(RichLanguageGerman));
}

} // namespace rocks::ui

#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>
#include <UiCore/PaintList.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Text/RichText/RichText.h>

// RichText 시험이다(Docs/Design/UiToolkit 27.3–27.5·27.9절 UW4r3): 글꼴이 바뀌는 곳에서만 run을
// 나눔, 중첩 합성(Italic + Bold → BoldItalic), 색·바탕 장식, 알 수 없는 태그, 아이콘 객체
// 자리·가운데 맞춤, 인라인 Element 자식·크기 변화, 접근 글자(alt), 말줄임으로 숨은 객체.

namespace rocks::ui {

namespace {

// 셰이퍼는 받은 run을 기록하고, 글자는 byte마다 폭 = 글꼴 크기 / 2인 클러스터(글리프 없음, 글꼴
// ascent = 크기, descent = 크기 / 4)다.
class RichTestShaper final : public TextShaper {
public:
    explicit RichTestShaper(Allocator& allocator) noexcept
        : runs(allocator), allocator_(allocator) {
    }

    Result<void> Shape(TextLabel& label, const Text& text, float size) noexcept override {
        TextPersistentView view;
        auto form = text.TryGetPersistentForm(view);
        if (!form) {
            return form;
        }

        const TextShapeRun run[] = {{.byteEnd = view.source.ByteCount(), .font = {.size = size}}};
        return ShapeRuns(allocator_, label, view.source, run, {.defaultFont = {.size = size}});
    }

    Result<void> ShapeRuns(Allocator&, TextLabel& label, StringView plain,
                           Span<const TextShapeRun> shapeRuns,
                           const ParagraphShapeOptions& options) noexcept override {
        runs.Clear();
        if (!runs.TryAppend(shapeRuns)) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        Array<text::TextCluster> clusters(allocator_);
        usize start = 0;
        for (const TextShapeRun& run : shapeRuns) {
            if (run.object) {
                auto added = clusters.TryPushBack({.byteEnd = run.byteEnd,
                                                   .advance = run.objectAdvance,
                                                   .breakAfter = true,
                                                   .hasMetrics = true,
                                                   .ascent = run.objectAscent,
                                                   .descent = run.objectDescent});
                if (!added) {
                    return added;
                }

                start = run.byteEnd;
                continue;
            }

            // 코드 포인트마다 한 클러스터다(이어지는 byte 10xxxxxx는 앞 클러스터에 붙인다).
            for (usize byte = start; byte < run.byteEnd; ++byte) {
                usize end = byte + 1;
                while (end < run.byteEnd &&
                       (static_cast<uint8>(plain.Data()[end]) & 0xC0) == 0x80) {
                    ++end;
                }

                const usize clusterEnd = end;
                byte = end - 1;
                auto added = clusters.TryPushBack({.byteEnd = clusterEnd,
                                                   .advance = run.font.size * 0.5f,
                                                   .breakAfter = true,
                                                   .hasMetrics = true,
                                                   .ascent = run.font.size,
                                                   .descent = run.font.size * 0.25f});
                if (!added) {
                    return added;
                }
            }

            start = run.byteEnd;
        }

        const float size = options.defaultFont.size;
        return label.SetShapedText(plain, clusters.View(), {}, size * 1.25f, false, {}, size);
    }

    Array<TextShapeRun> runs;

private:
    Allocator& allocator_;
};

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

constexpr float RichTestFontSize = 10.0f;

struct RichBench {
    explicit RichBench(Allocator& allocator) noexcept : allocator(allocator) {
    }

    bool Make() noexcept {
        auto madeShaper = SharedPtr<RichTestShaper>::TryMake(allocator, allocator);
        if (!madeShaper) {
            return false;
        }

        shaper = madeShaper.Value();
        auto made = SharedPtr<RichText>::TryMake(allocator, allocator, shaper);
        if (!made || !made.Value()->Initialize({.font = {.size = RichTestFontSize}})) {
            return false;
        }

        rich = made.Value();
        return true;
    }

    bool Set(StringView markup) noexcept {
        auto text = Text::Invariant(allocator, markup);
        return text && rich->SetText(text.Value());
    }

    bool Layout(Vec2 size) noexcept {
        return rich->Prepass(1) && rich->Arrange(Geometry::Root(size, {}));
    }

    Allocator& allocator;
    SharedPtr<RichTestShaper> shaper;
    SharedPtr<RichText> rich;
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
    CHECK(bench.rich->DefaultAccessibleText() == "agearb");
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
    CHECK(bench.rich->DefaultAccessibleText() == "ab[button]c");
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

} // namespace rocks::ui

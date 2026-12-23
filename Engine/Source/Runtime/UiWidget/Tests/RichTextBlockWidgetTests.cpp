#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>
#include <UiWidget/Text/RichTextBlockWidget.generated.h>
#include <UiFramework/Text/RichText/RichText.h>
#include <UiWidget/Text/RichTextImageDecorator.h>
#include <UiWidget/Core/WidgetTree.generated.h>

namespace rocks::ui {

namespace {

// 테스트 셰이퍼는 ASCII와 인라인 객체만 처리한다(글자 폭 4, 높이 8 상자). 실제 GPU 없이도 아틀라스
// 선택과 색을 검증한다. 리치 텍스트는 ShapeRuns로 오므로 run대로 클러스터를 만든다.
class RunShaper final : public TextShaper {
public:
    explicit RunShaper(Allocator& allocator) noexcept
        : shapedRuns(allocator), allocator_(allocator) {
    }

    // 마지막으로 셰이핑한 run이다.
    Array<TextShapeRun> shapedRuns;
    // 켜면 다음 셰이핑 한 번이 IoError다.
    bool failNext = false;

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
                           Span<const TextShapeRun> runs,
                           const ParagraphShapeOptions& options) noexcept override {
        if (failNext) {
            failNext = false;
            return Result<void>::Failure(ErrorCode::IoError);
        }

        shapedRuns.Clear();
        if (auto kept = shapedRuns.TryAppend(runs); !kept) {
            return kept;
        }

        Array<text::TextCluster> clusters(allocator_);
        Array<LabelGlyph> glyphs(allocator_);
        const PaintGlyph letter{{0, 0}, {4, 8}, {0, 1}, {{0, 0}, {1, 1}}};
        usize start = 0;
        for (const TextShapeRun& run : runs) {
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

            for (usize byte = start; byte < run.byteEnd; ++byte) {
                auto added =
                    clusters.TryPushBack({.byteEnd = byte + 1, .advance = 4, .breakAfter = true});
                if (added) {
                    added = glyphs.TryPushBack({clusters.Size() - 1, letter});
                }

                if (!added) {
                    return added;
                }
            }

            start = run.byteEnd;
        }

        return label.SetShapedText(plain, clusters.View(), glyphs.View(), options.defaultFont.size,
                                   false);
    }

private:
    Allocator& allocator_;
};

// 트리에 서식 텍스트 하나를 붙인 시험 화면이다.
struct RichBench {
    RichBench() noexcept : types(allocator), modules(types, allocator) {
    }

    bool Build(uint32 seed, StringView markup) noexcept {
        if (!RegisterWidgetTypes(modules)) {
            return false;
        }

        auto made = UniquePtr<ObjectRegistry>::TryMake(allocator, allocator, types,
                                                       ContextId{0x524943, seed});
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
        auto rich =
            widgets.ConstructWidget(*objects, GeneratedType<RichTextBlockWidget>::Id(), "Rich");
        if (!rich) {
            return false;
        }

        handle = rich.Value().Handle();
        auto widget = objects->ResolveForWrite<RichTextBlockWidget>(access, handle);
        const Text text = Text::FromValue(markup);
        return widget && text.IsValid() && widget.Value().Get().Value()->SetText(text);
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    UniquePtr<ObjectRegistry> objects;
    SharedPtr<RunShaper> shaper;
    RootRef<WidgetTree> root;
    ObjectHandle handle;
};

// 글자 폭 4, 높이 8 상자를 그린 색이다(그리지 못하면 빈 목록).
Array<LinearColor> PaintedColors(Allocator& allocator, Element& element) noexcept {
    constexpr Vec2 PaintArea{200, 50};
    Array<LinearColor> colors(allocator);
    PaintList list(allocator);
    if (!element.Prepass(1) || !element.Arrange(Geometry::Root(PaintArea, {})) ||
        !element.Paint(list, 0)) {
        return colors;
    }

    for (const auto& box : list.Boxes()) {
        if (!colors.TryPushBack(box.color)) {
            colors.Clear();
            return colors;
        }
    }

    return colors;
}

} // namespace

TEST(UiWidget_RichTextStylesAndInlineImagePreserveClusterLayout) {
    SystemAllocator allocator;
    TypeRegistry types(allocator);
    ModuleRegistration modules(types, allocator);
    REQUIRE(RegisterWidgetTypes(modules));
    ObjectRegistry objects(allocator, types, {0x554957, 41});
    const auto access = objects.OwnerAccess();
    ObjectAccessScope scope(access);

    auto root = objects.NewObject<WidgetTree>(access, GeneratedType<WidgetTree>::Id());
    REQUIRE(root);
    auto tree = objects.ResolveForWrite<WidgetTree>(access, root.Value().Handle());
    REQUIRE(tree);
    auto* widgets = tree.Value().Get().Value();
    auto handle =
        widgets->ConstructWidget(objects, GeneratedType<RichTextBlockWidget>::Id(), "Tooltip");
    REQUIRE(handle);
    auto rich = objects.ResolveForWrite<RichTextBlockWidget>(access, handle.Value().Handle());
    REQUIRE(rich);
    auto* widget = rich.Value().Get().Value();

    auto shaper = SharedPtr<RunShaper>::TryMake(allocator, allocator);
    auto decorator = SharedPtr<RichTextImageDecorator>::TryMake(allocator, allocator);
    REQUIRE(shaper && decorator);
    REQUIRE(decorator.Value()->SetImage("coin", {{0, 0}, {8, 8}, {1, 1}, {{0, 0}, {1, 1}}}));
    widgets->SetTextShaper(shaper.Value());
    RichTextStyle style(allocator);
    REQUIRE(style.name.TryAssign("rare"));
    const LinearColor gold{1, 0.5f, 0, 1};
    style.tint = gold;
    REQUIRE(widget->SetStyles({&style, 1}));
    const SharedPtr<RichTextDecorator> decorators[] = {decorator.Value()};
    REQUIRE(widget->SetDecorators(decorators));
    REQUIRE(widget->SetFontSize(8));
    REQUIRE(widget->SetWrapWidth(8));
    Text markup = Text::FromValue("A<rare>B</><img id=\"coin\"/>");
    REQUIRE(markup.IsValid() && widget->SetText(markup));

    auto native = widget->TakeElement(objects);
    REQUIRE(native);
    REQUIRE(native.Value()->Prepass(1));
    CHECK(native.Value()->GetDesiredSize() == Vec2(8, 16));
    REQUIRE(native.Value()->Arrange(Geometry::Root({8, 16}, {})));
    PaintList list(allocator);
    REQUIRE(native.Value()->Paint(list, 0));
    // 글자 A·B(레이블), 그 위에 인라인 이미지(RichText가 글자 뒤에 그린다 — 27.9절)다.
    REQUIRE(list.Boxes().Size() == 3);
    CHECK(list.Boxes()[0].color == LinearColor(1, 1, 1, 1));
    CHECK(list.Boxes()[1].color == gold);
    CHECK(list.Boxes()[2].resource.index == 1);
    CHECK(list.Boxes()[2].geometry.layout.Apply({0, 0}) == Vec2(0, 8));

    style.underline = true;
    style.strikeThrough = true;
    REQUIRE(widget->SetStyles({&style, 1}));
    widget->SetClipToBounds(true);
    // 자르기는 기반 clipping으로 RichText Element에 건다(안쪽 글자 레이블도 함께 잘린다 —
    // EditorMetadata 5.36절). 글자 레이블은 따로 자르지 않는다.
    REQUIRE(native.Value()->ClipsToBounds());
    CHECK(!StaticElementCast<RichText>(*native.Value()).Label()->ClipsToBounds());
    list.Clear();
    REQUIRE(native.Value()->Paint(list, 0));
    // 줄마다 글리프 뒤에 그 줄의 밑줄·취소선을 그린다(Docs/Design/UiToolkit 27.9절) — 첫 줄 A·B,
    // 밑줄, 취소선, 둘째 줄 이미지 순이다.
    REQUIRE(list.Boxes().Size() == 5);
    CHECK(list.Boxes()[2].color == gold && list.Boxes()[3].color == gold);
    CHECK(list.Boxes()[2].geometry.size == Vec2(4, 1));
    CHECK(list.Boxes()[2].geometry.layout.Apply({}) == Vec2(4, 7));
    CHECK(list.Boxes()[3].geometry.layout.Apply({}) == Vec2(4, 3.5f));
    CHECK(list.Boxes()[4].resource.index == 1);
    CHECK(list.Boxes()[2].hasClip);

    // 알 수 없는 태그는 실패가 아니다 — 내용만 바깥 스타일로 두고 경고 로그다(27.1절).
    CHECK(StaticElementCast<RichText>(*native.Value()).GetPlainText() == "AB\xEF\xBF\xBC");
    Text unknown = Text::FromValue("<other>A</>");
    REQUIRE(widget->SetText(unknown));
    CHECK(StaticElementCast<RichText>(*native.Value()).GetPlainText() == "A");

    // selectable은 살아 있는 RichText에 바로 반영된다(27.11절).
    CHECK(!widget->IsSelectable());
    REQUIRE(widget->SetSelectable(true));
    CHECK(widget->IsSelectable() && StaticElementCast<RichText>(*native.Value()).IsSelectable());
    const SharedPtr<RichTextDecorator> empty[] = {SharedPtr<RichTextDecorator>{}};
    CHECK(widget->SetDecorators(empty).Error() == ErrorCode::InvalidArgument);
}

// 스타일 시트(Docs/Design/UiToolkit/53-Ut6Completion/53.09-Uh4Design.ko.md 53.9.2절): 덮는 순서는
// 시트 → 위젯 스타일이고, 끈 항목은 바깥을 잇는다. Default 행은 태그 없는 글자의 기본이고 태그는 그
// 안에 중첩된 것처럼 덮는다. overrideDefaultStyle은 Default 행 대신 위젯 값을 쓴다.
TEST(UiWidget_RichTextStyleSheetLayersUnderWidgetStyles) {
    constexpr float WidgetSize = 10;
    constexpr float DefaultSize = 20;
    constexpr float BigSize = 30;
    const LinearColor red{1, 0, 0, 1};
    const LinearColor green{0, 1, 0, 1};
    const LinearColor blue{0, 0, 1, 1};
    RichBench bench;
    REQUIRE(bench.Build(1, "A<big>B</><mark>C</><upright>D</>"));
    const auto access = bench.objects->OwnerAccess();
    ObjectAccessScope scope(access);
    auto borrowed = bench.objects->ResolveForWrite<RichTextBlockWidget>(access, bench.handle);
    REQUIRE(borrowed);
    RichTextBlockWidget& widget = *borrowed.Value().Get().Value();
    REQUIRE(widget.SetFontSize(WidgetSize));

    Array<RichTextStyle> rows(bench.allocator);
    const StringView names[] = {"Default", "big", "mark", "upright"};
    for (const StringView name : names) {
        auto row = rows.TryEmplaceBack(bench.allocator);
        REQUIRE(row);
        REQUIRE(row.Value()->name.TryAssign(name));
    }

    rows[0].overrideTypeface = true;
    rows[0].typeface = WidgetTypeface::Bold;
    rows[0].overrideItalic = true;
    rows[0].italic = true;
    rows[0].overrideFontSize = true;
    rows[0].fontSize = DefaultSize;
    rows[0].tint = red;
    // 색을 끄면 바깥(Default)의 색이다.
    rows[1].overrideFontSize = true;
    rows[1].fontSize = BigSize;
    rows[1].overrideTint = false;
    rows[2].tint = green;
    rows[3].overrideItalic = true;
    rows[3].italic = false;
    rows[3].overrideTint = false;
    auto sheet = RichTextStyleSheetData::TryCreate(rows.View(), bench.allocator);
    REQUIRE(sheet);
    REQUIRE(sheet.Value()->DefaultStyle() != nullptr);
    CHECK(sheet.Value()->DefaultStyle()->name.View() == "Default");
    REQUIRE(widget.SetStyleSheet(sheet.Value()));
    CHECK(widget.StyleSheet().Get() == sheet.Value().Get());

    auto element = widget.TakeElement(*bench.objects);
    REQUIRE(element);
    auto colors = PaintedColors(bench.allocator, *element.Value());
    REQUIRE(colors.Size() == 4);
    CHECK(colors[0] == red && colors[1] == red && colors[2] == green && colors[3] == red);
    const auto& runs = bench.shaper->shapedRuns;
    REQUIRE(runs.Size() == 4);
    CHECK(runs[0].font.typeface == Typeface::BoldItalic && runs[0].font.size == DefaultSize);
    CHECK(runs[1].font.typeface == Typeface::BoldItalic && runs[1].font.size == BigSize);
    CHECK(runs[2].font.typeface == Typeface::BoldItalic && runs[2].font.size == DefaultSize);
    CHECK(runs[3].font.typeface == Typeface::Bold && runs[3].font.size == DefaultSize);

    // 위젯 스타일이 같은 이름의 시트 행을 이긴다.
    RichTextStyle mark(bench.allocator);
    REQUIRE(mark.name.TryAssign("mark"));
    mark.tint = blue;
    REQUIRE(widget.SetStyles({&mark, 1}));
    colors = PaintedColors(bench.allocator, *element.Value());
    REQUIRE(colors.Size() == 4);
    CHECK(colors[0] == red && colors[2] == blue);

    // 위젯 tint는 모든 글자에 곱한다(Default 행도).
    const LinearColor half{1, 1, 1, 0.5f};
    REQUIRE(widget.SetTint(half));
    colors = PaintedColors(bench.allocator, *element.Value());
    REQUIRE(colors.Size() == 4);
    CHECK(colors[0] == red * half && colors[2] == blue * half);
    REQUIRE(widget.SetTint({1, 1, 1, 1}));

    // Default 행 대신 위젯 값을 쓴다. 이름 있는 행은 그대로다.
    REQUIRE(widget.SetOverrideDefaultStyle(true));
    CHECK(widget.OverridesDefaultStyle());
    colors = PaintedColors(bench.allocator, *element.Value());
    REQUIRE(colors.Size() == 4);
    CHECK(colors[0] == LinearColor(1, 1, 1, 1) && colors[2] == blue);
    REQUIRE(runs.Size() >= 2);
    CHECK(runs[0].font.typeface == Typeface::Regular && runs[0].font.size == WidgetSize);
    CHECK(runs[1].font.typeface == Typeface::Regular && runs[1].font.size == BigSize);

    // 시트를 떼면 시트 행은 모르는 태그가 되고(바깥 스타일) 위젯 스타일은 남는다.
    REQUIRE(widget.SetStyleSheet({}));
    colors = PaintedColors(bench.allocator, *element.Value());
    REQUIRE(colors.Size() == 4);
    CHECK(colors[1] == LinearColor(1, 1, 1, 1) && colors[2] == blue);
    REQUIRE(runs.Size() == 1);
    CHECK(runs[0].font.size == WidgetSize);
    widget.ReleaseElements();
}

// Default 행의 밑줄은 태그 없는 글자에 그린다. 시트 교체가 실패하면(셰이핑 오류) 앞 시트와 화면을
// 유지하고, 그 뒤의 갱신도 앞 시트를 쓴다.
TEST(UiWidget_RichTextStyleSheetSwapKeepsOldLookOnFailure) {
    const LinearColor red{1, 0, 0, 1};
    const LinearColor green{0, 1, 0, 1};
    RichBench bench;
    REQUIRE(bench.Build(2, "AB"));
    const auto access = bench.objects->OwnerAccess();
    ObjectAccessScope scope(access);
    auto borrowed = bench.objects->ResolveForWrite<RichTextBlockWidget>(access, bench.handle);
    REQUIRE(borrowed);
    RichTextBlockWidget& widget = *borrowed.Value().Get().Value();
    RichTextStyle row(bench.allocator);
    REQUIRE(row.name.TryAssign(RichTextStyleSheetData::DefaultStyleName));
    row.tint = red;
    auto plain = RichTextStyleSheetData::TryCreate({&row, 1}, bench.allocator);
    row.tint = green;
    row.underline = true;
    auto lined = RichTextStyleSheetData::TryCreate({&row, 1}, bench.allocator);
    REQUIRE(plain && lined);
    REQUIRE(widget.SetStyleSheet(plain.Value()));
    auto element = widget.TakeElement(*bench.objects);
    REQUIRE(element);

    bench.shaper->failNext = true;
    CHECK(widget.SetStyleSheet(lined.Value()).Error() == ErrorCode::IoError);
    CHECK(widget.StyleSheet().Get() == plain.Value().Get());
    auto colors = PaintedColors(bench.allocator, *element.Value());
    REQUIRE(colors.Size() == 2);
    CHECK(colors[0] == red && colors[1] == red);
    REQUIRE(StaticElementCast<RichText>(*element.Value()).Refresh());
    colors = PaintedColors(bench.allocator, *element.Value());
    REQUIRE(colors.Size() == 2);
    CHECK(colors[0] == red);

    REQUIRE(widget.SetStyleSheet(lined.Value()));
    colors = PaintedColors(bench.allocator, *element.Value());
    // 글자 둘과 밑줄이다.
    REQUIRE(colors.Size() == 3);
    CHECK(colors[0] == green && colors[2] == green);

    // 에셋 참조는 붙은 뒤에 바꾸지 못한다.
    CHECK(widget.SetStyleSheetAsset(AssetId{Guid{0x524943, 1}}).Error() == ErrorCode::Busy);
    widget.ReleaseElements();
}

// 시트와 위젯 스타일은 같은 규칙으로 검사한다: 빈 이름·유한하지 않은 색·켠 글자 크기가 0 이하
// InvalidArgument, 같은 이름 둘 AlreadyExists. 끈 항목의 값은 보지 않는다.
TEST(UiWidget_RichTextStyleSheetRejectsInvalidStyles) {
    RichBench bench;
    REQUIRE(bench.Build(3, "A"));
    const auto access = bench.objects->OwnerAccess();
    ObjectAccessScope scope(access);
    auto borrowed = bench.objects->ResolveForWrite<RichTextBlockWidget>(access, bench.handle);
    REQUIRE(borrowed);
    RichTextBlockWidget& widget = *borrowed.Value().Get().Value();
    const auto rejects = [&](Span<const RichTextStyle> styles, ErrorCode error) noexcept {
        auto sheet = RichTextStyleSheetData::TryCreate(styles, bench.allocator);
        auto own = widget.SetStyles(styles);
        return !sheet && sheet.Error() == error && !own && own.Error() == error;
    };

    Array<RichTextStyle> rows(bench.allocator);
    REQUIRE(rows.TryEmplaceBack(bench.allocator));
    CHECK(rejects(rows.View(), ErrorCode::InvalidArgument));
    REQUIRE(rows[0].name.TryAssign("a"));
    rows[0].fontSize = 0;
    CHECK(RichTextStyleSheetData::TryCreate(rows.View(), bench.allocator).IsOk());
    rows[0].overrideFontSize = true;
    CHECK(rejects(rows.View(), ErrorCode::InvalidArgument));
    rows[0].fontSize = 1;
    rows[0].tint.r = PlatformMath::QuietNaN<float>();
    CHECK(rejects(rows.View(), ErrorCode::InvalidArgument));
    rows[0].tint.r = 1;
    REQUIRE(rows.TryEmplaceBack(bench.allocator));
    REQUIRE(rows[1].name.TryAssign("a"));
    CHECK(rejects(rows.View(), ErrorCode::AlreadyExists));
    REQUIRE(rows[1].name.TryAssign("b"));
    CHECK(RichTextStyleSheetData::TryCreate(rows.View(), bench.allocator).IsOk());
}

} // namespace rocks::ui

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
    explicit RunShaper(Allocator& allocator) noexcept : allocator_(allocator) {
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
                           Span<const TextShapeRun> runs,
                           const ParagraphShapeOptions& options) noexcept override {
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

} // namespace rocks::ui

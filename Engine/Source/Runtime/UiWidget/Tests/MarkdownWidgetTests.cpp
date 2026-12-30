#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>
#include <UiFramework/Text/Markdown/MarkdownView.h>
#include <UiWidget/Core/WidgetTree.generated.h>
#include <UiWidget/Text/MarkdownWidget.generated.h>

// MarkdownWidget 시험이다(Docs/Design/UiToolkit 28.7절 UW4m3): 원문·글꼴 크기·선택이 살아 있는
// MarkdownView에 반영되고, 실패하면 앞 글을 둔다.

namespace rocks::ui {

namespace {

// 글자 byte마다 폭 4, 줄 높이 = 글꼴 크기인 클러스터를 만든다(글리프 없음).
class MarkdownWidgetShaper final : public TextShaper {
public:
    explicit MarkdownWidgetShaper(Allocator& allocator) noexcept : allocator_(allocator) {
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

    Result<void> ShapeStyled(TextLabel& label, StringView resolved,
                             const FontStyle& style) noexcept override {
        const TextShapeRun run[] = {{.byteEnd = resolved.ByteCount(), .font = style}};
        return ShapeRuns(allocator_, label, resolved, run, {.defaultFont = style});
    }

    Result<void> ShapeRuns(Allocator& allocator, TextLabel& label, StringView plain,
                           Span<const TextShapeRun> runs,
                           const ParagraphShapeOptions& options) noexcept override {
        Array<text::TextCluster> clusters(allocator);
        usize start = 0;
        for (const TextShapeRun& run : runs) {
            for (usize byte = start; byte < run.byteEnd; ++byte) {
                const float advance = run.object ? run.objectAdvance : 4.0f;
                auto added = clusters.TryPushBack({.byteEnd = run.object ? run.byteEnd : byte + 1,
                                                   .advance = advance,
                                                   .breakAfter = true});
                if (!added) {
                    return added;
                }

                if (run.object) {
                    break;
                }
            }

            start = run.byteEnd;
        }

        return label.SetShapedText(plain, clusters.View(), {}, options.defaultFont.size, false);
    }

private:
    Allocator& allocator_;
};

} // namespace

TEST(UiWidget_MarkdownWidgetBuildsAndUpdatesTheView) {
    SystemAllocator allocator;
    TypeRegistry types(allocator);
    ModuleRegistration modules(types, allocator);
    REQUIRE(RegisterWidgetTypes(modules));
    ObjectRegistry objects(allocator, types, {0x554957, 42});
    const auto access = objects.OwnerAccess();
    ObjectAccessScope scope(access);

    auto root = objects.NewObject<WidgetTree>(access, GeneratedType<WidgetTree>::Id());
    REQUIRE(root);
    auto tree = objects.ResolveForWrite<WidgetTree>(access, root.Value().Handle());
    REQUIRE(tree);
    auto* widgets = tree.Value().Get().Value();
    auto handle = widgets->ConstructWidget(objects, GeneratedType<MarkdownWidget>::Id(), "Help");
    REQUIRE(handle);
    auto resolved = objects.ResolveForWrite<MarkdownWidget>(access, handle.Value().Handle());
    REQUIRE(resolved);
    MarkdownWidget* widget = resolved.Value().Get().Value();
    auto shaper = SharedPtr<MarkdownWidgetShaper>::TryMake(allocator, allocator);
    REQUIRE(shaper);
    widgets->SetTextShaper(shaper.Value());

    Text markdown = Text::FromValue("# Controls\n\n- **W** moves forward\n");
    REQUIRE(markdown.IsValid() && widget->SetText(markdown));
    REQUIRE(widget->SetFontSize(12));
    REQUIRE(widget->SetSelectable(true));
    CHECK(widget->FontSize() == 12 && widget->IsSelectable());
    CHECK(widget->SetFontSize(0).Error() == ErrorCode::InvalidArgument);

    auto native = widget->TakeElement(objects);
    REQUIRE(native);
    auto& view = StaticElementCast<MarkdownView>(*native.Value());
    REQUIRE(view.BlockCount() > 0);
    CHECK(view.BlockKind(0) == MarkdownBlockKind::Heading && view.HeadingSlug(0) == "controls");
    const SharedPtr<RichText> heading = view.BlockElement(0);
    REQUIRE(heading);
    CHECK(heading->IsSelectable());

    // 살아 있는 요소에 바로 반영된다.
    Text next = Text::FromValue("plain text only");
    REQUIRE(next.IsValid() && widget->SetText(next));
    CHECK(view.BlockCount() == 1 && view.BlockKind(0) == MarkdownBlockKind::Paragraph);
    REQUIRE(widget->SetSelectable(false));
    CHECK(!view.BlockElement(0)->IsSelectable());
    REQUIRE(widget->SetFontSize(20));
    CHECK(view.BlockCount() == 1);

    REQUIRE(widget->RefreshText());
}

} // namespace rocks::ui

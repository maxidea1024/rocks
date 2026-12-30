#pragma once

#include <Core/Memory/SystemAllocator.h>
#include <UiWidget/Core/WidgetTree.generated.h>
#include <UiWidget/Text/RichTextBlockWidget.generated.h>

// 글자 위젯 시험이 함께 쓰는 셰이퍼와 화면이다(RichTextBlockWidgetTests·
// RichTextWidgetDecoratorTests·WidgetFontTests).
namespace rocks::ui::test {

// 테스트 셰이퍼는 코드 포인트마다 한 클러스터를 만든다(글자 폭 4, 높이 8 상자). 실제 GPU 없이도
// 아틀라스 선택과 색을 검증한다. 리치 텍스트는 ShapeRuns로 오므로 run대로 클러스터를 만든다.
class RunShaper final : public TextShaper {
public:
    explicit RunShaper(Allocator& allocator) noexcept
        : shapedRuns(allocator), allocator_(allocator) {
    }

    // 마지막으로 셰이핑한 run이다.
    Array<TextShapeRun> shapedRuns;
    // 켜면 다음 본문 셰이핑(ShapeRuns) 한 번이 IoError다. 빈 글자의 줄 높이를 재는 Shape는
    // 실패시키지 않는다.
    bool failNext = false;
    // 켜면 한 양식으로 셰이핑하는 글자(레이블·편집 칸)가 IoError다.
    bool failStyled = false;

    Result<void> Shape(TextLabel& label, const Text& text, float size) noexcept override {
        TextPersistentView view;
        auto form = text.TryGetPersistentForm(view);
        if (!form) {
            return form;
        }

        return ShapeStyled(label, view.source, {.size = size});
    }

    Result<void> ShapeStyled(TextLabel& label, StringView resolved,
                             const FontStyle& style) noexcept override {
        if (failStyled) {
            return Result<void>::Failure(ErrorCode::IoError);
        }

        const TextShapeRun run[] = {{.byteEnd = resolved.ByteCount(), .font = style}};
        const bool failing = failNext;
        failNext = false;
        auto shaped = ShapeRuns(allocator_, label, resolved, run, {.defaultFont = style});
        failNext = failing;
        return shaped;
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
                // 말줄임표처럼 여러 byte인 글자는 한 클러스터다(이어지는 byte 10xxxxxx).
                while (byte + 1 < run.byteEnd &&
                       (static_cast<uint8>(plain.Data()[byte + 1]) & 0xC0) == 0x80) {
                    ++byte;
                }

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
        // GC가 위젯을 붙잡게 트리 root로 둔다.
        if (!widgets.SetRoot(*objects, handle)) {
            return false;
        }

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

} // namespace rocks::ui::test

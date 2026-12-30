#include "MarkdownSection.h"

#include <UiWindowHost/Text/FontTextShaper.h>

#include <Localization/Loc.h>
#include <PlatformWindow/Clipboard.h>
#include <UiFramework/Layout/SizeBox.h>
#include <UiFramework/Scrolling/ScrollView.h>
#include <UiFramework/Text/Markdown/MarkdownView.h>

namespace rocks::ui::gallery {

namespace {

// 견본 뷰 크기다(넘치면 안쪽 ScrollView가 스크롤한다 — self-test 232·235).
constexpr float MarkdownSampleWidth = 520;
constexpr float MarkdownSampleHeight = 320;

// Loc 원문은 패턴이라(5.2절) 코드 블록의 중괄호는 '{'·'}'로 인용한다.
constexpr TextLiteral MarkdownSampleText =
    Loc("Gallery.Markdown.Sample",
        "# Markdown view\n"
        "\n"
        "Text with *emphasis*, **strong**, ~~strike~~, `inline code` and &copy; entities.<br>A "
        "line break by tag.<!-- a hidden comment -->\n"
        "\n"
        "A longer paragraph wraps at the width of the view: markdown blocks are measured at the "
        "arranged width, so the scroll range follows the wrapped height and not the single-line "
        "height of the text.\n"
        "\n"
        "## Lists\n"
        "\n"
        "- First item\n"
        "- Second item with a [link to the table](#table)\n"
        "  - Nested item\n"
        "    - Third level\n"
        "\n"
        "1. Ordered one\n"
        "2. Ordered two\n"
        "\n"
        "- [x] Finished task\n"
        "- [ ] Open task\n"
        "\n"
        "## Code\n"
        "\n"
        "```cpp\n"
        "int main() '{'\n"
        "\treturn 0;\n"
        "'}'\n"
        "```\n"
        "\n"
        "> A quote with an ![settings](icon:Common/Settings) icon.\n"
        ">\n"
        "> > A nested quote.\n"
        "\n"
        "## Table\n"
        "\n"
        "| Left | Center | Right |\n"
        "|:-----|:------:|------:|\n"
        "| a | b | c |\n"
        "| a longer cell | 2 | 3 |\n"
        "\n"
        "---\n"
        "\n"
        "Visit [example.com](https://example.com/) or see ![a picture](picture.png).\n",
        {.note = "Markdown; keep the '{' '}' quotes in the code block."});

} // namespace

Result<SharedPtr<Element>> MakeMarkdownSample(GalleryContext& context,
                                              GalleryRichTextSamples& samples) noexcept {
    Allocator& allocator = context.allocator;
    auto shaper = SharedPtr<FontTextShaper>::TryMake(allocator, allocator, context.text);
    auto view = shaper ? SharedPtr<MarkdownView>::TryMake(allocator, allocator, shaper.Value())
                       : Result<SharedPtr<MarkdownView>>::Failure(shaper.Error());
    auto scroll = SharedPtr<ScrollView>::TryMake(allocator, allocator);
    auto box = SharedPtr<SizeBox>::TryMake(allocator, allocator);
    if (!view || !scroll || !box) {
        return Result<SharedPtr<Element>>::Failure(ErrorCode::OutOfMemory);
    }

    MarkdownView& markdown = *view.Value();
    auto ready = markdown.Initialize({.font = NormalFont});
    if (ready) {
        markdown.SetSelectable(true);
        markdown.SetPlatform({.readClipboardText = &platform::ReadClipboardText,
                              .writeClipboardText = &platform::WriteClipboardText});
        ready = markdown.SetMarkdown(MarkdownSampleText);
    }

    if (ready) {
        ready = scroll.Value()->TryAddChild(view.Value());
    }

    if (ready) {
        ready = box.Value()->SetWidthOverride(MarkdownSampleWidth);
    }

    if (ready) {
        ready = box.Value()->SetHeightOverride(MarkdownSampleHeight);
    }

    if (ready) {
        ready = box.Value()->TryAddChild(scroll.Value());
    }

    if (!ready) {
        return Result<SharedPtr<Element>>::Failure(ready.Error());
    }

    samples.markdown = view.Value();
    samples.markdownScroll = scroll.Value();
    return Result<SharedPtr<Element>>::Success(box.Value());
}

} // namespace rocks::ui::gallery

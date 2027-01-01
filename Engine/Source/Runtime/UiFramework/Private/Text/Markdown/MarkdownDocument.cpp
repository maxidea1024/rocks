#include <UiFramework/Text/Markdown/MarkdownDocument.h>

#include <Core/Text/StringBuilder.h>
#include <Core/Text/Uri.h>

namespace rocks::ui {

MarkdownDocument::MarkdownDocument(Allocator& allocator) noexcept
    : allocator_(allocator), blocks_(allocator), links_(allocator), storage_(allocator),
      accessible_(allocator) {
}

void MarkdownDocument::SetImageResolver(ImageResolver&& resolver) noexcept {
    imageResolver_ = Move(resolver);
}

Span<const MarkdownBlock> MarkdownDocument::Blocks() const noexcept {
    return blocks_.View();
}

StringView MarkdownDocument::Markup(const MarkdownBlock& block) const noexcept {
    return storage_.View().SliceBytes(block.markupOffset, block.markupLength);
}

StringView MarkdownDocument::Plain(const MarkdownBlock& block) const noexcept {
    return storage_.View().SliceBytes(block.plainOffset, block.plainLength);
}

StringView MarkdownDocument::Slug(const MarkdownBlock& block) const noexcept {
    return storage_.View().SliceBytes(block.slugOffset, block.slugLength);
}

StringView MarkdownDocument::Language(const MarkdownBlock& block) const noexcept {
    return storage_.View().SliceBytes(block.languageOffset, block.languageLength);
}

Span<const MarkdownLink> MarkdownDocument::Links() const noexcept {
    return links_.View();
}

StringView MarkdownDocument::Href(const MarkdownLink& link) const noexcept {
    return storage_.View().SliceBytes(link.hrefOffset, link.hrefLength);
}

bool MarkdownDocument::IsTruncated() const noexcept {
    return truncated_;
}

StringView MarkdownDocument::AccessibleText() const noexcept {
    return accessible_.View();
}

usize MarkdownDocument::FindHeading(StringView slug) const noexcept {
    // 링크의 조각은 percent-encoding됐을 수 있다 — 풀어서 비교한다(28.5절). 풀 수 없으면 원문
    // 그대로.
    StringView wanted = slug;
    Array<char> decoded(allocator_);
    if (decoded.TryResize(slug.ByteCount())) {
        auto length = TryPercentDecode(slug, Span<char>(decoded.Data(), decoded.Size()));
        if (length) {
            const StringView view(decoded.Data(), length.Value());
            if (view.IsValidUtf8()) {
                wanted = view;
            }
        }
    }

    for (usize i = 0; i < blocks_.Size(); ++i) {
        if (blocks_[i].kind == MarkdownBlockKind::Heading && Slug(blocks_[i]) == wanted) {
            return i;
        }
    }

    return NoParent;
}

} // namespace rocks::ui

#include <UiFramework/Text/RichText/RichTextStyleSet.h>

namespace rocks::ui {

RichTextStyleSet::RichTextStyleSet(Allocator& allocator) noexcept
    : allocator_(allocator), entries_(allocator) {
}

Result<void> RichTextStyleSet::Set(StringView name, const RichTextRunStyle& style) noexcept {
    if (name.IsEmpty()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    for (Entry& entry : entries_) {
        if (entry.name.View() == name) {
            entry.style = style;
            return Result<void>::Success();
        }
    }

    Entry entry(allocator_);
    if (!entry.name.TryAssign(name)) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    entry.style = style;
    return entries_.TryPushBack(Move(entry));
}

const RichTextRunStyle* RichTextStyleSet::Find(StringView name) const noexcept {
    for (const Entry& entry : entries_) {
        if (entry.name.View() == name) {
            return &entry.style;
        }
    }

    return nullptr;
}

Result<void> RichTextStyleSet::AddDefaults() noexcept {
    struct Default {
        StringView name;
        RichTextRunStyle style;
    };

    const Default defaults[] = {
        {"Bold", {.typeface = Typeface::Bold}},
        {"Italic", {.italic = true}},
        {"Mono", {.typeface = Typeface::Mono}},
        // 바탕을 정하므로 대비를 위해 글자색도 정한다(바깥 run 색을 물려받지 않는다 — 27.3절).
        {"Code",
         {.typeface = Typeface::Mono,
          .color = ColorRef::FromTheme(ThemeSlot::Foreground),
          .highlight = ColorRef::FromTheme(ThemeSlot::Input)}},
        {"Warning", {.color = ColorRef::FromTheme(ThemeSlot::Warning)}},
        {"Error", {.color = ColorRef::FromTheme(ThemeSlot::Error)}},
        {"Muted", {.color = ColorRef::FromTheme(ThemeSlot::White25)}},
        {"Hyperlink", {.color = ColorRef::FromTheme(ThemeSlot::Primary)}},
    };
    for (const Default& entry : defaults) {
        if (auto set = Set(entry.name, entry.style); !set) {
            return set;
        }
    }

    return Result<void>::Success();
}

Result<void> RichTextStyleSet::AddAll(const RichTextStyleSet& other) noexcept {
    for (const Entry& entry : other.entries_) {
        if (auto set = Set(entry.name.View(), entry.style); !set) {
            return set;
        }
    }

    return Result<void>::Success();
}

void RichTextStyleSet::Clear() noexcept {
    entries_.Clear();
}

usize RichTextStyleSet::Count() const noexcept {
    return entries_.Size();
}

} // namespace rocks::ui

#include "InputKeySearch.h"

#include <Core/Move.h>
#include <ToolElements/Filtering/TextFilterCompare.h>

namespace rocks::editor {

namespace {

constexpr char SearchQuote = '"';

bool IsSearchSpace(char value) noexcept {
    return value == ' ' || value == '\t';
}

Result<void> TryAddSearchWord(StringView word, Array<String>& words) noexcept {
    if (word.IsEmpty()) {
        return Result<void>::Success();
    }

    String copy(words.GetAllocator());
    if (auto assigned = copy.TryAssign(word); !assigned) {
        return assigned;
    }

    return words.TryPushBack(Move(copy));
}

} // namespace

InputKeySearch::InputKeySearch(Allocator& allocator) noexcept : words_(allocator) {
}

Result<void> InputKeySearch::TryAssign(StringView text) noexcept {
    Array<String> words(words_.GetAllocator());
    const char* bytes = text.Data();
    const usize count = text.ByteCount();
    usize first = 0;
    bool quoted = false;
    for (usize index = 0; index <= count; ++index) {
        const bool quote = index < count && bytes[index] == SearchQuote;
        const bool ends = index == count || quote || (!quoted && IsSearchSpace(bytes[index]));
        if (!ends) {
            continue;
        }

        if (auto added = TryAddSearchWord(text.SliceBytes(first, index - first), words); !added) {
            return added;
        }

        first = index < count ? index + 1 : index;
        quoted = quote ? !quoted : quoted;
    }

    words_ = Move(words);
    return Result<void>::Success();
}

bool InputKeySearch::Matches(StringView name) const noexcept {
    for (const String& word : words_) {
        if (!ui::TextFilterCompareText(name, word.View(), ui::TextFilterTextMode::Partial)) {
            return false;
        }
    }

    return true;
}

} // namespace rocks::editor

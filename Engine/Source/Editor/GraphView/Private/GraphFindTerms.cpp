#include <GraphView/GraphFindTerms.h>

#include <Core/Text/StringBuilder.h>
#include <Core/Text/Unicode.h>

namespace rocks::editor {

namespace {

constexpr char FindQuote = '"';
// 조각 사이다. 낱말에는 공백이 없으므로 조각을 넘어 맞지 않는다.
constexpr StringView FindPartEnd = "\n";

bool IsFindSpace(char value) noexcept {
    return value == ' ' || value == '\t' || value == '\n' || value == '\r';
}

char FindLower(char value) noexcept {
    return value >= 'A' && value <= 'Z' ? static_cast<char>(value - 'A' + 'a') : value;
}

// source를 소문자로 바꾸고 공백을 빼 out에 잇는다.
Result<void> AppendFindText(StringView source, String& out) noexcept {
    StringBuilder<> folded(out.GetAllocator());
    if (auto fold = TrySimpleCaseFold(source, folded); !fold) {
        return fold;
    }

    const StringView text = folded.View();
    usize start = 0;
    for (usize index = 0; index <= text.ByteCount(); ++index) {
        if (index < text.ByteCount() && !IsFindSpace(text.Data()[index])) {
            continue;
        }

        if (index > start) {
            if (auto added = out.TryAppend(StringView(text.Data() + start, index - start));
                !added) {
                return added;
            }
        }

        start = index + 1;
    }

    return Result<void>::Success();
}

bool FindTextContains(StringView text, StringView term) noexcept {
    if (term.ByteCount() > text.ByteCount()) {
        return false;
    }

    for (usize at = 0; at + term.ByteCount() <= text.ByteCount(); ++at) {
        if (StringView(text.Data() + at, term.ByteCount()) == term) {
            return true;
        }
    }

    return false;
}

// label의 at에서 term이 시작하면 끝 자리다(label의 공백은 건너뛴다). 아니면 0이다.
usize FindTermEnd(StringView label, usize at, StringView term) noexcept {
    usize matched = 0;
    usize index = at;
    for (; index < label.ByteCount() && matched < term.ByteCount(); ++index) {
        const char value = label.Data()[index];
        if (matched > 0 && IsFindSpace(value)) {
            continue;
        }

        if (FindLower(value) != term.Data()[matched]) {
            return 0;
        }

        ++matched;
    }

    return matched == term.ByteCount() ? index : 0;
}

} // namespace

Result<void> GraphFindText::Add(StringView part) noexcept {
    if (part.IsEmpty()) {
        return Result<void>::Success();
    }

    if (auto added = AppendFindText(part, text_); !added) {
        return added;
    }

    return text_.TryAppend(FindPartEnd);
}

Result<void> GraphFindTerms::AddTerm(StringView word) noexcept {
    const usize start = text_.View().ByteCount();
    if (auto added = AppendFindText(word, text_); !added) {
        return added;
    }

    const usize size = text_.View().ByteCount() - start;
    return size > 0 ? terms_.TryPushBack(Range{start, size}) : Result<void>::Success();
}

Result<void> GraphFindTerms::Parse(StringView search) noexcept {
    text_.Clear();
    terms_.Clear();
    bool quoted = false;
    usize start = 0;
    Result<void> parsed = Result<void>::Success();
    for (usize index = 0; parsed && index <= search.ByteCount(); ++index) {
        const bool end = index == search.ByteCount();
        const char value = end ? FindQuote : search.Data()[index];
        if (!end && value != FindQuote && (quoted || !IsFindSpace(value))) {
            continue;
        }

        parsed = AddTerm(StringView(search.Data() + start, index - start));
        start = index + 1;
        if (value == FindQuote) {
            quoted = !quoted;
        }
    }

    if (!parsed) {
        text_.Clear();
        terms_.Clear();
    }

    return parsed;
}

StringView GraphFindTerms::Term(usize index) const noexcept {
    const Range& range = terms_[index];
    return StringView(text_.View().Data() + range.start, range.size);
}

bool GraphFindTerms::Matches(const GraphFindText& text) const noexcept {
    for (usize index = 0; index < terms_.Size(); ++index) {
        if (!FindTextContains(text.View(), Term(index))) {
            return false;
        }
    }

    return !terms_.IsEmpty();
}

Result<void> GraphFindTerms::Highlights(StringView label,
                                        Array<ui::TextByteRange>& out) const noexcept {
    out.Clear();
    for (usize index = 0; index < terms_.Size(); ++index) {
        const StringView term = Term(index);
        for (usize at = 0; at < label.ByteCount(); ++at) {
            const usize end = FindTermEnd(label, at, term);
            if (end == 0) {
                continue;
            }

            if (auto pushed = out.TryPushBack(ui::TextByteRange{at, end}); !pushed) {
                out.Clear();
                return pushed;
            }
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::editor

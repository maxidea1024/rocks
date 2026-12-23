#include "ArraySplice.h"
#include "CodeText.h"

#include <ToolElements/Code/CodeSearch.h>

#include <ToolElements/Code/CodeDocument.h>

namespace rocks::ui {

namespace {

// 바뀐 줄마다 뒤의 자리를 옮기는 비용이 이만큼 쌓이면 한 번에 다시 찾는 편이 빠르다(모두 바꾸기).
constexpr usize MoveLimit = usize{1} << 20;

} // namespace

CodeSearch::CodeSearch(Allocator& allocator, const CodeDocument& document) noexcept
    : allocator_(allocator), document_(document), query_(allocator), begins_(allocator) {
}

Result<void> CodeSearch::Set(StringView query, CodeSearchOptions options) noexcept {
    if (query.Contains("\n") || query.Contains("\r")) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    begins_.Clear();
    moved_ = 0;
    rescan_ = false;
    options_ = options;
    if (query != query_.View()) {
        if (auto assigned = query_.TryAssign(query); !assigned) {
            query_.Clear();
            return assigned;
        }
    }

    auto scanned = Scan(0, document_.LineCount(), begins_);
    if (!scanned) {
        begins_.Clear();
        rescan_ = true;
    }

    return scanned;
}

StringView CodeSearch::Query() const noexcept {
    return query_.View();
}

const CodeSearchOptions& CodeSearch::Options() const noexcept {
    return options_;
}

void CodeSearch::OnChanged(const CodeChange& change) noexcept {
    if (query_.IsEmpty() || rescan_) {
        return;
    }

    const usize first = FirstFrom({change.firstLine, 0});
    const usize last = FirstFrom({change.firstLine + change.removedLines, 0});
    Array<CodePosition> found(allocator_);
    moved_ += begins_.Size() - last;
    if (moved_ > MoveLimit || !Scan(change.firstLine, change.insertedLines, found) ||
        !begins_.TryEnsureCapacity(begins_.Size() - (last - first) + found.Size())) {
        begins_.Clear();
        rescan_ = true;
        return;
    }

    if (change.insertedLines != change.removedLines) {
        for (usize i = last; i < begins_.Size(); ++i) {
            begins_[i].line = begins_[i].line - change.removedLines + change.insertedLines;
        }
    }

    SpliceArray(begins_, first, last - first, found.View());
}

Result<void> CodeSearch::Update() noexcept {
    moved_ = 0;
    if (!rescan_) {
        return Result<void>::Success();
    }

    auto scanned = Scan(0, document_.LineCount(), begins_);
    rescan_ = !scanned;
    if (!scanned) {
        begins_.Clear();
    }

    return scanned;
}

usize CodeSearch::Count() const noexcept {
    return begins_.Size();
}

CodeRange CodeSearch::Match(usize index) const noexcept {
    const CodePosition begin = begins_[index];
    return {begin, {begin.line, begin.column + query_.ByteCount()}};
}

usize CodeSearch::FirstFrom(CodePosition position) const noexcept {
    usize low = 0;
    usize high = begins_.Size();
    while (low < high) {
        const usize middle = low + (high - low) / 2;
        if (begins_[middle] < position) {
            low = middle + 1;
        } else {
            high = middle;
        }
    }

    return low;
}

Optional<usize> CodeSearch::IndexOf(const CodeRange& range) const noexcept {
    const usize index = FirstFrom(range.begin);
    if (index < Count() && Match(index) == range) {
        return index;
    }

    return {};
}

Result<void> CodeSearch::Scan(usize firstLine, usize lines,
                              Array<CodePosition>& out) const noexcept {
    const usize bytes = query_.ByteCount();
    if (bytes == 0) {
        return Result<void>::Success();
    }

    const StringComparison comparison =
        options_.matchCase ? StringComparison::CaseSensitive : StringComparison::IgnoreAsciiCase;
    for (usize line = firstLine; line < firstLine + lines; ++line) {
        const StringView text = document_.Line(line);
        usize from = 0;
        while (from + bytes <= text.ByteCount()) {
            const usize begin =
                text.Find(query_.View(), comparison, StringSearchDirection::FromStart, from);
            if (begin == StringView::NotFound) {
                break;
            }

            if (options_.wholeWord && !IsWhole(text, begin)) {
                from = begin + 1;
                continue;
            }

            if (auto added = out.TryPushBack(CodePosition{line, begin}); !added) {
                return added;
            }

            from = begin + bytes;
        }
    }

    return Result<void>::Success();
}

bool CodeSearch::IsWhole(StringView line, usize begin) const noexcept {
    // 찾는 글의 끝이 기호면 그쪽 이웃은 보지 않는다("->x"의 앞).
    const usize end = begin + query_.ByteCount();
    const char* data = line.Data();
    const bool joinsBefore = begin > 0 && IsWordByte(data[begin]) && IsWordByte(data[begin - 1]);
    const bool joinsAfter =
        end < line.ByteCount() && IsWordByte(data[end - 1]) && IsWordByte(data[end]);
    return !joinsBefore && !joinsAfter;
}

} // namespace rocks::ui

#include "CodeText.h"
#include "CodeTokenScan.h"

#include <ToolElements/Code/CFamilyTokenizer.h>

namespace rocks::ui {

namespace {

enum LineState : uint32 {
    Plain = 0,
    BlockComment = 1
};

usize FindWordEnd(StringView line, usize at) noexcept {
    while (at < line.ByteCount() && IsWordByte(line.Data()[at])) {
        ++at;
    }

    return at;
}

bool Less(StringView left, StringView right) noexcept {
    return StringView::CompareBytes(left, right) < 0;
}

bool ContainsSorted(const Array<StringView>& names, StringView name) noexcept {
    usize begin = 0;
    usize end = names.Size();
    while (begin < end) {
        const usize middle = begin + (end - begin) / 2;
        if (Less(names[middle], name)) {
            begin = middle + 1;
        } else {
            end = middle;
        }
    }

    return begin < names.Size() && names[begin] == name;
}

} // namespace

CFamilyTokenizer::CFamilyTokenizer(Allocator& allocator) noexcept
    : keywords_(allocator), types_(allocator) {
}

CFamilyTokenizer::~CFamilyTokenizer() noexcept = default;

Result<void> CFamilyTokenizer::Initialize(const Args& args) noexcept {
    Array<StringView> keywords(keywords_.GetAllocator());
    Array<StringView> types(types_.GetAllocator());
    if (auto added = keywords.TryAppend(args.keywords); !added) {
        return added;
    }

    if (auto added = types.TryAppend(args.types); !added) {
        return added;
    }

    keywords.Sort(Less);
    types.Sort(Less);
    keywords_ = Move(keywords);
    types_ = Move(types);
    preprocessor_ = args.preprocessor;
    return Result<void>::Success();
}

StringView CFamilyTokenizer::LineComment() const noexcept {
    return "//";
}

CodeTokenKind CFamilyTokenizer::WordKind(StringView word) const noexcept {
    if (ContainsSorted(keywords_, word)) {
        return CodeTokenKind::Keyword;
    }

    return ContainsSorted(types_, word) ? CodeTokenKind::Type : CodeTokenKind::Text;
}

Result<uint32> CFamilyTokenizer::TokenizeLine(StringView line, uint32 state,
                                              Array<CodeToken>& out) const noexcept {
    const usize first = out.Size();
    const char* data = line.Data();
    usize at = 0;
    bool lineStart = true;
    while (at < line.ByteCount()) {
        CodeTokenKind kind = CodeTokenKind::Text;
        usize end = at + 1;
        if (state == BlockComment || IsCodePair(line, at, '/', '*')) {
            bool closed = false;
            end = FindBlockCommentEnd(line, state == BlockComment ? at : at + 2, closed);
            state = closed ? Plain : BlockComment;
            kind = CodeTokenKind::Comment;
        } else if (IsCodeSpace(data[at])) {
            while (end < line.ByteCount() && IsCodeSpace(data[end])) {
                ++end;
            }
        } else if (IsCodePair(line, at, '/', '/')) {
            end = line.ByteCount();
            kind = CodeTokenKind::Comment;
        } else if (data[at] == '"' || data[at] == '\'') {
            end = FindQuotedEnd(line, at).end;
            kind = CodeTokenKind::String;
        } else if (IsCodeDigit(data[at]) ||
                   (data[at] == '.' && at + 1 < line.ByteCount() && IsCodeDigit(data[at + 1]))) {
            end = FindNumberEnd(line, at, /*separators*/ true);
            kind = CodeTokenKind::Number;
        } else if (IsWordByte(data[at])) {
            end = FindWordEnd(line, at);
            kind = WordKind(line.SliceBytes(at, end - at));
        } else if (preprocessor_ && lineStart && data[at] == '#') {
            while (end < line.ByteCount() && IsCodeSpace(data[end])) {
                ++end;
            }

            end = FindWordEnd(line, end);
            kind = CodeTokenKind::Preprocessor;
        } else {
            kind = CodeTokenKind::Operator;
        }

        lineStart = lineStart && kind == CodeTokenKind::Text && IsCodeSpace(data[at]);
        if (auto added = AddCodeToken(out, first, end, kind); !added) {
            return Result<uint32>::Failure(added.Error());
        }

        at = end;
    }

    return Result<uint32>::Success(state);
}

} // namespace rocks::ui

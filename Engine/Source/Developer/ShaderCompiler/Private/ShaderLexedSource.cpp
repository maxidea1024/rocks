#include "ShaderLexedSource.h"

// 원문 나누기다(Docs/Design/ShaderSystem 16.10절 SSD123). 줄 읽기와 토큰 나누기의 규칙은
// ShaderPreprocessorText.cpp의 LineReader·Tokenize가 그대로 정한다.
namespace rocks::shader::preprocess_detail {

namespace lexed_source_detail {

struct DirectiveName {
    StringView name;
    DirectiveKind kind;
};

constexpr DirectiveName DirectiveNames[] = {
    {"define", DirectiveKind::Define},   {"undef", DirectiveKind::Undef},
    {"include", DirectiveKind::Include}, {"include_next", DirectiveKind::IncludeNext},
    {"pragma", DirectiveKind::Pragma},   {"if", DirectiveKind::If},
    {"ifdef", DirectiveKind::Ifdef},     {"ifndef", DirectiveKind::Ifndef},
    {"elif", DirectiveKind::Elif},       {"else", DirectiveKind::Else},
    {"endif", DirectiveKind::Endif},     {"error", DirectiveKind::Error}};

// 식별자 번호를 아직 정하지 않은 원문 안의 이름 번호다(번호 표는 파일 끝에서 한 번에 잠근다).
struct LocalNames {
    explicit LocalNames(Allocator& allocator) noexcept : names(allocator), index(allocator) {
    }

    // 이름의 원문 안 번호(1부터)를 준다. 할당이 실패하면 0이다.
    uint32 Add(StringView name) noexcept {
        if (const uint32* found = index.Find(name)) {
            return *found;
        }

        const uint32 id = static_cast<uint32>(names.Size()) + 1;
        if (!names.TryPushBack(name) || !index.Insert(name, id)) {
            return 0;
        }

        return id;
    }

    Array<StringView> names;
    HashMap<StringView, uint32> index;
};

// 열린 조건 하나다. lastBranch는 이 깊이에서 마지막으로 본 갈래의 줄 색인이다.
struct OpenCondition {
    uint32 lastBranch = 0;
    bool sawElse = false;
};

bool IsSpace(char value) noexcept {
    return value == ' ' || value == '\t' || value == '\f' || value == '\v';
}

// 지시문 이름(# 뒤 첫 식별자 글자들)의 종류다.
DirectiveKind ReadDirectiveKind(StringView text) noexcept {
    usize cursor = 0;
    const usize size = text.ByteCount();
    const auto skipSpace = [&text, &cursor, size]() noexcept {
        while (cursor < size && IsSpace(text.Data()[cursor])) {
            ++cursor;
        }
    };
    skipSpace();
    ++cursor;
    skipSpace();
    const usize start = cursor;
    while (cursor < size && IsIdentifierContinue(text.Data()[cursor])) {
        ++cursor;
    }

    const StringView name(text.Data() + start, cursor - start);
    for (const DirectiveName& candidate : DirectiveNames) {
        if (candidate.name == name) {
            return candidate.kind;
        }
    }

    return DirectiveKind::Other;
}

// 조건 지시문의 다음 갈래를 잇는다. 짝이 맞지 않으면 source.balanced를 끈다.
bool LinkConditions(Allocator& allocator, LexedSource& source) noexcept {
    Array<OpenCondition> open(allocator);
    source.balanced = true;
    for (usize index = 0; index < source.lines.Size(); ++index) {
        const DirectiveKind kind = source.lines[index].directive;
        const uint32 line = static_cast<uint32>(index);
        if (kind == DirectiveKind::If || kind == DirectiveKind::Ifdef ||
            kind == DirectiveKind::Ifndef) {
            OpenCondition opened;
            opened.lastBranch = line;
            if (!open.TryPushBack(opened)) {
                return false;
            }

            continue;
        }

        if (kind != DirectiveKind::Elif && kind != DirectiveKind::Else &&
            kind != DirectiveKind::Endif) {
            continue;
        }

        if (open.IsEmpty()) {
            source.balanced = false;
            continue;
        }

        OpenCondition& current = open[open.Size() - 1];
        source.lines[current.lastBranch].link = line;
        current.lastBranch = line;
        if (kind == DirectiveKind::Endif) {
            (void)open.TryPopBack();
            continue;
        }

        source.balanced = source.balanced && !current.sawElse;
        current.sawElse = current.sawElse || kind == DirectiveKind::Else;
    }

    source.balanced = source.balanced && open.IsEmpty();
    return true;
}

// 줄을 통째로 쓸 때의 글 둘을 만든다. 출력 쓰기(OutputWriter)가 토큰을 하나씩 쓴 것과 byte가 같아야
// 한다.
bool BuildWholeLine(LexedSource& source, LexedLine& line, Array<char>& buffer) noexcept {
    if (line.tokenCount == 0) {
        return true;
    }

    const char* data = line.text.Data();
    buffer.Clear();
    bool sourceWhole = true;
    for (uint32 index = 0; index < line.tokenCount; ++index) {
        const LexedToken& token = source.tokens[line.firstToken + index];
        const StringView text(data + token.offset, token.bytes);
        sourceWhole = sourceWhole && token.lineOffset == 0;
        if (index != 0) {
            const LexedToken& previous = source.tokens[line.firstToken + index - 1];
            const bool merge = token.spaceBytes == 0 &&
                               NeedsSeparator(StringView(data + previous.offset, previous.bytes),
                                              previous.kind, text, token.kind);
            sourceWhole = sourceWhole && !merge;
            if ((token.spaceBytes != 0 || merge) && !buffer.TryPushBack(' ')) {
                return false;
            }
        }

        if (!buffer.TryAppend(Span<const char>(text.Data(), text.ByteCount()))) {
            return false;
        }
    }

    const LexedToken& first = source.tokens[line.firstToken];
    const LexedToken& last = source.tokens[line.firstToken + line.tokenCount - 1];
    const uint32 end = last.offset + last.bytes;
    line.sourceBytes = sourceWhole ? end : 0;
    // 보통은 줄의 글 가운데 일부와 같다. 그때는 복사하지 않는다.
    const StringView compact(buffer.Data(), buffer.Size());
    const StringView inPlace(data + first.offset, end - first.offset);
    if (compact == inPlace) {
        line.compact = inPlace;
        return true;
    }

    return source.arena.Copy(compact, line.compact);
}

} // namespace lexed_source_detail

SymbolTable::SymbolTable(Allocator& allocator) noexcept : arena_(allocator), index_(allocator) {
    valid_ = true;
    for (const StringView name : FixedSymbolNames) {
        uint32 symbol = 0;
        valid_ = valid_ && InternLocked(name, symbol);
    }
}

bool SymbolTable::InternLocked(StringView name, uint32& symbol) noexcept {
    if (const uint32* found = index_.Find(name)) {
        symbol = *found;
        return true;
    }

    StringView owned;
    if (!arena_.Copy(name, owned) || !index_.Insert(owned, count_ + 1)) {
        return false;
    }

    symbol = ++count_;
    return true;
}

bool SymbolTable::Intern(Span<const StringView> names, Span<uint32> symbols) noexcept {
    platform::LockGuard lock(mutex_);
    for (usize index = 0; index < names.Size(); ++index) {
        if (!InternLocked(names[index], symbols[index])) {
            return false;
        }
    }

    return true;
}

uint32 SymbolTable::Find(StringView name) const noexcept {
    platform::LockGuard lock(mutex_);
    const uint32* found = index_.Find(name);
    return found != nullptr ? *found : 0u;
}

usize LexedSource::MemoryBytes() const noexcept {
    return arena.Capacity() + lines.Capacity() * sizeof(LexedLine) +
           tokens.Capacity() * sizeof(LexedToken) + names.Capacity() * sizeof(uint32) +
           defines.Capacity() * sizeof(LexedDefine) +
           errors.Capacity() * sizeof(ShaderSourceStatus);
}

Token LexedSource::MakeToken(const LexedLine& line, const LexedToken& token,
                             uint32 serial) const noexcept {
    const char* data = line.text.Data();
    Token made;
    made.text = StringView(data + token.offset, token.bytes);
    made.space = StringView(data + token.offset - token.spaceBytes, token.spaceBytes);
    made.line = line.firstLine + token.lineOffset;
    made.symbol = token.symbol;
    made.serial = serial;
    made.kind = token.kind;
    made.leadingSpace = token.spaceBytes != 0;
    return made;
}

bool LexedSource::AppendTokens(const LexedLine& line, uint32 serial,
                               Array<Token>& out) const noexcept {
    if (!out.TryEnsureCapacity(out.Size() + line.tokenCount)) {
        return false;
    }

    for (uint32 index = 0; index < line.tokenCount; ++index) {
        if (!out.TryPushBack(MakeToken(line, tokens[line.firstToken + index], serial))) {
            return false;
        }
    }

    return true;
}

bool LexSource(Allocator& allocator, SymbolTable& symbols, StringView path, StringView text,
               LexedSource& out) noexcept {
    using namespace lexed_source_detail;
    if (!out.arena.Copy(path, out.path)) {
        return false;
    }

    LocalNames local(allocator);
    Array<Token> tokens(allocator);
    Array<char> buffer(allocator);
    LineReader reader(allocator, text);
    while (true) {
        LogicalLine read;
        if (!reader.Next(read, out.arena, out.path, out.end)) {
            if (out.end.code == ShaderSourceError::OutOfMemory) {
                return false;
            }

            break;
        }

        LexedLine line;
        line.text = read.text;
        line.firstLine = read.firstLine;
        line.firstToken = static_cast<uint32>(out.tokens.Size());
        line.firstName = static_cast<uint32>(out.names.Size());
        line.directive = read.directive ? ReadDirectiveKind(read.text) : DirectiveKind::None;
        tokens.Clear();
        if (const ShaderSourceStatus tokenized = Tokenize(read, out.path, tokens); !tokenized) {
            if (tokenized.code == ShaderSourceError::OutOfMemory) {
                return false;
            }

            line.error = static_cast<uint32>(out.errors.Size());
            if (!out.errors.TryPushBack(tokenized)) {
                return false;
            }

            tokens.Clear();
        }

        for (const Token& token : tokens) {
            LexedToken lexed;
            lexed.offset = static_cast<uint32>(token.text.Data() - read.text.Data());
            lexed.bytes = static_cast<uint32>(token.text.ByteCount());
            lexed.spaceBytes = static_cast<uint32>(token.space.ByteCount());
            lexed.lineOffset = token.line - read.firstLine;
            lexed.kind = token.kind;
            if (token.kind == TokenKind::Identifier) {
                lexed.symbol = local.Add(token.text);
                if (lexed.symbol == 0) {
                    return false;
                }

                bool known = false;
                for (usize index = line.firstName; index < out.names.Size() && !known; ++index) {
                    known = out.names[index] == lexed.symbol;
                }

                if (!known && !out.names.TryPushBack(lexed.symbol)) {
                    return false;
                }

                line.expand = line.expand || IsNondeterministicName(token.text);
            }

            if (!out.tokens.TryPushBack(lexed)) {
                return false;
            }
        }

        line.tokenCount = static_cast<uint32>(out.tokens.Size()) - line.firstToken;
        line.nameCount = static_cast<uint32>(out.names.Size()) - line.firstName;
        if (line.directive == DirectiveKind::None && !BuildWholeLine(out, line, buffer)) {
            return false;
        }

        if (!out.lines.TryPushBack(line)) {
            return false;
        }
    }

    // 원문 안 번호를 표의 번호로 바꾼다.
    Array<uint32> assigned(allocator);
    if (!assigned.TryResize(local.names.Size()) ||
        !symbols.Intern(local.names.View(), Span<uint32>(assigned.Data(), assigned.Size()))) {
        return false;
    }

    for (LexedToken& token : out.tokens) {
        token.symbol = token.symbol != 0 ? assigned[token.symbol - 1] : 0u;
    }

    for (uint32& name : out.names) {
        name = assigned[name - 1];
    }

    // 매크로 정의는 번호가 정해진 뒤에 만든다.
    for (LexedLine& line : out.lines) {
        if (line.directive != DirectiveKind::Define || line.error != NoLexedIndex) {
            continue;
        }

        tokens.Clear();
        if (!out.AppendTokens(line, 0, tokens)) {
            return false;
        }

        LexedDefine define;
        ShaderSourceStatus status;
        if (!ParseMacroDefinition(tokens.View().Mid(2), out.path, line.firstLine, out.arena,
                                  define.definition, status)) {
            if (status.code == ShaderSourceError::OutOfMemory) {
                return false;
            }

            define.error = static_cast<uint32>(out.errors.Size());
            if (!out.errors.TryPushBack(status)) {
                return false;
            }
        }

        line.link = static_cast<uint32>(out.defines.Size());
        if (!out.defines.TryPushBack(define)) {
            return false;
        }
    }

    return LinkConditions(allocator, out);
}

} // namespace rocks::shader::preprocess_detail

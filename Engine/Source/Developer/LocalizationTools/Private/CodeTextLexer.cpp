#include "CodeTextLexer.h"

namespace rocks {

namespace {

// raw 문자열 구분자의 최대 글자 수다(C++ [lex.string]).
constexpr usize LexerRawDelimiterMax = 16;

// 이 값 이상의 byte는 UTF-8 다중 byte 글자의 일부다(식별자 글자로 본다).
constexpr unsigned char LexerAsciiLimit = 0x80;

// UTF-8 BOM이다(파일 맨 앞에 있으면 건너뛴다).
constexpr StringView LexerUtf8Bom = "\xEF\xBB\xBF";

bool LexerIsIdentifierStart(char c) noexcept {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_' ||
           static_cast<unsigned char>(c) >= LexerAsciiLimit;
}

bool LexerIsIdentifierPart(char c) noexcept {
    return LexerIsIdentifierStart(c) || (c >= '0' && c <= '9');
}

bool LexerIsDigit(char c) noexcept {
    return c >= '0' && c <= '9';
}

} // namespace

CodeTextLexer::CodeTextLexer(StringView text) noexcept : text_(text) {
    if (text_.StartsWith(LexerUtf8Bom, StringComparison::CaseSensitive)) {
        pos_ = LexerUtf8Bom.ByteCount();
        lineStart_ = pos_;
    }
}

void CodeTextLexer::NewLine(usize next) noexcept {
    ++line_;
    lineStart_ = next;
}

// 공백·주석·줄 이어짐을 건너뛴다. 전처리 줄 안에서는 줄바꿈에서 멈춘다.
void CodeTextLexer::SkipSpace() noexcept {
    while (pos_ < text_.ByteCount()) {
        const char c = At(pos_);
        if (c == '\n') {
            if (directive_) {
                return;
            }

            NewLine(pos_ + 1);
            atLineStart_ = true;
            ++pos_;
        } else if (c == '\\' && At(pos_ + 1) == '\n') {
            NewLine(pos_ + 2);
            pos_ += 2;
        } else if (c == '\\' && At(pos_ + 1) == '\r' && At(pos_ + 2) == '\n') {
            NewLine(pos_ + 3);
            pos_ += 3;
        } else if (c == ' ' || c == '\t' || c == '\r' || c == '\v' || c == '\f') {
            ++pos_;
        } else if (c == '/' && At(pos_ + 1) == '/') {
            // `\`로 끝나는 줄 주석은 다음 줄까지 이어진다.
            while (pos_ < text_.ByteCount() && At(pos_) != '\n') {
                if (At(pos_) == '\\' && At(pos_ + 1) == '\n') {
                    NewLine(pos_ + 2);
                    pos_ += 2;
                } else if (At(pos_) == '\\' && At(pos_ + 1) == '\r' && At(pos_ + 2) == '\n') {
                    NewLine(pos_ + 3);
                    pos_ += 3;
                } else {
                    ++pos_;
                }
            }
        } else if (c == '/' && At(pos_ + 1) == '*') {
            pos_ += 2;
            while (pos_ < text_.ByteCount() && !(At(pos_) == '*' && At(pos_ + 1) == '/')) {
                if (At(pos_) == '\n') {
                    NewLine(pos_ + 1);
                }

                ++pos_;
            }

            pos_ = pos_ < text_.ByteCount() ? pos_ + 2 : pos_;
        } else {
            return;
        }
    }
}

// 따옴표 하나로 끝나는 리터럴(문자열·문자)의 끝까지 간다. pos_는 여는 따옴표다.
void CodeTextLexer::LexQuoted(CodeToken& token, char quote) noexcept {
    ++pos_;
    token.contentBegin = pos_;
    token.terminated = false;
    while (pos_ < text_.ByteCount()) {
        const char c = At(pos_);
        if (c == '\\') {
            if (At(pos_ + 1) == '\n') {
                NewLine(pos_ + 2);
            } else if (At(pos_ + 1) == '\r' && At(pos_ + 2) == '\n') {
                NewLine(pos_ + 3);
                ++pos_;
            }

            pos_ += 2;
        } else if (c == quote) {
            token.contentEnd = pos_;
            token.terminated = true;
            ++pos_;
            return;
        } else if (c == '\n') {
            break;
        } else {
            ++pos_;
        }
    }

    pos_ = pos_ < text_.ByteCount() ? pos_ : text_.ByteCount();
    token.contentEnd = pos_;
}

// raw 문자열이다. pos_는 여는 따옴표다.
void CodeTextLexer::LexRaw(CodeToken& token) noexcept {
    token.raw = true;
    token.terminated = false;
    const usize delimiterBegin = pos_ + 1;
    usize cursor = delimiterBegin;
    while (cursor < text_.ByteCount() && At(cursor) != '(') {
        const char c = At(cursor);
        if (c == ')' || c == '\\' || c == ' ' || c == '\t' || c == '\n' || c == '"' ||
            cursor - delimiterBegin >= LexerRawDelimiterMax) {
            pos_ = cursor;
            token.contentBegin = cursor;
            token.contentEnd = cursor;
            return;
        }

        ++cursor;
    }

    if (cursor >= text_.ByteCount()) {
        pos_ = text_.ByteCount();
        token.contentBegin = pos_;
        token.contentEnd = pos_;
        return;
    }

    const StringView delimiter = text_.SliceBytes(delimiterBegin, cursor - delimiterBegin);
    token.contentBegin = cursor + 1;
    usize scan = token.contentBegin;
    while (scan < text_.ByteCount()) {
        if (At(scan) == ')' && scan + 1 + delimiter.ByteCount() < text_.ByteCount() &&
            text_.SliceBytes(scan + 1, delimiter.ByteCount()) == delimiter &&
            At(scan + 1 + delimiter.ByteCount()) == '"') {
            token.contentEnd = scan;
            token.terminated = true;
            pos_ = scan + delimiter.ByteCount() + 2;
            return;
        }

        if (At(scan) == '\n') {
            NewLine(scan + 1);
        }

        ++scan;
    }

    token.contentEnd = text_.ByteCount();
    pos_ = text_.ByteCount();
}

// 문자열 뒤 사용자 정의 접미다.
void CodeTextLexer::LexSuffix(CodeToken& token) noexcept {
    if (token.terminated && LexerIsIdentifierStart(At(pos_))) {
        token.suffixed = true;
        while (pos_ < text_.ByteCount() && LexerIsIdentifierPart(At(pos_))) {
            ++pos_;
        }
    }
}

// 접두가 붙은 리터럴인지 본다(식별자 뒤 바로 따옴표). 리터럴이면 token을 채우고 참이다.
bool CodeTextLexer::LexPrefixed(CodeToken& token, StringView identifier) noexcept {
    const char next = At(pos_);
    const bool raw = identifier == "R" || identifier == "u8R" || identifier == "uR" ||
                     identifier == "UR" || identifier == "LR";
    const bool encoded =
        identifier == "u8" || identifier == "u" || identifier == "U" || identifier == "L";
    if (next == '"' && raw) {
        token.kind = CodeTokenKind::String;
        token.prefixed = identifier != "R";
        LexRaw(token);
        LexSuffix(token);
        return true;
    }

    if ((next == '"' || next == '\'') && encoded) {
        token.kind = next == '"' ? CodeTokenKind::String : CodeTokenKind::Char;
        token.prefixed = true;
        LexQuoted(token, next);
        LexSuffix(token);
        return true;
    }

    return false;
}

void CodeTextLexer::LexNumber() noexcept {
    while (pos_ < text_.ByteCount()) {
        const char c = At(pos_);
        const char previous = At(pos_ - 1);
        if (LexerIsIdentifierPart(c) || c == '.') {
            ++pos_;
        } else if (c == '\'' && LexerIsIdentifierPart(At(pos_ + 1))) {
            ++pos_;
        } else if ((c == '+' || c == '-') &&
                   (previous == 'e' || previous == 'E' || previous == 'p' || previous == 'P')) {
            ++pos_;
        } else {
            return;
        }
    }
}

// 토큰 하나를 읽는다(전처리 줄 처리 없음).
void CodeTextLexer::Next(CodeToken& token) noexcept {
    token = CodeToken{};
    SkipSpace();
    token.begin = pos_;
    token.line = line_;
    token.column = static_cast<uint32>(pos_ - lineStart_ + 1);
    token.firstOnLine = atLineStart_;
    if (pos_ >= text_.ByteCount()) {
        token.kind = directive_ ? CodeTokenKind::DirectiveEnd : CodeTokenKind::End;
        token.end = pos_;
        return;
    }

    const char c = At(pos_);
    if (directive_ && c == '\n') {
        token.kind = CodeTokenKind::DirectiveEnd;
        token.end = pos_;
        return;
    }

    atLineStart_ = false;
    if (LexerIsIdentifierStart(c)) {
        while (pos_ < text_.ByteCount() && LexerIsIdentifierPart(At(pos_))) {
            ++pos_;
        }

        if (!LexPrefixed(token, text_.SliceBytes(token.begin, pos_ - token.begin))) {
            token.kind = CodeTokenKind::Identifier;
        }
    } else if (LexerIsDigit(c) || (c == '.' && LexerIsDigit(At(pos_ + 1)))) {
        token.kind = CodeTokenKind::Number;
        ++pos_;
        LexNumber();
    } else if (c == '"') {
        token.kind = CodeTokenKind::String;
        LexQuoted(token, '"');
        LexSuffix(token);
    } else if (c == '\'') {
        token.kind = CodeTokenKind::Char;
        LexQuoted(token, '\'');
    } else {
        token.kind = CodeTokenKind::Punct;
        // `=>`는 C#(빌드 규칙)의 식 본문·switch 식·람다다. 템플릿 인자의 `>`와 가른다.
        const bool pair =
            (c == ':' && At(pos_ + 1) == ':') || ((c == '-' || c == '=') && At(pos_ + 1) == '>');
        pos_ += pair ? 2 : 1;
    }

    token.end = pos_;
}

} // namespace rocks

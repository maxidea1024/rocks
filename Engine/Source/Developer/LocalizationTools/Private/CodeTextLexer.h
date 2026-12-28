#pragma once

#include <Base/Types.h>
#include <Core/Text/StringView.h>

// C++ 소스의 토큰 읽기다(Docs/Design/Localization 7.3절 "LZ3h 구현 규칙"). 코드 문구 읽기
// (CodeTextScan.cpp)와 Format 호출 읽기(CodeFormatScan.cpp)가 같이 쓴다. 주석과 줄 이어짐을
// 건너뛰고, 문자열은 내용 구간과 꼴만 알린다(이스케이프는 풀지 않는다). 모듈 안에서만 쓴다.
namespace rocks {

// 토큰의 종류다.
enum class CodeTokenKind : uint8 {
    End,
    Identifier,
    String,
    Char,
    Number,
    Punct,
    // 전처리 줄의 끝(줄바꿈 앞 — 줄바꿈은 소비하지 않는다)
    DirectiveEnd
};

// 토큰 하나다. begin·end는 text의 byte 구간이고, line·column은 1부터다(열은 그 줄의 byte 위치).
struct CodeToken {
    CodeTokenKind kind = CodeTokenKind::End;
    usize begin = 0;
    usize end = 0;
    uint32 line = 0;
    uint32 column = 0;
    // 줄의 첫 토큰이다(`#` 전처리 줄 판정).
    bool firstOnLine = false;
    // String: 내용 구간과 꼴이다.
    usize contentBegin = 0;
    usize contentEnd = 0;
    bool raw = false;
    bool prefixed = false;
    bool suffixed = false;
    bool terminated = true;
};

// 토큰을 앞에서부터 하나씩 읽는다. text는 이 객체보다 오래 산다. 할당하지 않고 실패하지 않는다
// (끝나지 않은 문자열은 terminated가 거짓이다).
//
// 사용 예:
//   CodeTextLexer lexer(source);
//   CodeToken token;
//   for (lexer.Next(token); token.kind != CodeTokenKind::End; lexer.Next(token)) { … }
class CodeTextLexer {
public:
    // 맨 앞의 UTF-8 BOM은 건너뛴다.
    explicit CodeTextLexer(StringView text) noexcept;

    // 다음 토큰을 token에 둔다. 전처리 줄도 보통 토큰으로 낸다(`#`는 firstOnLine이 참인 구두점).
    void Next(CodeToken& token) noexcept;

    // 참이면 줄 끝에서 멈춘다: 그 줄의 토큰을 다 읽으면 DirectiveEnd를 낸다(전처리 줄을 읽는 동안).
    void StopAtLineEnd(bool stop) noexcept {
        directive_ = stop;
    }

    // token의 글자다.
    StringView TextOf(const CodeToken& token) const noexcept {
        return text_.SliceBytes(token.begin, token.end - token.begin);
    }

    // index번째 byte다(끝을 넘으면 NUL).
    char At(usize index) const noexcept {
        return index < text_.ByteCount() ? text_.Data()[index] : '\0';
    }

private:
    void NewLine(usize next) noexcept;
    void SkipSpace() noexcept;
    void LexQuoted(CodeToken& token, char quote) noexcept;
    void LexRaw(CodeToken& token) noexcept;
    void LexSuffix(CodeToken& token) noexcept;
    bool LexPrefixed(CodeToken& token, StringView identifier) noexcept;
    void LexNumber() noexcept;

    StringView text_;
    usize pos_ = 0;
    uint32 line_ = 1;
    usize lineStart_ = 0;
    bool atLineStart_ = true;
    bool directive_ = false;
};

} // namespace rocks

#pragma once

#include "ShaderLexedSource.h"

// 전처리 출력 쓰기다(Docs/Design/ShaderSystem 11.1절 SC3, 16.10절 SSD124).
namespace rocks::shader::preprocess_detail {

// 출력 토큰 하나의 위치다. #pragma 줄은 토큰 하나로 센다. 두 꼴(ShaderSourceLayout)의 토큰은 순서와
// 수가 같으므로 번호로 짝을 지으면 한 꼴의 위치에서 다른 꼴의 위치를 얻는다.
struct OutputPosition {
    // 컴파일러가 진단에 쓸 경로·줄(#line을 따른 것)·열(1부터, byte)이다.
    StringView path;
    uint32 line = 0;
    uint32 column = 0;
    uint32 bytes = 0;
};

// SourceLines: 토큰을 원문 줄 위치에 놓는다. 같은 파일에서 MaxShaderBlankLineRun 줄 이하로 건너뛰면
// 빈 줄, 더 건너뛰거나 파일이 바뀌면 #line이다.
// Compact: 첫 줄의 #line 하나 뒤로 토큰이 있는 논리 줄마다 한 줄이다. 줄 앞 공백은 없고 토큰 사이
// 공백은 하나다.
class OutputWriter final : public TokenSink {
public:
    // positions가 있으면 토큰마다 위치를 적는다(통째로 쓰기를 쓰지 않는다).
    OutputWriter(Context& context, String& out, ShaderSourceLayout layout,
                 Array<OutputPosition>* positions) noexcept
        : context_(context), out_(out), positions_(positions), layout_(layout) {
    }

    bool Put(const Token& token) noexcept override;

    // 매크로가 없는 줄을 통째로 쓴다. 토큰을 하나씩 Put한 것과 byte가 같다. 통째로 쓸 수 없는
    // 줄이면 written이 false이고 아무것도 쓰지 않는다.
    bool PutWholeLine(const LexedSource& source, const LexedLine& line, uint32 serial,
                      bool& written) noexcept;

    // #pragma 줄을 한 줄로 쓴다(끝 공백 제외, Compact는 앞 공백도 제외).
    bool PutPragma(uint32 line, StringView text, uint32 serial) noexcept;

    bool Finish() noexcept;

private:
    bool Write(StringView text) noexcept;
    bool WriteLineDirective(StringView path, uint32 line) noexcept;
    // SourceLines: 출력 위치를 path의 line으로 옮긴다. 이미 그 줄이거나 지나쳤으면(매크로 호출이
    // 여러 줄에 걸친 경우) 그대로 둔다.
    bool MoveTo(StringView path, uint32 line) noexcept;
    // Compact: 새 줄을 시작한다.
    bool StartLine(uint32 line, uint32 serial) noexcept;
    bool Record(StringView text) noexcept;

    Context& context_;
    String& out_;
    Array<OutputPosition>* positions_;
    ShaderSourceLayout layout_;
    StringView path_;
    // SourceLines는 컴파일러가 보는 지금 줄, Compact는 오류 위치로 쓸 원문 줄이다.
    uint32 line_ = 0;
    // Compact 출력의 지금 줄(첫 #line 뒤부터 1)이다.
    uint32 compactLine_ = 0;
    uint32 serial_ = 0;
    // 지금 줄이 시작한 출력 byte 자리다.
    usize lineStart_ = 0;
    bool atLineStart_ = true;
    StringView previous_;
    TokenKind previousKind_ = TokenKind::Other;
};

} // namespace rocks::shader::preprocess_detail

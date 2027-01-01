#include "ShaderPreprocessorOutput.h"

namespace rocks::shader::preprocess_detail {

namespace preprocess_output_detail {

// 출력 #line의 줄 번호 최대 자릿수(uint32)다.
constexpr usize MaxLineNumberDigits = 10;

bool IsBlank(char value) noexcept {
    return value == ' ' || value == '\t';
}

} // namespace preprocess_output_detail

bool OutputWriter::Write(StringView text) noexcept {
    if (text.IsEmpty()) {
        return true;
    }

    if (out_.ByteCount() + text.ByteCount() > context_.limits.outputBytes) {
        return context_.Fail(ShaderSourceError::OutputTooLarge, line_,
                             "preprocessed shader exceeds the output limit");
    }

    if (!out_.TryAppend(text)) {
        return context_.OutOfMemory(line_);
    }

    return true;
}

bool OutputWriter::WriteLineDirective(StringView path, uint32 line) noexcept {
    using preprocess_output_detail::MaxLineNumberDigits;
    char digits[MaxLineNumberDigits];
    usize count = 0;
    uint32 value = line;
    do {
        digits[MaxLineNumberDigits - 1 - count] = static_cast<char>('0' + value % 10);
        value /= 10;
        ++count;
    } while (value != 0);

    return (atLineStart_ || Write(StringView("\n"))) && Write(StringView("#line ")) &&
           Write(StringView(digits + MaxLineNumberDigits - count, count)) &&
           Write(StringView(" \"")) && Write(path) && Write(StringView("\"\n"));
}

bool OutputWriter::MoveTo(StringView path, uint32 line) noexcept {
    const bool sameFile = path == path_;
    if (sameFile && line <= line_) {
        return true;
    }

    if (sameFile && line - line_ <= MaxShaderBlankLineRun) {
        for (uint32 gap = line - line_; gap > 0; --gap) {
            if (!Write(StringView("\n"))) {
                return false;
            }
        }
    } else if (!WriteLineDirective(path, line)) {
        return false;
    }

    if (positions_ == nullptr) {
        path_ = path;
    } else if (!sameFile && !context_.persistent.Copy(path, path_)) {
        // 위치의 경로는 캐시에 넣지 않은 원문이 사라진 뒤에도 쓰므로 사본이다. 같은 파일이면 이미
        // 만든 사본을 그대로 쓴다.
        return context_.OutOfMemory(line);
    }

    line_ = line;
    lineStart_ = out_.ByteCount();
    atLineStart_ = true;
    previous_ = StringView();
    return true;
}

bool OutputWriter::StartLine(uint32 line, uint32 serial) noexcept {
    line_ = line;
    if (compactLine_ == 0) {
        if (!WriteLineDirective(StringView(CompactShaderSourcePath), 1)) {
            return false;
        }
    } else {
        // '\' 뒤의 줄바꿈은 컴파일러가 줄 이음으로 읽는다. 빈 줄 하나가 그것을 받는다.
        const bool splice = out_.View().Data()[out_.ByteCount() - 1] == '\\';
        if (!Write(splice ? StringView("\n\n") : StringView("\n"))) {
            return false;
        }

        compactLine_ += splice ? 1u : 0u;
    }

    ++compactLine_;
    serial_ = serial;
    lineStart_ = out_.ByteCount();
    atLineStart_ = true;
    previous_ = StringView();
    return true;
}

bool OutputWriter::Record(StringView text) noexcept {
    if (positions_ == nullptr) {
        return true;
    }

    const bool compact = layout_ == ShaderSourceLayout::Compact;
    OutputPosition position;
    position.path = compact ? StringView(CompactShaderSourcePath) : path_;
    position.line = compact ? compactLine_ : line_;
    position.column = static_cast<uint32>(out_.ByteCount() - lineStart_) + 1;
    position.bytes = static_cast<uint32>(text.ByteCount());
    return static_cast<bool>(positions_->TryPushBack(position)) || context_.OutOfMemory(line_);
}

bool OutputWriter::Put(const Token& token) noexcept {
    if (layout_ == ShaderSourceLayout::Compact) {
        if (token.serial != serial_ && !StartLine(token.line, token.serial)) {
            return false;
        }

        if (!atLineStart_ &&
            (token.leadingSpace ||
             NeedsSeparator(previous_, previousKind_, token.text, token.kind)) &&
            !Write(StringView(" "))) {
            return false;
        }
    } else {
        if (!MoveTo(context_.path, token.line)) {
            return false;
        }

        if (atLineStart_ || !token.space.IsEmpty()) {
            if (!Write(token.space)) {
                return false;
            }
        } else if ((token.leadingSpace ||
                    NeedsSeparator(previous_, previousKind_, token.text, token.kind)) &&
                   !Write(StringView(" "))) {
            return false;
        }
    }

    if (!Record(token.text) || !Write(token.text)) {
        return false;
    }

    atLineStart_ = false;
    previous_ = token.text;
    previousKind_ = token.kind;
    return true;
}

bool OutputWriter::PutWholeLine(const LexedSource& source, const LexedLine& line, uint32 serial,
                                bool& written) noexcept {
    written = false;
    if (positions_ != nullptr) {
        return true;
    }

    StringView text = line.compact;
    if (layout_ == ShaderSourceLayout::Compact) {
        if (!StartLine(line.firstLine, serial)) {
            return false;
        }
    } else {
        // 지나친 줄이면(같은 파일을 잇달아 두 번 include) 앞 글에 이어 쓰므로 토큰마다 본다.
        if (line.sourceBytes == 0 || (context_.path == path_ && line.firstLine <= line_)) {
            return true;
        }

        if (!MoveTo(context_.path, line.firstLine)) {
            return false;
        }

        text = StringView(line.text.Data(), line.sourceBytes);
    }

    if (!Write(text)) {
        return false;
    }

    const LexedToken& last = source.tokens[line.firstToken + line.tokenCount - 1];
    atLineStart_ = false;
    previous_ = StringView(line.text.Data() + last.offset, last.bytes);
    previousKind_ = last.kind;
    written = true;
    return true;
}

bool OutputWriter::PutPragma(uint32 line, StringView text, uint32 serial) noexcept {
    using preprocess_output_detail::IsBlank;
    usize begin = 0;
    usize end = text.ByteCount();
    while (end > 0 && IsBlank(text.Data()[end - 1])) {
        --end;
    }

    while (begin < end && IsBlank(text.Data()[begin])) {
        ++begin;
    }

    if (layout_ == ShaderSourceLayout::Compact) {
        if (!StartLine(line, serial)) {
            return false;
        }
    } else {
        if (!MoveTo(context_.path, line)) {
            return false;
        }

        if (!atLineStart_) {
            if (!Write(StringView("\n"))) {
                return false;
            }

            lineStart_ = out_.ByteCount();
        }

        // 위치는 들여쓰기 뒤의 '#'다(두 꼴이 같은 글자를 가리킨다).
        if (!Write(StringView(text.Data(), begin))) {
            return false;
        }
    }

    const StringView trimmed(text.Data() + begin, end - begin);
    if (!Record(trimmed) || !Write(trimmed)) {
        return false;
    }

    atLineStart_ = false;
    previous_ = StringView();
    return true;
}

bool OutputWriter::Finish() noexcept {
    return atLineStart_ || Write(StringView("\n"));
}

} // namespace rocks::shader::preprocess_detail

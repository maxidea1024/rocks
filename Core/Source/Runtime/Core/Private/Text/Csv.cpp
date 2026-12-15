#include <Core/Text/Csv.h>

#include <Core/Text/StringBuilder.h>

// CSV 읽기다(Core/Text/Csv.h). UE FCsvParser::ParseRows·ParseRow·ParseCell·MeasureNewLine
// (Runtime/Core/Private/Serialization/Csv/CsvParser.cpp:25-160)의 상태 기계를 그대로 따르되, 원본을
// 제자리에서 고치지 않고 칸을 사본으로 만든다.
namespace rocks {

namespace {

constexpr char Quote = '"';
constexpr char Comma = ',';
constexpr char CarriageReturn = '\r';
constexpr char LineFeed = '\n';
constexpr char Terminator = '\0';
constexpr char CsvSpace = ' ';
constexpr char CsvTab = '\t';
constexpr StringView CsvQuoteText = "\"";
constexpr StringView CsvEscapedQuote = "\"\"";

bool CsvIsBlank(char value) noexcept {
    return value == CsvSpace || value == CsvTab;
}

bool CsvHasSpecial(StringView value) noexcept {
    for (const char c : value) {
        if (c == Quote || c == Comma || c == CarriageReturn || c == LineFeed) {
            return true;
        }
    }

    return false;
}

// prefix와 value를 이은 값을 따옴표로 감싸야 하는지다(AppendCsvField).
bool CsvNeedsQuotes(StringView prefix, StringView value) noexcept {
    if (prefix.IsEmpty() && value.IsEmpty()) {
        return false;
    }

    const char first = prefix.IsEmpty() ? value.Data()[0] : prefix.Data()[0];
    const char last = value.IsEmpty() ? prefix.Data()[prefix.ByteCount() - 1]
                                      : value.Data()[value.ByteCount() - 1];
    return CsvIsBlank(first) || CsvIsBlank(last) || CsvHasSpecial(prefix) || CsvHasSpecial(value);
}

// value의 `"`를 `""`로 바꿔 붙인다.
void CsvAppendEscaped(StringBuilderBase& out, StringView value) noexcept {
    usize start = 0;
    for (usize index = 0; index < value.ByteCount(); ++index) {
        if (value.Data()[index] == Quote) {
            out.Append(value.SliceBytes(start, index - start)).Append(CsvEscapedQuote);
            start = index + 1;
        }
    }

    out.Append(value.SliceBytes(start, value.ByteCount() - start));
}

// 파싱 상태다(UE EParseResult와 읽는 위치).
enum class CsvStep : uint8 {
    EndOfCell,
    EndOfRow,
    EndOfString
};

class CsvParser {
public:
    CsvParser(StringView text, Array<CsvRow>& out) noexcept : text_(text), out_(out) {
    }

    Result<void> Run() noexcept {
        // UE는 비지 않은 문자열이면 파싱한다(첫 byte가 NUL이어도 빈 칸 하나짜리 행이 생긴다).
        if (text_.IsEmpty()) {
            return Result<void>::Success();
        }

        CsvStep step = CsvStep::EndOfRow;
        do {
            auto parsed = ParseRow();
            if (!parsed) {
                return Result<void>::Failure(parsed.Error());
            }

            step = parsed.Value();
        } while (step != CsvStep::EndOfString);

        return Result<void>::Success();
    }

private:
    // 문자열 끝(길이 끝 또는 NUL)이다.
    bool AtEnd() const noexcept {
        return position_ >= text_.ByteCount() || text_.Data()[position_] == Terminator;
    }

    char At(usize index) const noexcept {
        return index < text_.ByteCount() ? text_.Data()[index] : Terminator;
    }

    // UE MeasureNewLine: `\r\n` 2, `\r`·`\n` 1, 아니면 0.
    usize MeasureNewLine(usize index) const noexcept {
        const char current = At(index);
        if (current == CarriageReturn) {
            return At(index + 1) == LineFeed ? 2 : 1;
        }

        return current == LineFeed ? 1 : 0;
    }

    // 줄 끝 하나를 건너뛰고 물리 줄 번호를 센다.
    void SkipNewLine(usize size) noexcept {
        position_ += size;
        ++line_;
    }

    Result<CsvStep> ParseRow() noexcept {
        // 행 첫머리의 줄 끝은 빈 줄이다.
        const usize newLine = MeasureNewLine(position_);
        if (newLine != 0) {
            SkipNewLine(newLine);
            return Result<CsvStep>::Success(AtEnd() ? CsvStep::EndOfString : CsvStep::EndOfRow);
        }

        CsvRow row(out_.GetAllocator());
        row.line = line_;
        if (auto pushed = out_.TryPushBack(Move(row)); !pushed) {
            return Result<CsvStep>::Failure(pushed.Error());
        }

        CsvStep step = CsvStep::EndOfCell;
        do {
            auto parsed = ParseCell(out_[out_.Size() - 1]);
            if (!parsed) {
                return parsed;
            }

            step = parsed.Value();
        } while (step == CsvStep::EndOfCell);

        return Result<CsvStep>::Success(step);
    }

    Result<CsvStep> ParseCell(CsvRow& row) noexcept {
        String cell(out_.GetAllocator());
        bool quoted = At(position_) == Quote;
        if (quoted) {
            ++position_;
        }

        // 칸 글자는 이어진 구간째 붙인다(구간은 ASCII 특수 글자에서만 끊기므로 UTF-8 글자를 쪼개지
        // 않는다 — String은 붙일 때마다 UTF-8을 검사한다).
        usize runStart = position_;
        auto flush = [this, &cell, &runStart]() noexcept -> Result<void> {
            const StringView run(text_.Data() + runStart, position_ - runStart);
            runStart = position_;
            return run.IsEmpty() ? Result<void>::Success() : cell.TryAppend(run);
        };

        auto finish = [&row, &cell](CsvStep step) noexcept -> Result<CsvStep> {
            if (auto pushed = row.cells.TryPushBack(Move(cell)); !pushed) {
                return Result<CsvStep>::Failure(pushed.Error());
            }

            return Result<CsvStep>::Success(step);
        };

        while (!AtEnd()) {
            const char current = text_.Data()[position_];
            if (quoted) {
                if (current == Quote) {
                    if (auto flushed = flush(); !flushed) {
                        return Result<CsvStep>::Failure(flushed.Error());
                    }

                    // 따옴표 연속: 하나마다 열림·닫힘이 바뀌고, 다시 열릴 때 따옴표 하나를
                    // 쓴다(`""`).
                    while (At(position_) == Quote) {
                        ++position_;
                        quoted = !quoted;
                        if (quoted) {
                            if (auto appended = cell.TryAppend(CsvQuoteText); !appended) {
                                return Result<CsvStep>::Failure(appended.Error());
                            }
                        }
                    }

                    runStart = position_;
                    continue;
                }
            } else {
                const usize newLine = MeasureNewLine(position_);
                if (newLine != 0) {
                    if (auto flushed = flush(); !flushed) {
                        return Result<CsvStep>::Failure(flushed.Error());
                    }

                    SkipNewLine(newLine);
                    return finish(AtEnd() ? CsvStep::EndOfString : CsvStep::EndOfRow);
                }

                if (current == Comma) {
                    if (auto flushed = flush(); !flushed) {
                        return Result<CsvStep>::Failure(flushed.Error());
                    }

                    ++position_;
                    // 다음 칸이 하나 더 있다(끝이면 빈 칸을 더하고 EndOfString).
                    return finish(CsvStep::EndOfCell);
                }
            }

            // 따옴표 안의 줄바꿈도 물리 줄로 센다.
            if (current == LineFeed ||
                (current == CarriageReturn && At(position_ + 1) != LineFeed)) {
                ++line_;
            }

            ++position_;
        }

        if (auto flushed = flush(); !flushed) {
            return Result<CsvStep>::Failure(flushed.Error());
        }

        return finish(CsvStep::EndOfString);
    }

    StringView text_;
    Array<CsvRow>& out_;
    usize position_ = 0;
    usize line_ = 1;
};

} // namespace

Result<void> TryParseCsv(StringView text, Array<CsvRow>& out) noexcept {
    // 사본에 다 만든 뒤 붙인다(실패면 out 그대로).
    Array<CsvRow> staged(out.GetAllocator());
    CsvParser parser(text, staged);
    if (auto parsed = parser.Run(); !parsed) {
        return parsed;
    }

    if (auto reserved = out.TryReserve(out.Size() + staged.Size()); !reserved) {
        return reserved;
    }

    for (CsvRow& row : staged) {
        (void)out.TryPushBack(Move(row));
    }

    return Result<void>::Success();
}

void AppendCsvField(StringBuilderBase& out, StringView value) noexcept {
    AppendCsvField(out, StringView(), value);
}

void AppendCsvField(StringBuilderBase& out, StringView prefix, StringView value) noexcept {
    if (!CsvNeedsQuotes(prefix, value)) {
        out.Append(prefix).Append(value);
        return;
    }

    out.Append(CsvQuoteText);
    CsvAppendEscaped(out, prefix);
    CsvAppendEscaped(out, value);
    out.Append(CsvQuoteText);
}

} // namespace rocks

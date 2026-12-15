#include "TextCsvReader.h"

#include "TextCsvFormat.h"
#include "TextPoReader.h"

#include <Core/Containers/Span.h>
#include <Core/Text/Csv.h>
#include <Core/Text/StringBuilder.h>
#include <Platform/Fatal.h>

namespace rocks {

namespace {

constexpr char CsvReadQuote = '"';
constexpr char CsvReadComma = ',';
constexpr char CsvReadNewline = '\n';
constexpr char CsvReadCarriageReturn = '\r';
constexpr char CsvReadNul = '\0';
constexpr StringView CsvReadNameEnd = ":";
constexpr StringView CsvReadSemicolon = ";";

// 오류 메시지 조립 버퍼의 처음 크기다.
constexpr usize CsvReadMessageBytes = 128;

// CRLF가 줄 끝 하나이고, 따옴표 안 `""`가 따옴표 하나다.
constexpr usize CsvReadCrLfBytes = 2;
constexpr usize CsvReadEscapedQuoteBytes = 2;

// 항목 진단의 열이다(행 첫 글자).
constexpr uint32 CsvReadFirstColumn = 1;

bool CsvReadIsLineEnd(char c) noexcept {
    return c == CsvReadNewline || c == CsvReadCarriageReturn;
}

// 파일 한 번의 읽기다.
class CsvReadParser {
public:
    CsvReadParser(StringView bytes, TextImportFile& out, TextCsvReadError& error) noexcept
        : bytes_(bytes), out_(out), error_(error) {
        for (usize& column : columns_) {
            column = IndexNone;
        }
    }

    Result<bool> Run() noexcept {
        const StringView text = bytes_.StartsWith(TextCsvBom, StringComparison::CaseSensitive)
                                    ? bytes_.SliceBytes(TextCsvBom.ByteCount(),
                                                        bytes_.ByteCount() - TextCsvBom.ByteCount())
                                    : bytes_;
        if (!text.IsValidUtf8()) {
            return Fail(0, 0, "the file is not UTF-8; save it as CSV UTF-8");
        }

        for (const char c : text) {
            if (c == CsvReadNul) {
                return Fail(0, 0, "the file contains NUL");
            }
        }

        auto checked = CheckQuotes(text);
        if (!checked || !checked.Value()) {
            return checked;
        }

        Array<CsvRow> rows(out_.storage.GetAllocator());
        if (auto parsed = TryParseCsv(text, rows); !parsed) {
            return Result<bool>::Failure(parsed.Error());
        }

        for (const CsvRow& row : rows) {
            auto read = ReadRow(row);
            if (!read || !read.Value()) {
                return read;
            }
        }

        if (!headerFound_) {
            return Fail(0, 0, "the file has no header row");
        }

        return Result<bool>::Success(true);
    }

private:
    Result<bool> Fail(uint32 line, uint32 column, StringView message) noexcept {
        error_.line = line;
        error_.column = column;
        if (auto assigned = error_.message.TryAssign(message); !assigned) {
            return Result<bool>::Failure(assigned.Error());
        }

        return Result<bool>::Success(false);
    }

    // 따옴표 구조가 RFC 4180인지 본다(관대한 Core 읽기가 열을 조용히 삼키지 않게). 줄 끝은
    // CRLF·LF·CR이고 따옴표 안 줄 끝도 줄로 센다(Core의 물리 줄과 같다).
    Result<bool> CheckQuotes(StringView text) noexcept {
        const usize size = text.ByteCount();
        const char* data = text.Data();
        uint32 line = 1;
        usize lineStart = 0;
        usize pos = 0;
        bool cellStart = true;
        const auto column = [&lineStart](usize at) noexcept {
            return uint32(at - lineStart) + CsvReadFirstColumn;
        };

        const auto skipLineEnd = [&](usize& at) noexcept {
            at += (data[at] == CsvReadCarriageReturn && at + 1 < size &&
                   data[at + 1] == CsvReadNewline)
                      ? CsvReadCrLfBytes
                      : 1;
            ++line;
            lineStart = at;
        };

        while (pos < size) {
            const char c = data[pos];
            if (cellStart && c == CsvReadQuote) {
                const uint32 openLine = line;
                const uint32 openColumn = column(pos);
                ++pos;
                for (;;) {
                    if (pos >= size) {
                        return Fail(openLine, openColumn, "the quote is not closed");
                    }

                    if (data[pos] == CsvReadQuote) {
                        if (pos + 1 < size && data[pos + 1] == CsvReadQuote) {
                            pos += CsvReadEscapedQuoteBytes;
                            continue;
                        }

                        ++pos;
                        break;
                    }

                    if (CsvReadIsLineEnd(data[pos])) {
                        skipLineEnd(pos);
                        continue;
                    }

                    ++pos;
                }

                if (pos < size && data[pos] != CsvReadComma && !CsvReadIsLineEnd(data[pos])) {
                    return Fail(line, column(pos), "unexpected text after the closing quote");
                }

                cellStart = false;
                continue;
            }

            if (c == CsvReadComma) {
                cellStart = true;
                ++pos;
                continue;
            }

            if (CsvReadIsLineEnd(c)) {
                skipLineEnd(pos);
                cellStart = true;
                continue;
            }

            if (c == CsvReadQuote) {
                return Fail(line, column(pos),
                            "a quote is inside a cell that does not start with a quote");
            }

            cellStart = false;
            ++pos;
        }

        return Result<bool>::Success(true);
    }

    Result<bool> ReadRow(const CsvRow& row) noexcept {
        bool blank = true;
        for (const String& cell : row.cells) {
            blank = blank && cell.View().IsEmpty();
        }

        if (blank) {
            return Result<bool>::Success(true);
        }

        const StringView first = row.cells[0].View();
        if (first.StartsWith(TextCsvCommentMark, StringComparison::CaseSensitive) &&
            IsCommentRow(row)) {
            return ReadComment(
                first.SliceBytes(TextCsvCommentMark.ByteCount(),
                                 first.ByteCount() - TextCsvCommentMark.ByteCount()));
        }

        if (!headerFound_) {
            return ReadHeader(row);
        }

        return ReadEntry(row);
    }

    // 첫 칸이 `#`로 시작하는 행이 주석인지다. 머리 행 전에는 언제나다. 머리 뒤에는 key 열이 첫
    // 열이거나(키는 `#`로 시작할 수 없다) key 칸이 빌 때만이다(열 순서를 바꾼 파일에서 첫 열
    // 번역문이 `#`로 시작하는 행을 조용히 버리지 않게).
    bool IsCommentRow(const CsvRow& row) const noexcept {
        if (!headerFound_) {
            return true;
        }

        return columns_[static_cast<usize>(TextCsvColumn::Key)] == 0 ||
               Cell(row, TextCsvColumn::Key).IsEmpty();
    }

    // 주석 행 `# <이름>: <값>`에서 Language·X-Rocks-Export-Id만 본다.
    Result<bool> ReadComment(StringView comment) noexcept {
        const usize colon = comment.Find(CsvReadNameEnd, StringComparison::CaseSensitive);
        if (colon == StringView::NotFound) {
            return Result<bool>::Success(true);
        }

        const StringView name = comment.SliceBytes(0, colon).TrimAscii();
        const usize valueAt = colon + CsvReadNameEnd.ByteCount();
        const StringView value =
            comment.SliceBytes(valueAt, comment.ByteCount() - valueAt).TrimAscii();
        bool* seen = nullptr;
        TextImportSpan* span = nullptr;
        StringView twice;
        if (EqualsIgnoringAsciiCase(name, TextCsvLanguageName)) {
            seen = &out_.hasLanguage;
            span = &out_.language;
            twice = "the file has two Language rows";
        } else if (EqualsIgnoringAsciiCase(name, TextCsvExportIdName)) {
            seen = &out_.hasExportId;
            span = &out_.exportId;
            twice = "the file has two export id rows";
        } else {
            return Result<bool>::Success(true);
        }

        if (*seen) {
            return Fail(0, 0, twice);
        }

        *seen = true;
        span->offset = out_.storage.Size();
        span->length = value.ByteCount();
        if (auto appended =
                out_.storage.TryAppend(Span<const char>(value.Data(), value.ByteCount()));
            !appended) {
            return Result<bool>::Failure(appended.Error());
        }

        return Result<bool>::Success(true);
    }

    // 머리 행의 열을 찾는다(모르는 열은 무시). 머리 폭은 이름이 빈 값이 아닌 마지막 칸까지다
    // (표 계산기가 다시 저장하며 모든 행을 같은 폭으로 채워도 넘친 칸을 잡게).
    Result<bool> ReadHeader(const CsvRow& row) noexcept {
        headerFound_ = true;
        for (usize cell = 0; cell < row.cells.Size(); ++cell) {
            const StringView name = row.cells[cell].View().TrimAscii();
            if (!name.IsEmpty()) {
                headerCells_ = cell + 1;
            }

            for (usize column = 0; column < TextCsvColumnCount; ++column) {
                if (!EqualsIgnoringAsciiCase(name, TextCsvColumnNames[column])) {
                    continue;
                }

                if (columns_[column] != IndexNone) {
                    StringBuilder<CsvReadMessageBytes> message(out_.storage.GetAllocator());
                    message.AppendFormat("the header row has the column {} twice",
                                         TextCsvColumnNames[column]);
                    if (auto built = message.Status(); !built) {
                        return Result<bool>::Failure(built.Error());
                    }

                    return Fail(0, 0, message.View());
                }

                columns_[column] = cell;
            }
        }

        if (columns_[static_cast<usize>(TextCsvColumn::Key)] == IndexNone ||
            columns_[static_cast<usize>(TextCsvColumn::Translation)] == IndexNone) {
            // 로캘이 `;`를 구분자로 쓰는 표 계산기가 저장한 꼴이다(머리 행이 칸 하나).
            if (headerCells_ == 1 &&
                row.cells[0].View().Contains(CsvReadSemicolon, StringComparison::CaseSensitive)) {
                return Fail(0, 0,
                            "the header row needs the key and translation columns; save it "
                            "with comma separators");
            }

            return Fail(0, 0, "the header row needs the key and translation columns");
        }

        return Result<bool>::Success(true);
    }

    // 열의 칸(없는 열·모자란 칸은 빈 값)이다.
    StringView Cell(const CsvRow& row, TextCsvColumn column) const noexcept {
        const usize at = columns_[static_cast<usize>(column)];
        return at < row.cells.Size() ? row.cells[at].View() : StringView();
    }

    bool HasColumn(TextCsvColumn column) const noexcept {
        return columns_[static_cast<usize>(column)] != IndexNone;
    }

    // 칸 값을 storage에 붙인다: 수식 막기를 되돌리고 CRLF·CR을 LF로 바꾼다.
    Result<void> AppendCell(StringView cell, TextImportSpan& span) noexcept {
        const StringView value = TextCsvCellValue(cell);
        span.offset = out_.storage.Size();
        usize runStart = 0;
        for (usize at = 0; at < value.ByteCount(); ++at) {
            if (value.Data()[at] != CsvReadCarriageReturn) {
                continue;
            }

            if (auto appended = out_.storage.TryAppend(
                    Span<const char>(value.Data() + runStart, at - runStart));
                !appended) {
                return appended;
            }

            if (auto pushed = out_.storage.TryPushBack(CsvReadNewline); !pushed) {
                return pushed;
            }

            if (at + 1 < value.ByteCount() && value.Data()[at + 1] == CsvReadNewline) {
                ++at;
            }

            runStart = at + 1;
        }

        if (auto appended = out_.storage.TryAppend(
                Span<const char>(value.Data() + runStart, value.ByteCount() - runStart));
            !appended) {
            return appended;
        }

        span.length = out_.storage.Size() - span.offset;
        return Result<void>::Success();
    }

    Result<bool> ReadEntry(const CsvRow& row) noexcept {
        TextImportEntry entry;
        entry.line = uint32(row.line);
        entry.column = CsvReadFirstColumn;
        const struct {
            TextCsvColumn column;
            TextImportSpan* span;
        } cells[] = {
            {TextCsvColumn::Key, &entry.key},          {TextCsvColumn::Source, &entry.source},
            {TextCsvColumn::Translation, &entry.text}, {TextCsvColumn::State, &entry.state},
            {TextCsvColumn::Base, &entry.base},
        };
        for (const auto& cell : cells) {
            if (auto appended = AppendCell(Cell(row, cell.column), *cell.span); !appended) {
                return Result<bool>::Failure(appended.Error());
            }
        }

        entry.hasKey = entry.key.length != 0;
        entry.hasSource = HasColumn(TextCsvColumn::Source);
        uint64 revision = 0;
        TextAcceptance hash;
        bool hasText = false;
        entry.hasBase = ParseTextPoBase(out_.View(entry.base), revision, hash, hasText);
        entry.hasState = TryParseTextSourceState(out_.View(entry.state), entry.stateValue);
        for (usize cell = headerCells_; cell < row.cells.Size(); ++cell) {
            entry.overflow = entry.overflow || !row.cells[cell].View().IsEmpty();
        }

        if (auto pushed = out_.entries.TryPushBack(entry); !pushed) {
            return Result<bool>::Failure(pushed.Error());
        }

        return Result<bool>::Success(true);
    }

    StringView bytes_;
    TextImportFile& out_;
    TextCsvReadError& error_;
    bool headerFound_ = false;
    usize headerCells_ = 0;
    // 열마다 머리 행의 칸 색인이다(없으면 IndexNone — TextCsvColumn 값 차례).
    usize columns_[TextCsvColumnCount] = {};
};

} // namespace

Result<bool> ReadTextCsv(StringView bytes, TextImportFile& out, TextCsvReadError& error) noexcept {
    if (!out.entries.IsEmpty() || !out.storage.IsEmpty()) {
        platform::Fatal("ReadTextCsv needs an empty TextImportFile");
    }

    CsvReadParser parser(bytes, out, error);
    return parser.Run();
}

} // namespace rocks

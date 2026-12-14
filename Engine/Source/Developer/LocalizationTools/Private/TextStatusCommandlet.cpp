#include <LocalizationTools/TextStatusCommandlet.h>

#include "SourceLiteralText.h"
#include "TextToolCommand.h"

#include <Core/Algorithms.h>
#include <Core/Text/String.h>
#include <Core/Text/StringBuilder.h>
#include <Localization/RichTextMarkup.h>
#include <Platform/Fatal.h>
#include <TextCatalog/CatalogFiles.h>
#include <TextCatalog/CatalogInspection.h>

namespace rocks {

static_assert(TextStatusCommandSuccess == TextToolExitSuccess &&
                  TextStatusCommandFailed == TextToolExitFailed &&
                  TextStatusCommandUsage == TextToolExitUsage,
              "text-status uses the shared text tool exit codes");

namespace {

constexpr StringView StatusName = "text-status";
constexpr StringView StatusUsageText =
    "usage: text-status [--culture=<tag>] [--format=table|csv] [--root=<repository folder>] "
    "[--project=<project folder>]\n";
constexpr StringView StatusCultureOption = "--culture=";
constexpr StringView StatusFormatOption = "--format=";
constexpr StringView StatusFormatTable = "table";
constexpr StringView StatusFormatCsv = "csv";

// 합계 줄의 영역 이름이다(괄호는 키 문법 밖이라 영역 이름과 겹치지 않는다).
constexpr StringView StatusTotalArea = "(total)";
constexpr char StatusAreaSeparator = '.';
constexpr StringView StatusAreaHeader = "area";
constexpr StringView StatusColumnGap = "  ";
constexpr StringView StatusPadding = " ";
constexpr StringView StatusLineEnd = "\n";
constexpr StringView StatusCsvSeparator = ",";
constexpr StringView StatusCsvHeader =
    "culture,area,total,translated,reviewed,stale,unaccepted,new,rejected,words,todo\n";

// 줄 조립 버퍼의 처음 크기다(넘치면 allocator로 자란다).
constexpr usize StatusLineBytes = 256;

// 10진 자릿수를 셀 때의 밑이다.
constexpr usize StatusDecimalBase = 10;

// 원문 하나의 분류다. 고르는 순서(7.7절 — 위에서부터 처음 맞는 것)는 StatusClassify이고, 값은 수
// 열의 차례다.
enum class StatusClass : uint8 {
    Translated,
    Reviewed,
    Stale,
    Unaccepted,
    New,
    Rejected,
};

constexpr usize StatusClassCount = 6;

// 수 열(표·CSV 차례)이다: total, 분류 여섯, words, todo.
constexpr StringView StatusNumberColumns[] = {
    "total", "translated", "reviewed", "stale", "unaccepted", "new", "rejected", "words", "todo",
};

constexpr usize StatusNumberColumnCount =
    sizeof(StatusNumberColumns) / sizeof(StatusNumberColumns[0]);
constexpr usize StatusTotalColumn = 0;
constexpr usize StatusFirstClassColumn = StatusTotalColumn + 1;
constexpr usize StatusWordsColumn = StatusFirstClassColumn + StatusClassCount;
constexpr usize StatusTodoColumn = StatusWordsColumn + 1;
static_assert(StatusTodoColumn + 1 == StatusNumberColumnCount,
              "text-status columns are total, six classes, words and todo");

// 원문마다 그 키의 언어 항목에서 모은 표지(비트)다.
constexpr uint8 StatusMarkRejected = 1u << 0;
constexpr uint8 StatusMarkHasText = 1u << 1;
constexpr uint8 StatusMarkUnaccepted = 1u << 2;
constexpr uint8 StatusMarkStale = 1u << 3;
constexpr uint8 StatusMarkReviewed = 1u << 4;

// 영역 하나(또는 합계)의 줄이다. area는 검사 결과의 키를 가리킨다.
struct StatusRow {
    StringView area;
    usize values[StatusNumberColumnCount] = {};
};

StatusClass StatusClassify(uint8 marks) noexcept {
    if ((marks & StatusMarkRejected) != 0) {
        return StatusClass::Rejected;
    }

    if ((marks & StatusMarkHasText) == 0) {
        return StatusClass::New;
    }

    if ((marks & StatusMarkUnaccepted) != 0) {
        return StatusClass::Unaccepted;
    }

    if ((marks & StatusMarkStale) != 0) {
        return StatusClass::Stale;
    }

    return (marks & StatusMarkReviewed) != 0 ? StatusClass::Reviewed : StatusClass::Translated;
}

// 언어 항목 하나가 원문에 주는 표지다(원문이 있는 항목만 부른다 — UnknownKey·SourceRejected는
// 원문을 찾지 못한 항목의 상태라 오면 계약 위반이다).
uint8 StatusEntryMarks(const TextEntryInspection& entry) noexcept {
    if (entry.findingErrors != 0) {
        return StatusMarkRejected;
    }

    switch (entry.status) {
    case TextEntryStatus::Rejected:
    case TextEntryStatus::Duplicate:
        return StatusMarkRejected;
    case TextEntryStatus::UnknownKey:
    case TextEntryStatus::SourceRejected:
        platform::Fatal("A text-status entry with a source has status UnknownKey or "
                        "SourceRejected");
    case TextEntryStatus::NoText:
        return 0;
    case TextEntryStatus::Unaccepted:
        return static_cast<uint8>(StatusMarkHasText | StatusMarkUnaccepted);
    case TextEntryStatus::Stale:
        return static_cast<uint8>(StatusMarkHasText | StatusMarkStale);
    case TextEntryStatus::Current:
        return entry.state == TextCatalogStateReviewed
                   ? static_cast<uint8>(StatusMarkHasText | StatusMarkReviewed)
                   : StatusMarkHasText;
    }

    platform::Fatal("A text-status entry has a status outside TextEntryStatus");
}

// 키의 첫 segment다(첫 `.` 앞 — 없으면 키 전체).
StringView StatusArea(StringView key) noexcept {
    for (usize index = 0; index < key.ByteCount(); ++index) {
        if (key.Data()[index] == StatusAreaSeparator) {
            return key.SliceBytes(0, index);
        }
    }

    return key;
}

usize StatusDigits(usize value) noexcept {
    usize digits = 1;
    while (value >= StatusDecimalBase) {
        value /= StatusDecimalBase;
        ++digits;
    }

    return digits;
}

void StatusPad(StringBuilderBase& line, usize count) noexcept {
    for (usize index = 0; index < count; ++index) {
        line.Append(StatusPadding);
    }
}

// 명령 한 번의 실행이다.
class TextStatusCommandRun {
public:
    explicit TextStatusCommandRun(CommandletOutput& output) noexcept
        : tool_(StatusName, StatusUsageText, output), cultures_(tool_.TextMemory()),
          marks_(tool_.TextMemory()), words_(tool_.TextMemory()), rows_(tool_.TextMemory()),
          literals_(tool_.TextMemory()), markup_(tool_.TextMemory()) {
    }

    Result<int32> Run(Span<const StringView> args) noexcept {
        auto parsed = ParseArguments(args);
        if (!parsed || parsed.Value() != TextStatusCommandSuccess) {
            return parsed;
        }

        if (auto collected = tool_.CollectRoots(); !collected) {
            return tool_.Failed(collected.Error());
        }

        // 루트를 다 찾지 못했으면(오류 줄은 이미 냈다) 원문이 빠졌을 수 있어 틀린 수를 내지 않는다.
        if (tool_.ScanErrors() != 0) {
            return Result<int32>::Success(TextStatusCommandFailed);
        }

        if (!cultureGiven_) {
            if (auto listed = ListCultures(); !listed) {
                return tool_.Failed(listed.Error());
            }
        }

        // 언어가 없으면 CSV는 머리만, 표는 한 줄 알림이다(언어가 있으면 CSV 머리는 첫 언어를 읽은
        // 뒤에 낸다 — 원문 합치기 실패면 표준 출력이 비어 있게).
        if (cultures_.IsEmpty()) {
            auto printed = csv_ ? PrintCsvHeader()
                                : tool_.Print(CommandletStream::Output,
                                              "text-status: no cultures to report\n");
            if (!printed) {
                return Result<int32>::Failure(printed.Error());
            }
        }

        for (usize index = 0; index < cultures_.Size(); ++index) {
            auto counted = CountCulture(cultures_[index], index == 0);
            if (!counted) {
                return tool_.Failed(counted.Error());
            }

            if (!counted.Value()) {
                return Result<int32>::Success(TextStatusCommandFailed);
            }
        }

        return Result<int32>::Success(TextStatusCommandSuccess);
    }

private:
    // 인자를 읽는다. 사용법 오류면 TextStatusCommandUsage다.
    Result<int32> ParseArguments(Span<const StringView> args) noexcept {
        bool formatGiven = false;
        for (const StringView arg : args) {
            bool taken = false;
            auto root = tool_.TakeRootOption(arg, taken);
            if (!root || root.Value() != TextStatusCommandSuccess) {
                return root;
            }

            if (taken) {
                continue;
            }

            const bool culture =
                arg.StartsWith(StatusCultureOption, StringComparison::CaseSensitive);
            const bool format = arg.StartsWith(StatusFormatOption, StringComparison::CaseSensitive);
            if (!culture && !format) {
                return tool_.Usage("unknown argument");
            }

            const StringView prefix = culture ? StatusCultureOption : StatusFormatOption;
            const StringView value =
                arg.SliceBytes(prefix.ByteCount(), arg.ByteCount() - prefix.ByteCount());
            if ((culture && cultureGiven_) || (format && formatGiven)) {
                return tool_.Usage("an option is given twice");
            }

            if (value.IsEmpty()) {
                return tool_.Usage("an option has an empty value");
            }

            if (format) {
                formatGiven = true;
                if (value != StatusFormatTable && value != StatusFormatCsv) {
                    return tool_.Usage("--format must be table or csv");
                }

                csv_ = value == StatusFormatCsv;
                continue;
            }

            cultureGiven_ = true;
            auto tag = CultureTag::Parse(value);
            if (!tag) {
                return tool_.Usage("--culture has an invalid culture tag");
            }

            if (tag.Value().View() == SourceCultureFolder) {
                return tool_.Usage("--culture must not name the source language en");
            }

            if (auto pushed = cultures_.TryPushBack(Move(tag.Value())); !pushed) {
                return tool_.Failed(pushed.Error());
            }
        }

        return tool_.ResolveRoots();
    }

    // 셀 언어 목록이다(--culture가 없을 때). 이름이 정규화한 태그가 아닌 폴더는 경고한다.
    Result<void> ListCultures() noexcept {
        Array<String> skipped(tool_.TextMemory());
        if (auto listed = tool_.ListCultures(cultures_, skipped); !listed) {
            return listed;
        }

        for (const String& folder : skipped) {
            if (auto reported = tool_.PrintDiagnostic(
                    false, folder.View(), 0, 0,
                    "the folder name is not a normalized culture tag; it is not counted (and not "
                    "read at run time)");
                !reported) {
                return reported;
            }
        }

        return Result<void>::Success();
    }

    // 언어 하나를 읽고 세어 낸다. 원문 파일을 합칠 수 없으면(오류 줄을 낸 뒤) 거짓이다. first면
    // 단어를 셀 수 없는 원문을 알린다(원문은 언어마다 같으므로 한 번).
    Result<bool> CountCulture(const CultureTag& culture, bool first) noexcept {
        Array<StringView> folders(tool_.TextMemory());
        if (auto listed = tool_.LocalizationFolders(folders); !listed) {
            return Result<bool>::Failure(listed.Error());
        }

        auto inspected = InspectCultureFiles(
            tool_.Files(), Span<const StringView>(folders.Data(), folders.Size()), culture);
        if (!inspected) {
            if (inspected.Error() != ErrorCode::AlreadyExists) {
                return Result<bool>::Failure(inspected.Error());
            }

            if (auto printed = tool_.Print(CommandletStream::Error,
                                           "text-status: error: the source language files could "
                                           "not be merged; run text-check to see the conflicting "
                                           "texts\n");
                !printed) {
                return Result<bool>::Failure(printed.Error());
            }

            return Result<bool>::Success(false);
        }

        inspection_ = Move(inspected.Value());
        const TextCatalogInspection& inspection = inspection_;
        if (auto reported = ReportDiagnostics(culture, inspection); !reported) {
            return Result<bool>::Failure(reported.Error());
        }

        if (auto marked = Mark(inspection); !marked) {
            return Result<bool>::Failure(marked.Error());
        }

        // 원문은 언어와 무관하므로(같은 원문 파일) 단어 수는 첫 언어에서 한 번 센다.
        if (first) {
            if (auto counted = CountWords(inspection); !counted) {
                return Result<bool>::Failure(counted.Error());
            }
        } else if (words_.Size() != inspection.sources.Size()) {
            platform::Fatal("text-status read a different source text count for another culture");
        }

        if (auto built = BuildRows(inspection); !built) {
            return Result<bool>::Failure(built.Error());
        }

        if (csv_ && first) {
            if (auto printed = PrintCsvHeader(); !printed) {
                return Result<bool>::Failure(printed.Error());
            }
        }

        auto printed = csv_ ? PrintCsv(culture) : PrintTable(culture, first);
        if (!printed) {
            return Result<bool>::Failure(printed.Error());
        }

        return Result<bool>::Success(true);
    }

    // 읽기 진단을 낸다(앞 언어와 같은 것은 빼고 — 종료 코드는 바꾸지 않는다).
    Result<void> ReportDiagnostics(const CultureTag& culture,
                                   const TextCatalogInspection& inspection) noexcept {
        for (const TextCatalogDiagnostic& diagnostic : inspection.diagnostics) {
            auto shown = tool_.FirstDiagnostic(diagnostic);
            if (!shown) {
                return Result<void>::Failure(shown.Error());
            }

            if (!shown.Value()) {
                continue;
            }

            if (auto printed = tool_.PrintDiagnostic(
                    diagnostic.severity == TextCatalogSeverity::Error, diagnostic.file.View(),
                    diagnostic.line, diagnostic.column, diagnostic.message.View());
                !printed) {
                return printed;
            }
        }

        if (inspection.omittedDiagnostics == 0) {
            return Result<void>::Success();
        }

        return tool_.Print(CommandletStream::Error,
                           "text-status {}: {} more translation file diagnostics are not shown\n",
                           culture.View(), inspection.omittedDiagnostics);
    }

    // 원문마다 그 키의 언어 항목 표지를 모은다.
    Result<void> Mark(const TextCatalogInspection& inspection) noexcept {
        marks_.Clear();
        if (auto resized = marks_.TryResize(inspection.sources.Size()); !resized) {
            return resized;
        }

        for (uint8& marks : marks_) {
            marks = 0;
        }

        for (const TextEntryInspection& entry : inspection.entries) {
            if (entry.source != IndexNone) {
                marks_[entry.source] =
                    static_cast<uint8>(marks_[entry.source] | StatusEntryMarks(entry));
            }
        }

        return Result<void>::Success();
    }

    // 원문마다 단어 수를 센다. 태그를 벗긴 서식이 깨진 원문은 0 단어이고 경고한다.
    Result<void> CountWords(const TextCatalogInspection& inspection) noexcept {
        words_.Clear();
        if (auto reserved = words_.TryReserve(inspection.sources.Size()); !reserved) {
            return reserved;
        }

        for (const TextSourceInspection& source : inspection.sources) {
            auto collected = CollectSourceLiterals(source.source, markup_, literals_);
            if (collected) {
                (void)words_.TryPushBack(CountSourceWords(literals_.View()));
                continue;
            }

            if (collected.Error() != ErrorCode::InvalidArgument) {
                return collected;
            }

            (void)words_.TryPushBack(0);

            StringBuilder<StatusLineBytes> message(tool_.TextMemory());
            if (auto formatted = message.TryAppendFormat(
                    "the words of text '{}' cannot be counted: its source text pattern does not "
                    "parse without the rich text tags",
                    source.key);
                !formatted) {
                return formatted;
            }

            if (auto printed = tool_.PrintDiagnostic(false, inspection.files[source.file].View(),
                                                     source.line, source.column, message.View());
                !printed) {
                return printed;
            }
        }

        return Result<void>::Success();
    }

    // 영역 줄(영역 byte 순)과 끝의 합계 줄을 만든다.
    Result<void> BuildRows(const TextCatalogInspection& inspection) noexcept {
        rows_.Clear();
        StatusRow total;
        total.area = StatusTotalArea;
        for (usize index = 0; index < inspection.sources.Size(); ++index) {
            const StringView area = StatusArea(inspection.sources[index].key);
            const usize position = algo::LowerBound(
                rows_.View(), area, [](const StatusRow& row, StringView wanted) noexcept {
                    return StringView::CompareBytes(row.area, wanted) < 0;
                });
            if (position == rows_.Size() || rows_[position].area != area) {
                StatusRow row;
                row.area = area;
                if (auto inserted = rows_.TryInsert(row, position); !inserted) {
                    return inserted;
                }
            }

            const StatusClass kind = StatusClassify(marks_[index]);
            const usize words = words_[index];
            const bool done = kind == StatusClass::Translated || kind == StatusClass::Reviewed;
            StatusRow* const counted[] = {&rows_[position], &total};
            for (StatusRow* row : counted) {
                ++row->values[StatusTotalColumn];
                ++row->values[StatusFirstClassColumn + static_cast<usize>(kind)];
                row->values[StatusWordsColumn] += words;
                row->values[StatusTodoColumn] += done ? 0 : words;
            }
        }

        return rows_.TryPushBack(total);
    }

    Result<void> PrintCsvHeader() noexcept {
        return tool_.Print(CommandletStream::Output, "{}", StatusCsvHeader);
    }

    Result<void> PrintCsv(const CultureTag& culture) noexcept {
        for (const StatusRow& row : rows_) {
            StringBuilder<StatusLineBytes> line(tool_.TextMemory());
            line.Append(culture.View()).Append(StatusCsvSeparator).Append(row.area);
            for (const usize value : row.values) {
                line.Append(StatusCsvSeparator).AppendFormat("{}", value);
            }

            line.Append(StatusLineEnd);
            if (auto built = line.Status(); !built) {
                return built;
            }

            if (auto printed = tool_.Print(CommandletStream::Output, "{}", line.View()); !printed) {
                return printed;
            }
        }

        return Result<void>::Success();
    }

    // 언어 표 하나다: `text-status <언어>` 줄, 머리, 영역 줄, 합계 줄(앞 언어가 있으면 빈 줄 뒤).
    Result<void> PrintTable(const CultureTag& culture, bool first) noexcept {
        usize areaWidth = StatusAreaHeader.ByteCount();
        usize widths[StatusNumberColumnCount] = {};
        for (usize column = 0; column < StatusNumberColumnCount; ++column) {
            widths[column] = StatusNumberColumns[column].ByteCount();
        }

        for (const StatusRow& row : rows_) {
            areaWidth = row.area.ByteCount() > areaWidth ? row.area.ByteCount() : areaWidth;
            for (usize column = 0; column < StatusNumberColumnCount; ++column) {
                const usize digits = StatusDigits(row.values[column]);
                widths[column] = digits > widths[column] ? digits : widths[column];
            }
        }

        StringBuilder<StatusLineBytes> line(tool_.TextMemory());
        line.Append(first ? StringView() : StatusLineEnd)
            .Append(StatusName)
            .Append(StatusPadding)
            .Append(culture.View())
            .Append(StatusLineEnd)
            .Append(StatusAreaHeader);
        StatusPad(line, areaWidth - StatusAreaHeader.ByteCount());
        for (usize column = 0; column < StatusNumberColumnCount; ++column) {
            line.Append(StatusColumnGap);
            StatusPad(line, widths[column] - StatusNumberColumns[column].ByteCount());
            line.Append(StatusNumberColumns[column]);
        }

        line.Append(StatusLineEnd);
        for (const StatusRow& row : rows_) {
            line.Append(row.area);
            StatusPad(line, areaWidth - row.area.ByteCount());
            for (usize column = 0; column < StatusNumberColumnCount; ++column) {
                line.Append(StatusColumnGap);
                StatusPad(line, widths[column] - StatusDigits(row.values[column]));
                line.AppendFormat("{}", row.values[column]);
            }

            line.Append(StatusLineEnd);
        }

        if (auto built = line.Status(); !built) {
            return built;
        }

        return tool_.Print(CommandletStream::Output, "{}", line.View());
    }

    TextToolCommand tool_;
    Array<CultureTag> cultures_;
    bool cultureGiven_ = false;
    bool csv_ = false;
    // 원문마다(검사 결과 sources 색인) 지금 언어의 표지와 단어 수(첫 언어에서 한 번 센다)다.
    Array<uint8> marks_;
    Array<usize> words_;
    // 지금 언어의 검사 결과다(다음 언어가 바꾼다).
    TextCatalogInspection inspection_;
    // 지금 언어의 영역 줄과 끝의 합계 줄이다(영역은 inspection_의 키를 가리킨다 — inspection_과
    // 함께 다음 언어가 바꾼다).
    Array<StatusRow> rows_;
    Array<char32_t> literals_;
    RichTextMarkup markup_;
};

} // namespace

Result<int32> RunTextStatusCommand(void* context, Span<const StringView> args,
                                   CommandletOutput& output) noexcept {
    (void)context;
    if (output.write == nullptr) {
        return Result<int32>::Failure(ErrorCode::InvalidArgument);
    }

    TextStatusCommandRun run(output);
    return run.Run(args);
}

} // namespace rocks

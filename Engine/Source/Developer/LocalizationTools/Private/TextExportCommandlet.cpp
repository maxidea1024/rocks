#include <LocalizationTools/TextExportCommandlet.h>

#include "TextCsvFormat.h"
#include "TextExportRecord.h"
#include "TextFileWriting.h"
#include "TextPoFormat.h"
#include "TextSourceStates.h"
#include "TextToolCommand.h"
#include "TextWaivers.h"
#include "TextXliffFormat.h"

#include <Core/Algorithms.h>
#include <Core/FileRead.h>
#include <Core/Text/Json.h>
#include <Core/Text/String.h>
#include <Core/Text/StringBuilder.h>
#include <Core/Text/Xml.h>
#include <Localization/CodeTextId.h>
#include <Platform/Fatal.h>
#include <TextCatalog/CatalogFiles.h>
#include <TextCatalog/CatalogInspection.h>

namespace rocks {

static_assert(TextExportCommandSuccess == TextToolExitSuccess &&
                  TextExportCommandFailed == TextToolExitFailed &&
                  TextExportCommandUsage == TextToolExitUsage,
              "text-export uses the shared text tool exit codes");

namespace {

constexpr StringView ExportName = "text-export";
constexpr StringView ExportUsageText =
    "usage: text-export --culture=<tag> --out=<file> [--format=po|xliff|csv] "
    "[--only=<state>,...] [--scope=code|metadata|assets] [--date=YYYY-MM-DD] "
    "[--root=<repository folder>] [--project=<project folder>]\n";
constexpr StringView ExportCultureOption = "--culture=";
constexpr StringView ExportOutOption = "--out=";
constexpr StringView ExportFormatOption = "--format=";
constexpr StringView ExportOnlyOption = "--only=";
constexpr StringView ExportScopeOption = "--scope=";
constexpr StringView ExportDateOption = "--date=";
constexpr StringView ExportFormatPo = "po";
constexpr StringView ExportFormatXliff = "xliff";
constexpr StringView ExportFormatCsv = "csv";
constexpr StringView ExportScopeCode = "code";
constexpr StringView ExportScopeMetadata = "metadata";
constexpr StringView ExportScopeAssets = "assets";
// 에셋 원문 메모 두 줄의 머리다(7.7절 "LZ5c3b2 구현 규칙" — 원문 파일의 asset·field).
constexpr StringView ExportAssetLabel = "asset: ";
constexpr StringView ExportFieldLabel = "field: ";
// --only의 묶음 이름이다(translated·reviewed를 뺀 다섯).
constexpr StringView ExportTodoName = "todo";
constexpr char ExportListSeparator = ',';
constexpr char ExportPathSeparator = '/';
constexpr char ExportWindowsSeparator = '\\';
constexpr StringView ExportPathSeparatorText = "/";
constexpr StringView ExportWindowsSeparatorText = "\\";
constexpr char ExportDateSeparator = '-';
constexpr StringView ExportCurrentFolder = "./";

// PO 쓰기다.
constexpr StringView ExportPoHeader = "msgid \"\"\n"
                                      "msgstr \"\"\n"
                                      "\"Project-Id-Version: Rocks\\n\"\n"
                                      "\"Language: {}\\n\"\n"
                                      "\"MIME-Version: 1.0\\n\"\n"
                                      "\"Content-Type: text/plain; charset=UTF-8\\n\"\n"
                                      "\"Content-Transfer-Encoding: 8bit\\n\"\n"
                                      "\"X-Generator: Rocks text-export\\n\"\n"
                                      "\"{}: {}\\n\"\n";
constexpr char ExportPoLanguageSeparator = '_';
constexpr StringView ExportPoReference = "#: ";
constexpr StringView ExportPoFuzzy = "#, fuzzy\n";
constexpr StringView ExportPoPrevious = "#| ";
constexpr StringView ExportPoNumber = "number";
constexpr StringView ExportPoText = "text";
constexpr StringView ExportPoError = "error";
constexpr StringView ExportPoWarning = "warning";
// 인자 줄(`#. arg <이름>: number|text`)과 한도 줄이다.
constexpr StringView ExportPoArgument = "arg ";
constexpr StringView ExportPoMaxChars = "MaxChars: ";
constexpr StringView ExportPoLabelEnd = ": ";
constexpr StringView ExportPoLineEnd = "\n";
constexpr StringView ExportPoLineSeparator = ":";
constexpr StringView ExportPoSpaceText = " ";
// gettext가 `#:` 참조를 공백 문자에서 나누므로 공백 문자가 있는 경로는 추출 주석으로 쓴다.
constexpr StringView ExportPoUsedComment = "used: ";
constexpr StringView ExportPoWhitespace = " \t\n\v\f\r";

// XLIFF 쓰기다(7.7절 "XLIFF 쓰기" — 들여쓰기는 깊이마다 공백 둘).
constexpr StringView ExportXliffDeclaration = "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n";
constexpr StringView ExportXliffIndent = "  ";
constexpr StringView ExportXliffOpen = "<";
constexpr StringView ExportXliffCloseOpen = "</";
constexpr StringView ExportXliffTagEnd = ">";
constexpr StringView ExportXliffEmptyEnd = "/>";
constexpr StringView ExportXliffAttributeStart = "=\"";
constexpr StringView ExportXliffAttributeEnd = "\"";
constexpr StringView ExportXliffSpace = " ";
constexpr StringView ExportXliffPrefixEnd = ":";
constexpr StringView ExportXliffLineEnd = "\n";
constexpr StringView ExportXliffNamespaceAttribute = "xmlns";
constexpr StringView ExportXliffXmlPrefix = "xml";
// 요소 깊이다(xliff → file → header·body → tool·trans-unit → trans-unit의 자식).
constexpr usize ExportXliffRootDepth = 0;
constexpr usize ExportXliffFileDepth = 1;
constexpr usize ExportXliffSectionDepth = 2;
constexpr usize ExportXliffUnitDepth = 3;
constexpr usize ExportXliffChildDepth = 4;

// 쓰인 자리를 적는 최대 수다.
constexpr usize ExportMaxReferences = 5;

// 조립 버퍼의 처음 크기다(넘치면 allocator로 자란다).
constexpr usize ExportLineBytes = 256;
constexpr usize ExportFileBytes = 16384;

// 쓰인 자리 하나다(key·path는 모은 코드 문구를 가리킨다).
struct ExportReference {
    StringView key;
    StringView path;
    uint32 line = 0;
};

bool ExportReferenceLess(const ExportReference& left, const ExportReference& right) noexcept {
    if (const int order = StringView::CompareBytes(left.key, right.key); order != 0) {
        return order < 0;
    }

    if (const int order = StringView::CompareBytes(left.path, right.path); order != 0) {
        return order < 0;
    }

    return left.line < right.line;
}

bool ExportIsTodo(TextSourceState state) noexcept {
    return state != TextSourceState::Translated && state != TextSourceState::Reviewed;
}

// 번역자가 검토해야 하는 상태다(PO `#, fuzzy` — 번역문이 있을 때).
bool ExportIsFuzzy(TextSourceState state) noexcept {
    return state == TextSourceState::NeedsReview || state == TextSourceState::Stale ||
           state == TextSourceState::Unaccepted || state == TextSourceState::Rejected;
}

bool ExportHasWhitespace(StringView path) noexcept {
    for (usize index = 0; index < path.ByteCount(); ++index) {
        for (usize space = 0; space < ExportPoWhitespace.ByteCount(); ++space) {
            if (path.Data()[index] == ExportPoWhitespace.Data()[space]) {
                return true;
            }
        }
    }

    return false;
}

// 번역문이 있는 항목의 `<target state>`다(PO `#, fuzzy`와 같은 조건이면 needs-review-translation).
// 번역문이 있는데 상태가 new면 계약 위반(Fatal)이다.
StringView ExportXliffTargetState(TextSourceState state) noexcept {
    if (state == TextSourceState::Translated) {
        return TextXliffTranslatedState;
    }

    if (state == TextSourceState::Reviewed) {
        return TextXliffFinalState;
    }

    if (ExportIsFuzzy(state)) {
        return TextXliffNeedsReviewState;
    }

    platform::Fatal("A text-export text has a translation and the state new");
}

// 내보내는 형식이다.
enum class ExportFormat : uint8 {
    Po,
    Xliff,
    Csv
};

// 번역자에게 보일 메모다. 메타데이터에는 메모가 없고 문맥(사람이 읽는 경로)이 그 자리에 간다
// (7.7절 "LZ5a2c2 구현 규칙"). 에셋 원문은 메모가 없고 asset·field 두 줄이 따로 간다
// (AppendExportAssetNote).
StringView ExportNoteOf(const TextSourceInspection& source) noexcept {
    return source.scope == TextCatalogScope::Metadata ? source.context : source.note;
}

// 에셋 원문의 메모 두 줄(`asset: <asset>`·`field: <field>`)을 lineBreak로 이어 out 뒤에 붙인다
// (out이 비어 있지 않으면 lineBreak를 먼저 — CSV `note` 열과 XLIFF 메모가 쓴다). 에셋이 아니면
// 아무것도 붙이지 않는다.
void AppendExportAssetNote(StringBuilderBase& out, const TextSourceInspection& source,
                           StringView lineBreak) noexcept {
    if (source.scope != TextCatalogScope::Assets) {
        return;
    }

    if (!out.IsEmpty()) {
        out.Append(lineBreak);
    }

    out.Append(ExportAssetLabel)
        .Append(source.asset)
        .Append(lineBreak)
        .Append(ExportFieldLabel)
        .Append(source.field);
}

// 내보내기 차례의 범위 순위다(코드 → 메타데이터 → 에셋).
uint8 ExportScopeRank(TextCatalogScope scope) noexcept {
    switch (scope) {
    case TextCatalogScope::Code:
        return 0;
    case TextCatalogScope::Metadata:
        return 1;
    case TextCatalogScope::Assets:
        break;
    }

    return 2;
}

// XLIFF 조립이다. 글자와 속성 값은 Core XML 이스케이프로 쓰고, XML이 담을 수 없는 글자를 만나면
// 그 값을 빼고 표시한다(Unholdable — 부른 쪽이 오류 줄을 내고 아무것도 쓰지 않는다). 할당 실패는
// out의 상태에 남는다.
class ExportXliffWriter {
public:
    explicit ExportXliffWriter(StringBuilderBase& out) noexcept : out_(out) {
    }

    // depth만큼 들여쓴 시작 태그 머리(`<name`)다.
    void Begin(usize depth, StringView name) noexcept {
        Indent(depth);
        Open(name);
    }

    // 들여쓰지 않은 시작 태그 머리다(한 줄에 이어 쓰는 요소).
    void Open(StringView name) noexcept {
        out_.Append(ExportXliffOpen).Append(name);
    }

    // 속성 하나(` prefix:name="value"` — prefix가 비면 접두 없음)다.
    void Attribute(StringView prefix, StringView name, StringView value) noexcept {
        out_.Append(ExportXliffSpace);
        if (!prefix.IsEmpty()) {
            out_.Append(prefix).Append(ExportXliffPrefixEnd);
        }

        out_.Append(name).Append(ExportXliffAttributeStart);
        Hold(AppendXmlAttribute(out_, value));
        out_.Append(ExportXliffAttributeEnd);
    }

    // 값이 수인 접두 없는 속성이다.
    void NumberAttribute(StringView name, uint64 value) noexcept {
        out_.Append(ExportXliffSpace)
            .Append(name)
            .Append(ExportXliffAttributeStart)
            .AppendFormat("{}", value)
            .Append(ExportXliffAttributeEnd);
    }

    // 시작 태그 끝(`>`)이다. lineEnd면 줄을 바꾼다(자식이 다음 줄부터).
    void EndBegin(bool lineEnd) noexcept {
        out_.Append(ExportXliffTagEnd);
        if (lineEnd) {
            out_.Append(ExportXliffLineEnd);
        }
    }

    // 빈 요소 끝(`/>`과 줄 끝)이다.
    void EndEmpty() noexcept {
        out_.Append(ExportXliffEmptyEnd).Append(ExportXliffLineEnd);
    }

    // 요소 글자다(Core XML 이스케이프).
    void Text(StringView value) noexcept {
        Hold(AppendXmlText(out_, value));
    }

    // 요소 글자인 수다(십진).
    void Number(uint64 value) noexcept {
        out_.AppendFormat("{}", value);
    }

    // 들여쓰지 않은 끝 태그(`</name>`)다.
    void Close(StringView name) noexcept {
        out_.Append(ExportXliffCloseOpen).Append(name).Append(ExportXliffTagEnd);
    }

    // depth만큼 들여쓴 끝 태그와 줄 끝이다.
    void End(usize depth, StringView name) noexcept {
        Indent(depth);
        Close(name);
        LineEnd();
    }

    // 한 줄 글자 요소(`<name [attribute="value"]>text</name>`)다. attribute가 비면 속성이 없다.
    void TextElement(usize depth, StringView name, StringView attribute, StringView value,
                     StringView text) noexcept {
        Begin(depth, name);
        if (!attribute.IsEmpty()) {
            Attribute(StringView(), attribute, value);
        }

        EndBegin(false);
        Text(text);
        Close(name);
        LineEnd();
    }

    // 줄 끝(LF)이다.
    void LineEnd() noexcept {
        out_.Append(ExportXliffLineEnd);
    }

    // 마지막 ClearUnholdable 뒤로 XML이 담을 수 없는 글자를 만났다.
    bool Unholdable() const noexcept {
        return unholdable_;
    }

    // 다음 항목을 보기 전에 표시를 지운다.
    void ClearUnholdable() noexcept {
        unholdable_ = false;
    }

private:
    void Indent(usize depth) noexcept {
        for (usize level = 0; level < depth; ++level) {
            out_.Append(ExportXliffIndent);
        }
    }

    // Core XML 이스케이프의 실패는 InvalidArgument(담을 수 없는 글자)뿐이다. 다른 오류는 계약
    // 위반(Fatal)이다(담을 수 없는 글자로 잘못 알리지 않게).
    void Hold(const Result<void>& appended) noexcept {
        if (appended) {
            return;
        }

        if (appended.Error() != ErrorCode::InvalidArgument) {
            platform::Fatal("Core XML escaping failed with an error other than InvalidArgument");
        }

        unholdable_ = true;
    }

    StringBuilderBase& out_;
    bool unholdable_ = false;
};

// 명령 한 번의 실행이다.
class TextExportCommandRun {
public:
    explicit TextExportCommandRun(CommandletOutput& output) noexcept
        : tool_(ExportName, ExportUsageText, output), out_(tool_.TextMemory()),
          date_(tool_.TextMemory()), id_(tool_.TextMemory()), states_(tool_.TextMemory()),
          textEntries_(tool_.TextMemory()), references_(tool_.TextMemory()),
          exported_(tool_.TextMemory()) {
    }

    Result<int32> Run(Span<const StringView> args) noexcept {
        auto parsed = ParseArguments(args);
        if (!parsed || parsed.Value() != TextExportCommandSuccess) {
            return parsed;
        }

        if (auto collected = tool_.Collect(false); !collected) {
            return tool_.Failed(collected.Error());
        }

        // 메모·쓰인 자리가 빠진 파일을 주지 않는다(오류 줄은 이미 냈다).
        if (tool_.ScanErrors() != 0) {
            return tool_.Finish(CommandletStream::Error,
                                "text-export: {} errors in code texts or module descriptors; "
                                "nothing was exported\n",
                                tool_.ScanErrors());
        }

        auto exported = Export();
        if (!exported) {
            return tool_.Failed(exported.Error());
        }

        return exported;
    }

private:
    // 인자를 읽는다. 사용법 오류면 TextExportCommandUsage다.
    Result<int32> ParseArguments(Span<const StringView> args) noexcept {
        bool cultureGiven = false;
        bool formatGiven = false;
        bool onlyGiven = false;
        bool dateGiven = false;
        bool scopeGiven = false;
        for (const StringView arg : args) {
            bool taken = false;
            auto root = tool_.TakeRootOption(arg, taken);
            if (!root || root.Value() != TextExportCommandSuccess) {
                return root;
            }

            if (taken) {
                continue;
            }

            const StringView options[] = {ExportCultureOption, ExportOutOption,
                                          ExportFormatOption,  ExportOnlyOption,
                                          ExportScopeOption,   ExportDateOption};
            bool* const given[] = {&cultureGiven, &outGiven_,  &formatGiven,
                                   &onlyGiven,    &scopeGiven, &dateGiven};
            usize option = 0;
            while (option < sizeof(options) / sizeof(options[0]) &&
                   !arg.StartsWith(options[option], StringComparison::CaseSensitive)) {
                ++option;
            }

            if (option == sizeof(options) / sizeof(options[0])) {
                return tool_.Usage("unknown argument");
            }

            const StringView value = arg.SliceBytes(options[option].ByteCount(),
                                                    arg.ByteCount() - options[option].ByteCount());
            if (*given[option]) {
                return tool_.Usage("an option is given twice");
            }

            if (value.IsEmpty()) {
                return tool_.Usage("an option has an empty value");
            }

            *given[option] = true;
            auto read = ReadOption(options[option], value);
            if (!read || read.Value() != TextExportCommandSuccess) {
                return read;
            }
        }

        if (!cultureGiven) {
            return tool_.Usage("--culture is required");
        }

        if (!outGiven_) {
            return tool_.Usage("--out is required");
        }

        if (!onlyGiven) {
            for (bool& wanted : wanted_) {
                wanted = true;
            }
        }

        auto resolved = tool_.ResolveRoots();
        if (!resolved || resolved.Value() != TextExportCommandSuccess) {
            return resolved;
        }

        return tool_.ResolveDate(date_);
    }

    Result<int32> ReadOption(StringView option, StringView value) noexcept {
        if (option == ExportCultureOption) {
            auto tag = CultureTag::Parse(value);
            if (!tag) {
                return tool_.Usage("--culture has an invalid culture tag");
            }

            if (auto checked = tool_.CheckTranslationCulture("--culture", tag.Value());
                !checked || checked.Value() != TextToolExitSuccess) {
                return checked;
            }

            culture_ = Move(tag.Value());
        } else if (option == ExportOutOption) {
            if (auto assigned = AssignOut(value); !assigned) {
                return tool_.Failed(assigned.Error());
            }
        } else if (option == ExportFormatOption) {
            if (value == ExportFormatPo) {
                format_ = ExportFormat::Po;
            } else if (value == ExportFormatXliff) {
                format_ = ExportFormat::Xliff;
            } else if (value == ExportFormatCsv) {
                format_ = ExportFormat::Csv;
            } else {
                return tool_.Usage("--format must be po, xliff or csv");
            }
        } else if (option == ExportOnlyOption) {
            return ReadOnly(value);
        } else if (option == ExportScopeOption) {
            scopeGiven_ = true;
            if (value == ExportScopeCode) {
                scope_ = TextCatalogScope::Code;
            } else if (value == ExportScopeMetadata) {
                scope_ = TextCatalogScope::Metadata;
            } else if (value == ExportScopeAssets) {
                scope_ = TextCatalogScope::Assets;
            } else {
                return tool_.Usage("--scope must be code, metadata or assets");
            }
        } else if (auto assigned = date_.TryAssign(value); !assigned) {
            return tool_.Failed(assigned.Error());
        }

        return Result<int32>::Success(TextExportCommandSuccess);
    }

    // --out을 `/` 경로로 둔다(`\`는 `/`로, 폴더가 없으면 `./`를 앞에).
    Result<void> AssignOut(StringView value) noexcept {
        bool hasFolder = false;
        for (usize index = 0; index < value.ByteCount(); ++index) {
            const char c = value.Data()[index];
            hasFolder = hasFolder || c == ExportPathSeparator || c == ExportWindowsSeparator;
        }

        if (!hasFolder) {
            if (auto appended = out_.TryAppend(ExportCurrentFolder); !appended) {
                return appended;
            }
        }

        if (auto appended = out_.TryAppend(value); !appended) {
            return appended;
        }

        auto replaced = out_.TryReplace(ExportWindowsSeparatorText, ExportPathSeparatorText,
                                        StringComparison::CaseSensitive);
        if (!replaced) {
            return Result<void>::Failure(replaced.Error());
        }

        return Result<void>::Success();
    }

    // --only 목록이다(상태 이름과 todo, 쉼표로 나눔).
    Result<int32> ReadOnly(StringView value) noexcept {
        usize start = 0;
        while (start <= value.ByteCount()) {
            usize end = start;
            while (end < value.ByteCount() && value.Data()[end] != ExportListSeparator) {
                ++end;
            }

            const StringView name = value.SliceBytes(start, end - start);
            if (name == ExportTodoName) {
                for (usize index = 0; index < TextSourceStateCount; ++index) {
                    if (ExportIsTodo(static_cast<TextSourceState>(index))) {
                        if (auto added = AddOnly(static_cast<TextSourceState>(index));
                            !added || added.Value() != TextExportCommandSuccess) {
                            return added;
                        }
                    }
                }
            } else {
                TextSourceState state = TextSourceState::Translated;
                if (!TryParseTextSourceState(name, state)) {
                    return tool_.Usage("--only names an unknown state");
                }

                if (auto added = AddOnly(state);
                    !added || added.Value() != TextExportCommandSuccess) {
                    return added;
                }
            }

            start = end + 1;
        }

        return Result<int32>::Success(TextExportCommandSuccess);
    }

    Result<int32> AddOnly(TextSourceState state) noexcept {
        bool& wanted = wanted_[static_cast<usize>(state)];
        if (wanted) {
            return tool_.Usage("--only names a state twice");
        }

        wanted = true;
        return Result<int32>::Success(TextExportCommandSuccess);
    }

    // 쓰기 전에 볼 것이다: 언어 폴더가 있는 기록 루트(프로젝트 → 엔진 → 플러그인 차례)와 --out
    // 폴더. 없으면 오류 줄을 내고 거짓이다(아무것도 쓰지 않는다 — 내보내기가 언어를 더하지 않는다).
    Result<bool> FindTargets() noexcept {
        // 프로젝트 루트는 플러그인 이름이 빈 마지막 루트다(0이면 프로젝트가 없다 — 엔진).
        const Span<const String> plugins = tool_.PluginNames();
        usize project = 0;
        for (usize index = 0; index < plugins.Size(); ++index) {
            project = plugins[index].View().IsEmpty() ? index : project;
        }

        // 차례: step 0은 프로젝트(없으면 엔진), 1은 엔진, 2부터는 루트 1, 2, … 이다(본 루트는
        // 건너뛴다).
        recordRoot_ = IndexNone;
        for (usize step = 0; step <= plugins.Size() && recordRoot_ == IndexNone; ++step) {
            const usize index = step == 0 ? project : step - 1;
            if (index >= plugins.Size() || (step > 0 && index == project)) {
                continue;
            }

            StringBuilder<ExportLineBytes> folder(tool_.TextMemory());
            folder.Append(tool_.Roots()[index].localizationFolder.View())
                .Append(ExportPathSeparatorText)
                .Append(culture_.View());
            if (auto built = folder.Status(); !built) {
                return Result<bool>::Failure(built.Error());
            }

            auto exists = tool_.FolderExists(folder.View());
            if (!exists) {
                return Result<bool>::Failure(exists.Error());
            }

            recordRoot_ = exists.Value() ? index : IndexNone;
        }

        if (recordRoot_ == IndexNone) {
            auto printed = tool_.Print(CommandletStream::Error,
                                       "text-export: error: no root has the culture folder {}; "
                                       "create Content/Localization/{} in the project or the "
                                       "engine first\n",
                                       culture_.View(), culture_.View());
            if (!printed) {
                return Result<bool>::Failure(printed.Error());
            }

            return Result<bool>::Success(false);
        }

        usize slash = out_.View().ByteCount();
        while (out_.View().Data()[slash - 1] != ExportPathSeparator) {
            --slash;
        }

        const StringView outFolder = out_.View().SliceBytes(0, slash - 1);
        auto outExists =
            outFolder.IsEmpty() ? Result<bool>::Success(true) : tool_.FolderExists(outFolder);
        if (!outExists) {
            return Result<bool>::Failure(outExists.Error());
        }

        if (!outExists.Value()) {
            auto printed = tool_.Print(CommandletStream::Error,
                                       "text-export: error: the folder of --out does not exist: "
                                       "{}\n",
                                       outFolder);
            if (!printed) {
                return Result<bool>::Failure(printed.Error());
            }

            return Result<bool>::Success(false);
        }

        return Result<bool>::Success(true);
    }

    // 읽고, 고르고, 기록과 파일을 쓴다.
    Result<int32> Export() noexcept {
        auto found = FindTargets();
        if (!found) {
            return Result<int32>::Failure(found.Error());
        }

        if (!found.Value()) {
            return Result<int32>::Success(TextExportCommandFailed);
        }

        Array<StringView> folders(tool_.TextMemory());
        if (auto listed = tool_.LocalizationFolders(folders); !listed) {
            return Result<int32>::Failure(listed.Error());
        }

        auto inspected = InspectCultureFiles(
            tool_.Files(), Span<const StringView>(folders.Data(), folders.Size()), culture_);
        if (!inspected) {
            if (inspected.Error() != ErrorCode::AlreadyExists) {
                return Result<int32>::Failure(inspected.Error());
            }

            return tool_.Finish(CommandletStream::Error,
                                "text-export: error: the source language files could not be "
                                "merged; run text-check to see the conflicting texts\n");
        }

        inspection_ = Move(inspected.Value());
        if (auto reported = ReportDiagnostics(); !reported) {
            return Result<int32>::Failure(reported.Error());
        }

        if (auto classified = ClassifyTextSources(inspection_, states_, textEntries_);
            !classified) {
            return Result<int32>::Failure(classified.Error());
        }

        if (auto gathered = GatherReferences(); !gathered) {
            return Result<int32>::Failure(gathered.Error());
        }

        for (usize index = 0; index < states_.Size(); ++index) {
            const bool inScope = !scopeGiven_ || inspection_.sources[index].scope == scope_;
            if (inScope && wanted_[static_cast<usize>(states_[index])]) {
                if (auto pushed = exported_.TryPushBack(index); !pushed) {
                    return Result<int32>::Failure(pushed.Error());
                }
            }
        }

        // 코드 문구(키 순) 다음 메타데이터(모듈 순, 모듈 안은 키 순 — TextId는 무작위라 키
        // 순만으로는 모듈이 섞인다), 그다음 에셋(폴더 순, 폴더 안은 키 순). 기록의 texts도 이
        // 차례다.
        algo::Sort(exported_.View(), [this](usize left, usize right) noexcept {
            const TextSourceInspection& first = inspection_.sources[left];
            const TextSourceInspection& second = inspection_.sources[right];
            if (first.scope != second.scope) {
                return ExportScopeRank(first.scope) < ExportScopeRank(second.scope);
            }

            if (first.scope != TextCatalogScope::Code) {
                const int module =
                    StringView::CompareBytes(TextFileStem(inspection_.files[first.file].View()),
                                             TextFileStem(inspection_.files[second.file].View()));
                if (module != 0) {
                    return module < 0;
                }
            }

            return StringView::CompareBytes(first.key, second.key) < 0;
        });

        // 기록과 내보낼 파일을 모두 만든 뒤에 쓴다(만들다 멈추면 아무것도 쓰지 않는다).
        StringBuilder<ExportFileBytes> record(tool_.TextMemory());
        if (auto prepared = PrepareRecord(record); !prepared) {
            return Result<int32>::Failure(prepared.Error());
        }

        StringBuilder<ExportFileBytes> file(tool_.TextMemory());
        auto built = BuildFile(file);
        if (!built) {
            return Result<int32>::Failure(built.Error());
        }

        if (!built.Value()) {
            return Result<int32>::Success(TextExportCommandFailed);
        }

        auto recorded = StoreRecord(record.View());
        if (!recorded) {
            return Result<int32>::Failure(recorded.Error());
        }

        if (!recorded.Value()) {
            return Result<int32>::Success(TextExportCommandFailed);
        }

        if (auto written = tool_.WriteFile(out_.View(), file.View(), false); !written) {
            return Result<int32>::Failure(written.Error());
        }

        if (auto printed = tool_.Print(CommandletStream::Output,
                                       "text-export {}: {} texts to {} (export {})\n",
                                       culture_.View(), exported_.Size(), out_.View(), id_.View());
            !printed) {
            return Result<int32>::Failure(printed.Error());
        }

        return Result<int32>::Success(TextExportCommandSuccess);
    }

    // 읽기 진단을 낸다(종료 코드는 바꾸지 않는다 — text-check 몫).
    Result<void> ReportDiagnostics() noexcept {
        for (const TextCatalogDiagnostic& diagnostic : inspection_.diagnostics) {
            if (auto printed = tool_.PrintDiagnostic(
                    diagnostic.severity == TextCatalogSeverity::Error, diagnostic.file.View(),
                    diagnostic.line, diagnostic.column, diagnostic.message.View());
                !printed) {
                return printed;
            }
        }

        if (inspection_.omittedDiagnostics == 0) {
            return Result<void>::Success();
        }

        return tool_.Print(CommandletStream::Error,
                           "text-export {}: {} more translation file diagnostics are not shown\n",
                           culture_.View(), inspection_.omittedDiagnostics);
    }

    // 모은 코드 문구의 쓰인 자리를 (키, 경로, 행) 순으로 모으고 같은 자리를 지운다.
    Result<void> GatherReferences() noexcept {
        for (const TextSyncRoot& root : tool_.Roots()) {
            for (const TextSyncDomain& domain : root.domains) {
                for (const TextSyncText& text : domain.texts) {
                    if (auto pushed = references_.TryPushBack(
                            ExportReference{text.key.View(), text.file.View(), text.line});
                        !pushed) {
                        return pushed;
                    }
                }
            }
        }

        algo::Sort(references_.View(), ExportReferenceLess);
        usize kept = 0;
        for (usize index = 0; index < references_.Size(); ++index) {
            if (kept != 0 && !ExportReferenceLess(references_[kept - 1], references_[index])) {
                continue;
            }

            references_[kept] = references_[index];
            ++kept;
        }

        return references_.TryResize(kept);
    }

    // 기록 내용(id를 빼거나 넣어)을 쓴다.
    Result<void> BuildRecord(StringBuilderBase& out, bool withId) const noexcept {
        JsonWriterOptions options;
        JsonWriter writer(out, options);
        if (auto written = writer.BeginObject(); !written) {
            return written;
        }

        if (auto written = writer.Key(TextExportFormatField); !written) {
            return written;
        }

        if (auto written = writer.Int64(TextExportRecordFormat); !written) {
            return written;
        }

        if (auto written = writer.Key(TextExportCultureField); !written) {
            return written;
        }

        if (auto written = writer.String(culture_.View()); !written) {
            return written;
        }

        if (withId) {
            if (auto written = writer.Key(TextExportIdField); !written) {
                return written;
            }

            if (auto written = writer.String(id_.View()); !written) {
                return written;
            }
        }

        if (auto written = writer.Key(TextExportDateField); !written) {
            return written;
        }

        if (auto written = writer.String(date_.View()); !written) {
            return written;
        }

        if (auto written = writer.Key(TextExportTextsField); !written) {
            return written;
        }

        if (auto written = writer.BeginObject(); !written) {
            return written;
        }

        for (const usize index : exported_) {
            const TextSourceInspection& source = inspection_.sources[index];
            if (auto written = writer.Key(source.key); !written) {
                return written;
            }

            if (auto written = writer.BeginObject(); !written) {
                return written;
            }

            if (auto written = writer.Key(TextExportRevisionField); !written) {
                return written;
            }

            if (auto written = writer.String(
                    FormatTextWaiverRevision(CodeTextSourceRevision(source.source)).View());
                !written) {
                return written;
            }

            if (auto written = writer.Key(TextExportTranslationField); !written) {
                return written;
            }

            // 번역문이 없으면(new·필드 거부) 빈 값이다.
            const usize entry = textEntries_[index];
            const TextAcceptance hash = TextAcceptanceHash(
                entry == IndexNone ? StringView() : inspection_.entries[entry].text);
            if (auto written = writer.String(entry == IndexNone ? StringView() : hash.View());
                !written) {
                return written;
            }

            if (auto written = writer.EndObject(); !written) {
                return written;
            }
        }

        if (auto written = writer.EndObject(); !written) {
            return written;
        }

        if (auto written = writer.EndObject(); !written) {
            return written;
        }

        return writer.Finish();
    }

    // id(id를 뺀 기록 내용 — format·culture·date·texts — 의 해시)를 정하고 기록 내용을 record에
    // 만든다(쓰지 않는다 — StoreRecord).
    Result<void> PrepareRecord(StringBuilderBase& record) noexcept {
        StringBuilder<ExportFileBytes> body(tool_.TextMemory());
        if (auto built = BuildRecord(body, false); !built) {
            return built;
        }

        id_.Clear();
        for (usize index = 0; index < date_.View().ByteCount(); ++index) {
            const StringView digit = date_.View().SliceBytes(index, 1);
            if (digit.Data()[0] != ExportDateSeparator) {
                if (auto appended = id_.TryAppend(digit); !appended) {
                    return appended;
                }
            }
        }

        const char separator[] = {TextExportIdSeparator};
        if (auto appended = id_.TryAppend(StringView(separator, 1)); !appended) {
            return appended;
        }

        if (auto appended = id_.TryAppend(TextAcceptanceHash(body.View()).View()); !appended) {
            return appended;
        }

        return BuildRecord(record, true);
    }

    // PrepareRecord가 만든 기록을 기록 루트의 Exports 폴더에 쓴다. 같은 이름의 기록이 다른
    // 내용이면(해시 충돌) 오류 줄을 내고 거짓이다(덮어쓰지 않는다).
    Result<bool> StoreRecord(StringView record) noexcept {
        StringBuilder<ExportLineBytes> path(tool_.TextMemory());
        path.Append(tool_.Roots()[recordRoot_].localizationFolder.View())
            .Append(ExportPathSeparatorText)
            .Append(culture_.View())
            .Append(ExportPathSeparatorText)
            .Append(TextExportRecordFolder)
            .Append(ExportPathSeparatorText)
            .Append(id_.View())
            .Append(TextCatalogFileExtension);
        if (auto built = path.Status(); !built) {
            return Result<bool>::Failure(built.Error());
        }

        Array<uint8> existing(tool_.TextMemory());
        bool existed = false;
        if (auto read = ReadWholeFile(tool_.Files(), path.View(), TextExportRecordMaxBytes,
                                      existing, existed);
            !read) {
            return Result<bool>::Failure(tool_.FailedAt(path.View(), read.Error()).Error());
        }

        const StringView previous(reinterpret_cast<const char*>(existing.Data()), existing.Size());
        if (existed && previous != record) {
            auto printed = tool_.Print(CommandletStream::Error,
                                       "text-export: error: the export record {} already exists "
                                       "with other content (id collision); nothing was "
                                       "exported\n",
                                       tool_.Shown(path.View()));
            if (!printed) {
                return Result<bool>::Failure(printed.Error());
            }

            return Result<bool>::Success(false);
        }

        if (auto written = tool_.WriteFile(path.View(), record, true); !written) {
            return Result<bool>::Failure(written.Error());
        }

        return Result<bool>::Success(true);
    }

    // --format의 파일을 만든다. 만들 수 없으면(XLIFF가 담을 수 없는 글자) 오류 줄을 내고 거짓이다.
    Result<bool> BuildFile(StringBuilderBase& file) noexcept {
        if (format_ == ExportFormat::Xliff) {
            return BuildXliff(file);
        }

        if (auto built = format_ == ExportFormat::Csv ? BuildCsv(file) : BuildPo(file); !built) {
            return Result<bool>::Failure(built.Error());
        }

        return Result<bool>::Success(true);
    }

    Result<void> BuildPo(StringBuilderBase& po) noexcept {
        StringBuilder<ExportLineBytes> language(tool_.TextMemory());
        for (usize index = 0; index < culture_.View().ByteCount(); ++index) {
            const char c = culture_.View().Data()[index];
            const char kept[] = {c == ExportDateSeparator ? ExportPoLanguageSeparator : c};
            language.Append(StringView(kept, 1));
        }

        if (auto built = language.Status(); !built) {
            return built;
        }

        po.AppendFormat(ExportPoHeader, language.View(), TextPoExportIdField, id_.View());
        for (const usize index : exported_) {
            po.Append(ExportPoLineEnd);
            WriteUnit(po, index);
        }

        return po.Status();
    }

    // 항목 하나다(7.7절 "PO 쓰기"의 차례).
    void WriteUnit(StringBuilderBase& po, usize index) noexcept {
        const TextSourceInspection& source = inspection_.sources[index];
        const TextSourceState state = states_[index];
        const usize entryIndex = textEntries_[index];
        const TextEntryInspection* entry =
            entryIndex == IndexNone ? nullptr : &inspection_.entries[entryIndex];
        if (const StringView note = ExportNoteOf(source); !note.IsEmpty()) {
            AppendPoComment(po, StringView(), note);
        }

        if (source.scope == TextCatalogScope::Assets) {
            AppendPoComment(po, ExportAssetLabel, source.asset);
            AppendPoComment(po, ExportFieldLabel, source.field);
        }

        for (usize argument = 0; argument < source.argumentCount; ++argument) {
            const TextArgumentInspection& declared =
                inspection_.arguments[source.firstArgument + argument];
            po.Append(TextPoExtracted)
                .Append(ExportPoArgument)
                .Append(declared.name)
                .Append(ExportPoLabelEnd)
                .Append(declared.kind == TextArgumentKind::Number ? ExportPoNumber : ExportPoText)
                .Append(ExportPoLineEnd);
        }

        if (source.maxChars != 0) {
            po.Append(TextPoExtracted)
                .Append(ExportPoMaxChars)
                .AppendFormat("{}", source.maxChars)
                .Append(ExportPoLineEnd);
        }

        po.Append(TextPoExtracted)
            .Append(TextPoStateLabel)
            .Append(TextSourceStateName(state))
            .Append(ExportPoLineEnd);
        if (entry != nullptr) {
            for (usize at = entry->firstFinding; at < entry->firstFinding + entry->findingCount;
                 ++at) {
                const TextFindingInspection& finding = inspection_.findings[at];
                StringBuilder<ExportLineBytes> label(tool_.TextMemory());
                label
                    .Append(finding.severity == TextCatalogSeverity::Error ? ExportPoError
                                                                           : ExportPoWarning)
                    .Append(ExportPoLabelEnd);
                AppendPoComment(po, label.View(), finding.message.View());
            }
        }

        po.Append(TextPoExtracted).Append(TextPoBaseLabel);
        AppendBase(po, source, entry);
        po.Append(ExportPoLineEnd);
        WriteReferences(po, source.key);
        if (entry != nullptr && ExportIsFuzzy(state)) {
            po.Append(ExportPoFuzzy);
        }

        if (entry != nullptr && !entry->translatedFrom.IsEmpty() &&
            entry->translatedFrom != source.source) {
            AppendPoField(po, ExportPoPrevious, TextPoIdKeyword, entry->translatedFrom);
        }

        AppendPoField(po, StringView(), TextPoContextKeyword, source.key);
        AppendPoField(po, StringView(), TextPoIdKeyword, source.source);
        AppendPoField(po, StringView(), TextPoStringKeyword,
                      entry != nullptr ? entry->text : StringView());
    }

    // key의 쓰인 자리 구간(references_ 색인 [first, end) — 경로·행 순, 최대
    // ExportMaxReferences)이다.
    void FindReferences(StringView key, usize& first, usize& end) const noexcept {
        first = algo::LowerBound(references_.View(), key,
                                 [](const ExportReference& reference, StringView wanted) noexcept {
                                     return StringView::CompareBytes(reference.key, wanted) < 0;
                                 });
        end = first;
        while (end < references_.Size() && references_[end].key == key &&
               end - first < ExportMaxReferences) {
            ++end;
        }
    }

    // 쓰인 자리(경로·행 순, 최대 ExportMaxReferences)다.
    void WriteReferences(StringBuilderBase& po, StringView key) const noexcept {
        usize first = 0;
        usize end = 0;
        FindReferences(key, first, end);
        for (usize index = first; index < end; ++index) {
            const ExportReference& reference = references_[index];
            if (ExportHasWhitespace(reference.path)) {
                po.Append(TextPoExtracted).Append(ExportPoUsedComment);
                AppendPoEscaped(po, reference.path, true);
            } else {
                po.Append(ExportPoReference).Append(reference.path);
            }

            po.Append(ExportPoLineSeparator)
                .AppendFormat("{}", reference.line)
                .Append(ExportPoLineEnd);
        }
    }

    // 보조 지문 값(`<16 hex> <8 hex 또는 ->`)을 붙인다(PO `rocks-base`·CSV `base`).
    static void AppendBase(StringBuilderBase& out, const TextSourceInspection& source,
                           const TextEntryInspection* entry) noexcept {
        out.Append(FormatTextWaiverRevision(CodeTextSourceRevision(source.source)).View())
            .Append(ExportPoSpaceText);
        if (entry != nullptr) {
            out.Append(TextAcceptanceHash(entry->text).View());
        } else {
            out.Append(TextPoNoTranslation);
        }
    }

    // CSV 파일이다(7.7절 "CSV 쓰기").
    Result<void> BuildCsv(StringBuilderBase& csv) noexcept {
        csv.Append(TextCsvBom);
        const StringView comments[][2] = {{TextCsvLanguageName, culture_.View()},
                                          {TextCsvExportIdName, id_.View()}};
        for (const auto& comment : comments) {
            csv.Append(TextCsvCommentPrefix)
                .Append(comment[0])
                .Append(TextCsvNameEnd)
                .Append(comment[1])
                .Append(TextCsvRowEnd);
        }

        for (usize column = 0; column < TextCsvColumnCount; ++column) {
            if (column != 0) {
                csv.Append(TextCsvSeparator);
            }

            csv.Append(TextCsvColumnNames[column]);
        }

        csv.Append(TextCsvRowEnd);
        for (const usize index : exported_) {
            if (auto written = WriteCsvRow(csv, index); !written) {
                return written;
            }
        }

        return csv.Status();
    }

    // 항목 하나의 행이다(열 차례는 TextCsvColumn).
    Result<void> WriteCsvRow(StringBuilderBase& csv, usize index) noexcept {
        const TextSourceInspection& source = inspection_.sources[index];
        const usize entryIndex = textEntries_[index];
        const TextEntryInspection* entry =
            entryIndex == IndexNone ? nullptr : &inspection_.entries[entryIndex];
        StringBuilder<ExportLineBytes> note(tool_.TextMemory());
        note.Append(ExportNoteOf(source));
        AppendExportAssetNote(note, source, TextCsvLineBreak);
        if (entry != nullptr) {
            for (usize at = entry->firstFinding; at < entry->firstFinding + entry->findingCount;
                 ++at) {
                const TextFindingInspection& finding = inspection_.findings[at];
                if (!note.IsEmpty()) {
                    note.Append(TextCsvLineBreak);
                }

                note.Append(finding.severity == TextCatalogSeverity::Error ? ExportPoError
                                                                           : ExportPoWarning)
                    .Append(ExportPoLabelEnd)
                    .Append(finding.message.View());
            }
        }

        StringBuilder<ExportLineBytes> arguments(tool_.TextMemory());
        for (usize argument = 0; argument < source.argumentCount; ++argument) {
            const TextArgumentInspection& declared =
                inspection_.arguments[source.firstArgument + argument];
            if (argument != 0) {
                arguments.Append(TextCsvLineBreak);
            }

            arguments.Append(declared.name)
                .Append(ExportPoLabelEnd)
                .Append(declared.kind == TextArgumentKind::Number ? ExportPoNumber : ExportPoText);
        }

        StringBuilder<ExportLineBytes> maxChars(tool_.TextMemory());
        if (source.maxChars != 0) {
            maxChars.AppendFormat("{}", source.maxChars);
        }

        StringBuilder<ExportLineBytes> used(tool_.TextMemory());
        usize first = 0;
        usize end = 0;
        FindReferences(source.key, first, end);
        for (usize at = first; at < end; ++at) {
            if (at != first) {
                used.Append(TextCsvLineBreak);
            }

            used.Append(references_[at].path)
                .Append(ExportPoLineSeparator)
                .AppendFormat("{}", references_[at].line);
        }

        StringBuilder<ExportLineBytes> base(tool_.TextMemory());
        AppendBase(base, source, entry);
        // 영역은 text-status와 같다(코드 문구는 키의 첫 segment, 메타데이터는 `Meta.<모듈>`, 에셋은
        // `Assets.<폴더>`).
        StringBuilder<ExportLineBytes> area(tool_.TextMemory());
        if (source.scope != TextCatalogScope::Code) {
            area.Append(TextAreaPrefixOf(source.scope))
                .Append(TextFileStem(inspection_.files[source.file].View()));
        } else {
            area.Append(TextKeyArea(source.key));
        }

        const StringBuilderBase* parts[] = {&note, &arguments, &maxChars, &used, &base, &area};
        for (const StringBuilderBase* part : parts) {
            if (auto built = part->Status(); !built) {
                return built;
            }
        }

        const bool previous = entry != nullptr && !entry->translatedFrom.IsEmpty() &&
                              entry->translatedFrom != source.source;
        const StringView cells[TextCsvColumnCount] = {
            source.key,
            area.View(),
            source.source,
            entry != nullptr ? entry->text : StringView(),
            TextSourceStateName(states_[index]),
            note.View(),
            arguments.View(),
            maxChars.View(),
            used.View(),
            previous ? entry->translatedFrom : StringView(),
            base.View(),
        };
        for (usize column = 0; column < TextCsvColumnCount; ++column) {
            if (column != 0) {
                csv.Append(TextCsvSeparator);
            }

            AppendTextCsvCell(csv, cells[column]);
        }

        csv.Append(TextCsvRowEnd);
        return Result<void>::Success();
    }

    // XLIFF 1.2 파일이다(7.7절 "XLIFF 쓰기"). 항목에 XML이 담을 수 없는 글자가 있으면 오류 줄을
    // 내고 거짓이다.
    Result<bool> BuildXliff(StringBuilderBase& xliff) noexcept {
        ExportXliffWriter writer(xliff);
        xliff.Append(ExportXliffDeclaration);
        writer.Begin(ExportXliffRootDepth, TextXliffRootElement);
        writer.Attribute(StringView(), TextXliffVersionAttribute, TextXliffVersion);
        writer.Attribute(StringView(), ExportXliffNamespaceAttribute, TextXliffNamespace);
        writer.Attribute(ExportXliffNamespaceAttribute, TextXliffRocksPrefix,
                         TextXliffRocksNamespace);
        writer.EndBegin(true);
        writer.Begin(ExportXliffFileDepth, TextXliffFileElement);
        writer.Attribute(StringView(), TextXliffOriginalAttribute, TextXliffOriginal);
        writer.Attribute(StringView(), TextXliffDatatypeAttribute, TextXliffDatatype);
        writer.Attribute(StringView(), TextXliffSourceLanguageAttribute, SourceCultureFolder);
        writer.Attribute(StringView(), TextXliffTargetLanguageAttribute, culture_.View());
        writer.Attribute(TextXliffRocksPrefix, TextXliffExportIdAttribute, id_.View());
        writer.EndBegin(true);
        writer.Begin(ExportXliffSectionDepth, TextXliffHeaderElement);
        writer.EndBegin(true);
        writer.Begin(ExportXliffUnitDepth, TextXliffToolElement);
        writer.Attribute(StringView(), TextXliffToolIdAttribute, TextXliffToolId);
        writer.Attribute(StringView(), TextXliffToolNameAttribute, TextXliffToolName);
        writer.EndEmpty();
        writer.End(ExportXliffSectionDepth, TextXliffHeaderElement);
        if (writer.Unholdable()) {
            platform::Fatal("A text-export language tag or export id is not XML text");
        }

        writer.Begin(ExportXliffSectionDepth, TextXliffBodyElement);
        writer.EndBegin(true);
        // 담을 수 없는 항목은 모두 오류 줄로 낸다(한 번에 고치게).
        usize unholdable = 0;
        for (const usize index : exported_) {
            if (auto written = WriteXliffUnit(writer, index); !written) {
                return Result<bool>::Failure(written.Error());
            }

            if (auto built = xliff.Status(); !built) {
                return Result<bool>::Failure(built.Error());
            }

            if (!writer.Unholdable()) {
                continue;
            }

            writer.ClearUnholdable();
            ++unholdable;
            auto printed = tool_.Print(CommandletStream::Error,
                                       "text-export: error: text '{}' has a character that XML "
                                       "cannot hold; use --format=po\n",
                                       inspection_.sources[index].key);
            if (!printed) {
                return Result<bool>::Failure(printed.Error());
            }
        }

        if (unholdable != 0) {
            return Result<bool>::Success(false);
        }

        writer.End(ExportXliffSectionDepth, TextXliffBodyElement);
        writer.End(ExportXliffFileDepth, TextXliffFileElement);
        writer.End(ExportXliffRootDepth, TextXliffRootElement);
        if (auto built = xliff.Status(); !built) {
            return Result<bool>::Failure(built.Error());
        }

        return Result<bool>::Success(true);
    }

    // `<trans-unit>` 하나다(7.7절 "XLIFF 쓰기"의 차례 — 원문·번역문·메모·인자·발견·쓰인 자리·
    // 이전 원문).
    Result<void> WriteXliffUnit(ExportXliffWriter& writer, usize index) noexcept {
        const TextSourceInspection& source = inspection_.sources[index];
        const TextSourceState state = states_[index];
        const usize entryIndex = textEntries_[index];
        const TextEntryInspection* entry =
            entryIndex == IndexNone ? nullptr : &inspection_.entries[entryIndex];
        StringBuilder<ExportLineBytes> base(tool_.TextMemory());
        AppendBase(base, source, entry);
        StringBuilder<ExportLineBytes> arguments(tool_.TextMemory());
        for (usize argument = 0; argument < source.argumentCount; ++argument) {
            const TextArgumentInspection& declared =
                inspection_.arguments[source.firstArgument + argument];
            if (argument != 0) {
                arguments.Append(ExportXliffLineEnd);
            }

            arguments.Append(declared.name)
                .Append(ExportPoLabelEnd)
                .Append(declared.kind == TextArgumentKind::Number ? ExportPoNumber : ExportPoText);
        }

        StringBuilder<ExportLineBytes> assetNote(tool_.TextMemory());
        AppendExportAssetNote(assetNote, source, ExportXliffLineEnd);
        const StringBuilderBase* parts[] = {&base, &arguments, &assetNote};
        for (const StringBuilderBase* part : parts) {
            if (auto built = part->Status(); !built) {
                return built;
            }
        }

        writer.Begin(ExportXliffUnitDepth, TextXliffUnitElement);
        writer.Attribute(StringView(), TextXliffIdAttribute, source.key);
        writer.Attribute(StringView(), TextXliffResnameAttribute, source.key);
        writer.Attribute(ExportXliffXmlPrefix, TextXliffSpaceAttribute, TextXliffSpacePreserve);
        if (source.maxChars != 0) {
            writer.NumberAttribute(TextXliffMaxWidthAttribute, source.maxChars);
            writer.Attribute(StringView(), TextXliffSizeUnitAttribute, TextXliffSizeUnitChar);
        }

        writer.Attribute(TextXliffRocksPrefix, TextXliffRocksStateAttribute,
                         TextSourceStateName(state));
        writer.Attribute(TextXliffRocksPrefix, TextXliffRocksBaseAttribute, base.View());
        writer.EndBegin(true);
        writer.TextElement(ExportXliffChildDepth, TextXliffSourceElement, StringView(),
                           StringView(), source.source);
        if (entry != nullptr) {
            writer.TextElement(ExportXliffChildDepth, TextXliffTargetElement,
                               TextXliffStateAttribute, ExportXliffTargetState(state), entry->text);
        }

        if (const StringView note = ExportNoteOf(source); !note.IsEmpty()) {
            writer.TextElement(ExportXliffChildDepth, TextXliffNoteElement, TextXliffFromAttribute,
                               TextXliffDeveloperNote, note);
        }

        if (source.scope == TextCatalogScope::Assets) {
            writer.TextElement(ExportXliffChildDepth, TextXliffNoteElement, TextXliffFromAttribute,
                               TextXliffDeveloperNote, assetNote.View());
        }

        if (source.argumentCount != 0) {
            writer.TextElement(ExportXliffChildDepth, TextXliffNoteElement, TextXliffFromAttribute,
                               TextXliffArgumentsNote, arguments.View());
        }

        if (entry != nullptr) {
            for (usize at = entry->firstFinding; at < entry->firstFinding + entry->findingCount;
                 ++at) {
                const TextFindingInspection& finding = inspection_.findings[at];
                StringBuilder<ExportLineBytes> line(tool_.TextMemory());
                line.Append(finding.severity == TextCatalogSeverity::Error ? ExportPoError
                                                                           : ExportPoWarning)
                    .Append(ExportPoLabelEnd)
                    .Append(finding.message.View());
                if (auto built = line.Status(); !built) {
                    return built;
                }

                writer.TextElement(ExportXliffChildDepth, TextXliffNoteElement,
                                   TextXliffFromAttribute, TextXliffCheckNote, line.View());
            }
        }

        usize first = 0;
        usize end = 0;
        FindReferences(source.key, first, end);
        for (usize at = first; at < end; ++at) {
            writer.Begin(ExportXliffChildDepth, TextXliffContextGroupElement);
            writer.Attribute(StringView(), TextXliffPurposeAttribute, TextXliffLocationPurpose);
            writer.EndBegin(false);
            writer.Open(TextXliffContextElement);
            writer.Attribute(StringView(), TextXliffContextTypeAttribute,
                             TextXliffSourceFileContext);
            writer.EndBegin(false);
            writer.Text(references_[at].path);
            writer.Close(TextXliffContextElement);
            writer.Open(TextXliffContextElement);
            writer.Attribute(StringView(), TextXliffContextTypeAttribute,
                             TextXliffLineNumberContext);
            writer.EndBegin(false);
            writer.Number(references_[at].line);
            writer.Close(TextXliffContextElement);
            writer.Close(TextXliffContextGroupElement);
            writer.LineEnd();
        }

        if (entry != nullptr && !entry->translatedFrom.IsEmpty() &&
            entry->translatedFrom != source.source) {
            writer.Begin(ExportXliffChildDepth, TextXliffAltTransElement);
            writer.Attribute(StringView(), TextXliffAltTransTypeAttribute,
                             TextXliffPreviousVersion);
            writer.EndBegin(false);
            const StringView pair[][2] = {{TextXliffSourceElement, entry->translatedFrom},
                                          {TextXliffTargetElement, entry->text}};
            for (const auto& part : pair) {
                writer.Open(part[0]);
                writer.EndBegin(false);
                writer.Text(part[1]);
                writer.Close(part[0]);
            }

            writer.Close(TextXliffAltTransElement);
            writer.LineEnd();
        }

        writer.End(ExportXliffUnitDepth, TextXliffUnitElement);
        return Result<void>::Success();
    }

    TextToolCommand tool_;
    CultureTag culture_;
    // 기록을 쓸 루트(tool_.Roots() 색인 — FindTargets)다.
    usize recordRoot_ = IndexNone;
    String out_;
    bool outGiven_ = false;
    ExportFormat format_ = ExportFormat::Po;
    // --scope로 고른 범위다(scopeGiven_가 거짓이면 모든 범위).
    TextCatalogScope scope_ = TextCatalogScope::Code;
    bool scopeGiven_ = false;
    String date_;
    String id_;
    // 내보낼 상태다(TextSourceState 값 차례).
    bool wanted_[TextSourceStateCount] = {};
    TextCatalogInspection inspection_;
    // 원문마다(inspection_.sources 순) 상태와 번역문 항목이다.
    Array<TextSourceState> states_;
    Array<usize> textEntries_;
    Array<ExportReference> references_;
    // 내보낼 원문(inspection_.sources 색인, 키 순)이다.
    Array<usize> exported_;
};

} // namespace

Result<int32> RunTextExportCommand(void* context, Span<const StringView> args,
                                   CommandletOutput& output) noexcept {
    (void)context;
    if (output.write == nullptr) {
        return Result<int32>::Failure(ErrorCode::InvalidArgument);
    }

    TextExportCommandRun run(output);
    return run.Run(args);
}

} // namespace rocks

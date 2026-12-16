#include <LocalizationTools/TextImportCommandlet.h>

#include "TextCsvReader.h"
#include "TextExportRecord.h"
#include "TextFileWriting.h"
#include "TextPoFormat.h"
#include "TextPoReader.h"
#include "TextSourceStates.h"
#include "TextToolCommand.h"
#include "TextWaivers.h"
#include "TextXliffFormat.h"
#include "TextXliffReader.h"

#include <Core/Algorithms.h>
#include <Core/FileError.h>
#include <Core/FileRead.h>
#include <Core/Text/Json.h>
#include <Core/Text/String.h>
#include <Core/Text/StringBuilder.h>
#include <Localization/CodeTextId.h>
#include <Localization/MetadataTextId.h>
#include <Localization/TextKey.h>
#include <Platform/Fatal.h>
#include <TextCatalog/CatalogFiles.h>
#include <TextCatalog/CatalogInspection.h>
#include <TextCatalog/TranslatedTextCheck.h>

namespace rocks {

static_assert(TextImportCommandSuccess == TextToolExitSuccess &&
                  TextImportCommandFailed == TextToolExitFailed &&
                  TextImportCommandUsage == TextToolExitUsage,
              "text-import uses the shared text tool exit codes");

namespace {

constexpr StringView ImportName = "text-import";
constexpr StringView ImportUsageText =
    "usage: text-import <file> --culture=<tag> [--apply] [--trust-unbased] [--allow-clear] "
    "[--root=<repository folder>] [--project=<project folder>]\n";
constexpr StringView ImportCultureOption = "--culture=";
constexpr StringView ImportApplyOption = "--apply";
constexpr StringView ImportTrustOption = "--trust-unbased";
constexpr StringView ImportClearOption = "--allow-clear";
constexpr StringView ImportOptionPrefix = "--";
constexpr StringView ImportPoExtension = ".po";
constexpr StringView ImportCsvExtension = ".csv";
constexpr StringView ImportXlfExtension = ".xlf";
constexpr StringView ImportXliffExtension = ".xliff";
constexpr StringView ImportPathSeparatorText = "/";
constexpr StringView ImportWindowsSeparatorText = "\\";
constexpr char ImportPathSeparator = '/';
constexpr char ImportPoLanguageSeparator = '_';
constexpr char ImportCultureSeparator = '-';
constexpr StringView ImportCharsetKey = "charset=";
constexpr StringView ImportUtf8 = "UTF-8";
constexpr char ImportParameterEnd = ';';
constexpr char ImportNewline = '\n';
constexpr char ImportCarriageReturn = '\r';
constexpr StringView ImportPreviewNote = " (preview; add --apply to write)";
constexpr StringView ImportNoNote = "";
// 항목 줄의 동사다(--apply·미리보기).
constexpr StringView ImportImportedWord = "imported";
constexpr StringView ImportClearedWord = "cleared";
constexpr StringView ImportWouldImportWord = "would import";
constexpr StringView ImportWouldClearWord = "would clear";
constexpr StringView ImportQuote = "\"";
constexpr StringView ImportNoTranslation = "(no translation)";
constexpr StringView ImportEmptyTranslation = "(empty)";

// 내보내기 기록의 최상위 필드 수(format·culture·id·date·texts)와 항목 필드 수(sourceRevision·
// translation)다.
constexpr usize ImportRecordFields = 5;
constexpr usize ImportRecordEntryFields = 2;

// 원문 하나에 언어 항목이 둘 이상이다(entryOf_의 표지 — 언어 파일 사이 중복).
constexpr usize ImportSeveralEntries = IndexNone - 1;

// 가져올 때 바꾸는 필드 수(text·translatedFrom·state·accepted), 지울 때 바꾸는 필드 수(state)와
// 빼는 필드다.
constexpr usize ImportOverrideCount = 4;
constexpr usize ImportClearOverrideCount = 1;
constexpr StringView ImportClearedFields[] = {TextFileTextField, TextFileTranslatedFromField,
                                              TextFileAcceptedField};

// 조립 버퍼의 처음 크기다(넘치면 allocator로 자란다).
constexpr usize ImportLineBytes = 256;
constexpr usize ImportFileBytes = 4096;

// 가져올 파일의 형식이다(확장자로 고른다).
enum class ImportFormat : uint8 {
    Po,
    Csv,
    Xliff
};

// format에 맞는 문구다(형식마다 다른 판정 문구를 고른다).
StringView ImportByFormat(ImportFormat format, StringView po, StringView csv,
                          StringView xliff) noexcept {
    switch (format) {
    case ImportFormat::Po:
        return po;
    case ImportFormat::Csv:
        return csv;
    case ImportFormat::Xliff:
        return xliff;
    }

    platform::Fatal("ImportByFormat got an unknown import format");
}

// `<target state>`가 XLIFF 1.2 상태 또는 확장 값(`x-[^\s]+`)인지다.
bool ImportIsXliffState(StringView state) noexcept {
    if (state.StartsWith(TextXliffStateExtensionPrefix, StringComparison::CaseSensitive)) {
        if (state.ByteCount() == TextXliffStateExtensionPrefix.ByteCount()) {
            return false;
        }

        constexpr usize OneByte = 1;
        for (usize at = 0; at < state.ByteCount(); ++at) {
            if (TextXliffWhitespace.Contains(state.SliceBytes(at, OneByte),
                                             StringComparison::CaseSensitive)) {
                return false;
            }
        }

        return true;
    }

    for (const StringView known : TextXliffStates) {
        if (state == known) {
            return true;
        }
    }

    return false;
}

// 검토된 번역의 `<target state>`(translated·signed-off·final)인지다.
bool ImportIsXliffReviewed(StringView state) noexcept {
    return state == TextXliffTranslatedState || state == TextXliffSignedOffState ||
           state == TextXliffFinalState;
}

// 항목 판정이다(값 차례가 끝 줄의 차례다).
enum class ImportVerdict : uint8 {
    Import,
    Clear,
    Unchanged,
    NotReviewed,
    Empty,
    Conflict,
    Refused
};

constexpr usize ImportVerdictCount = static_cast<usize>(ImportVerdict::Refused) + 1;

// 쓸 항목 하나다(Import·Clear).
struct ImportItem {
    usize entry = 0;          // import_.entries
    usize source = IndexNone; // inspection_.sources
    usize repo = IndexNone;   // inspection_.entries(그 키의 하나뿐인 언어 항목 — 없으면 IndexNone)
    usize target = 0;         // targets_
    ImportVerdict verdict = ImportVerdict::Import;
};

// 쓸 언어 파일 하나다. listed는 검사 때 읽은 파일인지다(아니면 새로 만든다). scope가
// Metadata·Assets면 `<언어>/Meta`·`<언어>/Assets`의 파일이다(언어 폴더는 있고 그 하위 폴더는 없을
// 수 있다 — 쓸 때 만든다).
struct ImportTarget {
    ImportTarget() noexcept : path(TextAllocator()) {
    }

    String path;
    bool listed = false;
    TextCatalogScope scope = TextCatalogScope::Code;
};

// path(`/`로 나눈다)의 마지막 `/` 앞이다(없으면 빈 값).
StringView ImportFolderOf(StringView path) noexcept {
    usize slash = path.ByteCount();
    while (slash > 0 && path.Data()[slash - 1] != ImportPathSeparator) {
        --slash;
    }

    return path.SliceBytes(0, slash == 0 ? 0 : slash - 1);
}

// path(`/`로 나눈다)의 마지막 `/` 뒤다(없으면 path 전체).
StringView ImportNameOf(StringView path) noexcept {
    usize slash = path.ByteCount();
    while (slash > 0 && path.Data()[slash - 1] != ImportPathSeparator) {
        --slash;
    }

    return path.SliceBytes(slash, path.ByteCount() - slash);
}

// normalized(줄 끝이 LF)가 source의 CRLF·CR을 LF로 바꾼 값과 같은지다.
bool ImportSameAfterLineEnds(StringView normalized, StringView source) noexcept {
    usize at = 0;
    for (usize index = 0; index < source.ByteCount(); ++index) {
        char c = source.Data()[index];
        if (c == ImportCarriageReturn) {
            c = ImportNewline;
            if (index + 1 < source.ByteCount() && source.Data()[index + 1] == ImportNewline) {
                ++index;
            }
        }

        if (at >= normalized.ByteCount() || normalized.Data()[at] != c) {
            return false;
        }

        ++at;
    }

    return at == normalized.ByteCount();
}

// 명령 한 번의 실행이다.
class TextImportCommandRun {
public:
    TextImportCommandRun(CommandletOutput& output, platform::FileSystem& files) noexcept
        : tool_(ImportName, ImportUsageText, output, files), file_(tool_.TextMemory()),
          bytes_(tool_.TextMemory()), import_(tool_.TextMemory()), recordBytes_(tool_.TextMemory()),
          record_(tool_.TextMemory()), folders_(tool_.TextMemory()),
          cultureFolders_(tool_.TextMemory()), entryOf_(tool_.TextMemory()),
          duplicate_(tool_.TextMemory()), declarations_(tool_.TextMemory()),
          items_(tool_.TextMemory()), targets_(tool_.TextMemory()), fileBytes_(tool_.TextMemory()),
          document_(tool_.TextMemory()) {
    }

    Result<int32> Run(Span<const StringView> args) noexcept {
        auto parsed = ParseArguments(args);
        if (!parsed || parsed.Value() != TextImportCommandSuccess) {
            return parsed;
        }

        if (auto collected = tool_.CollectRoots(); !collected) {
            return tool_.Failed(collected.Error());
        }

        // 루트를 다 찾지 못했으면(오류 줄은 이미 냈다) 원문이 빠졌을 수 있어 가져오지 않는다.
        if (tool_.ScanErrors() != 0) {
            return tool_.Finish(CommandletStream::Error,
                                "text-import: {} errors while finding the roots; nothing was "
                                "imported\n",
                                tool_.ScanErrors());
        }

        auto imported = Import();
        if (!imported) {
            return tool_.Failed(imported.Error());
        }

        return imported;
    }

private:
    // 인자를 읽는다. 사용법 오류면 TextImportCommandUsage다.
    Result<int32> ParseArguments(Span<const StringView> args) noexcept {
        bool cultureGiven = false;
        bool fileGiven = false;
        for (const StringView arg : args) {
            bool taken = false;
            auto root = tool_.TakeRootOption(arg, taken);
            if (!root || root.Value() != TextImportCommandSuccess) {
                return root;
            }

            if (taken) {
                continue;
            }

            const StringView flags[] = {ImportApplyOption, ImportTrustOption, ImportClearOption};
            bool* const set[] = {&apply_, &trustUnbased_, &allowClear_};
            usize flag = 0;
            while (flag < sizeof(flags) / sizeof(flags[0]) && arg != flags[flag]) {
                ++flag;
            }

            if (flag < sizeof(flags) / sizeof(flags[0])) {
                if (*set[flag]) {
                    return tool_.Usage("an option is given twice");
                }

                *set[flag] = true;
                continue;
            }

            if (arg.StartsWith(ImportCultureOption, StringComparison::CaseSensitive)) {
                const StringView value =
                    arg.SliceBytes(ImportCultureOption.ByteCount(),
                                   arg.ByteCount() - ImportCultureOption.ByteCount());
                if (cultureGiven) {
                    return tool_.Usage("an option is given twice");
                }

                if (value.IsEmpty()) {
                    return tool_.Usage("an option has an empty value");
                }

                cultureGiven = true;
                auto tag = CultureTag::Parse(value);
                if (!tag) {
                    return tool_.Usage("--culture has an invalid culture tag");
                }

                if (auto checked = tool_.CheckTranslationCulture("--culture", tag.Value());
                    !checked || checked.Value() != TextToolExitSuccess) {
                    return checked;
                }

                culture_ = Move(tag.Value());
                continue;
            }

            if (arg.StartsWith(ImportOptionPrefix, StringComparison::CaseSensitive)) {
                return tool_.Usage("unknown argument");
            }

            if (fileGiven) {
                return tool_.Usage("give exactly one file to import");
            }

            if (arg.IsEmpty()) {
                return tool_.Usage("the file name is empty");
            }

            fileGiven = true;
            if (auto assigned = AssignFile(arg); !assigned) {
                return tool_.Failed(assigned.Error());
            }
        }

        if (!fileGiven) {
            return tool_.Usage("a file to import is required");
        }

        const StringView file = file_.View();
        if (file.EndsWith(ImportXlfExtension, StringComparison::IgnoreAsciiCase) ||
            file.EndsWith(ImportXliffExtension, StringComparison::IgnoreAsciiCase)) {
            format_ = ImportFormat::Xliff;
        } else if (file.EndsWith(ImportCsvExtension, StringComparison::IgnoreAsciiCase)) {
            format_ = ImportFormat::Csv;
        } else if (file.EndsWith(ImportPoExtension, StringComparison::IgnoreAsciiCase)) {
            format_ = ImportFormat::Po;
        } else {
            return tool_.Usage("the file must end in .po, .csv, .xlf or .xliff");
        }

        if (!cultureGiven) {
            return tool_.Usage("--culture is required");
        }

        return tool_.ResolveRoots();
    }

    // 파일 경로를 `/` 경로로 둔다(`\`는 `/`로).
    Result<void> AssignFile(StringView value) noexcept {
        if (auto assigned = file_.TryAssign(value); !assigned) {
            return assigned;
        }

        auto replaced = file_.TryReplace(ImportWindowsSeparatorText, ImportPathSeparatorText,
                                         StringComparison::CaseSensitive);
        if (!replaced) {
            return Result<void>::Failure(replaced.Error());
        }

        return Result<void>::Success();
    }

    // 파일 전체 오류 줄(`<파일>: error: <메시지>`)을 내고 거짓이다.
    template <typename... Args>
    Result<bool> FileError(StringView path, StringView format, const Args&... args) noexcept {
        StringBuilder<ImportLineBytes> message(tool_.TextMemory());
        if (auto formatted = message.TryAppendFormat(format, args...); !formatted) {
            return Result<bool>::Failure(formatted.Error());
        }

        if (auto printed = tool_.PrintDiagnostic(true, path, 0, 0, message.View()); !printed) {
            return Result<bool>::Failure(printed.Error());
        }

        return Result<bool>::Success(false);
    }

    // 항목 진단 한 줄을 낸다(`<파일>:<행>:<열>: …`).
    template <typename... Args>
    Result<void> EntryDiagnostic(bool error, const TextImportEntry& entry, StringView format,
                                 const Args&... args) noexcept {
        StringBuilder<ImportLineBytes> message(tool_.TextMemory());
        if (auto formatted = message.TryAppendFormat(format, args...); !formatted) {
            return formatted;
        }

        return tool_.PrintDiagnostic(error, file_.View(), entry.line, entry.column, message.View());
    }

    // 항목을 거부로 센다.
    template <typename... Args>
    Result<void> Refuse(const TextImportEntry& entry, StringView format,
                        const Args&... args) noexcept {
        ++counts_[static_cast<usize>(ImportVerdict::Refused)];
        return EntryDiagnostic(true, entry, format, args...);
    }

    void Count(ImportVerdict verdict) noexcept {
        ++counts_[static_cast<usize>(verdict)];
    }

    // 읽고, 판정하고, (--apply면) 쓰고, 끝 줄을 낸다.
    Result<int32> Import() noexcept {
        const auto stop = [](const Result<bool>& step) noexcept { return !step || !step.Value(); };
        auto read = ReadImportFile();
        if (stop(read)) {
            return Ended(read);
        }

        auto header = CheckHeader();
        if (stop(header)) {
            return Ended(header);
        }

        if (auto listed = tool_.LocalizationFolders(folders_); !listed) {
            return Result<int32>::Failure(listed.Error());
        }

        auto folder = FindCultureFolders();
        if (stop(folder)) {
            return Ended(folder);
        }

        auto inspected = InspectCultureFiles(
            tool_.Files(), Span<const StringView>(folders_.Data(), folders_.Size()), culture_);
        if (!inspected) {
            if (inspected.Error() != ErrorCode::AlreadyExists) {
                return Result<int32>::Failure(inspected.Error());
            }

            return tool_.Finish(CommandletStream::Error,
                                "text-import: error: the source language files could not be "
                                "merged; run text-check to see the conflicting texts\n");
        }

        inspection_ = Move(inspected.Value());
        // 통째로 거부된 언어 파일은 범위별로 본다(Meta 파일은 메타데이터만, Assets 파일은 에셋
        // 문구만, 언어 폴더 파일은 코드 문구만 담는다).
        for (const usize file : inspection_.rejectedFiles) {
            const StringView folder = ImportFolderOf(inspection_.files[file].View());
            const bool inCulture = ImportNameOf(ImportFolderOf(folder)) == culture_.View();
            if (ImportNameOf(folder) == culture_.View()) {
                cultureFileRejected_ = true;
            } else if (ImportNameOf(folder) == TextCatalogMetadataFolder && inCulture) {
                metadataFileRejected_ = true;
            } else if (ImportNameOf(folder) == TextCatalogAssetsFolder && inCulture) {
                assetFileRejected_ = true;
            }
        }

        if (auto reported = ReportDiagnostics(); !reported) {
            return Result<int32>::Failure(reported.Error());
        }

        auto record = FindRecord();
        if (stop(record)) {
            return Ended(record);
        }

        if (auto mapped = MapEntries(); !mapped) {
            return Result<int32>::Failure(mapped.Error());
        }

        for (usize index = 0; index < import_.entries.Size(); ++index) {
            if (auto decided = Decide(index); !decided) {
                return Result<int32>::Failure(decided.Error());
            }
        }

        if (auto written = WriteTargets(); !written) {
            return Result<int32>::Failure(written.Error());
        }

        if (auto printed = tool_.Print(
                CommandletStream::Output,
                "text-import {}: {} imported, {} cleared, {} unchanged, {} not reviewed, {} "
                "empty, {} conflicts, {} refused{}\n",
                culture_.View(), counts_[static_cast<usize>(ImportVerdict::Import)],
                counts_[static_cast<usize>(ImportVerdict::Clear)],
                counts_[static_cast<usize>(ImportVerdict::Unchanged)],
                counts_[static_cast<usize>(ImportVerdict::NotReviewed)],
                counts_[static_cast<usize>(ImportVerdict::Empty)],
                counts_[static_cast<usize>(ImportVerdict::Conflict)],
                counts_[static_cast<usize>(ImportVerdict::Refused)],
                apply_ ? ImportNoNote : ImportPreviewNote);
            !printed) {
            return Result<int32>::Failure(printed.Error());
        }

        const bool failed = counts_[static_cast<usize>(ImportVerdict::Conflict)] != 0 ||
                            counts_[static_cast<usize>(ImportVerdict::Refused)] != 0;
        return Result<int32>::Success(failed ? TextImportCommandFailed : TextImportCommandSuccess);
    }

    // 파일 오류로 멈춘 단계의 결과다(오류 줄은 이미 냈다).
    static Result<int32> Ended(const Result<bool>& step) noexcept {
        if (!step) {
            return Result<int32>::Failure(step.Error());
        }

        return Result<int32>::Success(TextImportCommandFailed);
    }

    // 파일을 형식(확장자)대로 항목 목록에 읽는다.
    Result<bool> ReadImportFile() noexcept {
        bool existed = false;
        if (auto loaded = ReadWholeFile(tool_.Files(), file_.View(), MaxTextCatalogFileBytes,
                                        bytes_, existed);
            !loaded) {
            if (loaded.Error() == ErrorCode::CapacityExceeded) {
                return FileError(file_.View(), "the file is larger than {} bytes",
                                 MaxTextCatalogFileBytes);
            }

            return Result<bool>::Failure(tool_.FailedAt(file_.View(), loaded.Error()).Error());
        }

        if (!existed) {
            if (auto printed =
                    tool_.Print(CommandletStream::Error,
                                "text-import: error: the file does not exist: {}\n", file_.View());
                !printed) {
                return Result<bool>::Failure(printed.Error());
            }

            return Result<bool>::Success(false);
        }

        const StringView bytes(reinterpret_cast<const char*>(bytes_.Data()), bytes_.Size());
        if (format_ == ImportFormat::Xliff) {
            TextXliffReadError error(tool_.TextMemory());
            auto parsed = ReadTextXliff(bytes, import_, error);
            if (!parsed || parsed.Value()) {
                return parsed;
            }

            if (auto printed = tool_.PrintDiagnostic(true, file_.View(), error.line, error.column,
                                                     error.message.View());
                !printed) {
                return Result<bool>::Failure(printed.Error());
            }

            return Result<bool>::Success(false);
        }

        if (format_ == ImportFormat::Csv) {
            TextCsvReadError error(tool_.TextMemory());
            auto parsed = ReadTextCsv(bytes, import_, error);
            if (!parsed || parsed.Value()) {
                return parsed;
            }

            if (auto printed = tool_.PrintDiagnostic(true, file_.View(), error.line, error.column,
                                                     error.message.View());
                !printed) {
                return Result<bool>::Failure(printed.Error());
            }

            return Result<bool>::Success(false);
        }

        TextPoSyntaxError error;
        auto parsed = ReadTextPo(bytes, import_, error);
        if (!parsed) {
            return parsed;
        }

        if (!parsed.Value()) {
            if (auto printed = tool_.PrintDiagnostic(true, file_.View(), error.line, error.column,
                                                     error.message);
                !printed) {
                return Result<bool>::Failure(printed.Error());
            }

            return Result<bool>::Success(false);
        }

        return Result<bool>::Success(true);
    }

    // 머리: Language가 --culture, 내보내기 id가 id 꼴이다. PO는 머리 항목이 있어야 하고 charset이
    // UTF-8이다. CSV는 주석 행의 값이다(읽기가 행 둘을 이미 막았다). XLIFF는 `<file>`의
    // target-language·rocks:export-id다.
    Result<bool> CheckHeader() noexcept {
        StringView language;
        if (format_ == ImportFormat::Xliff) {
            language = import_.View(import_.language);
            if (!import_.hasLanguage || language.IsEmpty()) {
                return FileError(file_.View(), "the file element has no target-language");
            }
        } else if (format_ == ImportFormat::Csv) {
            if (!import_.hasLanguage) {
                return FileError(file_.View(), "the file has no Language row");
            }

            language = import_.View(import_.language);
            if (language.IsEmpty()) {
                return FileError(file_.View(), "the Language row has no value");
            }
        } else {
            if (!import_.hasHeader) {
                return FileError(file_.View(), "the file has no header entry (msgid \"\")");
            }

            if (!FindTextPoHeaderField(import_.View(import_.header), TextPoLanguageField,
                                       language) ||
                language.IsEmpty()) {
                return FileError(file_.View(), "the header has no Language field");
            }
        }

        StringBuilder<ImportLineBytes> tag(tool_.TextMemory());
        for (usize index = 0; index < language.ByteCount(); ++index) {
            const char c = language.Data()[index];
            const char kept[] = {c == ImportPoLanguageSeparator ? ImportCultureSeparator : c};
            tag.Append(StringView(kept, 1));
        }

        if (auto built = tag.Status(); !built) {
            return Result<bool>::Failure(built.Error());
        }

        auto parsed = CultureTag::Parse(tag.View());
        if (!parsed || parsed.Value().View() != culture_.View()) {
            return FileError(file_.View(), "the file is for the language '{}', not {}", language,
                             culture_.View());
        }

        if (format_ != ImportFormat::Po) {
            if (import_.hasExportId) {
                exportId_ = import_.View(import_.exportId);
                if (!IsTextExportId(exportId_)) {
                    return FileError(file_.View(),
                                     format_ == ImportFormat::Csv
                                         ? StringView("the export id row has '{}', which is not "
                                                      "an export id")
                                         : StringView("the export id attribute has '{}', which "
                                                      "is not an export id"),
                                     exportId_);
                }
            }

            return Result<bool>::Success(true);
        }

        const StringView header = import_.View(import_.header);
        StringView contentType;
        if (FindTextPoHeaderField(header, TextPoContentTypeField, contentType)) {
            const usize at = contentType.Find(ImportCharsetKey, StringComparison::IgnoreAsciiCase);
            if (at != StringView::NotFound) {
                const usize start = at + ImportCharsetKey.ByteCount();
                usize end = start;
                while (end < contentType.ByteCount() &&
                       contentType.Data()[end] != ImportParameterEnd) {
                    ++end;
                }

                const StringView charset = contentType.SliceBytes(start, end - start).TrimAscii();
                if (!EqualsIgnoringAsciiCase(charset, ImportUtf8)) {
                    return FileError(file_.View(), "the file is not UTF-8 (charset {})", charset);
                }
            }
        }

        if (FindTextPoHeaderField(header, TextPoExportIdField, exportId_) &&
            !IsTextExportId(exportId_)) {
            return FileError(file_.View(), "the header field {} '{}' is not an export id",
                             TextPoExportIdField, exportId_);
        }

        return Result<bool>::Success(true);
    }

    // 루트마다 언어 폴더가 있는지 본다. 하나도 없으면 오류 줄을 내고 거짓이다(가져오기는 언어를
    // 더하지 않는다).
    Result<bool> FindCultureFolders() noexcept {
        bool any = false;
        for (const StringView folder : folders_) {
            StringBuilder<ImportLineBytes> path(tool_.TextMemory());
            path.Append(folder).Append(ImportPathSeparatorText).Append(culture_.View());
            if (auto built = path.Status(); !built) {
                return Result<bool>::Failure(built.Error());
            }

            auto exists = tool_.FolderExists(path.View());
            if (!exists) {
                return Result<bool>::Failure(exists.Error());
            }

            if (auto pushed = cultureFolders_.TryPushBack(exists.Value()); !pushed) {
                return Result<bool>::Failure(pushed.Error());
            }

            any = any || exists.Value();
        }

        if (any) {
            return Result<bool>::Success(true);
        }

        if (auto printed = tool_.Print(CommandletStream::Error,
                                       "text-import: error: no root has the culture folder {}; "
                                       "create Content/Localization/{} in the project or the "
                                       "engine first\n",
                                       culture_.View(), culture_.View());
            !printed) {
            return Result<bool>::Failure(printed.Error());
        }

        return Result<bool>::Success(false);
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
                           "text-import {}: {} more translation file diagnostics are not shown\n",
                           culture_.View(), inspection_.omittedDiagnostics);
    }

    // 머리 id의 내보내기 기록을 루트 순으로 찾아 읽는다. 없으면 경고 한 줄 뒤 참이다(보조 지문을
    // 쓴다). 깨졌으면 오류 줄을 내고 거짓이다.
    Result<bool> FindRecord() noexcept {
        if (exportId_.IsEmpty()) {
            return Result<bool>::Success(true);
        }

        for (const StringView folder : folders_) {
            StringBuilder<ImportLineBytes> path(tool_.TextMemory());
            path.Append(folder)
                .Append(ImportPathSeparatorText)
                .Append(culture_.View())
                .Append(ImportPathSeparatorText)
                .Append(TextExportRecordFolder)
                .Append(ImportPathSeparatorText)
                .Append(exportId_)
                .Append(TextCatalogFileExtension);
            if (auto built = path.Status(); !built) {
                return Result<bool>::Failure(built.Error());
            }

            bool existed = false;
            if (auto loaded = ReadWholeFile(tool_.Files(), path.View(), TextExportRecordMaxBytes,
                                            recordBytes_, existed);
                !loaded) {
                if (loaded.Error() == ErrorCode::CapacityExceeded) {
                    return FileError(path.View(), "the export record is larger than {} bytes",
                                     TextExportRecordMaxBytes);
                }

                return Result<bool>::Failure(tool_.FailedAt(path.View(), loaded.Error()).Error());
            }

            if (existed) {
                return ReadRecord(path.View());
            }
        }

        if (auto printed = tool_.Print(CommandletStream::Error,
                                       "text-import: warning: the export record {} is not in any "
                                       "root; using the bases in the entries\n",
                                       exportId_);
            !printed) {
            return Result<bool>::Failure(printed.Error());
        }

        return Result<bool>::Success(true);
    }

    // 찾은 기록의 형식을 본다(7.7절 "내보내기 기록").
    Result<bool> ReadRecord(StringView path) noexcept {
        JsonReadOptions options;
        options.syntax = JsonSyntax::Json5;
        options.maxInputBytes = TextExportRecordMaxBytes;
        const JsonError parsed = record_.Parse(
            StringView(reinterpret_cast<const char*>(recordBytes_.Data()), recordBytes_.Size()),
            options);
        if (!parsed.Succeeded()) {
            if (parsed.code == JsonErrorCode::OutOfMemory) {
                return Result<bool>::Failure(ErrorCode::OutOfMemory);
            }

            if (auto printed =
                    tool_.PrintDiagnostic(true, path, parsed.position.line, parsed.position.column,
                                          JsonErrorMessage(parsed.code, options.syntax));
                !printed) {
                return Result<bool>::Failure(printed.Error());
            }

            return Result<bool>::Success(false);
        }

        const JsonValue root = record_.Root();
        const JsonValue format = root.IsObject() ? root.Find(TextExportFormatField) : JsonValue();
        const JsonValue culture = root.IsObject() ? root.Find(TextExportCultureField) : JsonValue();
        const JsonValue id = root.IsObject() ? root.Find(TextExportIdField) : JsonValue();
        const JsonValue date = root.IsObject() ? root.Find(TextExportDateField) : JsonValue();
        const JsonValue texts = root.IsObject() ? root.Find(TextExportTextsField) : JsonValue();
        if (!root.IsObject() || root.Size() != ImportRecordFields ||
            format.Type() != JsonType::Integer || !culture.IsString() || !id.IsString() ||
            !date.IsString() || !texts.IsObject()) {
            return FileError(path, "the export record is malformed: it needs exactly format, "
                                   "culture, id, date and texts");
        }

        auto number = format.TryGetInt64();
        if (!number || number.Value() != TextExportRecordFormat) {
            return FileError(path, "the export record is malformed: format is not {}",
                             TextExportRecordFormat);
        }

        if (culture.GetString() != culture_.View() || id.GetString() != exportId_) {
            return FileError(path, "the export record is malformed: it is not export {} of {}",
                             exportId_, culture_.View());
        }

        for (usize index = 0; index < texts.Size(); ++index) {
            const JsonValue entry = texts.ValueAt(index);
            uint64 revision = 0;
            TextAcceptance hash;
            if (!ReadRecordEntry(entry, revision, hash)) {
                return FileError(path,
                                 "the export record is malformed: text '{}' needs sourceRevision "
                                 "(16 lowercase hexadecimal digits) and translation (8 or none)",
                                 texts.KeyAt(index));
            }
        }

        recordTexts_ = texts;
        return Result<bool>::Success(true);
    }

    // 기록 항목 하나를 읽는다(translation이 비면 hash의 첫 글자는 0이다 — 번역문 없음).
    static bool ReadRecordEntry(JsonValue entry, uint64& revision, TextAcceptance& hash) noexcept {
        if (!entry.IsObject() || entry.Size() != ImportRecordEntryFields) {
            return false;
        }

        const JsonValue source = entry.Find(TextExportRevisionField);
        const JsonValue translation = entry.Find(TextExportTranslationField);
        if (!source.IsString() || !translation.IsString() ||
            !ParseTextWaiverRevision(source.GetString(), revision)) {
            return false;
        }

        hash = TextAcceptance();
        return translation.GetString().IsEmpty() ||
               ParseTextAcceptance(translation.GetString(), hash);
    }

    // 원문마다 언어 항목(하나뿐이면 그 색인, 없으면 IndexNone, 둘 이상이면 ImportSeveralEntries)과
    // 파일 안 같은 키를 표시한다.
    Result<void> MapEntries() noexcept {
        if (auto sized = entryOf_.TryResize(inspection_.sources.Size()); !sized) {
            return sized;
        }

        for (usize& entry : entryOf_) {
            entry = IndexNone;
        }

        for (usize index = 0; index < inspection_.entries.Size(); ++index) {
            const usize source = inspection_.entries[index].source;
            if (source != IndexNone) {
                entryOf_[source] = entryOf_[source] == IndexNone ? index : ImportSeveralEntries;
            }
        }

        Array<usize> order(tool_.TextMemory());
        for (usize index = 0; index < import_.entries.Size(); ++index) {
            if (import_.entries[index].hasKey) {
                if (auto pushed = order.TryPushBack(index); !pushed) {
                    return pushed;
                }
            }
        }

        algo::Sort(order.View(), [this](usize left, usize right) noexcept {
            const int compared = StringView::CompareBytes(import_.View(import_.entries[left].key),
                                                          import_.View(import_.entries[right].key));
            return compared != 0 ? compared < 0 : left < right;
        });
        if (auto sized = duplicate_.TryResize(import_.entries.Size()); !sized) {
            return sized;
        }

        for (bool& duplicate : duplicate_) {
            duplicate = false;
        }

        for (usize index = 1; index < order.Size(); ++index) {
            if (import_.View(import_.entries[order[index - 1]].key) ==
                import_.View(import_.entries[order[index]].key)) {
                duplicate_[order[index - 1]] = true;
                duplicate_[order[index]] = true;
            }
        }

        return Result<void>::Success();
    }

    usize FindSource(StringView key) const noexcept {
        const usize at =
            algo::LowerBound(inspection_.sources.View(), key,
                             [](const TextSourceInspection& text, StringView wanted) noexcept {
                                 return StringView::CompareBytes(text.key, wanted) < 0;
                             });
        return at < inspection_.sources.Size() && inspection_.sources[at].key == key ? at
                                                                                     : IndexNone;
    }

    bool IsRejectedSource(StringView key) const noexcept {
        const usize at = algo::LowerBound(inspection_.rejectedSources.View(), key,
                                          [](StringView left, StringView right) noexcept {
                                              return StringView::CompareBytes(left, right) < 0;
                                          });
        return at < inspection_.rejectedSources.Size() && inspection_.rejectedSources[at] == key;
    }

    // 항목 하나를 판정한다(7.7절 "항목 판정"의 차례). 쓸 항목은 items_에 넣는다.
    Result<void> Decide(usize index) noexcept {
        const TextImportEntry& entry = import_.entries[index];
        const StringView key = import_.View(entry.key);
        if (!entry.hasKey) {
            return Refuse(entry, ImportByFormat(format_, "the entry has no msgctxt (text key)",
                                                "the row has no key",
                                                "the trans-unit has no id (text key)"));
        }

        // 코드 문구 키나 메타데이터·에셋 키(TextId 표준형)다. 키 공간은 겹치지 않으므로 원문 찾기가
        // 범위를 가린다.
        if (!IsValidTextKey(key) && !TryParseMetadataTextKey(key)) {
            return Refuse(
                entry,
                ImportByFormat(format_,
                               "msgctxt '{}' is not a text key or a text id in the standard form",
                               "key '{}' is not a text key or a text id in the standard form",
                               "id '{}' is not a text key or a text id in the standard form"),
                key);
        }

        if (duplicate_[index]) {
            return Refuse(entry, "text '{}' is in the file more than once", key);
        }

        if (entry.problem == TextImportUnitProblem::SourceCount) {
            return Refuse(
                entry, "the trans-unit of text '{}' needs one source and at most one target", key);
        }

        if (entry.problem == TextImportUnitProblem::InlineElement) {
            return Refuse(entry,
                          "text '{}' has the inline element <{}>; Rocks texts are plain text", key,
                          import_.View(entry.inlineElement));
        }

        if (entry.plural) {
            return Refuse(
                entry, "text '{}' uses gettext plural forms; keep the ICU plural in msgstr", key);
        }

        if (entry.overflow) {
            return Refuse(entry, "the row of text '{}' has more cells than the header row", key);
        }

        const usize source = FindSource(key);
        if (source == IndexNone) {
            if (IsRejectedSource(key)) {
                return Refuse(entry,
                              "the source text of '{}' is rejected; fix the source language "
                              "file first",
                              key);
            }

            return Refuse(entry, "text '{}' is not in the source language files", key);
        }

        if (entry.fuzzy) {
            Count(ImportVerdict::NotReviewed);
            return Result<void>::Success();
        }

        // XLIFF 판정 4: `<target state>`는 XLIFF 1.2 상태여야 하고, translated·signed-off·final이
        // 아니면 검토 안 됨이다(PO fuzzy와 같다). 없으면 판정 12가 본다.
        const StringView state = import_.View(entry.state);
        if (format_ == ImportFormat::Xliff && entry.stateGiven) {
            if (!ImportIsXliffState(state)) {
                return Refuse(entry,
                              "text '{}' has the target state '{}', which is not an XLIFF 1.2 "
                              "state",
                              key, state);
            }

            if (!ImportIsXliffReviewed(state)) {
                Count(ImportVerdict::NotReviewed);
                return Result<void>::Success();
            }
        }

        // CSV에는 fuzzy가 없다. state 칸은 상태 이름이거나 비어야 한다(판정 12가 본다).
        if (format_ == ImportFormat::Csv && !state.IsEmpty() && !entry.hasState) {
            return Refuse(entry, "text '{}' has the state '{}', which is not a text state", key,
                          state);
        }

        const StringView text = import_.View(entry.text);
        if (text.IsEmpty() && !allowClear_) {
            Count(ImportVerdict::Empty);
            return Result<void>::Success();
        }

        const usize repo = entryOf_[source];
        if (repo == ImportSeveralEntries) {
            return Refuse(entry,
                          "text '{}' is in more than one {} translation file; fix it with "
                          "text-check first",
                          key, culture_.View());
        }

        if (repo != IndexNone && inspection_.entries[repo].status == TextEntryStatus::Rejected) {
            return Refuse(entry,
                          "the {} entry of text '{}' is rejected; fix it with text-check first",
                          culture_.View(), key);
        }

        // 통째로 거부된 언어 파일에 그 항목이 있을 수 있다(새로 쓰면 고친 뒤 언어 파일 사이
        // 중복이 된다).
        const TextCatalogScope scope = inspection_.sources[source].scope;
        bool rejectedInScope = cultureFileRejected_;
        if (scope == TextCatalogScope::Metadata) {
            rejectedInScope = metadataFileRejected_;
        } else if (scope == TextCatalogScope::Assets) {
            rejectedInScope = assetFileRejected_;
        }

        if (repo == IndexNone && rejectedInScope) {
            return Refuse(entry,
                          "text '{}' has no {} entry, but a {} translation file is rejected and "
                          "may have it; fix it with text-check first",
                          key, culture_.View(), culture_.View());
        }

        return DecideBased(index, source, repo);
    }

    // 기준 지문부터의 판정이다(판정 7–14).
    Result<void> DecideBased(usize index, usize source, usize repo) noexcept {
        const TextImportEntry& entry = import_.entries[index];
        const StringView key = import_.View(entry.key);
        const StringView text = import_.View(entry.text);
        const TextSourceInspection& current = inspection_.sources[source];
        const bool hasRepoText = repo != IndexNone && inspection_.entries[repo].hasText;
        const StringView repoText = hasRepoText ? inspection_.entries[repo].text : StringView();
        const TextAcceptance repoHash = TextAcceptanceHash(repoText);
        const uint64 currentRevision = CodeTextSourceRevision(current.source);

        uint64 baseRevision = 0;
        TextAcceptance baseHash;
        bool baseHasText = false;
        bool based = false;
        if (recordTexts_.IsValid()) {
            const JsonValue recorded = recordTexts_.Find(key);
            if (recorded.IsValid()) {
                (void)ReadRecordEntry(recorded, baseRevision, baseHash);
                baseHasText = !recorded.Find(TextExportTranslationField).GetString().IsEmpty();
                based = true;
            }
        }

        // 읽을 때 꼴을 확인한 보조 지문이다.
        if (!based && entry.hasBase) {
            based = ParseTextPoBase(import_.View(entry.base), baseRevision, baseHash, baseHasText);
        }

        const bool trusted = !based;
        if (trusted) {
            if (!trustUnbased_) {
                return Refuse(entry,
                              "text '{}' has no base (not in the export record and no rocks-base "
                              "comment); export again or use --trust-unbased",
                              key);
            }

            baseRevision = currentRevision;
            baseHasText = hasRepoText;
            baseHash = repoHash;
        }

        if (format_ != ImportFormat::Csv &&
            CodeTextSourceRevision(import_.View(entry.source)) != baseRevision) {
            const bool xliff = format_ == ImportFormat::Xliff;
            if (trusted) {
                return Refuse(entry,
                              xliff ? StringView("text '{}' has a source that is not the current "
                                                 "source text")
                                    : StringView("text '{}' has a msgid that is not the current "
                                                 "source text"),
                              key);
            }

            return Refuse(entry,
                          xliff ? StringView("text '{}' has a source that was changed after the "
                                             "export")
                                : StringView("text '{}' has a msgid that was changed after the "
                                             "export"),
                          key);
        }

        if (baseRevision != currentRevision) {
            return Refuse(entry, "the source text of '{}' changed after the export; export again",
                          key);
        }

        // CSV 판정 8은 9 뒤다(기준 원문이 지금 원문이다). 칸은 읽을 때 줄 끝을 LF로 바꿨다.
        if (format_ == ImportFormat::Csv && entry.hasSource &&
            !ImportSameAfterLineEnds(import_.View(entry.source), current.source)) {
            if (trusted) {
                return Refuse(
                    entry, "text '{}' has a source cell that is not the current source text", key);
            }

            return Refuse(entry,
                          "text '{}' has a source cell that was changed after the export (a "
                          "spreadsheet may change numbers and dates); export again",
                          key);
        }

        const bool repoIsBase =
            hasRepoText == baseHasText && (!hasRepoText || repoHash.View() == baseHash.View());
        if (!repoIsBase) {
            // 번역문 없음과 빈 msgstr도 같다(둘 다 번역이 없다).
            if (text == repoText) {
                Count(ImportVerdict::Unchanged);
                return Result<void>::Success();
            }

            return ReportConflict(entry, key, hasRepoText, repoText, text);
        }

        if (text.IsEmpty()) {
            if (!hasRepoText) {
                Count(ImportVerdict::Unchanged);
                return Result<void>::Success();
            }

            return AddItem(index, source, repo, ImportVerdict::Clear);
        }

        if (hasRepoText && text == repoText) {
            const TextEntryInspection& repoEntry = inspection_.entries[repo];
            if (repoEntry.status == TextEntryStatus::Current &&
                (repoEntry.state == TextCatalogStateTranslated ||
                 repoEntry.state == TextCatalogStateReviewed)) {
                Count(ImportVerdict::Unchanged);
                return Result<void>::Success();
            }

            // CSV: 확정 전·낡은 번역을 그대로 돌려준 것은 state 칸이 translated·reviewed일 때만
            // 확정이다(아니면 손대지 않은 것 — LD4).
            if (format_ == ImportFormat::Csv) {
                if (!entry.hasState || (entry.stateValue != TextSourceState::Translated &&
                                        entry.stateValue != TextSourceState::Reviewed)) {
                    Count(ImportVerdict::NotReviewed);
                    return Result<void>::Success();
                }

                return CheckAndAdd(index, source, repo);
            }

            // XLIFF: state가 없으면(표지를 버린 도구) 손대지 않은 것이고, 있으면 판정 4가 이미
            // 검토된 상태(translated·signed-off·final)만 남겼다 — 경고 없이 확정이다.
            if (format_ == ImportFormat::Xliff) {
                if (!entry.stateGiven) {
                    Count(ImportVerdict::NotReviewed);
                    return Result<void>::Success();
                }

                return CheckAndAdd(index, source, repo);
            }

            // 내보내기가 fuzzy를 단 번역이 표지 없이 그대로 왔다(번역자의 확정 — 7.5절).
            if (auto warned = EntryDiagnostic(false, entry,
                                              "text '{}' came back unchanged without the fuzzy "
                                              "flag; the old translation is confirmed for the "
                                              "current source",
                                              key);
                !warned) {
                return warned;
            }
        }

        return CheckAndAdd(index, source, repo);
    }

    Result<void> ReportConflict(const TextImportEntry& entry, StringView key, bool hasRepoText,
                                StringView repoText, StringView text) noexcept {
        Count(ImportVerdict::Conflict);
        StringBuilder<ImportLineBytes> message(tool_.TextMemory());
        message.AppendFormat("text '{}' was changed in the repository after the export; "
                             "repository ",
                             key);
        if (hasRepoText) {
            message.Append(ImportQuote);
            AppendPoEscaped(message, repoText, false);
            message.Append(ImportQuote);
        } else {
            message.Append(ImportNoTranslation);
        }

        message.Append(", file ");
        if (text.IsEmpty()) {
            message.Append(ImportEmptyTranslation);
        } else {
            message.Append(ImportQuote);
            AppendPoEscaped(message, text, false);
            message.Append(ImportQuote);
        }

        message.Append("; edit the file to the one to keep and import again");
        if (auto built = message.Status(); !built) {
            return built;
        }

        return tool_.PrintDiagnostic(true, file_.View(), entry.line, entry.column, message.View());
    }

    // 항목 검사(7.9절)를 하고 통과하면 쓸 항목에 넣는다.
    Result<void> CheckAndAdd(usize index, usize source, usize repo) noexcept {
        const TextImportEntry& entry = import_.entries[index];
        const StringView key = import_.View(entry.key);
        const TextSourceInspection& current = inspection_.sources[source];
        declarations_.Clear();
        for (usize at = 0; at < current.argumentCount; ++at) {
            const TextArgumentInspection& declared =
                inspection_.arguments[current.firstArgument + at];
            if (auto pushed = declarations_.TryPushBack(
                    TextArgumentDeclaration{declared.name, declared.kind});
                !pushed) {
                return pushed;
            }
        }

        // 메타데이터는 글자 그대로 검사한다(서식이 아니다 — 인자·한도도 없다). 에셋 문구는 코드
        // 문구처럼 서식이다(한도는 없다).
        TranslatedTextSource checked{
            current.source,
            Span<const TextArgumentDeclaration>(declarations_.Data(), declarations_.Size()),
            current.maxChars};
        checked.pattern = current.scope != TextCatalogScope::Metadata;
        if (auto ran = checker_.Check(checked, import_.View(entry.text), culture_, false); !ran) {
            return ran;
        }

        for (const TranslatedTextFinding& finding : checker_.Findings()) {
            if (auto printed = EntryDiagnostic(finding.severity == TextCatalogSeverity::Error,
                                               entry, "text '{}' {}", key, finding.message.View());
                !printed) {
                return printed;
            }
        }

        if (checker_.ErrorCount() != 0) {
            Count(ImportVerdict::Refused);
            return Result<void>::Success();
        }

        return AddItem(index, source, repo, ImportVerdict::Import);
    }

    // 쓸 항목을 넣는다. 대상 파일은 언어 항목의 파일이고, 없으면 원문 파일과 같은 루트·domain의
    // 언어 파일이다(메타데이터는 `<언어>/Meta/<모듈>.json5`, 에셋은 `<언어>/Assets/<폴더>.json5` —
    // 그 루트에 언어 폴더가 없으면 거부).
    Result<void> AddItem(usize index, usize source, usize repo, ImportVerdict verdict) noexcept {
        const TextImportEntry& entry = import_.entries[index];
        const TextCatalogScope scope = inspection_.sources[source].scope;
        const StringView subfolder = TextCatalogScopeFolder(scope);
        StringBuilder<ImportLineBytes> path(tool_.TextMemory());
        if (repo != IndexNone) {
            path.Append(inspection_.files[inspection_.entries[repo].file].View());
        } else {
            // `<Localization 폴더>/en/<domain>.json5`(메타데이터·에셋은 `<Localization 폴더>/en/
            // Meta|Assets/<이름>.json5`)에서 Localization 폴더를 찾는다.
            const StringView sourcePath =
                inspection_.files[inspection_.sources[source].file].View();
            const StringView sourceFolder = subfolder.IsEmpty()
                                                ? ImportFolderOf(sourcePath)
                                                : ImportFolderOf(ImportFolderOf(sourcePath));
            const StringView folder = ImportFolderOf(sourceFolder);
            usize root = 0;
            while (root < folders_.Size() && folders_[root] != folder) {
                ++root;
            }

            if (root == folders_.Size()) {
                platform::Fatal("A source language file is outside every Localization folder");
            }

            if (!cultureFolders_[root]) {
                return Refuse(entry, "text '{}' has no {} entry and {} has no {} folder",
                              import_.View(entry.key), culture_.View(), tool_.Shown(folder),
                              culture_.View());
            }

            path.Append(folder).Append(ImportPathSeparatorText).Append(culture_.View());
            if (!subfolder.IsEmpty()) {
                path.Append(ImportPathSeparatorText).Append(subfolder);
            }

            path.Append(ImportPathSeparatorText)
                .Append(TextFileStem(sourcePath))
                .Append(TextCatalogFileExtension);
        }

        if (auto built = path.Status(); !built) {
            return built;
        }

        usize target = 0;
        while (target < targets_.Size() && targets_[target].path.View() != path.View()) {
            ++target;
        }

        if (target == targets_.Size()) {
            ImportTarget added;
            if (auto assigned = added.path.TryAssign(path.View()); !assigned) {
                return assigned;
            }

            for (const String& file : inspection_.files) {
                added.listed = added.listed || file.View() == path.View();
            }

            added.scope = scope;

            if (auto pushed = targets_.TryPushBack(Move(added)); !pushed) {
                return pushed;
            }
        }

        ImportItem item;
        item.entry = index;
        item.source = source;
        item.repo = repo;
        item.target = target;
        item.verdict = verdict;
        return items_.TryPushBack(item);
    }

    // 쓸 항목을 파일마다 쓴다(미리보기면 알리기만).
    Result<void> WriteTargets() noexcept {
        algo::Sort(items_.View(), [this](const ImportItem& left, const ImportItem& right) noexcept {
            if (left.target != right.target) {
                return left.target < right.target;
            }

            return StringView::CompareBytes(import_.View(import_.entries[left.entry].key),
                                            import_.View(import_.entries[right.entry].key)) < 0;
        });
        usize begin = 0;
        while (begin < items_.Size()) {
            usize end = begin + 1;
            while (end < items_.Size() && items_[end].target == items_[begin].target) {
                ++end;
            }

            if (auto written = WriteTarget(begin, end); !written) {
                return written;
            }

            begin = end;
        }

        return Result<void>::Success();
    }

    // items_[begin, end)(한 파일, 키 순)를 쓴다.
    Result<void> WriteTarget(usize begin, usize end) noexcept {
        const ImportTarget& target = targets_[items_[begin].target];
        const StringView path = target.path.View();
        usize kept = end;
        JsonValue texts;
        const StringView domain = TextFileStem(path);
        if (apply_) {
            auto readBack = ReadBack(target, begin, end, texts);
            if (!readBack) {
                return Result<void>::Failure(readBack.Error());
            }

            kept = readBack.Value();
            if (kept == begin) {
                return Result<void>::Success();
            }

            StringBuilder<ImportFileBytes> out(tool_.TextMemory());
            if (auto built = BuildFile(domain, texts, begin, kept, out); !built) {
                if (built.Error() != ErrorCode::InvalidArgument) {
                    return built;
                }

                return RefuseUnwritable(path, begin, kept);
            }

            // 새 Meta·Assets 파일이면 그 폴더 한 단계만 만든다(text-sync와 같다). 언어 폴더는 검사
            // 때 있었다(AddItem) — 그사이 사라졌으면 다시 만들지 않고 IO 오류다(가져오기는 언어를
            // 더하지 않는다).
            if (target.scope != TextCatalogScope::Code && !target.listed) {
                if (auto made = MakeSubfolder(path); !made) {
                    return made;
                }
            }

            if (auto written = tool_.WriteFile(path, out.View(), false); !written) {
                return written;
            }
        }

        for (usize index = begin; index < kept; ++index) {
            const ImportItem& item = items_[index];
            Count(item.verdict);
            const bool clear = item.verdict == ImportVerdict::Clear;
            StringView verb = clear ? ImportWouldClearWord : ImportWouldImportWord;
            if (apply_) {
                verb = clear ? ImportClearedWord : ImportImportedWord;
            }

            if (auto printed =
                    tool_.Print(CommandletStream::Output, "{} {} ({})\n", verb,
                                import_.View(import_.entries[item.entry].key), tool_.Shown(path));
                !printed) {
                return printed;
            }
        }

        return Result<void>::Success();
    }

    // path(`<언어>/Meta/<모듈>.json5`·`<언어>/Assets/<폴더>.json5`)의 하위 폴더를 만든다(이미
    // 있으면 그대로). 부모(언어 폴더)가 없으면 IO 오류다.
    Result<void> MakeSubfolder(StringView path) noexcept {
        const StringView folder = ImportFolderOf(path);
        const platform::FileStatus made =
            tool_.Files().MakeDirectory(folder.Data(), folder.ByteCount());
        if (made || made.code == platform::FileCode::AlreadyExists) {
            return Result<void>::Success();
        }

        return tool_.FailedAt(folder, FileErrorCode(made));
    }

    // 파일을 다시 읽어 검사 때와 같은 항목만 [begin, 결과)로 남긴다(나머지는 거부).
    // 다시 읽기의 domain은 파일 이름과 같다(머리 규칙).
    Result<usize> ReadBack(const ImportTarget& target, usize begin, usize end,
                           JsonValue& texts) noexcept {
        const StringView path = target.path.View();
        JsonValue domain;
        auto read =
            ReadBackTextFile(tool_.Files(), path, culture_, fileBytes_, document_, domain, texts);
        if (!read) {
            return Result<usize>::Failure(tool_.FailedAt(path, read.Error()).Error());
        }

        const bool usable = read.Value() == TextFileReadBack::Usable ||
                            (read.Value() == TextFileReadBack::Missing && !target.listed);
        if (read.Value() != TextFileReadBack::Usable) {
            texts = JsonValue();
        }

        usize kept = begin;
        for (usize index = begin; index < end; ++index) {
            const ImportItem& item = items_[index];
            const StringView key = import_.View(import_.entries[item.entry].key);
            const JsonValue value = texts.IsValid() ? texts.Find(key) : JsonValue();
            bool same = usable;
            if (item.repo == IndexNone) {
                same = same && !value.IsValid();
            } else {
                const TextEntryInspection& repo = inspection_.entries[item.repo];
                same = same && value.IsObject() && SameAsChecked(value, repo);
            }

            if (same) {
                items_[kept] = item;
                ++kept;
                continue;
            }

            if (auto refused = Refuse(import_.entries[item.entry],
                                      "text '{}' changed in {} after it was checked; run "
                                      "text-import again",
                                      key, tool_.Shown(path));
                !refused) {
                return Result<usize>::Failure(refused.Error());
            }
        }

        return Result<usize>::Success(kept);
    }

    // 다시 읽은 항목(객체)이 검사 때의 text·translatedFrom·state와 같은지다(없음은 빈 값 —
    // translatedFrom은 text가 있을 때만 읽었다).
    static bool SameAsChecked(JsonValue value, const TextEntryInspection& repo) noexcept {
        const JsonValue text = value.Find(TextFileTextField);
        if (repo.hasText ? !text.IsString() || text.GetString() != repo.text : text.IsValid()) {
            return false;
        }

        const JsonValue from = value.Find(TextFileTranslatedFromField);
        const JsonValue state = value.Find(TextFileStateField);
        const StringView fromValue = from.IsString() ? from.GetString() : StringView();
        const StringView stateValue = state.IsString() ? state.GetString() : StringView();
        return (!repo.hasText ||
                (from.IsValid() == from.IsString() && fromValue == repo.translatedFrom)) &&
               state.IsValid() == state.IsString() && stateValue == repo.state;
    }

    // 쓸 수 없는 값(NaN·Infinity·너무 깊은 중첩)이 있는 파일의 항목을 거부한다(파일은 그대로).
    Result<void> RefuseUnwritable(StringView path, usize begin, usize end) noexcept {
        if (auto printed = tool_.PrintDiagnostic(
                true, path, 0, 0,
                "the file has a value text-import cannot write back (NaN, Infinity or nesting "
                "that is too deep); fix it by hand");
            !printed) {
            return printed;
        }

        for (usize index = begin; index < end; ++index) {
            const TextImportEntry& entry = import_.entries[items_[index].entry];
            if (auto refused = Refuse(entry,
                                      "text '{}' is not imported because its file cannot be "
                                      "written back",
                                      import_.View(entry.key));
                !refused) {
                return refused;
            }
        }

        return Result<void>::Success();
    }

    // items_[begin, end)를 바꾼 파일 내용을 out에 만든다.
    Result<void> BuildFile(StringView domain, JsonValue texts, usize begin, usize end,
                           StringBuilderBase& out) noexcept {
        const usize count = end - begin;
        Array<TextAcceptance> hashes(tool_.TextMemory());
        Array<TextFieldOverride> fields(tool_.TextMemory());
        Array<TextEntryEdit> edits(tool_.TextMemory());
        if (auto sized = hashes.TryResize(count); !sized) {
            return sized;
        }

        if (auto sized = fields.TryResize(count * ImportOverrideCount); !sized) {
            return sized;
        }

        if (auto sized = edits.TryResize(count); !sized) {
            return sized;
        }

        for (usize index = 0; index < count; ++index) {
            const ImportItem& item = items_[begin + index];
            const TextImportEntry& entry = import_.entries[item.entry];
            TextFieldOverride* changed = &fields[index * ImportOverrideCount];
            if (item.verdict == ImportVerdict::Clear) {
                changed[0] = {TextFileStateField, TextCatalogStateNew};
                edits[index] = {import_.View(entry.key),
                                Span<const TextFieldOverride>(changed, ImportClearOverrideCount),
                                Span<const StringView>(ImportClearedFields)};
                continue;
            }

            const StringView text = import_.View(entry.text);
            hashes[index] = TextAcceptanceHash(text);
            changed[0] = {TextFileTextField, text};
            changed[1] = {TextFileTranslatedFromField, inspection_.sources[item.source].source};
            changed[2] = {TextFileStateField, TextCatalogStateTranslated};
            changed[3] = {TextFileAcceptedField, hashes[index].View()};
            edits[index] = {import_.View(entry.key),
                            Span<const TextFieldOverride>(changed, ImportOverrideCount),
                            Span<const StringView>()};
        }

        return BuildTextFile(culture_.View(), domain, texts,
                             Span<const TextEntryEdit>(edits.Data(), edits.Size()), out,
                             tool_.TextMemory());
    }

    TextToolCommand tool_;
    CultureTag culture_;
    String file_;
    bool apply_ = false;
    // 파일 형식이다(확장자 — 메시지 표 messages[format_]의 차례가 값 차례다).
    ImportFormat format_ = ImportFormat::Po;
    bool trustUnbased_ = false;
    // 통째로 거부된 언어 파일이 있는지다(판정 6 — cultureFileRejected_는 언어 폴더,
    // metadataFileRejected_는 그 Meta 폴더, assetFileRejected_는 그 Assets 폴더).
    bool cultureFileRejected_ = false;
    bool metadataFileRejected_ = false;
    bool assetFileRejected_ = false;
    bool allowClear_ = false;
    Array<uint8> bytes_;
    TextImportFile import_;
    // 머리의 내보내기 id(import_를 가리킨다 — 없으면 빈 값)와 찾은 기록이다.
    StringView exportId_;
    Array<uint8> recordBytes_;
    JsonDocument record_;
    JsonValue recordTexts_;
    Array<StringView> folders_;
    // folders_마다 언어 폴더가 있는지다.
    Array<bool> cultureFolders_;
    TextCatalogInspection inspection_;
    Array<usize> entryOf_;
    // import_.entries마다 같은 키가 또 있는지다.
    Array<bool> duplicate_;
    Array<TextArgumentDeclaration> declarations_;
    TranslatedTextChecker checker_;
    Array<ImportItem> items_;
    Array<ImportTarget> targets_;
    Array<uint8> fileBytes_;
    JsonDocument document_;
    usize counts_[ImportVerdictCount] = {};
};

} // namespace

Result<int32> RunTextImportCommand(void* context, Span<const StringView> args,
                                   CommandletOutput& output) noexcept {
    if (output.write == nullptr) {
        return Result<int32>::Failure(ErrorCode::InvalidArgument);
    }

    platform::FileSystem& files = context != nullptr ? *static_cast<platform::FileSystem*>(context)
                                                     : platform::PhysicalFileSystem();
    TextImportCommandRun run(output, files);
    return run.Run(args);
}

} // namespace rocks

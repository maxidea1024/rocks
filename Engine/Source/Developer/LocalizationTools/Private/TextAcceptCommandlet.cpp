#include <LocalizationTools/TextAcceptCommandlet.h>

#include "TextFileWriting.h"
#include "TextToolCommand.h"

#include <Core/Algorithms.h>
#include <Core/AtomicFileWrite.h>
#include <Core/FileRead.h>
#include <Core/Text/Json.h>
#include <Core/Text/String.h>
#include <Core/Text/StringBuilder.h>
#include <Localization/TextKey.h>
#include <Platform/Fatal.h>
#include <TextCatalog/CatalogFiles.h>
#include <TextCatalog/CatalogInspection.h>

namespace rocks {

static_assert(TextAcceptCommandSuccess == TextToolExitSuccess &&
                  TextAcceptCommandFailed == TextToolExitFailed &&
                  TextAcceptCommandUsage == TextToolExitUsage,
              "text-accept uses the shared text tool exit codes");

namespace {

constexpr StringView AcceptName = "text-accept";
constexpr StringView AcceptUsageText =
    "usage: text-accept --culture=<tag> (--key=<text key> | --all-unaccepted) "
    "[--root=<repository folder>] [--project=<project folder>]\n";
constexpr StringView AcceptCultureOption = "--culture=";
constexpr StringView AcceptKeyOption = "--key=";
constexpr StringView AcceptAllOption = "--all-unaccepted";
constexpr char AcceptPathSeparator = '/';
constexpr StringView AcceptEndLine = "text-accept: {} accepted, {} refused\n";

// 다시 읽은 언어 파일 머리의 최상위 필드 수다(format·culture·domain·texts).
constexpr usize AcceptHeaderFields = 4;

// 메시지·파일 내용 조립 버퍼의 처음 크기다(넘치면 allocator로 자란다).
constexpr usize AcceptMessageBytes = 256;
constexpr usize AcceptFileBytes = 4096;

// 확정할 수 있는 항목인지다: 확정 전이거나, 확정했지만 text-sync가 확인을 요청했다.
bool AcceptIsTarget(const TextEntryInspection& entry) noexcept {
    return entry.status == TextEntryStatus::Unaccepted ||
           (entry.status == TextEntryStatus::Current && entry.state == TextCatalogStateNeedsReview);
}

// 거부 상태 넷의 이름이다(거절 까닭).
StringView AcceptRejectedName(TextEntryStatus status) noexcept {
    switch (status) {
    case TextEntryStatus::Rejected:
        return "rejected";
    case TextEntryStatus::Duplicate:
        return "duplicate";
    case TextEntryStatus::UnknownKey:
        return "unknown key";
    case TextEntryStatus::SourceRejected:
        return "source rejected";
    case TextEntryStatus::NoText:
    case TextEntryStatus::Current:
    case TextEntryStatus::Stale:
    case TextEntryStatus::Unaccepted:
        break;
    }

    platform::Fatal("A text-accept refusal names an entry status that is not a rejection");
}

// 경로의 파일 이름에서 `.json5`를 뺀 것이다(언어 파일의 domain과 같아야 한다).
StringView AcceptFileStem(StringView path) noexcept {
    usize start = path.ByteCount();
    while (start > 0 && path.Data()[start - 1] != AcceptPathSeparator) {
        --start;
    }

    StringView name = path.SliceBytes(start, path.ByteCount() - start);
    if (name.EndsWith(TextCatalogFileExtension, StringComparison::CaseSensitive)) {
        name = name.SliceBytes(0, name.ByteCount() - TextCatalogFileExtension.ByteCount());
    }

    return name;
}

// 명령 한 번의 실행이다.
class TextAcceptCommandRun {
public:
    TextAcceptCommandRun(CommandletOutput& output, platform::FileSystem& files) noexcept
        : tool_(AcceptName, AcceptUsageText, output, files), key_(tool_.TextMemory()),
          targets_(tool_.TextMemory()), bytes_(tool_.TextMemory()), document_(tool_.TextMemory()) {
    }

    Result<int32> Run(Span<const StringView> args) noexcept {
        auto parsed = ParseArguments(args);
        if (!parsed || parsed.Value() != TextAcceptCommandSuccess) {
            return parsed;
        }

        if (auto collected = tool_.CollectRoots(); !collected) {
            return tool_.Failed(collected.Error());
        }

        // 루트를 다 찾지 못했으면(오류 줄은 이미 냈다) 원문이 빠졌을 수 있어 확정하지 않는다.
        if (tool_.ScanErrors() != 0) {
            refused_ += tool_.ScanErrors();
        } else if (auto accepted = Accept(); !accepted) {
            return tool_.Failed(accepted.Error());
        }

        if (refused_ != 0) {
            return tool_.Finish(CommandletStream::Error, AcceptEndLine, accepted_, refused_);
        }

        if (auto printed = tool_.Print(CommandletStream::Error, AcceptEndLine, accepted_, refused_);
            !printed) {
            return Result<int32>::Failure(printed.Error());
        }

        return Result<int32>::Success(TextAcceptCommandSuccess);
    }

private:
    // 인자를 읽는다. 사용법 오류면 TextAcceptCommandUsage다.
    Result<int32> ParseArguments(Span<const StringView> args) noexcept {
        bool cultureGiven = false;
        bool keyGiven = false;
        for (const StringView arg : args) {
            bool taken = false;
            auto root = tool_.TakeRootOption(arg, taken);
            if (!root || root.Value() != TextAcceptCommandSuccess) {
                return root;
            }

            if (taken) {
                continue;
            }

            if (arg == AcceptAllOption) {
                if (all_) {
                    return tool_.Usage("--all-unaccepted is given twice");
                }

                all_ = true;
                continue;
            }

            const bool culture =
                arg.StartsWith(AcceptCultureOption, StringComparison::CaseSensitive);
            const bool key = arg.StartsWith(AcceptKeyOption, StringComparison::CaseSensitive);
            if (!culture && !key) {
                return tool_.Usage("unknown argument");
            }

            const StringView prefix = culture ? AcceptCultureOption : AcceptKeyOption;
            const StringView value =
                arg.SliceBytes(prefix.ByteCount(), arg.ByteCount() - prefix.ByteCount());
            if ((culture && cultureGiven) || (key && keyGiven)) {
                return tool_.Usage("an option is given twice");
            }

            if (value.IsEmpty()) {
                return tool_.Usage("an option has an empty value");
            }

            if (key) {
                keyGiven = true;
                if (!IsValidTextKey(value)) {
                    return tool_.Usage("--key is not a text key");
                }

                if (auto assigned = key_.TryAssign(value); !assigned) {
                    return tool_.Failed(assigned.Error());
                }

                continue;
            }

            cultureGiven = true;
            auto tag = CultureTag::Parse(value);
            if (!tag) {
                return tool_.Usage("--culture has an invalid culture tag");
            }

            if (tag.Value().View() == SourceCultureFolder) {
                return tool_.Usage("--culture must not name the source language en");
            }

            culture_ = Move(tag.Value());
        }

        if (!cultureGiven) {
            return tool_.Usage("--culture is required");
        }

        if (keyGiven == all_) {
            return tool_.Usage("give exactly one of --key and --all-unaccepted");
        }

        return tool_.ResolveRoots();
    }

    template <typename... Args>
    Result<void> Report(bool error, const TextEntryInspection& entry, StringView format,
                        const Args&... args) noexcept {
        StringBuilder<AcceptMessageBytes> message(tool_.TextMemory());
        if (auto formatted = message.TryAppendFormat(format, args...); !formatted) {
            return formatted;
        }

        return tool_.PrintDiagnostic(error, inspection_->files[entry.file].View(), entry.line,
                                     entry.column, message.View());
    }

    // 읽고, 대상을 고르고, 검사하고, 파일마다 확정한다.
    Result<void> Accept() noexcept {
        Array<StringView> folders(tool_.TextMemory());
        if (auto listed = tool_.LocalizationFolders(folders); !listed) {
            return listed;
        }

        auto inspected = InspectCultureFiles(
            tool_.Files(), Span<const StringView>(folders.Data(), folders.Size()), culture_);
        if (!inspected) {
            if (inspected.Error() != ErrorCode::AlreadyExists) {
                return Result<void>::Failure(inspected.Error());
            }

            ++refused_;
            return tool_.Print(CommandletStream::Error,
                               "text-accept: error: the source language files could not be "
                               "merged; run text-check to see the conflicting texts\n");
        }

        inspectionStore_ = Move(inspected.Value());
        const TextCatalogInspection& inspection = inspectionStore_;
        inspection_ = &inspectionStore_;
        if (auto reported = ReportDiagnostics(); !reported) {
            return reported;
        }

        if (auto selected = all_ ? SelectAll() : SelectKey(); !selected) {
            return selected;
        }

        if (auto checked = CheckFindings(); !checked) {
            return checked;
        }

        // 파일 순, 파일 안은 키 byte 순이다.
        algo::Sort(targets_.View(), [&inspection](usize left, usize right) noexcept {
            const TextEntryInspection& a = inspection.entries[left];
            const TextEntryInspection& b = inspection.entries[right];
            return a.file != b.file ? a.file < b.file : StringView::CompareBytes(a.key, b.key) < 0;
        });
        usize begin = 0;
        while (begin < targets_.Size()) {
            const usize file = inspection.entries[targets_[begin]].file;
            usize end = begin + 1;
            while (end < targets_.Size() && inspection.entries[targets_[end]].file == file) {
                ++end;
            }

            if (auto accepted = AcceptFile(file, begin, end); !accepted) {
                return accepted;
            }

            begin = end;
        }

        return Result<void>::Success();
    }

    // 읽기 진단을 낸다(종료 코드는 바꾸지 않는다 — text-check 몫).
    Result<void> ReportDiagnostics() noexcept {
        for (const TextCatalogDiagnostic& diagnostic : inspection_->diagnostics) {
            if (auto printed = tool_.PrintDiagnostic(
                    diagnostic.severity == TextCatalogSeverity::Error, diagnostic.file.View(),
                    diagnostic.line, diagnostic.column, diagnostic.message.View());
                !printed) {
                return printed;
            }
        }

        if (inspection_->omittedDiagnostics == 0) {
            return Result<void>::Success();
        }

        return tool_.Print(CommandletStream::Error,
                           "text-accept {}: {} more translation file diagnostics are not shown\n",
                           culture_.View(), inspection_->omittedDiagnostics);
    }

    Result<void> SelectAll() noexcept {
        for (usize index = 0; index < inspection_->entries.Size(); ++index) {
            if (AcceptIsTarget(inspection_->entries[index])) {
                if (auto pushed = targets_.TryPushBack(index); !pushed) {
                    return pushed;
                }
            }
        }

        if (!targets_.IsEmpty()) {
            return Result<void>::Success();
        }

        return tool_.Print(CommandletStream::Output, "text-accept {}: nothing to accept\n",
                           culture_.View());
    }

    // --key의 대상 항목을 고른다. 없으면 까닭(7.7절 순서)을 알리고 거절로 센다.
    Result<void> SelectKey() noexcept {
        const TextEntryInspection* first = nullptr;
        for (usize index = 0; index < inspection_->entries.Size(); ++index) {
            const TextEntryInspection& entry = inspection_->entries[index];
            if (entry.key != key_.View()) {
                continue;
            }

            if (AcceptIsTarget(entry)) {
                return targets_.TryPushBack(index);
            }

            first = first == nullptr ? &entry : first;
        }

        ++refused_;
        const StringView key = key_.View();
        if (first == nullptr) {
            if (!HasSource(key)) {
                return tool_.Print(CommandletStream::Error,
                                   "text-accept: error: text '{}' is not in the source language "
                                   "files\n",
                                   key);
            }

            return tool_.Print(CommandletStream::Error,
                               "text-accept: error: text '{}' has no {} translation\n", key,
                               culture_.View());
        }

        switch (first->status) {
        case TextEntryStatus::NoText:
            return Report(true, *first, "text '{}' has no {} translation", key, culture_.View());
        case TextEntryStatus::Current:
            return Report(true, *first, "text '{}' is already accepted", key);
        case TextEntryStatus::Stale:
            return Report(true, *first,
                          "text '{}' is stale and was not edited; translate it again against the "
                          "new source",
                          key);
        case TextEntryStatus::Rejected:
        case TextEntryStatus::Duplicate:
        case TextEntryStatus::UnknownKey:
        case TextEntryStatus::SourceRejected:
        case TextEntryStatus::Unaccepted:
            break;
        }

        return Report(true, *first, "text '{}' cannot be accepted ({}); see the errors above", key,
                      AcceptRejectedName(first->status));
    }

    // 원문 파일에 그 키가 있는지다(필드 검사에서 거부한 원문 항목도 있는 것으로 본다).
    bool HasSource(StringView key) const noexcept {
        const auto less = [](StringView left, StringView right) noexcept {
            return StringView::CompareBytes(left, right) < 0;
        };
        const usize rejected = algo::LowerBound(inspection_->rejectedSources.View(), key, less);
        if (rejected < inspection_->rejectedSources.Size() &&
            inspection_->rejectedSources[rejected] == key) {
            return true;
        }

        const usize source =
            algo::LowerBound(inspection_->sources.View(), key,
                             [](const TextSourceInspection& text, StringView wanted) noexcept {
                                 return StringView::CompareBytes(text.key, wanted) < 0;
                             });
        return source < inspection_->sources.Size() && inspection_->sources[source].key == key;
    }

    // 대상마다 발견을 낸다. 발견 오류가 있는 대상은 확정하지 않는다(목록에서 뺀다).
    Result<void> CheckFindings() noexcept {
        usize kept = 0;
        for (usize index = 0; index < targets_.Size(); ++index) {
            const TextEntryInspection& entry = inspection_->entries[targets_[index]];
            const StringView file = inspection_->files[entry.file].View();
            for (usize at = entry.firstFinding; at < entry.firstFinding + entry.findingCount;
                 ++at) {
                const TextFindingInspection& finding = inspection_->findings[at];
                if (auto printed = tool_.PrintDiagnostic(
                        finding.severity == TextCatalogSeverity::Error, file, entry.textLine,
                        entry.textColumn, finding.message.View());
                    !printed) {
                    return printed;
                }
            }

            if (entry.findingErrors != 0) {
                ++refused_;
                if (auto reported =
                        Report(true, entry, "text '{}' is not accepted because of the errors above",
                               entry.key);
                    !reported) {
                    return reported;
                }

                continue;
            }

            targets_[kept] = targets_[index];
            ++kept;
        }

        return targets_.TryResize(kept);
    }

    // 파일 하나를 다시 읽어 targets_[begin, end)를 확정하고 한 번 쓴다.
    Result<void> AcceptFile(usize file, usize begin, usize end) noexcept {
        const StringView path = inspection_->files[file].View();
        JsonValue culture;
        JsonValue domain;
        JsonValue texts;
        auto read = ReadBack(path, culture, domain, texts);
        if (!read) {
            return Result<void>::Failure(read.Error());
        }

        // 다시 읽은 text가 검사한 것과 같은 대상만 남긴다.
        usize kept = begin;
        for (usize index = begin; index < end; ++index) {
            const TextEntryInspection& entry = inspection_->entries[targets_[index]];
            const JsonValue value = read.Value() ? texts.Find(entry.key) : JsonValue();
            const JsonValue text = value.IsObject() ? value.Find(TextFileTextField) : JsonValue();
            if (text.IsString() && text.GetString() == entry.text) {
                targets_[kept] = targets_[index];
                ++kept;
                continue;
            }

            ++refused_;
            if (auto reported = Report(true, entry,
                                       "text '{}' changed after it was checked; run text-accept "
                                       "again",
                                       entry.key);
                !reported) {
                return reported;
            }
        }

        if (kept == begin) {
            return Result<void>::Success();
        }

        StringBuilder<AcceptFileBytes> out(tool_.TextMemory());
        if (auto built = BuildFile(culture_.View(), domain.GetString(), texts, begin, kept, out);
            !built) {
            if (built.Error() != ErrorCode::InvalidArgument) {
                return built;
            }

            return RefuseUnwritable(path, begin, kept);
        }

        if (auto written = WriteFile(path, out.View()); !written) {
            return written;
        }

        for (usize index = begin; index < kept; ++index) {
            ++accepted_;
            if (auto printed =
                    tool_.Print(CommandletStream::Output, "accepted {} ({})\n",
                                inspection_->entries[targets_[index]].key, tool_.Shown(path));
                !printed) {
                return printed;
            }
        }

        return Result<void>::Success();
    }

    // 쓸 수 없는 값(NaN·Infinity·너무 깊은 중첩)이 있는 파일의 대상을 거절한다(파일은 그대로).
    Result<void> RefuseUnwritable(StringView path, usize begin, usize end) noexcept {
        if (auto printed = tool_.PrintDiagnostic(
                true, path, 0, 0,
                "the file has a value text-accept cannot write back (NaN, Infinity or nesting "
                "that is too deep); fix it by hand");
            !printed) {
            return printed;
        }

        for (usize index = begin; index < end; ++index) {
            ++refused_;
            const TextEntryInspection& entry = inspection_->entries[targets_[index]];
            if (auto reported = Report(true, entry,
                                       "text '{}' is not accepted because its file cannot be "
                                       "written back",
                                       entry.key);
                !reported) {
                return reported;
            }
        }

        return Result<void>::Success();
    }

    // 언어 파일을 다시 읽는다. 머리가 검사 때 규칙(필드 넷, format 1, culture가 정규화해 이 언어,
    // domain이 파일 이름)을 지키면 참이다(아니면 그 파일의 대상은 모두 바뀐 것으로 본다). 오류:
    // IO·할당 실패.
    Result<bool> ReadBack(StringView path, JsonValue& culture, JsonValue& domain,
                          JsonValue& texts) noexcept {
        bool existed = false;
        if (auto loaded =
                ReadWholeFile(tool_.Files(), path, MaxTextCatalogFileBytes, bytes_, existed);
            !loaded) {
            if (loaded.Error() == ErrorCode::CapacityExceeded) {
                return Result<bool>::Success(false);
            }

            return Result<bool>::Failure(tool_.FailedAt(path, loaded.Error()).Error());
        }

        if (!existed) {
            return Result<bool>::Success(false);
        }

        JsonReadOptions options;
        options.syntax = JsonSyntax::Json5;
        options.maxInputBytes = MaxTextCatalogFileBytes;
        const JsonError parsed = document_.Parse(
            StringView(reinterpret_cast<const char*>(bytes_.Data()), bytes_.Size()), options);
        if (!parsed.Succeeded()) {
            if (parsed.code == JsonErrorCode::OutOfMemory) {
                return Result<bool>::Failure(ErrorCode::OutOfMemory);
            }

            return Result<bool>::Success(false);
        }

        const JsonValue root = document_.Root();
        if (!root.IsObject()) {
            return Result<bool>::Success(false);
        }

        // 검사 때와 같은 머리 규칙이다(그사이 바뀌었으면 그 파일의 대상은 바뀐 것으로 본다).
        const JsonValue format = root.Find(TextFileFormatField);
        culture = root.Find(TextFileCultureField);
        domain = root.Find(TextFileDomainField);
        texts = root.Find(TextFileTextsField);
        if (root.Size() != AcceptHeaderFields || format.Type() != JsonType::Integer ||
            !culture.IsString() || !domain.IsString() || !texts.IsObject()) {
            return Result<bool>::Success(false);
        }

        auto number = format.TryGetInt64();
        auto tag = CultureTag::Parse(culture.GetString());
        const bool usable = number && number.Value() == TextCatalogFileFormat && tag &&
                            tag.Value().View() == culture_.View() &&
                            domain.GetString() == AcceptFileStem(path);
        return Result<bool>::Success(usable);
    }

    // targets_[begin, end)인 항목을 확정한 파일 내용을 out에 만든다(text-sync와 같은 모양).
    Result<void> BuildFile(StringView culture, StringView domain, JsonValue texts, usize begin,
                           usize end, StringBuilderBase& out) noexcept {
        Array<usize> order(tool_.TextMemory());
        if (auto sized = order.TryResize(texts.Size()); !sized) {
            return sized;
        }

        for (usize index = 0; index < order.Size(); ++index) {
            order[index] = index;
        }

        algo::Sort(order.View(), [&texts](usize left, usize right) noexcept {
            return StringView::CompareBytes(texts.KeyAt(left), texts.KeyAt(right)) < 0;
        });

        JsonWriterOptions options;
        options.mode = JsonNumberMode::Preserve;
        JsonWriter writer(out, options);
        if (auto begun = BeginTextFile(writer, culture, domain, TextFileTextsField); !begun) {
            return begun;
        }

        for (const usize index : order) {
            const StringView key = texts.KeyAt(index);
            const JsonValue value = texts.ValueAt(index);
            if (auto written = writer.Key(key); !written) {
                return written;
            }

            if (!value.IsObject()) {
                if (auto written = writer.Value(value); !written) {
                    return written;
                }

                continue;
            }

            usize target = IndexNone;
            for (usize at = begin; at < end; ++at) {
                target = inspection_->entries[targets_[at]].key == key ? targets_[at] : target;
            }

            if (auto written = WriteEntry(writer, value, target); !written) {
                return written;
            }
        }

        return EndTextFile(writer);
    }

    // 항목 객체 하나를 쓴다. target이 IndexNone이 아니면 확정 필드 셋을 바꿔 쓴다.
    Result<void> WriteEntry(JsonWriter& writer, JsonValue value, usize target) noexcept {
        if (auto written = writer.BeginObject(); !written) {
            return written;
        }

        const Span<const StringView> order(TextLanguageFieldOrder);
        if (target == IndexNone) {
            if (auto written =
                    WriteTextEntryFields(writer, value, order, Span<const TextFieldOverride>(),
                                         Span<const StringView>(), tool_.TextMemory());
                !written) {
                return written;
            }

            return writer.EndObject();
        }

        const TextEntryInspection& entry = inspection_->entries[target];
        if (entry.source == IndexNone) {
            platform::Fatal("A text-accept target has no source entry");
        }

        const TextAcceptance hash = TextAcceptanceHash(entry.text);
        const TextFieldOverride accepted[] = {
            {TextFileTranslatedFromField, inspection_->sources[entry.source].source},
            {TextFileStateField, TextCatalogStateTranslated},
            {TextFileAcceptedField, hash.View()}};
        if (auto written =
                WriteTextEntryFields(writer, value, order, Span<const TextFieldOverride>(accepted),
                                     Span<const StringView>(), tool_.TextMemory());
            !written) {
            return written;
        }

        return writer.EndObject();
    }

    // path를 bytes로 바꾼다(같은 폴더의 임시 파일을 거쳐 바꿔 넣는다).
    Result<void> WriteFile(StringView path, StringView bytes) noexcept {
        usize slash = path.ByteCount();
        while (slash > 0 && path.Data()[slash - 1] != AcceptPathSeparator) {
            --slash;
        }

        if (slash == 0) {
            platform::Fatal("A translation file path read by text-accept has no folder");
        }

        const StringView directory = path.SliceBytes(0, slash - 1);
        const StringView name = path.SliceBytes(slash, path.ByteCount() - slash);
        auto written = WriteFileAtomically(
            tool_.Files(), tool_.TextMemory(), directory, name,
            Span<const uint8>(reinterpret_cast<const uint8*>(bytes.Data()), bytes.ByteCount()));
        if (!written) {
            return tool_.FailedAt(path, written.Error());
        }

        if (!written.Value().notDurable) {
            return Result<void>::Success();
        }

        return tool_.PrintDiagnostic(false, path, 0, 0,
                                     "the file was replaced, but the folder update could not be "
                                     "confirmed as durable");
    }

    TextToolCommand tool_;
    CultureTag culture_;
    String key_;
    bool all_ = false;
    // 이번 실행의 검사 결과와 그것을 가리키는 포인터다(Accept가 채운다 — 뷰는 결과의 storage).
    TextCatalogInspection inspectionStore_;
    const TextCatalogInspection* inspection_ = nullptr;
    // 확정할 항목(inspection_->entries 색인)이다.
    Array<usize> targets_;
    Array<uint8> bytes_;
    JsonDocument document_;
    usize accepted_ = 0;
    usize refused_ = 0;
};

} // namespace

Result<int32> RunTextAcceptCommand(void* context, Span<const StringView> args,
                                   CommandletOutput& output) noexcept {
    if (output.write == nullptr) {
        return Result<int32>::Failure(ErrorCode::InvalidArgument);
    }

    platform::FileSystem& files = context != nullptr ? *static_cast<platform::FileSystem*>(context)
                                                     : platform::PhysicalFileSystem();
    TextAcceptCommandRun run(output, files);
    return run.Run(args);
}

} // namespace rocks

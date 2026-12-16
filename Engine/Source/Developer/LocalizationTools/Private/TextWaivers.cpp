#include "TextWaivers.h"

#include "SourceLiteralText.h"

#include <Core/Algorithms.h>
#include <Core/FileRead.h>
#include <Core/Text/Json.h>
#include <Core/Text/StringBuilder.h>
#include <Localization/MetadataTextId.h>
#include <Localization/TextKey.h>

namespace rocks {

namespace {

constexpr StringView WaiverFormatField = "format";
constexpr StringView WaiverCultureField = "culture";
constexpr StringView WaiverListField = "waivers";
constexpr StringView WaiverRevisionField = "sourceRevision";
constexpr StringView WaiverTranslationField = "translation";
constexpr StringView WaiverReasonField = "reason";

// 소문자 16진수 글자와 글자 하나가 담는 bit 수다.
constexpr char WaiverHexDigits[] = "0123456789abcdef";
constexpr uint32 WaiverHexDigitBits = 4;
constexpr uint64 WaiverHexDigitMask = 0xf;
constexpr uint64 WaiverHexLetterBase = 10;

// 파일 전체 진단의 자리다(줄·열 없음).
constexpr uint32 WaiverWholeFile = 0;

// 메시지 조립 버퍼의 처음 크기다(넘치면 allocator로 자란다).
constexpr usize WaiverMessageBytes = 256;

// reason에 공백 아닌 글자가 있는지다(잘못된 UTF-8은 JSON 읽기가 이미 거부했다).
bool WaiverHasWords(StringView reason) noexcept {
    auto points = reason.TryCodePoints();
    if (!points) {
        return false;
    }

    for (const char32_t point : points.Value()) {
        if (!IsSourceSpace(point)) {
            return true;
        }
    }

    return false;
}

// 소문자 16진수 글자 하나의 값이다(아니면 거짓).
bool WaiverHexValue(char c, uint64& digit) noexcept {
    if (c >= '0' && c <= '9') {
        digit = uint64(c - '0');
        return true;
    }

    if (c >= 'a' && c <= 'f') {
        digit = uint64(c - 'a') + WaiverHexLetterBase;
        return true;
    }

    return false;
}

// 키와 종류를 읽은 승인 항목이다. usable이 거짓이면 진단을 이미 냈고 두 자리 판정에만 든다.
struct WaiverItem {
    TextWaiver waiver;
    bool usable = true;
};

// (키 byte, 종류) 순이다.
bool WaiverSameKindLess(const WaiverItem& left, const WaiverItem& right) noexcept {
    if (const int compared =
            StringView::CompareBytes(left.waiver.key.View(), right.waiver.key.View());
        compared != 0) {
        return compared < 0;
    }

    return uint32(left.waiver.issue) < uint32(right.waiver.issue);
}

// (키 byte, 종류, 파일, 자리) 순이다 — 두 자리 진단이 루트 순으로 나오게.
bool WaiverItemLess(const WaiverItem& left, const WaiverItem& right) noexcept {
    if (WaiverSameKindLess(left, right) || WaiverSameKindLess(right, left)) {
        return WaiverSameKindLess(left, right);
    }

    if (left.waiver.file != right.waiver.file) {
        return left.waiver.file < right.waiver.file;
    }

    return left.waiver.line != right.waiver.line ? left.waiver.line < right.waiver.line
                                                 : left.waiver.column < right.waiver.column;
}

class WaiverReader {
public:
    WaiverReader(platform::FileSystem& files, TextWaiverSet& out) noexcept
        : files_(files), out_(out), document_(TextAllocator()), bytes_(TextAllocator()),
          items_(TextAllocator()) {
    }

    // 루트마다 언어 폴더의 Waivers, 그 Meta 하위 폴더의 Waivers, 그 Assets 하위 폴더의 Waivers를
    // 읽는다(7.7절 "LZ5a2c1 구현 규칙"·"LZ5c3b2 구현 규칙" — 한 집합으로 합친다. 같은 (키, 종류)가
    // 두 자리면 두 자리 규칙이 막는다).
    Result<void> Read(Span<const StringView> folders, const CultureTag& culture) noexcept {
        constexpr TextCatalogScope Scopes[] = {TextCatalogScope::Code, TextCatalogScope::Metadata,
                                               TextCatalogScope::Assets};
        for (const StringView folder : folders) {
            for (const TextCatalogScope scope : Scopes) {
                if (auto read = ReadOne(folder, culture, scope); !read) {
                    return read;
                }
            }
        }

        return Finish();
    }

private:
    // folder의 언어 폴더(scope가 Metadata·Assets면 그 하위 폴더) Waivers 파일 하나를 읽는다. 없으면
    // 건너뛴다.
    Result<void> ReadOne(StringView folder, const CultureTag& culture,
                         TextCatalogScope scope) noexcept {
        String path(TextAllocator());
        if (auto built = BuildPath(folder, culture.View(), scope, path); !built) {
            return built;
        }

        bool existed = false;
        bool tooLarge = false;
        if (auto loaded =
                ReadWholeFile(files_, path.View(), MaxTextCatalogFileBytes, bytes_, existed);
            !loaded) {
            if (loaded.Error() != ErrorCode::CapacityExceeded) {
                out_.failedPath = Move(path);
                return loaded;
            }

            tooLarge = true;
        }

        if (!tooLarge && !existed) {
            return Result<void>::Success();
        }

        const usize file = out_.files.Size();
        if (auto pushed = out_.files.TryPushBack(Move(path)); !pushed) {
            return pushed;
        }

        if (tooLarge) {
            return Diagnose(file, WaiverWholeFile, WaiverWholeFile,
                            "the file is larger than {} bytes", MaxTextCatalogFileBytes);
        }

        scope_ = scope;
        return ReadFile(file, culture);
    }

    static Result<void> BuildPath(StringView folder, StringView culture, TextCatalogScope scope,
                                  String& path) noexcept {
        const StringView subfolder = TextCatalogScopeFolder(scope);
        const StringView separator = subfolder.IsEmpty() ? StringView() : StringView("/");
        const StringView parts[] = {folder,
                                    "/",
                                    culture,
                                    separator,
                                    subfolder,
                                    "/",
                                    TextCatalogWaiversStem,
                                    TextCatalogFileExtension};
        path.Clear();
        for (const StringView part : parts) {
            if (auto appended = path.TryAppend(part); !appended) {
                return appended;
            }
        }

        return Result<void>::Success();
    }

    // 진단 하나를 담는다(상한을 넘으면 세기만 한다).
    template <typename... Args>
    Result<void> Diagnose(usize file, uint32 line, uint32 column, StringView format,
                          const Args&... args) noexcept {
        if (out_.diagnostics.Size() >= MaxTextCatalogDiagnostics) {
            ++out_.omittedDiagnostics;
            return Result<void>::Success();
        }

        TextCatalogDiagnostic diagnostic;
        diagnostic.severity = TextCatalogSeverity::Error;
        diagnostic.line = line;
        diagnostic.column = column;
        if (auto assigned = diagnostic.file.TryAssign(out_.files[file].View()); !assigned) {
            return assigned;
        }

        StringBuilder<WaiverMessageBytes> message(TextAllocator());
        if (auto formatted = message.TryAppendFormat(format, args...); !formatted) {
            return formatted;
        }

        if (auto assigned = diagnostic.message.TryAssign(message.View()); !assigned) {
            return assigned;
        }

        return out_.diagnostics.TryPushBack(Move(diagnostic));
    }

    template <typename... Args>
    Result<void> DiagnoseAt(usize file, JsonPosition position, StringView format,
                            const Args&... args) noexcept {
        return Diagnose(file, position.line, position.column, format, args...);
    }

    Result<void> ReadFile(usize file, const CultureTag& culture) noexcept {
        JsonReadOptions options;
        options.syntax = JsonSyntax::Json5;
        options.maxInputBytes = MaxTextCatalogFileBytes;
        const JsonError parsed = document_.Parse(
            StringView(reinterpret_cast<const char*>(bytes_.Data()), bytes_.Size()), options);
        if (!parsed.Succeeded()) {
            if (parsed.code == JsonErrorCode::OutOfMemory) {
                return Result<void>::Failure(ErrorCode::OutOfMemory);
            }

            return DiagnoseAt(file, parsed.position, "invalid JSON5: {}",
                              StringView(JsonErrorMessage(parsed.code, JsonSyntax::Json5)));
        }

        JsonValue list;
        auto header = ReadHeader(file, culture, list);
        if (!header) {
            return Result<void>::Failure(header.Error());
        }

        if (!header.Value()) {
            return Result<void>::Success();
        }

        for (usize index = 0; index < list.Size(); ++index) {
            if (auto entry = ReadKey(file, list.KeyAt(index), list.ValueAt(index)); !entry) {
                return entry;
            }
        }

        return Result<void>::Success();
    }

    // 파일 머리를 본다. 쓸 수 있으면 참이고 list가 승인 객체다.
    Result<bool> ReadHeader(usize file, const CultureTag& culture, JsonValue& list) noexcept {
        const JsonValue root = document_.Root();
        if (!root.IsObject()) {
            if (auto reported = DiagnoseAt(file, root.Position(),
                                           "a waiver file must be an object with 'format', "
                                           "'culture' and 'waivers'");
                !reported) {
                return Result<bool>::Failure(reported.Error());
            }

            return Result<bool>::Success(false);
        }

        bool usable = true;
        JsonValue format;
        JsonValue cultureValue;
        for (usize index = 0; index < root.Size(); ++index) {
            const StringView key = root.KeyAt(index);
            const JsonValue value = root.ValueAt(index);
            if (key == WaiverFormatField) {
                format = value;
            } else if (key == WaiverCultureField) {
                cultureValue = value;
            } else if (key == WaiverListField) {
                list = value;
            } else {
                usable = false;
                if (auto reported =
                        DiagnoseAt(file, value.Position(), "unknown file field '{}'", key);
                    !reported) {
                    return Result<bool>::Failure(reported.Error());
                }
            }
        }

        const StringView names[] = {WaiverFormatField, WaiverCultureField, WaiverListField};
        const JsonValue* values[] = {&format, &cultureValue, &list};
        for (usize index = 0; index < sizeof(names) / sizeof(names[0]); ++index) {
            if (!values[index]->IsValid()) {
                usable = false;
                if (auto reported =
                        DiagnoseAt(file, root.Position(), "missing file field '{}'", names[index]);
                    !reported) {
                    return Result<bool>::Failure(reported.Error());
                }
            }
        }

        if (format.IsValid()) {
            auto number = format.Type() == JsonType::Integer
                              ? format.TryGetInt64()
                              : Result<int64>::Failure(ErrorCode::InvalidArgument);
            if (!number || number.Value() != TextCatalogFileFormat) {
                usable = false;
                if (auto reported = DiagnoseAt(file, format.Position(), "'format' must be {}",
                                               TextCatalogFileFormat);
                    !reported) {
                    return Result<bool>::Failure(reported.Error());
                }
            }
        }

        if (cultureValue.IsValid()) {
            auto tag = cultureValue.IsString()
                           ? CultureTag::Parse(cultureValue.GetString())
                           : Result<CultureTag>::Failure(ErrorCode::InvalidArgument);
            if (!tag || tag.Value().View() != culture.View()) {
                usable = false;
                if (auto reported =
                        DiagnoseAt(file, cultureValue.Position(),
                                   "'culture' must be the folder culture '{}'", culture.View());
                    !reported) {
                    return Result<bool>::Failure(reported.Error());
                }
            }
        }

        if (list.IsValid() && !list.IsObject()) {
            usable = false;
            if (auto reported =
                    DiagnoseAt(file, list.Position(), "'waivers' must be an object of text keys");
                !reported) {
                return Result<bool>::Failure(reported.Error());
            }
        }

        return Result<bool>::Success(usable);
    }

    // 키 하나의 승인들을 읽는다.
    Result<void> ReadKey(usize file, StringView key, const JsonValue& kinds) noexcept {
        // 키 규칙은 폴더를 따른다(Meta·Assets는 TextId 표준형, 언어 폴더는 코드 문구 키).
        if (scope_ == TextCatalogScope::Metadata && !TryParseMetadataTextKey(key)) {
            return DiagnoseAt(file, kinds.Position(),
                              "the waiver key '{}' is not a metadata text id in the standard form",
                              key);
        }

        if (scope_ == TextCatalogScope::Assets && !TryParseMetadataTextKey(key)) {
            return DiagnoseAt(file, kinds.Position(),
                              "the waiver key '{}' is not an asset text id in the standard form",
                              key);
        }

        if (scope_ == TextCatalogScope::Code && !IsValidTextKey(key)) {
            return DiagnoseAt(file, kinds.Position(), "the waiver key '{}' is not a text key", key);
        }

        if (!kinds.IsObject()) {
            return DiagnoseAt(file, kinds.Position(),
                              "the waivers of '{}' must be an object of finding kinds", key);
        }

        if (kinds.Size() == 0) {
            return DiagnoseAt(file, kinds.Position(),
                              "the waivers of '{}' name no finding kind; remove the key or "
                              "name a warning",
                              key);
        }

        for (usize index = 0; index < kinds.Size(); ++index) {
            if (auto read = ReadKind(file, key, kinds.KeyAt(index), kinds.ValueAt(index)); !read) {
                return read;
            }
        }

        return Result<void>::Success();
    }

    // (키, 종류) 승인 하나를 읽는다. 종류를 읽었으면 오류가 있어도 자리로 담는다(쓸 수 없음 표시).
    Result<void> ReadKind(usize file, StringView key, StringView kind,
                          const JsonValue& value) noexcept {
        const JsonPosition position = value.Position();
        TranslatedTextIssue issue = TranslatedTextIssue::InvalidUtf8;
        if (!TryParseTranslatedTextIssue(kind, issue)) {
            return DiagnoseAt(file, position, "the waiver of '{}' names an unknown finding '{}'",
                              key, kind);
        }

        WaiverItem item;
        TextWaiver& waiver = item.waiver;
        if (auto assigned = waiver.key.TryAssign(key); !assigned) {
            return assigned;
        }

        waiver.issue = issue;
        waiver.scope = scope_;
        waiver.file = file;
        waiver.line = position.line;
        waiver.column = position.column;
        if (auto checked = ReadFields(file, key, kind, value, item); !checked) {
            return checked;
        }

        return items_.TryPushBack(Move(item));
    }

    // 승인 항목의 종류 무게와 필드를 본다. 오류마다 진단을 내고 item.usable을 거짓으로 둔다.
    Result<void> ReadFields(usize file, StringView key, StringView kind, const JsonValue& value,
                            WaiverItem& item) noexcept {
        const JsonPosition position = value.Position();
        if (TranslatedTextIssueSeverity(item.waiver.issue) == TextCatalogSeverity::Error) {
            item.usable = false;
            return DiagnoseAt(file, position,
                              "the waiver of '{}' names '{}', an error; errors cannot be waived",
                              key, kind);
        }

        if (!value.IsObject()) {
            item.usable = false;
            return DiagnoseAt(file, position,
                              "the waiver of '{}' {} must be an object with 'sourceRevision', "
                              "'translation' and 'reason'",
                              key, kind);
        }

        bool revisionSeen = false;
        bool translationSeen = false;
        bool reasonSeen = false;
        for (usize index = 0; index < value.Size(); ++index) {
            const StringView field = value.KeyAt(index);
            const JsonValue fieldValue = value.ValueAt(index);
            StringView problem;
            if (field == WaiverRevisionField) {
                revisionSeen = true;
                if (!fieldValue.IsString() ||
                    !ParseTextWaiverRevision(fieldValue.GetString(), item.waiver.sourceRevision)) {
                    problem = "needs 'sourceRevision' as 16 lowercase hexadecimal digits";
                }
            } else if (field == WaiverTranslationField) {
                translationSeen = true;
                if (!fieldValue.IsString() ||
                    !ParseTextAcceptance(fieldValue.GetString(), item.waiver.translation)) {
                    problem = "needs 'translation' as 8 lowercase hexadecimal digits";
                }
            } else if (field == WaiverReasonField) {
                reasonSeen = true;
                if (!fieldValue.IsString() || !WaiverHasWords(fieldValue.GetString())) {
                    problem = "needs a 'reason' with words";
                } else if (auto assigned = item.waiver.reason.TryAssign(fieldValue.GetString());
                           !assigned) {
                    return assigned;
                }
            } else {
                item.usable = false;
                if (auto reported = DiagnoseAt(file, fieldValue.Position(),
                                               "the waiver of '{}' {} has unknown field '{}'", key,
                                               kind, field);
                    !reported) {
                    return reported;
                }

                continue;
            }

            if (problem.IsEmpty()) {
                continue;
            }

            item.usable = false;
            if (auto reported = DiagnoseAt(file, fieldValue.Position(), "the waiver of '{}' {} {}",
                                           key, kind, problem);
                !reported) {
                return reported;
            }
        }

        const bool seen[] = {revisionSeen, translationSeen, reasonSeen};
        const StringView fields[] = {WaiverRevisionField, WaiverTranslationField,
                                     WaiverReasonField};
        for (usize index = 0; index < sizeof(seen) / sizeof(seen[0]); ++index) {
            if (seen[index]) {
                continue;
            }

            item.usable = false;
            if (auto reported = DiagnoseAt(file, position, "the waiver of '{}' {} has no '{}'", key,
                                           kind, fields[index]);
                !reported) {
                return reported;
            }
        }

        return Result<void>::Success();
    }

    // 항목을 정렬하고 두 자리에 있는 (키, 종류)를 진단하고 뺀다. 한 자리이고 쓸 수 있는 것만
    // 담는다.
    Result<void> Finish() noexcept {
        algo::Sort(items_.View(), WaiverItemLess);
        usize begin = 0;
        while (begin < items_.Size()) {
            usize end = begin + 1;
            while (end < items_.Size() && !WaiverSameKindLess(items_[begin], items_[end])) {
                ++end;
            }

            if (end - begin == 1) {
                if (items_[begin].usable) {
                    if (auto pushed = out_.waivers.TryPushBack(Move(items_[begin].waiver));
                        !pushed) {
                        return pushed;
                    }
                }

                begin = end;
                continue;
            }

            // 자리마다 한 줄이라 다른 파일 경로는 그 줄이 보여 준다.
            for (usize index = begin; index < end; ++index) {
                const TextWaiver& waiver = items_[index].waiver;
                if (auto reported = Diagnose(waiver.file, waiver.line, waiver.column,
                                             "the waiver of '{}' {} is in {} Waivers.json5 "
                                             "places; none of them is used",
                                             waiver.key.View(),
                                             TranslatedTextIssueName(waiver.issue), end - begin);
                    !reported) {
                    return reported;
                }
            }

            begin = end;
        }

        return Result<void>::Success();
    }

    platform::FileSystem& files_;
    TextWaiverSet& out_;
    JsonDocument document_;
    Array<uint8> bytes_;
    Array<WaiverItem> items_;
    // 지금 읽는 파일의 범위다(키 규칙).
    TextCatalogScope scope_ = TextCatalogScope::Code;
};

} // namespace

bool ParseTextWaiverRevision(StringView text, uint64& out) noexcept {
    if (text.ByteCount() != TextWaiverRevisionChars) {
        return false;
    }

    uint64 value = 0;
    for (const char c : text) {
        uint64 digit = 0;
        if (!WaiverHexValue(c, digit)) {
            return false;
        }

        value = (value << WaiverHexDigitBits) | digit;
    }

    out = value;
    return true;
}

bool ParseTextAcceptance(StringView text, TextAcceptance& out) noexcept {
    if (text.ByteCount() != TextAcceptanceHashChars) {
        return false;
    }

    for (usize index = 0; index < TextAcceptanceHashChars; ++index) {
        uint64 digit = 0;
        if (!WaiverHexValue(text.Data()[index], digit)) {
            return false;
        }

        out.hex[index] = text.Data()[index];
    }

    return true;
}

TextWaiverRevision FormatTextWaiverRevision(uint64 revision) noexcept {
    TextWaiverRevision text;
    for (usize index = 0; index < TextWaiverRevisionChars; ++index) {
        const uint32 shift = uint32(TextWaiverRevisionChars - 1 - index) * WaiverHexDigitBits;
        text.hex[index] = WaiverHexDigits[(revision >> shift) & WaiverHexDigitMask];
    }

    return text;
}

usize TextWaiverSet::Find(StringView key, TranslatedTextIssue issue) const noexcept {
    const usize position = algo::LowerBound(
        waivers.View(), key, [issue](const TextWaiver& waiver, StringView wanted) noexcept {
            const int compared = StringView::CompareBytes(waiver.key.View(), wanted);
            return compared != 0 ? compared < 0 : uint32(waiver.issue) < uint32(issue);
        });
    if (position < waivers.Size() && waivers[position].key.View() == key &&
        waivers[position].issue == issue) {
        return position;
    }

    return IndexNone;
}

Result<void> ReadTextWaivers(platform::FileSystem& files,
                             Span<const StringView> localizationFolders, const CultureTag& culture,
                             TextWaiverSet& out) noexcept {
    out.files.Clear();
    out.waivers.Clear();
    out.diagnostics.Clear();
    out.omittedDiagnostics = 0;
    out.failedPath.Clear();
    if (culture.View().IsEmpty() || culture.View() == SourceCultureFolder) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    WaiverReader reader(files, out);
    return reader.Read(localizationFolders, culture);
}

} // namespace rocks

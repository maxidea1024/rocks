#include <LocalizationTools/TextSync.h>

#include <Core/Algorithms.h>
#include <Core/AtomicFileWrite.h>
#include <Core/FileError.h>
#include <Core/FileRead.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Text/Json.h>
#include <Core/Text/NameComponent.h>
#include <Core/Text/StringBuilder.h>
#include <Core/Time/DateTime.h>
#include <Localization/CultureTag.h>
#include <Localization/MetadataTextId.h>
#include <Localization/Text.h>
#include <Localization/TextKey.h>
#include <Localization/TextMemory.h>
#include <Localization/TextPattern.h>
#include <Localization/TextPatternOutline.h>
#include <TextCatalog/CatalogFiles.h>
#include <TextCatalog/TranslatedTextCheck.h>

#include "TextFileWriting.h"

namespace rocks {

namespace {

// 파일 머리·항목 필드 이름이다(7.2절).
constexpr StringView SyncFormatField = TextFileFormatField;
constexpr StringView SyncCultureField = TextFileCultureField;
constexpr StringView SyncDomainField = TextFileDomainField;
constexpr StringView SyncTextsField = TextFileTextsField;
constexpr StringView SyncSourceField = "source";
constexpr StringView SyncNoteField = "note";
constexpr StringView SyncArgsField = "args";
constexpr StringView SyncMaxCharsField = "maxChars";
constexpr StringView SyncContextField = "context";
constexpr StringView SyncAssetField = "asset";
constexpr StringView SyncFieldField = "field";
constexpr StringView SyncTextField = TextFileTextField;
constexpr StringView SyncTranslatedFromField = TextFileTranslatedFromField;
constexpr StringView SyncStateField = TextFileStateField;
constexpr StringView SyncAcceptedField = TextFileAcceptedField;
constexpr StringView SyncDateField = "date";
constexpr StringView SyncStateNeedsReview = TextCatalogStateNeedsReview;

// 언어 파일 머리 필드 수(format·culture·domain·texts)와 Retired 머리 필드 수(format·culture·
// retired)다.
constexpr usize SyncLanguageHeaderFields = 4;
constexpr usize SyncRetiredHeaderFields = 3;

// Retired 항목은 source·date 다음 언어 항목 순서다(새로 옮긴 항목과 남은 항목이 같은 순서).
constexpr StringView SyncRetiredFieldOrder[] = {SyncSourceField, SyncDateField,
                                                SyncTextField,   SyncTranslatedFromField,
                                                SyncStateField,  SyncAcceptedField};
// 새로 옮길 때 언어 항목에서 쓰지 않는 필드다(Retired가 정한 값으로 바꾼다).
constexpr StringView SyncRetiredOwnFields[] = {SyncSourceField, SyncDateField};

// 날짜 `YYYY-MM-DD`의 길이·`-` 자리다.
constexpr usize SyncDateBytes = 10;
constexpr usize SyncDateFirstDash = 4;
constexpr usize SyncDateSecondDash = 7;
constexpr int32 SyncDecimalRadix = 10;

// 파일 전체 진단의 위치다.
constexpr JsonPosition SyncWholeFile{0, 0, 0};

// 경로·진단 메시지·파일 내용 조립 버퍼의 처음 크기다(넘치면 allocator로 자란다).
constexpr usize SyncPathBytes = 256;
constexpr usize SyncMessageBytes = 256;
constexpr usize SyncFileBytes = 4096;

// 찾지 못한 색인이다.
constexpr usize SyncNotFound = IndexNone;

// 숫자 byte 열의 값이다(모두 숫자인지는 호출자가 본다).
int32 SyncDigits(StringView digits) noexcept {
    int32 value = 0;
    for (usize index = 0; index < digits.ByteCount(); ++index) {
        value = value * SyncDecimalRadix + static_cast<int32>(digits.Data()[index] - '0');
    }

    return value;
}

} // namespace

bool IsValidTextSyncDate(StringView date) noexcept {
    if (date.ByteCount() != SyncDateBytes) {
        return false;
    }

    for (usize index = 0; index < SyncDateBytes; ++index) {
        const char c = date.Data()[index];
        const bool dash = index == SyncDateFirstDash || index == SyncDateSecondDash;
        if (dash ? c != '-' : (c < '0' || c > '9')) {
            return false;
        }
    }

    const int32 year = SyncDigits(date.SliceBytes(0, SyncDateFirstDash));
    const int32 month = SyncDigits(
        date.SliceBytes(SyncDateFirstDash + 1, SyncDateSecondDash - SyncDateFirstDash - 1));
    const int32 day =
        SyncDigits(date.SliceBytes(SyncDateSecondDash + 1, SyncDateBytes - SyncDateSecondDash - 1));
    return static_cast<bool>(DateTime::TryFromDate(year, month, day));
}

namespace {

// 경로의 마지막 이름에서 `.json5`를 뺀 것이다.
StringView SyncFileStem(StringView path) noexcept {
    usize start = 0;
    for (usize index = 0; index < path.ByteCount(); ++index) {
        if (path.Data()[index] == '/' || path.Data()[index] == '\\') {
            start = index + 1;
        }
    }

    StringView name = path.SliceBytes(start, path.ByteCount() - start);
    if (name.EndsWith(TextCatalogFileExtension, StringComparison::CaseSensitive)) {
        name = name.SliceBytes(0, name.ByteCount() - TextCatalogFileExtension.ByteCount());
    }

    return name;
}

// 예약 파일 이름이다(대소문자를 가리지 않는 파일 시스템에서 같은 파일이 되므로 대소문자 무시).
bool SyncIsReservedStem(StringView stem) noexcept {
    return EqualsIgnoringAsciiCase(stem, TextCatalogRetiredStem) ||
           EqualsIgnoringAsciiCase(stem, TextCatalogWaiversStem);
}

// 정렬한 목록에서 value와 같은 원소 범위 [first, last)다.
template <typename T, typename KeyOf>
void SyncEqualRange(Span<const T> sorted, StringView value, KeyOf keyOf, usize& first,
                    usize& last) noexcept {
    usize low = 0;
    usize high = sorted.Size();
    while (low < high) {
        const usize middle = low + (high - low) / 2;
        if (StringView::CompareBytes(keyOf(sorted[middle]), value) < 0) {
            low = middle + 1;
        } else {
            high = middle;
        }
    }

    first = low;
    high = sorted.Size();
    while (low < high) {
        const usize middle = low + (high - low) / 2;
        if (StringView::CompareBytes(keyOf(sorted[middle]), value) <= 0) {
            low = middle + 1;
        } else {
            high = middle;
        }
    }

    last = low;
}

// 객체 값의 문자열 필드다(없거나 문자열이 아니면 빈 값과 거짓).
bool SyncStringField(JsonValue object, StringView name, StringView& out) noexcept {
    out = StringView();
    if (!object.IsValid() || !object.IsObject()) {
        return false;
    }

    const JsonValue value = object.Find(name);
    if (!value.IsValid() || !value.IsString()) {
        return false;
    }

    out = value.GetString();
    return true;
}

// 모은 문구의 쓰인 자리 하나다(roots의 색인).
struct SyncUse {
    usize root = 0;
    usize domain = 0;
    usize text = 0;
};

// 루트 하나가 갖는 키 하나다(입력 문자열을 빌린다).
struct SyncKey {
    StringView key;
    StringView source;
    StringView note;
    uint32 maxChars = 0;
    // 메타데이터 문구의 사람이 읽는 경로다(코드 문구는 비어 있다).
    StringView context;
    // 에셋 문구의 에셋과 자리다(다른 범위는 비어 있다).
    StringView asset;
    StringView field;
    StringView domain;
    // domain의 쓰임이다(코드 문구만 뜻이 있다).
    TextDomainUse use = TextDomainUse::Game;
};

// 옛 원문 언어 파일의 키 하나다(문서를 빌린다).
struct SyncOldKey {
    StringView key;
    StringView source;
    StringView domain;
};

// Retired 항목의 원문과 색인이다(원문 순으로 정렬해 되살리기 후보를 센다).
struct SyncRetiredSource {
    StringView source;
    usize index = 0;
};

// 언어 파일·Retired 파일의 항목 하나다.
struct SyncEntry {
    StringView key;
    JsonValue value;
    usize file = 0;
    JsonPosition position;
    bool consumed = false;
};

// 쓸 항목 하나다. value가 무효면 `{state: "new"}`다. state가 비어 있지 않으면 그 값으로 바꾼다.
struct SyncOutEntry {
    StringView key;
    StringView domain;
    JsonValue value;
    StringView state;
    // Retired에서 되살린 항목이다(source·date를 쓰지 않는다).
    bool revived = false;
};

// 새로 Retired로 옮길 항목이다.
struct SyncRetiredOut {
    StringView key;
    StringView source;
    JsonValue value;
    bool fresh = false;
};

// 쓸 파일 하나(경로와 내용)다.
struct SyncPlannedFile {
    SyncPlannedFile() noexcept
        : directory(TextAllocator()), name(TextAllocator()), bytes(TextAllocator()) {
    }

    String directory;
    String name;
    Array<uint8> bytes;
};

// 범위 하나(코드 문구, `Meta` 하위 폴더의 메타데이터 문구 — 7.3절 "LZ5a2a 구현 규칙", `Assets`
// 하위 폴더의 에셋 문구 — "LZ5c3a 구현 규칙")의 동기화다. Plan이 모든 루트를 계획하고, 호출자가
// 모든 범위에 오류가 없을 때 모든 범위의 ApplyWrites 뒤 ApplyRemovals를 부른다.
class SyncRun {
public:
    SyncRun(platform::FileSystem& files, Span<const TextSyncRoot> roots, StringView date,
            TextSyncMode mode, TextSyncScope scope, TextSyncResult& out) noexcept
        : allocator_(TextAllocator()), files_(files), roots_(roots), date_(date), mode_(mode),
          scope_(scope), out_(out), keys_(allocator_), keyRoots_(allocator_),
          documents_(allocator_), paths_(allocator_), planned_(allocator_), removals_(allocator_),
          bytes_(allocator_), assetKeys_(allocator_), metadataKeys_(allocator_) {
    }

    Result<void> Plan() noexcept {
        if (auto merged = Merge(); !merged) {
            return merged;
        }

        for (usize root = 0; root < roots_.Size(); ++root) {
            // 에셋을 열지 못한 루트의 에셋 문구는 그대로 둔다.
            if (scope_ == TextSyncScope::Assets && roots_[root].keepAssets) {
                continue;
            }

            if (auto planned = PlanRoot(root); !planned) {
                return planned;
            }
        }

        return Result<void>::Success();
    }

    // 계획한 파일을 쓴다(내용이 같으면 건너뜀). Check면 쓸 파일을 기록만 한다. 지우기
    // (ApplyRemovals)는 모든 범위의 쓰기를 마친 뒤에 한다(7.3절 "쓰기").
    Result<void> ApplyWrites() noexcept {
        for (const SyncPlannedFile& file : planned_) {
            String path(allocator_);
            if (auto joined = JoinPath(file.directory.View(), file.name.View(), path); !joined) {
                return joined;
            }

            bool existed = false;
            if (auto read =
                    ReadWholeFile(files_, path.View(), MaxTextCatalogFileBytes, bytes_, existed);
                !read && read.Error() != ErrorCode::CapacityExceeded) {
                return read;
            }

            if (existed && bytes_.Size() == file.bytes.Size() &&
                StringView(reinterpret_cast<const char*>(bytes_.Data()), bytes_.Size()) ==
                    StringView(reinterpret_cast<const char*>(file.bytes.Data()),
                               file.bytes.Size())) {
                continue;
            }

            if (mode_ == TextSyncMode::Check) {
                if (auto recorded = Record(TextSyncChangeKind::Written, path.View()); !recorded) {
                    return recorded;
                }

                continue;
            }

            auto written =
                WriteFileAtomically(files_, allocator_, file.directory.View(), file.name.View(),
                                    Span<const uint8>(file.bytes.Data(), file.bytes.Size()));
            if (!written) {
                return Result<void>::Failure(written.Error());
            }

            if (written.Value().notDurable) {
                if (auto reported = Diagnose(TextSyncSeverity::Warning, path.View(), SyncWholeFile,
                                             "the file was replaced, but the folder update could "
                                             "not be confirmed as durable");
                    !reported) {
                    return reported;
                }
            }

            if (auto recorded = Record(TextSyncChangeKind::Written, path.View()); !recorded) {
                return recorded;
            }
        }

        return Result<void>::Success();
    }

    // 계획한 파일을 지운다. Check면 지울 파일을 기록만 한다.
    Result<void> ApplyRemovals() noexcept {
        for (const String& path : removals_) {
            if (mode_ == TextSyncMode::Write) {
                if (auto removed = files_.Delete(path.View().Data(), path.View().ByteCount());
                    !removed && removed.code != platform::FileCode::NotFound) {
                    return Result<void>::Failure(FileErrorCode(removed));
                }
            }

            if (auto recorded = Record(TextSyncChangeKind::Removed, path.View()); !recorded) {
                return recorded;
            }
        }

        return Result<void>::Success();
    }

private:
    template <typename... Args>
    Result<void> Diagnose(TextSyncSeverity severity, StringView file, JsonPosition position,
                          StringView format, const Args&... args) noexcept {
        if (severity == TextSyncSeverity::Error) {
            ++out_.errorCount;
        }

        TextSyncDiagnostic diagnostic;
        diagnostic.severity = severity;
        diagnostic.line = position.line;
        diagnostic.column = position.column;
        if (auto assigned = diagnostic.file.TryAssign(file); !assigned) {
            return assigned;
        }

        StringBuilder<SyncMessageBytes> message(allocator_);
        if (auto formatted = message.TryAppendFormat(format, args...); !formatted) {
            return formatted;
        }

        if (auto assigned = diagnostic.message.TryAssign(message.View()); !assigned) {
            return assigned;
        }

        return out_.diagnostics.TryPushBack(Move(diagnostic));
    }

    // 이 범위의 domain 목록이다.
    const Array<TextSyncDomain>& DomainsOf(usize root) const noexcept {
        if (scope_ == TextSyncScope::Metadata) {
            return roots_[root].metadataDomains;
        }

        return scope_ == TextSyncScope::Assets ? roots_[root].assetDomains : roots_[root].domains;
    }

    // 키가 TextId 표준형인 범위(메타데이터·에셋)인지다.
    bool IdKeyed() const noexcept {
        return scope_ != TextSyncScope::Code;
    }

    const TextSyncText& TextOf(const SyncUse& use) const noexcept {
        return DomainsOf(use.root)[use.domain].texts[use.text];
    }

    StringView DomainOf(const SyncUse& use) const noexcept {
        return DomainsOf(use.root)[use.domain].name.View();
    }

    TextDomainUse UseOf(const SyncUse& use) const noexcept {
        return DomainsOf(use.root)[use.domain].use;
    }

    // `<folder>/<culture>`(메타데이터 범위면 `<folder>/<culture>/Meta`, 에셋 범위면
    // `<folder>/<culture>/Assets`)다.
    Result<void> ScopeDirectory(StringView folder, StringView culture, String& out) const noexcept {
        if (auto joined = JoinPath(folder, culture, out); !joined || !IdKeyed()) {
            return joined;
        }

        String base(allocator_);
        if (auto moved = base.TryAssign(out.View()); !moved) {
            return moved;
        }

        return JoinPath(base.View(),
                        scope_ == TextSyncScope::Metadata ? TextCatalogMetadataFolder
                                                          : TextCatalogAssetsFolder,
                        out);
    }

    // 같은 키 쓰임 무리 [begin, end)의 모든 자리에 Error 진단을 낸다.
    template <typename... Args>
    Result<void> DiagnoseUses(const Array<SyncUse>& uses, usize begin, usize end, StringView format,
                              const Args&... args) noexcept {
        for (usize index = begin; index < end; ++index) {
            const TextSyncText& text = TextOf(uses[index]);
            if (auto reported = Diagnose(TextSyncSeverity::Error, text.file.View(),
                                         JsonPosition{text.line, text.column, 0}, format, args...);
                !reported) {
                return reported;
            }
        }

        return Result<void>::Success();
    }

    // 메타데이터 문구 무리 [begin, end)를 검사해 받으면 keys_에 넣는다(7.3절 "LZ5a2a 구현 규칙" —
    // 표준형 TextId 키, 같은 키의 같은 원문·context, 비지 않은 context, Text::Metadata가 받는
    // 원문). 서식 검사는 없다(패턴이 아니다).
    Result<void> MergeMetadata(const Array<SyncUse>& uses, usize begin, usize end) noexcept {
        const TextSyncText& first = TextOf(uses[begin]);
        bool differs = false;
        for (usize index = begin + 1; index < end; ++index) {
            const TextSyncText& other = TextOf(uses[index]);
            differs = differs || other.source.View() != first.source.View() ||
                      other.context.View() != first.context.View();
        }

        auto id = TryParseMetadataTextKey(first.key.View());
        if (!id) {
            return DiagnoseUses(uses, begin, end,
                                "metadata text id '{}' is not a non-zero text id in the standard "
                                "form (36 lowercase characters with hyphens)",
                                first.key.View());
        }

        if (differs) {
            return DiagnoseUses(uses, begin, end,
                                "metadata text '{}' is collected with different source texts or "
                                "contexts ({} uses — all of them are listed)",
                                first.key.View(), end - begin);
        }

        // 문자열은 String이 UTF-8을 보장하므로 남는 것은 빈 값과 크기다.
        if (first.context.View().IsEmpty()) {
            return DiagnoseUses(uses, begin, end, "metadata text '{}' has an empty context",
                                first.key.View());
        }

        auto made = Text::Metadata(id.Value(), first.source.View());
        if (!made) {
            if (made.Error() == ErrorCode::CapacityExceeded) {
                return DiagnoseUses(uses, begin, end,
                                    "the source text of metadata text '{}' ({}) is longer than {} "
                                    "bytes",
                                    first.key.View(), first.context.View(), MaxTextSourceBytes);
            }

            if (made.Error() != ErrorCode::InvalidArgument) {
                return Result<void>::Failure(made.Error());
            }

            return DiagnoseUses(uses, begin, end,
                                "the source text of metadata text '{}' ({}) is empty",
                                first.key.View(), first.context.View());
        }

        SyncKey key;
        key.key = first.key.View();
        key.source = first.source.View();
        key.context = first.context.View();
        key.domain = DomainOf(uses[begin]);
        if (auto pushed = keys_.TryPushBack(key); !pushed) {
            return pushed;
        }

        return keyRoots_.TryPushBack(uses[begin].root);
    }

    // 에셋 문구 무리 [begin, end)를 검사해 받으면 keys_에 넣는다(7.3절 "LZ5c3a 구현 규칙" — 표준형
    // TextId 키, 한 에셋, 한 폴더·루트, 같은 원문, 비지 않고 MaxTextSourceBytes 이하인 원문, 서식
    // 문법, 메타데이터 문구와 다른 id — 둘째 검사 뒤). 처음 걸린 검사 하나만 낸다. 같은 에셋 같은
    // 원문의 여러 자리는 byte 순 첫 field 하나다.
    Result<void> MergeAssets(const Array<SyncUse>& uses, usize begin, usize end) noexcept {
        const TextSyncText& first = TextOf(uses[begin]);
        if (!TryParseMetadataTextKey(first.key.View())) {
            return DiagnoseUses(uses, begin, end,
                                "asset text id '{}' is not a non-zero text id in the standard "
                                "form (36 lowercase characters with hyphens)",
                                first.key.View());
        }

        bool otherAsset = false;
        bool otherSource = false;
        usize fieldUse = begin;
        for (usize index = begin + 1; index < end; ++index) {
            const TextSyncText& other = TextOf(uses[index]);
            otherAsset = otherAsset || other.asset.View() != first.asset.View();
            otherSource = otherSource || other.source.View() != first.source.View();
            if (StringView::CompareBytes(other.field.View(), TextOf(uses[fieldUse]).field.View()) <
                0) {
                fieldUse = index;
            }
        }

        if (otherAsset) {
            return DiagnoseUses(uses, begin, end,
                                "asset text id '{}' is used by more than one asset ({} uses — all "
                                "of them are listed); run text-fix-ids to give the copies new ids",
                                first.key.View(), end - begin);
        }

        // 실행 중 catalog는 메타데이터·에셋 문구를 한 표에 넣는다(7.2절 "LZ5c3b1 구현 규칙").
        if (IsMetadataKey(first.key.View())) {
            return DiagnoseUses(uses, begin, end,
                                "asset text id '{}' of {} is also a metadata text id; run "
                                "text-fix-ids to give the asset text a new id",
                                first.key.View(), first.asset.View());
        }

        // 한 에셋은 한 폴더·루트에 있다(모으는 쪽의 잘못을 조용히 하나로 고르지 않는다).
        bool otherPlace = false;
        for (usize index = begin + 1; index < end; ++index) {
            otherPlace = otherPlace || uses[index].root != uses[begin].root ||
                         DomainOf(uses[index]) != DomainOf(uses[begin]);
        }

        if (otherPlace) {
            return DiagnoseUses(uses, begin, end,
                                "asset text '{}' of {} is collected in more than one content "
                                "folder or root ({} uses — all of them are listed)",
                                first.key.View(), first.asset.View(), end - begin);
        }

        if (otherSource) {
            return DiagnoseUses(uses, begin, end,
                                "asset text '{}' has different source texts in {} ({} uses — all "
                                "of them are listed); edit one of them to give it a new id",
                                first.key.View(), first.asset.View(), end - begin);
        }

        const TextSyncText& site = TextOf(uses[fieldUse]);
        if (first.source.View().IsEmpty()) {
            return DiagnoseUses(uses, begin, end,
                                "the source text of asset text '{}' ({} {}) is empty",
                                first.key.View(), first.asset.View(), site.field.View());
        }

        if (first.source.View().ByteCount() > MaxTextSourceBytes) {
            return DiagnoseUses(
                uses, begin, end,
                "the source text of asset text '{}' ({} {}) is longer than {} bytes",
                first.key.View(), first.asset.View(), site.field.View(), MaxTextSourceBytes);
        }

        auto read = outline_.Read(first.source.View());
        if (!read) {
            return Result<void>::Failure(read.Error());
        }

        if (read.Value().Failed()) {
            return DiagnoseUses(uses, begin, end,
                                "the source text of asset text '{}' ({} {}) has a format error: {} "
                                "at byte {}",
                                first.key.View(), first.asset.View(), site.field.View(),
                                TextPatternErrorName(read.Value().error), read.Value().offset);
        }

        SyncKey key;
        key.key = first.key.View();
        key.source = first.source.View();
        key.asset = first.asset.View();
        key.field = site.field.View();
        key.domain = DomainOf(uses[begin]);
        if (auto pushed = keys_.TryPushBack(key); !pushed) {
            return pushed;
        }

        return keyRoots_.TryPushBack(uses[begin].root);
    }

    // 앞 루트의 도구 모듈이 가진 키(uses의 [begin, end) — 첫 항목이 소유)를 뒤 루트의 게임 모듈이
    // 쓰면 그 자리마다 오류다: 쿠킹한 게임에서 번역이 빠진다(7.6절 "LZ5b2b 구현 규칙").
    Result<void> CheckToolOwner(const Array<SyncUse>& uses, usize begin, usize end) noexcept {
        if (UseOf(uses[begin]) != TextDomainUse::Tools) {
            return Result<void>::Success();
        }

        for (usize index = begin + 1; index < end; ++index) {
            if (UseOf(uses[index]) != TextDomainUse::Game) {
                continue;
            }

            const TextSyncText& text = TextOf(uses[index]);
            if (auto reported = Diagnose(
                    TextSyncSeverity::Error, text.file.View(),
                    JsonPosition{text.line, text.column, 0},
                    "text key '{}' belongs to a tool module of an earlier root, so a cooked game "
                    "would not have its translation; use a key of this module",
                    text.key.View());
                !reported) {
                return reported;
            }
        }

        return Result<void>::Success();
    }

    // 모든 루트의 문구를 키로 모아 소유 루트·domain을 정한다(7.3절 "합치기").
    Result<void> Merge() noexcept {
        if (scope_ == TextSyncScope::Assets) {
            if (auto collected = CollectMetadataKeys(); !collected) {
                return collected;
            }
        }

        Array<SyncUse> uses(allocator_);
        for (usize root = 0; root < roots_.Size(); ++root) {
            for (usize domain = 0; domain < DomainsOf(root).Size(); ++domain) {
                const TextSyncDomain& entry = DomainsOf(root)[domain];
                if (auto checked = CheckDomainName(root, domain); !checked) {
                    return checked;
                }

                for (usize text = 0; text < entry.texts.Size(); ++text) {
                    if (auto pushed = uses.TryPushBack(SyncUse{root, domain, text}); !pushed) {
                        return pushed;
                    }
                }
            }
        }

        algo::Sort(uses.View(), [this](const SyncUse& left, const SyncUse& right) noexcept {
            const int key =
                StringView::CompareBytes(TextOf(left).key.View(), TextOf(right).key.View());
            if (key != 0) {
                return key < 0;
            }

            if (left.root != right.root) {
                return left.root < right.root;
            }

            // 도구 모듈과 게임 모듈이 같이 쓰는 키는 게임 domain이 갖는다(7.6절 "LZ5b2b 구현
            // 규칙").
            if (UseOf(left) != UseOf(right)) {
                return UseOf(left) < UseOf(right);
            }

            const int domain = StringView::CompareBytes(DomainOf(left), DomainOf(right));
            if (domain != 0) {
                return domain < 0;
            }

            return left.domain != right.domain ? left.domain < right.domain
                                               : left.text < right.text;
        });

        usize begin = 0;
        while (begin < uses.Size()) {
            const TextSyncText& first = TextOf(uses[begin]);
            usize end = begin + 1;
            while (end < uses.Size() && TextOf(uses[end]).key.View() == first.key.View()) {
                ++end;
            }

            if (IdKeyed()) {
                auto merged = scope_ == TextSyncScope::Metadata ? MergeMetadata(uses, begin, end)
                                                                : MergeAssets(uses, begin, end);
                if (!merged) {
                    return merged;
                }

                begin = end;
                continue;
            }

            bool differs = false;
            for (usize index = begin + 1; index < end; ++index) {
                const TextSyncText& other = TextOf(uses[index]);
                differs = differs || other.source.View() != first.source.View() ||
                          other.note.View() != first.note.View() ||
                          other.maxChars != first.maxChars;
            }

            auto read = outline_.Read(first.source.View());
            if (!read) {
                return Result<void>::Failure(read.Error());
            }

            const TextPatternFailure failure = read.Value();
            if (!IsValidTextKey(first.key.View()) || first.source.View().IsEmpty()) {
                for (usize index = begin; index < end; ++index) {
                    const TextSyncText& text = TextOf(uses[index]);
                    if (auto reported =
                            Diagnose(TextSyncSeverity::Error, text.file.View(),
                                     JsonPosition{text.line, text.column, 0},
                                     "text key '{}' is not valid or its source text is empty",
                                     first.key.View());
                        !reported) {
                        return reported;
                    }
                }
            } else if (!differs && failure.Failed()) {
                for (usize index = begin; index < end; ++index) {
                    const TextSyncText& text = TextOf(uses[index]);
                    if (auto reported = Diagnose(
                            TextSyncSeverity::Error, text.file.View(),
                            JsonPosition{text.line, text.column, 0},
                            "the source text of '{}' has a format error: {} at byte {}",
                            first.key.View(), TextPatternErrorName(failure.error), failure.offset);
                        !reported) {
                        return reported;
                    }
                }
            } else if (differs) {
                for (usize index = begin; index < end; ++index) {
                    const TextSyncText& text = TextOf(uses[index]);
                    if (auto reported =
                            Diagnose(TextSyncSeverity::Error, text.file.View(),
                                     JsonPosition{text.line, text.column, 0},
                                     "text key '{}' is used with different source texts, notes or "
                                     "maxChars ({} uses — all of them are listed)",
                                     first.key.View(), end - begin);
                        !reported) {
                        return reported;
                    }
                }
            } else {
                if (auto checked = CheckToolOwner(uses, begin, end); !checked) {
                    return checked;
                }

                SyncKey key;
                key.key = first.key.View();
                key.source = first.source.View();
                key.note = first.note.View();
                key.maxChars = first.maxChars;
                key.domain = DomainOf(uses[begin]);
                key.use = UseOf(uses[begin]);
                if (auto pushed = keys_.TryPushBack(key); !pushed) {
                    return pushed;
                }

                if (auto pushed = keyRoots_.TryPushBack(uses[begin].root); !pushed) {
                    return pushed;
                }
            }

            begin = end;
        }

        return Result<void>::Success();
    }

    // 모든 루트의 메타데이터 문구 키를 metadataKeys_에 byte 순으로 모은다(메타데이터가 Keep이면
    // 입력에 없어 비어 있다 — 7.2절 "LZ5c3b1 구현 규칙").
    Result<void> CollectMetadataKeys() noexcept {
        metadataKeys_.Clear();
        for (const TextSyncRoot& root : roots_) {
            for (const TextSyncDomain& domain : root.metadataDomains) {
                for (const TextSyncText& entry : domain.texts) {
                    if (auto pushed = metadataKeys_.TryPushBack(entry.key.View()); !pushed) {
                        return pushed;
                    }
                }
            }
        }

        algo::Sort(metadataKeys_.View(), [](StringView left, StringView right) noexcept {
            return StringView::CompareBytes(left, right) < 0;
        });
        return Result<void>::Success();
    }

    // key가 모은 메타데이터 문구 키에 있는지다.
    bool IsMetadataKey(StringView key) const noexcept {
        return algo::BinarySearch(metadataKeys_.View(), key,
                                  [](StringView left, StringView right) noexcept {
                                      return StringView::CompareBytes(left, right) < 0;
                                  }) != algo::NotFound;
    }

    // 에셋 domain 이름 검사(7.3절 "LZ5c3a 구현 규칙"): TextSyncAssetsRootDomain이거나 논리 경로
    // 구성 요소이고, 예약 이름이 아니고, 같은 루트의 앞 domain과 같거나 대소문자만 다르지 않아야
    // 한다(비교 키는 TryMakeNameComponentKey — 논리 경로 비교와 같다). 키는 domain마다 한 번
    // assetKeys_(이 루트의 domain 순)에 만든다. 앞 두 검사를 어긴 이름의 키는 비어 있어 견주지
    // 않는다(그 이름의 Error가 이미 나갔다).
    Result<void> CheckAssetDomainName(usize root, usize domain) noexcept {
        if (domain == 0) {
            assetKeys_.Clear();
        }

        if (auto pushed = assetKeys_.TryPushBack(String(allocator_)); !pushed) {
            return pushed;
        }

        const StringView folder = roots_[root].localizationFolder.View();
        const StringView name = DomainsOf(root)[domain].name.View();
        if (name != TextSyncAssetsRootDomain) {
            if (auto valid = ValidateNameComponent(name, allocator_); !valid) {
                if (valid.Error() != ErrorCode::InvalidArgument) {
                    return valid;
                }

                return Diagnose(TextSyncSeverity::Error, folder, SyncWholeFile,
                                "the content folder name '{}' cannot be an asset translation file "
                                "name (it must be a logical path component or {})",
                                name, TextSyncAssetsRootDomain);
            }
        }

        if (SyncIsReservedStem(name)) {
            return Diagnose(TextSyncSeverity::Error, folder, SyncWholeFile,
                            "the content folder name '{}' is reserved for a tool file of the "
                            "translation folders; rename the folder",
                            name);
        }

        // _Root는 이름 구성 요소가 아니지만 TryMakeCaselessKey 규칙으로 키를 만든다(`_root`는
        // 위에서 거부되므로 _Root와 같은 키는 _Root뿐이다).
        StringBuilder<SyncPathBytes> key(allocator_);
        if (auto made = TryMakeNameComponentKey(name, key); !made) {
            return made;
        }

        if (auto assigned = assetKeys_[domain].TryAssign(key.View()); !assigned) {
            return assigned;
        }

        for (usize other = 0; other < domain; ++other) {
            const StringView earlier = DomainsOf(root)[other].name.View();
            if (assetKeys_[other].View() != key.View()) {
                continue;
            }

            return Diagnose(TextSyncSeverity::Error, folder, SyncWholeFile,
                            earlier == name
                                ? StringView("the content folder name '{}' is listed twice ('{}')")
                                : StringView("the content folder names '{}' and '{}' differ only "
                                             "in letter case; their files would be the same file "
                                             "on some file systems"),
                            earlier, name);
        }

        return Result<void>::Success();
    }

    // domain 이름 검사(7.3절 "합치기"): 파일 이름으로 쓸 수 있고, 예약 이름이 아니고, 같은 루트의
    // 앞 domain과 같거나 대소문자만 다르지 않아야 한다.
    Result<void> CheckDomainName(usize root, usize domain) noexcept {
        if (scope_ == TextSyncScope::Assets) {
            return CheckAssetDomainName(root, domain);
        }

        const StringView folder = roots_[root].localizationFolder.View();
        const StringView name = DomainsOf(root)[domain].name.View();
        // 파일 이름으로 쓸 수 있는지다(경로 구분자·`..`·숨김 파일을 막는다 — 쿠킹 범위와 같은
        // 문법).
        if (!IsValidTextCatalogDomain(name)) {
            return Diagnose(TextSyncSeverity::Error, folder, SyncWholeFile,
                            "the module name '{}' cannot be a translation file name (use ASCII "
                            "letters, digits, '_', '-' and '.', not starting with '.')",
                            name);
        }

        if (SyncIsReservedStem(name)) {
            return Diagnose(TextSyncSeverity::Error, folder, SyncWholeFile,
                            "the module name '{}' is reserved for a tool file of the translation "
                            "folders; rename the module",
                            name);
        }

        for (usize other = 0; other < domain; ++other) {
            const StringView earlier = DomainsOf(root)[other].name.View();
            if (EqualsIgnoringAsciiCase(earlier, name)) {
                return Diagnose(TextSyncSeverity::Error, folder, SyncWholeFile,
                                earlier == name
                                    ? StringView("the module name '{}' is listed twice ('{}')")
                                    : StringView("the module names '{}' and '{}' differ only in "
                                                 "letter case; their files would be the same file "
                                                 "on some file systems"),
                                earlier, name);
            }
        }

        return Result<void>::Success();
    }

    // keys_(키 순)에서 key의 색인이다(없으면 SyncNotFound).
    usize FindKey(StringView key) const noexcept {
        usize first = 0;
        usize last = 0;
        SyncEqualRange(
            Span<const SyncKey>(keys_.Data(), keys_.Size()), key,
            [](const SyncKey& entry) noexcept { return entry.key; }, first, last);
        return first == last ? SyncNotFound : first;
    }

    // 루트 하나의 키(keys_ 색인, 키 순)다.
    Result<void> RootKeys(usize root, Array<usize>& out) const noexcept {
        out.Clear();
        for (usize index = 0; index < keys_.Size(); ++index) {
            if (keyRoots_[index] == root) {
                if (auto pushed = out.TryPushBack(index); !pushed) {
                    return pushed;
                }
            }
        }

        return Result<void>::Success();
    }

    Result<void> JoinPath(StringView directory, StringView name, String& out) const noexcept {
        StringBuilder<SyncPathBytes> path(allocator_);
        path.Append(directory);
        if (!directory.EndsWith("/", StringComparison::CaseSensitive) &&
            !directory.EndsWith("\\", StringComparison::CaseSensitive)) {
            path.Append("/");
        }

        path.Append(name);
        if (auto built = path.Status(); !built) {
            return built;
        }

        return out.TryAssign(path.View());
    }

    // path 파일을 JSON5로 읽는다. 파일이 없으면 root는 무효다. 문법 오류는 진단(level)이고 root는
    // 무효다.
    Result<void> ParseFile(StringView path, TextSyncSeverity level, JsonValue& root) noexcept {
        root = JsonValue();
        bool existed = false;
        if (auto read = ReadWholeFile(files_, path, MaxTextCatalogFileBytes, bytes_, existed);
            !read) {
            if (read.Error() == ErrorCode::CapacityExceeded) {
                return Diagnose(level, path, SyncWholeFile, "the file is larger than {} bytes",
                                MaxTextCatalogFileBytes);
            }

            return read;
        }

        if (!existed) {
            return Result<void>::Success();
        }

        auto made = UniquePtr<JsonDocument>::TryMake(allocator_, allocator_);
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        JsonReadOptions options;
        options.syntax = JsonSyntax::Json5;
        options.maxInputBytes = MaxTextCatalogFileBytes;
        const JsonError parsed = made.Value()->Parse(
            StringView(reinterpret_cast<const char*>(bytes_.Data()), bytes_.Size()), options);
        if (!parsed.Succeeded()) {
            if (parsed.code == JsonErrorCode::OutOfMemory) {
                return Result<void>::Failure(ErrorCode::OutOfMemory);
            }

            return Diagnose(level, path, parsed.position, "invalid JSON5: {}",
                            StringView(JsonErrorMessage(parsed.code, JsonSyntax::Json5)));
        }

        root = made.Value()->Root();
        return documents_.TryPushBack(Move(made.Value()));
    }

    // 머리 필드를 검사한다. 통과하면 entries가 항목 객체다.
    Result<void> CheckHeader(StringView path, JsonValue root, StringView culture, StringView domain,
                             StringView entriesField, usize fieldCount,
                             JsonValue& entries) noexcept {
        entries = JsonValue();
        if (!root.IsObject()) {
            return Diagnose(TextSyncSeverity::Error, path, SyncWholeFile,
                            "the file is not a JSON5 object");
        }

        const JsonValue format = root.Find(SyncFormatField);
        auto formatValue = format.IsValid() && format.IsNumber()
                               ? format.TryGetInt64()
                               : Result<int64>::Failure(ErrorCode::InvalidArgument);
        StringView cultureValue;
        StringView domainValue;
        bool cultureOk = false;
        if (SyncStringField(root, SyncCultureField, cultureValue)) {
            // 실행 중 읽기처럼 정규화한 태그로 비교한다(`'KO'`·`'ko-kr'`도 받는다).
            auto parsedCulture = CultureTag::Parse(cultureValue);
            cultureOk = parsedCulture && parsedCulture.Value().View() == culture;
        }

        const bool domainOk =
            domain.IsEmpty() ||
            (SyncStringField(root, SyncDomainField, domainValue) && domainValue == domain);
        const JsonValue found = root.Find(entriesField);
        if (!formatValue || formatValue.Value() != TextCatalogFileFormat || !cultureOk ||
            !domainOk || !found.IsValid() || !found.IsObject() || root.Size() != fieldCount) {
            return Diagnose(TextSyncSeverity::Error, path, root.Position(),
                            "the file header must be exactly format: {}, culture: \"{}\"{}{}{} "
                            "and {}: {{...}}",
                            TextCatalogFileFormat, culture,
                            domain.IsEmpty() ? StringView() : StringView(", domain: \""), domain,
                            domain.IsEmpty() ? StringView() : StringView("\""), entriesField);
        }

        entries = found;
        return Result<void>::Success();
    }

    // 옛 원문 언어 파일의 키를 모으고, 지금 en 파일 목록을 돌려준다.
    Result<void> ReadOldSources(StringView folder, Array<SyncOldKey>& oldKeys,
                                Array<String>& enFiles) noexcept {
        oldKeys.Clear();
        String directory(allocator_);
        if (auto joined = ScopeDirectory(folder, SourceCultureFolder, directory); !joined) {
            return joined;
        }

        bool exists = false;
        if (auto listed = ListDirectoryFiles(files_, directory.View(), TextCatalogFileExtension,
                                             enFiles, exists);
            !listed) {
            return listed;
        }

        for (const String& path : enFiles) {
            JsonValue root;
            const usize errors = out_.errorCount;
            if (auto parsed = ParseFile(path.View(), TextSyncSeverity::Warning, root); !parsed) {
                return parsed;
            }

            JsonValue texts;
            if (root.IsValid() && root.IsObject()) {
                texts = root.Find(SyncTextsField);
            }

            if (!texts.IsValid() || !texts.IsObject()) {
                if (errors == out_.errorCount && root.IsValid()) {
                    if (auto reported =
                            Diagnose(TextSyncSeverity::Warning, path.View(), SyncWholeFile,
                                     "the generated file has no texts object; key renames "
                                     "from it are not tracked");
                        !reported) {
                        return reported;
                    }
                }

                continue;
            }

            for (usize index = 0; index < texts.Size(); ++index) {
                StringView source;
                (void)SyncStringField(texts.ValueAt(index), SyncSourceField, source);
                if (auto pushed = oldKeys.TryPushBack(
                        SyncOldKey{texts.KeyAt(index), source, SyncFileStem(path.View())});
                    !pushed) {
                    return pushed;
                }
            }
        }

        algo::Sort(oldKeys.View(), [](const SyncOldKey& left, const SyncOldKey& right) noexcept {
            return StringView::CompareBytes(left.key, right.key) < 0;
        });
        return Result<void>::Success();
    }

    const SyncOldKey* FindOld(const Array<SyncOldKey>& oldKeys, StringView key) const noexcept {
        usize low = 0;
        usize high = oldKeys.Size();
        while (low < high) {
            const usize middle = low + (high - low) / 2;
            const int compared = StringView::CompareBytes(oldKeys[middle].key, key);
            if (compared == 0) {
                return &oldKeys[middle];
            }

            if (compared < 0) {
                low = middle + 1;
            } else {
                high = middle;
            }
        }

        return nullptr;
    }

    // rootKeys(keys_ 색인, 키 순)에서 key를 찾는다(없으면 rootKeys.Size()).
    usize FindNew(const Array<usize>& rootKeys, StringView key) const noexcept {
        usize low = 0;
        usize high = rootKeys.Size();
        while (low < high) {
            const usize middle = low + (high - low) / 2;
            const int compared = StringView::CompareBytes(keys_[rootKeys[middle]].key, key);
            if (compared == 0) {
                return middle;
            }

            if (compared < 0) {
                low = middle + 1;
            } else {
                high = middle;
            }
        }

        return rootKeys.Size();
    }

    // 이름 변경 짝(7.3절): (domain, 원문)이 같은 없어진 키와 새 키가 하나씩뿐이면 짝이다.
    // pairs[i]는 rootKeys[i]의 짝인 옛 키(없으면 빈 값)다.
    Result<void> FindRenames(const Array<usize>& rootKeys, const Array<SyncOldKey>& oldKeys,
                             Array<StringView>& pairs) const noexcept {
        if (auto sized = pairs.TryResize(rootKeys.Size()); !sized) {
            return sized;
        }

        Array<usize> removed(allocator_);
        for (usize index = 0; index < oldKeys.Size(); ++index) {
            if (!oldKeys[index].source.IsEmpty() &&
                FindNew(rootKeys, oldKeys[index].key) == rootKeys.Size()) {
                if (auto pushed = removed.TryPushBack(index); !pushed) {
                    return pushed;
                }
            }
        }

        Array<usize> added(allocator_);
        for (usize index = 0; index < rootKeys.Size(); ++index) {
            if (FindOld(oldKeys, keys_[rootKeys[index]].key) == nullptr) {
                if (auto pushed = added.TryPushBack(index); !pushed) {
                    return pushed;
                }
            }
        }

        const auto compareOld = [&oldKeys](usize left, usize right) noexcept {
            const int domain =
                StringView::CompareBytes(oldKeys[left].domain, oldKeys[right].domain);
            return domain != 0
                       ? domain < 0
                       : StringView::CompareBytes(oldKeys[left].source, oldKeys[right].source) < 0;
        };
        const auto compareNew = [this, &rootKeys](usize left, usize right) noexcept {
            const SyncKey& a = keys_[rootKeys[left]];
            const SyncKey& b = keys_[rootKeys[right]];
            const int domain = StringView::CompareBytes(a.domain, b.domain);
            return domain != 0 ? domain < 0 : StringView::CompareBytes(a.source, b.source) < 0;
        };
        algo::Sort(removed.View(), compareOld);
        algo::Sort(added.View(), compareNew);

        usize r = 0;
        usize a = 0;
        while (r < removed.Size() && a < added.Size()) {
            const SyncOldKey& old = oldKeys[removed[r]];
            const SyncKey& fresh = keys_[rootKeys[added[a]]];
            int compared = StringView::CompareBytes(old.domain, fresh.domain);
            compared =
                compared != 0 ? compared : StringView::CompareBytes(old.source, fresh.source);
            if (compared < 0) {
                ++r;
                continue;
            }

            if (compared > 0) {
                ++a;
                continue;
            }

            usize removedEnd = r + 1;
            while (removedEnd < removed.Size() && !compareOld(removed[r], removed[removedEnd])) {
                ++removedEnd;
            }

            usize addedEnd = a + 1;
            while (addedEnd < added.Size() && !compareNew(added[a], added[addedEnd])) {
                ++addedEnd;
            }

            if (removedEnd - r == 1 && addedEnd - a == 1) {
                pairs[added[a]] = old.key;
            }

            r = removedEnd;
            a = addedEnd;
        }

        return Result<void>::Success();
    }

    // 항목 값을 파일에 다시 쓸 수 있는지 미리 써 본다(JSON5의 NaN·Infinity, 너무 깊은 중첩은
    // 쓰기가 거부한다 — 그 자리를 진단으로 알린다). 파일과 같은 깊이(머리·항목 객체 아래)에서 쓴다.
    Result<void> CheckWritable(StringView path, StringView key, JsonValue value) noexcept {
        StringBuilder<SyncFileBytes> scratch(allocator_);
        JsonWriterOptions options;
        options.mode = JsonNumberMode::Preserve;
        JsonWriter writer(scratch, options);
        Result<void> written = writer.BeginObject();
        if (written) {
            written = writer.Key(SyncTextsField);
        }

        if (written) {
            written = writer.BeginObject();
        }

        if (written) {
            written = writer.Key(key);
        }

        if (written) {
            written = writer.Value(value);
        }

        if (written) {
            return Result<void>::Success();
        }

        if (written.Error() != ErrorCode::InvalidArgument) {
            return written;
        }

        return Diagnose(TextSyncSeverity::Error, path, value.Position(),
                        "the entry '{}' has a value text-sync cannot write back (NaN, Infinity or "
                        "nesting that is too deep); fix it by hand",
                        key);
    }

    // 언어 폴더 하나의 언어 파일 항목과 Retired 항목을 읽는다. languageFiles는 언어 파일의
    // paths_ 색인, retiredFile은 Retired 파일의 색인(없으면 SyncNotFound)이다. 오류면 진단을 내고
    // ok = false.
    Result<void> ReadLanguage(StringView directory, StringView culture, Array<SyncEntry>& entries,
                              Array<SyncEntry>& retired, Array<usize>& languageFiles,
                              usize& retiredFile, bool& ok) noexcept {
        retiredFile = SyncNotFound;
        entries.Clear();
        retired.Clear();
        const usize errors = out_.errorCount;
        Array<String> listed(allocator_);
        bool exists = false;
        if (auto found =
                ListDirectoryFiles(files_, directory, TextCatalogFileExtension, listed, exists);
            !found) {
            return found;
        }

        languageFiles.Clear();
        for (String& path : listed) {
            const StringView stem = SyncFileStem(path.View());
            const bool isRetired = stem == TextCatalogRetiredStem;
            if (stem == TextCatalogWaiversStem) {
                continue;
            }

            // 실행 중 읽기는 예약 이름을 대소문자 무시로 건너뛰므로 다르게 적은 이름은 오류다.
            if (!isRetired && SyncIsReservedStem(stem)) {
                if (auto reported =
                        Diagnose(TextSyncSeverity::Error, path.View(), SyncWholeFile,
                                 "a reserved translation file must be named exactly '{}{}' or "
                                 "'{}{}'; rename this file",
                                 TextCatalogRetiredStem, TextCatalogFileExtension,
                                 TextCatalogWaiversStem, TextCatalogFileExtension);
                    !reported) {
                    return reported;
                }

                continue;
            }

            JsonValue root;
            if (auto parsed = ParseFile(path.View(), TextSyncSeverity::Error, root); !parsed) {
                return parsed;
            }

            const usize file = paths_.Size();
            if (auto pushed = paths_.TryPushBack(String(allocator_)); !pushed) {
                return pushed;
            }

            if (auto assigned = paths_[file].TryAssign(path.View()); !assigned) {
                return assigned;
            }

            if (isRetired) {
                retiredFile = file;
            } else if (auto pushed = languageFiles.TryPushBack(file); !pushed) {
                return pushed;
            }

            if (!root.IsValid()) {
                continue;
            }

            JsonValue items;
            if (auto checked =
                    isRetired ? CheckHeader(path.View(), root, culture, StringView(),
                                            TextSyncRetiredMember, SyncRetiredHeaderFields, items)
                              : CheckHeader(path.View(), root, culture, stem, SyncTextsField,
                                            SyncLanguageHeaderFields, items);
                !checked) {
                return checked;
            }

            if (!items.IsValid()) {
                continue;
            }

            for (usize index = 0; index < items.Size(); ++index) {
                const JsonValue value = items.ValueAt(index);
                StringView source;
                if (!value.IsObject() ||
                    (isRetired && !SyncStringField(value, SyncSourceField, source))) {
                    if (auto reported = Diagnose(
                            TextSyncSeverity::Error, path.View(), value.Position(),
                            isRetired ? StringView("the retired entry '{}' must be an object "
                                                   "with a source string")
                                      : StringView("the entry '{}' must be an object"),
                            items.KeyAt(index));
                        !reported) {
                        return reported;
                    }

                    continue;
                }

                if (auto checked = CheckWritable(path.View(), items.KeyAt(index), value);
                    !checked) {
                    return checked;
                }

                // 손으로 넣은 표준형이 아닌 메타데이터 키는 어떤 문구와도 맞지 않아 없어진 키로
                // 다뤄진다(Retired나 버림). 실행 중 읽기도 거부하므로 원인을 알린다.
                if (IdKeyed() && !isRetired && !TryParseMetadataTextKey(items.KeyAt(index))) {
                    if (auto reported =
                            Diagnose(TextSyncSeverity::Warning, path.View(), value.Position(),
                                     "{} text key '{}' is not a text id in the standard form; "
                                     "text-sync treats it as a removed text",
                                     scope_ == TextSyncScope::Metadata ? StringView("metadata")
                                                                       : StringView("asset"),
                                     items.KeyAt(index));
                        !reported) {
                        return reported;
                    }
                }

                SyncEntry entry{items.KeyAt(index), value, file, value.Position(), false};
                if (auto pushed =
                        isRetired ? retired.TryPushBack(entry) : entries.TryPushBack(entry);
                    !pushed) {
                    return pushed;
                }
            }
        }

        const auto byKey = [](const SyncEntry& left, const SyncEntry& right) noexcept {
            const int compared = StringView::CompareBytes(left.key, right.key);
            return compared != 0 ? compared < 0 : left.file < right.file;
        };
        algo::Sort(entries.View(), byKey);
        algo::Sort(retired.View(), byKey);
        // 같은 키 무리마다 모든 자리를 한 번씩 알린다.
        usize begin = 0;
        while (begin < entries.Size()) {
            usize end = begin + 1;
            while (end < entries.Size() && entries[end].key == entries[begin].key) {
                ++end;
            }

            for (usize index = begin; end - begin > 1 && index < end; ++index) {
                const SyncEntry& entry = entries[index];
                if (auto reported =
                        Diagnose(TextSyncSeverity::Error, paths_[entry.file].View(), entry.position,
                                 "text key '{}' is in {} language files of '{}'; keep one",
                                 entry.key, end - begin, culture);
                    !reported) {
                    return reported;
                }
            }

            begin = end;
        }

        ok = errors == out_.errorCount;
        return Result<void>::Success();
    }

    static SyncEntry* FindEntry(Array<SyncEntry>& entries, StringView key) noexcept {
        usize low = 0;
        usize high = entries.Size();
        while (low < high) {
            const usize middle = low + (high - low) / 2;
            const int compared = StringView::CompareBytes(entries[middle].key, key);
            if (compared == 0) {
                return &entries[middle];
            }

            if (compared < 0) {
                low = middle + 1;
            } else {
                high = middle;
            }
        }

        return nullptr;
    }

    // 항목에 번역문(text 문자열)이 있는지다.
    static bool HasText(JsonValue value) noexcept {
        StringView text;
        return SyncStringField(value, SyncTextField, text);
    }

    // 쓸 파일을 계획에 더한다.
    Result<void> PlanFile(StringView directory, StringView name, StringView text) noexcept {
        SyncPlannedFile file;
        if (auto assigned = file.directory.TryAssign(directory); !assigned) {
            return assigned;
        }

        if (auto assigned = file.name.TryAssign(name); !assigned) {
            return assigned;
        }

        if (auto appended = file.bytes.TryAppend(
                Span<const uint8>(reinterpret_cast<const uint8*>(text.Data()), text.ByteCount()));
            !appended) {
            return appended;
        }

        return planned_.TryPushBack(Move(file));
    }

    Result<void> PlanRemoval(StringView path) noexcept {
        String copy(allocator_);
        if (auto assigned = copy.TryAssign(path); !assigned) {
            return assigned;
        }

        return removals_.TryPushBack(Move(copy));
    }

    // 원문 서식에서 파생한 `args`(이름·형식이 정해진 인자만, 이름 byte 순)를 적는다. 없으면 적지
    // 않는다. Merge가 서식 오류인 원문을 받지 않았다(받았으면 InvalidArgument).
    Result<void> WriteArguments(JsonWriter& writer, StringView source,
                                Array<usize>& arguments) noexcept {
        auto read = outline_.Read(source);
        if (!read) {
            return Result<void>::Failure(read.Error());
        }

        // Merge가 서식 오류인 키를 받지 않았다.
        if (read.Value().Failed()) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        arguments.Clear();
        const Span<const TextPatternOutline::Argument> declared = outline_.Arguments();
        for (usize argument = 0; argument < declared.Size(); ++argument) {
            if (declared[argument].use != TextArgumentUse::Any) {
                if (auto pushed = arguments.TryPushBack(argument); !pushed) {
                    return pushed;
                }
            }
        }

        algo::Sort(arguments.View(), [&declared](usize left, usize right) noexcept {
            return StringView::CompareBytes(declared[left].name, declared[right].name) < 0;
        });
        if (!arguments.IsEmpty()) {
            if (auto written = writer.Key(SyncArgsField); !written) {
                return written;
            }

            if (auto written = writer.BeginObject(); !written) {
                return written;
            }

            for (const usize argument : arguments) {
                if (auto written = writer.Key(declared[argument].name); !written) {
                    return written;
                }

                TextArgumentKind kind = TextArgumentKind::Text;
                if (declared[argument].use == TextArgumentUse::Number) {
                    kind = TextArgumentKind::Number;
                } else if (declared[argument].use == TextArgumentUse::DateTime) {
                    kind = TextArgumentKind::Date;
                }

                if (auto written = writer.String(TextArgumentKindName(kind)); !written) {
                    return written;
                }
            }

            if (auto written = writer.EndObject(); !written) {
                return written;
            }
        }

        return Result<void>::Success();
    }

    // 원문 언어 파일 하나의 내용이다(7.3절 "원문 언어 파일").
    Result<void> BuildSourceFile(StringView domain, const Array<usize>& rootKeys,
                                 StringBuilderBase& text) noexcept {
        if (scope_ == TextSyncScope::Metadata) {
            text.Append(TextSyncMetadataGeneratedComment);
        } else if (scope_ == TextSyncScope::Assets) {
            text.Append(TextSyncAssetsGeneratedComment);
        } else {
            text.Append(TextSyncGeneratedComment);
        }

        text.Append("\n");
        JsonWriterOptions options;
        options.mode = JsonNumberMode::Preserve;
        JsonWriter writer(text, options);
        // 한 루트의 같은 이름 domain은 하나라(CheckDomainName) 쓰임도 하나다.
        StringView use;
        for (const usize index : rootKeys) {
            if (keys_[index].domain == domain) {
                use = keys_[index].use == TextDomainUse::Tools ? TextCatalogUseTools : StringView();
                break;
            }
        }

        if (auto begun = BeginTextFile(writer, SourceCultureFolder, domain, use, SyncTextsField);
            !begun) {
            return begun;
        }

        Array<usize> arguments(allocator_);
        for (const usize index : rootKeys) {
            const SyncKey& key = keys_[index];
            if (key.domain != domain) {
                continue;
            }

            if (auto written = writer.Key(key.key); !written) {
                return written;
            }

            if (auto written = writer.BeginObject(); !written) {
                return written;
            }

            if (auto written = writer.Key(SyncSourceField); !written) {
                return written;
            }

            if (auto written = writer.String(key.source); !written) {
                return written;
            }

            // 메타데이터 문구는 문맥만 적는다(메모·글자 수 한도가 없고 패턴이 아니라 args가 없다).
            // 에셋 문구는 args(패턴이다)와 에셋·자리를 적는다(메모·글자 수 한도가 없다).
            if (scope_ == TextSyncScope::Assets) {
                if (auto written = WriteArguments(writer, key.source, arguments); !written) {
                    return written;
                }

                if (auto written = writer.Key(SyncAssetField); !written) {
                    return written;
                }

                if (auto written = writer.String(key.asset); !written) {
                    return written;
                }

                if (auto written = writer.Key(SyncFieldField); !written) {
                    return written;
                }

                if (auto written = writer.String(key.field); !written) {
                    return written;
                }

                if (auto written = writer.EndObject(); !written) {
                    return written;
                }

                continue;
            }

            if (scope_ == TextSyncScope::Metadata) {
                if (auto written = writer.Key(SyncContextField); !written) {
                    return written;
                }

                if (auto written = writer.String(key.context); !written) {
                    return written;
                }

                if (auto written = writer.EndObject(); !written) {
                    return written;
                }

                continue;
            }

            if (!key.note.IsEmpty()) {
                if (auto written = writer.Key(SyncNoteField); !written) {
                    return written;
                }

                if (auto written = writer.String(key.note); !written) {
                    return written;
                }
            }

            if (auto written = WriteArguments(writer, key.source, arguments); !written) {
                return written;
            }

            if (key.maxChars != 0) {
                if (auto written = writer.Key(SyncMaxCharsField); !written) {
                    return written;
                }

                if (auto written = writer.UInt64(key.maxChars); !written) {
                    return written;
                }
            }

            if (auto written = writer.EndObject(); !written) {
                return written;
            }
        }

        return EndTextFile(writer);
    }

    // 번역이 있고 원문이 바뀌었는데 아직 needs-review가 아니면 needs-review로 바꿀 항목이다.
    static bool IsStale(JsonValue value, StringView source) noexcept {
        StringView translatedFrom;
        StringView state;
        (void)SyncStringField(value, SyncTranslatedFromField, translatedFrom);
        (void)SyncStringField(value, SyncStateField, state);
        return HasText(value) && translatedFrom != source && state != SyncStateNeedsReview;
    }

    // 언어 하나의 항목을 고친다(7.3절 "언어마다 고치기"). newSources는 이 루트의 새 키(옛 en에
    // 없는 키)의 원문(정렬)이다. outEntries는 domain·키 순, retiredOut은 키 순이다.
    Result<void> ReconcileLanguage(const Array<usize>& rootKeys, const Array<StringView>& pairs,
                                   const Array<SyncOldKey>& oldKeys,
                                   const Array<StringView>& newSources, Array<SyncEntry>& entries,
                                   Array<SyncEntry>& retired, Array<SyncOutEntry>& outEntries,
                                   Array<SyncRetiredOut>& retiredOut,
                                   TextSyncCultureSummary& summary) noexcept {
        outEntries.Clear();
        retiredOut.Clear();
        Array<SyncRetiredSource> retiredSources(allocator_);
        for (usize index = 0; index < retired.Size(); ++index) {
            StringView source;
            (void)SyncStringField(retired[index].value, SyncSourceField, source);
            if (auto pushed = retiredSources.TryPushBack(SyncRetiredSource{source, index});
                !pushed) {
                return pushed;
            }
        }

        algo::Sort(retiredSources.View(),
                   [](const SyncRetiredSource& left, const SyncRetiredSource& right) noexcept {
                       return StringView::CompareBytes(left.source, right.source) < 0;
                   });
        for (usize index = 0; index < rootKeys.Size(); ++index) {
            const SyncKey& key = keys_[rootKeys[index]];
            SyncOutEntry out{key.key, key.domain, JsonValue(), StringView(), false};
            if (SyncEntry* found = FindEntry(entries, key.key); found != nullptr) {
                found->consumed = true;
                out.value = found->value;
                if (IsStale(found->value, key.source)) {
                    out.state = SyncStateNeedsReview;
                    ++summary.needsReview;
                }
            } else if (SyncEntry* renamed =
                           pairs[index].IsEmpty() ? nullptr : FindEntry(entries, pairs[index]);
                       renamed != nullptr) {
                renamed->consumed = true;
                out.value = renamed->value;
                out.state = HasText(renamed->value) ? SyncStateNeedsReview : TextCatalogStateNew;
                ++summary.renamed;
            } else if (SyncEntry* revived =
                           FindOld(oldKeys, key.key) != nullptr
                               ? nullptr
                               : FindRevival(newSources, retiredSources, retired, key.source);
                       revived != nullptr) {
                revived->consumed = true;
                out.value = revived->value;
                out.state = SyncStateNeedsReview;
                out.revived = true;
                ++summary.revived;
            } else {
                ++summary.added;
            }

            if (auto pushed = outEntries.TryPushBack(out); !pushed) {
                return pushed;
            }
        }

        // 남은 언어 항목: 다른 루트가 가진 키의 번역은 그 파일에 둔다(7.2절 — 플러그인·프로젝트
        // 언어 파일이 다른 루트의 키를 번역할 수 있다). 나머지는 Retired로 옮기거나 버린다.
        for (const SyncEntry& entry : entries) {
            if (entry.consumed) {
                continue;
            }

            if (const usize owned = FindKey(entry.key); owned != SyncNotFound) {
                SyncOutEntry out{entry.key, SyncFileStem(paths_[entry.file].View()), entry.value,
                                 StringView(), false};
                if (IsStale(entry.value, keys_[owned].source)) {
                    out.state = SyncStateNeedsReview;
                    ++summary.needsReview;
                }

                if (auto pushed = outEntries.TryPushBack(out); !pushed) {
                    return pushed;
                }

                continue;
            }

            if (!HasText(entry.value)) {
                ++summary.dropped;
                continue;
            }

            const SyncOldKey* old = FindOld(oldKeys, entry.key);
            StringView source;
            if (old != nullptr && !old->source.IsEmpty()) {
                source = old->source;
            } else {
                (void)SyncStringField(entry.value, SyncTranslatedFromField, source);
            }

            // 언어 항목의 같은 이름 필드는 Retired가 정한 값으로 바뀐다.
            for (const StringView field : SyncRetiredOwnFields) {
                if (entry.value.Find(field).IsValid()) {
                    if (auto reported = Diagnose(
                            TextSyncSeverity::Warning, paths_[entry.file].View(), entry.position,
                            "the field '{}' of entry '{}' is replaced when the entry "
                            "moves to Retired.json5",
                            field, entry.key);
                        !reported) {
                        return reported;
                    }
                }
            }

            if (auto pushed =
                    retiredOut.TryPushBack(SyncRetiredOut{entry.key, source, entry.value, true});
                !pushed) {
                return pushed;
            }

            ++summary.retired;
        }

        // 남은 Retired 항목(새로 옮긴 같은 키는 새 것이 이긴다 — 새로 옮긴 항목은 키 순이다).
        const usize freshCount = retiredOut.Size();
        for (const SyncEntry& entry : retired) {
            if (entry.consumed) {
                continue;
            }

            usize first = 0;
            usize last = 0;
            SyncEqualRange(
                Span<const SyncRetiredOut>(retiredOut.Data(), freshCount), entry.key,
                [](const SyncRetiredOut& fresh) noexcept { return fresh.key; }, first, last);
            if (first == last) {
                StringView source;
                (void)SyncStringField(entry.value, SyncSourceField, source);
                if (auto pushed = retiredOut.TryPushBack(
                        SyncRetiredOut{entry.key, source, entry.value, false});
                    !pushed) {
                    return pushed;
                }
            }
        }

        algo::Sort(retiredOut.View(),
                   [](const SyncRetiredOut& left, const SyncRetiredOut& right) noexcept {
                       return StringView::CompareBytes(left.key, right.key) < 0;
                   });
        algo::Sort(
            outEntries.View(), [](const SyncOutEntry& left, const SyncOutEntry& right) noexcept {
                const int domain = StringView::CompareBytes(left.domain, right.domain);
                return domain != 0 ? domain < 0 : StringView::CompareBytes(left.key, right.key) < 0;
            });
        return Result<void>::Success();
    }

    // 되살릴 Retired 항목이다: 그 원문의 Retired 항목이 하나뿐이고 이 루트의 새 키 가운데 그
    // 원문이 하나뿐일 때만(호출자가 키가 새 키인지 본다).
    static SyncEntry* FindRevival(const Array<StringView>& newSources,
                                  const Array<SyncRetiredSource>& retiredSources,
                                  Array<SyncEntry>& retired, StringView source) noexcept {
        usize first = 0;
        usize last = 0;
        SyncEqualRange(
            Span<const SyncRetiredSource>(retiredSources.Data(), retiredSources.Size()), source,
            [](const SyncRetiredSource& entry) noexcept { return entry.source; }, first, last);
        if (last - first != 1 || retired[retiredSources[first].index].consumed) {
            return nullptr;
        }

        SyncEntry* candidate = &retired[retiredSources[first].index];
        SyncEqualRange(
            Span<const StringView>(newSources.Data(), newSources.Size()), source,
            [](StringView entry) noexcept { return entry; }, first, last);
        return last - first == 1 ? candidate : nullptr;
    }

    // 언어 파일 하나의 내용이다. entries는 그 domain의 항목(키 순)이다.
    Result<void> BuildLanguageFile(StringView culture, StringView domain,
                                   Span<const SyncOutEntry> entries,
                                   StringBuilderBase& text) const noexcept {
        JsonWriterOptions options;
        options.mode = JsonNumberMode::Preserve;
        JsonWriter writer(text, options);
        if (auto begun = BeginTextFile(writer, culture, domain, StringView(), SyncTextsField);
            !begun) {
            return begun;
        }

        for (const SyncOutEntry& entry : entries) {
            if (auto written = writer.Key(entry.key); !written) {
                return written;
            }

            if (auto written = writer.BeginObject(); !written) {
                return written;
            }

            const StringView state =
                !entry.value.IsValid() && entry.state.IsEmpty() ? TextCatalogStateNew : entry.state;
            const TextFieldOverride stateOverride[] = {{SyncStateField, state}};
            if (auto written = WriteTextEntryFields(
                    writer, entry.value, Span<const StringView>(TextLanguageFieldOrder),
                    state.IsEmpty() ? Span<const TextFieldOverride>()
                                    : Span<const TextFieldOverride>(stateOverride),
                    entry.revived ? Span<const StringView>(SyncRetiredOwnFields)
                                  : Span<const StringView>(),
                    allocator_);
                !written) {
                return written;
            }

            if (auto written = writer.EndObject(); !written) {
                return written;
            }
        }

        return EndTextFile(writer);
    }

    Result<void> BuildRetiredFile(StringView culture, const Array<SyncRetiredOut>& entries,
                                  StringBuilderBase& text) const noexcept {
        JsonWriterOptions options;
        options.mode = JsonNumberMode::Preserve;
        JsonWriter writer(text, options);
        if (auto begun =
                BeginTextFile(writer, culture, StringView(), StringView(), TextSyncRetiredMember);
            !begun) {
            return begun;
        }

        for (const SyncRetiredOut& entry : entries) {
            if (auto written = writer.Key(entry.key); !written) {
                return written;
            }

            if (auto written = writer.BeginObject(); !written) {
                return written;
            }

            if (entry.fresh) {
                // 새로 옮긴 항목: 없어질 때의 원문(알 수 없으면 빈 문자열 — 되살리기 후보가
                // 아니다)과 오늘 날짜를 앞에 적는다.
                if (auto written = writer.Key(SyncSourceField); !written) {
                    return written;
                }

                if (auto written = writer.String(entry.source); !written) {
                    return written;
                }

                if (auto written = writer.Key(SyncDateField); !written) {
                    return written;
                }

                if (auto written = writer.String(date_); !written) {
                    return written;
                }

                if (auto written = WriteTextEntryFields(
                        writer, entry.value, Span<const StringView>(TextLanguageFieldOrder),
                        Span<const TextFieldOverride>(),
                        Span<const StringView>(SyncRetiredOwnFields), allocator_);
                    !written) {
                    return written;
                }
            } else if (auto written = WriteTextEntryFields(
                           writer, entry.value, Span<const StringView>(SyncRetiredFieldOrder),
                           Span<const TextFieldOverride>(), Span<const StringView>(), allocator_);
                       !written) {
                return written;
            }

            if (auto written = writer.EndObject(); !written) {
                return written;
            }
        }

        return EndTextFile(writer);
    }

    // domain 목록(키 순 rootKeys에서 이름 순, 중복 없음)이다.
    Result<void> RootDomains(const Array<usize>& rootKeys,
                             Array<StringView>& domains) const noexcept {
        domains.Clear();
        for (const usize index : rootKeys) {
            if (auto pushed = domains.TryPushBack(keys_[index].domain); !pushed) {
                return pushed;
            }
        }

        algo::Sort(domains.View(), [](StringView left, StringView right) noexcept {
            return StringView::CompareBytes(left, right) < 0;
        });
        usize kept = 0;
        for (usize index = 0; index < domains.Size(); ++index) {
            if (kept == 0 || domains[kept - 1] != domains[index]) {
                domains[kept++] = domains[index];
            }
        }

        return domains.TryResize(kept);
    }

    // `<stem>.json5`다.
    static Result<void> FileName(StringView stem, StringBuilderBase& name) noexcept {
        name.Clear();
        name.Append(stem);
        name.Append(TextCatalogFileExtension);
        return name.Status();
    }

    // 남지 않는 domain의 파일 하나를 지우기로 계획한다. 남는 domain과 대소문자만 다르면 지우지 않고
    // 오류다(대소문자를 가리지 않는 파일 시스템에서는 새로 쓴 파일을 지우게 된다). 에셋 범위는
    // 이름 구성 요소 키(TryMakeNameComponentKey — 대소문자·NFC/NFD만 다름)로 견준다(7.3절 "LZ5c3a
    // 구현 규칙" — 남은 파일 비교).
    Result<void> PlanStaleFile(StringView path, const Array<StringView>& domains) noexcept {
        const StringView stem = SyncFileStem(path);
        StringBuilder<SyncPathBytes> stemKey(allocator_);
        StringBuilder<SyncPathBytes> domainKey(allocator_);
        bool keyed = false;
        if (scope_ == TextSyncScope::Assets) {
            auto made = TryMakeNameComponentKey(stem, stemKey);
            // 잘못된 UTF-8 이름은 키가 없다(ASCII 대소문자로만 견준다).
            if (!made && made.Error() != ErrorCode::InvalidArgument) {
                return made;
            }

            keyed = static_cast<bool>(made);
        }

        for (const StringView domain : domains) {
            if (domain == stem) {
                return Result<void>::Success();
            }

            bool same = EqualsIgnoringAsciiCase(domain, stem);
            if (!same && keyed) {
                domainKey.Clear();
                if (auto made = TryMakeNameComponentKey(domain, domainKey); !made) {
                    return made;
                }

                same = domainKey.View() == stemKey.View();
            }

            if (!same) {
                continue;
            }

            if (scope_ == TextSyncScope::Assets) {
                return Diagnose(TextSyncSeverity::Error, path, SyncWholeFile,
                                "the file name differs from content folder '{}' only in letter "
                                "case or normalization; rename the file to '{}{}' in every "
                                "translation folder and run text-sync again",
                                domain, domain, TextCatalogFileExtension);
            }

            return Diagnose(TextSyncSeverity::Error, path, SyncWholeFile,
                            "the file name differs from module '{}' only in letter case; "
                            "rename the file to '{}{}' in every translation folder and run "
                            "text-sync again",
                            domain, domain, TextCatalogFileExtension);
        }

        return PlanRemoval(path);
    }

    // languageFiles(paths_ 색인)에서 이름이 `<domain>.json5`인 파일이다(없으면 SyncNotFound).
    usize FindLanguageFile(const Array<usize>& languageFiles, StringView domain) const noexcept {
        for (const usize file : languageFiles) {
            if (SyncFileStem(paths_[file].View()) == domain) {
                return file;
            }
        }

        return SyncNotFound;
    }

    // 언어 파일 하나를 계획한다. 있던 파일의 항목을 같은 규칙으로 쓴 내용이 새 내용과 같으면 그대로
    // 둔다(항목이 바뀌지 않은 파일의 주석·형식을 지킨다 — 7.3절 "쓰기").
    Result<void> PlanLanguageFile(StringView directory, StringView culture, StringView domain,
                                  Span<const SyncOutEntry> outEntries,
                                  const Array<SyncEntry>& entries,
                                  const Array<usize>& languageFiles) noexcept {
        StringBuilder<SyncFileBytes> text(allocator_);
        if (auto built = BuildLanguageFile(culture, domain, outEntries, text); !built) {
            return built;
        }

        if (const usize file = FindLanguageFile(languageFiles, domain); file != SyncNotFound) {
            Array<SyncOutEntry> existing(allocator_);
            for (const SyncEntry& entry : entries) {
                if (entry.file == file) {
                    if (auto pushed = existing.TryPushBack(
                            SyncOutEntry{entry.key, domain, entry.value, StringView(), false});
                        !pushed) {
                        return pushed;
                    }
                }
            }

            StringBuilder<SyncFileBytes> before(allocator_);
            if (auto built = BuildLanguageFile(
                    culture, domain, Span<const SyncOutEntry>(existing.Data(), existing.Size()),
                    before);
                !built) {
                return built;
            }

            if (before.View() == text.View()) {
                return Result<void>::Success();
            }
        }

        StringBuilder<SyncPathBytes> name(allocator_);
        if (auto named = FileName(domain, name); !named) {
            return named;
        }

        return PlanFile(directory, name.View(), text.View());
    }

    // Retired 파일을 계획한다(항목이 없으면 지우고, 있던 항목과 같으면 그대로 둔다).
    Result<void> PlanRetiredFile(StringView directory, StringView culture,
                                 const Array<SyncRetiredOut>& retiredOut,
                                 const Array<SyncEntry>& retired, usize retiredFile) noexcept {
        if (retiredOut.IsEmpty()) {
            return retiredFile == SyncNotFound ? Result<void>::Success()
                                               : PlanRemoval(paths_[retiredFile].View());
        }

        StringBuilder<SyncFileBytes> text(allocator_);
        if (auto built = BuildRetiredFile(culture, retiredOut, text); !built) {
            return built;
        }

        if (retiredFile != SyncNotFound) {
            Array<SyncRetiredOut> existing(allocator_);
            for (const SyncEntry& entry : retired) {
                StringView source;
                (void)SyncStringField(entry.value, SyncSourceField, source);
                if (auto pushed =
                        existing.TryPushBack(SyncRetiredOut{entry.key, source, entry.value, false});
                    !pushed) {
                    return pushed;
                }
            }

            StringBuilder<SyncFileBytes> before(allocator_);
            if (auto built = BuildRetiredFile(culture, existing, before); !built) {
                return built;
            }

            if (before.View() == text.View()) {
                return Result<void>::Success();
            }
        }

        StringBuilder<SyncPathBytes> name(allocator_);
        if (auto named = FileName(TextCatalogRetiredStem, name); !named) {
            return named;
        }

        return PlanFile(directory, name.View(), text.View());
    }

    Result<void> PlanRoot(usize root) noexcept {
        const StringView folder = roots_[root].localizationFolder.View();
        Array<usize> rootKeys(allocator_);
        if (auto collected = RootKeys(root, rootKeys); !collected) {
            return collected;
        }

        Array<StringView> domains(allocator_);
        if (auto listed = RootDomains(rootKeys, domains); !listed) {
            return listed;
        }

        Array<SyncOldKey> oldKeys(allocator_);
        Array<String> enFiles(allocator_);
        if (auto read = ReadOldSources(folder, oldKeys, enFiles); !read) {
            return read;
        }

        Array<StringView> pairs(allocator_);
        if (auto found = FindRenames(rootKeys, oldKeys, pairs); !found) {
            return found;
        }

        // 새 키(옛 en에 없는 키)의 원문이다(되살리기 — 원문 순).
        Array<StringView> newSources(allocator_);
        for (const usize index : rootKeys) {
            if (FindOld(oldKeys, keys_[index].key) == nullptr) {
                if (auto pushed = newSources.TryPushBack(keys_[index].source); !pushed) {
                    return pushed;
                }
            }
        }

        algo::Sort(newSources.View(), [](StringView left, StringView right) noexcept {
            return StringView::CompareBytes(left, right) < 0;
        });

        // 원문 언어 파일(도구 소유 — byte가 다르면 다시 쓴다).
        String enDirectory(allocator_);
        if (auto joined = ScopeDirectory(folder, SourceCultureFolder, enDirectory); !joined) {
            return joined;
        }

        StringBuilder<SyncPathBytes> name(allocator_);
        for (const StringView domain : domains) {
            StringBuilder<SyncFileBytes> text(allocator_);
            if (auto built = BuildSourceFile(domain, rootKeys, text); !built) {
                return built;
            }

            if (auto named = FileName(domain, name); !named) {
                return named;
            }

            if (auto planned = PlanFile(enDirectory.View(), name.View(), text.View()); !planned) {
                return planned;
            }
        }

        for (const String& path : enFiles) {
            if (auto planned = PlanStaleFile(path.View(), domains); !planned) {
                return planned;
            }
        }

        // 언어 폴더.
        Array<String> folders(allocator_);
        bool exists = false;
        if (auto listed = ListDirectoryFolders(files_, folder, folders, exists); !listed) {
            return listed;
        }

        Array<SyncEntry> entries(allocator_);
        Array<SyncEntry> retired(allocator_);
        Array<usize> languageFiles(allocator_);
        Array<SyncOutEntry> outEntries(allocator_);
        Array<SyncRetiredOut> retiredOut(allocator_);
        Array<StringView> cultureDomains(allocator_);
        // 언어 폴더의 문서는 그 폴더를 계획한 뒤 놓는다(옛 en 문서는 이 루트 끝까지 둔다).
        const usize documentMark = documents_.Size();
        for (const String& culture : folders) {
            if (culture.View() == SourceCultureFolder) {
                continue;
            }

            entries.Clear();
            retired.Clear();
            if (auto released = documents_.TryResize(documentMark); !released) {
                return released;
            }

            String directory(allocator_);
            if (auto joined = ScopeDirectory(folder, culture.View(), directory); !joined) {
                return joined;
            }

            // 건너뛰는 언어 폴더의 Warning은 코드 문구 범위가 한 번만 낸다.
            auto parsed = CultureTag::Parse(culture.View());
            if (IdKeyed() && (!parsed || parsed.Value().View() != culture.View() ||
                              IsPseudoCulture(parsed.Value()))) {
                continue;
            }

            if (!parsed || parsed.Value().View() != culture.View()) {
                if (auto reported =
                        Diagnose(TextSyncSeverity::Warning, directory.View(), SyncWholeFile,
                                 "the folder name is not a normalized culture tag; "
                                 "it is not synchronized (and not read at run time)");
                    !reported) {
                    return reported;
                }

                continue;
            }

            // 의사 culture(en-XA·ar-XB)의 글은 원문에서 만든다. 번역 파일이 아니다.
            if (IsPseudoCulture(parsed.Value())) {
                if (auto reported =
                        Diagnose(TextSyncSeverity::Warning, directory.View(), SyncWholeFile,
                                 "the folder is a pseudo culture; pseudo text is generated from "
                                 "the source text, so it is not synchronized (and not read at "
                                 "run time)");
                    !reported) {
                    return reported;
                }

                continue;
            }

            bool ok = true;
            usize retiredFile = SyncNotFound;
            if (auto read = ReadLanguage(directory.View(), culture.View(), entries, retired,
                                         languageFiles, retiredFile, ok);
                !read) {
                return read;
            }

            if (!ok) {
                continue;
            }

            TextSyncCultureSummary summary;
            summary.scope = scope_;
            if (auto assigned = summary.localizationFolder.TryAssign(folder); !assigned) {
                return assigned;
            }

            if (auto assigned = summary.culture.TryAssign(culture.View()); !assigned) {
                return assigned;
            }

            if (auto reconciled = ReconcileLanguage(rootKeys, pairs, oldKeys, newSources, entries,
                                                    retired, outEntries, retiredOut, summary);
                !reconciled) {
                return reconciled;
            }

            // domain마다 한 파일(outEntries는 domain·키 순이다).
            cultureDomains.Clear();
            usize begin = 0;
            while (begin < outEntries.Size()) {
                const StringView domain = outEntries[begin].domain;
                usize end = begin + 1;
                while (end < outEntries.Size() && outEntries[end].domain == domain) {
                    ++end;
                }

                if (auto planned = PlanLanguageFile(
                        directory.View(), culture.View(), domain,
                        Span<const SyncOutEntry>(outEntries.Data() + begin, end - begin), entries,
                        languageFiles);
                    !planned) {
                    return planned;
                }

                if (auto pushed = cultureDomains.TryPushBack(domain); !pushed) {
                    return pushed;
                }

                begin = end;
            }

            for (const usize file : languageFiles) {
                if (auto planned = PlanStaleFile(paths_[file].View(), cultureDomains); !planned) {
                    return planned;
                }
            }

            if (auto planned = PlanRetiredFile(directory.View(), culture.View(), retiredOut,
                                               retired, retiredFile);
                !planned) {
                return planned;
            }

            if (auto pushed = out_.cultures.TryPushBack(Move(summary)); !pushed) {
                return pushed;
            }
        }

        return Result<void>::Success();
    }

    Result<void> Record(TextSyncChangeKind kind, StringView path) noexcept {
        TextSyncChange change;
        change.kind = kind;
        if (auto assigned = change.path.TryAssign(path); !assigned) {
            return assigned;
        }

        return out_.changes.TryPushBack(Move(change));
    }

    Allocator& allocator_;
    platform::FileSystem& files_;
    Span<const TextSyncRoot> roots_;
    StringView date_;
    TextSyncMode mode_;
    // 범위다(코드 문구 domains, `Meta` 하위 폴더 metadataDomains, `Assets` 하위 폴더 assetDomains).
    TextSyncScope scope_;
    TextSyncResult& out_;
    // 합친 키(키 순)와 그 소유 루트다.
    Array<SyncKey> keys_;
    Array<usize> keyRoots_;
    // 읽은 문서(JsonValue가 빌린다)와 언어·Retired 파일 경로(SyncEntry::file)다.
    Array<UniquePtr<JsonDocument>> documents_;
    Array<String> paths_;
    Array<SyncPlannedFile> planned_;
    Array<String> removals_;
    Array<uint8> bytes_;
    // 원문 서식 읽기(합치기의 서식 검사와 args 파생)다.
    TextPatternOutline outline_;
    // 에셋 범위에서 지금 검사하는 루트의 domain 비교 키(domain 순 — CheckAssetDomainName)다.
    Array<String> assetKeys_;
    // 에셋 범위에서 모든 루트의 메타데이터 문구 키(byte 순)다. 같은 id가 메타데이터 문구이기도 한
    // 에셋 문구를 찾는다(MergeAssets).
    Array<StringView> metadataKeys_;
};

} // namespace

TextSyncText::TextSyncText() noexcept
    : key(TextAllocator()), source(TextAllocator()), note(TextAllocator()),
      context(TextAllocator()), asset(TextAllocator()), field(TextAllocator()),
      file(TextAllocator()) {
}

TextSyncDomain::TextSyncDomain() noexcept : name(TextAllocator()), texts(TextAllocator()) {
}

TextSyncRoot::TextSyncRoot() noexcept
    : localizationFolder(TextAllocator()), domains(TextAllocator()),
      metadataDomains(TextAllocator()), assetDomains(TextAllocator()) {
}

TextSyncDiagnostic::TextSyncDiagnostic() noexcept
    : file(TextAllocator()), message(TextAllocator()) {
}

TextSyncChange::TextSyncChange() noexcept : path(TextAllocator()) {
}

TextSyncCultureSummary::TextSyncCultureSummary() noexcept
    : localizationFolder(TextAllocator()), culture(TextAllocator()) {
}

TextSyncResult::TextSyncResult() noexcept
    : diagnostics(TextAllocator()), changes(TextAllocator()), cultures(TextAllocator()) {
}

namespace {

// 입력 계약(7.3절 "LZ5a2a 구현 규칙"·"LZ5c3a 구현 규칙"): Keep인 범위의 문구가 없고, 코드 문구에는
// context·asset·field가, 메타데이터 문구에는 note·maxChars·asset·field가, 에셋 문구에는
// note·maxChars·context가 없고 asset·field가 비지 않는다. 쓰임(use)은 코드 domain만 갖는다.
bool SyncInputsAreValid(Span<const TextSyncRoot> roots, TextSyncMetadata metadata,
                        TextSyncAssets assets) noexcept {
    for (const TextSyncRoot& root : roots) {
        if (root.localizationFolder.View().IsEmpty()) {
            return false;
        }

        if (metadata == TextSyncMetadata::Keep && !root.metadataDomains.IsEmpty()) {
            return false;
        }

        if ((assets == TextSyncAssets::Keep || root.keepAssets) && !root.assetDomains.IsEmpty()) {
            return false;
        }

        for (const TextSyncDomain& domain : root.domains) {
            for (const TextSyncText& text : domain.texts) {
                if (!text.context.View().IsEmpty() || !text.asset.View().IsEmpty() ||
                    !text.field.View().IsEmpty()) {
                    return false;
                }
            }
        }

        for (const TextSyncDomain& domain : root.metadataDomains) {
            if (domain.use != TextDomainUse::Game) {
                return false;
            }

            for (const TextSyncText& text : domain.texts) {
                if (!text.note.View().IsEmpty() || text.maxChars != 0 ||
                    !text.asset.View().IsEmpty() || !text.field.View().IsEmpty()) {
                    return false;
                }
            }
        }

        for (const TextSyncDomain& domain : root.assetDomains) {
            if (domain.use != TextDomainUse::Game) {
                return false;
            }

            for (const TextSyncText& text : domain.texts) {
                if (!text.note.View().IsEmpty() || text.maxChars != 0 ||
                    !text.context.View().IsEmpty() || text.asset.View().IsEmpty() ||
                    text.field.View().IsEmpty()) {
                    return false;
                }
            }
        }
    }

    return true;
}

} // namespace

Result<void> SyncTextFiles(platform::FileSystem& files, Span<const TextSyncRoot> roots,
                           StringView date, TextSyncResult& out, TextSyncMode mode,
                           TextSyncMetadata metadata, TextSyncAssets assets) noexcept {
    out.diagnostics.Clear();
    out.errorCount = 0;
    out.changes.Clear();
    out.cultures.Clear();
    if (!IsValidTextSyncDate(date) || !SyncInputsAreValid(roots, metadata, assets)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 범위마다 따로 계획하고(키 공간·폴더가 다르다), 모든 범위에 오류가 없을 때만 쓴다. 지우기는
    // 모든 범위의 쓰기를 마친 뒤다.
    SyncRun code(files, roots, date, mode, TextSyncScope::Code, out);
    SyncRun meta(files, roots, date, mode, TextSyncScope::Metadata, out);
    SyncRun asset(files, roots, date, mode, TextSyncScope::Assets, out);
    SyncRun* runs[] = {&code, metadata == TextSyncMetadata::Sync ? &meta : nullptr,
                       assets == TextSyncAssets::Sync ? &asset : nullptr};
    for (SyncRun* run : runs) {
        if (run == nullptr) {
            continue;
        }

        if (auto planned = run->Plan(); !planned) {
            return planned;
        }
    }

    if (out.errorCount != 0) {
        return Result<void>::Success();
    }

    for (SyncRun* run : runs) {
        if (run == nullptr) {
            continue;
        }

        if (auto applied = run->ApplyWrites(); !applied) {
            return applied;
        }
    }

    for (SyncRun* run : runs) {
        if (run == nullptr) {
            continue;
        }

        if (auto applied = run->ApplyRemovals(); !applied) {
            return applied;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks

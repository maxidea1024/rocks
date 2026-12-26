#include <TextCatalog/CatalogFiles.h>

#include "CatalogReadRevision.h"
#include "TextCatalogLog.h"

#include <TextCatalog/CatalogInspection.h>
#include <TextCatalog/TranslatedTextCheck.h>

#include <ContentHashing/Blake3Hasher.h>
#include <Core/Algorithms.h>
#include <Core/FileRead.h>
#include <Core/Text/Json.h>
#include <Core/Text/NameComponent.h>
#include <Core/Text/StringBuilder.h>
#include <Localization/CodeTextId.h>
#include <Localization/Loc.h>
#include <Localization/MetadataTextId.h>
#include <Localization/Text.h>
#include <Localization/TextKey.h>
#include <Platform/Atomics.h>
#include <Platform/Memory.h>

namespace rocks {

namespace {

// 파일 머리 필드다(Docs/Design/Localization 7.2절).
constexpr StringView CatalogHeaderFormat = "format";
constexpr StringView CatalogHeaderCulture = "culture";
constexpr StringView CatalogHeaderDomain = "domain";
constexpr StringView CatalogHeaderTexts = "texts";
constexpr usize CatalogHeaderFieldCount = 4;
// 코드 범위 원문 언어 파일만 갖는 선택 필드다(도구 모듈 — 7.6절 "LZ5b2b 구현 규칙").
constexpr StringView CatalogHeaderUse = "use";

// 원문 항목 필드와 인자 종류다.
constexpr StringView CatalogSourceField = "source";
constexpr StringView CatalogNoteField = "note";
constexpr StringView CatalogArgsField = "args";
constexpr StringView CatalogMaxCharsField = "maxChars";
constexpr StringView CatalogAssetField = "asset";
constexpr StringView CatalogFieldField = "field";

// 메타데이터 원문 항목만 갖는 필드다(LZ5a2b — 원문은 CatalogSourceField).
constexpr StringView CatalogContextField = "context";

// 언어 항목 필드와 state 값이다.
constexpr StringView CatalogTextField = "text";
constexpr StringView CatalogTranslatedFromField = "translatedFrom";
constexpr StringView CatalogStateField = "state";
constexpr StringView CatalogAcceptedField = "accepted";
constexpr StringView CatalogStateTranslated = TextCatalogStateTranslated;
constexpr StringView CatalogStateReviewed = TextCatalogStateReviewed;
constexpr StringView CatalogStateNeedsReview = TextCatalogStateNeedsReview;

// 확정 해시의 16진수 글자다.
constexpr char CatalogHexDigits[] = "0123456789abcdef";
constexpr uint32 CatalogNibbleBits = 4;
constexpr uint8 CatalogNibbleMask = 0x0f;
constexpr usize CatalogHexPerByte = 2;

// 파일 전체에 대한 진단의 위치다(line·column 0).
constexpr JsonPosition CatalogWholeFile{0, 0, 0};

// 읽을 때마다 새 catalog revision의 계수다(0은 무효라 증가 뒤 값을 쓴다).
uint64 catalogReadRevision = 0;

struct CatalogTextRange {
    usize offset = 0;
    usize length = 0;
};

// 읽는 폴더 하나다. culture는 파일 머리가 가리켜야 하는 바깥 언어 폴더 태그이고(하위 폴더도
// 바깥 태그), scope가 Metadata면 root/culture/Meta, Assets면 root/culture/Assets를 읽는다.
struct CatalogFolder {
    StringView culture;
    bool source = false;
    TextCatalogScope scope = TextCatalogScope::Code;
};

// 원문 항목 args 선언 하나다.
struct CatalogArgumentRecord {
    CatalogTextRange name;
    TextArgumentKind kind = TextArgumentKind::Text;
};

struct CatalogSourceRecord {
    CatalogTextRange key;
    CatalogTextRange source;
    // 메모다(검사용 읽기만 담는다 — 실행 중 catalog는 쓰지 않는다).
    CatalogTextRange note;
    // 메타데이터 원문의 문맥이다(검사용 읽기만 담는다).
    CatalogTextRange context;
    // 에셋 원문의 에셋·에셋 안 자리다(검사용 읽기만 담는다 — 내보내기 메모).
    CatalogTextRange asset;
    CatalogTextRange field;
    // args 선언(arguments_의 구간)과 글자 수 한도(0은 없음)다.
    usize firstArgument = 0;
    usize argumentCount = 0;
    uint64 maxChars = 0;
    // 범위다(Metadata는 서식이 아니다 — 항목 검사는 글자 규칙만 본다).
    TextCatalogScope scope = TextCatalogScope::Code;
    // 이 키를 가진 원문 파일이 모두 도구 모듈의 것이다(MergeSources가 합친다).
    bool toolOnly = false;
    usize file = 0;
    JsonPosition position;
};

// 언어 항목 하나를 판정한 결과다.
enum class CatalogVerdict : uint8 {
    Rejected,       // 필드 검사나 항목 검사(7.9절)에서 거부했다(진단을 이미 냈다)
    NoText,         // 번역이 없다(원문이 보인다)
    Duplicate,      // 같은 키가 다른 언어 파일에도 있다
    UnknownKey,     // 원문 파일에 없는 키다
    SourceRejected, // 원문 항목이 있었지만 필드 검사에서 거부했다
    WrongFolder,    // 원문이 다른 범위다(Meta 파일의 에셋 id나 Assets 파일의 메타데이터 id)
    NotAccepted,    // 확정 전이고 Accepted 방식이다
    Stale,          // 확정했지만 낡은 번역이고 currentOnly 읽기다(진단 없음 — 7.6절 LZ5b2a)
    ToolText,       // 도구 문구이고 toolTexts = false 읽기다(진단 없음 — 7.6절 LZ5b2b)
    Included        // catalog에 넣는다
};

struct CatalogLanguageRecord {
    CatalogTextRange key;
    CatalogTextRange text;
    CatalogTextRange translatedFrom;
    CatalogTextRange accepted;
    // state 값이다(검사용 읽기만 담는다).
    CatalogTextRange state;
    bool hasText = false;
    bool hasAccepted = false;
    bool hasState = false;
    // state: reviewed다(원문 복사 경고를 끈다).
    bool reviewed = false;
    // Included이고 지금 원문 기준이다(항목 검사 대상 — 낡은 확정 항목은 원문이 보인다).
    bool current = false;
    // Included이고 확정 전이다(Preview 읽기 — 7.8절, CatalogEntry::unaccepted로 간다).
    bool unaccepted = false;
    CatalogVerdict verdict = CatalogVerdict::Rejected;
    uint64 revision = 0;
    // 범위다. Code가 아니면 keyId가 키를 읽은 TextId다(catalog의 id).
    TextCatalogScope scope = TextCatalogScope::Code;
    TextId keyId;
    // Duplicate면 같은 키가 있는 다른 파일이다.
    usize otherFile = 0;
    // 원문 항목(sources_ 색인)이다. Decide가 원문을 찾았을 때만 뜻이 있다.
    usize source = 0;
    usize file = 0;
    JsonPosition position;
    // text 필드 위치다(항목 검사 진단).
    JsonPosition textPosition;
};

bool CatalogIsOneOf(StringView value, StringView first, StringView second) noexcept {
    return value == first || value == second;
}

bool CatalogIsKnownState(StringView state) noexcept {
    return CatalogIsOneOf(state, TextCatalogStateNew, CatalogStateTranslated) ||
           CatalogIsOneOf(state, CatalogStateReviewed, CatalogStateNeedsReview);
}

// 경로의 파일 이름에서 번역 파일 확장자를 뺀 것(domain)이다.
StringView CatalogFileStem(StringView path) noexcept {
    usize start = 0;
    for (usize index = 0; index < path.ByteCount(); ++index) {
        if (path.Data()[index] == '/' || path.Data()[index] == '\\') {
            start = index + 1;
        }
    }

    const StringView name = path.SliceBytes(start, path.ByteCount() - start);
    if (!name.EndsWith(TextCatalogFileExtension, StringComparison::CaseSensitive)) {
        return name;
    }

    return name.SliceBytes(0, name.ByteCount() - TextCatalogFileExtension.ByteCount());
}

// name이 모듈 이름(코드 문구 키 segment 하나 — [A-Za-z0-9_]+)인지다. Meta 파일 이름 규칙이다.
bool CatalogIsModuleName(StringView name) noexcept {
    return IsValidTextKey(name) && TextKeyArea(name).ByteCount() == name.ByteCount();
}

// 원문 언어 폴더와 언어 폴더의 파일을 읽어 catalog를 만든다. 문구 allocator를 쓴다.
class CatalogFileReader {
public:
    CatalogFileReader(platform::FileSystem& files, TextCatalogReadResult& result,
                      TextCatalogFileMemory* memory) noexcept
        : allocator_(TextAllocator()), files_(files), result_(result), memory_(memory),
          pool_(allocator_), paths_(allocator_), sources_(allocator_), arguments_(allocator_),
          sourceOrder_(allocator_), languages_(allocator_), rejectedSources_(allocator_),
          rejectedFiles_(allocator_), bytes_(allocator_), document_(allocator_),
          declarations_(allocator_) {
    }

    // 모든 루트의 원문 언어 폴더를 읽어 키로 합치고, culture가 비어 있지 않으면 모든 루트의 그
    // 언어 폴더를 읽는다(ReadCultureCatalog·ReadSourceTexts·InspectCultureFiles가 같은 순서로
    // 읽는다). SetReadsMetadata 뒤면 루트마다 각 폴더 다음에 그 Meta 하위 폴더도, SetReadsAssets
    // 뒤면 그다음 Assets 하위 폴더도 읽는다.
    Result<void> ReadRoots(Span<const StringView> roots, StringView culture) noexcept {
        for (const StringView root : roots) {
            if (auto read = ReadCultureFolders(root, SourceCultureFolder, true); !read) {
                return read;
            }
        }

        if (auto merged = MergeSources(); !merged) {
            return merged;
        }

        if (culture.IsEmpty()) {
            return Result<void>::Success();
        }

        for (const StringView root : roots) {
            if (auto read = ReadCultureFolders(root, culture, false); !read) {
                return read;
            }
        }

        return Result<void>::Success();
    }

    // 실행 중 catalog 읽기와 검사용 읽기가 쓴다(ReadRoots 전에 부른다): Meta 하위 폴더도 읽는다.
    // 코드 문구 등록부 읽기(ReadSourceTexts)는 부르지 않는다.
    void SetReadsMetadata() noexcept {
        readsMetadata_ = true;
    }

    // 실행 중 catalog 읽기와 검사용 읽기가 쓴다(ReadRoots 전에 부른다): Assets 하위 폴더도
    // 읽는다(7.2절 "LZ5c3b1 구현 규칙", 7.7절 "LZ5c3b2 구현 규칙").
    void SetReadsAssets() noexcept {
        readsAssets_ = true;
    }

    // 읽기 범위의 domain 고르기와 낡은 번역·도구 문구 빼기다(ReadRoots 전에 부른다 — domains는
    // 검사를 마친 목록이고 읽는 동안 살아 있다). Meta·Assets를 읽을지는 부르는 쪽이
    // SetReadsMetadata·SetReadsAssets로 정한다.
    void SetScope(const TextCatalogReadScope& scope) noexcept {
        currentOnly_ = scope.currentOnly;
        toolTexts_ = scope.toolTexts;
        domains_ = scope.domains;
    }

    // stem의 파일을 읽는 범위인지다(domains_가 비면 모두).
    bool InScope(StringView stem) const noexcept {
        if (domains_.IsEmpty()) {
            return true;
        }

        for (const StringView domain : domains_) {
            if (domain == stem) {
                return true;
            }
        }

        return false;
    }

    // root/culture와 (SetReadsMetadata 뒤면) root/culture/Meta, (SetReadsAssets 뒤면)
    // root/culture/Assets를 읽는다.
    Result<void> ReadCultureFolders(StringView root, StringView culture, bool source) noexcept {
        if (auto read = ReadFolder(root, CatalogFolder{culture, source, TextCatalogScope::Code});
            !read) {
            return read;
        }

        if (readsMetadata_) {
            if (auto read =
                    ReadFolder(root, CatalogFolder{culture, source, TextCatalogScope::Metadata});
                !read) {
                return read;
            }
        }

        if (!readsAssets_) {
            return Result<void>::Success();
        }

        return ReadFolder(root, CatalogFolder{culture, source, TextCatalogScope::Assets});
    }

    // root/folder의 번역 파일을 이름 순으로 읽는다. 폴더가 없으면 아무것도 하지 않는다.
    Result<void> ReadFolder(StringView root, const CatalogFolder& folder) noexcept {
        StringBuilder<256> directory(allocator_);
        directory.Append(root);
        if (!root.EndsWith("/", StringComparison::CaseSensitive) &&
            !root.EndsWith("\\", StringComparison::CaseSensitive)) {
            directory.Append("/");
        }

        directory.Append(folder.culture);
        if (const StringView subfolder = TextCatalogScopeFolder(folder.scope);
            !subfolder.IsEmpty()) {
            directory.Append("/");
            directory.Append(subfolder);
        }

        if (auto built = directory.Status(); !built) {
            return built;
        }

        Array<String> paths(allocator_);
        bool exists = false;
        if (auto listed = ListDirectoryFiles(files_, directory.View(), TextCatalogFileExtension,
                                             paths, exists);
            !listed) {
            return listed;
        }

        for (String& path : paths) {
            const StringView stem = CatalogFileStem(path.View());
            // 범위 밖 파일은 열지 않는다(진단 없음 — 7.6절 "LZ5b2a 구현 규칙").
            if (!InScope(stem)) {
                continue;
            }

            if (folder.source) {
                ++sourceFiles_;
            }

            // 예약 파일은 대소문자를 가리지 않는다(그런 파일 시스템에서 같은 파일이다).
            if (!folder.source && (EqualsIgnoringAsciiCase(stem, TextCatalogRetiredStem) ||
                                   EqualsIgnoringAsciiCase(stem, TextCatalogWaiversStem))) {
                continue;
            }

            if (auto read = ReadFile(Move(path), folder); !read) {
                return read;
            }
        }

        return Result<void>::Success();
    }

    // 원문 항목을 키로 합친다. 같은 키의 원문이 다르면 AlreadyExists다(4.3절).
    Result<void> MergeSources() noexcept {
        Array<usize> order(allocator_);
        if (auto sized = order.TryResize(sources_.Size()); !sized) {
            return sized;
        }

        for (usize index = 0; index < order.Size(); ++index) {
            order[index] = index;
        }

        algo::Sort(order.View(), [this](usize left, usize right) noexcept {
            const int compared =
                StringView::CompareBytes(View(sources_[left].key), View(sources_[right].key));
            return compared != 0 ? compared < 0 : left < right;
        });

        algo::Sort(rejectedSources_.View(),
                   [this](const CatalogTextRange& left, const CatalogTextRange& right) noexcept {
                       return StringView::CompareBytes(View(left), View(right)) < 0;
                   });

        for (const usize index : order) {
            const CatalogSourceRecord& record = sources_[index];
            if (!sourceOrder_.IsEmpty()) {
                CatalogSourceRecord& kept = sources_[sourceOrder_[sourceOrder_.Size() - 1]];
                if (View(kept.key) == View(record.key)) {
                    if (View(kept.source) != View(record.source) ||
                        !HaveSameDeclarations(kept, record)) {
                        Log::Error(textcatalog::LogTextCatalog,
                                   "Text key '{Key}' has a different source text, args or "
                                   "maxChars in "
                                   "{FirstFile}:{FirstLine}:{FirstColumn} and "
                                   "{SecondFile}:{SecondLine}:{SecondColumn}",
                                   View(record.key), paths_[kept.file].View(), kept.position.line,
                                   kept.position.column, paths_[record.file].View(),
                                   record.position.line, record.position.column);
                        return Result<void>::Failure(ErrorCode::AlreadyExists);
                    }

                    // 하나라도 게임 모듈의 파일이면 게임 문구다(빠지지 않게).
                    kept.toolOnly = kept.toolOnly && record.toolOnly;
                    continue;
                }
            }

            if (auto pushed = sourceOrder_.TryPushBack(index); !pushed) {
                return pushed;
            }
        }

        return Result<void>::Success();
    }

    // 읽은 원문 언어 파일 수다(ReadFolder의 sourceFolder 읽기 — 거부한 파일 포함).
    usize SourceFileCount() const noexcept {
        return sourceFiles_;
    }

    // 원문 항목이 코드 문구 등록부(SetCodeTextRegistry — Loc 원문과 같은 규칙)에 들어갈 수 없는
    // 까닭이다. 들어갈 수 있으면 빈 값이다.
    static StringView CodeTextProblem(StringView key, StringView source) noexcept {
        if (!IsValidTextKey(key)) {
            return "the key is not a valid code text key";
        }

        if (source.IsEmpty()) {
            return "the source text is empty";
        }

        if (source.ByteCount() > MaxTextLiteralBytes) {
            return "the source text is longer than the code text limit";
        }

        if (platform::FindByte(source.Data(), '\0', source.ByteCount()) != nullptr) {
            return "the source text contains NUL";
        }

        if (!source.ValidateUtf8()) {
            return "the source text is not valid UTF-8";
        }

        return StringView();
    }

    // 합친 원문 항목(MergeSources 뒤)을 out의 texts·storage로 옮긴다(키 byte 순). 등록부에 들어갈
    // 수 없는 항목은 Error 진단 뒤 뺀다(하나 때문에 등록부 전체가 거부되지 않게 — 7.3절).
    Result<void> CollectSources(TextSourceReadResult& out) noexcept {
        usize bytes = 0;
        for (const usize index : sourceOrder_) {
            bytes += sources_[index].key.length + sources_[index].source.length;
        }

        if (auto reserved = out.storage.TryReserve(bytes); !reserved) {
            return reserved;
        }

        if (auto reserved = out.texts.TryReserve(sourceOrder_.Size()); !reserved) {
            return reserved;
        }

        // 자리를 먼저 잡았으므로 storage는 옮겨지지 않는다(뷰가 그대로 유효하다).
        for (const usize index : sourceOrder_) {
            const CatalogSourceRecord& record = sources_[index];
            if (!toolTexts_ && record.toolOnly) {
                continue;
            }

            const usize keyOffset = out.storage.Size();
            const StringView key = View(record.key);
            const StringView source = View(record.source);
            if (const StringView problem = CodeTextProblem(key, source); !problem.IsEmpty()) {
                if (auto reported =
                        Diagnose(TextCatalogSeverity::Error, record.file, record.position,
                                 "text '{}' cannot be a code text: {}", key, problem);
                    !reported) {
                    return reported;
                }

                continue;
            }

            (void)out.storage.TryAppend(Span<const char>(key.Data(), key.ByteCount()));
            (void)out.storage.TryAppend(Span<const char>(source.Data(), source.ByteCount()));
            const char* stored = out.storage.Data() + keyOffset;
            (void)out.texts.TryPushBack(
                CodeTextSource{StringView(stored, key.ByteCount()),
                               StringView(stored + key.ByteCount(), source.ByteCount())});
        }

        return Result<void>::Success();
    }

    // 두 원문 항목의 args 선언(이름·형식 집합)과 글자 수 한도가 같은지다.
    bool HaveSameDeclarations(const CatalogSourceRecord& left,
                              const CatalogSourceRecord& right) const noexcept {
        if (left.maxChars != right.maxChars || left.argumentCount != right.argumentCount) {
            return false;
        }

        for (usize index = 0; index < left.argumentCount; ++index) {
            const CatalogArgumentRecord& wanted = arguments_[left.firstArgument + index];
            bool found = false;
            for (usize other = 0; other < right.argumentCount && !found; ++other) {
                const CatalogArgumentRecord& candidate = arguments_[right.firstArgument + other];
                found = View(candidate.name) == View(wanted.name) && candidate.kind == wanted.kind;
            }

            if (!found) {
                return false;
            }
        }

        return true;
    }

    // 언어 항목을 판정해 진단을 내고 catalog를 만든다.
    Result<void> Build(const CultureTag& culture, TextCatalogReadMode mode) noexcept {
        if (auto judged = Judge(mode); !judged) {
            return judged;
        }

        usize included = 0;
        for (CatalogLanguageRecord& record : languages_) {
            if (record.verdict == CatalogVerdict::Included && record.current) {
                if (auto checked = CheckItem(record, culture); !checked) {
                    return checked;
                }
            }

            if (auto reported = Report(record); !reported) {
                return reported;
            }

            if (record.verdict == CatalogVerdict::Included) {
                ++included;
            }
        }

        if (included > MaxCatalogEntries) {
            return Result<void>::Failure(ErrorCode::CapacityExceeded);
        }

        Array<CatalogEntry> entries(allocator_);
        if (auto reserved = entries.TryReserve(included); !reserved) {
            return reserved;
        }

        for (const CatalogLanguageRecord& record : languages_) {
            if (record.verdict != CatalogVerdict::Included) {
                continue;
            }

            CatalogEntry entry;
            entry.id = record.scope != TextCatalogScope::Code ? record.keyId
                                                              : CodeKeyTextId(View(record.key));
            entry.sourceRevision = record.revision;
            entry.translation = View(record.text);
            entry.unaccepted = record.unaccepted;
            (void)entries.TryPushBack(entry);
        }

        const uint64 revision = textcatalog::NextCatalogReadRevision();
        auto catalog = CatalogSnapshot::Create(culture.View(), revision, entries.View());
        if (!catalog) {
            return Result<void>::Failure(catalog.Error());
        }

        result_.catalog = Move(catalog.Value());
        return Result<void>::Success();
    }

    // 검사용 읽기로 쓴다(ReadFolder 전에 부른다): 언어 항목의 state를 담고 확정 전 진단을 내지
    // 않는다.
    void SetInspecting() noexcept {
        inspecting_ = true;
    }

    // 언어 항목마다 상태와 항목 검사 발견을 out에 담는다(검사용 읽기 — catalog는 만들지 않는다).
    // 끝나면 reader의 byte·경로는 out으로 옮겨진다(더 쓰지 않는다).
    Result<void> Inspect(const CultureTag& culture, TextCatalogInspection& out) noexcept {
        if (auto judged = Judge(TextCatalogReadMode::Accepted); !judged) {
            return judged;
        }

        if (auto reserved = out.entries.TryReserve(languages_.Size()); !reserved) {
            return reserved;
        }

        for (const CatalogLanguageRecord& record : languages_) {
            TextEntryInspection entry;
            entry.status = InspectedStatus(record);
            entry.source = FindSourcePosition(View(record.key));
            entry.file = record.file;
            entry.scope = record.scope;
            entry.line = record.position.line;
            entry.column = record.position.column;
            entry.hasText = record.hasText;
            if (record.hasText) {
                entry.textLine = record.textPosition.line;
                entry.textColumn = record.textPosition.column;
                entry.stale = entry.source != IndexNone &&
                              View(record.translatedFrom) !=
                                  View(sources_[sourceOrder_[entry.source]].source);
            }

            entry.firstFinding = out.findings.Size();
            if (entry.status == TextEntryStatus::Current ||
                entry.status == TextEntryStatus::Unaccepted) {
                if (auto checked = AddFindings(record, culture, out.entries.Size(), out, entry);
                    !checked) {
                    return checked;
                }
            }

            if (auto reported = Report(record); !reported) {
                return reported;
            }

            (void)out.entries.TryPushBack(entry);
        }

        // 뷰는 옮긴 뒤의 byte를 가리킨다(Array를 옮겨도 버퍼는 그대로다).
        out.storage = Move(pool_);
        for (usize index = 0; index < languages_.Size(); ++index) {
            const CatalogLanguageRecord& record = languages_[index];
            TextEntryInspection& entry = out.entries[index];
            entry.key = StoredView(out.storage, record.key);
            if (record.hasText) {
                entry.text = StoredView(out.storage, record.text);
                entry.translatedFrom = StoredView(out.storage, record.translatedFrom);
            }

            if (record.hasState) {
                entry.state = StoredView(out.storage, record.state);
            }
        }

        if (auto reserved = out.sources.TryReserve(sourceOrder_.Size()); !reserved) {
            return reserved;
        }

        if (auto reserved = out.arguments.TryReserve(arguments_.Size()); !reserved) {
            return reserved;
        }

        for (const usize index : sourceOrder_) {
            const CatalogSourceRecord& record = sources_[index];
            TextSourceInspection source;
            source.key = StoredView(out.storage, record.key);
            source.source = StoredView(out.storage, record.source);
            source.note = StoredView(out.storage, record.note);
            source.context = StoredView(out.storage, record.context);
            source.asset = StoredView(out.storage, record.asset);
            source.field = StoredView(out.storage, record.field);
            source.scope = record.scope;
            source.toolOnly = record.toolOnly;
            source.maxChars = record.maxChars;
            source.firstArgument = out.arguments.Size();
            source.argumentCount = record.argumentCount;
            source.file = record.file;
            source.line = record.position.line;
            source.column = record.position.column;
            for (usize argument = 0; argument < record.argumentCount; ++argument) {
                const CatalogArgumentRecord& declared = arguments_[record.firstArgument + argument];
                (void)out.arguments.TryPushBack(
                    TextArgumentInspection{StoredView(out.storage, declared.name), declared.kind});
            }

            (void)out.sources.TryPushBack(source);
        }

        if (auto reserved = out.rejectedSources.TryReserve(rejectedSources_.Size()); !reserved) {
            return reserved;
        }

        for (const CatalogTextRange& key : rejectedSources_) {
            (void)out.rejectedSources.TryPushBack(StoredView(out.storage, key));
        }

        out.files = Move(paths_);
        out.rejectedFiles = Move(rejectedFiles_);
        return Result<void>::Success();
    }

private:
    static StringView StoredView(const Array<char>& storage, CatalogTextRange range) noexcept {
        return StringView(storage.Data() + range.offset, range.length);
    }

    // 판정(Judge — Accepted 방식)을 검사용 읽기의 상태로 바꾼다.
    static TextEntryStatus InspectedStatus(const CatalogLanguageRecord& record) noexcept {
        switch (record.verdict) {
        case CatalogVerdict::Rejected:
        case CatalogVerdict::WrongFolder:
            return TextEntryStatus::Rejected;
        case CatalogVerdict::NoText:
            return TextEntryStatus::NoText;
        case CatalogVerdict::Duplicate:
            return TextEntryStatus::Duplicate;
        case CatalogVerdict::UnknownKey:
            return TextEntryStatus::UnknownKey;
        case CatalogVerdict::SourceRejected:
            return TextEntryStatus::SourceRejected;
        case CatalogVerdict::NotAccepted:
            return TextEntryStatus::Unaccepted;
        case CatalogVerdict::Stale:
            return TextEntryStatus::Stale;
        case CatalogVerdict::ToolText: // 검사용 읽기는 도구 문구를 빼지 않는다(SetScope 없음).
        case CatalogVerdict::Included:
            break;
        }

        return record.current ? TextEntryStatus::Current : TextEntryStatus::Stale;
    }

    // 합친 원문 항목 목록(sourceOrder_)에서 key의 자리다. 없으면 IndexNone이다.
    usize FindSourcePosition(StringView key) const noexcept {
        const usize position = algo::LowerBound(
            sourceOrder_.View(), key, [this](usize index, StringView wanted) noexcept {
                return StringView::CompareBytes(View(sources_[index].key), wanted) < 0;
            });
        if (position == sourceOrder_.Size() || View(sources_[sourceOrder_[position]].key) != key) {
            return IndexNone;
        }

        return position;
    }

    // 항목 하나를 지금 원문으로 검사해 발견을 out.findings에 더하고 entry의 구간·오류 수를 채운다.
    Result<void> AddFindings(const CatalogLanguageRecord& record, const CultureTag& culture,
                             usize entryIndex, TextCatalogInspection& out,
                             TextEntryInspection& entry) noexcept {
        if (auto checked = RunItemCheck(record, culture); !checked) {
            return checked;
        }

        const StringView key = View(record.key);
        for (const TranslatedTextFinding& finding : checker_.Findings()) {
            TextFindingInspection added;
            added.entry = entryIndex;
            added.issue = finding.issue;
            added.severity = finding.severity;
            StringBuilder<256> message(allocator_);
            if (auto formatted =
                    message.TryAppendFormat("text '{}' {}", key, finding.message.View());
                !formatted) {
                return formatted;
            }

            if (auto assigned = added.message.TryAssign(message.View()); !assigned) {
                return assigned;
            }

            if (auto pushed = out.findings.TryPushBack(Move(added)); !pushed) {
                return pushed;
            }
        }

        entry.findingCount = checker_.Findings().Size();
        entry.findingErrors = checker_.ErrorCount();
        out.findingErrors += checker_.ErrorCount();
        return Result<void>::Success();
    }

    StringView View(CatalogTextRange range) const noexcept {
        return StringView(pool_.Data() + range.offset, range.length);
    }

    Result<CatalogTextRange> Store(StringView text) noexcept {
        const CatalogTextRange range{pool_.Size(), text.ByteCount()};
        if (auto appended = pool_.TryAppend(Span<const char>(text.Data(), text.ByteCount()));
            !appended) {
            return Result<CatalogTextRange>::Failure(appended.Error());
        }

        return Result<CatalogTextRange>::Success(range);
    }

    template <typename... Args>
    Result<void> Diagnose(TextCatalogSeverity severity, usize file, JsonPosition position,
                          StringView format, const Args&... args) noexcept {
        if (severity == TextCatalogSeverity::Error) {
            ++result_.errorCount;
        }

        if (result_.diagnostics.Size() >= MaxTextCatalogDiagnostics) {
            ++result_.omittedDiagnostics;
            return Result<void>::Success();
        }

        TextCatalogDiagnostic diagnostic;
        diagnostic.severity = severity;
        diagnostic.line = position.line;
        diagnostic.column = position.column;
        if (auto assigned = diagnostic.file.TryAssign(paths_[file].View()); !assigned) {
            return assigned;
        }

        StringBuilder<256> message(allocator_);
        if (auto formatted = message.TryAppendFormat(format, args...); !formatted) {
            return formatted;
        }

        if (auto assigned = diagnostic.message.TryAssign(message.View()); !assigned) {
            return assigned;
        }

        return result_.diagnostics.TryPushBack(Move(diagnostic));
    }

    Result<void> ReadFile(String&& path, const CatalogFolder& folder) noexcept {
        const usize file = paths_.Size();
        if (auto pushed = paths_.TryPushBack(Move(path)); !pushed) {
            return pushed;
        }

        bool existed = false;
        bool tooLarge = false;
        if (auto read = ReadWholeFile(files_, paths_[file].View(), MaxTextCatalogFileBytes, bytes_,
                                      existed);
            !read) {
            if (read.Error() != ErrorCode::CapacityExceeded) {
                return read;
            }

            tooLarge = true;
        }

        if (!tooLarge && !existed) {
            return Diagnose(TextCatalogSeverity::Warning, file, CatalogWholeFile,
                            "the file disappeared while the folder was read");
        }

        // 파일 거부(크기·문법·머리)면 그 진단에 표시를 남기고 기억한 이전 내용으로 읽는다.
        const usize firstDiagnostic = result_.diagnostics.Size();
        JsonValue texts;
        if (tooLarge) {
            if (auto reported =
                    Diagnose(TextCatalogSeverity::Error, file, CatalogWholeFile,
                             "the file is larger than {} bytes", MaxTextCatalogFileBytes);
                !reported) {
                return reported;
            }
        } else if (auto parsed = ParseFile(file, Span<const uint8>(bytes_.Data(), bytes_.Size()),
                                           folder, texts);
                   !parsed) {
            return parsed;
        }

        if (texts.IsValid()) {
            if (memory_ != nullptr) {
                if (auto remembered = memory_->Remember(
                        paths_[file].View(), Span<const uint8>(bytes_.Data(), bytes_.Size()));
                    !remembered) {
                    return remembered;
                }
            }

            return ReadEntries(file, texts, folder);
        }

        if (auto pushed = rejectedFiles_.TryPushBack(file); !pushed) {
            return pushed;
        }

        const Array<uint8>* previous =
            memory_ != nullptr ? memory_->Find(paths_[file].View()) : nullptr;
        for (usize index = firstDiagnostic; index < result_.diagnostics.Size(); ++index) {
            if (result_.diagnostics[index].severity == TextCatalogSeverity::Error) {
                result_.diagnostics[index].fileRejected = true;
                result_.diagnostics[index].usedPreviousContent = previous != nullptr;
            }
        }

        if (previous == nullptr) {
            return Result<void>::Success();
        }

        if (auto reported = Diagnose(TextCatalogSeverity::Warning, file, CatalogWholeFile,
                                     "the previous content of the file is used until it is fixed");
            !reported) {
            return reported;
        }

        // 기억한 내용은 같은 경로·같은 폴더 언어로 머리를 통과했던 것이다.
        if (auto parsed = ParseFile(file, Span<const uint8>(previous->Data(), previous->Size()),
                                    folder, texts);
            !parsed || !texts.IsValid()) {
            return parsed;
        }

        return ReadEntries(file, texts, folder);
    }

    // bytes를 JSON5로 읽고 파일 머리를 검사한다. 통과하면 texts가 항목 객체이고, 거부하면(진단을
    // 냈다) texts는 무효다.
    Result<void> ParseFile(usize file, Span<const uint8> bytes, const CatalogFolder& folder,
                           JsonValue& texts) noexcept {
        texts = JsonValue();
        JsonReadOptions options;
        options.syntax = JsonSyntax::Json5;
        options.maxInputBytes = MaxTextCatalogFileBytes;
        // 실행 중 문구 원문의 상한이다(더 긴 문자열이 든 파일은 문법 오류로 거부한다 — 메타데이터
        // 원문이 Text::Metadata의 한도를 넘지 않는다).
        options.maxStringBytes = MaxTextSourceBytes;
        const JsonError parsed = document_.Parse(
            StringView(reinterpret_cast<const char*>(bytes.Data()), bytes.Size()), options);
        if (!parsed.Succeeded()) {
            if (parsed.code == JsonErrorCode::OutOfMemory) {
                return Result<void>::Failure(ErrorCode::OutOfMemory);
            }

            return Diagnose(TextCatalogSeverity::Error, file, parsed.position, "invalid JSON5: {}",
                            StringView(JsonErrorMessage(parsed.code, JsonSyntax::Json5)));
        }

        return ReadHeader(file, folder, texts);
    }

    // 머리를 통과한 파일의 항목을 읽는다.
    Result<void> ReadEntries(usize file, const JsonValue& texts,
                             const CatalogFolder& folder) noexcept {
        for (usize index = 0; index < texts.Size(); ++index) {
            const StringView key = texts.KeyAt(index);
            const JsonValue value = texts.ValueAt(index);
            auto entry = folder.source ? ReadSourceEntry(file, key, value, folder.scope)
                                       : ReadLanguageEntry(file, key, value, folder.scope);
            if (!entry) {
                return entry;
            }
        }

        return Result<void>::Success();
    }

    // 파일 머리를 검사한다. 통과하면 texts가 항목 객체이고, 거부하면 texts는 무효다. Meta 파일의
    // 이름(domain)은 모듈 이름이다(7.2절 "LZ5a2b 구현 규칙" — 도구 영역 `Meta.<모듈>`).
    Result<void> ReadHeader(usize file, const CatalogFolder& folder, JsonValue& texts) noexcept {
        const StringView culture = folder.culture;
        const JsonValue root = document_.Root();
        const bool codeSource = folder.source && folder.scope == TextCatalogScope::Code;
        fileIsToolOnly_ = false;
        if (!root.IsObject()) {
            return Diagnose(TextCatalogSeverity::Error, file, root.Position(),
                            "a translation file must be an object with 'format', 'culture', "
                            "'domain' and 'texts'");
        }

        JsonValue format;
        JsonValue cultureValue;
        JsonValue domain;
        JsonValue textsValue;
        bool usable = true;
        for (usize index = 0; index < root.Size(); ++index) {
            const StringView key = root.KeyAt(index);
            const JsonValue value = root.ValueAt(index);
            if (key == CatalogHeaderFormat) {
                format = value;
            } else if (key == CatalogHeaderCulture) {
                cultureValue = value;
            } else if (key == CatalogHeaderDomain) {
                domain = value;
            } else if (key == CatalogHeaderTexts) {
                textsValue = value;
            } else if (codeSource && key == CatalogHeaderUse) {
                fileIsToolOnly_ = true;
                if (!value.IsString() || value.GetString() != TextCatalogUseTools) {
                    usable = false;
                    if (auto reported = Diagnose(TextCatalogSeverity::Error, file, value.Position(),
                                                 "'use' must be '{}'", TextCatalogUseTools);
                        !reported) {
                        return reported;
                    }
                }
            } else {
                usable = false;
                if (auto reported = Diagnose(TextCatalogSeverity::Error, file, value.Position(),
                                             "unknown file field '{}'", key);
                    !reported) {
                    return reported;
                }
            }
        }

        const StringView stem = CatalogFileStem(paths_[file].View());
        const StringView required[CatalogHeaderFieldCount] = {
            CatalogHeaderFormat, CatalogHeaderCulture, CatalogHeaderDomain, CatalogHeaderTexts};
        const JsonValue* values[CatalogHeaderFieldCount] = {&format, &cultureValue, &domain,
                                                            &textsValue};
        for (usize index = 0; index < CatalogHeaderFieldCount; ++index) {
            if (!values[index]->IsValid()) {
                usable = false;
                if (auto reported = Diagnose(TextCatalogSeverity::Error, file, root.Position(),
                                             "missing file field '{}'", required[index]);
                    !reported) {
                    return reported;
                }
            }
        }

        if (format.IsValid()) {
            auto number = format.Type() == JsonType::Integer
                              ? format.TryGetInt64()
                              : Result<int64>::Failure(ErrorCode::InvalidArgument);
            if (!number || number.Value() != TextCatalogFileFormat) {
                usable = false;
                if (auto reported = Diagnose(TextCatalogSeverity::Error, file, format.Position(),
                                             "'format' must be {}", TextCatalogFileFormat);
                    !reported) {
                    return reported;
                }
            }
        }

        if (cultureValue.IsValid()) {
            auto tag = cultureValue.IsString()
                           ? CultureTag::Parse(cultureValue.GetString())
                           : Result<CultureTag>::Failure(ErrorCode::InvalidArgument);
            if (!tag || tag.Value().View() != culture) {
                usable = false;
                if (auto reported =
                        Diagnose(TextCatalogSeverity::Error, file, cultureValue.Position(),
                                 "'culture' must name the folder culture '{}'", culture);
                    !reported) {
                    return reported;
                }
            }
        }

        if (domain.IsValid() && (!domain.IsString() || domain.GetString() != stem)) {
            usable = false;
            if (auto reported = Diagnose(TextCatalogSeverity::Error, file, domain.Position(),
                                         "'domain' must be the file name '{}'", stem);
                !reported) {
                return reported;
            }
        }

        if (folder.scope == TextCatalogScope::Metadata && !CatalogIsModuleName(stem)) {
            usable = false;
            if (auto reported =
                    Diagnose(TextCatalogSeverity::Error, file, root.Position(),
                             "the metadata file name '{}' is not a module name (letters, digits "
                             "and '_')",
                             stem);
                !reported) {
                return reported;
            }
        }

        if (folder.scope == TextCatalogScope::Assets && stem != TextCatalogAssetsRootStem) {
            auto valid = ValidateNameComponent(stem, allocator_);
            if (!valid && valid.Error() != ErrorCode::InvalidArgument) {
                return valid;
            }

            if (!valid) {
                usable = false;
                if (auto reported = Diagnose(TextCatalogSeverity::Error, file, root.Position(),
                                             "the asset file name '{}' is not a content folder "
                                             "name (a logical path component or {})",
                                             stem, TextCatalogAssetsRootStem);
                    !reported) {
                    return reported;
                }
            }
        }

        if (textsValue.IsValid() && !textsValue.IsObject()) {
            usable = false;
            if (auto reported = Diagnose(TextCatalogSeverity::Error, file, textsValue.Position(),
                                         "'texts' must be an object");
                !reported) {
                return reported;
            }
        }

        if (usable) {
            texts = textsValue;
        }

        return Result<void>::Success();
    }

    // 키가 그 폴더의 키 공간에 맞는지다(Meta·Assets는 TextId 표준형, 다른 폴더는 표준형이 아닌
    // 키 — 7.2절 "LZ5a2b 구현 규칙"·"LZ5c3b1 구현 규칙"). 맞지 않으면 Error 진단을 내고 거짓이다.
    // 표준형 키이고 id가 있으면 읽은 TextId를 담는다.
    Result<bool> FitsKeySpace(usize file, StringView key, const JsonValue& entry,
                              TextCatalogScope scope, TextId* id) noexcept {
        const bool idKeyed = scope != TextCatalogScope::Code;
        auto parsed = TryParseMetadataTextKey(key);
        if (idKeyed == static_cast<bool>(parsed)) {
            if (idKeyed && id != nullptr) {
                *id = parsed.Value();
            }

            return Result<bool>::Success(true);
        }

        StringView message = "text key '{}' is a metadata text id; metadata texts belong in the "
                             "Meta folder";
        if (scope == TextCatalogScope::Metadata) {
            message = "metadata text key '{}' is not a text id in the standard form";
        } else if (scope == TextCatalogScope::Assets) {
            message = "asset text key '{}' is not a text id in the standard form";
        }

        if (auto reported =
                Diagnose(TextCatalogSeverity::Error, file, entry.Position(), message, key);
            !reported) {
            return Result<bool>::Failure(reported.Error());
        }

        return Result<bool>::Success(false);
    }

    // 원문 항목 하나를 읽는다. 거부하면 진단만 내고 넣지 않는다. scope는 그 항목의 폴더 범위다.
    Result<void> ReadSourceEntry(usize file, StringView key, const JsonValue& entry,
                                 TextCatalogScope scope) noexcept {
        const bool metadata = scope == TextCatalogScope::Metadata;
        const bool asset = scope == TextCatalogScope::Assets;
        if (key.IsEmpty()) {
            return Diagnose(TextCatalogSeverity::Error, file, entry.Position(),
                            "a text key must not be empty");
        }

        auto fits = FitsKeySpace(file, key, entry, scope, nullptr);
        if (!fits) {
            return Result<void>::Failure(fits.Error());
        }

        if (!fits.Value()) {
            return RememberRejectedSource(key);
        }

        if (!entry.IsObject()) {
            if (auto remembered = RememberRejectedSource(key); !remembered) {
                return remembered;
            }

            return Diagnose(TextCatalogSeverity::Error, file, entry.Position(),
                            "text '{}' must be an object", key);
        }

        JsonValue source;
        JsonValue args;
        JsonValue note;
        JsonValue context;
        JsonValue assetValue;
        JsonValue fieldValue;
        uint64 maxChars = 0;
        bool usable = true;
        for (usize index = 0; index < entry.Size(); ++index) {
            const StringView field = entry.KeyAt(index);
            const JsonValue value = entry.ValueAt(index);
            bool valid = true;
            if (metadata && field != CatalogSourceField && field != CatalogContextField) {
                usable = false;
                if (auto reported = Diagnose(TextCatalogSeverity::Error, file, value.Position(),
                                             "metadata text '{}' has unknown field '{}' (a "
                                             "metadata text has only 'source' and 'context')",
                                             key, field);
                    !reported) {
                    return reported;
                }

                continue;
            }

            // 에셋 원문은 source·args·asset·field만 갖는다(7.2절 "LZ5c3b1 구현 규칙").
            if (asset && field != CatalogSourceField && field != CatalogArgsField &&
                field != CatalogAssetField && field != CatalogFieldField) {
                usable = false;
                if (auto reported = Diagnose(TextCatalogSeverity::Error, file, value.Position(),
                                             "asset text '{}' has unknown field '{}' (an asset "
                                             "text has only 'source', 'args', 'asset' and "
                                             "'field')",
                                             key, field);
                    !reported) {
                    return reported;
                }

                continue;
            }

            if (field == CatalogSourceField) {
                source = value;
                valid = value.IsString();
            } else if (metadata && field == CatalogContextField) {
                context = value;
                valid = value.IsString();
            } else if (field == CatalogNoteField) {
                note = value;
                valid = value.IsString();
            } else if (asset && field == CatalogAssetField) {
                assetValue = value;
                valid = value.IsString();
            } else if (asset && field == CatalogFieldField) {
                fieldValue = value;
                valid = value.IsString();
            } else if (field == CatalogArgsField) {
                args = value;
                valid = IsValidArgs(value);
            } else if (field == CatalogMaxCharsField) {
                auto limit = value.Type() == JsonType::Integer || value.Type() == JsonType::Unsigned
                                 ? value.TryGetUInt64()
                                 : Result<uint64>::Failure(ErrorCode::InvalidArgument);
                valid = limit && limit.Value() >= 1;
                maxChars = valid ? limit.Value() : 0;
            } else {
                usable = false;
                if (auto reported = Diagnose(TextCatalogSeverity::Error, file, value.Position(),
                                             "text '{}' has unknown field '{}'", key, field);
                    !reported) {
                    return reported;
                }

                continue;
            }

            if (!valid) {
                usable = false;
                if (auto reported = Diagnose(TextCatalogSeverity::Error, file, value.Position(),
                                             "text '{}' has an invalid '{}' ({})", key, field,
                                             SourceFieldRule(field));
                    !reported) {
                    return reported;
                }
            }
        }

        if (!source.IsValid()) {
            usable = false;
            if (auto reported = Diagnose(TextCatalogSeverity::Error, file, entry.Position(),
                                         "text '{}' has no 'source'", key);
                !reported) {
                return reported;
            }
        }

        if (usable && (metadata || asset)) {
            if (auto checked = CheckIdKeyedSource(file, key, source, scope, usable); !checked) {
                return checked;
            }
        }

        if (usable && !metadata) {
            auto outlined = outline_.Read(source.GetString());
            if (!outlined) {
                return Result<void>::Failure(outlined.Error());
            }

            if (const TextPatternFailure failure = outlined.Value(); failure.Failed()) {
                usable = false;
                if (auto reported =
                        Diagnose(TextCatalogSeverity::Error, file, source.Position(),
                                 "text '{}' has a source text pattern error ({} at byte {})", key,
                                 TextPatternErrorName(failure.error), failure.offset);
                    !reported) {
                    return reported;
                }
            }
        }

        // args 선언이 원문 서식의 사용과 어긋나면 그 원문 항목을 거부한다(번역 탓이 아니므로).
        for (usize index = 0; usable && args.IsValid() && index < args.Size(); ++index) {
            const TextPatternOutline::Argument* argument = outline_.FindArgument(args.KeyAt(index));
            TextArgumentKind kind = TextArgumentKind::Text;
            (void)FindTextArgumentKind(args.ValueAt(index).GetString(), kind);
            if (argument != nullptr && argument->use != TextArgumentUse::Any &&
                argument->use != TextArgumentUseOf(kind)) {
                usable = false;
                if (auto reported = Diagnose(
                        TextCatalogSeverity::Error, file, args.Position(),
                        "text '{}' declares argument '{}' as \"{}\" but the source text uses it "
                        "as {}",
                        key, args.KeyAt(index), args.ValueAt(index).GetString(),
                        ArgumentUseRule(argument->use));
                    !reported) {
                    return reported;
                }
            }
        }

        if (!usable) {
            return RememberRejectedSource(key);
        }

        CatalogSourceRecord record;
        record.file = file;
        record.position = entry.Position();
        record.maxChars = maxChars;
        record.scope = scope;
        if (args.IsValid()) {
            record.firstArgument = arguments_.Size();
            record.argumentCount = args.Size();
            for (usize index = 0; index < args.Size(); ++index) {
                auto name = Store(args.KeyAt(index));
                if (!name) {
                    return Result<void>::Failure(name.Error());
                }

                // IsValidArgs가 모르는 형식을 이미 거부했다.
                TextArgumentKind kind = TextArgumentKind::Text;
                (void)FindTextArgumentKind(args.ValueAt(index).GetString(), kind);
                if (auto pushed = arguments_.TryPushBack(CatalogArgumentRecord{name.Value(), kind});
                    !pushed) {
                    return pushed;
                }
            }
        }

        auto storedKey = Store(key);
        if (!storedKey) {
            return Result<void>::Failure(storedKey.Error());
        }

        auto storedSource = Store(source.GetString());
        if (!storedSource) {
            return Result<void>::Failure(storedSource.Error());
        }

        if (inspecting_ && note.IsValid()) {
            auto storedNote = Store(note.GetString());
            if (!storedNote) {
                return Result<void>::Failure(storedNote.Error());
            }

            record.note = storedNote.Value();
        }

        if (inspecting_ && context.IsValid()) {
            auto storedContext = Store(context.GetString());
            if (!storedContext) {
                return Result<void>::Failure(storedContext.Error());
            }

            record.context = storedContext.Value();
        }

        if (inspecting_ && assetValue.IsValid()) {
            auto storedAsset = Store(assetValue.GetString());
            if (!storedAsset) {
                return Result<void>::Failure(storedAsset.Error());
            }

            record.asset = storedAsset.Value();
        }

        if (inspecting_ && fieldValue.IsValid()) {
            auto storedField = Store(fieldValue.GetString());
            if (!storedField) {
                return Result<void>::Failure(storedField.Error());
            }

            record.field = storedField.Value();
        }

        record.key = storedKey.Value();
        record.source = storedSource.Value();
        record.toolOnly = fileIsToolOnly_;
        return sources_.TryPushBack(record);
    }

    // 메타데이터·에셋 원문이 비지 않았는지 본다(길이는 JSON5 읽기의 문자열 한도
    // MaxTextSourceBytes가 지킨다. 에셋 원문의 서식 문법은 코드 문구와 같은 검사가 따로 본다).
    // 비었으면 Error 진단을 내고 usable을 끈다.
    Result<void> CheckIdKeyedSource(usize file, StringView key, const JsonValue& source,
                                    TextCatalogScope scope, bool& usable) noexcept {
        if (!source.GetString().IsEmpty()) {
            return Result<void>::Success();
        }

        usable = false;
        return Diagnose(TextCatalogSeverity::Error, file, source.Position(),
                        scope == TextCatalogScope::Metadata
                            ? StringView("metadata text '{}' has an empty 'source'")
                            : StringView("asset text '{}' has an empty 'source'"),
                        key);
    }

    // 거부한 원문 항목의 키를 남긴다(그 키의 번역 진단이 원인을 가리키게).
    Result<void> RememberRejectedSource(StringView key) noexcept {
        auto stored = Store(key);
        if (!stored) {
            return Result<void>::Failure(stored.Error());
        }

        return rejectedSources_.TryPushBack(stored.Value());
    }

    bool IsRejectedSource(StringView key) const noexcept {
        const usize position =
            algo::LowerBound(rejectedSources_.View(), key,
                             [this](const CatalogTextRange& range, StringView wanted) noexcept {
                                 return StringView::CompareBytes(View(range), wanted) < 0;
                             });
        return position != rejectedSources_.Size() && View(rejectedSources_[position]) == key;
    }

    // 원문 서식이 인자를 쓰는 꼴이다(진단용).
    static StringView ArgumentUseRule(TextArgumentUse use) noexcept {
        switch (use) {
        case TextArgumentUse::Number:
            return "a number (number, plural or selectordinal)";
        case TextArgumentUse::DateTime:
            return "a date or time (date or time)";
        case TextArgumentUse::Duration:
            return "a duration (duration)";
        case TextArgumentUse::Currency:
            return "an amount of money (number, currency)";
        case TextArgumentUse::Any:
        case TextArgumentUse::Text:
            break;
        }

        return "text (select)";
    }

    static StringView SourceFieldRule(StringView field) noexcept {
        if (field == CatalogArgsField) {
            return "an object of argument names to \"number\", \"text\", \"date\", \"duration\" or "
                   "\"currency\"";
        }

        if (field == CatalogMaxCharsField) {
            return "an integer of at least 1";
        }

        return "a string";
    }

    static bool IsValidArgs(const JsonValue& args) noexcept {
        if (!args.IsObject()) {
            return false;
        }

        for (usize index = 0; index < args.Size(); ++index) {
            const JsonValue kind = args.ValueAt(index);
            TextArgumentKind known = TextArgumentKind::Text;
            if (args.KeyAt(index).IsEmpty() || !kind.IsString() ||
                !FindTextArgumentKind(kind.GetString(), known)) {
                return false;
            }
        }

        return true;
    }

    // 언어 항목 하나를 읽는다. 거부한 항목도 키는 남긴다(언어 파일 사이 중복을 보려고). 키 공간이
    // 틀린 항목은 남기지 않는다(다른 범위의 옳은 항목과 중복으로 묶지 않게). scope는 그 항목의
    // 폴더 범위다.
    Result<void> ReadLanguageEntry(usize file, StringView key, const JsonValue& entry,
                                   TextCatalogScope scope) noexcept {
        if (key.IsEmpty()) {
            return Diagnose(TextCatalogSeverity::Error, file, entry.Position(),
                            "a text key must not be empty");
        }

        CatalogLanguageRecord record;
        auto fits = FitsKeySpace(file, key, entry, scope, &record.keyId);
        if (!fits) {
            return Result<void>::Failure(fits.Error());
        }

        if (!fits.Value()) {
            return Result<void>::Success();
        }

        record.scope = scope;
        record.file = file;
        record.position = entry.Position();
        auto storedKey = Store(key);
        if (!storedKey) {
            return Result<void>::Failure(storedKey.Error());
        }

        record.key = storedKey.Value();
        if (auto read = ReadLanguageFields(file, key, entry, record); !read) {
            return read;
        }

        return languages_.TryPushBack(record);
    }

    // 언어 항목의 필드를 검사해 record에 담는다. 거부하면 verdict가 Rejected로 남는다.
    Result<void> ReadLanguageFields(usize file, StringView key, const JsonValue& entry,
                                    CatalogLanguageRecord& record) noexcept {
        if (!entry.IsObject()) {
            return Diagnose(TextCatalogSeverity::Error, file, entry.Position(),
                            "text '{}' must be an object", key);
        }

        JsonValue text;
        JsonValue translatedFrom;
        JsonValue state;
        JsonValue accepted;
        bool usable = true;
        for (usize index = 0; index < entry.Size(); ++index) {
            const StringView field = entry.KeyAt(index);
            const JsonValue value = entry.ValueAt(index);
            if (field == CatalogTextField) {
                text = value;
            } else if (field == CatalogTranslatedFromField) {
                translatedFrom = value;
            } else if (field == CatalogStateField) {
                state = value;
            } else if (field == CatalogAcceptedField) {
                accepted = value;
            } else {
                usable = false;
                if (auto reported = Diagnose(TextCatalogSeverity::Error, file, value.Position(),
                                             "text '{}' has unknown field '{}'", key, field);
                    !reported) {
                    return reported;
                }

                continue;
            }

            if (!value.IsString()) {
                usable = false;
                if (auto reported =
                        Diagnose(TextCatalogSeverity::Error, file, value.Position(),
                                 "text '{}' has an invalid '{}' (a string)", key, field);
                    !reported) {
                    return reported;
                }
            }
        }

        if (!usable) {
            return Result<void>::Success();
        }

        const char* problem = nullptr;
        JsonValue at = entry;
        if (state.IsValid() && !CatalogIsKnownState(state.GetString())) {
            problem = "has an unknown 'state' (new, translated, reviewed or needs-review)";
            at = state;
        } else if (state.IsValid() && state.GetString() == TextCatalogStateNew && text.IsValid()) {
            problem = "has 'state: new' but also a 'text'";
            at = state;
        } else if (text.IsValid() && !translatedFrom.IsValid()) {
            problem = "has a 'text' without 'translatedFrom'";
            at = text;
        }

        if (problem != nullptr) {
            return Diagnose(TextCatalogSeverity::Error, file, at.Position(), "text '{}' {}", key,
                            StringView(problem));
        }

        record.verdict = CatalogVerdict::NoText;
        record.reviewed = state.IsValid() && state.GetString() == CatalogStateReviewed;
        if (inspecting_ && state.IsValid()) {
            auto storedState = Store(state.GetString());
            if (!storedState) {
                return Result<void>::Failure(storedState.Error());
            }

            record.hasState = true;
            record.state = storedState.Value();
        }

        if (!text.IsValid()) {
            return Result<void>::Success();
        }

        record.textPosition = text.Position();

        auto storedText = Store(text.GetString());
        if (!storedText) {
            return Result<void>::Failure(storedText.Error());
        }

        auto storedFrom = Store(translatedFrom.GetString());
        if (!storedFrom) {
            return Result<void>::Failure(storedFrom.Error());
        }

        record.hasText = true;
        record.text = storedText.Value();
        record.translatedFrom = storedFrom.Value();
        if (accepted.IsValid()) {
            auto storedAccepted = Store(accepted.GetString());
            if (!storedAccepted) {
                return Result<void>::Failure(storedAccepted.Error());
            }

            record.hasAccepted = true;
            record.accepted = storedAccepted.Value();
        }

        return Result<void>::Success();
    }

    // 원문 키로 합친 원문 항목을 찾는다. 없으면 nullptr다.
    const CatalogSourceRecord* FindSource(StringView key) const noexcept {
        const usize position = FindSourcePosition(key);
        return position == IndexNone ? nullptr : &sources_[sourceOrder_[position]];
    }

    // 언어 항목마다 verdict를 정한다(키 순으로 묶어 언어 파일 사이 중복을 본다).
    Result<void> Judge(TextCatalogReadMode mode) noexcept {
        Array<usize> order(allocator_);
        if (auto sized = order.TryResize(languages_.Size()); !sized) {
            return sized;
        }

        for (usize index = 0; index < order.Size(); ++index) {
            order[index] = index;
        }

        algo::Sort(order.View(), [this](usize left, usize right) noexcept {
            const int compared =
                StringView::CompareBytes(View(languages_[left].key), View(languages_[right].key));
            return compared != 0 ? compared < 0 : left < right;
        });

        usize begin = 0;
        while (begin < order.Size()) {
            const StringView key = View(languages_[order[begin]].key);
            usize end = begin + 1;
            while (end < order.Size() && View(languages_[order[end]].key) == key) {
                ++end;
            }

            if (end - begin == 1) {
                Decide(languages_[order[begin]], mode);
            } else {
                // 한 파일 안 같은 키는 JSON5 파서가 거부하므로 묶음의 다른 항목은 다른 파일이다.
                for (usize index = begin; index < end; ++index) {
                    CatalogLanguageRecord& record = languages_[order[index]];
                    record.otherFile = languages_[order[index == begin ? begin + 1 : begin]].file;
                    if (record.verdict != CatalogVerdict::Rejected) {
                        record.verdict = CatalogVerdict::Duplicate;
                    }
                }
            }

            begin = end;
        }

        return Result<void>::Success();
    }

    // 하나뿐인 키의 언어 항목을 판정한다. 필드 검사를 통과한 항목은 NoText에서 시작한다.
    void Decide(CatalogLanguageRecord& record, TextCatalogReadMode mode) const noexcept {
        if (record.verdict == CatalogVerdict::Rejected) {
            return;
        }

        const CatalogSourceRecord* source = FindSource(View(record.key));
        if (source == nullptr) {
            record.verdict = IsRejectedSource(View(record.key)) ? CatalogVerdict::SourceRejected
                                                                : CatalogVerdict::UnknownKey;
            return;
        }

        record.source = usize(source - sources_.Data());
        // 메타데이터·에셋 id는 꼴이 같아 키 공간 검사를 지나므로 원문의 범위와 폴더를 견준다
        // (7.2절 "LZ5c3b2 구현 규칙").
        if (source->scope != record.scope) {
            record.verdict = CatalogVerdict::WrongFolder;
            return;
        }

        if (!toolTexts_ && source->toolOnly) {
            record.verdict = CatalogVerdict::ToolText;
            return;
        }

        if (!record.hasText) {
            return;
        }

        if (record.hasAccepted &&
            TextAcceptanceHash(View(record.text)).View() == View(record.accepted)) {
            record.revision = CodeTextSourceRevision(View(record.translatedFrom));
            record.verdict = CatalogVerdict::Included;
            record.current = View(record.translatedFrom) == View(source->source);
            if (currentOnly_ && !record.current) {
                record.verdict = CatalogVerdict::Stale;
            }
        } else if (mode == TextCatalogReadMode::Preview) {
            record.revision = CodeTextSourceRevision(View(source->source));
            record.verdict = CatalogVerdict::Included;
            record.current = true;
            record.unaccepted = true;
        } else {
            record.verdict = CatalogVerdict::NotAccepted;
        }
    }

    // 항목의 번역문을 원문 항목(record.source — Decide가 정함)과 대조한다. 발견은 checker_에 있다.
    Result<void> RunItemCheck(const CatalogLanguageRecord& record,
                              const CultureTag& culture) noexcept {
        const CatalogSourceRecord& source = sources_[record.source];
        declarations_.Clear();
        for (usize index = 0; index < source.argumentCount; ++index) {
            const CatalogArgumentRecord& argument = arguments_[source.firstArgument + index];
            if (auto pushed = declarations_.TryPushBack(
                    TextArgumentDeclaration{View(argument.name), argument.kind});
                !pushed) {
                return pushed;
            }
        }

        TranslatedTextSource original{View(source.source), declarations_.View(), source.maxChars};
        original.pattern = source.scope != TextCatalogScope::Metadata;
        return checker_.Check(original, View(record.text), culture, record.reviewed);
    }

    // 넣을 항목에 항목 검사(7.9절)를 하고 찾은 것마다 진단을 낸다. 오류가 있으면 넣지 않는다.
    Result<void> CheckItem(CatalogLanguageRecord& record, const CultureTag& culture) noexcept {
        if (auto checked = RunItemCheck(record, culture); !checked) {
            return checked;
        }

        const StringView key = View(record.key);
        for (const TranslatedTextFinding& finding : checker_.Findings()) {
            if (auto reported = Diagnose(finding.severity, record.file, record.textPosition,
                                         "text '{}' {}", key, finding.message.View());
                !reported) {
                return reported;
            }
        }

        if (checker_.ErrorCount() != 0) {
            record.verdict = CatalogVerdict::Rejected;
        }

        return Result<void>::Success();
    }

    Result<void> Report(const CatalogLanguageRecord& record) noexcept {
        const StringView key = View(record.key);
        switch (record.verdict) {
        case CatalogVerdict::Duplicate:
            return Diagnose(TextCatalogSeverity::Error, record.file, record.position,
                            "text '{}' is also in {}", key, paths_[record.otherFile].View());
        case CatalogVerdict::UnknownKey:
            return Diagnose(TextCatalogSeverity::Error, record.file, record.position,
                            "text '{}' is not in the source language files", key);
        case CatalogVerdict::SourceRejected:
            return Diagnose(TextCatalogSeverity::Error, record.file, record.position,
                            "text '{}' has no usable source entry (the source entry was rejected)",
                            key);
        case CatalogVerdict::WrongFolder:
            return Diagnose(TextCatalogSeverity::Error, record.file, record.position,
                            "text '{}' belongs in the {} folder, not the {} folder", key,
                            TextCatalogScopeFolder(sources_[record.source].scope),
                            TextCatalogScopeFolder(record.scope));
        case CatalogVerdict::NotAccepted:
            // 검사용 읽기는 상태(Unaccepted)로 알린다 — 도구가 자기 말로 안내한다.
            if (inspecting_) {
                break;
            }

            return Diagnose(TextCatalogSeverity::Warning, record.file, record.position,
                            record.hasAccepted
                                ? StringView("text '{}' is not accepted ('accepted' does not "
                                             "match the text), so the source text is shown")
                                : StringView("text '{}' is not accepted (no 'accepted'), so the "
                                             "source text is shown"),
                            key);
        case CatalogVerdict::Rejected:
        case CatalogVerdict::NoText:
        case CatalogVerdict::Stale:
        case CatalogVerdict::ToolText:
        case CatalogVerdict::Included:
            break;
        }

        return Result<void>::Success();
    }

    Allocator& allocator_;
    platform::FileSystem& files_;
    TextCatalogReadResult& result_;
    // 파일마다 마지막으로 받은 내용이다(없을 수 있다 — 도구·쿠킹).
    TextCatalogFileMemory* memory_;
    // 키·원문·번역 byte다(record가 offset으로 가리킨다 — 늘 때 주소가 바뀌므로).
    Array<char> pool_;
    Array<String> paths_;
    Array<CatalogSourceRecord> sources_;
    // 원문 항목의 args 선언이다(CatalogSourceRecord가 구간으로 가리킨다).
    Array<CatalogArgumentRecord> arguments_;
    // 합친 원문 항목(sources_ 색인)이다. 키 byte 순이다.
    Array<usize> sourceOrder_;
    Array<CatalogLanguageRecord> languages_;
    // 거부한 원문 항목의 키다. MergeSources 뒤 키 byte 순이다.
    Array<CatalogTextRange> rejectedSources_;
    // 통째로 거부한 파일의 paths_ 색인이다(읽은 순).
    Array<usize> rejectedFiles_;
    // 읽은 원문 언어 파일 수다(SourceFileCount).
    usize sourceFiles_ = 0;
    // 검사용 읽기다(SetInspecting).
    bool inspecting_ = false;
    // Meta 하위 폴더도 읽는다(SetReadsMetadata).
    bool readsMetadata_ = false;
    // Assets 하위 폴더도 읽는다(SetReadsAssets).
    bool readsAssets_ = false;
    // 낡은 확정 번역을 넣지 않는다(SetScope — TextCatalogReadScope::currentOnly).
    bool currentOnly_ = false;
    // 도구 모듈의 코드 문구도 넣는다(SetScope — TextCatalogReadScope::toolTexts).
    bool toolTexts_ = true;
    // 지금 읽는 원문 언어 파일의 머리에 `use: "tools"`가 있다(ReadHeader).
    bool fileIsToolOnly_ = false;
    // 비어 있지 않으면 이 domain의 파일만 연다(SetScope — 검사를 마친 byte 순 목록, 빌림).
    Span<const StringView> domains_;
    Array<uint8> bytes_;
    JsonDocument document_;
    // 항목 검사의 원문 서식 검사·대조에 다시 쓴다.
    TextPatternOutline outline_;
    TranslatedTextChecker checker_;
    Array<TextArgumentDeclaration> declarations_;
};

} // namespace

uint64 textcatalog::NextCatalogReadRevision() noexcept {
    return platform::AtomicFetchAdd<platform::MemoryOrder::Relaxed>(&catalogReadRevision, 1) + 1;
}

TextCatalogFileMemory::TextCatalogFileMemory() noexcept
    : paths_(TextAllocator()), contents_(TextAllocator()) {
}

TextCatalogFileMemory::~TextCatalogFileMemory() noexcept = default;

bool TextCatalogFileMemory::Contains(StringView path) const noexcept {
    return Find(path) != nullptr;
}

const Array<uint8>* TextCatalogFileMemory::Find(StringView path) const noexcept {
    for (usize index = 0; index < paths_.Size(); ++index) {
        if (paths_[index].View() == path) {
            return contents_[index].Get();
        }
    }

    return nullptr;
}

Result<void> TextCatalogFileMemory::Remember(StringView path, Span<const uint8> bytes) noexcept {
    auto content = UniquePtr<Array<uint8>>::TryMake(TextAllocator(), TextAllocator());
    if (!content) {
        return Result<void>::Failure(content.Error());
    }

    if (auto copied = content.Value()->TryAppend(bytes); !copied) {
        return copied;
    }

    for (usize index = 0; index < paths_.Size(); ++index) {
        if (paths_[index].View() == path) {
            contents_[index] = Move(content.Value());
            return Result<void>::Success();
        }
    }

    String copy(TextAllocator());
    if (auto assigned = copy.TryAssign(path); !assigned) {
        return assigned;
    }

    // 두 배열을 먼저 늘려 둘 중 하나만 들어가는 일이 없게 한다.
    if (auto reserved = paths_.TryReserve(paths_.Size() + 1); !reserved) {
        return reserved;
    }

    if (auto reserved = contents_.TryReserve(contents_.Size() + 1); !reserved) {
        return reserved;
    }

    (void)paths_.TryPushBack(Move(copy));
    (void)contents_.TryPushBack(Move(content.Value()));
    return Result<void>::Success();
}

TextAcceptance TextAcceptanceHash(StringView text) noexcept {
    const ContentHash hash = Blake3Hasher::Hash(
        Span<const uint8>(reinterpret_cast<const uint8*>(text.Data()), text.ByteCount()));
    TextAcceptance acceptance;
    for (usize index = 0; index < TextAcceptanceHashChars / CatalogHexPerByte; ++index) {
        const uint8 byte = hash.bytes[index];
        acceptance.hex[index * CatalogHexPerByte] = CatalogHexDigits[byte >> CatalogNibbleBits];
        acceptance.hex[index * CatalogHexPerByte + 1] = CatalogHexDigits[byte & CatalogNibbleMask];
    }

    return acceptance;
}

namespace {

// 언어 하나를 읽는 함수의 인자가 맞는지다(빈 언어·원문 언어 폴더·pseudo 언어·빈 루트는
// InvalidArgument — pseudo 글은 원문에서 만들고 번역 파일이 없다, 8.5절).
bool CatalogHasValidReadArguments(Span<const StringView> roots,
                                  const CultureTag& culture) noexcept {
    if (culture.IsEmpty() || culture.View() == SourceCultureFolder || IsPseudoCulture(culture)) {
        return false;
    }

    for (const StringView root : roots) {
        if (root.IsEmpty()) {
            return false;
        }
    }

    return true;
}

// 읽기 범위의 domains가 byte 순 엄격 증가이고 이름마다 domain 문법인지다.
bool CatalogScopeValid(const TextCatalogReadScope& scope) noexcept {
    for (usize index = 0; index < scope.domains.Size(); ++index) {
        if (!IsValidTextCatalogDomain(scope.domains[index])) {
            return false;
        }

        if (index > 0 &&
            StringView::CompareBytes(scope.domains[index - 1], scope.domains[index]) >= 0) {
            return false;
        }
    }

    return true;
}

} // namespace

bool IsValidTextCatalogDomain(StringView name) noexcept {
    if (name.IsEmpty() || name.Data()[0] == '.') {
        return false;
    }

    for (usize index = 0; index < name.ByteCount(); ++index) {
        const char letter = name.Data()[index];
        const bool alphanumeric = (letter >= 'a' && letter <= 'z') ||
                                  (letter >= 'A' && letter <= 'Z') ||
                                  (letter >= '0' && letter <= '9');
        if (!alphanumeric && letter != '_' && letter != '-' && letter != '.') {
            return false;
        }
    }

    return true;
}

Result<TextCatalogReadResult>
ReadCultureCatalog(platform::FileSystem& files, Span<const StringView> roots,
                   const CultureTag& culture, TextCatalogReadMode mode,
                   TextCatalogFileMemory* memory, const TextCatalogReadScope& scope) noexcept {
    if (!CatalogHasValidReadArguments(roots, culture) || !CatalogScopeValid(scope)) {
        return Result<TextCatalogReadResult>::Failure(ErrorCode::InvalidArgument);
    }

    TextCatalogReadResult result;
    {
        CatalogFileReader reader(files, result, memory);
        reader.SetScope(scope);
        if (scope.metadata) {
            reader.SetReadsMetadata();
        }

        if (scope.assets) {
            reader.SetReadsAssets();
        }

        if (auto loaded = reader.ReadRoots(roots, culture.View()); !loaded) {
            return Result<TextCatalogReadResult>::Failure(loaded.Error());
        }

        if (auto built = reader.Build(culture, mode); !built) {
            return Result<TextCatalogReadResult>::Failure(built.Error());
        }
    }

    return Result<TextCatalogReadResult>::Success(Move(result));
}

Result<TextSourceReadResult> ReadSourceTexts(platform::FileSystem& files,
                                             Span<const StringView> roots,
                                             TextCatalogFileMemory* memory,
                                             const TextCatalogReadScope& scope) noexcept {
    for (const StringView root : roots) {
        if (root.IsEmpty()) {
            return Result<TextSourceReadResult>::Failure(ErrorCode::InvalidArgument);
        }
    }

    if (!CatalogScopeValid(scope)) {
        return Result<TextSourceReadResult>::Failure(ErrorCode::InvalidArgument);
    }

    // 진단은 읽기 결과 꼴로 모은 뒤 옮긴다(catalog는 만들지 않는다). Meta는 읽지 않고 currentOnly는
    // 뜻이 없다(domains와 toolTexts만 쓴다).
    TextCatalogReadResult read;
    TextSourceReadResult result;
    {
        CatalogFileReader reader(files, read, memory);
        TextCatalogReadScope sourceScope;
        sourceScope.domains = scope.domains;
        sourceScope.toolTexts = scope.toolTexts;
        reader.SetScope(sourceScope);
        if (auto loaded = reader.ReadRoots(roots, StringView()); !loaded) {
            return Result<TextSourceReadResult>::Failure(loaded.Error());
        }

        if (auto collected = reader.CollectSources(result); !collected) {
            return Result<TextSourceReadResult>::Failure(collected.Error());
        }

        result.sourceFiles = reader.SourceFileCount();
    }

    result.diagnostics = Move(read.diagnostics);
    result.omittedDiagnostics = read.omittedDiagnostics;
    result.errorCount = read.errorCount;
    return Result<TextSourceReadResult>::Success(Move(result));
}

Result<TextCatalogInspection> InspectCultureFiles(platform::FileSystem& files,
                                                  Span<const StringView> roots,
                                                  const CultureTag& culture) noexcept {
    if (!CatalogHasValidReadArguments(roots, culture)) {
        return Result<TextCatalogInspection>::Failure(ErrorCode::InvalidArgument);
    }

    // 진단은 읽기 결과 꼴로 모은 뒤 옮긴다(catalog는 만들지 않는다).
    TextCatalogReadResult read;
    TextCatalogInspection result;
    {
        CatalogFileReader reader(files, read, nullptr);
        reader.SetInspecting();
        reader.SetReadsMetadata();
        reader.SetReadsAssets();
        if (auto loaded = reader.ReadRoots(roots, culture.View()); !loaded) {
            return Result<TextCatalogInspection>::Failure(loaded.Error());
        }

        if (auto inspected = reader.Inspect(culture, result); !inspected) {
            return Result<TextCatalogInspection>::Failure(inspected.Error());
        }
    }

    result.diagnostics = Move(read.diagnostics);
    result.omittedDiagnostics = read.omittedDiagnostics;
    result.errorCount = read.errorCount;
    return Result<TextCatalogInspection>::Success(Move(result));
}

} // namespace rocks

#include <TextCatalog/TextService.h>
#include "CatalogReadRevision.h"
#include "FormatCulture.h"
#include "TextCatalogLog.h"
#include "TranslationMissLog.h"
#include <Base/Compiler.h>
#include <Config/ConfigContext.h>
#include <ContentHashing/ContentHasher.h>
#include <Core/Algorithms.h>
#include <Core/FileError.h>
#include <Core/FileRead.h>
#include <Core/Text/StringBuilder.h>
#include <Localization/CodeTextRegistry.h>
#include <Localization/TextMemory.h>
#include <Platform/Atomics.h>
#include <TextCatalog/StartupCulture.h>

// TextService 구현이다(Docs/Design/Localization 8.3절, LZ3d1).
namespace rocks {

namespace {

// name이 expected와 ASCII 대소문자만 다른지다(같으면 거짓).
bool DiffersOnlyInServiceCase(StringView name, StringView expected) noexcept {
    return name != expected && name.ByteCount() == expected.ByteCount() &&
           name.StartsWith(expected, StringComparison::IgnoreAsciiCase);
}

// folder가 language의 언어 폴더인지다(같거나 "<language>-"로 시작 — ASCII 대소문자 무시, 대소문자만
// 다른 폴더도 다시 읽어 Error로 알리려고).
bool IsLanguageFolderOf(StringView folder, StringView language) noexcept {
    if (language.IsEmpty() || folder.ByteCount() < language.ByteCount() ||
        !folder.StartsWith(language, StringComparison::IgnoreAsciiCase)) {
        return false;
    }

    return folder.ByteCount() == language.ByteCount() || folder.Data()[language.ByteCount()] == '-';
}

// 감시 Poll 한 번의 문맥이다.
struct ServiceWatchPoll {
    TextService* service = nullptr;
    bool rootRemoved = false;
};

bool VisitServiceChange(const platform::DirectoryChange& change, void* context) noexcept {
    ServiceWatchPoll& poll = *static_cast<ServiceWatchPoll*>(context);
    if (change.kind == platform::DirectoryChangeKind::RootRemoved) {
        poll.rootRemoved = true;
    }

    poll.service->NoteFileChange(change);
    return true;
}

// 두 진단이 같은지다(사슬 단계마다 다시 읽는 원문 언어 파일의 진단).
bool IsSameServiceDiagnostic(const TextCatalogDiagnostic& left,
                             const TextCatalogDiagnostic& right) noexcept {
    return left.severity == right.severity && left.line == right.line &&
           left.column == right.column && left.fileRejected == right.fileRejected &&
           left.usedPreviousContent == right.usedPreviousContent &&
           left.file.View() == right.file.View() && left.message.View() == right.message.View();
}

// 코드 문구 등록부를 채운 서비스다(프로세스에 하나 — 7.3절 "코드 문구 등록부 채우기").
TextService* codeTextRegistryOwner = nullptr;

// 읽기 진단을 그 무게로 로그에 남기고 kept로 옮긴다(8.3절 — 파일:행:열: 메시지). 앞 단계에서 이미
// 남긴 같은 진단(원문 언어 파일은 단계마다 다시 읽는다)은 다시 남기지 않는다. omitted는 담지 못한
// 진단 수, folder는 읽은 언어 폴더다. 오류: 할당 실패.
Result<void> ReportServiceDiagnostics(Array<TextCatalogDiagnostic>& diagnostics, usize omitted,
                                      StringView folder,
                                      Array<TextCatalogDiagnostic>& kept) noexcept {
    for (TextCatalogDiagnostic& diagnostic : diagnostics) {
        bool reported = false;
        for (const TextCatalogDiagnostic& earlier : kept) {
            if (IsSameServiceDiagnostic(earlier, diagnostic)) {
                reported = true;
                break;
            }
        }

        if (reported) {
            continue;
        }

        if (diagnostic.severity == TextCatalogSeverity::Error) {
            Log::Error(textcatalog::LogTextCatalog, "{File}:{Line}:{Column}: {Message}",
                       diagnostic.file.View(), diagnostic.line, diagnostic.column,
                       diagnostic.message.View());
        } else {
            Log::Warning(textcatalog::LogTextCatalog, "{File}:{Line}:{Column}: {Message}",
                         diagnostic.file.View(), diagnostic.line, diagnostic.column,
                         diagnostic.message.View());
        }

        if (auto pushed = kept.TryPushBack(Move(diagnostic)); !pushed) {
            return pushed;
        }
    }

    if (omitted != 0) {
        Log::Warning(textcatalog::LogTextCatalog,
                     "{Count} more diagnostics of culture folder '{Culture}' were not kept",
                     omitted, folder);
    }

    return Result<void>::Success();
}

// 언어 폴더·쿠킹한 catalog 이름 하나의 판정이다(두 방식이 같은 규칙을 쓴다 — Docs/Design/
// Localization 7.6절 "LZ5b1c 구현 규칙"). 로그는 부르는 쪽이 제 문구로 남긴다.
enum class CultureNameVerdict : uint8 {
    Source,        // 원문 언어(사슬에 넣지 않는다)
    NotTag,        // 태그가 아니다(Warning 뒤 건너뜀)
    NotCanonical,  // 정규화 표기가 아니다(Warning 뒤 건너뜀)
    CaseOnly,      // 정규화 표기와 대소문자만 다르다(Error 뒤 InvalidArgument)
    OutsideTables, // CLDR 표에 없다(Warning 뒤 건너뜀)
    Unmatched,     // 대조 형태를 만들 수 없다(Warning 뒤 건너뜀)
    Culture        // 고를 수 있는 언어다
};

struct CultureNameCheck {
    CultureNameVerdict verdict = CultureNameVerdict::NotTag;
    // NotCanonical·CaseOnly·OutsideTables·Unmatched·Culture면 정규화 태그다.
    CultureTag tag;
    // NotTag·OutsideTables·Unmatched의 원인이다.
    ErrorCode error = ErrorCode::None;
};

CultureNameCheck CheckCultureName(StringView name) noexcept {
    CultureNameCheck check;
    if (name == SourceCultureFolder) {
        check.verdict = CultureNameVerdict::Source;
        return check;
    }

    auto tag = CultureTag::Parse(name);
    if (!tag) {
        check.verdict = CultureNameVerdict::NotTag;
        check.error = tag.Error();
        return check;
    }

    check.tag = tag.Value();
    if (tag.Value().View() != name) {
        // 대소문자만 다르면 대소문자를 가리지 않는 파일 시스템(Windows·macOS)에서는 읽기가 그
        // 이름을 정규화 표기로 연다. 건너뛰었다고 알리면 거짓이 되므로 실패시킨다.
        check.verdict = DiffersOnlyInServiceCase(name, tag.Value().View())
                            ? CultureNameVerdict::CaseOnly
                            : CultureNameVerdict::NotCanonical;
        return check;
    }

    if (auto match = CultureMatchForm(tag.Value()); !match) {
        check.verdict = match.Error() == ErrorCode::Unsupported ? CultureNameVerdict::OutsideTables
                                                                : CultureNameVerdict::Unmatched;
        check.error = match.Error();
        return check;
    }

    check.verdict = CultureNameVerdict::Culture;
    return check;
}

// 쿠킹한 catalog 폴더가 구분자로 끝난다(ListDirectoryFiles와 CookedCatalogPath가 그 뒤에 '/'를
// 붙이지 않는다).
bool CookedFolderSeparated(StringView folder) noexcept {
    return folder.EndsWith("/", StringComparison::CaseSensitive) ||
           folder.EndsWith("\\", StringComparison::CaseSensitive);
}

// path의 첫 '/' 자리다(없으면 ByteCount — 감시 경로는 루트 기준이고 '/'로 나뉜다).
usize WatchFirstSlash(StringView path) noexcept {
    for (usize index = 0; index < path.ByteCount(); ++index) {
        if (path.Data()[index] == '/') {
            return index;
        }
    }

    return path.ByteCount();
}

// 언어 폴더 아래에서 다시 읽기 대상인 하위 폴더 이름(Meta·Assets, 대소문자 무시)인지다.
bool IsWatchedSubfolder(StringView name) noexcept {
    return EqualsIgnoringAsciiCase(name, TextCatalogMetadataFolder) ||
           EqualsIgnoringAsciiCase(name, TextCatalogAssetsFolder);
}

} // namespace

Result<UniquePtr<TextService>> TextService::Create(const TextServiceDesc& desc) noexcept {
    if (desc.roots.Size() > MaxTextCatalogRoots) {
        return Result<UniquePtr<TextService>>::Failure(ErrorCode::CapacityExceeded);
    }

    for (const StringView root : desc.roots) {
        if (root.IsEmpty()) {
            return Result<UniquePtr<TextService>>::Failure(ErrorCode::InvalidArgument);
        }
    }

    // 소스(JSON5 루트, 쿠킹한 폴더, 매니페스트가 묶은 파일)를 섞지 않는다.
    const uint32 sources = (desc.roots.IsEmpty() ? 0u : 1u) +
                           (desc.cookedFolder.IsEmpty() ? 0u : 1u) +
                           (desc.cookedTexts.IsEmpty() ? 0u : 1u);
    if (sources > 1) {
        return Result<UniquePtr<TextService>>::Failure(ErrorCode::InvalidArgument);
    }

    auto source = CultureTag::Parse(SourceCultureFolder);
    if (!source) {
        return Result<UniquePtr<TextService>>::Failure(source.Error());
    }

    auto created = UniquePtr<TextService>::TryMake(TextAllocator(), ConstructionKey(), desc);
    if (!created) {
        return Result<UniquePtr<TextService>>::Failure(created.Error());
    }

    TextService& service = *created.Value();
    service.cultures_.culture = source.Value();
    if (auto assigned = service.cookedFolder_.TryAssign(desc.cookedFolder); !assigned) {
        return Result<UniquePtr<TextService>>::Failure(assigned.Error());
    }

    if (auto copied = service.CopyCookedTexts(desc.cookedTexts); !copied) {
        return Result<UniquePtr<TextService>>::Failure(copied.Error());
    }

    if (auto reserved = service.roots_.TryReserve(desc.roots.Size()); !reserved) {
        return Result<UniquePtr<TextService>>::Failure(reserved.Error());
    }

    if (auto reserved = service.rootViews_.TryReserve(desc.roots.Size()); !reserved) {
        return Result<UniquePtr<TextService>>::Failure(reserved.Error());
    }

    for (const StringView root : desc.roots) {
        String copy(TextAllocator());
        if (auto assigned = copy.TryAssign(root); !assigned) {
            return Result<UniquePtr<TextService>>::Failure(assigned.Error());
        }

        if (auto pushed = service.roots_.TryPushBack(Move(copy)); !pushed) {
            return Result<UniquePtr<TextService>>::Failure(pushed.Error());
        }
    }

    // 문자열 payload는 Array가 자라도 옮겨지지 않지만, 모두 넣은 뒤에 뷰를 만든다.
    for (const String& root : service.roots_) {
        if (auto pushed = service.rootViews_.TryPushBack(root.View()); !pushed) {
            return Result<UniquePtr<TextService>>::Failure(pushed.Error());
        }
    }

    return created;
}

TextService::TextService(ConstructionKey, const TextServiceDesc& desc) noexcept
    : files_(desc.files != nullptr ? *desc.files : platform::PhysicalFileSystem()),
      mode_(desc.mode), roots_(TextAllocator()), rootViews_(TextAllocator()),
      cookedFolder_(TextAllocator()), cookedTexts_(TextAllocator()), changed_(TextAllocator()),
      current_(TextContextSnapshot::Source()), missLogs_(TextAllocator()),
      rootNumberCultures_(TextAllocator()), languages_(TextAllocator()),
      rejections_(TextAllocator()), rejected_(TextAllocator()), watchers_(TextAllocator()),
      cultureSetting_(TextAllocator()), formatSetting_(TextAllocator()) {
}

// 서비스보다 오래 사는 문맥이 있어도 카운터는 더 바꾸지 않는다. sync hook은 먼저 뺀다.
TextService::~TextService() noexcept {
    if (syncConfig_ != nullptr) {
        if (auto removed = syncConfig_->RemoveSyncHook(&TextService::OnConfigSync, this);
            !removed) {
            // 남은 hook은 사라진 서비스를 부른다(hook·리스너 안이나 다른 스레드의 파괴 — 계약
            // 위반).
            platform::Fatal("The text service could not remove its config sync hook");
        }
    }

    // Remove는 Sync 리스너 안에서도 성공하고 다른 스레드면 OnSynced()가 먼저 Fatal이다. 실패는
    // 구독이 이미 없다는 뜻이라 불변식 위반이다.
    if (settingConfig_ != nullptr && !settingConfig_->OnSynced().Remove(settingHandle_)) {
        platform::Fatal("The text service could not stop following the culture setting");
    }

    if (activeMissLog_) {
        activeMissLog_->Deactivate();
    }

    // 소유한 등록부를 비우고 소유를 놓는다(다른 서비스가 다시 채울 수 있다).
    if (ownsCodeTexts_) {
        ClearCodeTextRegistry();
        platform::AtomicStore(&codeTextRegistryOwner, nullptr);
    }
}

Result<void> TextService::FillCodeTextRegistry() noexcept {
    if (!ownsCodeTexts_) {
        TextService* expected = nullptr;
        if (!platform::AtomicCompareExchangeStrong(&codeTextRegistryOwner, expected, this)) {
            return Result<void>::Failure(ErrorCode::AlreadyRegistered);
        }

        ownsCodeTexts_ = true;
    }

    codeTextsPending_ = false;
    if (ReadsCooked()) {
        return FillCookedCodeTexts();
    }

    ErrorCode failure = ErrorCode::None;
    auto read = ReadSourceTexts(files_, rootViews_.View(), &memory_);
    if (!read) {
        failure = read.Error();
    } else {
        Array<TextCatalogDiagnostic> kept(TextAllocator());
        if (auto reported =
                ReportServiceDiagnostics(read.Value().diagnostics, read.Value().omittedDiagnostics,
                                         SourceCultureFolder, kept);
            !reported) {
            failure = reported.Error();
        } else if (read.Value().sourceFiles == 0) {
            // 원문 언어 데이터가 없다(루트 없음, en 폴더 없음). 채운 등록부로 두면 저장된
            // CodeLiteral이 모두 "코드에서 지운 문구" Error가 되므로 채우지 않은 상태로 둔다.
            ClearCodeTextRegistry();
            Log::Info(textcatalog::LogTextCatalog,
                      "No source text files were found; the code text registry stays empty");
        } else if (auto set = SetCodeTextRegistry(Span<const CodeTextSource>(
                       read.Value().texts.Data(), read.Value().texts.Size()));
                   !set) {
            failure = set.Error();
        }
    }

    if (failure != ErrorCode::None) {
        Log::Error(textcatalog::LogTextCatalog,
                   "The code text registry could not be filled from the source text files "
                   "({Error}); saved code texts show their stored source",
                   ErrorCodeName(failure));
        return Result<void>::Failure(failure);
    }

    return Result<void>::Success();
}

Result<void> TextService::SetCulture(StringView culture) noexcept {
    TextCultureSelection selection;
    selection.culture = culture;
    // 고른 서식 언어는 지키고 OS에서 온 것은 버린다(8.8절 — 이제 언어를 분명히 골랐다).
    if (!cultures_.formatIsDefault) {
        selection.formatCulture = cultures_.format.View();
    }

    return SetCultures(selection);
}

Result<void> TextService::SetCultures(const TextCultureSelection& selection) noexcept {
    // 뷰는 지금 고른 언어(cultures_)를 가리킬 수 있어 먼저 태그로 옮긴다.
    auto requested = CultureTag::Parse(selection.culture);
    if (!requested) {
        return Result<void>::Failure(requested.Error());
    }

    ActiveCultures cultures;
    cultures.culture = requested.Value();
    cultures.cultureIsDefault = selection.cultureIsDefault;
    if (!selection.formatCulture.IsEmpty()) {
        auto format = textcatalog::ParseFormatCulture(selection.formatCulture);
        if (!format) {
            return Result<void>::Failure(format.Error());
        }

        cultures.format = format.Value();
        cultures.formatIsDefault = selection.formatIsDefault;
    }

    // pseudo 언어는 폴더를 찾지 않는다(8.5절 — 출시 빌드는 문맥이 Unsupported로 거부한다).
    if (IsPseudoCulture(requested.Value())) {
        return SetPseudoCulture(cultures);
    }

    // 표에 없는 언어는 폴더가 없어도 Unsupported다(NotFound보다 먼저). 원문 언어인지는 확장형의
    // 언어로 본다(und는 en이다).
    auto expanded = ExpandCultureTag(requested.Value());
    if (!expanded) {
        return Result<void>::Failure(expanded.Error());
    }

    Array<CultureTag> folders(TextAllocator());
    if (auto found = FindCultureFolders(folders); !found) {
        return found;
    }

    CultureFolderOrder order;
    if (!folders.IsEmpty()) {
        auto selected = SelectCultureFolders(requested.Value(), folders.View());
        if (!selected) {
            return Result<void>::Failure(selected.Error());
        }

        order = selected.Value();
    }

    const bool sourceLanguage = expanded.Value().Language() == SourceCultureFolder;
    if (order.count == 0 && !sourceLanguage) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    // 감시 이벤트의 관련 판정에 쓰는 사슬의 언어 부분 태그다(nb면 nb·no — 게시가 확정되면 바꾼다).
    auto cultureChain = BuildCultureChain(requested.Value());
    if (!cultureChain) {
        return Result<void>::Failure(cultureChain.Error());
    }

    Array<String> languages(TextAllocator());
    for (usize step = 0; step < cultureChain.Value().count; ++step) {
        const StringView language = cultureChain.Value().steps[step].Language();
        bool known = false;
        for (const String& existing : languages) {
            known = known || existing.View() == language;
        }

        if (known) {
            continue;
        }

        String copy(TextAllocator());
        if (auto assigned = copy.TryAssign(language); !assigned) {
            return assigned;
        }

        if (auto pushed = languages.TryPushBack(Move(copy)); !pushed) {
            return pushed;
        }
    }

    CatalogSnapshot chain[MaxTextCultureChain];
    Array<TextCatalogDiagnostic> diagnostics(TextAllocator());
    for (usize step = 0; step < order.count; ++step) {
        const CultureTag& folder = folders[order.folders[step]];
        if (ReadsCooked()) {
            auto cooked = ReadCookedCatalog(folder);
            if (!cooked) {
                return Result<void>::Failure(cooked.Error());
            }

            chain[step] = Move(cooked.Value());
            continue;
        }

        auto read = ReadCultureCatalog(files_, rootViews_.View(), folder, mode_, &memory_);
        if (!read) {
            return Result<void>::Failure(read.Error());
        }

        if (auto reported =
                ReportServiceDiagnostics(read.Value().diagnostics, read.Value().omittedDiagnostics,
                                         folder.View(), diagnostics);
            !reported) {
            return reported;
        }

        chain[step] = Move(read.Value().catalog);
    }

    // 파일 거부 진단은 게시가 확정된 뒤 알린다(실패한 읽기로 알리지 않게).
    Array<TextCatalogDiagnostic> rejections(TextAllocator());
    for (TextCatalogDiagnostic& diagnostic : diagnostics) {
        if (diagnostic.fileRejected) {
            if (auto pushed = rejections.TryPushBack(Move(diagnostic)); !pushed) {
                return pushed;
            }
        }
    }

    // 원문 언어가 아니면 그 언어의 번역 누락 진단을 붙인다(8.7절 — 언어마다 하나, 돌아와도 같은
    // 것). 원문 언어의 변형(폴더 있는 en-GB)은 다른 표기만 담으므로 없는 항목이 정상이라 붙이지
    // 않는다. 새로 만든 진단은 게시가 확정된 뒤 목록에 넣는다(자리는 미리 잡는다).
    SharedPtr<textcatalog::TranslationMissLog> missLog;
    bool newMissLog = false;
    if (!sourceLanguage) {
        missLog = FindMissLog(requested.Value());
        if (!missLog) {
            auto made = SharedPtr<textcatalog::TranslationMissLog>::TryMake(TextAllocator(),
                                                                            requested.Value());
            if (!made) {
                return Result<void>::Failure(made.Error());
            }

            if (auto reserved = missLogs_.TryReserve(missLogs_.Size() + 1); !reserved) {
                return Result<void>::Failure(reserved.Error());
            }

            missLog = Move(made.Value());
            newMissLog = true;
        }
    }

    // 문맥 언어는 고른 폴더가 아니라 요청한 태그다(폴더 없는 언어도 글꼴·서식은 그 언어 — 9.3절).
    auto context =
        TextContextSnapshot::Create(cultures.culture, cultures.format,
                                    Span<const CatalogSnapshot>(chain, order.count), missLog);
    if (!context) {
        return Result<void>::Failure(context.Error());
    }

    if (newMissLog) {
        // 자리를 잡아 두었으므로 실패하지 않는다.
        if (auto pushed = missLogs_.TryPushBack(missLog); !pushed) {
            platform::Fatal("Reserved translation miss log slot was not available");
        }
    }

    if (auto noted = NoteRootNumbers(context.Value(), cultures); !noted) {
        return noted;
    }

    Publish(Move(context.Value()), cultures, Move(languages), Move(rejections), Move(missLog));
    return Result<void>::Success();
}

Result<void> TextService::SetPseudoCulture(const ActiveCultures& cultures) noexcept {
    auto context = TextContextSnapshot::Create(cultures.culture, cultures.format,
                                               Span<const CatalogSnapshot>(), nullptr);
    if (!context) {
        return Result<void>::Failure(context.Error());
    }

    if (auto noted = NoteRootNumbers(context.Value(), cultures); !noted) {
        return noted;
    }

    Publish(Move(context.Value()), cultures, Array<String>(TextAllocator()),
            Array<TextCatalogDiagnostic>(TextAllocator()), nullptr);
    return Result<void>::Success();
}

// CLDR 숫자 데이터가 없는 서식 언어는 숫자가 root 표기다(5.6절 "LZ4b 구현 규칙"). 이 서비스가 그
// 태그를 처음 게시할 때 한 번 알린다(다시 게시·다시 읽기에는 남기지 않는다). 번역 누락 진단과 따로
// 두어 원문 언어의 다른 문자 체계(en-Dsrt)도 알린다.
Result<void> TextService::NoteRootNumbers(const TextContextSnapshot& context,
                                          const ActiveCultures& cultures) noexcept {
    if (!context.UsesRootNumbers()) {
        return Result<void>::Success();
    }

    const CultureTag& format = cultures.format.IsEmpty() ? cultures.culture : cultures.format;
    for (const CultureTag& noted : rootNumberCultures_) {
        if (noted.View() == format.View()) {
            return Result<void>::Success();
        }
    }

    if (auto pushed = rootNumberCultures_.TryPushBack(format); !pushed) {
        return pushed;
    }

    Log::Warning(textcatalog::LogTextCatalog,
                 "Culture {Culture} has no CLDR number data; numbers use the CLDR root format",
                 format.View());
    return Result<void>::Success();
}

void TextService::ReplaceContext(TextContextSnapshot context) noexcept {
    // 이전 문맥은 gate 밖에서 놓는다(마지막 참조면 문구 allocator로 반환한다).
    TextContextSnapshot previous;
    {
        platform::LockGuard lock(gate_);
        previous = Move(current_);
        current_ = Move(context);
    }
}

void TextService::Publish(TextContextSnapshot context, const ActiveCultures& cultures,
                          Array<String> languages, Array<TextCatalogDiagnostic> rejections,
                          SharedPtr<textcatalog::TranslationMissLog> missLog) noexcept {
    const uint64 revision = context.Revision();
    ReplaceContext(Move(context));

    // 이전 언어를 먼저 끄고 새 언어로 카운터를 맞춘다(이전 언어 문맥으로 아직 푸는 다른 스레드가
    // 카운터를 바꾸지 않게 — 8.7절).
    if (activeMissLog_) {
        activeMissLog_->Deactivate();
    }

    if (missLog) {
        missLog->Activate();
    } else {
        textcatalog::TranslationMissLog::ResetCounters();
    }

    activeMissLog_ = Move(missLog);
    cultures_ = cultures;
    languages_ = Move(languages);
    rejections_ = Move(rejections);
    changed_.Broadcast(revision);
    for (const TextCatalogDiagnostic& rejection : rejections_) {
        rejected_.Broadcast(rejection);
    }
}

Result<void> TextService::SetFormatCulture(StringView formatCulture) noexcept {
    return ApplyFormatCulture(formatCulture, false);
}

Result<void> TextService::ApplyFormatCulture(StringView formatCulture, bool isDefault) noexcept {
    ActiveCultures cultures = cultures_;
    cultures.format = CultureTag();
    cultures.formatIsDefault = false;
    if (!formatCulture.IsEmpty()) {
        auto format = textcatalog::ParseFormatCulture(formatCulture);
        if (!format) {
            return Result<void>::Failure(format.Error());
        }

        cultures.format = format.Value();
        cultures.formatIsDefault = isDefault;
    }

    // 고르지 않으면 화면 언어의 표기다(pseudo는 원문 언어 — TextContextSnapshot::Create와 같다).
    StringView shown = cultures.format.View();
    if (shown.IsEmpty()) {
        shown = IsPseudoCulture(cultures.culture) ? SourceTextCulture : cultures.culture.View();
    }

    if (shown == current_.FormatCulture()) {
        // 표기는 그대로다. 고른 것인지와 출처만 바뀔 수 있다.
        cultures_ = cultures;
        return Result<void>::Success();
    }

    // 번역은 그대로이므로 지금 사슬과 번역 누락 진단을 그대로 쓴다. current_는 게임 스레드만
    // 바꾸므로 여기서는 gate 없이 읽는다.
    auto context = TextContextSnapshot::Create(cultures.culture, cultures.format, current_.Chain(),
                                               activeMissLog_);
    if (!context) {
        return Result<void>::Failure(context.Error());
    }

    if (auto noted = NoteRootNumbers(context.Value(), cultures); !noted) {
        return noted;
    }

    const uint64 revision = context.Value().Revision();
    ReplaceContext(Move(context.Value()));
    cultures_ = cultures;
    changed_.Broadcast(revision);
    return Result<void>::Success();
}

Result<bool> TextService::HasTranslation(StringView culture) const noexcept {
    auto requested = CultureTag::Parse(culture);
    if (!requested) {
        return Result<bool>::Failure(requested.Error());
    }

    if (IsPseudoCulture(requested.Value())) {
        return Result<bool>::Success(!IsReleaseBuild);
    }

    auto expanded = ExpandCultureTag(requested.Value());
    if (!expanded) {
        return Result<bool>::Failure(expanded.Error());
    }

    if (expanded.Value().Language() == SourceCultureFolder) {
        return Result<bool>::Success(true);
    }

    Array<CultureTag> folders(TextAllocator());
    if (auto found = FindCultureFolders(folders); !found) {
        return Result<bool>::Failure(found.Error());
    }

    if (folders.IsEmpty()) {
        return Result<bool>::Success(false);
    }

    auto selected = SelectCultureFolders(requested.Value(), folders.View());
    if (!selected) {
        return Result<bool>::Failure(selected.Error());
    }

    return Result<bool>::Success(selected.Value().count != 0);
}

SharedPtr<textcatalog::TranslationMissLog>
TextService::FindMissLog(const CultureTag& culture) const noexcept {
    for (const SharedPtr<textcatalog::TranslationMissLog>& log : missLogs_) {
        if (log->Culture() == culture) {
            return log;
        }
    }

    return nullptr;
}

StringView TextService::Culture() const noexcept {
    return cultures_.culture.View();
}

// current_는 게임 스레드만 바꾸므로 게임 스레드의 읽기는 gate가 필요 없다.
StringView TextService::FormatCulture() const noexcept {
    return current_.FormatCulture();
}

TextContextSnapshot TextService::Acquire() const noexcept {
    platform::LockGuard lock(gate_);
    return current_;
}

MulticastDelegate<void(uint64)>& TextService::OnTextRevisionChanged() noexcept {
    return changed_;
}

Result<void> TextService::StartWatching() noexcept {
    // 출시 빌드는 이진 catalog만 읽으므로 감시할 파일이 없다.
    // 쿠킹 결과는 바뀌지 않으므로 감시하지 않는다.
    if (IsReleaseBuild || ReadsCooked()) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    if (watching_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (auto reserved = watchers_.TryReserve(rootViews_.Size()); !reserved) {
        return reserved;
    }

    for (const StringView root : rootViews_) {
        auto watcher = UniquePtr<platform::DirectoryWatcher>::TryMake(TextAllocator());
        if (!watcher) {
            watchers_.Clear();
            return Result<void>::Failure(watcher.Error());
        }

        const platform::FileStatus opened = watcher.Value()->Open(root.Data(), root.ByteCount());
        if (!opened) {
            if (opened.code == platform::FileCode::NotFound) {
                Log::Info(textcatalog::LogTextCatalog,
                          "Localization root '{Root}' does not exist; it is not watched", root);
            } else {
                Log::Warning(textcatalog::LogTextCatalog,
                             "Localization root '{Root}' could not be watched ({Error})", root,
                             ErrorCodeName(FileErrorCode(opened)));
            }

            watcher.Value().Reset();
        }

        // 자리를 잡아 두었으므로 실패하지 않는다.
        (void)watchers_.TryPushBack(Move(watcher.Value()));
    }

    watching_ = true;
    return Result<void>::Success();
}

void TextService::NoteFileChange(const platform::DirectoryChange& change) noexcept {
    if (ReadsCooked()) {
        return;
    }

    if (change.kind == platform::DirectoryChangeKind::Overflow ||
        change.kind == platform::DirectoryChangeKind::RootRemoved) {
        reloadPending_ = true;
        codeTextsPending_ = codeTextsPending_ || ownsCodeTexts_;
        return;
    }

    const StringView path(change.path, change.pathBytes);
    const StringView oldPath(change.oldPath, change.oldPathBytes);
    const bool renamed = change.kind == platform::DirectoryChangeKind::Renamed;
    if (IsWatchedPath(path) || (renamed && IsWatchedPath(oldPath))) {
        reloadPending_ = true;
    }

    if (ownsCodeTexts_ && (IsSourceTextPath(path) || (renamed && IsSourceTextPath(oldPath)))) {
        codeTextsPending_ = true;
    }
}

Result<bool> TextService::ReloadChangedFiles() noexcept {
    for (usize index = 0; index < watchers_.Size(); ++index) {
        platform::DirectoryWatcher* watcher = watchers_[index].Get();
        if (watcher == nullptr) {
            continue;
        }

        ServiceWatchPoll poll{this, false};
        const platform::FileStatus polled = watcher->Poll(&VisitServiceChange, &poll);
        if (!polled) {
            Log::Warning(textcatalog::LogTextCatalog,
                         "Localization root '{Root}' changes could not be read ({Error}); it stays "
                         "watched",
                         rootViews_[index], ErrorCodeName(FileErrorCode(polled)));
        }

        if (poll.rootRemoved) {
            Log::Warning(textcatalog::LogTextCatalog,
                         "Localization root '{Root}' was removed; it is no longer watched",
                         rootViews_[index]);
            watchers_[index].Reset();
        }
    }

    // 등록부를 먼저 채운다(재게시 리스너가 CodeLiteral을 다시 읽으면 새 원문을 본다). 실패는
    // FillCodeTextRegistry가 Error로 남겼고 이전 등록부가 그대로다.
    if (codeTextsPending_) {
        (void)FillCodeTextRegistry();
    }

    if (!reloadPending_) {
        return Result<bool>::Success(false);
    }

    reloadPending_ = false;
    // 고른 언어와 그 출처를 그대로 지킨다. SetCultures가 끝에 cultures_를 바꾸므로 사본으로 부른다.
    const ActiveCultures kept = cultures_;
    const CultureTag& culture = kept.culture;
    TextCultureSelection selection;
    selection.culture = culture.View();
    selection.cultureIsDefault = kept.cultureIsDefault;
    selection.formatCulture = kept.format.View();
    selection.formatIsDefault = kept.formatIsDefault;
    if (auto reloaded = SetCultures(selection); !reloaded) {
        Log::Error(textcatalog::LogTextCatalog,
                   "The culture '{Culture}' could not be reloaded ({Error}); the previous text "
                   "stays",
                   culture.View(), ErrorCodeName(reloaded.Error()));
        return Result<bool>::Failure(reloaded.Error());
    }

    return Result<bool>::Success(true);
}

Result<void> TextService::ReloadAtConfigSync(config::ConfigContext& config) noexcept {
    if (syncConfig_ != nullptr) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (auto added = config.AddSyncHook(&TextService::OnConfigSync, this); !added) {
        return added;
    }

    syncConfig_ = &config;
    return Result<void>::Success();
}

MulticastDelegate<void(const TextCatalogDiagnostic&)>& TextService::OnFileRejected() noexcept {
    return rejected_;
}

Span<const TextCatalogDiagnostic> TextService::FileRejections() const noexcept {
    return rejections_.View();
}

// 실패는 ReloadChangedFiles가 로그로 남겼다(sync 지점은 계속 돈다).
void TextService::OnConfigSync(void* context, config::ConfigContext&) noexcept {
    (void)static_cast<TextService*>(context)->ReloadChangedFiles();
}

Result<void> TextService::RememberSetting(const config::ConfigContext& config, StringView name,
                                          FollowedSetting& setting) noexcept {
    auto current = ReadCultureSetting(config, name);
    if (!current) {
        return Result<void>::Failure(current.Error());
    }

    if (auto named = setting.name.TryAssign(name); !named) {
        return named;
    }

    if (auto remembered = setting.value.TryAssign(current.Value()); !remembered) {
        return remembered;
    }

    setting.remembered = true;
    return Result<void>::Success();
}

Result<void> TextService::FollowCultureSettings(config::ConfigContext& config,
                                                const TextCultureSettings& names) noexcept {
    if (settingConfig_ != nullptr) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (auto remembered = RememberSetting(config, names.culture, cultureSetting_); !remembered) {
        return remembered;
    }

    if (auto remembered = RememberSetting(config, names.formatCulture, formatSetting_);
        !remembered) {
        return remembered;
    }

    TextService* self = this;
    auto added = config.OnSynced().TryAddLambda(
        [self](const config::SyncChanges& changes) noexcept { self->OnSettingsSynced(changes); });
    if (!added) {
        return Result<void>::Failure(added.Error());
    }

    settingConfig_ = &config;
    settingHandle_ = added.Value();
    settingUsesOs_ = names.useOsLanguages;
    settingOsFormats_ = names.osFormats;
    return Result<void>::Success();
}

bool TextService::RefreshSetting(FollowedSetting& setting, StringView& value) const noexcept {
    // 구독한 문맥의 값이다(뷰는 그 문맥의 다음 Sync까지 — 고르기가 끝날 때까지 산다). 등록된
    // 이름이라 읽기 실패는 등록부가 바뀐 경우뿐이다.
    auto read = ReadCultureSetting(*settingConfig_, setting.name.View());
    if (!read) {
        Log::Error(textcatalog::LogTextCatalog,
                   "The culture setting '{Setting}' could not be read ({Error})",
                   setting.name.View(), ErrorCodeName(read.Error()));
        return false;
    }

    // 설정 struct 필드는 변경 목록에 struct 단위로 들어온다 — 값이 그대로면 다시 고르지 않는다.
    // 기억한 값이 없으면(지난 기억 실패) 비교하지 않고 고른다.
    value = read.Value();
    if (setting.remembered && value == setting.value.View()) {
        return false;
    }

    // 기억하지 못하면 다음 값 변경 Sync는 비교 없이 다시 고른다(이전 값으로 돌아가도 놓치지 않게).
    auto remembered = setting.value.TryAssign(value);
    setting.remembered = static_cast<bool>(remembered);
    if (!remembered) {
        Log::Error(textcatalog::LogTextCatalog,
                   "The culture setting value could not be remembered ({Error})",
                   ErrorCodeName(remembered.Error()));
    }

    return true;
}

void TextService::OnSettingsSynced(const config::SyncChanges& changes) noexcept {
    // 바뀐 것이 없는 Sync는 보지 않는다.
    if (changes.variables.IsEmpty() && changes.settings.IsEmpty()) {
        return;
    }

    StringView culture;
    StringView format;
    const bool cultureChanged = RefreshSetting(cultureSetting_, culture);
    const bool formatChanged = RefreshSetting(formatSetting_, format);
    if (cultureChanged && culture.IsEmpty()) {
        Log::Info(textcatalog::LogTextCatalog, "The culture setting was cleared");
    } else if (cultureChanged) {
        Log::Info(textcatalog::LogTextCatalog, "The culture setting changed to '{Culture}'",
                  culture);
    }

    if (formatChanged && format.IsEmpty()) {
        Log::Info(textcatalog::LogTextCatalog, "The format culture setting was cleared");
    } else if (formatChanged) {
        Log::Info(textcatalog::LogTextCatalog, "The format culture setting changed to '{Culture}'",
                  format);
    }

    if (!cultureChanged) {
        if (formatChanged && !ApplyFormatSetting(format)) {
            formatSetting_.remembered = false;
        }

        return;
    }

    // 화면 언어만 바뀌었으면 이미 고른 서식 언어(명령줄·설정·직접 고름)를 지킨다.
    const CultureTag chosen = cultures_.formatIsDefault ? CultureTag() : cultures_.format;
    OsUiLanguages os;
    OsUiLanguages osFormat;
    StartupCultureRequest request;
    request.setting = culture;
    request.formatSetting = formatChanged || chosen.IsEmpty() ? format : chosen.View();
    request.osFormats = settingOsFormats_;
    if (settingUsesOs_) {
        ReadOsUiLanguages(os);
        ReadOsFormatLanguage(osFormat);
        request.osLanguages = os.View();
        request.osFormatLanguage = osFormat.First();
    }

    // 실패 원인은 고르기가 Error로 남겼고 지금 언어가 그대로다(화면 언어는 그 설정이 다시 바뀔 때
    // 고른다). 함께 바뀐 서식 언어 설정은 적용하지 못했으므로 다음 Sync가 비교 없이 다시 보게 한다.
    if (auto chosenCulture = ApplyStartupCulture(*this, request); !chosenCulture && formatChanged) {
        formatSetting_.remembered = false;
    }
}

bool TextService::ApplyFormatSetting(StringView value) noexcept {
    if (!value.IsEmpty()) {
        auto changed = ApplyFormatCulture(value, false);
        if (changed) {
            return true;
        }

        Log::Warning(textcatalog::LogTextCatalog,
                     "The format culture '{Culture}' from the setting cannot be used ({Error}); "
                     "trying the next choice",
                     value, ErrorCodeName(changed.Error()));
    }

    OsUiLanguages osFormat;
    StringView next;
    if (settingUsesOs_ &&
        (cultures_.cultureIsDefault || settingOsFormats_ == OsFormatCultureUse::Any)) {
        ReadOsFormatLanguage(osFormat);
        auto chosen =
            textcatalog::ChooseOsFormatCulture(*this, osFormat.First(), settingOsFormats_);
        if (!chosen) {
            Log::Error(textcatalog::LogTextCatalog,
                       "The translations of the OS format culture could not be looked up ({Error})",
                       ErrorCodeName(chosen.Error()));
            return false;
        }

        next = chosen.Value();
    }

    if (auto changed = ApplyFormatCulture(next, true); !changed) {
        Log::Error(textcatalog::LogTextCatalog,
                   "The format culture could not be changed to '{Culture}' ({Error})", next,
                   ErrorCodeName(changed.Error()));
        return false;
    }

    return true;
}

bool TextService::IsWatchedPath(StringView path) const noexcept {
    const usize slash = WatchFirstSlash(path);
    const StringView folder = path.SliceBytes(0, slash);
    bool watched = IsLanguageFolderOf(folder, SourceCultureFolder);
    for (const String& language : languages_) {
        watched = watched || IsLanguageFolderOf(folder, language.View());
    }

    if (!watched) {
        return false;
    }

    // 루트 바로 아래 언어 폴더 자체다(새 폴더가 사슬을 바꿀 수 있다).
    if (slash == path.ByteCount()) {
        return true;
    }

    // 폴더 바로 아래 번역 파일과 Meta·Assets 하위 폴더(자체와 그 바로 아래 번역 파일 — 7.2절
    // "LZ5a2b 구현 규칙"·"LZ5c3b1 구현 규칙")만 읽는다. 다른 하위 폴더·다른 확장자는 읽지 않는다.
    StringView name = path.SliceBytes(slash + 1, path.ByteCount() - slash - 1);
    const usize inner = WatchFirstSlash(name);
    if (inner != name.ByteCount()) {
        if (!IsWatchedSubfolder(name.SliceBytes(0, inner))) {
            return false;
        }

        name = name.SliceBytes(inner + 1, name.ByteCount() - inner - 1);
        if (WatchFirstSlash(name) != name.ByteCount()) {
            return false;
        }
    } else if (IsWatchedSubfolder(name)) {
        return true;
    }

    return name.EndsWith(TextCatalogFileExtension, StringComparison::CaseSensitive);
}

bool TextService::IsSourceTextPath(StringView path) noexcept {
    const usize slash = WatchFirstSlash(path);
    if (!EqualsIgnoringAsciiCase(path.SliceBytes(0, slash), SourceCultureFolder)) {
        return false;
    }

    if (slash == path.ByteCount()) {
        return true;
    }

    const StringView name = path.SliceBytes(slash + 1, path.ByteCount() - slash - 1);
    if (WatchFirstSlash(name) != name.ByteCount()) {
        return false;
    }

    return name.EndsWith(TextCatalogFileExtension, StringComparison::CaseSensitive);
}

Result<void> TextService::LocalizedCultures(Array<CultureTag>& out) const noexcept {
    out.Clear();
    auto found = FindCultureFolders(out);
    if (!found) {
        out.Clear();
    }

    return found;
}

Result<void> TextService::FindCultureFolders(Array<CultureTag>& folders) const noexcept {
    if (!cookedFolder_.IsEmpty()) {
        if (auto found = FindCookedCultures(folders); !found) {
            return found;
        }
    } else if (!cookedTexts_.IsEmpty()) {
        for (const CookedText& text : cookedTexts_) {
            // 원문 언어 파일은 코드 문구 등록부 전용이라 사슬에 넣지 않는다.
            if (text.culture.View() == SourceCultureFolder) {
                continue;
            }

            if (auto pushed = folders.TryPushBack(text.culture); !pushed) {
                return pushed;
            }
        }
    } else {
        for (const StringView root : rootViews_) {
            if (auto found = FindRootFolders(root, folders); !found) {
                return found;
            }
        }
    }

    // 여러 루트의 같은 언어 폴더는 한 언어다. 쿠킹 방식의 파일 이름 순은 태그 순과 다를 수 있다
    // ("fr-CA.textcat"이 "fr.textcat" 앞). 그래서 두 방식 모두 태그 byte 순으로 맞춘다. 사슬 순서는
    // SelectCultureFolders가 정한다.
    algo::Sort(folders.View(), [](const CultureTag& left, const CultureTag& right) noexcept {
        return StringView::CompareBytes(left.View(), right.View()) < 0;
    });

    usize kept = 0;
    for (usize index = 0; index < folders.Size(); ++index) {
        if (kept == 0 || !(folders[kept - 1] == folders[index])) {
            folders[kept] = folders[index];
            ++kept;
        }
    }

    if (folders.Size() > kept) {
        // 범위 안의 끝 원소들이라 실패하지 않는다(할당하지 않는다).
        static_cast<void>(folders.TryRemoveAt(kept, folders.Size() - kept));
    }

    return Result<void>::Success();
}

Result<void> TextService::FindRootFolders(StringView root,
                                          Array<CultureTag>& folders) const noexcept {
    Array<String> names(TextAllocator());
    bool exists = false;
    if (auto listed = ListDirectoryFolders(files_, root, names, exists); !listed) {
        return listed;
    }

    if (names.Size() > MaxTextCatalogRootFolders) {
        Log::Error(textcatalog::LogTextCatalog,
                   "Localization root '{Root}' has {Count} folders, more than the limit {Limit}",
                   root, names.Size(), MaxTextCatalogRootFolders);
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    for (const String& name : names) {
        const CultureNameCheck check = CheckCultureName(name.View());
        switch (check.verdict) {
        case CultureNameVerdict::Source:
            break;
        case CultureNameVerdict::NotTag:
            Log::Warning(textcatalog::LogTextCatalog,
                         "Localization folder '{Folder}' in '{Root}' is not a culture tag "
                         "({Error}); it is skipped",
                         name.View(), root, ErrorCodeName(check.error));
            break;
        case CultureNameVerdict::NotCanonical:
            Log::Warning(textcatalog::LogTextCatalog,
                         "Localization folder '{Folder}' in '{Root}' is not in canonical form "
                         "(expected '{Expected}'); it is skipped",
                         name.View(), root, check.tag.View());
            break;
        case CultureNameVerdict::CaseOnly:
            Log::Error(textcatalog::LogTextCatalog,
                       "Localization folder '{Folder}' in '{Root}' differs from the culture "
                       "tag '{Expected}' only in letter case; rename the folder to the tag",
                       name.View(), root, check.tag.View());
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        case CultureNameVerdict::OutsideTables:
            Log::Warning(textcatalog::LogTextCatalog,
                         "Localization folder '{Folder}' in '{Root}' names a culture outside "
                         "the CLDR tables; it is skipped",
                         name.View(), root);
            break;
        case CultureNameVerdict::Unmatched:
            Log::Warning(textcatalog::LogTextCatalog,
                         "Localization folder '{Folder}' in '{Root}' could not be matched "
                         "({Error}); it is skipped",
                         name.View(), root, ErrorCodeName(check.error));
            break;
        case CultureNameVerdict::Culture:
            if (auto pushed = folders.TryPushBack(check.tag); !pushed) {
                return pushed;
            }

            break;
        }
    }

    return Result<void>::Success();
}

Result<void> TextService::FindCookedCultures(Array<CultureTag>& cultures) const noexcept {
    const StringView folder = cookedFolder_.View();
    Array<String> paths(TextAllocator());
    bool exists = false;
    if (auto listed = ListDirectoryFiles(files_, folder, CookedTextCatalogExtension, paths, exists);
        !listed) {
        return listed;
    }

    if (!exists) {
        // 쿠킹 방식은 명시적으로 켠 것이므로 폴더가 빠진 패키지를 알아챌 수 있게 남긴다.
        Log::Warning(textcatalog::LogTextCatalog,
                     "Cooked catalog folder '{Folder}' was not found; only the source culture is "
                     "available",
                     folder);
        return Result<void>::Success();
    }

    if (paths.Size() > MaxCookedTextCatalogFiles) {
        Log::Error(textcatalog::LogTextCatalog,
                   "Cooked catalog folder '{Folder}' has {Count} catalogs, more than the limit "
                   "{Limit}",
                   folder, paths.Size(), MaxCookedTextCatalogFiles);
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    // 정규화 표기 이름만 넣으므로 같은 언어가 두 번 들지 않는다(순서는 FindCultureFolders가 태그
    // byte 순으로 맞춘다). 이름은
    // 폴더 접두 뒤 전부다(ListDirectoryFiles의 경로 규칙 — POSIX에서 '\\'가 든 이름을 자르지
    // 않는다).
    const usize prefixBytes = folder.ByteCount() + (CookedFolderSeparated(folder) ? 0 : 1);
    for (const String& path : paths) {
        const StringView file =
            path.View().SliceBytes(prefixBytes, path.View().ByteCount() - prefixBytes);
        const StringView name =
            file.SliceBytes(0, file.ByteCount() - CookedTextCatalogExtension.ByteCount());
        const CultureNameCheck check = CheckCultureName(name);
        switch (check.verdict) {
        case CultureNameVerdict::Source:
            break;
        case CultureNameVerdict::NotTag:
            Log::Warning(textcatalog::LogTextCatalog,
                         "Cooked catalog '{File}' in '{Folder}' is not named after a culture tag "
                         "({Error}); it is skipped",
                         file, folder, ErrorCodeName(check.error));
            break;
        case CultureNameVerdict::NotCanonical:
            Log::Warning(textcatalog::LogTextCatalog,
                         "Cooked catalog '{File}' in '{Folder}' is not named in canonical form "
                         "(expected '{Expected}'); it is skipped",
                         file, folder, check.tag.View());
            break;
        case CultureNameVerdict::CaseOnly:
            Log::Error(textcatalog::LogTextCatalog,
                       "Cooked catalog '{File}' in '{Folder}' differs from the culture tag "
                       "'{Expected}' only in letter case; rename the file to the tag",
                       file, folder, check.tag.View());
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        case CultureNameVerdict::OutsideTables:
            Log::Warning(textcatalog::LogTextCatalog,
                         "Cooked catalog '{File}' in '{Folder}' names a culture outside the CLDR "
                         "tables; it is skipped",
                         file, folder);
            break;
        case CultureNameVerdict::Unmatched:
            Log::Warning(textcatalog::LogTextCatalog,
                         "Cooked catalog '{File}' in '{Folder}' could not be matched ({Error}); it "
                         "is skipped",
                         file, folder, ErrorCodeName(check.error));
            break;
        case CultureNameVerdict::Culture:
            if (auto pushed = cultures.TryPushBack(check.tag); !pushed) {
                return pushed;
            }

            break;
        }
    }

    return Result<void>::Success();
}

Result<String> TextService::CookedCatalogPath(StringView culture) const noexcept {
    const StringView folder = cookedFolder_.View();
    String path(TextAllocator());
    if (auto assigned = path.TryAssign(folder); !assigned) {
        return Result<String>::Failure(assigned.Error());
    }

    if (!CookedFolderSeparated(folder)) {
        if (auto appended = path.TryAppend("/"); !appended) {
            return Result<String>::Failure(appended.Error());
        }
    }

    if (auto appended = path.TryAppend(culture); !appended) {
        return Result<String>::Failure(appended.Error());
    }

    if (auto appended = path.TryAppend(CookedTextCatalogExtension); !appended) {
        return Result<String>::Failure(appended.Error());
    }

    return Result<String>::Success(Move(path));
}

bool TextService::ReadsCooked() const noexcept {
    return !cookedFolder_.IsEmpty() || !cookedTexts_.IsEmpty();
}

Result<void> TextService::CopyCookedTexts(Span<const CookedTextFile> texts) noexcept {
    if (auto reserved = cookedTexts_.TryReserve(texts.Size()); !reserved) {
        return reserved;
    }

    for (const CookedTextFile& text : texts) {
        // 폴더 방식과 같은 이름 규칙이다. 묶인 목록은 건너뛸 행이 없다 — 틀린 행은 거부한다.
        CookedText copy{CultureTag(), String(TextAllocator()), text.bytes, text.hash};
        const CultureNameCheck check = CheckCultureName(text.culture);
        if (check.verdict == CultureNameVerdict::Source) {
            auto source = CultureTag::Parse(SourceCultureFolder);
            if (!source) {
                return Result<void>::Failure(source.Error());
            }

            copy.culture = source.Value();
        } else if (check.verdict == CultureNameVerdict::Culture) {
            copy.culture = check.tag;
        } else {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        if (text.path.IsEmpty() || text.bytes == 0 || text.bytes > MaxCatalogBinaryBytes) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        for (const CookedText& known : cookedTexts_) {
            if (known.culture == copy.culture) {
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }
        }

        if (auto assigned = copy.path.TryAssign(text.path); !assigned) {
            return assigned;
        }

        if (auto pushed = cookedTexts_.TryPushBack(Move(copy)); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

Result<bool> TextService::ReadCookedFile(StringView culture, String& path,
                                         Array<uint8>& bytes) const noexcept {
    bool existed = false;
    if (cookedTexts_.IsEmpty()) {
        auto made = CookedCatalogPath(culture);
        if (!made) {
            return Result<bool>::Failure(made.Error());
        }

        path = Move(made.Value());
        if (auto read = ReadWholeFile(files_, path.View(), MaxCatalogBinaryBytes, bytes, existed);
            !read) {
            return Result<bool>::Failure(read.Error());
        }

        return Result<bool>::Success(existed);
    }

    const CookedText* row = nullptr;
    for (const CookedText& text : cookedTexts_) {
        if (text.culture.View() == culture) {
            row = &text;
            break;
        }
    }

    if (row == nullptr) {
        return Result<bool>::Success(false);
    }

    if (auto assigned = path.TryAssign(row->path.View()); !assigned) {
        return Result<bool>::Failure(assigned.Error());
    }

    // 크기를 넘는 파일은 읽지 않는다(ReadWholeFile의 상한). 대조한 버퍼를 그대로 돌려준다 — 다시
    // 읽지 않는다.
    auto read = ReadWholeFile(files_, path.View(), row->bytes, bytes, existed);
    if (!read && read.Error() != ErrorCode::CapacityExceeded) {
        return Result<bool>::Failure(read.Error());
    }

    if (read && !existed) {
        return Result<bool>::Failure(ErrorCode::IoError);
    }

    if (!read || bytes.Size() != row->bytes || !(ContentHasher::Hash(bytes.View()) == row->hash)) {
        Log::Error(textcatalog::LogTextCatalog,
                   "Cooked text file '{File}' does not match the cooked manifest; it was changed "
                   "after the cook",
                   path.View());
        return Result<bool>::Failure(ErrorCode::CorruptData);
    }

    return Result<bool>::Success(true);
}

Result<CatalogSnapshot> TextService::ReadCookedCatalog(const CultureTag& culture) const noexcept {
    // 손상·사라진 파일을 이전 내용이나 원문으로 대신하지 않는다(쿠킹 결과 문제 — 7.6절).
    ErrorCode failure = ErrorCode::None;
    CatalogSnapshot catalog;
    Array<uint8> bytes(TextAllocator());
    String path(TextAllocator());
    if (auto read = ReadCookedFile(culture.View(), path, bytes); !read) {
        failure = read.Error();
    } else if (!read.Value()) {
        // 목록에 있던 파일이 읽을 때 없다(목록과 읽기 사이 경쟁). NotFound("없는 언어")로 올리면
        // 처음 언어 고르기가 다음 후보로 조용히 넘어가므로 IO 실패로 올린다.
        failure = ErrorCode::IoError;
    } else {
        auto loaded =
            CatalogSnapshot::FromBinary(bytes.View(), textcatalog::NextCatalogReadRevision());
        if (!loaded) {
            failure = loaded.Error();
        } else if (loaded.Value().Culture() != culture.View()) {
            failure = ErrorCode::CorruptData;
        } else {
            catalog = Move(loaded.Value());
        }
    }

    if (failure != ErrorCode::None) {
        Log::Error(textcatalog::LogTextCatalog,
                   "Cooked catalog '{File}' could not be read ({Error})", path.View(),
                   ErrorCodeName(failure));
        return Result<CatalogSnapshot>::Failure(failure);
    }

    return Result<CatalogSnapshot>::Success(Move(catalog));
}

Result<void> TextService::FillCookedCodeTexts() noexcept {
    ErrorCode failure = ErrorCode::None;
    Array<uint8> bytes(TextAllocator());
    String path(TextAllocator());
    if (auto read = ReadCookedFile(SourceCultureFolder, path, bytes); !read) {
        failure = read.Error();
    } else if (!read.Value()) {
        // 원문 언어 catalog가 없다. 채운 등록부로 두면 저장된 CodeLiteral이 모두 "코드에서 지운
        // 문구" Error가 되므로 채우지 않은 상태로 둔다(JSON5 방식과 같다).
        ClearCodeTextRegistry();
        Log::Info(textcatalog::LogTextCatalog,
                  "No cooked source catalog was found; the code text registry stays empty");
        return Result<void>::Success();
    } else if (auto filled = SetCodeTextRegistryFromCatalog(bytes.View(), SourceCultureFolder);
               !filled) {
        failure = filled.Error();
    }

    if (failure != ErrorCode::None) {
        Log::Error(textcatalog::LogTextCatalog,
                   "The code text registry could not be filled from the cooked source catalog "
                   "({Error}); saved code texts show their stored source",
                   ErrorCodeName(failure));
        return Result<void>::Failure(failure);
    }

    return Result<void>::Success();
}

} // namespace rocks

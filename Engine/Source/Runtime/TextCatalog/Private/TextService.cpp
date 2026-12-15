#include <TextCatalog/TextService.h>
#include "TextCatalogLog.h"
#include "TextCatalogSettings.h"
#include "TranslationMissLog.h"
#include <Base/Compiler.h>
#include <Config/CVarAccess.h>
#include <Config/ConfigContext.h>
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

// path의 첫 '/' 자리다(없으면 ByteCount — 감시 경로는 루트 기준이고 '/'로 나뉜다).
usize WatchFirstSlash(StringView path) noexcept {
    for (usize index = 0; index < path.ByteCount(); ++index) {
        if (path.Data()[index] == '/') {
            return index;
        }
    }

    return path.ByteCount();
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

    auto source = CultureTag::Parse(SourceCultureFolder);
    if (!source) {
        return Result<UniquePtr<TextService>>::Failure(source.Error());
    }

    auto created = UniquePtr<TextService>::TryMake(TextAllocator(), ConstructionKey(), desc);
    if (!created) {
        return Result<UniquePtr<TextService>>::Failure(created.Error());
    }

    TextService& service = *created.Value();
    service.culture_ = source.Value();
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
      changed_(TextAllocator()), current_(TextContextSnapshot::Source()),
      missLogs_(TextAllocator()), rootNumberCultures_(TextAllocator()), languages_(TextAllocator()),
      rejections_(TextAllocator()), rejected_(TextAllocator()), watchers_(TextAllocator()) {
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
    auto requested = CultureTag::Parse(culture);
    if (!requested) {
        return Result<void>::Failure(requested.Error());
    }

    // pseudo 언어는 폴더를 찾지 않는다(8.5절 — 출시 빌드는 문맥이 Unsupported로 거부한다).
    if (IsPseudoCulture(requested.Value())) {
        return SetPseudoCulture(requested.Value());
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
    auto context = TextContextSnapshot::Create(
        requested.Value(), Span<const CatalogSnapshot>(chain, order.count), missLog);
    if (!context) {
        return Result<void>::Failure(context.Error());
    }

    if (newMissLog) {
        // 자리를 잡아 두었으므로 실패하지 않는다.
        if (auto pushed = missLogs_.TryPushBack(missLog); !pushed) {
            platform::Fatal("Reserved translation miss log slot was not available");
        }
    }

    // CLDR 숫자 데이터가 없는 culture는 숫자가 root 표기다(5.6절 "LZ4b 구현 규칙"). 이 서비스가
    // 그 태그를 처음 게시할 때 한 번 알린다(다시 게시·다시 읽기에는 남기지 않는다). 번역 누락
    // 진단과 따로 두어 원문 언어의 다른 문자 체계(en-Dsrt)도 알린다.
    if (context.Value().UsesRootNumbers() && !NotedRootNumbers(requested.Value())) {
        if (auto pushed = rootNumberCultures_.TryPushBack(requested.Value()); !pushed) {
            return pushed;
        }

        Log::Warning(textcatalog::LogTextCatalog,
                     "Culture {Culture} has no CLDR number data; numbers use the CLDR root format",
                     requested.Value().View());
    }

    Publish(Move(context.Value()), requested.Value(), Move(languages), Move(rejections),
            Move(missLog));
    return Result<void>::Success();
}

Result<void> TextService::SetPseudoCulture(const CultureTag& culture) noexcept {
    auto context = TextContextSnapshot::Create(culture, Span<const CatalogSnapshot>());
    if (!context) {
        return Result<void>::Failure(context.Error());
    }

    Publish(Move(context.Value()), culture, Array<String>(TextAllocator()),
            Array<TextCatalogDiagnostic>(TextAllocator()), nullptr);
    return Result<void>::Success();
}

bool TextService::NotedRootNumbers(const CultureTag& culture) const noexcept {
    for (const CultureTag& noted : rootNumberCultures_) {
        if (noted.View() == culture.View()) {
            return true;
        }
    }

    return false;
}

void TextService::Publish(TextContextSnapshot context, const CultureTag& culture,
                          Array<String> languages, Array<TextCatalogDiagnostic> rejections,
                          SharedPtr<textcatalog::TranslationMissLog> missLog) noexcept {
    const uint64 revision = context.Revision();
    // 이전 문맥은 gate 밖에서 놓는다(마지막 참조면 문구 allocator로 반환한다).
    TextContextSnapshot previous;
    {
        platform::LockGuard lock(gate_);
        previous = Move(current_);
        current_ = Move(context);
    }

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
    culture_ = culture;
    languages_ = Move(languages);
    rejections_ = Move(rejections);
    changed_.Broadcast(revision);
    for (const TextCatalogDiagnostic& rejection : rejections_) {
        rejected_.Broadcast(rejection);
    }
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
    return culture_.View();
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
    if (IsReleaseBuild) {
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
    // SetCulture가 끝에 culture_를 바꾸므로 사본으로 부른다.
    const CultureTag culture = culture_;
    if (auto reloaded = SetCulture(culture.View()); !reloaded) {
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

Result<void> TextService::FollowCultureSetting(config::ConfigContext& config,
                                               bool useOsLanguages) noexcept {
    if (settingConfig_ != nullptr) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    TextService* self = this;
    auto added = config.OnSynced().TryAddLambda(
        [self](const config::SyncChanges& changes) noexcept { self->OnSettingsSynced(changes); });
    if (!added) {
        return Result<void>::Failure(added.Error());
    }

    settingConfig_ = &config;
    settingHandle_ = added.Value();
    settingUsesOs_ = useOsLanguages;
    return Result<void>::Success();
}

void TextService::OnSettingsSynced(const config::SyncChanges& changes) noexcept {
    if (!textcatalog::IsCultureSettingChange(changes)) {
        return;
    }

    // 이 스레드에 다른 문맥이 묶여 있어도(한 스레드의 여러 Engine) 구독한 문맥의 값을 읽는다.
    // 묶음은 고르기가 끝날 때까지 산다(setting 뷰가 이 snapshot을 가리킨다).
    const cvar::SnapshotBinding bound{settingConfig_->Acquire()};
    const StringView setting = ReadCultureSetting();
    if (setting.IsEmpty()) {
        Log::Info(textcatalog::LogTextCatalog, "The culture setting was cleared");
    } else {
        Log::Info(textcatalog::LogTextCatalog, "The culture setting changed to '{Culture}'",
                  setting);
    }

    OsUiLanguages os;
    StartupCultureRequest request;
    request.setting = setting;
    if (settingUsesOs_) {
        ReadOsUiLanguages(os);
        request.osLanguages = os.View();
    }

    // 실패 원인은 고르기가 Error로 남겼고 지금 언어가 그대로다(다음 설정 변경 때 다시 고른다).
    (void)ApplyStartupCulture(*this, request);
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

    // 폴더 바로 아래 번역 파일과 Meta 하위 폴더(자체와 그 바로 아래 번역 파일 — 7.2절 "LZ5a2b
    // 구현 규칙")만 읽는다. 다른 하위 폴더·다른 확장자는 읽지 않는다.
    StringView name = path.SliceBytes(slash + 1, path.ByteCount() - slash - 1);
    const usize inner = WatchFirstSlash(name);
    if (inner != name.ByteCount()) {
        if (!EqualsIgnoringAsciiCase(name.SliceBytes(0, inner), TextCatalogMetadataFolder)) {
            return false;
        }

        name = name.SliceBytes(inner + 1, name.ByteCount() - inner - 1);
        if (WatchFirstSlash(name) != name.ByteCount()) {
            return false;
        }
    } else if (EqualsIgnoringAsciiCase(name, TextCatalogMetadataFolder)) {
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

Result<void> TextService::FindCultureFolders(Array<CultureTag>& folders) const noexcept {
    for (const StringView root : rootViews_) {
        if (auto found = FindRootFolders(root, folders); !found) {
            return found;
        }
    }

    // 여러 루트의 같은 언어 폴더는 한 언어다. 순서는 SelectCultureFolders가 사슬로 정한다.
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
        if (name.View() == SourceCultureFolder) {
            continue;
        }

        auto tag = CultureTag::Parse(name.View());
        if (!tag) {
            Log::Warning(textcatalog::LogTextCatalog,
                         "Localization folder '{Folder}' in '{Root}' is not a culture tag "
                         "({Error}); it is skipped",
                         name.View(), root, ErrorCodeName(tag.Error()));
            continue;
        }

        if (tag.Value().View() != name.View()) {
            // 대소문자만 다르면 대소문자를 가리지 않는 파일 시스템(Windows·macOS)에서는 읽기가 그
            // 폴더를 정규화 표기 이름으로 연다. 건너뛰었다고 알리면 거짓이 되므로 실패시킨다.
            if (DiffersOnlyInServiceCase(name.View(), tag.Value().View())) {
                Log::Error(textcatalog::LogTextCatalog,
                           "Localization folder '{Folder}' in '{Root}' differs from the culture "
                           "tag '{Expected}' only in letter case; rename the folder to the tag",
                           name.View(), root, tag.Value().View());
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }

            Log::Warning(textcatalog::LogTextCatalog,
                         "Localization folder '{Folder}' in '{Root}' is not in canonical form "
                         "(expected '{Expected}'); it is skipped",
                         name.View(), root, tag.Value().View());
            continue;
        }

        if (auto match = CultureMatchForm(tag.Value()); !match) {
            if (match.Error() == ErrorCode::Unsupported) {
                Log::Warning(textcatalog::LogTextCatalog,
                             "Localization folder '{Folder}' in '{Root}' names a culture outside "
                             "the CLDR tables; it is skipped",
                             name.View(), root);
            } else {
                Log::Warning(textcatalog::LogTextCatalog,
                             "Localization folder '{Folder}' in '{Root}' could not be matched "
                             "({Error}); it is skipped",
                             name.View(), root, ErrorCodeName(match.Error()));
            }

            continue;
        }

        if (auto pushed = folders.TryPushBack(tag.Value()); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks

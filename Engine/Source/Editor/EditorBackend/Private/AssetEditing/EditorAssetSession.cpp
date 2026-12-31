#include <AssetDatabase/AssetIndexCache.h>
#include <AssetDatabase/ProjectPluginMounts.h>
#include <Core/Build/BuildInfo.h>
#include <Core/Diagnostics/Log.h>
#include <Core/FileError.h>
#include <Core/Guid.h>
#include <Core/Text/StringBuilder.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <EditorBackend/EditorBackendLog.h>
#include <HostConfig/HostSettings.h>

// 에디터 에셋 세션의 수명(열기·Tick·쓰기 구간·실행별 휴지통·닫기)이다(Docs/Design/RocksStrata/
// 22-AssetBrowser.ko.md 22.3절·22.6절). 조작 넷은 EditorAssetOperations.cpp에 있다.
namespace rocks::editor {

namespace {

// FindEngineDirectory 결과를 받을 자리다(재정의 상한 + NUL).
constexpr usize EngineDirectoryBytes = MaxEngineDirectoryOverrideBytes + 1;

// out = base + "/" + name.
Result<void> JoinPath(String& out, StringView base, StringView name) noexcept {
    out.Clear();
    if (auto assigned = out.TryAssign(base); !assigned) {
        return assigned;
    }

    if (auto slash = out.TryAppend("/"); !slash) {
        return slash;
    }

    return out.TryAppend(name);
}

// owner의 휴지통 뿌리(그 소유자 루트의 Saved/AssetTrash — 같은 볼륨 안 이동)를 out에 둔다.
Result<void> TrashRoot(const ProjectLayout& layout, AssetMountOwner owner, String& out) noexcept {
    if (owner == AssetMountOwner::Project) {
        return JoinPath(out, layout.SavedDirectory(), AssetTrashDirectoryName);
    }

    String saved(layout.GetAllocator());
    if (auto joined = JoinPath(saved, layout.EngineDirectory(), "Saved"); !joined) {
        return joined;
    }

    return JoinPath(out, saved.View(), AssetTrashDirectoryName);
}

// 휴지통 소유자의 로그 이름이다.
StringView TrashOwnerName(AssetMountOwner owner) noexcept {
    return owner == AssetMountOwner::Engine ? StringView("engine") : StringView("project");
}

// 휴지통 뿌리 아래 디렉터리 이름을 모은다.
struct TrashListing {
    explicit TrashListing(Allocator& allocator) noexcept : names(allocator) {
    }

    Array<String> names;
    ErrorCode error = ErrorCode::None;
};

bool CollectDirectory(const platform::DirectoryEntry& entry, void* context) noexcept {
    auto& listing = *static_cast<TrashListing*>(context);
    if (entry.info.type != platform::FileType::Directory) {
        return true;
    }

    String name(listing.names.GetAllocator());
    if (auto assigned = name.TryAssign(StringView(entry.name, entry.nameBytes)); !assigned) {
        listing.error = assigned.Error();
        return false;
    }

    if (auto pushed = listing.names.TryPushBack(rocks::Move(name)); !pushed) {
        listing.error = pushed.Error();
        return false;
    }

    return true;
}

} // namespace

EditorAssetSession::EditorAssetSession(Allocator& allocator) noexcept
    : allocator_(&allocator), layout_(allocator), watches_(allocator), projectTrash_(allocator),
      engineTrash_(allocator), pluginTypes_(allocator), history_(allocator), pending_(allocator) {
}

EditorAssetSession::~EditorAssetSession() noexcept {
    Close();
}

Result<void> EditorAssetSession::Open(const EditorAssetSessionConfig& config) noexcept {
    if (open_ || config.types == nullptr || config.names == nullptr || config.hooks == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 엔진 폴더: 설정이 없으면 실행 파일 위쪽에서 찾는다.
    char engineStorage[EngineDirectoryBytes] = {};
    StringView engineRoot = config.engineRoot;
    if (engineRoot.IsEmpty()) {
        auto found = FindEngineDirectory(Span<char>(engineStorage, EngineDirectoryBytes));
        if (!found) {
            Log::Error(LogEditorBackend, "The engine folder could not be found ({Error})",
                       ErrorCodeName(found.Error()));
            return Result<void>::Failure(found.Error());
        }

        engineRoot = StringView(engineStorage, found.Value());
    }

    if (auto initialized = layout_.Initialize(config.projectRoot, engineRoot); !initialized) {
        Log::Error(LogEditorBackend,
                   "The asset layout for '{Project}' could not be set up ({Error})",
                   config.projectRoot, ErrorCodeName(initialized.Error()));
        return initialized;
    }

    // 켜진 플러그인의 콘텐츠 마운트다(색인이 배치를 쓰기 전에 건다 — AssetSystem 4.8절 1).
    String pluginError(*allocator_);
    if (auto mounted = MountProjectPlugins(layout_, pluginError); !mounted) {
        Log::Error(LogEditorBackend,
                   "The plugin content of '{Project}' could not be mounted ({Error}): {Reason}",
                   config.projectRoot, ErrorCodeName(mounted.Error()), pluginError.View());
        return mounted;
    }

    files_ = &platform::PhysicalFileSystem();
    history_.SetFileSystem(files_);
    clock_ = config.clock != nullptr ? config.clock : &systemClock_;
    read_ = PackageReadOptions{};
    read_.expectedKind = PackageKind::Editor;
    read_.engineVersion =
        config.engineVersion.IsEmpty() ? build::CurrentEngineVersion() : config.engineVersion;
    if (auto prepared = PrepareWatches(config.sources); !prepared) {
        return prepared;
    }

    AssetServiceConfig service;
    service.packages.types = config.types;
    service.packages.files = files_;
    service.packages.hooks = config.hooks;
    service.packages.read = read_;
    service.packages.registryContext = EditorAssetContext;
    service.packages.registryOptions.names = config.names;
    service.packages.protectEngineContent = config.protectEngineContent;
    service.scheduler = config.scheduler;
    service.clock = clock_;
    // 임포터 표는 서비스가, 번역기는 세션이 쥔다(23장 STD51 — 번역은 세션이 직접 부른다).
    service.importers = config.importers;
    types_ = config.types;
    names_ = config.names;
    worldSettingsType_ = config.worldSettingsType;
    importers_ = config.importers;
    translator_ = config.importTranslator;
    auto made = UniquePtr<AssetService>::TryMake(*allocator_, *allocator_, layout_, service);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    service_ = rocks::Move(made.Value());
    if (auto initialized = service_->Initialize(); !initialized) {
        Log::Error(LogEditorBackend, "The asset index of '{Root}' could not be built ({Error})",
                   layout_.Root(), ErrorCodeName(initialized.Error()));
        service_.Reset();
        return initialized;
    }

    // 휴지통: 주 소유자(프로젝트가 있으면 프로젝트, 엔진 전용이면 엔진) 실패는 열기 실패다(삭제를
    // 되돌릴 수 없게 되므로). 프로젝트가 있을 때 엔진 실패(읽기 전용 엔진 설치)는 Warning이고 엔진
    // 소유 마운트 삭제만 거부된다(HasTrash).
    const bool hasProject = layout_.HasMount(AssetMount::Game);
    if (auto prepared =
            PrepareTrash(hasProject ? AssetMountOwner::Project : AssetMountOwner::Engine);
        !prepared) {
        service_.Reset();
        return prepared;
    }

    if (hasProject && layout_.HasMount(AssetMount::Engine)) {
        if (auto prepared = PrepareTrash(AssetMountOwner::Engine); !prepared) {
            Log::Warning(LogEditorBackend,
                         "The {Owner} asset trash could not be prepared ({Error}); deleting "
                         "engine assets is refused in this run",
                         TrashOwnerName(AssetMountOwner::Engine), ErrorCodeName(prepared.Error()));
        }
    }

    ++generation_;
    flushedRevision_ = NoFlushedRevision;
    open_ = true;
    // 감시 시작이 읽을 색인 캐시를 지금 색인으로 쓴다(Initialize는 캐시를 읽기만 한다 — 쓰지
    // 않으면 지난 flush 뒤 바뀐 파일·첫 실행의 모든 파일을 한 번 더 읽는다). 다른 프로세스가
    // 잠갔으면 기다리지 않고 건너뛴다(감시는 옛 캐시로 시작한다 — 느릴 뿐 결과는 같다).
    if (auto acquired = lock_.Acquire(layout_, 0); acquired) {
        FlushCache();
        lock_.Release();
    } else {
        Log::Info(LogEditorBackend,
                  "The asset index cache is not refreshed before the watch start ({Error})",
                  ErrorCodeName(acquired.Error()));
    }

    (void)StartWatches();
    return Result<void>::Success();
}

Result<void> EditorAssetSession::PrepareWatches(Span<AssetChangeSource* const> sources) noexcept {
    watches_.Clear();
    if (auto reserved = watches_.TryReserve(layout_.MountCount()); !reserved) {
        return reserved;
    }

    for (usize at = 0; at < layout_.MountCount(); ++at) {
        auto made = UniquePtr<ContentWatch>::TryMake(*allocator_);
        if (!made) {
            watches_.Clear();
            return Result<void>::Failure(made.Error());
        }

        ContentWatch& content = *made.Value();
        content.source =
            at < sources.Size() && sources[at] != nullptr ? sources[at] : &content.platformSource;
        (void)watches_.TryPushBack(rocks::Move(made.Value()));
    }

    return Result<void>::Success();
}

Result<void> EditorAssetSession::StartWatches() noexcept {
    // 감시 Start는 그 마운트를 다시 검색한다 — Open이 쓴 캐시를 읽어 바뀌지 않은 파일을 재사용한다
    // (캐시를 못 읽으면 전체 읽기 — 느릴 뿐 결과는 같다). 지금 색인을 지문 원천으로 쓰는 감시
    // 시작은 22.8절 후속이다.
    AssetIndexCache cache(*allocator_);
    bool cached = false;
    if (auto loaded = cache.Load(*files_, layout_, read_); loaded) {
        cached = loaded.Value();
    } else {
        Log::Warning(LogEditorBackend,
                     "The asset index cache could not be read for the watch start ({Error}); "
                     "every package is read again",
                     ErrorCodeName(loaded.Error()));
    }

    for (usize at = 0; at < watches_.Size(); ++at) {
        const AssetMount mount = AssetMountAt(at);
        if (!layout_.HasMount(mount)) {
            continue;
        }

        auto made =
            UniquePtr<AssetIndexWatch>::TryMake(*allocator_, *allocator_, service_->Index(), mount,
                                                *files_, read_, *watches_[at]->source, *clock_);
        if (!made) {
            Log::Warning(LogEditorBackend,
                         "The {Mount} content watch could not be created ({Error}); it is not "
                         "refreshed automatically",
                         layout_.MountName(mount), ErrorCodeName(made.Error()));
            continue;
        }

        if (auto started = made.Value()->Start(cached ? &cache : nullptr); !started) {
            Log::Warning(LogEditorBackend,
                         "The {Mount} content watch could not start ({Error}); it is not "
                         "refreshed automatically",
                         layout_.MountName(mount), ErrorCodeName(started.Error()));
            continue;
        }

        watches_[at]->watch = rocks::Move(made.Value());
    }

    return Result<void>::Success();
}

bool EditorAssetSession::IsWatching(AssetMount mount) const noexcept {
    const usize at = AssetMountIndex(mount);
    return open_ && at < watches_.Size() && watches_[at]->watch && watches_[at]->watch->IsStarted();
}

uint64 EditorAssetSession::Revision() const noexcept {
    return service_ ? service_->Index().Revision() : 0;
}

void EditorAssetSession::Tick() noexcept {
    if (open_) {
        PumpWatches();
    }
}

void EditorAssetSession::PumpWatches() noexcept {
    for (usize at = 0; at < watches_.Size(); ++at) {
        ContentWatch& content = *watches_[at];
        if (!content.watch) {
            continue;
        }

        auto pumped = content.watch->Pump();
        const ErrorCode error = pumped ? ErrorCode::None : pumped.Error();
        if (error != ErrorCode::None && error != content.pumpError) {
            Log::Warning(LogEditorBackend,
                         "The {Mount} content changes could not be applied ({Error}); the next "
                         "tick tries again",
                         layout_.MountName(AssetMountAt(at)), ErrorCodeName(error));
        }

        content.pumpError = error;
    }
}

Result<AssetWriteScope> EditorAssetSession::BeginWrite() noexcept {
    if (!open_) {
        return Result<AssetWriteScope>::Failure(ErrorCode::InvalidArgument);
    }

    if (writeDepth_ == 0) {
        if (auto acquired = lock_.Acquire(layout_, 0); !acquired) {
            return Result<AssetWriteScope>::Failure(acquired.Error());
        }

        // 쌓인 외부 변경을 조작 전에 반영한다(22.8절 — 아직 오지 않은 이벤트는 서비스 검사가 본다).
        PumpWatches();
    }

    ++writeDepth_;
    return Result<AssetWriteScope>::Success(AssetWriteScope(*this, generation_));
}

void EditorAssetSession::EndWrite(uint64 generation) noexcept {
    // Close가 이미 놓은 옛 세대의 구간이다(Close가 Error를 남겼다).
    if (!open_ || generation != generation_ || writeDepth_ == 0) {
        return;
    }

    if (--writeDepth_ != 0) {
        return;
    }

    FlushCache();
    lock_.Release();
}

void EditorAssetSession::FlushCache() noexcept {
    const uint64 revision = service_->Index().Revision();
    if (revision == flushedRevision_) {
        return;
    }

    if (auto flushed = service_->FlushCache(lock_); !flushed) {
        Log::Warning(LogEditorBackend,
                     "The asset index cache could not be written ({Error}); the next start "
                     "reads more packages",
                     ErrorCodeName(flushed.Error()));
        return;
    }

    flushedRevision_ = revision;
}

Result<void> EditorAssetSession::PrepareTrash(AssetMountOwner owner) noexcept {
    String root(*allocator_);
    if (auto made = TrashRoot(layout_, owner, root); !made) {
        return made;
    }

    if (auto status =
            platform::MakeDirectoryTree(*files_, root.View().Data(), root.View().ByteCount());
        !status) {
        Log::Error(LogEditorBackend, "The asset trash folder '{Path}' could not be made ({Error})",
                   root.View(), ErrorCodeName(FileErrorCode(status)));
        return Result<void>::Failure(FileErrorCode(status));
    }

    // 옛 실행 폴더 정리: 잠금 파일이 있고 그 잠금을 잡을 수 있는 것(그 실행이 끝났다)만 지운다 —
    // 다른 Strata가 쓰는 휴지통은 건드리지 않는다. 잠금 파일이 없는 폴더는 막 만들어져 아직 잠금을
    // 잡지 않은 다른 실행의 것일 수 있어 남긴다(probe가 잠금 파일을 만들면 그 실행과 겹친다).
    TrashListing listing(*allocator_);
    if (auto status = files_->EnumerateDirectory(root.View().Data(), root.View().ByteCount(),
                                                 CollectDirectory, &listing);
        !status || listing.error != ErrorCode::None) {
        const ErrorCode error = !status ? FileErrorCode(status) : listing.error;
        Log::Error(LogEditorBackend,
                   "The asset trash folder '{Path}' could not be listed ({Error})", root.View(),
                   ErrorCodeName(error));
        return Result<void>::Failure(error);
    }

    usize removed = 0;
    String old(*allocator_);
    String oldLock(*allocator_);
    for (const String& name : listing.names) {
        if (!JoinPath(old, root.View(), name.View()) ||
            !JoinPath(oldLock, old.View(), AssetTrashLockName)) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        platform::FileInfo lockInfo;
        if (!files_->Stat(oldLock.View().Data(), oldLock.View().ByteCount(), lockInfo)) {
            continue;
        }

        platform::FileLock probe;
        const platform::FileStatus held =
            probe.Acquire(oldLock.View().Data(), oldLock.View().ByteCount(), 0);
        if (held.code == platform::FileCode::Busy) {
            continue;
        }

        if (!held) {
            Log::Warning(LogEditorBackend,
                         "The old asset trash folder '{Path}' could not be checked ({Error}); it "
                         "is kept",
                         old.View(), ErrorCodeName(FileErrorCode(held)));
            continue;
        }

        probe.Release();
        if (auto status =
                platform::DeleteDirectoryTree(*files_, old.View().Data(), old.View().ByteCount());
            !status) {
            Log::Warning(LogEditorBackend,
                         "The old asset trash folder '{Path}' could not be removed ({Error})",
                         old.View(), ErrorCodeName(FileErrorCode(status)));
            continue;
        }

        ++removed;
    }

    if (removed != 0) {
        Log::Info(LogEditorBackend, "Removed {Count} old asset trash folder(s) under '{Path}'",
                  removed, root.View());
    }

    // 이 실행 폴더와 그 잠금이다. 잠금이 Busy면(다른 실행의 정리 probe와 겹침) guid를 새로 뽑아
    // 다시 한다.
    Result<void> made = Result<void>::Failure(ErrorCode::Busy);
    for (uint32 attempt = 0; attempt < MaxTrashRunAttempts; ++attempt) {
        made = MakeTrashRun(owner, root.View());
        if (made || made.Error() != ErrorCode::Busy) {
            break;
        }
    }

    return made;
}

Result<void> EditorAssetSession::MakeTrashRun(AssetMountOwner owner, StringView root) noexcept {
    TrashRun& run = TrashOf(owner);
    auto guid = TryNewGuid();
    if (!guid) {
        return Result<void>::Failure(guid.Error());
    }

    auto name = TryFormat(*allocator_, "{}", guid.Value());
    if (!name) {
        return Result<void>::Failure(name.Error());
    }

    if (auto joined = JoinPath(run.directory, root, name.Value().View()); !joined) {
        return joined;
    }

    String lockPath(*allocator_);
    if (auto joined = JoinPath(lockPath, run.directory.View(), AssetTrashLockName); !joined) {
        run.directory.Clear();
        return joined;
    }

    if (auto status = platform::MakeDirectoryTree(*files_, run.directory.View().Data(),
                                                  run.directory.View().ByteCount());
        !status) {
        Log::Error(LogEditorBackend, "The asset trash folder '{Path}' could not be made ({Error})",
                   run.directory.View(), ErrorCodeName(FileErrorCode(status)));
        run.directory.Clear();
        return Result<void>::Failure(FileErrorCode(status));
    }

    if (auto status = run.lock.Acquire(lockPath.View().Data(), lockPath.View().ByteCount(), 0);
        !status) {
        const ErrorCode error = FileErrorCode(status);
        if (error == ErrorCode::Busy) {
            Log::Warning(LogEditorBackend,
                         "The asset trash lock '{Path}' is busy; another run folder is tried",
                         lockPath.View());
        } else {
            Log::Error(LogEditorBackend,
                       "The asset trash lock '{Path}' could not be taken ({Error})",
                       lockPath.View(), ErrorCodeName(error));
        }

        (void)platform::DeleteDirectoryTree(*files_, run.directory.View().Data(),
                                            run.directory.View().ByteCount());
        run.directory.Clear();
        return Result<void>::Failure(error);
    }

    return Result<void>::Success();
}

void EditorAssetSession::RemoveTrash(AssetMountOwner owner) noexcept {
    TrashRun& run = TrashOf(owner);
    if (run.directory.IsEmpty()) {
        return;
    }

    run.lock.Release();
    if (auto status = platform::DeleteDirectoryTree(*files_, run.directory.View().Data(),
                                                    run.directory.View().ByteCount());
        !status) {
        Log::Warning(LogEditorBackend,
                     "The asset trash folder '{Path}' could not be removed ({Error}); the next "
                     "start removes it",
                     run.directory.View(), ErrorCodeName(FileErrorCode(status)));
    }

    run.directory.Clear();
}

void EditorAssetSession::Close() noexcept {
    if (!open_) {
        return;
    }

    if (writeDepth_ != 0) {
        Log::Error(LogEditorBackend,
                   "The asset session closed with {Count} write scope(s) still open; the write "
                   "lock is released",
                   writeDepth_);
        writeDepth_ = 0;
        lock_.Release();
    }

    if (groupDepth_ != 0) {
        Log::Error(LogEditorBackend,
                   "The asset session closed with {Count} operation group(s) still open; their "
                   "{Steps} pending step(s) are dropped",
                   groupDepth_, pending_.steps.Size());
    }

    for (const UniquePtr<ContentWatch>& content : watches_) {
        if (content->watch) {
            content->watch->Stop();
        }
    }

    // 감시는 색인을 빌리므로 서비스보다 먼저 없앤다.
    watches_.Clear();

    service_.Reset();
    // 기록을 비운다 — 휴지통 파일은 아래에서 폴더째 지운다(다음 실행에는 되돌릴 수 없다).
    history_.Clear();
    pending_.steps.Clear();
    pending_.applied = 0;
    groupDepth_ = 0;
    RemoveTrash(AssetMountOwner::Project);
    RemoveTrash(AssetMountOwner::Engine);

    closer_ = nullptr;
    types_ = nullptr;
    names_ = nullptr;
    importers_ = nullptr;
    translator_ = {};
    open_ = false;
}

} // namespace rocks::editor

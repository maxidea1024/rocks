#include "EditorAssetSourceImpl.h"
#include "EditorCookRecord.h"

#include <AssetCooker/CookKeys.h>
#include <AssetCooker/CookPublish.h>
#include <AssetCooker/CookRootLock.h>
#include <AssetCooker/EditorSourceManifest.h>
#include <AssetDatabase/AssetDatabaseLock.h>
#include <AssetDatabase/AssetIndex.h>
#include <AssetDatabase/EditorPackageSet.h>
#include <AssetDatabase/ProjectLayout.h>
#include <Core/FileRead.h>
#include <Core/Move.h>
#include <Core/Text/NameComponent.h>
#include <Core/Text/StringBuilder.h>
#include <EditorAssetSource/EditorAssetSource.h>
#include <EditorAssetSource/EditorSourceProfile.h>
#include <Platform/Clock.h>
#include <Platform/Fatal.h>

// 에디터 패키지 소스의 Initialize·client 관리·Describe다(Docs/Design/AssetSystem 22.4절 5 "AS5d
// 세부"· "AS5d2 세부").
namespace rocks {

namespace {

// 소스 루트 경로·파일 경로 조립의 인라인 크기다.
inline constexpr usize EditorSourcePathInlineBytes = 512;

bool EditorSourceConfigComplete(const EditorAssetSourceConfig& config) noexcept {
    return config.types != nullptr && config.names != nullptr && config.files != nullptr &&
           config.layout != nullptr && config.index != nullptr && config.lock != nullptr &&
           config.hooks != nullptr && config.processors != nullptr && config.nuggets != nullptr &&
           config.hostProfile != nullptr && config.settings != nullptr &&
           config.engineContent != nullptr && config.registryContext != ContextId{} &&
           (config.scheduler == nullptr || config.scratch != nullptr) &&
           config.maxOpenPackages != 0;
}

// 기록 파일을 읽는다. 없거나 깨졌거나 헤더가 다르면 빈 기록이다(로그 — 22.4절 5 "AS5d 세부").
// 오류: 읽기 IO 오류·할당 실패.
Result<void> ReadEditorCookRecord(EditorAssetSource::Impl& impl) noexcept {
    Allocator& allocator = impl.allocator;
    StringBuilder<EditorSourcePathInlineBytes> path(allocator);
    const StringView pieces[] = {impl.root.View(), "/", EditorCookRecordFileName};
    if (auto built = path.TryAppendJoin(pieces, ""); !built) {
        return built;
    }

    Array<uint8> bytes(allocator);
    bool existed = false;
    if (auto read = ReadWholeFile(*impl.config.files, path.View(), impl.config.recordLimitBytes,
                                  bytes, existed);
        !read) {
        if (read.Error() != ErrorCode::CapacityExceeded) {
            return read;
        }

        Log::Warning(detail::LogEditorAssetSource,
                     "Editor cook record {Path} is larger than {Limit} bytes; starting over",
                     path.View(), impl.config.recordLimitBytes);
        return Result<void>::Success();
    }

    if (!existed) {
        return Result<void>::Success();
    }

    AssetDiagnostic failure;
    auto parsed = ReadCookedManifest(allocator, bytes.View(), &failure);
    if (!parsed) {
        if (parsed.Error() == ErrorCode::OutOfMemory) {
            return Result<void>::Failure(parsed.Error());
        }

        Log::Warning(detail::LogEditorAssetSource,
                     "Editor cook record {Path} is corrupt: {Error} ({Code}); starting over",
                     path.View(), ErrorCodeName(parsed.Error()), AssetDiagnosticName(failure.code));
        return Result<void>::Success();
    }

    if (auto compatible = CheckCookedManifestMerge(parsed.Value(), impl.header); !compatible) {
        Log::Info(detail::LogEditorAssetSource,
                  "Editor cook record {Root} was made with another profile or settings; "
                  "starting over",
                  impl.root.View());
        return Result<void>::Success();
    }

    impl.record = Move(parsed.Value());
    return Result<void>::Success();
}

// 기록 항목의 경로 힌트와 색인 경로가 같은 경로 키인지다. 오류: 할당 실패뿐이다(규칙 위반 경로는
// 다른 것으로 본다).
Result<bool> EditorRecordPathMatches(Allocator& allocator, StringView recorded,
                                     StringView indexed) noexcept {
    StringBuilder<EditorSourcePathInlineBytes> left(allocator);
    StringBuilder<EditorSourcePathInlineBytes> right(allocator);
    auto leftKey = TryMakeNamePathKey(recorded, allocator, left);
    auto rightKey = TryMakeNamePathKey(indexed, allocator, right);
    if (!leftKey && leftKey.Error() == ErrorCode::OutOfMemory) {
        return Result<bool>::Failure(leftKey.Error());
    }

    if (!rightKey && rightKey.Error() == ErrorCode::OutOfMemory) {
        return Result<bool>::Failure(rightKey.Error());
    }

    return Result<bool>::Success(leftKey && rightKey && left.View() == right.View());
}

// 색인에 없는 id·색인과 경로 키가 다른 기록 항목을 전이적으로 뺀다(Initialize 거르기). 오류: 색인
// 조회의 NotFound 밖 오류, 할당 실패.
Result<void> FilterEditorCookRecord(EditorAssetSource::Impl& impl) noexcept {
    Allocator& allocator = impl.allocator;
    const usize count = impl.record.entries.Size();
    Array<uint8> drop(allocator);
    if (auto sized = drop.TryResize(count); !sized) {
        return sized;
    }

    for (usize at = 0; at < count; ++at) {
        const CookedManifestEntry& entry = impl.record.entries[at];
        auto found = impl.config.index->FindById(entry.asset);
        if (!found) {
            // 지운 id(NotFound)와 같은 id 파일 둘(AlreadyExists — 어느 파일의 항목인지 정할 수
            // 없다)은 뺀다.
            if (found.Error() != ErrorCode::NotFound && found.Error() != ErrorCode::AlreadyExists) {
                return Result<void>::Failure(found.Error());
            }

            drop[at] = 1;
            continue;
        }

        auto same =
            EditorRecordPathMatches(allocator, entry.pathHint.View(), found.Value()->path.View());
        if (!same) {
            return Result<void>::Failure(same.Error());
        }

        drop[at] = same.Value() ? 0 : 1;
    }

    auto removed = detail::DropCookRecordEntries(impl.record, drop.View(), impl.verified);
    if (!removed) {
        return Result<void>::Failure(removed.Error());
    }

    if (removed.Value() != 0) {
        Log::Info(detail::LogEditorAssetSource, "Editor cook record dropped {Count} stale entries",
                  removed.Value());
    }

    return Result<void>::Success();
}

// 소스 루트를 정리한다(게시기 Begin — `.staging` 고아 — 뒤 기록이 가리키지 않는 패키지 파일을
// 지운다). 못 지운 파일은 Warning 로그다. 오류: 디렉터리 만들기·열거 IO 오류, 할당 실패.
Result<void> CleanEditorCookRoot(EditorAssetSource::Impl& impl) noexcept {
    CookPublisher publisher(impl.allocator, detail::EditorPublishConfigOf(impl));
    Result<void> cleaned = publisher.Begin(impl.cookLock);
    if (cleaned) {
        cleaned = publisher.RemoveUnreferenced(impl.record);
    }

    for (const CookDiagnostic& diagnostic : publisher.Diagnostics()) {
        Log::Warning(detail::LogEditorAssetSource,
                     "Editor cook root {Root} cleanup: {Code} {Asset}: {Error}", impl.root.View(),
                     AssetDiagnosticName(diagnostic.code), diagnostic.asset,
                     ErrorCodeName(diagnostic.error));
    }

    return cleaned;
}

// Initialize 본문이다(impl은 아직 소스에 붙지 않았다 — 실패하면 호출자가 버린다).
Result<void> InitializeEditorAssetSource(EditorAssetSource::Impl& impl) noexcept {
    const EditorAssetSourceConfig& config = impl.config;
    Allocator& allocator = impl.allocator;
    if (auto made =
            MakeEditorSourceProfile(*config.hostProfile, *config.settings, config.deviceBackend,
                                    config.deviceShaderFormats, impl.profile, impl.settings);
        !made) {
        if (made.Error() == ErrorCode::InvalidArgument) {
            Log::Error(detail::LogEditorAssetSource,
                       "Editor asset source cannot use device backend {Backend} with profile "
                       "{Profile}: the backend is not in the profile or its shader formats are "
                       "invalid",
                       config.deviceBackend, config.hostProfile->id.View());
        }

        return made;
    }

    const StringView saved = config.layout->SavedDirectory();
    StringBuilder<EditorSourcePathInlineBytes> root(allocator);
    if (auto built =
            AppendCookedRoot(root, saved, CookRootKind::EditorSource, impl.profile.id.View());
        !built) {
        return built;
    }

    if (auto assigned = impl.root.TryAssign(root.View()); !assigned) {
        return assigned;
    }

    if (auto held = impl.cookLock.Acquire(allocator, saved, CookRootKind::EditorSource,
                                          impl.profile.id.View(), 0);
        !held) {
        if (held.Error() == ErrorCode::Busy) {
            Log::Error(detail::LogEditorAssetSource,
                       "Another process uses the editor cook cache {Root}", impl.root.View());
        }

        return held;
    }

    // PrimaryAsset 판정기는 Game 것이다(Begin 폐포·PrimaryInfo — 준비 스레드 시작 전에 만든다).
    if (auto judged = impl.judge.Initialize(*config.layout, *config.types, impl.settings,
                                            config.processors, &impl.profile);
        !judged) {
        return judged;
    }

    // 클래스 기본값 테이블도 Game이 만든다(TypeRegistry 전체 목록은 소유 스레드 전용 — 22.4.2 2).
    // 그 뒤 준비 쪽은 읽기만 한다.
    if (auto built = BuildCookClassDefaults(allocator, *config.types, impl.classDefaults); !built) {
        return built;
    }

    // 저장된 패키지가 선언한 파생 에셋을 색인에 넣는다(스냅숏과 기록 거르기보다 먼저 — 24.7절).
    if (auto resolved = impl.derived.Refresh(); !resolved) {
        return resolved;
    }

    if (detail::EditorPrepareThreaded(impl)) {
        // 셸 색인을 스냅숏으로 복사하고 준비 스레드가 소스 집합·헤더를 만들기를
        // 기다린다(22.4.2 3 — 1·2·3단계).
        auto snapshot =
            UniquePtr<AssetIndex>::TryMake(allocator, allocator, *config.layout, nullptr);
        if (!snapshot) {
            return Result<void>::Failure(snapshot.Error());
        }

        impl.snapshot = Move(snapshot.Value());
        // 편집본이 있는 파일만 사본으로 돌린다. 그 밖은 설정의 파일 시스템 그대로다(22.10절).
        auto files = UniquePtr<EditedCopyFileSystem>::TryMake(allocator, allocator, *config.files);
        if (!files) {
            return Result<void>::Failure(files.Error());
        }

        impl.editedFiles = Move(files.Value());
        impl.config.files = impl.editedFiles.Get();
        const uint64 copying = detail::EditorSourceNow(impl);
        // 스냅숏은 같은 layout으로 만들었으므로 복사 실패는 할당 실패뿐이다.
        if (auto copied = config.index->CopyTo(*impl.snapshot); !copied) {
            return copied;
        }

        impl.snapshotSource = config.index->Revision();
        impl.totals.snapshotCopies = 1;
        impl.totals.lastSnapshotNanoseconds = detail::EditorSourceNow(impl) - copying;
        impl.cookIndex = impl.snapshot.Get();
        if (auto started = detail::StartEditorPrepareThread(impl); !started) {
            return started;
        }
    } else {
        impl.cookIndex = config.index;
        if (auto built = detail::BuildEditorSourceSet(impl); !built) {
            return built;
        }
    }

    // 4단계(Game — 셸 색인): 헤더 cookedBy·기록 읽기·거르기·헤더 맞추기·루트 정리. 그 뒤 기록은
    // 준비 쪽 것이다(첫 일 넘기기가 소유를 넘긴다).
    if (!config.cookedBy.IsEmpty()) {
        impl.header.cookedBy = config.cookedBy;
    }

    if (auto read = ReadEditorCookRecord(impl); !read) {
        return read;
    }

    if (auto filtered = FilterEditorCookRecord(impl); !filtered) {
        return filtered;
    }

    // 기록 헤더를 소스 헤더로 맞춘다(cookedBy·backends도 — 빈 기록도 그대로 쓸 수 있게).
    if (auto aligned = detail::AlignCookRecordHeader(impl.record, impl.header); !aligned) {
        return aligned;
    }

    return CleanEditorCookRoot(impl);
}

const EditorAssetSource::Impl&
RequireInitialized(const UniquePtr<EditorAssetSource::Impl>& impl) noexcept {
    if (impl == nullptr) {
        platform::Fatal("EditorAssetSource used before Initialize");
    }

    detail::RequireEditorSourceThread(*impl);
    return *impl;
}

} // namespace

Result<void> detail::BuildEditorSourceSet(EditorAssetSource::Impl& impl) noexcept {
    const EditorAssetSourceConfig& config = impl.config;
    Allocator& allocator = impl.allocator;
    EditorPackageSetConfig packageConfig;
    packageConfig.types = config.types;
    packageConfig.files = config.files;
    packageConfig.layout = config.layout;
    packageConfig.index = impl.cookIndex;
    packageConfig.hooks = config.hooks;
    packageConfig.registryContext = config.registryContext;
    packageConfig.registryOptions.names = config.names;
    auto packages = UniquePtr<EditorPackageSet>::TryMake(allocator, allocator, packageConfig);
    if (!packages) {
        return Result<void>::Failure(packages.Error());
    }

    impl.packages = Move(packages.Value());
    if (auto ready = impl.packages->Initialize(); !ready) {
        return ready;
    }

    const CookConfigContext context{&allocator,
                                    config.files,
                                    &impl.packages->Registry(),
                                    impl.packages->Access(),
                                    config.types,
                                    config.engineConfigDirectory,
                                    config.projectConfigDirectory,
                                    config.layout};
    return MakeEditorSourceManifest(context, impl.profile, impl.settings, *config.engineContent,
                                    impl.header);
}

CookPublishConfig detail::EditorPublishConfigOf(const EditorAssetSource::Impl& impl) noexcept {
    const CookedManifest& header = impl.header;
    CookPublishConfig config;
    config.files = impl.config.files;
    config.savedDirectory = impl.config.layout->SavedDirectory();
    config.rootKind = CookRootKind::EditorSource;
    config.profileId = header.profileId.View();
    config.profileSettings = header.profileSettings;
    config.cookSettings = header.cookSettings;
    config.engineContentSettings = header.engineContentSettings;
    config.shaderSettings = header.shaderSettings;
    config.cookerVersion = header.cookerVersion;
    config.cookedBy = header.cookedBy;
    config.backends =
        Span<const CookedManifestBackend>(header.backends.Data(), header.backends.Size());
    return config;
}

EditorAssetSource::EditorAssetSource() noexcept = default;

EditorAssetSource::~EditorAssetSource() {
    if (impl_ == nullptr) {
        return;
    }

    detail::RequireEditorSourceThread(*impl_);
    if (!impl_->clients.IsEmpty()) {
        Log::Fatal(detail::LogEditorAssetSource,
                   "EditorAssetSource destroyed while {Count} clients remain",
                   impl_->clients.Size());
    }

    if (!impl_->listenerOrder.IsEmpty()) {
        Log::Fatal(detail::LogEditorAssetSource,
                   "EditorAssetSource destroyed while {Count} listeners remain",
                   impl_->listenerOrder.Size());
    }

    if (const usize uses = impl_->derived.UseCount(); uses != 0) {
        Log::Fatal(detail::LogEditorAssetSource,
                   "EditorAssetSource destroyed while {Count} derived asset uses remain", uses);
    }

    // 진행 중 일에 취소를 요청한다. impl_ 파괴가 준비 스레드를 멈추고 join하며(worker가 마지막
    // 멤버), 남은 결과는 거두지 않고 버린다(22.4.2 3).
    if (impl_->job.active) {
        impl_->job.cancel.Store<platform::MemoryOrder::Release>(true);
    }
}

Result<void> EditorAssetSource::Initialize(const EditorAssetSourceConfig& config) noexcept {
    if (impl_ != nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (!EditorSourceConfigComplete(config) || !config.lock->IsHeldFor(*config.layout)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    Allocator& allocator =
        config.allocator != nullptr ? *config.allocator : detail::EditorAssetSourceAllocator();
    auto made = UniquePtr<Impl>::TryMake(allocator, allocator);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    Impl& impl = *made.Value();
    impl.config = config;
    // 잠금은 Initialize 동안만 빌린다(호스트가 Initialize 뒤 바로 놓는다 — 저장하지 않는다).
    impl.config.lock = nullptr;
    impl.config.allocator = &allocator;
    impl.ownerThread = platform::CurrentThreadId();
    // 실패하면 made가 파괴되며 잡은 것(패키지 집합·루트 잠금)을 놓는다.
    if (auto initialized = InitializeEditorAssetSource(impl); !initialized) {
        return initialized;
    }

    impl_ = Move(made.Value());
    return Result<void>::Success();
}

bool EditorAssetSource::IsInitialized() const noexcept {
    return impl_ != nullptr;
}

Result<EditorAssetSourceClient*> EditorAssetSource::CreateClient() noexcept {
    if (impl_ == nullptr) {
        return Result<EditorAssetSourceClient*>::Failure(ErrorCode::InvalidArgument);
    }

    if (!detail::OnEditorSourceThread(*impl_)) {
        return Result<EditorAssetSourceClient*>::Failure(ErrorCode::WrongThread);
    }

    if (impl_->inListener) {
        return Result<EditorAssetSourceClient*>::Failure(ErrorCode::WrongContext);
    }

    if (auto reserved = impl_->clients.TryReserve(impl_->clients.Size() + 1); !reserved) {
        return Result<EditorAssetSourceClient*>::Failure(reserved.Error());
    }

    auto made = UniquePtr<EditorAssetSourceClient>::TryMake(
        impl_->allocator, EditorAssetSourceClient::CreationKey(), *impl_);
    if (!made) {
        return Result<EditorAssetSourceClient*>::Failure(made.Error());
    }

    EditorAssetSourceClient* client = made.Value().Get();
    (void)impl_->clients.TryPushBack(Move(made.Value()));
    impl_->clientCreated = true;
    return Result<EditorAssetSourceClient*>::Success(client);
}

void EditorAssetSource::DestroyClient(EditorAssetSourceClient& client) noexcept {
    if (impl_ == nullptr) {
        platform::Fatal("EditorAssetSourceClient does not belong to this EditorAssetSource");
    }

    detail::RequireEditorSourceThread(*impl_);
    detail::RequireOutsideEditorListener(*impl_);
    for (usize at = 0; at < impl_->clients.Size(); ++at) {
        if (impl_->clients[at].Get() != &client) {
            continue;
        }

        const usize handles = detail::CountEditorClientHandles(*impl_, client);
        if (handles != 0) {
            Log::Fatal(detail::LogEditorAssetSource,
                       "EditorAssetSourceClient destroyed while {Count} prepare handles remain",
                       handles);
        }

        client.ReportDestroyed();
        // 줄이기라 할당하지 않는다.
        (void)impl_->clients.TryRemoveAt(at, 1);
        return;
    }

    platform::Fatal("EditorAssetSourceClient does not belong to this EditorAssetSource");
}

Result<void> EditorAssetSource::Tick() noexcept {
    if (impl_ == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (!detail::OnEditorSourceThread(*impl_)) {
        return Result<void>::Failure(ErrorCode::WrongThread);
    }

    if (impl_->inListener) {
        return Result<void>::Failure(ErrorCode::WrongContext);
    }

    return detail::TickEditorSource(*impl_);
}

Result<void> EditorAssetSource::Describe(EditorAssetSourceStats& out) const noexcept {
    if (impl_ == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (!detail::OnEditorSourceThread(*impl_)) {
        return Result<void>::Failure(ErrorCode::WrongThread);
    }

    detail::DescribeEditorPrepareTables(*impl_, out);
    return Result<void>::Success();
}

const TargetProfile& EditorAssetSource::Profile() const noexcept {
    return RequireInitialized(impl_).profile;
}

const CookSettings& EditorAssetSource::Settings() const noexcept {
    return RequireInitialized(impl_).settings;
}

const CookedManifest& EditorAssetSource::Header() const noexcept {
    return RequireInitialized(impl_).header;
}

StringView EditorAssetSource::CookedRoot() const noexcept {
    return RequireInitialized(impl_).root.View();
}

const CookedManifest& EditorAssetSource::Record() const noexcept {
    const Impl& impl = RequireInitialized(impl_);
    if (detail::EditorPrepareThreaded(impl) && impl.job.active) {
        // 일이 있는 동안 기록은 준비 스레드가 쓴다(22.4.2 2).
        platform::Fatal("EditorAssetSource record read while preparing");
    }

    return impl.record;
}

} // namespace rocks

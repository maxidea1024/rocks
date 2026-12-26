#include "AssetCultureGroups.h"
#include "EngineAssetsInternal.h"

#include <Core/App/ProcessCommandLine.h>
#include <Core/Diagnostics/Log.h>
#include <Core/FileError.h>
#include <Core/Text/StringBuilder.h>
#include <AssetRuntime/AssetPrepareService.h>
#include <AssetRuntime/CookedManifestFile.h>
#include <Config/ConfigContext.h>
#include <EngineAssets/AssetCultureGroupSettings.generated.h>
#include <EngineAssets/AssetCultureGroupSettings.h>
#include <EngineAssets/EngineAssetManager.h>
#include <EngineAssets/EngineAssetsSubsystem.h>
#include <Localization/CultureTag.h>
#include <Localization/TextContext.h>
#include <ModuleLoader/HostServices.h>
#include <Platform/Atomics.h>
#include <Platform/Clock.h>
#include <Platform/Fatal.h>
#include <Platform/File.h>
#include <Platform/Process.h>
#include <TextCatalog/StartupCulture.h>

// EngineAssetsSubsystem 구현이다(Docs/Design/AssetSystem 11.8절).
namespace rocks {

namespace {

using engine_assets_detail::LogEngineAssets;

// 등록된 콘텐츠 서명 신뢰 정보다(SetContentTrust). 여러 스레드가 각자 엔진을 초기화해도 경쟁이 없게
// 원자적으로 쓰고 읽는다(release·acquire — 가리키는 값은 등록 전에 다 만들어져 있다).
const ContentTrust* ContentTrustSource = nullptr;

// 엔진 전용 실행의 엔진 디렉터리다(SetEngineOnlyDirectory — 엔진 Initialize 전에만 쓰고
// Initialize가 읽는다. 쓰기와 읽기가 겹치지 않는 것이 계약이라 원자 연산을 두지 않는다).
const char* EngineOnlyDirectoryData = nullptr;
usize EngineOnlyDirectoryBytes = 0;

// 초기화 실패 단계 이름의 버퍼 byte 수다(가장 긴 것은 "content signature (<칸>)").
constexpr usize InitializeStageBytes = 64;

// 동기 로드를 막는 프레임 안인지다(엔진 동기 구간은 허락한다 — Docs/Design/WorldStreaming 4.7.2절).
bool FrameRunning(void* context) noexcept {
    const Engine& engine = *static_cast<const Engine*>(context);
    return engine.IsInFrame() && !engine.IsBlockingAllowed();
}

// 단계 이름을 stage에 쓰고 error로 실패한다(Initialize 갈래 helper가 쓴다).
Result<void> EngineAssetsStageFailure(StringBuilderBase& stage, StringView name,
                                      ErrorCode error) noexcept {
    stage.Clear();
    (void)stage.TryAppend(name);
    return Result<void>::Failure(error);
}

} // namespace

namespace engine_assets_detail {

const ContentTrust* RegisteredContentTrust() noexcept {
    return platform::AtomicLoad<platform::MemoryOrder::Acquire>(&ContentTrustSource);
}

} // namespace engine_assets_detail

EngineAssetsSubsystem::EngineAssetsSubsystem(Allocator& allocator) noexcept
    : allocator_(&allocator), cookedRoot_(allocator), profile_(allocator),
      failedCulture_(allocator) {
}

EngineAssetsSubsystem::~EngineAssetsSubsystem() {
    Teardown();
}

void EngineAssetsSubsystem::SetContentTrust(const ContentTrust* trust) noexcept {
    platform::AtomicStore<platform::MemoryOrder::Release>(&ContentTrustSource, trust);
}

void EngineAssetsSubsystem::SetEngineOnlyDirectory(StringView engineDirectory) noexcept {
    EngineOnlyDirectoryData = engineDirectory.IsEmpty() ? nullptr : engineDirectory.Data();
    EngineOnlyDirectoryBytes = engineDirectory.ByteCount();
}

Result<void> EngineAssetsSubsystem::Initialize(Engine& engine) noexcept {
    using namespace engine_assets_detail;
    engine_ = &engine;
    Allocator& allocator = engine.GetAllocator();
    allocator_ = &allocator;
    if (engine.Settings() == nullptr) {
        Log::Error(LogEngineAssets, "EngineAssets requires an engine config context");
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    AssetDiagnostic diagnostic;
    auto fail = [&](StringView stage, ErrorCode error) noexcept {
        Log::Error(LogEngineAssets,
                   "EngineAssets initialization failed at {Stage}: {Error} (diagnostic {Code}, "
                   "cooked root '{Root}', profile '{Profile}')",
                   stage, ErrorCodeName(error), AssetDiagnosticName(diagnostic.code),
                   cookedRoot_.View(), profile_.View());
        Teardown();
        return Result<void>::Failure(error);
    };

    if (auto grouped = InitializeCultureGroups(); !grouped) {
        return fail("asset culture groups", grouped.Error());
    }

    // 원천 모드 판정(22.4.1 AS5e2): 호스트가 준비자 서비스를 올렸고 asset.editor_source가 참이다.
    AssetPrepareService* service = engine.Modules()->Services().Find<AssetPrepareService>();
    const bool editorSource = service != nullptr && EditorSourceVar.Get();
    if (service != nullptr && !editorSource) {
        Log::Info(LogEngineAssets,
                  "EngineAssets ignores the editor package source (asset.editor_source=false)");
    }

    char stageText[InitializeStageBytes];
    FixedStringBuilder stage{Span<char>(stageText)};
    if (auto chosen = editorSource ? InitializeEditorSource(*service, stage)
                                   : InitializeCookedManifest(diagnostic, stage);
        !chosen) {
        return fail(stage.View(), chosen.Error());
    }

    // 실행기·IO(11.8절 4 순서).
    if (auto started =
            io_.Start(platform::DefaultAsyncIoBackend(), static_cast<uint32>(IoWorkersVar.Get()));
        !started) {
        return fail("io context", FileErrorCode(started));
    }

    ioStarted_ = true;
    auto files = UniquePtr<AsyncCookedPackageIo>::TryMake(allocator, allocator, io_);
    if (!files) {
        return fail("package io", files.Error());
    }

    files_ = Move(files.Value());
    auto streamedFiles = UniquePtr<AsyncStreamedBulkIo>::TryMake(allocator, allocator, io_);
    if (!streamedFiles) {
        return fail("streamed bulk io", streamedFiles.Error());
    }

    streamedFiles_ = Move(streamedFiles.Value());
    auto scheduler = UniquePtr<WorkerScheduler>::TryMake(allocator, allocator);
    if (!scheduler) {
        return fail("loader scheduler", scheduler.Error());
    }

    scheduler_ = Move(scheduler.Value());
    WorkerSchedulerConfig schedulerConfig;
    schedulerConfig.workerCount = static_cast<uint32>(LoaderWorkersVar.Get());
    if (auto started = scheduler_->Start(schedulerConfig); !started) {
        return fail("loader scheduler", started.Error());
    }

    auto worker =
        UniquePtr<WorkerSchedulerLoaderWorker>::TryMake(allocator, *scheduler_, allocator);
    if (!worker) {
        return fail("loader worker", worker.Error());
    }

    worker_ = Move(worker.Value());
    stats_.loaderWorkers = scheduler_->Stats().workerCount;

    // 준비자(원천 모드 — AssetManager마다 하나, Teardown이 AssetManager 뒤에 놓는다).
    if (service_ != nullptr) {
        auto preparer = service_->CreatePreparer();
        if (!preparer) {
            return fail("asset preparer", preparer.Error());
        }

        preparer_ = preparer.Value();
    }

    // AssetManager(엔진 규칙 — 셸 viewport와 같은 생성 함수).
    EngineAssetManagerDesc desc;
    desc.allocator = &allocator;
    desc.types = &engine.Types();
    desc.names = &engine.Names();
    desc.manifest = manifestView_;
    desc.cookedRoot = cookedRoot_.View();
    desc.runtimeProfile = profile_.View();
    desc.io = files_.Get();
    desc.streamedIo = streamedFiles_.Get();
    desc.worker = worker_.Get();
    desc.maxPackagesInFlight = static_cast<uint32>(MaxPackagesInFlightVar.Get());
    desc.maxTempBytes = static_cast<uint64>(MaxTempBytesVar.Get());
    desc.inFrame = &FrameRunning;
    desc.inFrameContext = &engine;
    desc.preparer = preparer_;
    if (auto made = CreateEngineAssetManager(desc, manager_, &diagnostic); !made) {
        return fail("asset manager", made.Error());
    }

    if (service_ != nullptr) {
        stats_.editorSource = true;
        Log::Info(LogEngineAssets,
                  "EngineAssets reads assets from the editor package source '{Root}', profile "
                  "'{Profile}'",
                  cookedRoot_.View(), profile_.View());
    } else {
        Log::Info(LogEngineAssets,
                  "EngineAssets started: cooked root '{Root}', profile '{Profile}', {Entries} "
                  "entries",
                  cookedRoot_.View(), profile_.View(), manifest_->entries.Size());
    }

    // 시작 로드(첫 프레임 전 LoadBlocking·레벨)도 텍스트 언어와 그룹 언어의 판을 쓴다.
    SyncAssetCulture();
    return Result<void>::Success();
}

// 에셋 그룹을 읽고 설정 변경을 구독한다(Localization 6.5절 LZ11). 판을 쓰지 않는 에디터 Engine도
// 그룹 설정의 잘못은 시작 때 알린다.
Result<void> EngineAssetsSubsystem::InitializeCultureGroups() noexcept {
    config::ConfigContext& settings = *engine_->Settings();
    auto groups =
        UniquePtr<engine_assets_detail::AssetCultureGroups>::TryMake(*allocator_, *allocator_);
    if (!groups) {
        return Result<void>::Failure(groups.Error());
    }

    // 명령줄 언어는 시작 때의 그룹 언어보다 강하다(`--culture=ja`로 확인할 때 음성도 ja). 두 번 준
    // 것은 텍스트 서비스가 시작 실패로 알리므로 여기서는 있는 것으로 본다.
    bool ignoresCultures = false;
    if (ProcessCommandLine::IsCaptured()) {
        StringView value;
        auto found = FindCultureArgument(ProcessCommandLine::Get().Arguments(), value);
        ignoresCultures = !found || found.Value();
    }

    if (auto read = groups.Value()->Initialize(settings.Get<AssetCultureGroupSettings>(),
                                               engine_->Types(), ignoresCultures);
        !read) {
        return read;
    }

    // 다시 읽기는 프레임 시작 sync 안에서 오므로 표시만 하고 다음 SyncAssetCulture가 읽는다.
    auto subscribed =
        settings.OnSynced().TryAddLambda([this](const config::SyncChanges& changes) noexcept {
            for (const TypeId& type : changes.settings) {
                if (type == GeneratedType<AssetCultureGroupSettings>::Id()) {
                    groupSettingsChanged_ = true;
                }
            }
        });
    if (!subscribed) {
        return Result<void>::Failure(subscribed.Error());
    }

    cultureSettings_ = &settings;
    settingsSynced_ = subscribed.Value();
    groupSettingsChanged_ = false;
    cultureGroups_ = Move(groups.Value());
    ownerThread_ = platform::CurrentThreadId();
    return Result<void>::Success();
}

// 원천 모드: 매니페스트·루트·프로필은 원천의 것이다(읽기·서명 검사 없음).
Result<void> EngineAssetsSubsystem::InitializeEditorSource(AssetPrepareService& service,
                                                           StringBuilderBase& stage) noexcept {
    using namespace engine_assets_detail;
    if (!CookedRootVar.Get().IsEmpty()) {
        Log::Info(LogEngineAssets,
                  "asset.cooked_root {Root} is ignored in editor package source mode",
                  CookedRootVar.Get());
    }

    if (!RuntimeProfileVar.Get().IsEmpty()) {
        Log::Info(LogEngineAssets,
                  "asset.runtime_profile {Profile} is ignored in editor package source mode",
                  RuntimeProfileVar.Get());
    }

    service_ = &service;
    manifestView_ = &service.Manifest();
    cookedRoot_.Clear();
    if (auto copied = cookedRoot_.TryAppend(service.CookedRoot()); !copied) {
        return EngineAssetsStageFailure(stage, "cooked root", copied.Error());
    }

    profile_.Clear();
    if (auto copied = profile_.TryAppend(manifestView_->profileId.View()); !copied) {
        return EngineAssetsStageFailure(stage, "runtime profile", copied.Error());
    }

    return Result<void>::Success();
}

// 매니페스트 모드: 설정으로 쿠킹 루트·프로파일을 정하고 봉투(있으면)·rman을 읽는다.
Result<void> EngineAssetsSubsystem::InitializeCookedManifest(AssetDiagnostic& diagnostic,
                                                             StringBuilderBase& stage) noexcept {
    using namespace engine_assets_detail;
    Allocator& allocator = *allocator_;
    // 쿠킹 루트·프로파일(부팅 CVar — 시작 때 한 번). 엔진 전용 실행의 루트는 프로파일을
    // 담으므로 프로파일을 먼저 정한다.
    profile_.Clear();
    if (auto assigned = profile_.TryAppend(ResolveRuntimeProfile(RuntimeProfileVar.Get()));
        !assigned) {
        return EngineAssetsStageFailure(stage, "runtime profile", assigned.Error());
    }

    const StringView configuredRoot = CookedRootVar.Get();
    const StringView engineOnly(EngineOnlyDirectoryData,
                                EngineOnlyDirectoryData == nullptr ? 0 : EngineOnlyDirectoryBytes);
    StringView executableDir;
    if (configuredRoot.IsEmpty() && engineOnly.IsEmpty()) {
        // 진입점(Launch)이 캡처한 실행 파일 경로다(OS에서 얻은 절대 경로 — 긴 경로도 받는다).
        if (!ProcessCommandLine::IsCaptured()) {
            return EngineAssetsStageFailure(stage, "executable path", ErrorCode::InvalidArgument);
        }

        executableDir = ExecutableDirectoryOf(ProcessCommandLine::Get().ExecutablePath());
    }

    cookedRoot_.Clear();
    if (auto resolved = ResolveCookedRoot(configuredRoot, engineOnly, profile_.View(),
                                          executableDir, cookedRoot_);
        !resolved) {
        return EngineAssetsStageFailure(stage, "cooked root", resolved.Error());
    }

    // 매니페스트: 서명 봉투·rman 정책은 OpenCookedManifest 하나다(ContentSigning.ko.md 7절 4).
    CookedManifestOpenInfo info;
    auto manifest = OpenCookedManifest(allocator, platform::PhysicalFileSystem(),
                                       cookedRoot_.View(), RegisteredContentTrust(), stage, info);
    diagnostic = info.diagnostic;
    stats_.contentSigned = info.contentSigned;
    stats_.contentVersion = info.contentVersion;
    if (info.readsUnsigned) {
        Log::Warning(LogEngineAssets,
                     "Cooked content is not signed: '{Root}' has no {File}; reading {Manifest}",
                     cookedRoot_.View(), ContentEnvelopeFileName, CookedManifestFileName);
    }

    if (!manifest) {
        return Result<void>::Failure(manifest.Error());
    }

    auto made = UniquePtr<CookedManifest>::TryMake(allocator, Move(manifest.Value()));
    if (!made) {
        return EngineAssetsStageFailure(stage, "manifest", made.Error());
    }

    manifest_ = Move(made.Value());
    manifestView_ = manifest_.Get();
    return Result<void>::Success();
}

// 프레임·종료 단계는 Initialize가 성공한 뒤에만 불린다(엔진 규칙) — manager_가 있다.
void EngineAssetsSubsystem::OnFrameBegin(Engine&) noexcept {
    SyncAssetCulture();
    auto pumped = manager_->Pump(engine_assets_detail::ReadPumpBudget());
    if (!pumped) {
        // 프레임 안 Pump가 실패하는 경우(Shutdown 뒤 ShuttingDown 등)는 되돌아오지 않는다 — 처음
        // 한 번만 기록하고 횟수를 센다(11.8절 5).
        if (stats_.pumpFailures++ == 0) {
            Log::Error(LogEngineAssets, "Asset pump failed: {Error}",
                       ErrorCodeName(pumped.Error()));
        }

        return;
    }

    // 에셋 Registry 객체는 Discard로만 죽는다(6.1절) — Discard한 패키지의 로더 RootRef를 놓았을
    // 때만 수집한다(그 전에는 회수할 수 없다 — 11.7절 3).
    if (pumped.Value().releasedPackages != 0) {
        stats_.gcPending = true;
        if (manager_->Registry().CollectionPhase() != GcPhase::Idle) {
            releasedDuringCycle_ = true;
        }
    }
}

void EngineAssetsSubsystem::OnFrameEnd(Engine& engine) noexcept {
    if (!stats_.gcPending && stats_.lingering) {
        lingerSeconds_ += engine.Time().deltaSeconds;
        if (lingerSeconds_ >= engine_assets_detail::GcRetrySecondsVar.Get()) {
            stats_.lingering = false;
            stats_.gcPending = true;
        }
    }

    StepGarbageCollection();
}

bool EngineAssetsSubsystem::UsesAssetCulture() const noexcept {
    // 에디터 Engine은 판으로 바꾸지 않는다(UE Linker.cpp "The editor must not redirect packages for
    // localization" — 미리보기 언어는 문구만, 판은 Standalone 실행의 언어 인자가 고른다). 원천
    // 모드는 판 짝 테이블이 없다(LZ5d5 — Sandbox 원천 모드의 짝은 후속).
    return !engine_->IsEditor() && preparer_ == nullptr;
}

Result<void> EngineAssetsSubsystem::SelectAssetVersions(const CultureTag& culture) noexcept {
    Array<AssetTypeCulture> typeCultures(*allocator_);
    if (auto listed = cultureGroups_->AppendTypeCultures(typeCultures); !listed) {
        return listed;
    }

    if (auto set = manager_->SetAssetCulture(culture, typeCultures.View()); !set) {
        return set;
    }

    ++stats_.assetCultureChanges;
    cultureGroups_->Commit();
    return Result<void>::Success();
}

bool EngineAssetsSubsystem::FollowTextCulture() noexcept {
    // 공급자는 설치한 범위가 닫힐 때까지만 유효하다 — 쥐지 않고 부를 때마다 묻는다.
    const TextContextProvider* provider = DefaultTextContextProvider();
    if (provider == nullptr) {
        return false;
    }

    const TextContextSnapshot context = provider->Acquire();
    if (context.Revision() == textRevision_) {
        return false;
    }

    // 같은 언어의 catalog 재게시도 revision이 바뀐다 — 언어가 같으면 표를 다시 짓지 않는다.
    textRevision_ = context.Revision();
    const StringView culture = context.Culture();
    if (culture == assetCulture_.View() || culture == failedCulture_.View()) {
        return false;
    }

    auto tag = CultureTag::Parse(culture);
    const Result<void> set =
        tag ? SelectAssetVersions(tag.Value()) : Result<void>::Failure(tag.Error());
    if (!set) {
        // 앞 언어의 판을 그대로 쓴다. 같은 언어는 다른 언어가 올 때까지 다시 하지 않는다(이름
        // 복사가 실패하면 다음 revision에 다시 해 본다).
        ++stats_.assetCultureFailures;
        failedCulture_.Clear();
        (void)failedCulture_.TryAppend(culture);
        Log::Warning(LogEngineAssets,
                     "Localized asset versions for culture '{Culture}' could not be selected: "
                     "{Error}; keeping '{Previous}'",
                     culture, ErrorCodeName(set.Error()), assetCulture_.View());
        return false;
    }

    assetCulture_ = tag.Value();
    failedCulture_.Clear();
    Log::Info(LogEngineAssets, "Localized asset versions follow culture '{Culture}'", culture);
    return true;
}

void EngineAssetsSubsystem::SyncAssetCulture() noexcept {
    if (!UsesAssetCulture()) {
        return;
    }

    if (groupSettingsChanged_) {
        groupSettingsChanged_ = false;
        cultureGroups_->ApplySettings(cultureSettings_->Get<AssetCultureGroupSettings>());
    }

    // 텍스트 언어가 바뀌었으면 그때 지은 표에 그룹 언어도 들어 있다(한 프레임에 한 번만 짓는다).
    if (FollowTextCulture() || !cultureGroups_->HasChanges()) {
        return;
    }

    if (auto set = SelectAssetVersions(TextAssetCulture()); !set) {
        cultureGroups_->Revert();
        ++stats_.assetCultureFailures;
        Log::Warning(LogEngineAssets,
                     "The cultures of the asset culture groups could not be applied: {Error}; "
                     "keeping the previous cultures",
                     ErrorCodeName(set.Error()));
    }
}

CultureTag EngineAssetsSubsystem::TextAssetCulture() const noexcept {
    if (!assetCulture_.IsEmpty()) {
        return assetCulture_;
    }

    auto source = CultureTag::Parse(SourceTextCulture);
    if (!source) {
        platform::Fatal("The source text culture is not a culture tag");
    }

    return source.Value();
}

Result<void> EngineAssetsSubsystem::SetAssetGroupCulture(StringView group,
                                                         StringView culture) noexcept {
    if (manager_.Get() == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (platform::CurrentThreadId() != ownerThread_) {
        return Result<void>::Failure(ErrorCode::WrongThread);
    }

    if (!UsesAssetCulture()) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    const usize index = cultureGroups_->Find(group);
    if (index == engine_assets_detail::AssetCultureGroups::NotFoundIndex) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    auto tag = engine_assets_detail::AssetCultureGroups::ParseCulture(culture);
    if (!tag) {
        return Result<void>::Failure(tag.Error());
    }

    cultureGroups_->SetCulture(index, tag.Value());
    if (!cultureGroups_->HasChanges()) {
        return Result<void>::Success();
    }

    auto set = SelectAssetVersions(TextAssetCulture());
    if (!set) {
        cultureGroups_->Revert();
    }

    return set;
}

Result<CultureTag> EngineAssetsSubsystem::AssetGroupCulture(StringView group) const noexcept {
    if (manager_.Get() == nullptr) {
        return Result<CultureTag>::Failure(ErrorCode::InvalidArgument);
    }

    if (platform::CurrentThreadId() != ownerThread_) {
        return Result<CultureTag>::Failure(ErrorCode::WrongThread);
    }

    const usize index = cultureGroups_->Find(group);
    if (index == engine_assets_detail::AssetCultureGroups::NotFoundIndex) {
        return Result<CultureTag>::Failure(ErrorCode::NotFound);
    }

    const CultureTag& culture = cultureGroups_->Culture(index);
    return Result<CultureTag>::Success(culture.IsEmpty() ? TextAssetCulture() : culture);
}

void EngineAssetsSubsystem::StepGarbageCollection() noexcept {
    if (!stats_.gcPending) {
        return;
    }

    ObjectRegistry& registry = manager_->Registry();
    const ObjectAccessContext access = registry.OwnerAccess();
    auto failed = [this](ErrorCode error) noexcept {
        if (error == ErrorCode::Busy) {
            // 열린 생성 트랜잭션·Borrow — 정상이다(다음 프레임에 다시).
            ++stats_.gcBusySkips;
            return;
        }

        // 할당 실패 등은 그 프레임만의 일이라 매번 기록한다(다음 프레임에 다시 한다).
        ++stats_.gcFailures;
        Log::Error(LogEngineAssets, "Asset object GC step failed: {Error}", ErrorCodeName(error));
    };
    if (registry.CollectionPhase() == GcPhase::Idle) {
        if (auto begun = registry.BeginCollection(access); !begun) {
            failed(begun.Error());
            return;
        }

        releasedDuringCycle_ = false;
    }

    // 엔진 GC scheduler가 있으면 표식을 병렬로 한다(GC-S4) — 넘긴 조각 수를 센다.
    WorkerScheduler* scheduler = engine_->GcScheduler();
    stats_.gcParallelSteps += scheduler != nullptr ? 1u : 0u;
    auto progress =
        registry.StepCollection(access, engine_assets_detail::ReadGcBudget(), scheduler);
    if (!progress) {
        failed(progress.Error());
        return;
    }

    if (progress.Value().IsComplete()) {
        ++stats_.gcCycles;
        // cycle 시작 뒤 RootRef를 놓은 패키지가 더 있었으면 한 번 더 돈다.
        stats_.gcPending = releasedDuringCycle_;
        releasedDuringCycle_ = false;
        // Discard된 객체가 남았으면(쥔 쪽이 있다) 재시도 시간 뒤에 다시 돈다.
        stats_.lingering = registry.Stats().destroyRequested != 0;
        lingerSeconds_ = 0.0;
    }
}

Result<void> EngineAssetsSubsystem::CompleteInFlightWork(Engine&) noexcept {
    auto shut = manager_->Shutdown();
    if (!shut) {
        Log::Error(LogEngineAssets, "AssetManager shutdown failed: {Error}",
                   ErrorCodeName(shut.Error()));
    }

    return shut;
}

void EngineAssetsSubsystem::Deinitialize(Engine&) noexcept {
    Teardown();
}

void EngineAssetsSubsystem::Teardown() noexcept {
    // 11.8절 4의 역순이다. AssetManager 파괴는 살아 있는 handle 객체가 있으면 Fatal이다(계약).
    // 준비자는 그것을 쓴 AssetManager 뒤에 한 번만 놓는다(22.4.1 AS5e2).
    manager_.Reset();
    if (cultureSettings_ != nullptr) {
        // Remove는 Sync 리스너 안에서도 성공하고 다른 스레드면 OnSynced()가 먼저 Fatal이다. 실패는
        // 구독이 이미 없다는 뜻이라 불변식 위반이다.
        if (!cultureSettings_->OnSynced().Remove(settingsSynced_)) {
            platform::Fatal("EngineAssets could not stop following the asset culture groups");
        }

        cultureSettings_ = nullptr;
    }

    cultureGroups_.Reset();
    if (preparer_ != nullptr) {
        service_->DestroyPreparer(*preparer_);
        preparer_ = nullptr;
    }

    worker_.Reset();
    if (scheduler_.Get() != nullptr) {
        if (auto stopped = scheduler_->Shutdown(); !stopped) {
            Log::Error(LogEngineAssets, "Asset loader scheduler shutdown failed: {Error}",
                       ErrorCodeName(stopped.Error()));
        }

        scheduler_.Reset();
    }

    streamedFiles_.Reset();
    files_.Reset();
    if (ioStarted_) {
        if (auto stopped = io_.Shutdown(); !stopped) {
            Log::Error(LogEngineAssets, "Asset IO context shutdown failed: {Error}",
                       ErrorCodeName(FileErrorCode(stopped)));
        }

        ioStarted_ = false;
    }

    manifest_.Reset();
    manifestView_ = nullptr;
    service_ = nullptr;
}

EngineSubsystemType EngineAssetsSubsystemType() noexcept {
    EngineSubsystemType type;
    type.key = SubsystemKeyOf<EngineAssetsSubsystem>();
    type.name = "EngineAssets";
    type.create = [](Allocator& allocator) noexcept -> Result<UniquePtr<EngineSubsystem>> {
        auto created = UniquePtr<EngineAssetsSubsystem>::TryMake(allocator, allocator);
        if (!created) {
            return Result<UniquePtr<EngineSubsystem>>::Failure(created.Error());
        }

        return Result<UniquePtr<EngineSubsystem>>::Success(
            UniquePtr<EngineSubsystem>(Move(created.Value())));
    };
    return type;
}

} // namespace rocks

ROCKS_DEFINE_NATIVE_TYPE_KEY(rocks::EngineAssetsSubsystem)

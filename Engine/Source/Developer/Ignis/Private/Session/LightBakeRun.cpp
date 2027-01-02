#include "LightBakeRun.h"

#include "../Extract/BakeLevels.h"
#include "../IgnisAllocator.h"
#include "../OpenPackages.h"
#include "../Worker/QueryBakeWorkerVersion.h"
#include "CheckPublishLevels.h"
#include "CollectLevelStatistics.h"
#include "Follow/BuildBakeCandidate.h"
#include "HasBakeError.h"
#include "IsBakeCurrent.h"

#include <AssetDatabase/AssetService.h>
#include <AssetDatabase/EditorPackageSet.h>
#include <Core/Math/MathUtility.h>
#include <Ignis/BakeSceneExtract.h>
#include <Ignis/MergeBakeRunDiagnostics.h>
#include <Platform/Clock.h>
#include <Progress/ProgressBinding.h>
#include <Progress/ProgressScope.h>
#include <StaticLightingWorld/LevelLightingRegistry.h>
#include <TargetProfiles/TargetProfile.h>
#include <World/World.h>
#include <World/WorldSettings.generated.h>
#include <World/WorldSettings.h>
#include <WorldIntegration/Rendering/LightmapPreviewLimits.h>

// 굽기 세션의 시작과 끝이다(Docs/Design/Ignis 14.16.4절): 검사, 게임 스레드의 추출, worker 띄우기,
// 보고.
namespace rocks {

namespace LightBakeRun_cpp {

namespace {

using bake_session::BakeAttempt;
using bake_session::BakeCandidateScene;
using bake_session::BakeSessionStage;
using bake_session::HasBakeError;

// 지문만 만드는 추출이 추출 전체에서 차지하는 몫이다. 표면을 평가하지 않아 짧다.
constexpr double CheckExtractWeight = 1.0;
constexpr double FullExtractWeight = 4.0;

Result<void> AddGpuUnavailable(Array<BakeDiagnostic>& diagnostics) noexcept {
    BakeDiagnostic diagnostic(detail::IgnisAllocator());
    diagnostic.code = IgnisDiagnosticCode::GpuBackendUnavailable;
    diagnostic.severity = IgnisDiagnosticSeverity::Error;
    return diagnostics.TryPushBack(Move(diagnostic));
}

ProgressOutcome ProgressOutcomeOf(LightBakeResult result) noexcept {
    switch (result) {
    case LightBakeResult::Succeeded:
    case LightBakeResult::UpToDate:
        return ProgressOutcome::Succeeded;
    case LightBakeResult::Cancelled:
        return ProgressOutcome::Cancelled;
    case LightBakeResult::Blocked:
    case LightBakeResult::ComputeFailed:
    case LightBakeResult::PublishFailed:
        return ProgressOutcome::Failed;
    }

    return ProgressOutcome::Failed;
}

// 확정하지 못한 Level에 적을 오류다.
ErrorCode DiscardReason(LightBakeResult result, ErrorCode error) noexcept {
    if (error != ErrorCode::None) {
        return error;
    }

    return result == LightBakeResult::Cancelled ? ErrorCode::Cancelled
                                                : ErrorCode::DependencyFailed;
}

// 게시의 진단은 객체를 가리키지 않는다.
Result<void> AppendPublishDiagnostics(Span<const BakeDiagnostic> from,
                                      Array<BakeDiagnostic>& to) noexcept {
    for (const BakeDiagnostic& source : from) {
        BakeDiagnostic copy(detail::IgnisAllocator());
        copy.code = source.code;
        copy.severity = source.severity;
        copy.detail = source.detail;
        copy.values[0] = source.values[0];
        copy.values[1] = source.values[1];
        copy.asset = source.asset;
        if (auto pushed = to.TryPushBack(Move(copy)); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

Result<void> CopyLevelResults(Span<const BakePublishLevelResult> from,
                              Array<BakePublishLevelResult>& to) noexcept {
    for (const BakePublishLevelResult& source : from) {
        BakePublishLevelResult copy;
        copy.level = source.level;
        copy.data = source.data;
        copy.isPublished = source.isPublished;
        copy.publishId = source.publishId;
        copy.isLevelModified = source.isLevelModified;
        copy.error = source.error;
        if (auto path = copy.failedPath.TryAssign(source.failedPath.View()); !path) {
            return path;
        }

        if (auto pushed = to.TryPushBack(Move(copy)); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

// state에서 난, 진단으로 나타낼 수 없는 실패의 결과다. worker의 실패는 EndWithThread가 끝낸다.
LightBakeResult FailedResultOf(LightBakeState state) noexcept {
    switch (state) {
    case LightBakeState::Extracting:
        return LightBakeResult::Blocked;
    case LightBakeState::Baking:
        return LightBakeResult::ComputeFailed;
    case LightBakeState::Idle:
    case LightBakeState::Assembling:
    case LightBakeState::Publishing:
    case LightBakeState::Finished:
        break;
    }

    return LightBakeResult::PublishFailed;
}

} // namespace

} // namespace LightBakeRun_cpp

LightBakeSession::Run::Run(LightBakeOutcome& report) noexcept
    : editDiagnostics(detail::IgnisAllocator()), outcome(report),
      buildLevels(detail::IgnisAllocator()), buildLevelAssets(detail::IgnisAllocator()),
      outputDirectory(detail::IgnisAllocator()), intermediateDirectory(detail::IgnisAllocator()),
      workerPath(detail::IgnisAllocator()), workerArguments(detail::IgnisAllocator()),
      workerArgumentViews(detail::IgnisAllocator()), workerVersion(detail::IgnisAllocator()),
      images(detail::IgnisAllocator()) {
}

LightBakeSession::Run::~Run() {
    // 둘 다 먼저 멈추게 한 뒤에 기다린다.
    cancelSource.Cancel();
    candidate.RequestStop();
    if (attempt.Get() != nullptr) {
        attempt->RequestStop();
        attempt->thread.Stop();
        bake_session::BakeSessionFolder::DeletePreview(attempt->folder);
    }

    (void)candidate.Join();
    publisher.Discard();
    (void)progress.Finish(ProgressOutcome::Cancelled);
}

Result<void> LightBakeSession::Run::Start(World& world, const LightBakeRequest& desc) noexcept {
    using namespace LightBakeRun_cpp;
    stageStart = platform::MonotonicNanoseconds();
    if (desc.assets == nullptr || desc.assets->Packages().Index() == nullptr ||
        desc.intermediateDirectory.IsEmpty() || desc.profile == nullptr ||
        desc.savedInstances == nullptr || desc.assetChecksPerUpdate == 0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 저장할 때 쓰는 잠금을 몇 시간 뒤가 아니라 지금 본다.
    if (desc.lock != nullptr && !desc.lock->IsHeldFor(desc.assets->Packages().Index()->Layout())) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto copied = CopyRequest(desc); !copied) {
        return copied;
    }

    if (auto listed = ListBuildLevelAssets(world); !listed) {
        return listed;
    }

    auto source = CancelSource::CreateLinked(detail::IgnisAllocator(), request.cancel);
    if (!source) {
        return Result<void>::Failure(source.Error());
    }

    cancelSource = Move(source.Value());
    if (request.preview) {
        auto linked = CancelSource::CreateLinked(detail::IgnisAllocator(), cancelSource.Token());
        if (!linked) {
            return Result<void>::Failure(linked.Error());
        }

        previewCancel = Move(linked.Value());
    }

    bakedWorld = &world;
    persistentLevel = world.PersistentLevel();
    if (IsFollowing()) {
        // 편집을 막지 않으므로 진행 창을 띄우지 않는다.
        cancel = progress.BeginExtract(cancelSource.Token(), ProgressPresentation::Background);
        auto started = StartCandidate(world);
        isStarted = true;
        UpdateStatus();
        return started;
    }

    cancel = progress.BeginExtract(cancelSource.Token());
    // 바로 앞의 편집이 변환이나 파괴를 미뤄 두었으면 추출이 옛 값을 읽는다.
    if (!world.IsSettled()) {
        if (auto settled = world.Settle(); !settled) {
            return settled;
        }
    }

    Array<BakeDiagnostic> checks(detail::IgnisAllocator());
    if (auto checked = Check(world, checks); !checked) {
        return checked;
    }

    if (HasBakeError(checks.View())) {
        outcome.diagnostics = Move(checks);
        return Finish(LightBakeResult::Blocked);
    }

    BakeCandidateScene scene;
    if (auto extracted = ExtractNow(world, scene); !extracted) {
        return extracted;
    }

    isStarted = true;
    return Begin(&world, scene);
}

Result<void> LightBakeSession::Run::Begin(World* world,
                                          bake_session::BakeCandidateScene& scene) noexcept {
    const BakeExtractStatus status = scene.extracted->status;
    // 굽지 않아도 알린다.
    if (status != BakeExtractStatus::Blocked && !cancel.IsCancellationRequested()) {
        if (auto listed = ListStaleLevels(*scene.extracted); !listed) {
            return listed;
        }
    }

    // 추출을 다 한 뒤에 누른 취소도 놓치지 않는다. Launch에서 token이 바뀐다.
    const bool isCancelled = cancel.IsCancellationRequested();
    if (status == BakeExtractStatus::Ok && !scene.isCurrent && !isCancelled) {
        return Launch(world, scene);
    }

    auto made = MakeAttempt(scene);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    attempt = Move(made.Value());
    if (scene.isCurrent) {
        return Finish(LightBakeResult::UpToDate);
    }

    if (status == BakeExtractStatus::Blocked) {
        return Finish(LightBakeResult::Blocked);
    }

    if (isCancelled) {
        return Finish(LightBakeResult::Cancelled);
    }

    cancel = progress.BeginBake(cancelSource.Token());
    return StartDisabled();
}

Result<void> LightBakeSession::Run::CopyRequest(const LightBakeRequest& desc) noexcept {
    request = desc;
    lock = desc.lock;
    isFollowRequested = desc.followEdits;
    areBarsShown = desc.showsPreviewBars;
    edits.SetDelay(uint64{desc.editDelayMilliseconds} * 1'000'000);
    if (!outputDirectory.TryAssign(desc.outputDirectory) ||
        !intermediateDirectory.TryAssign(desc.intermediateDirectory) ||
        !workerPath.TryAssign(desc.workerPath) || !buildLevels.TryAppend(desc.buildLevels)) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    for (const StringView argument : desc.extraWorkerArguments) {
        String copy(detail::IgnisAllocator());
        if (!copy.TryAssign(argument) || !workerArguments.TryPushBack(Move(copy))) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }
    }

    // 배열이 다 찬 뒤에 가리킨다. 짧은 글자는 String 안에 있어 옮기면 자리가 바뀐다.
    for (const String& argument : workerArguments) {
        if (auto pushed = workerArgumentViews.TryPushBack(argument.View()); !pushed) {
            return pushed;
        }
    }

    request.outputDirectory = outputDirectory.View();
    request.intermediateDirectory = intermediateDirectory.View();
    request.workerPath = workerPath.View();
    request.buildLevels = buildLevels.View();
    request.extraWorkerArguments = workerArgumentViews.View();
    return Result<void>::Success();
}

Result<void> LightBakeSession::Run::ListBuildLevelAssets(const World& world) noexcept {
    for (const ObjectHandle level : buildLevels) {
        auto asset = world.GetLevelAsset(level);
        if (!asset) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        if (auto pushed = buildLevelAssets.TryPushBack(asset.Value()); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

Result<void> LightBakeSession::Run::Check(World& world, Array<BakeDiagnostic>& checks) noexcept {
    using namespace LightBakeRun_cpp;
    LightBakeWorldSettings settings;
    bool isDisabled = false;
    auto read = world.WithWorldSettings<WorldSettings>([&](WorldSettings& values) noexcept {
        settings = values.lightBakeSettings;
        isDisabled = values.forceNoPrecomputedLighting;
    });
    if (!read) {
        return read;
    }

    request.overrides.ApplyTo(settings);
    memoryBudgetMiB = static_cast<uint32>(math::Max(settings.cpuMemoryBudgetMiB, 0));
    if (!isDisabled && settings.backend == LightBakeBackend::Gpu) {
        if (auto added = AddGpuUnavailable(checks); !added) {
            return added;
        }
    }

    // 굽지 않는 World는 옛 결과를 비우므로 막지 않는다.
    if (!isDisabled && !request.profile->shaderSettings.allowStaticLighting) {
        if (auto added = bake_session::AddRefusal(
                bake_session::BakeRefusal::StaticLightingNotAllowed, AssetId{}, 0, checks);
            !added) {
            return added;
        }
    }

    Array<bake_extract::BakeLevel> levels(detail::IgnisAllocator());
    if (auto listed = bake_extract::ListBakeLevels(world, request.buildLevels, levels); !listed) {
        return listed;
    }

    EditorPackageSet* packages = IsWritingOnly() ? nullptr : &request.assets->Packages();
    if (auto checked = bake_session::CheckPublishLevels(packages, levels.View(), checks);
        !checked) {
        return checked;
    }

    if (HasBakeError(checks.View())) {
        return Result<void>::Success();
    }

    if (auto locked = LockLevels(levels.View(), checks); !locked) {
        return locked;
    }

    // 다시 읽을 때는 묻지 않는다. 프로세스 하나를 띄우는 동안 편집이 멈춘다. 처음 장면은 답을
    // 최신인지 보는 데 쓰므로 설정이 바뀌면 다시 묻는다.
    const bool isAsked =
        hasLaunched || (!workerVersion.IsEmpty() && askedDenoise == settings.denoise &&
                        askedDenoiser == settings.denoiser);
    if (isDisabled || isAsked || HasBakeError(checks.View())) {
        return Result<void>::Success();
    }

    askedDenoise = settings.denoise;
    askedDenoiser = settings.denoiser;

    // 추출은 몇 분 걸릴 수 있다. denoiser가 없으면 그 전에 알린다.
    bake_session::BakeWorkerVersionQuery query;
    query.workerPath = workerPath.View();
    query.denoise = settings.denoise;
    query.denoiser = settings.denoiser;
    query.limitMilliseconds = request.stallLimitMilliseconds;
    return bake_session::QueryBakeWorkerVersion(query, workerVersion, checks);
}

Result<void> LightBakeSession::Run::LockLevels(Span<const bake_extract::BakeLevel> levels,
                                               Array<BakeDiagnostic>& checks) noexcept {
    Array<AssetId> locked(detail::IgnisAllocator());
    AssetId owner;
    bool isOwnerListed = false;
    for (const bake_extract::BakeLevel& level : levels) {
        if (level.isMain && !level.asset.IsNull()) {
            owner = level.asset;
            isOwnerListed = level.isInBuildSet;
        }

        if (level.isInBuildSet) {
            if (auto pushed = locked.TryPushBack(level.asset); !pushed) {
                return pushed;
            }
        }
    }

    // 구울 Level이 없다.
    if (locked.IsEmpty()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (owner.IsNull()) {
        owner = locked[0];
    } else if (!isOwnerListed) {
        if (auto pushed = locked.TryPushBack(owner); !pushed) {
            return pushed;
        }
    }

    // 다시 읽을 때는 새로 든 Level만 더 잠근다. 뺀 Level의 잠금은 끝날 때 놓는다.
    AssetId busyLevel;
    auto held = folder.IsLocked()
                    ? folder.LockMore(locked.View(), busyLevel)
                    : folder.Lock(request.intermediateDirectory, locked.View(), owner, busyLevel);
    if (!held) {
        return held;
    }

    return busyLevel.IsNull() ? Result<void>::Success()
                              : bake_session::AddRefusal(bake_session::BakeRefusal::AlreadyBaking,
                                                         busyLevel, 0, checks);
}

BakeExtractOptions LightBakeSession::Run::ExtractOptions() const noexcept {
    BakeExtractOptions out;
    out.buildLevels = request.buildLevels;
    out.packages = &request.assets->Packages();
    out.profile = request.profile;
    out.formats = request.formats;
    out.scheduler = request.scheduler;
    out.nuggets = request.nuggets;
    out.savedInstances = request.savedInstances;
    out.supportLowQualityLightmaps = request.supportLowQualityLightmaps;
    out.overrides = request.overrides;
    out.cancel = cancel;
    return out;
}

void LightBakeSession::Run::RequestPreview(bake_session::BakeCandidateDesc& desc) const noexcept {
    desc.preparesPreview = request.preview;
    desc.maximumPreviewBytes = MaximumLightmapPreviewBytes();
    desc.previewCancel = previewCancel.Token();
}

void LightBakeSession::Run::WatchMeshes(World& world) noexcept {
    bake_preview::BakePreviewFeed& feed = attempt->preview;
    if (feed.Status().state == LightBakePreviewState::Stopped) {
        return;
    }

    const bake_extract::BakeAssetStamps* stamps = cache.Get() != nullptr ? &cache->stamps : nullptr;
    if (auto added = meshWatch.Add(feed.Serial(), attempt->extracted->lightmapMeshes.View(),
                                   request.assets->Packages(), stamps);
        !added) {
        feed.End(&world, added.Error());
    }
}

void LightBakeSession::Run::CheckBakedMeshes(World* world) noexcept {
    auto* registry = world != nullptr ? world->GetSubsystem<LevelLightingRegistry>() : nullptr;
    if (registry == nullptr) {
        return;
    }

    const uint64 elapsed = meshWatch.Update(request.assets->Packages(), *request.profile, *registry,
                                            request.assetChecksPerUpdate);
    // 거의 모두 패키지를 여는 시간이다.
    NoteJob("ReadBakedMesh", elapsed, elapsed);
}

Result<void> LightBakeSession::Run::ExtractNow(World& world,
                                               bake_session::BakeCandidateScene& scene) noexcept {
    using namespace LightBakeRun_cpp;
    auto binding = ProgressBinding::Bind(progress.Task(BakeSessionStage::Extract),
                                         ProgressBindingRole::Primary);
    EditorPackageSet& packages = request.assets->Packages();
    const bool isChecking = request.skipIfCurrent && !IsWritingOnly();
    ProgressScope scope(FullExtractWeight + (isChecking ? CheckExtractWeight : 0.0));
    if (isChecking) {
        scope.EnterStep(CheckExtractWeight);
        BakeExtractOptions options = ExtractOptions();
        options.evaluateSurfaces = false;
        auto quick = UniquePtr<BakeExtractResult>::TryMake(detail::IgnisAllocator());
        if (!quick) {
            return Result<void>::Failure(quick.Error());
        }

        if (auto ran = ExtractBakeScene(world, options, *quick.Value()); !ran) {
            return ran;
        }

        // 막힌 장면도 다시 추출한다. 표면까지 평가해야 진단이 모두 나온다.
        if (quick.Value()->status != BakeExtractStatus::Blocked) {
            auto current =
                bake_session::IsSceneCurrent(world, packages, *quick.Value(), workerVersion.View());
            if (!current) {
                return Result<void>::Failure(current.Error());
            }

            if (current.Value()) {
                scene.extracted = Move(quick.Value());
                scene.isCurrent = true;
                return Result<void>::Success();
            }
        }
    }

    scope.EnterStep(FullExtractWeight);
    bake_session::BakeCandidateDesc desc;
    desc.extract = ExtractOptions();
    desc.streamingRows = request.streamingRows;
    desc.folder = &folder;
    RequestPreview(desc);
    // 추출 전에 열려 있던 패키지는 닫지 않는다.
    Array<AssetId> before(detail::IgnisAllocator());
    if (auto listed = detail::ListOpenPackages(packages, before); !listed) {
        return listed;
    }

    bake_extract::ExtractGameLane lane(world, packages);
    auto built = bake_session::BuildBakeCandidate(lane, desc, scene);
    auto closed = packages.CloseTemporary(before.View());
    return built ? Move(closed) : Move(built);
}

Result<void> LightBakeSession::Run::ListStaleLevels(const BakeExtractResult& extracted) noexcept {
    outcome.staleLevels.Clear();
    isStaleListed = true;
    // 게시하지 않으면 다른 Level의 자료를 볼 까닭이 없다.
    return IsWritingOnly() ? Result<void>::Success()
                           : bake_session::ListStaleLevels(request.assets->Packages(), extracted,
                                                           outcome.staleLevels);
}

Result<UniquePtr<bake_session::BakeAttempt>>
LightBakeSession::Run::MakeAttempt(bake_session::BakeCandidateScene& scene) noexcept {
    auto made = UniquePtr<bake_session::BakeAttempt>::TryMake(detail::IgnisAllocator());
    if (made) {
        made.Value()->extracted = Move(scene.extracted);
        made.Value()->revision = scene.revision;
        made.Value()->folder = Move(scene.folder);
    }

    return made;
}

Result<void> LightBakeSession::Run::Launch(World* world,
                                           bake_session::BakeCandidateScene& scene) noexcept {
    using namespace LightBakeRun_cpp;
    auto made = MakeAttempt(scene);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    UniquePtr<BakeAttempt> last = Move(attempt);
    attempt = Move(made.Value());
    // 앞 작업에서 누른 취소는 새 작업으로 넘어오지 않는다.
    TakeProgressCancel();
    cancel = progress.BeginBake(cancelSource.Token());
    auto linked = CancelSource::CreateLinked(detail::IgnisAllocator(), cancel);
    if (!linked) {
        return Result<void>::Failure(linked.Error());
    }

    attempt->cancelSource = Move(linked.Value());
    if (last.Get() != nullptr) {
        bake_session::BakeSessionFolder::DeletePreview(last->folder);
    }

    BakeExtractResult& extracted = *attempt->extracted;
    if (request.preview && world != nullptr) {
        attempt->preview.SetHidden(isPreviewHidden);
        attempt->preview.SetBars(areBarsShown);
        attempt->preview.Begin(*world, extracted, attempt->revision,
                               attempt->folder.outDirectory.View(), Move(scene.preview),
                               previewCancel);
        WatchMeshes(*world);
    }

    scene.preview = bake_preview::PreparedBakePreview();
    if (last.Get() != nullptr &&
        attempt->preview.Status().state != LightBakePreviewState::Preparing) {
        last->preview.End(world);
    }

    bake_session::BakeSessionThreadDesc desc;
    desc.extracted = &extracted;
    desc.scheduler = request.scheduler;
    desc.worker.scenePath = attempt->folder.scenePath.View();
    desc.worker.sceneRevision = attempt->revision;
    desc.worker.outDirectory = attempt->folder.outDirectory.View();
    desc.worker.threads = request.threads;
    desc.worker.memoryBudgetMiB = memoryBudgetMiB;
    desc.worker.parent = progress.Task(BakeSessionStage::Bake);
    desc.worker.cancel = attempt->cancelSource.Token();
    desc.worker.stallLimitMilliseconds = request.stallLimitMilliseconds;
    desc.worker.workerPath = request.workerPath;
    desc.worker.extraArguments = request.extraWorkerArguments;
    desc.bakeThreadEnding = request.bakeThreadEnding;
    desc.bakeThreadEndingContext = request.bakeThreadEndingContext;
    attempt->preview.Connect(desc.worker);
    auto replaced = last.Get() != nullptr ? Move(last->extracted) : UniquePtr<BakeExtractResult>();
    if (auto started = attempt->thread.Start(desc, Move(replaced)); !started) {
        attempt->preview.End(world);
        return started;
    }

    attempt->hasStarted = true;
    outcome.bakedObjects = static_cast<uint32>(extracted.bakedObjects.Size());
    if (hasLaunched) {
        ++outcome.restarts;
    } else {
        outcome.extractNanoseconds = TakeStageTime();
    }

    hasLaunched = true;
    state = LightBakeState::Baking;
    UpdateStatus();
    return Result<void>::Success();
}

void LightBakeSession::Run::SetPreviewHidden(bool isHidden) noexcept {
    isPreviewHidden = isHidden;
    if (bake_preview::BakePreviewFeed* feed = Preview()) {
        feed->SetHidden(isHidden);
    }
}

void LightBakeSession::Run::SetPreviewBars(bool areShown) noexcept {
    areBarsShown = areShown;
    if (bake_preview::BakePreviewFeed* feed = Preview()) {
        feed->SetBars(areShown);
    }
}

Result<void> LightBakeSession::Run::Update(World* world) noexcept {
    TakeProgressCancel();
    // 취소했으면 worker가 끝나기를 기다리지 않고 앞의 조명으로 돌아간다.
    if (bake_preview::BakePreviewFeed* feed = Preview()) {
        feed->Update(world);
    }

    CheckBakedMeshes(world);
    auto updated = IsFollowPhase() ? UpdateFollowing(world) : UpdateState(world);
    bake_preview::BakePreviewFeed* feed = Preview();
    if (feed != nullptr && (!updated || state == LightBakeState::Finished)) {
        // 게시를 마친 것은 이미 넘겼다.
        feed->End(world);
    }

    UpdateStatus();
    return updated;
}

Result<void> LightBakeSession::Run::Fail(ErrorCode error) noexcept {
    // 보고를 만들다 실패했다.
    if (state == LightBakeState::Finished) {
        return Result<void>::Failure(error);
    }

    if (error == ErrorCode::Cancelled) {
        return Finish(LightBakeResult::Cancelled);
    }

    (void)Finish(LightBakeRun_cpp::FailedResultOf(state), error);
    return Result<void>::Failure(error);
}

Result<void> LightBakeSession::Run::Finish(LightBakeResult result, ErrorCode error) noexcept {
    using namespace LightBakeRun_cpp;
    // 아직 도는 스레드를 멈춘다. 모두 끝났으면 할 일이 없다.
    cancelSource.Cancel();
    candidate.RequestStop();
    if (attempt.Get() != nullptr) {
        attempt->RequestStop();
        attempt->thread.Stop();
    }

    (void)candidate.Join();
    publisher.Discard(DiscardReason(result, error));
    outcome.result = result;
    outcome.error = error;
    if (state == LightBakeState::Extracting) {
        outcome.extractNanoseconds = TakeStageTime();
    } else if (state == LightBakeState::Baking) {
        // UpdateBaking이 이미 적었으면 더할 것이 거의 없다.
        outcome.bakeNanoseconds += TakeStageTime();
    } else {
        outcome.publishNanoseconds = TakeStageTime();
    }

    state = LightBakeState::Finished;
    auto collected = CollectOutcome();
    if (!collected && outcome.error == ErrorCode::None) {
        outcome.error = collected.Error();
    }

    if (result == LightBakeResult::Succeeded && !request.keepIntermediate) {
        folder.DeleteRevisions();
    } else if (attempt.Get() != nullptr) {
        bake_session::BakeSessionFolder::DeletePreview(attempt->folder);
    }

    const ProgressOutcome ended = ProgressOutcomeOf(result);
    const ProgressTaskId task = progress.Finish(ended);
    outcome.failedTask = ended == ProgressOutcome::Failed ? task : NoProgressTask;
    return collected;
}

Result<void> LightBakeSession::Run::CollectOutcome() noexcept {
    using namespace LightBakeRun_cpp;
    // 처음 장면을 다 읽기 전에 끝났으면 보고할 것이 없다.
    if (attempt.Get() == nullptr) {
        return Result<void>::Success();
    }

    BakeExtractResult& extracted = *attempt->extracted;
    const bake_session::BakeSessionThread& thread = attempt->thread;
    if (auto merged = MergeBakeRunDiagnostics(thread.Diagnostics(), extracted); !merged) {
        return merged;
    }

    for (BakeDiagnostic& diagnostic : extracted.diagnostics) {
        if (auto pushed = outcome.diagnostics.TryPushBack(Move(diagnostic)); !pushed) {
            return pushed;
        }
    }

    if (auto appended = AppendPublishDiagnostics(publisher.Diagnostics(), outcome.diagnostics);
        !appended) {
        return appended;
    }

    if (auto counted = bake_session::CollectLevelStatistics(extracted, thread.ResultFile(),
                                                            thread.Atlases(), thread.Entries(),
                                                            thread.Volume(), outcome.statistics);
        !counted) {
        return counted;
    }

    if (!outcome.statistics.IsEmpty()) {
        outcome.volume = thread.Volume().statistics;
    }

    return CopyLevelResults(publisher.Levels(), outcome.levels);
}

uint64 LightBakeSession::Run::TakeStageTime() noexcept {
    const uint64 now = platform::MonotonicNanoseconds();
    const uint64 elapsed = now - stageStart;
    stageStart = now;
    return elapsed;
}

} // namespace rocks

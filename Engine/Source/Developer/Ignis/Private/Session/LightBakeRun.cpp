#include "LightBakeRun.h"

#include "../Extract/BakeLevels.h"
#include "../IgnisAllocator.h"
#include "../Publish/PublishTarget.h"
#include "../Worker/QueryBakeWorkerVersion.h"
#include "ApplyLightingData.h"
#include "AssignAtlasGroups.h"
#include "CheckPublishLevels.h"
#include "CollectLevelStatistics.h"
#include "IsBakeCurrent.h"

#include <AssetDatabase/AssetService.h>
#include <AssetDatabase/EditorPackageSet.h>
#include <Core/Math/MathUtility.h>
#include <Ignis/BakeSceneExtract.h>
#include <Ignis/MergeBakeRunDiagnostics.h>
#include <IgnisCore/Scene/BakeSceneFile.h>
#include <Platform/Clock.h>
#include <Progress/ProgressBinding.h>
#include <Progress/ProgressScope.h>
#include <TargetProfiles/TargetProfile.h>
#include <World/World.h>
#include <World/WorldSettings.generated.h>
#include <World/WorldSettings.h>

namespace rocks {

namespace LightBakeRun_cpp {

namespace {

using bake_session::BakeSessionStage;
using bake_session::BakeThreadPhase;

// 지문만 만드는 추출이 추출 전체에서 차지하는 몫이다. 표면을 평가하지 않아 짧다.
constexpr double CheckExtractWeight = 1.0;
constexpr double FullExtractWeight = 4.0;

bool HasError(Span<const BakeDiagnostic> diagnostics) noexcept {
    for (const BakeDiagnostic& diagnostic : diagnostics) {
        if (diagnostic.severity == IgnisDiagnosticSeverity::Error) {
            return true;
        }
    }

    return false;
}

Result<void> AddGpuUnavailable(Array<BakeDiagnostic>& diagnostics) noexcept {
    BakeDiagnostic diagnostic(detail::IgnisAllocator());
    diagnostic.code = IgnisDiagnosticCode::GpuBackendUnavailable;
    diagnostic.severity = IgnisDiagnosticSeverity::Error;
    return diagnostics.TryPushBack(Move(diagnostic));
}

BakeExtractOptions ExtractOptionsOf(const LightBakeRequest& request,
                                    const CancelToken& cancel) noexcept {
    BakeExtractOptions out;
    out.buildLevels = request.buildLevels;
    out.packages = &request.assets->Packages();
    out.profile = request.profile;
    out.formats = request.formats;
    out.scheduler = request.scheduler;
    out.nuggets = request.nuggets;
    out.supportLowQualityLightmaps = request.supportLowQualityLightmaps;
    out.overrides = request.overrides;
    out.cancel = cancel;
    return out;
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

} // namespace

} // namespace LightBakeRun_cpp

LightBakeSession::Run::Run(LightBakeOutcome& report) noexcept
    : outcome(report), outputDirectory(detail::IgnisAllocator()),
      intermediateDirectory(detail::IgnisAllocator()), workerPath(detail::IgnisAllocator()),
      workerArguments(detail::IgnisAllocator()), workerArgumentViews(detail::IgnisAllocator()),
      workerVersion(detail::IgnisAllocator()), images(detail::IgnisAllocator()) {
}

LightBakeSession::Run::~Run() {
    cancelSource.Cancel();
    thread.Stop();
    folder.DeletePreview();
    publisher.Discard();
    (void)progress.Finish(ProgressOutcome::Cancelled);
}

Result<void> LightBakeSession::Run::Start(World& world, const LightBakeRequest& request) noexcept {
    using namespace LightBakeRun_cpp;
    stageStart = platform::MonotonicNanoseconds();
    if (request.assets == nullptr || request.assets->Packages().Index() == nullptr ||
        request.intermediateDirectory.IsEmpty() || request.profile == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 저장할 때 쓰는 잠금을 몇 시간 뒤가 아니라 지금 본다.
    if (request.lock != nullptr &&
        !request.lock->IsHeldFor(request.assets->Packages().Index()->Layout())) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto copied = CopyRequest(request); !copied) {
        return copied;
    }

    auto source = CancelSource::CreateLinked(detail::IgnisAllocator(), request.cancel);
    if (!source) {
        return Result<void>::Failure(source.Error());
    }

    cancelSource = Move(source.Value());
    cancel = progress.BeginExtract(cancelSource.Token());
    // 바로 앞의 편집이 변환이나 파괴를 미뤄 두었으면 추출이 옛 값을 읽는다.
    if (!world.IsSettled()) {
        if (auto settled = world.Settle(); !settled) {
            return settled;
        }
    }

    Array<BakeDiagnostic> checks(detail::IgnisAllocator());
    if (auto checked = Check(world, request, checks); !checked) {
        return checked;
    }

    if (HasError(checks.View())) {
        outcome.diagnostics = Move(checks);
        return Finish(LightBakeResult::Blocked);
    }

    auto isCurrent = Extract(world, request);
    if (!isCurrent) {
        return Result<void>::Failure(isCurrent.Error());
    }

    // 굽지 않아도 알린다. 게시하지 않으면 다른 Level의 자료를 볼 까닭이 없다.
    if (extracted.status != BakeExtractStatus::Blocked && !cancel.IsCancellationRequested() &&
        !IsWritingOnly()) {
        if (auto listed =
                bake_session::ListStaleLevels(assets->Packages(), extracted, outcome.staleLevels);
            !listed) {
            return listed;
        }
    }

    if (isCurrent.Value()) {
        return Finish(LightBakeResult::UpToDate);
    }

    if (extracted.status == BakeExtractStatus::Blocked) {
        return Finish(LightBakeResult::Blocked);
    }

    // 추출을 다 한 뒤에 누른 취소도 놓치지 않는다. 아래에서 token이 바뀐다.
    if (cancel.IsCancellationRequested()) {
        return Finish(LightBakeResult::Cancelled);
    }

    if (extracted.status == BakeExtractStatus::Ok) {
        if (auto grouped = bake_session::AssignAtlasGroups(world, assets->Packages(),
                                                           request.streamingRows, extracted);
            !grouped) {
            return grouped;
        }
    }

    cancel = progress.BeginBake(cancelSource.Token());
    return extracted.status == BakeExtractStatus::Disabled ? StartDisabled()
                                                           : StartBaking(world, request);
}

Result<void> LightBakeSession::Run::CopyRequest(const LightBakeRequest& request) noexcept {
    assets = request.assets;
    lock = request.lock;
    isKeepingIntermediate = request.keepIntermediate;
    if (!outputDirectory.TryAssign(request.outputDirectory) ||
        !intermediateDirectory.TryAssign(request.intermediateDirectory) ||
        !workerPath.TryAssign(request.workerPath)) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    for (const StringView argument : request.extraWorkerArguments) {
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

    return Result<void>::Success();
}

Result<void> LightBakeSession::Run::Check(World& world, const LightBakeRequest& request,
                                          Array<BakeDiagnostic>& checks) noexcept {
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

    EditorPackageSet* packages = IsWritingOnly() ? nullptr : &assets->Packages();
    if (auto checked = bake_session::CheckPublishLevels(packages, levels.View(), checks);
        !checked) {
        return checked;
    }

    if (HasError(checks.View())) {
        return Result<void>::Success();
    }

    if (auto locked = LockLevels(request, levels.View(), checks); !locked) {
        return locked;
    }

    if (isDisabled || HasError(checks.View())) {
        return Result<void>::Success();
    }

    // 추출은 몇 분 걸릴 수 있다. denoiser가 없으면 그 전에 알린다.
    bake_session::BakeWorkerVersionQuery query;
    query.workerPath = workerPath.View();
    query.denoise = settings.denoise;
    query.denoiser = settings.denoiser;
    return bake_session::QueryBakeWorkerVersion(query, workerVersion, checks);
}

Result<void> LightBakeSession::Run::LockLevels(const LightBakeRequest& request,
                                               Span<const bake_extract::BakeLevel> levels,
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

    AssetId busyLevel;
    if (auto held = folder.Lock(request.intermediateDirectory, locked.View(), owner, busyLevel);
        !held) {
        return held;
    }

    return busyLevel.IsNull() ? Result<void>::Success()
                              : bake_session::AddRefusal(bake_session::BakeRefusal::AlreadyBaking,
                                                         busyLevel, 0, checks);
}

Result<bool> LightBakeSession::Run::Extract(World& world,
                                            const LightBakeRequest& request) noexcept {
    using namespace LightBakeRun_cpp;
    auto binding = ProgressBinding::Bind(progress.Task(BakeSessionStage::Extract),
                                         ProgressBindingRole::Primary);
    const bool isChecking = request.skipIfCurrent && !IsWritingOnly();
    ProgressScope scope(FullExtractWeight + (isChecking ? CheckExtractWeight : 0.0));
    BakeExtractOptions options = ExtractOptionsOf(request, cancel);
    if (isChecking) {
        scope.EnterStep(CheckExtractWeight);
        options.evaluateSurfaces = false;
        if (auto quick = ExtractBakeScene(world, options, extracted); !quick) {
            return Result<bool>::Failure(quick.Error());
        }

        if (extracted.status != BakeExtractStatus::Blocked) {
            bool isStreaming = false;
            if (auto read = world.WithWorldSettings<WorldSettings>(
                    [&](const WorldSettings& settings) noexcept {
                        isStreaming = settings.streaming.enabled;
                    });
                !read) {
                return Result<bool>::Failure(read.Error());
            }

            auto current = bake_session::IsBakeCurrent(*options.packages, extracted,
                                                       workerVersion.View(), isStreaming);
            if (!current || current.Value()) {
                return current;
            }
        }

        // 막힌 장면도 다시 추출한다. 표면까지 평가해야 진단이 모두 나온다.
        options.evaluateSurfaces = true;
    }

    scope.EnterStep(FullExtractWeight);
    auto full = ExtractBakeScene(world, options, extracted);
    return full ? Result<bool>::Success(false) : Result<bool>::Failure(full.Error());
}

Result<void> LightBakeSession::Run::StartDisabled() noexcept {
    outcome.extractNanoseconds = TakeStageTime();
    state = LightBakeState::Publishing;
    if (IsWritingOnly()) {
        if (auto opened = writer.Open(outputDirectory.View()); !opened) {
            return opened;
        }

        if (auto written = writer.Finish(extracted, thread.ResultFile(), {}, {}, {}); !written) {
            return written;
        }

        return Finish(LightBakeResult::Succeeded);
    }

    // 한 번도 굽지 않은 Level에는 비울 자료가 없다.
    Array<AssetId> linked(detail::IgnisAllocator());
    for (const AssetId& level : extracted.publishLevels) {
        bake_publish::PublishTarget target(detail::IgnisAllocator());
        auto resolved = bake_publish::ResolvePublishTarget(assets->Packages(), level, target);
        if (resolved && !target.isLinked) {
            continue;
        }

        if (auto pushed = linked.TryPushBack(level); !pushed) {
            return pushed;
        }
    }

    extracted.publishLevels = Move(linked);
    if (extracted.publishLevels.IsEmpty()) {
        return Finish(LightBakeResult::Succeeded);
    }

    auto opened = OpenPublisher();
    return opened ? Result<void>::Success() : Result<void>::Failure(opened.Error());
}

Result<void> LightBakeSession::Run::StartBaking(World& world,
                                                const LightBakeRequest& request) noexcept {
    Array<uint8> scene(detail::IgnisAllocator());
    if (auto packed = WriteBakeScene(extracted.scene, scene); !packed) {
        return packed;
    }

    auto revision = ReadBakeSceneRevision(scene.View());
    if (!revision) {
        return Result<void>::Failure(revision.Error());
    }

    if (auto opened = folder.Open(revision.Value(), scene.View()); !opened) {
        return opened;
    }

    if (request.preview) {
        preview.SetBars(request.showsPreviewBars);
        preview.Begin(world, extracted, revision.Value(), folder.OutDirectory(), cancel);
    }

    bake_session::BakeSessionThreadDesc desc;
    desc.extracted = &extracted;
    desc.scheduler = request.scheduler;
    desc.worker.scenePath = folder.ScenePath();
    desc.worker.sceneRevision = revision.Value();
    desc.worker.outDirectory = folder.OutDirectory();
    desc.worker.threads = request.threads;
    desc.worker.memoryBudgetMiB = memoryBudgetMiB;
    desc.worker.parent = progress.Task(bake_session::BakeSessionStage::Bake);
    desc.worker.cancel = cancel;
    desc.worker.stallLimitMilliseconds = request.stallLimitMilliseconds;
    desc.worker.workerPath = workerPath.View();
    desc.worker.extraArguments = workerArgumentViews.View();
    preview.Connect(desc.worker);
    if (auto started = thread.Start(desc); !started) {
        preview.End(&world);
        return started;
    }

    outcome.bakedObjects = static_cast<uint32>(extracted.bakedObjects.Size());
    outcome.extractNanoseconds = TakeStageTime();
    state = LightBakeState::Baking;
    UpdateProgressMessage();
    return Result<void>::Success();
}

Result<void> LightBakeSession::Run::Update(World* world) noexcept {
    // 취소했으면 worker가 끝나기를 기다리지 않고 앞의 조명으로 돌아간다.
    preview.Update(world);
    auto updated = UpdateState(world);
    if (!updated || state == LightBakeState::Finished) {
        // 게시를 마친 것은 이미 넘겼다.
        preview.End(world);
    }

    UpdateProgressMessage();
    return updated;
}

void LightBakeSession::Run::UpdateProgressMessage() noexcept {
    progress.ShowPreparing(state == LightBakeState::Baking &&
                           preview.Status().state == LightBakePreviewState::Preparing);
}

Result<void> LightBakeSession::Run::UpdateState(World* world) noexcept {
    switch (state) {
    case LightBakeState::Baking:
        return UpdateBaking();
    case LightBakeState::Assembling:
        return UpdateAssembling();
    case LightBakeState::Publishing:
        return UpdatePublishing(world);
    case LightBakeState::Idle:
    case LightBakeState::Extracting:
    case LightBakeState::Finished:
        break;
    }

    return Result<void>::Success();
}

Result<void> LightBakeSession::Run::UpdateBaking() noexcept {
    const bake_session::BakeThreadPhase phase = thread.Phase();
    if (phase == bake_session::BakeThreadPhase::Baking) {
        return Result<void>::Success();
    }

    outcome.bakeNanoseconds = TakeStageTime();
    if (phase == bake_session::BakeThreadPhase::Done &&
        thread.Outcome().status != BakeWorkerRunStatus::Ok) {
        return EndWithThread();
    }

    progress.FinishStage(bake_session::BakeSessionStage::Bake);
    state = LightBakeState::Assembling;
    outcome.atlases = static_cast<uint32>(thread.Atlases().Size());
    if (IsWritingOnly()) {
        if (auto opened = writer.Open(outputDirectory.View()); !opened) {
            return opened;
        }
    }

    return UpdateAssembling();
}

bool LightBakeSession::Run::NeedsLock() const noexcept {
    const bool isSaving =
        state == LightBakeState::Assembling || state == LightBakeState::Publishing;
    return isSaving && lock == nullptr && !IsWritingOnly();
}

Result<void> LightBakeSession::Run::SetLock(const AssetDatabaseLock& held) noexcept {
    if (!NeedsLock() || !held.IsHeldFor(assets->Packages().Index()->Layout())) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    lock = &held;
    // 잠금을 기다린 시간은 저장한 시간이 아니다.
    (void)TakeStageTime();
    return Result<void>::Success();
}

Result<bool> LightBakeSession::Run::OpenPublisher() noexcept {
    if (isPublisherOpen) {
        return Result<bool>::Success(true);
    }

    if (lock == nullptr) {
        return Result<bool>::Success(false);
    }

    BakePublishDesc desc;
    desc.assets = assets;
    desc.lock = lock;
    desc.extracted = &extracted;
    desc.result = &thread.ResultFile();
    desc.atlases = thread.Atlases();
    desc.entries = thread.Entries();
    desc.depthMaps = thread.DepthMaps();
    desc.volume = &thread.Volume();
    desc.intermediateDirectory = intermediateDirectory.View();
    if (auto begun = publisher.Begin(desc); !begun) {
        return Result<bool>::Failure(begun.Error());
    }

    isPublisherOpen = true;
    return Result<bool>::Success(true);
}

Result<void> LightBakeSession::Run::UpdateAssembling() noexcept {
    if (cancel.IsCancellationRequested()) {
        return Finish(LightBakeResult::Cancelled);
    }

    if (!IsWritingOnly()) {
        auto opened = OpenPublisher();
        if (!opened) {
            return Result<void>::Failure(opened.Error());
        }

        if (!opened.Value()) {
            // 스레드가 실패했으면 저장할 것이 없으므로 잠금을 기다리지 않는다.
            const bool hasFailed = thread.Phase() == bake_session::BakeThreadPhase::Done &&
                                   thread.Outcome().status != BakeWorkerRunStatus::Ok;
            return hasFailed ? EndWithThread() : Result<void>::Success();
        }
    }

    if (images.IsEmpty()) {
        // 끝났는지를 먼저 본다. 그 뒤에 남은 atlas가 없으면 더 오지 않는다.
        const bool isDone = thread.Phase() == bake_session::BakeThreadPhase::Done;
        if (!thread.TakeImages(images)) {
            if (!isDone) {
                return Result<void>::Success();
            }

            return thread.Outcome().status == BakeWorkerRunStatus::Ok ? StartPublishing()
                                                                      : EndWithThread();
        }
    }

    return SaveNextAtlas();
}

Result<void> LightBakeSession::Run::SaveNextAtlas() noexcept {
    BakedLightmapImages& image = images[nextImage];
    auto saved = IsWritingOnly() ? writer.AddAtlas(image) : publisher.AddAtlas(Move(image));
    if (!saved) {
        return saved;
    }

    if (++nextImage == images.Size()) {
        images.Clear();
        nextImage = 0;
    }

    progress.Report(bake_session::BakeSessionStage::Assemble, ++savedAtlases,
                    thread.Atlases().Size());
    return Result<void>::Success();
}

Result<void> LightBakeSession::Run::StartPublishing() noexcept {
    progress.FinishStage(bake_session::BakeSessionStage::Assemble);
    state = LightBakeState::Publishing;
    if (!IsWritingOnly()) {
        return Result<void>::Success();
    }

    if (auto written = writer.Finish(extracted, thread.ResultFile(), folder.OutDirectory(),
                                     thread.Atlases(), thread.Entries());
        !written) {
        return written;
    }

    return Finish(LightBakeResult::Succeeded);
}

Result<void> LightBakeSession::Run::UpdatePublishing(World* world) noexcept {
    // 구운 조명을 끈 레벨은 여기서 처음 잠금을 기다린다.
    auto opened = OpenPublisher();
    if (!opened) {
        return Result<void>::Failure(opened.Error());
    }

    if (!opened.Value()) {
        return cancel.IsCancellationRequested() ? Finish(LightBakeResult::Cancelled)
                                                : Result<void>::Success();
    }

    const usize levelCount = publisher.Levels().Size();
    if (!isApplyPending) {
        if (cancel.IsCancellationRequested()) {
            return Finish(LightBakeResult::Cancelled);
        }

        if (auto published = publisher.PublishLevel(nextLevel); !published) {
            return published;
        }

        isApplyPending = publisher.Levels()[nextLevel].isPublished;
        progress.Report(bake_session::BakeSessionStage::Publish, ++nextLevel, levelCount);
    }

    if (isApplyPending) {
        const BakePublishLevelResult& published = publisher.Levels()[nextLevel - 1];
        if (world != nullptr &&
            !bake_session::ApplyLightingData(*world, published.level, published.data)) {
            return Result<void>::Success();
        }

        isApplyPending = false;
    }

    if (nextLevel < levelCount) {
        return Result<void>::Success();
    }

    preview.Finish(world, publisher.Levels());
    for (const BakePublishLevelResult& level : publisher.Levels()) {
        if (level.error != ErrorCode::None) {
            return Finish(LightBakeResult::PublishFailed);
        }
    }

    return Finish(LightBakeResult::Succeeded);
}

Result<void> LightBakeSession::Run::EndWithThread() noexcept {
    const bake_session::BakeThreadOutcome& ended = thread.Outcome();
    if (ended.error == ErrorCode::Cancelled) {
        return Finish(LightBakeResult::Cancelled);
    }

    if (ended.error != ErrorCode::None) {
        (void)Finish(LightBakeResult::ComputeFailed, ended.error);
        return Result<void>::Failure(ended.error);
    }

    return Finish(ended.status == BakeWorkerRunStatus::Cancelled ? LightBakeResult::Cancelled
                                                                 : LightBakeResult::ComputeFailed);
}

Result<void> LightBakeSession::Run::Fail(ErrorCode error) noexcept {
    // 보고를 만들다 실패했다.
    if (state == LightBakeState::Finished) {
        return Result<void>::Failure(error);
    }

    if (error == ErrorCode::Cancelled) {
        return Finish(LightBakeResult::Cancelled);
    }

    // 계산의 실패는 EndWithThread가 끝낸다. 그 뒤에 남는 실패는 모두 저장이다.
    const LightBakeResult result = state == LightBakeState::Extracting
                                       ? LightBakeResult::Blocked
                                       : LightBakeResult::PublishFailed;
    (void)Finish(result, error);
    return Result<void>::Failure(error);
}

Result<void> LightBakeSession::Run::Finish(LightBakeResult result, ErrorCode error) noexcept {
    using namespace LightBakeRun_cpp;
    // 아직 도는 스레드를 멈춘다. 모두 끝났으면 할 일이 없다.
    cancelSource.Cancel();
    thread.Stop();
    publisher.Discard(DiscardReason(result, error));
    outcome.result = result;
    outcome.error = error;
    if (state == LightBakeState::Extracting) {
        outcome.extractNanoseconds = TakeStageTime();
    } else if (state != LightBakeState::Baking) {
        outcome.publishNanoseconds = TakeStageTime();
    }

    state = LightBakeState::Finished;
    auto collected = CollectOutcome();
    if (!collected && outcome.error == ErrorCode::None) {
        outcome.error = collected.Error();
    }

    if (result == LightBakeResult::Succeeded && !isKeepingIntermediate) {
        folder.Delete();
    } else {
        folder.DeletePreview();
    }

    const ProgressOutcome ended = ProgressOutcomeOf(result);
    const ProgressTaskId task = progress.Finish(ended);
    outcome.failedTask = ended == ProgressOutcome::Failed ? task : NoProgressTask;
    return collected;
}

Result<void> LightBakeSession::Run::CollectOutcome() noexcept {
    using namespace LightBakeRun_cpp;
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

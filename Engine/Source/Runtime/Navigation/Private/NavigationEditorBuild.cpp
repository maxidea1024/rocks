// 편집 World가 편집을 따라 navmesh를 짓는 코드다(Docs/Design/Navigation 15.5절). 전체 짓기도 좌표
// 대기열로 나눠 해서 편집기를 막지 않는다.
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Navigation/NavigationWorldSubsystem.h>

#include "NavDynamicState.h"
#include "NavEditorState.h"
#include "NavLinkTable.h"
#include "NavMeshState.h"
#include "NavigationLog.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <DetourNavMesh.h>
#include <Navigation/NavGeometry.h>
#include <Navigation/NavGeometryExport.h>
#include <Navigation/NavMeshBuilder.h>
#include <Navigation/NavTileData.h>
#include <Navigation/NavigationAllocator.h>
#include <Platform/Clock.h>
#include <World/World.h>

namespace rocks {

using navigation::NavEditorAgentBuild;
using navigation::NavEditorState;

namespace {

// FinishBuild가 나아가지 못하고 되풀이하는 횟수의 상한이다(메모리 부족 등).
constexpr int FinishStallLimit = 4;

// fresh와 같은 자리에 같은 tile을 두고 표면도 똑같이 남기는 navmesh인지다. 그러면 새 tile을
// current에 넣을 수 있다.
bool HasSameLayout(const NavMesh& current, const NavMesh& fresh) noexcept {
    const NavMesh::State* a = NavMeshInternal::StateOf(current);
    const NavMesh::State* b = NavMeshInternal::StateOf(fresh);
    return a != nullptr && b != nullptr && a->origin == b->origin &&
           a->plan.tileWidth == b->plan.tileWidth && a->plan.minHeight == b->plan.minHeight &&
           a->plan.maxHeight == b->plan.maxHeight && a->plan.keepSurfaces == b->plan.keepSurfaces &&
           a->tilePoolSize == b->tilePoolSize;
}

// 전체 짓기의 좌표 가운데 편집이 바꾸지 않은 것을 대기에서 뺀다.
void DropUneditedTiles(navigation::NavPendingTiles& pending,
                       const NavEditorAgentBuild& build) noexcept {
    // 옆의 navmesh에 지을 좌표는 앞의 것과 자리가 다르다.
    if (build.atSide) {
        pending.Clear();
        return;
    }

    for (auto [key, edited] : build.tiles) {
        if (!edited) {
            (void)pending.queued.Erase(key);
        }
    }

    pending.DropUnqueued();
}

// navmesh가 가진 tile의 좌표를 더한다. 경계 밖에 남은 것도 든다.
bool AppendExistingTiles(const NavMesh& navMesh, Array<NavTileCoord>& out) noexcept {
    const dtNavMesh& mesh = *NavMeshInternal::StateOf(navMesh)->mesh;
    for (int slot = 0; slot < mesh.getMaxTiles(); ++slot) {
        const dtMeshTile* tile = mesh.getTile(slot);
        if (tile != nullptr && tile->header != nullptr &&
            !out.TryPushBack(NavTileCoord{tile->header->x, tile->header->y})) {
            return false;
        }
    }

    return true;
}

// 모든 좌표를 대기에 넣고 전체 짓기의 몫으로 적는다. 이미 대기 중인 좌표는 편집의 것이기도 하고,
// coords에 없어도 이 짓기가 짓는다.
bool EnqueueFullBuild(navigation::NavPendingTiles& pending, Span<const NavTileCoord> coords,
                      HashMap<uint64, bool>& tiles) noexcept {
    for (const navigation::NavPendingTile& waiting : pending.queue) {
        if (!tiles.Insert(navigation::PendingTileKey(waiting.coord), true)) {
            return false;
        }
    }

    for (const NavTileCoord coord : coords) {
        const uint64 key = navigation::PendingTileKey(coord);
        if (tiles.Contains(key)) {
            continue;
        }

        if (!tiles.Insert(key, false) || !pending.Enqueue(coord)) {
            return false;
        }
    }

    return true;
}

} // namespace

Result<void> NavigationWorldSubsystem::RequestBuild() noexcept {
    if (!editor_ || world_ == nullptr) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    ApplyMapSettings();
    if (!HasNavigation()) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    editor_->buildRequested = true;
    editor_->startRequested = true;
    return Result<void>::Success();
}

void NavigationWorldSubsystem::CancelBuild() noexcept {
    if (!editor_ || !editor_->buildRequested) {
        return;
    }

    NavEditorState& editor = *editor_;
    editor.buildRequested = false;
    editor.startRequested = false;
    // 쓸 수 있는 navmesh가 처음부터 없었다. 시작했다가 형상이 오기를 다시 기다리는 중이어도
    // 그만두어야 한다.
    const bool isFirstBuild = built_ && (editor.neverBuilt || editor.unusable);
    if (!editor.building && !isFirstBuild) {
        return;
    }

    for (usize agent = 0; agent < editor.agents.Size(); ++agent) {
        DropUneditedTiles(dynamic_->pending[agent], editor.agents[agent]);
    }

    editor.DropBuild();
    editor.cancelled = true;
    if (isFirstBuild) {
        // 요청하기 전으로 돌아가 편집을 따라가지 않는다.
        StopFollowingChanges();
        fullRebuildRequested_ = false;
        built_ = false;
    }

    Log::Info(navigation::LogNavigation, "The requested navmesh build was cancelled");
}

void NavigationWorldSubsystem::SetAutoUpdate(bool enabled) noexcept {
    if (editor_) {
        editor_->autoUpdate = enabled;
    }
}

void NavigationWorldSubsystem::SetBuildPaused(bool paused) noexcept {
    if (editor_) {
        editor_->paused = paused;
    }
}

bool NavigationWorldSubsystem::FinishBuild(uint32 milliseconds) noexcept {
    if (!editor_ || world_ == nullptr) {
        return true;
    }

    const uint64 started = platform::MonotonicNanoseconds();
    const uint64 budget = uint64{milliseconds} * 1'000'000u;
    const bool unlimited = milliseconds == NumericLimits<uint32>::Max();
    // 비동기 경로 작업이 navmesh를 읽고 있으면 멈춘다. 남은 요청은 다음 Tick이 다시 넘긴다.
    StopAsyncQueries();
    ApplyMapSettings();
    if (!HasNavigation()) {
        return true;
    }

    NavEditorState& editor = *editor_;
    if (!built_ && !editor.buildRequested) {
        return !editor.neverBuilt && !editor.unusable;
    }

    editor.finishing = true;
    bool done = false;
    uint64 progress = 0;
    for (int stalled = 0; stalled < FinishStallLimit;) {
        // 경계를 옮긴 뒤의 기다림을 건너뛴다.
        dynamic_->boundsRebuildRemaining = 0.0;
        UpdateEditorNavMeshes(0.0);
        done = !editor.opening && !editor.buildRequested && !HasUnbuiltChanges();
        const bool expired = !unlimited && platform::MonotonicNanoseconds() - started >= budget;
        if (done || expired || editor.opening || !CanSubmitTiles()) {
            break;
        }

        // 낸 작업이 있어도 나아간 것으로 보지 않는다. 메모리가 모자란 작업은 되풀이해 낸다.
        const uint64 now = tileRebuildCount_ + buildCount_;
        stalled = now == progress ? stalled + 1 : 0;
        progress = now;
        WaitForTileJobs();
    }

    editor.finishing = false;
    return done;
}

bool NavigationWorldSubsystem::WantsEditorFrame() const noexcept {
    if (!editor_ || world_ == nullptr) {
        return false;
    }

    const NavEditorState& editor = *editor_;
    if (editor.paused) {
        return RunningTileJobCount() != 0;
    }

    if (editor.redraw || waitingForSettings_ || PendingPathRequestCount() != 0) {
        return true;
    }

    if (!HasNavigation()) {
        return false;
    }

    if (editor.opening || editor.buildRequested || RunningTileJobCount() != 0) {
        return true;
    }

    for (const NavEditorAgentBuild& agent : editor.agents) {
        if (!agent.refresh.IsEmpty()) {
            return true;
        }
    }

    return built_ && editor.autoUpdate && HasUnbuiltChanges();
}

void NavigationWorldSubsystem::TickEditorNavMeshes(const TickContext& context) noexcept {
    editor_->redraw = false;
    if (!HasNavigation()) {
        return;
    }

    dynamic_->worldTime += context.deltaSeconds;
    dynamic_->displayTime += context.unscaledDeltaSeconds;
    UpdateEditorNavMeshes(context.unscaledDeltaSeconds);
}

void NavigationWorldSubsystem::UpdateEditorNavMeshes(double seconds) noexcept {
    NavEditorState& editor = *editor_;
    navigation::NavDynamicState& state = *dynamic_;
    if (!built_) {
        // 낡거나 쓸 수 없는 저장본은 요청할 때만 짓는다.
        if (!editor.buildRequested) {
            return;
        }

        PollWaitingGeometry();
    } else if (!UpdateOpening()) {
        return;
    }

    if (state.boundsRebuildScheduled) {
        state.boundsRebuildRemaining -= seconds;
        if (state.boundsRebuildRemaining <= 0.0) {
            state.boundsRebuildScheduled = false;
            fullRebuildRequested_ = true;
        }
    }

    const bool allowed = !editor.paused && (editor.autoUpdate || editor.buildRequested);
    if (editor.startRequested && allowed) {
        QueueEditedTiles();
    }

    const bool started =
        (fullRebuildRequested_ || editor.startRequested) && allowed && StartFullBuild();
    if (fullRebuildRequested_ && !started) {
        // 모든 좌표를 다시 짓기로 했으므로 좌표마다 적어 둘 것이 없다. 시작할 수 있을 때까지 표시만
        // 둔다.
        editor.DropBuild();
        for (usize agent = 0; agent < editor.agents.Size(); ++agent) {
            state.pending[agent].Clear();
            editor.agents[agent].refresh.Clear();
        }

        state.dirtyAreas.Clear();
        HarvestTileJobs();
        return;
    }

    if (!built_ || !state.index.IsActive()) {
        return;
    }

    ProjectPendingLinks();
    if (fullRebuildRequested_) {
        return;
    }

    ProcessPendingRelevant();
    if (fullRebuildRequested_) {
        return;
    }

    if (!ProcessPendingInstances(false) || fullRebuildRequested_) {
        return;
    }

    UpdateInvokers();
    if (fullRebuildRequested_) {
        return;
    }

    SwapSideNavMeshes();
    UpdateEditorTiles();
    SwapSideNavMeshes();
    if (!fullRebuildRequested_) {
        FinishFullBuildIfDone();
    }

    state.index.Maintain();
}

void NavigationWorldSubsystem::QueueEditedTiles() noexcept {
    if (!built_ || !dynamic_->index.IsActive() || fullRebuildRequested_) {
        return;
    }

    ProjectPendingLinks();
    ProcessPendingRelevant();
    if (!ProcessPendingInstances(false) || fullRebuildRequested_) {
        return;
    }

    SwapSideNavMeshes();
    QueueDirtyTiles();
    SwapSideNavMeshes();
}

void NavigationWorldSubsystem::UpdateEditorTiles() noexcept {
    navigation::NavDynamicState& state = *dynamic_;
    HarvestTileJobs();
    if (fullRebuildRequested_) {
        return;
    }

    QueueDirtyTiles();
    if (fullRebuildRequested_) {
        return;
    }

    if (CanSubmitTiles()) {
        SortPendingTiles();
        WorkerScheduler* scheduler = world_->GcScheduler();
        if (scheduler == nullptr || SubmitTileJobs(*scheduler)) {
            RebuildPendingTiles();
        }
    }

    // 지을 수 없어 버린 좌표는 commit을 거치지 않는다.
    for (usize agent = 0; agent < editor_->agents.Size(); ++agent) {
        NavEditorAgentBuild& build = editor_->agents[agent];
        const navigation::NavPendingTiles& pending = state.pending[agent];
        const auto settled = [&](uint64 key) noexcept {
            return !pending.queued.Contains(key) && !pending.building.Contains(key);
        };
        (void)build.tiles.EraseIf([&](uint64 key, bool) noexcept { return settled(key); });
        (void)build.refresh.EraseIf(settled);
    }
}

bool NavigationWorldSubsystem::StartFullBuild() noexcept {
    bool ready = true;
    if (Result<void> queued = QueueFullBuild(ready); !queued) {
        if (!buildRetrying_) {
            Log::Warning(navigation::LogNavigation,
                         "The navmesh build could not be started ({Error}); retrying on the next "
                         "frame",
                         ErrorCodeName(queued.Error()));
        }

        buildRetrying_ = true;
        fullRebuildRequested_ = true;
        return false;
    }

    if (!ready) {
        return false;
    }

    if (buildRetrying_) {
        Log::Info(navigation::LogNavigation, "The navmesh build was started after a failure");
    }

    NavEditorState& editor = *editor_;
    editor.building = true;
    editor.startRequested = false;
    editor.openedOff = false;
    editor.staleSettings = editor.staleSettings || mapRebuildPending_;
    built_ = true;
    geometryBuilt_ = true;
    startPending_ = false;
    fullRebuildRequested_ = false;
    mapRebuildPending_ = false;
    buildRetrying_ = false;
    return true;
}

Result<void> NavigationWorldSubsystem::QueueFullBuild(bool& ready) noexcept {
    ready = false;
    if (IsWaitingForGeometry()) {
        return Result<void>::Success();
    }

    NavEditorState& editor = *editor_;
    navigation::NavDynamicState& state = *dynamic_;
    Array<ObjectHandle> components(NavigationAllocator());
    if (Result<void> listed = CollectNavComponentHandles(*world_, components); !listed) {
        return listed;
    }

    // 처음 짓는 World는 아직 통지를 받지 않아 무엇을 기다리는지 모른다.
    if (NoteWaitingComponents(components.View())) {
        return Result<void>::Success();
    }

    ready = true;
    Array<Box<double>> bounds(NavigationAllocator());
    if (Result<void> collected = CollectNavBounds(*world_, bounds); !collected) {
        return collected;
    }

    // 처음부터 지을 때의 원점, 높이, tile 자리다. 형상 없이 지으므로 tile은 없다.
    const NavGeometry nothing;
    Array<NavMesh> fresh(NavigationAllocator());
    if (!fresh.TryReserve(agents_.Size())) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    bool incomplete = false;
    for (usize agent = 0; agent < agents_.Size(); ++agent) {
        (void)fresh.TryPushBack(NavMesh());
        if (bounds.IsEmpty() || !IsAgentEnabled(agent)) {
            continue;
        }

        Result<NavMesh> made = NavMeshBuilder::Build(
            nothing, bounds.View(), agents_[agent].agent, agents_[agent].generation, areas_,
            world_->GcScheduler(), static_cast<uint32>(agent), StoresSurfaces());
        if (made) {
            fresh[agent] = Move(made.Value());
            continue;
        }

        if (made.Error() == ErrorCode::OutOfMemory) {
            return Result<void>::Failure(made.Error());
        }

        incomplete = true;
        Log::Warning(navigation::LogNavigation,
                     "Navmesh of supported agent {Index} was not built: {Error}; keeping the "
                     "previous navmesh ({Kept})",
                     agent, ErrorCodeName(made.Error()),
                     navMeshes_[agent].IsValid() ? StringView("valid") : StringView("none"));
    }

    // 전체 빌드는 수집 Warning을 다시 알린다.
    collectWarnings_.Clear();
    if (Result<void> linked = RefreshLinkTable(components.View()); !linked) {
        return linked;
    }

    // 도는 짓기의 좌표는 새 짓기가 다시 넣는다. 편집이 바꾼 좌표는 새 짓기를 취소해도 남아야 하고,
    // 그 가운데 짓는 중인 것은 옛 형상을 담고 있어 다시 대기에 넣는다.
    for (usize agent = 0; agent < agents_.Size(); ++agent) {
        navigation::NavPendingTiles& pending = state.pending[agent];
        NavEditorAgentBuild& build = editor.agents[agent];
        DropUneditedTiles(pending, build);
        for (const UniquePtr<navigation::NavTileJob>& job : state.jobs) {
            const uint64 key = navigation::PendingTileKey(job->coord);
            const bool* edited = build.tiles.Find(key);
            if (job->agent == agent && !build.atSide && (edited == nullptr || *edited) &&
                !pending.Enqueue(job->coord)) {
                return Result<void>::Failure(ErrorCode::OutOfMemory);
            }
        }
    }

    editor.DropBuild();
    editor.Forget();
    if (Result<void> filled = FillEditorIndex(); !filled) {
        state.index.Deactivate();
        return filled;
    }

    editor.linksMissing = false;
    ClearTileContexts();
    Array<NavTileCoord> coords(NavigationAllocator());
    for (usize agent = 0; agent < agents_.Size(); ++agent) {
        navigation::NavPendingTiles& pending = state.pending[agent];
        NavEditorAgentBuild& build = editor.agents[agent];
        build.refresh.Clear();
        if (bounds.IsEmpty() || !IsAgentEnabled(agent)) {
            navMeshes_[agent] = NavMesh();
            pending.Clear();
            continue;
        }

        coords.Clear();
        const bool failed = !fresh[agent].IsValid();
        bool atSide = !failed && !HasSameLayout(navMeshes_[agent], fresh[agent]);
        if (!failed && !atSide) {
            Result<void> changed = NavMeshBuilder::UpdateBounds(navMeshes_[agent], bounds.View());
            if (!changed && changed.Error() == ErrorCode::OutOfMemory) {
                return changed;
            }

            atSide = !changed;
        }

        if (atSide) {
            pending.Clear();
            build.side = Move(fresh[agent]);
            build.atSide = true;
        } else if (navMeshes_[agent].IsValid()) {
            // 앞서 낸 작업은 옛 형상을 담고 있다. 끝나면 버리고 다시 짓는다.
            for (UniquePtr<navigation::NavTileJob>& job : state.jobs) {
                job->stale = job->stale || job->agent == agent;
            }

            // 줄어든 경계 밖의 tile도 짓는다(빈 tile로 지워진다). 앞에 그만둔 짓기가 남긴 것도
            // 있다.
            if (!AppendExistingTiles(navMeshes_[agent], coords)) {
                return Result<void>::Failure(ErrorCode::OutOfMemory);
            }
        } else {
            pending.Clear();
            continue;
        }

        Result<void> listed = NavMeshBuilder::AppendBoundsTiles(
            build.atSide ? build.side : navMeshes_[agent], coords);
        if (!listed) {
            return listed;
        }

        if (!EnqueueFullBuild(pending, coords.View(), build.tiles)) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }
    }

    editor.incomplete = incomplete;
    return Result<void>::Success();
}

void NavigationWorldSubsystem::FinishFullBuildIfDone() noexcept {
    NavEditorState& editor = *editor_;
    if (!editor.building) {
        return;
    }

    for (const NavEditorAgentBuild& build : editor.agents) {
        if (!build.tiles.IsEmpty()) {
            return;
        }
    }

    for (usize agent = 0; agent < editor.agents.Size(); ++agent) {
        NavEditorAgentBuild& build = editor.agents[agent];
        if (build.atSide) {
            navMeshes_[agent] = Move(build.side);
            build.side = NavMesh();
            build.atSide = false;
        }

        // 짓는 동안 바뀐 smart link를 맞춘다.
        if (navMeshes_[agent].IsValid()) {
            PaintCustomLinks(agent, {}, true);
        }
    }

    ++buildCount_;
    editor.building = false;
    editor.buildRequested = false;
    editor.redraw = true;
    editor.failed = editor.incomplete;
    if (!editor.incomplete) {
        editor.neverBuilt = false;
        editor.unusable = false;
        editor.storedOutdated = false;
        editor.cancelled = false;
        editor.staleSettings = false;
    }
}

void NavigationWorldSubsystem::SwapSideNavMeshes() noexcept {
    for (usize agent = 0; agent < editor_->agents.Size(); ++agent) {
        NavEditorAgentBuild& build = editor_->agents[agent];
        if (build.atSide) {
            NavMesh current = Move(navMeshes_[agent]);
            navMeshes_[agent] = Move(build.side);
            build.side = Move(current);
        }
    }
}

void NavigationWorldSubsystem::NoteEditedTile(usize agent, uint64 key) noexcept {
    NavEditorAgentBuild& build = editor_->agents[agent];
    (void)build.refresh.Erase(key);
    if (bool* edited = build.tiles.Find(key)) {
        *edited = true;
    }
}

bool NavigationWorldSubsystem::NoteBuiltTiles(usize agent, Span<const NavTileData> tiles) noexcept {
    NavEditorAgentBuild& build = editor_->agents[agent];
    for (const NavTileData& tile : tiles) {
        const uint64 key = navigation::PendingTileKey(tile.Coord());
        (void)build.tiles.Erase(key);
        (void)build.refresh.Erase(key);
    }

    editor_->redraw = editor_->redraw || !build.atSide;
    return build.atSide;
}

bool NavigationWorldSubsystem::CanSubmitTiles() const noexcept {
    const NavEditorState& editor = *editor_;
    if (editor.paused) {
        return false;
    }

    if (editor.autoUpdate || editor.buildRequested) {
        return true;
    }

    for (const NavEditorAgentBuild& agent : editor.agents) {
        if (!agent.refresh.IsEmpty()) {
            return true;
        }
    }

    return false;
}

usize NavigationWorldSubsystem::UnbuiltTileCount() const noexcept {
    usize refreshing = 0;
    for (const NavEditorAgentBuild& agent : editor_->agents) {
        refreshing += agent.refresh.Count();
    }

    // 저장본에 들지 않은 Actor의 자리는 대기나 작업 가운데 한 곳에만 있다.
    const usize count = PendingTileCount() + RunningTileJobCount();
    return count > refreshing ? count - refreshing : 0;
}

bool NavigationWorldSubsystem::HasUnbuiltChanges() const noexcept {
    const navigation::NavDynamicState& state = *dynamic_;
    if (fullRebuildRequested_ || mapRebuildPending_ || waitingForSettings_ || state.boundsChanged ||
        state.boundsRebuildScheduled || !state.dirtyAreas.IsEmpty() || !links_->pending.IsEmpty() ||
        !editor_->rekeyedLinks.IsEmpty() || editor_->building || UnbuiltTileCount() != 0) {
        return true;
    }

    for (auto [handle, origin] : state.relevantPending) {
        (void)handle;
        if (!origin.quiet) {
            return true;
        }
    }

    for (auto [handle, pending] : state.instancePending) {
        (void)handle;
        if (!pending.origin.quiet) {
            return true;
        }
    }

    return false;
}

bool NavigationWorldSubsystem::LacksSurfaces() const noexcept {
    if (!StoresSurfaces()) {
        return false;
    }

    for (usize agent = 0; agent < navMeshes_.Size(); ++agent) {
        if (IsAgentEnabled(agent) && navMeshes_[agent].IsValid() &&
            !NavMeshBuilder::KeepsSurfaces(navMeshes_[agent])) {
            return true;
        }
    }

    return false;
}

NavigationBuildStatus NavigationWorldSubsystem::BuildStatus() const noexcept {
    NavigationBuildStatus status;
    if (!editor_ || !HasNavigation()) {
        return status;
    }

    status.neverBuilt = editor_->neverBuilt;
    status.unusable = editor_->unusable;
    status.storedOutdated = editor_->storedOutdated || editor_->staleSettings || LacksSurfaces();
    status.cancelled = editor_->cancelled;
    status.building = editor_->buildRequested;
    status.incomplete = editor_->failed;
    if (built_) {
        status.remainingTiles = static_cast<uint32>(UnbuiltTileCount());
        status.pending = HasUnbuiltChanges();
        status.waitingForGeometry = IsWaitingForGeometry();
    }

    return status;
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA

// 편집 World가 저장한 navmesh로 열리는 코드다(Docs/Design/Navigation 15.4절). 저장본을 되살리고,
// 메시가 늦게 오는 동안(여는 창) 멀쩡한 tile을 다시 짓지 않게 한다.
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Navigation/NavigationWorldSubsystem.h>

#include "NavBuildLimits.h"
#include "NavDynamicState.h"
#include "NavEditorState.h"
#include "NavElementValues.h"
#include "NavLayeredExport.h"
#include "NavLevelDataAccess.h"
#include "NavLinkTable.h"
#include "NavMeshState.h"
#include "NavigationLog.h"

#include <Core/Algorithms.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Navigation/NavGeometryExport.h>
#include <Navigation/NavLevelData.h>
#include <Navigation/NavMeshBuilder.h>
#include <Navigation/NavRelevantComponent.generated.h>
#include <Navigation/NavRelevantComponent.h>
#include <Navigation/NavSettingsFingerprint.h>
#include <Navigation/NavigationAllocator.h>
#include <World/Component.generated.h>
#include <World/Component.h>
#include <World/Primitives/PrimitiveComponent.generated.h>
#include <World/Primitives/PrimitiveComponent.h>
#include <World/World.h>

namespace rocks {

using navigation::LevelAssetOf;
using navigation::NavEditorState;
using navigation::NavWaitingGeometry;

namespace {

using NavKind = navigation::NavElementKind;

bool BoxBefore(const Box<double>& a, const Box<double>& b) noexcept {
    const double left[6] = {a.min.x, a.min.y, a.min.z, a.max.x, a.max.y, a.max.z};
    const double right[6] = {b.min.x, b.min.y, b.min.z, b.max.x, b.max.y, b.max.z};
    for (int i = 0; i < 6; ++i) {
        if (left[i] != right[i]) {
            return left[i] < right[i];
        }
    }

    return false;
}

// 저장한 상자처럼 순서를 정하고 같은 상자는 하나만 남긴다(NavLevelDataWriter의 규칙).
void SortBoxes(Array<Box<double>>& boxes) noexcept {
    algo::Sort(boxes.View(), &BoxBefore);
    usize distinct = 0;
    for (usize i = 0; i < boxes.Size(); ++i) {
        if (distinct == 0 || BoxBefore(boxes[distinct - 1], boxes[i])) {
            boxes[distinct++] = boxes[i];
        }
    }

    (void)boxes.TryResize(distinct);
}

// 둘 다 SortBoxes의 꼴이다.
bool SameBoxes(Span<const Box<double>> a, Span<const Box<double>> b) noexcept {
    if (a.Size() != b.Size()) {
        return false;
    }

    for (usize i = 0; i < a.Size(); ++i) {
        if (BoxBefore(a[i], b[i]) || BoxBefore(b[i], a[i])) {
            return false;
        }
    }

    return true;
}

// navmesh에 형상을 내는 종류인지다. 충돌이 없는 컴포넌트의 메시는 기다리지 않는다.
bool GivesGeometry(NavKind kind) noexcept {
    return kind == NavKind::Geometry || kind == NavKind::Obstacle;
}

bool IsGeometryPending(World& world, ObjectHandle component) noexcept {
    bool pending = false;
    (void)world.With<PrimitiveComponent>(component,
                                         [&](const PrimitiveComponent& primitive) noexcept {
                                             pending = primitive.IsNavigationGeometryPending();
                                         });
    return pending;
}

// data에서 agent 하나의 navmesh를 만든다. tile 자리는 Build처럼 경계의 칸 수로 잡아, 경계를 조금
// 넓혀도 전체를 다시 짓지 않게 한다.
Result<NavMesh> RestoreNavMesh(const NavLevelAgent& data, const NavAgentConfig& config,
                               const NavAreaTable& areas, usize agent) noexcept {
    Result<NavMesh> made = NavMeshBuilder::CreateForLevelData(
        data, config.agent, config.generation, areas, 1u, static_cast<uint32>(agent));
    if (!made) {
        return made;
    }

    NavMesh& navMesh = made.Value();
    Array<NavTileCoord> coords(NavigationAllocator());
    if (Result<void> listed = NavMeshBuilder::AppendBoundsTiles(navMesh, coords); !listed) {
        return Result<NavMesh>::Failure(listed.Error());
    }

    const uint64 cells = math::Max<uint64>(coords.Size(), data.tiles.Size());
    const uint64 pool = math::Clamp<uint64>(cells * navigation::NavTilePoolHeadroom, uint64{1},
                                            navigation::NavMaxTiles);
    if (Result<void> sized = NavMeshBuilder::ResizeTilePool(navMesh, static_cast<uint32>(pool));
        !sized) {
        return Result<NavMesh>::Failure(sized.Error());
    }

    Array<NavTileData> tiles(NavigationAllocator());
    if (!tiles.TryReserve(data.tiles.Size())) {
        return Result<NavMesh>::Failure(ErrorCode::OutOfMemory);
    }

    for (usize i = 0; i < data.tiles.Size(); ++i) {
        Result<NavTileData> tile = NavMeshBuilder::LevelTile(navMesh, data, i);
        if (!tile) {
            return Result<NavMesh>::Failure(tile.Error());
        }

        (void)tiles.TryPushBack(Move(tile.Value()));
    }

    if (Result<void> committed = NavMeshBuilder::CommitTiles(navMesh, tiles.View()); !committed) {
        return Result<NavMesh>::Failure(committed.Error());
    }

    return made;
}

} // namespace

void NavigationWorldSubsystem::OpenStoredNavigation(ObjectHandle level) noexcept {
    NavEditorState& editor = *editor_;
    const LevelNavigationData stored = Move(editor.stored);
    editor.storedLevel = ObjectHandle{};
    if (built_) {
        editor.rekeyedLinks.Clear();
        return;
    }

    ApplyMapSettings();
    if (!HasNavigation()) {
        editor.openedOff = true;
        return;
    }

    if (stored.IsEmpty()) {
        OpenWithoutStoredData();
        return;
    }

    const AssetId asset = LevelAssetOf(*world_, level);
    Result<NavLevelData> opened = NavLevelData::Open(stored.Bytes());
    if (!opened) {
        Log::Warning(navigation::LogNavigation,
                     "Navigation data of level {Level} could not be opened ({Error}); build the "
                     "navigation of the level again",
                     asset, ErrorCodeName(opened.Error()));
        editor.unusable = true;
        return;
    }

    const NavLevelData& data = opened.Value();
    if (data.Kind() != NavLevelDataKind::Whole) {
        Log::Warning(navigation::LogNavigation,
                     "Navigation data of level {Level} was cut for streaming cells and cannot be "
                     "edited; build the navigation of the level again",
                     asset);
        editor.unusable = true;
        return;
    }

    // 경계 volume이 없던 레벨이다.
    if (navigation::HasNoArea(data.Agents())) {
        OpenWithoutStoredData();
        return;
    }

    Array<Box<double>> levelBoxes(NavigationAllocator());
    Array<Box<double>> worldBoxes(NavigationAllocator());
    Result<void> collected = CollectLevelNavBounds(*world_, level, levelBoxes);
    if (collected) {
        collected = CollectNavBounds(*world_, worldBoxes);
    }

    if (!collected) {
        Log::Warning(navigation::LogNavigation,
                     "Navigation bounds of level {Level} could not be read ({Error}); build the "
                     "navigation of the level again",
                     asset, ErrorCodeName(collected.Error()));
        editor.unusable = true;
        return;
    }

    if (!RestoreNavMeshes(level, data)) {
        editor.unusable = true;
        return;
    }

    SortBoxes(levelBoxes);
    SortBoxes(worldBoxes);
    bool sameLevel = true;
    bool sameWorld = true;
    for (const NavLevelAgent& agent : data.Agents()) {
        sameLevel = sameLevel && SameBoxes(agent.boxes.View(), levelBoxes.View());
        sameWorld = sameWorld && SameBoxes(agent.boxes.View(), worldBoxes.View());
    }

    if (!sameLevel) {
        Log::Warning(navigation::LogNavigation,
                     "Navigation data of level {Level} was built for other navigation bounds; "
                     "build the navigation of the level again",
                     asset);
    }

    editor.storedOutdated = stored.IsOutdated() || !sameLevel;
    StartFollowingEdits();
    // 옆에 올라온 레벨의 경계나 밖에서 고친 경계는 평소의 바뀜으로 다룬다.
    dynamic_->boundsChanged = dynamic_->boundsChanged || !sameWorld;
}

void NavigationWorldSubsystem::OpenWithoutStoredData() noexcept {
    NavEditorState& editor = *editor_;
    editor.openedOff = false;
    Array<Box<double>> bounds(NavigationAllocator());
    // 읽지 못하면 있는 것으로 본다.
    if (!CollectNavBounds(*world_, bounds) || !bounds.IsEmpty()) {
        editor.neverBuilt = true;
        editor.rekeyedLinks.Clear();
        return;
    }

    StartFollowingEdits();
}

bool NavigationWorldSubsystem::RestoreNavMeshes(ObjectHandle level,
                                                const NavLevelData& data) noexcept {
    const AssetId asset = LevelAssetOf(*world_, level);
    Array<usize> matched(NavigationAllocator());
    if (!MatchLevelAgents(level, data.Agents(), matched)) {
        return false;
    }

    Array<NavMesh> restored(NavigationAllocator());
    if (!restored.TryReserve(agents_.Size())) {
        Log::Warning(navigation::LogNavigation,
                     "Navigation data of level {Level} could not be restored (OutOfMemory)", asset);
        return false;
    }

    usize tiles = 0;
    for (usize agent = 0; agent < agents_.Size(); ++agent) {
        (void)restored.TryPushBack(NavMesh());
        if (!IsAgentEnabled(agent)) {
            continue;
        }

        // 하나라도 모자라면 저장할 때 그 agent의 자리가 비므로 모두 되살리지 않는다.
        usize at = 0;
        while (at < matched.Size() && matched[at] != agent) {
            ++at;
        }

        if (at == matched.Size()) {
            Log::Warning(navigation::LogNavigation,
                         "Navigation data of level {Level} has no agent {Agent}; build the "
                         "navigation of the level again",
                         asset, agent);
            return false;
        }

        const NavAgentConfig& config = agents_[agent];
        const NavLevelAgent& stored = data.Agents()[at];
        Result<ContentHash> fingerprint =
            NavBuildFingerprint(config.agent, config.generation, areas_, world_->Objects().Names());
        if (!fingerprint) {
            Log::Warning(navigation::LogNavigation,
                         "Navigation settings fingerprint of agent {Agent} could not be computed "
                         "({Error}); the navigation data of level {Level} is not used",
                         agent, ErrorCodeName(fingerprint.Error()), asset);
            return false;
        }

        if (!(fingerprint.Value() == stored.fingerprint)) {
            Log::Warning(navigation::LogNavigation,
                         "Navigation data of level {Level} (agent {Agent}) was built with "
                         "different navigation settings; build the navigation of the level again",
                         asset, agent);
            return false;
        }

        Result<NavMesh> made = RestoreNavMesh(stored, config, areas_, agent);
        if (!made) {
            Log::Warning(navigation::LogNavigation,
                         "Navmesh of agent {Agent} could not be restored from the navigation data "
                         "of level {Level} ({Error}); build the navigation of the level again",
                         agent, asset, ErrorCodeName(made.Error()));
            return false;
        }

        tiles += stored.tiles.Size();
        restored[agent] = Move(made.Value());
    }

    for (usize agent = 0; agent < agents_.Size(); ++agent) {
        navMeshes_[agent] = Move(restored[agent]);
    }

    Log::Info(navigation::LogNavigation,
              "Navigation of level {Level} was restored from its stored data ({Tiles} tiles)",
              asset, static_cast<uint64>(tiles));
    return true;
}

void NavigationWorldSubsystem::StartFollowingEdits() noexcept {
    built_ = true;
    editor_->opening = true;
    if (Result<void> filled = FillEditorIndex(); !filled) {
        dynamic_->index.Deactivate();
        RequestFullRebuild("opened level", filled.Error());
    }
}

Result<void> NavigationWorldSubsystem::FillEditorIndex() noexcept {
    navigation::NavDynamicState& state = *dynamic_;
    NavEditorState& editor = *editor_;
    World& world = *world_;
    Array<ObjectHandle> components(NavigationAllocator());
    if (Result<void> listed = CollectNavComponentHandles(world, components); !listed) {
        return listed;
    }

    // 편입 전의 바뀜은 저장본과 색인이 담는다.
    state.dirtyAreas.Clear();
    state.relevantPending.Clear();
    state.instancePending.Clear();
    state.boundsChanged = false;
    state.boundsRebuildScheduled = false;
    links_->pending.Clear();
    editor.waiting.Clear();
    editor.adoptedWaiting = 0;
    state.index.Deactivate();
    if (Result<void> activated = state.index.Activate(); !activated) {
        return activated;
    }

    for (const ObjectHandle component : components) {
        Result<void> placed = Result<void>::Success();
        (void)world.With<PrimitiveComponent>(
            component, [&](PrimitiveComponent& primitive) noexcept {
                if (!primitive.IsRegistered()) {
                    return;
                }

                const NavKind kind = navigation::ClassifyElement(primitive);
                primitive.SetNavigationTrackTag(navigation::TrackTagOf(runtimeGeneration_, kind));
                // link는 바닥이 다 온 뒤에 투영한다(CloseOpening).
                if (kind == NavKind::None || kind == NavKind::Link) {
                    return;
                }

                if (GivesGeometry(kind) && primitive.IsNavigationGeometryPending()) {
                    auto added = editor.waiting.Insert(
                        component, NavWaitingGeometry{primitive.GetOwner(), true, false});
                    if (!added) {
                        placed = Result<void>::Failure(added.Error());
                        return;
                    }

                    ++editor.adoptedWaiting;
                    return;
                }

                Result<navigation::NavIndexedElement> collected =
                    navigation::CollectElement(world, areas_, primitive, kind, collectWarnings_);
                if (!collected) {
                    placed = Result<void>::Failure(collected.Error());
                } else if (!primitive.HasNavigationInstances() || collected.Value().instanced) {
                    placed = navigation::PlaceElement(state.index, component, collected.Value());
                }
            });
        (void)world.With<NavRelevantComponent>(
            component, [&](NavRelevantComponent& relevant) noexcept {
                if (!relevant.IsRegistered() || !relevant.navigationRegistered_) {
                    return;
                }

                Result<navigation::NavIndexedElement> collected =
                    navigation::CollectRelevantElement(world, areas_, component, collectWarnings_);
                if (!collected) {
                    placed = Result<void>::Failure(collected.Error());
                } else if (collected.Value().kind != NavKind::None) {
                    placed = navigation::PlaceElement(state.index, component, collected.Value());
                }
            });
        if (!placed) {
            return placed;
        }
    }

    SyncRelevantSubscriptions();
    return Result<void>::Success();
}

bool NavigationWorldSubsystem::UpdateOpening() noexcept {
    NavEditorState& editor = *editor_;
    PollWaitingGeometry();
    if (!editor.opening) {
        return true;
    }

    // 막 온 형상을 바로 색인에 넣는다. 그래야 다음에 그것을 옮길 때 앞자리를 안다. 색인을 채우지
    // 못했으면 전체 짓기를 기다린다.
    if (dynamic_->index.IsActive() && !fullRebuildRequested_) {
        ProcessPendingRelevant();
        (void)ProcessPendingInstances(false);
    }

    if (editor.adoptedWaiting != 0) {
        return false;
    }

    editor.opening = false;
    if (dynamic_->index.IsActive() && !fullRebuildRequested_) {
        CloseOpening();
    }

    return true;
}

void NavigationWorldSubsystem::PollWaitingGeometry() noexcept {
    NavEditorState& editor = *editor_;
    if (editor.waiting.IsEmpty()) {
        return;
    }

    Array<ObjectHandle> settled(NavigationAllocator());
    for (auto [handle, entry] : editor.waiting) {
        // 자리가 모자라면 다음 갱신이 나머지를 뺀다.
        if ((entry.arrived || !IsGeometryPending(*world_, handle)) &&
            !settled.TryPushBack(handle)) {
            break;
        }
    }

    for (const ObjectHandle handle : settled) {
        NavWaitingGeometry& entry = *editor.waiting.Find(handle);
        // 온 뒤에 다른 형상을 다시 기다린다. 앞 형상을 뺀 것은 평소의 바뀜으로 지나갔다.
        if (entry.arrived && IsGeometryPending(*world_, handle)) {
            entry.adopted = false;
            entry.arrived = false;
            continue;
        }

        // 읽지 못한 메시다. 저장한 tile을 그대로 둔다.
        if (entry.adopted && !entry.arrived) {
            --editor.adoptedWaiting;
        }

        (void)editor.waiting.Erase(handle);
    }
}

void NavigationWorldSubsystem::CloseOpening() noexcept {
    NavEditorState& editor = *editor_;
    auto close = [&]() noexcept -> Result<void> {
        // 창 안에서 생긴 link와 id가 바뀐 link는 저장한 tile에 없다.
        Array<ObjectHandle> changed(NavigationAllocator());
        if (!changed.TryAppend(editor.rekeyedLinks.View())) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        for (const navigation::NavPendingLink& pending : links_->pending) {
            if (!changed.TryPushBack(pending.component)) {
                return Result<void>::Failure(ErrorCode::OutOfMemory);
            }
        }

        Array<ObjectHandle> components(NavigationAllocator());
        if (Result<void> listed = CollectNavComponentHandles(*world_, components); !listed) {
            return listed;
        }

        if (Result<void> linked = RefreshLinkTable(components.View()); !linked) {
            return linked;
        }

        for (const ObjectHandle link : changed) {
            if (const navigation::NavLinkEntry* entry = navigation::FindLinkEntry(*links_, link)) {
                PushLinkDirty(entry->bounds, link, navigation::NavNoticeOrigin{});
            }
        }

        customLinksDirty_ = true;
        PaintDirtyCustomLinks();
        return RefreshExcludedTiles();
    };
    if (Result<void> closed = close(); !closed) {
        RequestFullRebuild("opened level", closed.Error());
    }

    editor.rekeyedLinks.Clear();
    editor.refreshActors.Clear();
}

Result<void> NavigationWorldSubsystem::RefreshExcludedTiles() noexcept {
    const Span<const ObjectHandle> actors = editor_->refreshActors.View();
    if (actors.IsEmpty()) {
        return Result<void>::Success();
    }

    // 저장이 그 Actor를 빼고 다시 지은 자리와 같은 자리다.
    navigation::NavExcludedElements excluded;
    if (Result<void> found =
            navigation::FindExcludedElements(*world_, dynamic_->index, *links_, actors, excluded);
        !found) {
        return found;
    }

    if (Result<void> projected = navigation::ProjectKeptLinks(*world_, areas_, LinkBoundsHeight(),
                                                              *links_, actors, excluded);
        !projected) {
        return projected;
    }

    Array<NavTileCoord> coords(NavigationAllocator());
    for (usize agent = 0; agent < navMeshes_.Size(); ++agent) {
        const NavMesh::State* state = NavMeshInternal::StateOf(navMeshes_[agent]);
        if (state == nullptr) {
            continue;
        }

        coords.Clear();
        if (Result<void> listed = navigation::ListExcludedTiles(
                navMeshes_[agent], state->bounds.View(), excluded, coords);
            !listed) {
            return listed;
        }

        for (const NavTileCoord coord : coords) {
            QueueRestoredTile(agent, coord);
        }
    }

    return Result<void>::Success();
}

bool NavigationWorldSubsystem::NoteEditorChange(PrimitiveComponent& primitive,
                                                NavElementChange change) noexcept {
    const ObjectHandle handle = primitive.Handle();
    if (NoteWaitingChange(primitive, change)) {
        return true;
    }

    // 조용히 온 인스턴스 표면이 아직 색인에 없다. 이 바뀜만으로는 앞자리를 모른다.
    if (const navigation::NavPendingInstances* queued = dynamic_->instancePending.Find(handle);
        queued != nullptr && queued->origin.quiet) {
        RequestAllTiles();
    }

    // 관여를 끈 link는 이제 link로 나뉘지 않는다. 색인을 채울 때 붙인 표지로 안다.
    const bool link = primitive.NavigationTrackTag() == static_cast<uint8>(NavKind::Link) ||
                      navigation::ClassifyElement(primitive) == NavKind::Link;
    if (!editor_->opening || change == NavElementChange::Registered || !link) {
        return false;
    }

    // 여는 동안에는 link 표가 비어 있다. 창 안에서 생긴 link만 투영 대기에 있다.
    for (const navigation::NavPendingLink& pending : links_->pending) {
        if (pending.component == handle) {
            return false;
        }
    }

    RequestAllTiles();
    return false;
}

bool NavigationWorldSubsystem::NoteWaitingChange(PrimitiveComponent& primitive,
                                                 NavElementChange change) noexcept {
    NavEditorState& editor = *editor_;
    const ObjectHandle handle = primitive.Handle();
    const bool removed = change == NavElementChange::Unregistered;
    const bool waits = !removed && primitive.IsNavigationGeometryPending();
    NavWaitingGeometry* entry = editor.waiting.Find(handle);
    if (entry == nullptr) {
        // 메시 요청은 등록이나 바뀜 통지 뒤에 나간다. 다음 갱신이 실제로 기다리는지 본다.
        const bool tracks = !removed && change != NavElementChange::Moved &&
                            GivesGeometry(navigation::ClassifyElement(primitive));
        if (tracks && !editor.waiting.Insert(
                          handle, NavWaitingGeometry{primitive.GetOwner(), false, false})) {
            RequestFullRebuild("waiting geometry", ErrorCode::OutOfMemory);
        }

        return false;
    }

    if (entry->adopted && !waits && primitive.IsNavigationGeometryArriving()) {
        editor.adoptedWaiting -= entry->arrived ? 0u : 1u;
        entry->arrived = true;
        return true;
    }

    // 저장한 navmesh의 어느 자리에 있었는지 알 수 없다.
    if (entry->adopted && !entry->arrived) {
        --editor.adoptedWaiting;
        RequestAllTiles();
    }

    if (removed) {
        (void)editor.waiting.Erase(handle);
    } else {
        entry->adopted = false;
        entry->arrived = false;
    }

    return false;
}

void NavigationWorldSubsystem::NoteEditorRelevantChange(ObjectHandle component) noexcept {
    // 조용히 다시 모을 것이 아직 색인에 없다.
    const navigation::NavNoticeOrigin* queued = dynamic_->relevantPending.Find(component);
    if (queued != nullptr && queued->quiet) {
        RequestAllTiles();
        return;
    }

    if (editor_->adoptedWaiting == 0) {
        return;
    }

    // 주인의 메시가 다 오지 않아 색인의 범위가 저장본의 것과 다르다.
    ObjectHandle owner;
    (void)world_->With<Component>(
        component, [&](const Component& value) noexcept { owner = value.GetOwner(); });
    for (auto [handle, entry] : editor_->waiting) {
        (void)handle;
        if (entry.adopted && !entry.arrived && entry.owner == owner) {
            RequestAllTiles();
            return;
        }
    }
}

void NavigationWorldSubsystem::NoteRekeyedLink(ObjectHandle link) noexcept {
    if (!editor_ || (!editor_->opening && editor_->storedLevel.IsNull())) {
        return;
    }

    if (!editor_->rekeyedLinks.TryPushBack(link)) {
        RequestFullRebuild("opened level links", ErrorCode::OutOfMemory);
    }
}

void NavigationWorldSubsystem::RequestAllTiles() noexcept {
    if (!fullRebuildRequested_) {
        Log::Info(navigation::LogNavigation,
                  "The level changed before all of its geometry was loaded; every navmesh tile is "
                  "rebuilt");
    }

    fullRebuildRequested_ = true;
}

void NavigationWorldSubsystem::FinishEditorBuild(Span<const ObjectHandle> components,
                                                 bool complete) noexcept {
    NavEditorState& editor = *editor_;
    editor.Forget();
    editor.openedOff = false;
    for (const ObjectHandle component : components) {
        (void)world_->With<PrimitiveComponent>(
            component, [&](PrimitiveComponent& primitive) noexcept {
                if (primitive.IsRegistered() && primitive.IsNavigationGeometryPending() &&
                    GivesGeometry(navigation::ClassifyElement(primitive))) {
                    // 적지 못해도 형상이 오면 평소의 바뀜으로 짓는다.
                    (void)editor.waiting.Insert(
                        component, NavWaitingGeometry{primitive.GetOwner(), false, false});
                }
            });
    }

    if (complete) {
        editor.neverBuilt = false;
        editor.unusable = false;
        editor.storedOutdated = false;
    }
}

bool NavigationWorldSubsystem::HasUnbuiltChanges() const noexcept {
    const navigation::NavDynamicState& state = *dynamic_;
    if (fullRebuildRequested_ || mapRebuildPending_ || waitingForSettings_ || state.boundsChanged ||
        state.boundsRebuildScheduled || !state.dirtyAreas.IsEmpty() || !links_->pending.IsEmpty() ||
        !editor_->rekeyedLinks.IsEmpty() || PendingTileCount() + RunningTileJobCount() != 0) {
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

bool NavigationWorldSubsystem::IsWaitingForGeometry() const noexcept {
    for (auto [handle, entry] : editor_->waiting) {
        (void)entry;
        if (IsGeometryPending(*world_, handle)) {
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
    status.storedOutdated = editor_->storedOutdated;
    if (built_) {
        status.remainingTiles = static_cast<uint32>(PendingTileCount() + RunningTileJobCount());
        status.pending = HasUnbuiltChanges();
        status.waitingForGeometry = IsWaitingForGeometry();
    }

    return status;
}

void NavigationWorldSubsystem::RefreshStoredActors(ObjectHandle level,
                                                   Span<const ObjectHandle> actors) noexcept {
    // 되살린 navmesh가 있을 때만 할 일이 있다. 전체를 지으면 어차피 담긴다.
    if (!editor_ || !editor_->opening || actors.IsEmpty() || level != world_->MainLevel()) {
        return;
    }

    if (!editor_->refreshActors.TryAppend(actors)) {
        RequestFullRebuild("stored actors", ErrorCode::OutOfMemory);
    }
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA

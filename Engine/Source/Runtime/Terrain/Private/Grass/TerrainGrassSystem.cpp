// 지형 grass의 수명(Docs/Design/Terrain 6.8.4절 — UE ALandscapeProxy::UpdateGrass,
// LandscapeGrass.cpp:2850–3420): 입력 맞추기와 Tick의 차례. 배치는 TerrainGrassSystemPatches.cpp다.
#include <EngineAssets/ComponentAssetLoader.h>
#include <Terrain/Actors/Terrain.generated.h>
#include <Terrain/Actors/TerrainProxy.generated.h>
#include <Terrain/Components/TerrainComponent.generated.h>
#include <Terrain/Grass/TerrainGrassActor.generated.h>
#include <Terrain/Grass/TerrainGrassSystem.h>
#include <Terrain/TerrainHeightCodec.h>
#include <Terrain/World/TerrainWorldSubsystem.h>
#include <World/SceneComponent.generated.h>

#include "../TerrainLog.h"
#include "../World/TerrainObjectGone.h"
#include "TerrainGrassSystemState.h"

#include <Base/NumericLimits.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <World/Terrain/RenderTerrainScene.h>
#include <World/World.h>
#include <WorldIntegration/Rendering/RenderSceneSubsystem.h>

namespace rocks {

namespace {

bool GrassEntryBefore(const TerrainGrassEntry& entry, const Guid& terrain, IntVec2 key) noexcept {
    if (entry.terrain != terrain) {
        return GuidLess(entry.terrain, terrain);
    }

    return entry.key.y != key.y ? entry.key.y < key.y : entry.key.x < key.x;
}

bool SameGrassPlace(const Transform& left, const Transform& right) noexcept {
    return left.rotation == right.rotation && left.translation == right.translation;
}

bool IsGrassBox(const Box<double>& box) noexcept {
    return box.min.IsFinite() && box.max.IsFinite() && box.min.x <= box.max.x &&
           box.min.y <= box.max.y && box.min.z <= box.max.z;
}

// 콘솔 값 가운데 배치나 거리에 드는 것이 바뀌었는지다.
bool ChangesGrassPatches(const TerrainGrassConsoleValues& left,
                         const TerrainGrassConsoleValues& right) noexcept {
    return left.densityScale != right.densityScale ||
           left.cullDistanceScale != right.cullDistanceScale ||
           left.maxInstancesPerComponent != right.maxInstancesPerComponent ||
           left.quality != right.quality;
}

// 지형 Actor의 grass 종류 재정의다. 이름이 비었거나 읽지 못하는 항목은 건너뛴다.
Result<void> ReadGrassOverrides(const TerrainProxy& proxy, NamePool* names,
                                Array<TerrainGrassTypeBinding>& out) noexcept {
    if (names == nullptr) {
        return Result<void>::Success();
    }

    for (const TerrainGrassTypeOverride& item : proxy.grassTypeOverrides) {
        auto name = names->Acquire(item.name);
        if (!name || name.Value().Key().IsNone()) {
            continue;
        }

        if (auto added =
                out.TryPushBack(TerrainGrassTypeBinding{name.Value().Key(), item.grassType.asset});
            !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

bool SameGrassBindings(Span<const TerrainGrassTypeBinding> left,
                       Span<const TerrainGrassTypeBinding> right) noexcept {
    if (left.Size() != right.Size()) {
        return false;
    }

    for (usize index = 0; index < left.Size(); ++index) {
        if (!(left[index] == right[index])) {
            return false;
        }
    }

    return true;
}

} // namespace

TerrainGrassSystem::TerrainGrassSystem() noexcept = default;

TerrainGrassSystem::~TerrainGrassSystem() {
    // 도는 작업이 상태의 메모리를 쓴다. Deinitialize를 거쳤으면 할 일이 없다.
    if (state_) {
        state_->FinishJobs();
    }
}

Result<void> TerrainGrassSystem::Initialize(World& world) noexcept {
    auto made = UniquePtr<State>::TryMake(TerrainAllocator());
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    auto holds = SharedPtr<TerrainGrassHoldList>::TryMake(TerrainAllocator());
    if (!holds) {
        return Result<void>::Failure(holds.Error());
    }

    made.Value()->owner = &world;
    made.Value()->holds = Move(holds.Value());
    state_ = Move(made.Value());
    return Result<void>::Success();
}

void TerrainGrassSystem::Deinitialize(World& world) noexcept {
    if (!state_) {
        return;
    }

    state_->FinishJobs();
    state_->types.Clear(world);
    state_.Reset();
}

Result<void> TerrainGrassSystem::SetExclusionBox(ObjectHandle owner,
                                                 const Box<double>& box) noexcept {
    if (!state_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (owner.IsNull() || !IsGrassBox(box)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    for (TerrainGrassExclusion& exclusion : state_->exclusions) {
        if (exclusion.owner == owner) {
            exclusion.box = box;
            state_->exclusionsSerial = state_->NextSerial();
            return Result<void>::Success();
        }
    }

    auto added = state_->exclusions.TryPushBack(TerrainGrassExclusion{owner, box});
    if (added) {
        state_->exclusionsSerial = state_->NextSerial();
    }

    return added;
}

void TerrainGrassSystem::RemoveExclusionBox(ObjectHandle owner) noexcept {
    if (!state_) {
        return;
    }

    for (usize index = 0; index < state_->exclusions.Size(); ++index) {
        if (state_->exclusions[index].owner == owner) {
            (void)state_->exclusions.TryRemoveAt(index);
            state_->exclusionsSerial = state_->NextSerial();
            return;
        }
    }
}

void TerrainGrassSystem::ClearExclusionBoxes() noexcept {
    if (state_ && !state_->exclusions.IsEmpty()) {
        state_->exclusions.Clear();
        state_->exclusionsSerial = state_->NextSerial();
    }
}

Result<TerrainGrassHold> TerrainGrassSystem::HoldAround(const Vec3d& viewLocation) noexcept {
    if (!state_) {
        return Result<TerrainGrassHold>::Failure(ErrorCode::NotReady);
    }

    if (!viewLocation.IsFinite()) {
        return Result<TerrainGrassHold>::Failure(ErrorCode::InvalidArgument);
    }

    // 서버는 Tick 전에 물어도 기다리지 않게 하고, 그리는 World는 첫 Tick 전에도 기다리게 한다.
    const RenderTerrainScene* scene = state_->owner->GetRenderTerrainScene();
    const bool isRendering = scene != nullptr && scene->ConnectionSerial() != 0;
    auto id = state_->holds->Add(viewLocation, isRendering ? TerrainGrassHoldState::Loading
                                                           : TerrainGrassHoldState::NoRenderer);
    if (!id) {
        return Result<TerrainGrassHold>::Failure(id.Error());
    }

    return Result<TerrainGrassHold>::Success(TerrainGrassHold(state_->holds, id.Value()));
}

void TerrainGrassSystem::SetPrioritized(bool prioritized) noexcept {
    if (state_) {
        state_->prioritized = prioritized;
    }
}

bool TerrainGrassSystem::IsPrioritized() const noexcept {
    return state_ && state_->prioritized;
}

void TerrainGrassSystem::Flush() noexcept {
    if (state_) {
        state_->flushRequested = true;
    }
}

void TerrainGrassSystem::SetTypeSource(TerrainGrassTypeSource* source) noexcept {
    if (state_) {
        state_->types.SetSource(source);
    }
}

void TerrainGrassSystem::TypesChanged(Span<const AssetId> types) noexcept {
    if (state_) {
        state_->types.MarkStale(types);
    }
}

TerrainGrassSystemStats TerrainGrassSystem::Stats() const noexcept {
    if (!state_) {
        return {};
    }

    TerrainGrassSystemStats stats = state_->stats;
    stats.components = static_cast<uint32>(state_->entries.Size());
    stats.pendingComponents = static_cast<uint32>(state_->notes.Size());
    stats.jobs = static_cast<uint32>(state_->jobs.Size());
    for (const UniquePtr<TerrainGrassEntry>& entry : state_->entries) {
        for (const TerrainGrassPatch& patch : entry->patches) {
            stats.sections += static_cast<uint32>(patch.retired.Size());
            for (const TerrainGrassSection& section : patch.sections) {
                stats.sections += section.component.IsNull() ? 0u : 1u;
            }
        }
    }

    return stats;
}

void TerrainGrassSystem::NoteComponent(const Guid& terrain, IntVec2 key) noexcept {
    if (!state_ || state_->readAll) {
        return;
    }

    if (!state_->running || !state_->notes.TryPushBack(State::Note{terrain, key})) {
        state_->readAll = true;
    }
}

void TerrainGrassSystem::Idle() noexcept {
    if (!state_) {
        return;
    }

    state_->holds->StopRendering();
    if (state_->running) {
        state_->running = false;
        state_->readAll = true;
        state_->notes.Clear();
    }
}

bool TerrainGrassSystem::HasPendingWork() const noexcept {
    if (!state_) {
        return false;
    }

    // 첫 Tick 전에 쥔 자리도 할 일이다.
    return state_->holds->HasLoading() ||
           (state_->running &&
            (!state_->jobs.IsEmpty() || !state_->candidates.IsEmpty() ||
             !state_->heldCandidates.IsEmpty() || state_->readAll || !state_->notes.IsEmpty() ||
             state_->flushRequested || state_->types.HasStale()));
}

void TerrainGrassSystem::OnTypeReady(const ComponentAssetReady& ready) noexcept {
    auto* terrains = ready.world->GetSubsystem<TerrainWorldSubsystem>();
    if (terrains == nullptr || !terrains->Grass().state_) {
        ready.loader->Release(ready.component, ready.slot);
        return;
    }

    State& state = *terrains->Grass().state_;
    if (state.types.Receive(ready)) {
        state.settingsSerial = state.NextSerial();
    }
}

Optional<Transform> TerrainGrassSystem::FrameOf(TerrainWorldSubsystem& terrains,
                                                const Guid& terrain) noexcept {
    TerrainInfo* info = terrains.FindMutableInfo(terrain);
    return info == nullptr ? Optional<Transform>() : terrains.FrameOf(*info);
}

void TerrainGrassSystem::Tick(World& world, TerrainWorldSubsystem& terrains,
                              double deltaSeconds) noexcept {
    if (!state_) {
        return;
    }

    State& state = *state_;
    state.running = true;
    state.time += deltaSeconds;
    ++state.frame;

    const auto* scene = world.GetSubsystem<RenderSceneSubsystem>();
    const TerrainGrassConsoleValues console = TerrainGrassConsoleValues::Current().LimitedTo(
        scene != nullptr ? scene->MaxSceneInstances() : NumericLimits<uint32>::Max());
    // 쥔 자리의 답이 늦지 않고, 놓은 직후에 오래된 것으로 보이지 않게 매 Tick 살핀다.
    const bool hasHolds = !state.holds->IsEmpty();
    if (++state.skippedFrames < console.tickInterval && !state.flushRequested && !hasHolds) {
        return;
    }

    state.skippedFrames = 0;
    if (state.hasConsole && console.flushSerial != state.console.flushSerial) {
        state.flushRequested = true;
    }

    state.hasConsole = true;

    if (ChangesGrassPatches(console, state.console)) {
        state.settingsSerial = state.NextSerial();
    }

    if (console.ignoreExcludeBoxes != state.console.ignoreExcludeBoxes) {
        state.exclusionsSerial = state.NextSerial();
    }

    const bool changesRayTracing = console.rayTracing != state.console.rayTracing;
    state.console = console;
    if (changesRayTracing) {
        state.ApplyRayTracing(world);
    }

    if (state.flushRequested) {
        state.flushRequested = false;
        state.ClearAll(world);
        state.types.Clear(world);
        state.settingsSerial = state.NextSerial();
    }

    if (state.types.Refresh(world, &OnTypeReady)) {
        state.settingsSerial = state.NextSerial();
    }

    state.ReadNotes(world, terrains);
    state.DropGoneEntries(world, terrains);
    state.DropGoneExclusions(world);
    state.ReadFrames(world, terrains);
    state.RefreshEntries(world);
    state.AcceptJobs(world);
    // 그린 카메라도 쥔 자리도 없으면 어디에 둘지 모르므로 놓지도 지우지도 않는다.
    state.candidates.Clear();
    state.heldCandidates.Clear();
    if (!world.ViewLocations().IsEmpty() || hasHolds) {
        state.VisitSections(world);
        state.ExpireSection(world);
        state.StartJobs(world);
    }

    state.DropUnvisitedProxies(world);
    state.JudgeHolds(world);
}

usize TerrainGrassSystem::State::LowerBound(const Guid& terrain, IntVec2 key) const noexcept {
    usize low = 0;
    usize high = entries.Size();
    while (low < high) {
        const usize middle = low + (high - low) / 2;
        if (GrassEntryBefore(*entries[middle], terrain, key)) {
            low = middle + 1;
        } else {
            high = middle;
        }
    }

    return low;
}

TerrainGrassEntry* TerrainGrassSystem::State::FindEntry(const Guid& terrain,
                                                        IntVec2 key) const noexcept {
    const usize at = LowerBound(terrain, key);
    if (at == entries.Size() || entries[at]->terrain != terrain || entries[at]->key != key) {
        return nullptr;
    }

    return entries[at].Get();
}

void TerrainGrassSystem::State::ReadNotes(World& world, TerrainWorldSubsystem& terrains) noexcept {
    if (readAll) {
        // 알림을 적지 못한 동안 바뀐 것을 모르므로 색인 전체를 본다.
        notes.Clear();
        Array<ObjectHandle> components(TerrainAllocator());
        for (usize index = 0; index < terrains.InfoCount(); ++index) {
            const TerrainInfo& info = terrains.InfoAt(index);
            if (!info.ComponentsInRowMajorOrder(components)) {
                return;
            }

            for (const ObjectHandle component : components) {
                const Optional<IntVec2> key = info.ComponentKey(component);
                if (key.HasValue() && !notes.TryPushBack(Note{info.TerrainGuid(), *key})) {
                    return;
                }
            }
        }

        readAll = false;
    }

    for (const Note& note : notes) {
        ReadComponent(world, terrains, note);
    }

    notes.Clear();
}

void TerrainGrassSystem::State::ReadComponent(World& world, TerrainWorldSubsystem& terrains,
                                              const Note& note) noexcept {
    const TerrainInfo* info = terrains.FindInfo(note.terrain);
    const ObjectHandle component = info == nullptr ? ObjectHandle{} : info->FindComponent(note.key);
    SharedPtr<const TerrainGrassMap> map;
    SharedPtr<const TerrainGrassTypeTable> table;
    int32 sizeQuads = 0;
    if (!component.IsNull()) {
        (void)world.With<TerrainComponent>(component, [&](TerrainComponent& value) noexcept {
            map = value.GrassMap();
            table = value.GrassTypes();
            sizeQuads = value.componentSizeQuads;
        });
    }

    const usize at = LowerBound(note.terrain, note.key);
    const bool found =
        at < entries.Size() && entries[at]->terrain == note.terrain && entries[at]->key == note.key;
    if (!map || map->IsEmpty() || !table || table->Bindings().IsEmpty()) {
        if (found) {
            RemoveEntry(world, at);
        }

        return;
    }

    if (!found) {
        auto made = UniquePtr<TerrainGrassEntry>::TryMake(TerrainAllocator());
        const Result<void> added =
            made ? entries.TryInsert(Move(made.Value()), at) : Result<void>::Failure(made.Error());
        if (!added) {
            ReportFailure(added.Error());
            readAll = true;
            return;
        }

        entries[at]->terrain = note.terrain;
        entries[at]->key = note.key;
    }

    TerrainGrassEntry& entry = *entries[at];
    const ObjectHandle proxy = info->ComponentProxy(note.key);
    if (entry.component != component || entry.proxy != proxy) {
        ClearEntry(world, entry);
        entry.component = component;
        entry.proxy = proxy;
        entry.actorSerial = 0;
    } else if (entry.map == map && entry.types == table && entry.sizeQuads == sizeQuads) {
        return;
    }

    uint16 lowest = NumericLimits<uint16>::Max();
    uint16 highest = 0;
    for (const uint16 height : map->Heights()) {
        lowest = math::Min(lowest, height);
        highest = math::Max(highest, height);
    }

    entry.sizeQuads = sizeQuads;
    entry.minHeight = TerrainHeightCodec::ToLocalHeight(lowest);
    entry.maxHeight = TerrainHeightCodec::ToLocalHeight(highest);
    entry.map = Move(map);
    entry.types = Move(table);
    entry.source = NextSerial();
}

void TerrainGrassSystem::State::RemoveEntry(World& world, usize index) noexcept {
    ClearEntry(world, *entries[index]);
    (void)entries.TryRemoveAt(index);
}

void TerrainGrassSystem::State::DropGoneEntries(World& world,
                                                TerrainWorldSubsystem& terrains) noexcept {
    for (usize index = entries.Size(); index > 0; --index) {
        const TerrainGrassEntry& entry = *entries[index - 1];
        const TerrainInfo* info = terrains.FindInfo(entry.terrain);
        // 같은 자리에 다른 component가 들었으면 그 알림이 이미 고쳤다.
        if (info == nullptr || info->FindComponent(entry.key) != entry.component) {
            RemoveEntry(world, index - 1);
        }
    }
}

void TerrainGrassSystem::State::DropGoneExclusions(World& world) noexcept {
    for (usize index = exclusions.Size(); index > 0; --index) {
        if (terrain::IsObjectGone(world, exclusions[index - 1].owner)) {
            (void)exclusions.TryRemoveAt(index - 1);
            exclusionsSerial = NextSerial();
        }
    }
}

bool TerrainGrassSystem::State::IsMovable(World& world, const TerrainInfo& info) noexcept {
    ObjectHandle proxy = info.Owner();
    if (proxy.IsNull() && info.RegionCount() != 0) {
        proxy = info.RegionAt(0);
    }

    auto root = world.With<TerrainProxy>(
        proxy, [](TerrainProxy& value) noexcept { return value.SceneRootHandle(); });
    auto mobility =
        world.With<SceneComponent>(root ? root.Value() : ObjectHandle{},
                                   [](SceneComponent& value) noexcept { return value.Mobility(); });
    return mobility && mobility.Value() == ComponentMobility::Movable;
}

void TerrainGrassSystem::State::ReadFrames(World& world, TerrainWorldSubsystem& terrains) noexcept {
    frames.Clear();
    framesError = ErrorCode::None;
    for (usize index = 0; index < entries.Size(); ++index) {
        const Guid terrain = entries[index]->terrain;
        if (index != 0 && entries[index - 1]->terrain == terrain) {
            continue;
        }

        const Optional<Transform> placed = FrameOf(terrains, terrain);
        if (!placed.HasValue() || !placed->IsValid()) {
            continue;
        }

        TerrainGrassFrame frame;
        frame.terrain = terrain;
        frame.toWorld = Transform(placed->rotation, placed->translation, Vec3d::One());
        frame.scale = placed->scale;
        frame.enabled = console.enable;
        const TerrainInfo& info = *terrains.FindInfo(terrain);
        frame.movable = IsMovable(world, info);
        const ObjectHandle owner = info.Owner();
        if (!owner.IsNull()) {
            (void)world.With<Terrain>(owner, [&](Terrain& value) noexcept {
                frame.enabled = frame.enabled && value.IsGrassEnabled();
            });
        }

        Result<void> added = Result<void>::Success();
        for (const Vec3d& view : world.ViewLocations()) {
            auto local = frame.toWorld.TryInverseTransformPoint(view);
            if (added && local) {
                added = frame.views.TryPushBack(local.Value());
            }
        }

        for (const TerrainGrassHoldItem& hold : holds->Items()) {
            auto local = frame.toWorld.TryInverseTransformPoint(hold.location);
            if (added && local) {
                added = frame.holdViews.TryPushBack(local.Value());
            }
        }

        if (added) {
            added = frames.TryPushBack(Move(frame));
        }

        if (!added) {
            framesError = added.Error();
            ReportFailure(added.Error());
        }
    }
}

const TerrainGrassFrame* TerrainGrassSystem::State::FindFrame(const Guid& terrain) const noexcept {
    for (const TerrainGrassFrame& frame : frames) {
        if (frame.terrain == terrain) {
            return &frame;
        }
    }

    return nullptr;
}

Result<TerrainGrassProxy*>
TerrainGrassSystem::State::VisitProxy(World& world, ObjectHandle proxy,
                                      const TerrainGrassFrame& frame) noexcept {
    using Visited = Result<TerrainGrassProxy*>;
    TerrainGrassProxy* found = proxies.Find(proxy);
    if (found != nullptr && found->visited == this->frame) {
        return found->isRead ? Visited::Success(found) : Visited::Failure(found->readError);
    }

    if (found == nullptr) {
        if (auto added = proxies.Insert(proxy, TerrainGrassProxy{}); !added) {
            ReportFailure(added.Error());
            return Visited::Failure(added.Error());
        }

        found = proxies.Find(proxy);
        found->overridesSerial = NextSerial();
    }

    found->visited = this->frame;
    Array<TerrainGrassTypeBinding> overrides(TerrainAllocator());
    bool hidden = false;
    auto read = world.With<TerrainProxy>(proxy, [&](TerrainProxy& value) noexcept {
        hidden = value.IsHidden();
        found->holdout = value.holdout;
        return ReadGrassOverrides(value, world.Objects().Names(), overrides);
    });
    if (!read) {
        ReportFailure(read.Error());
        found->readError = read.Error();
        return found->isRead ? Visited::Success(found) : Visited::Failure(read.Error());
    }

    found->isRead = true;
    found->readError = ErrorCode::None;
    if (!SameGrassBindings(overrides.View(), found->overrides.View())) {
        found->overrides = Move(overrides);
        found->overridesSerial = NextSerial();
    }

    if (!SameGrassPlace(found->placed, frame.toWorld)) {
        // 제외 상자는 world에 있으므로 지형이 움직이면 닿는 구역이 달라진다.
        exclusionsSerial = NextSerial();
    }

    if (!found->actor.IsNull() && terrain::IsObjectGone(world, found->actor)) {
        found->actor = {};
        found->actorSerial = 0;
    }

    bool isFollowed = found->movable == frame.movable;
    if (!found->actor.IsNull() && isFollowed && !SameGrassPlace(found->placed, frame.toWorld)) {
        auto root =
            world.With<TerrainGrassActor>(found->actor, [](TerrainGrassActor& actor) noexcept {
                return actor.SceneRootHandle();
            });
        Result<void> moved = Result<void>::Failure(ErrorCode::NotReady);
        if (root) {
            moved = world.With<SceneComponent>(root.Value(), [&](SceneComponent& value) noexcept {
                return value.SetRelativeTransform(frame.toWorld);
            });
        }

        if (!moved) {
            isFollowed = false;
            ReportFailure(moved.Error());
        }
    }

    if (!found->actor.IsNull()) {
        if (!isFollowed) {
            // 이동성이 달라졌거나 옮기지 못했다. 지금 자리에 새 Actor로 다시 놓는다.
            (void)world.DestroyActor(found->actor);
            found->actor = {};
            found->actorSerial = 0;
        } else if (found->hidden != hidden) {
            (void)world.With<TerrainGrassActor>(found->actor,
                                                [&](TerrainGrassActor& actor) noexcept {
                                                    return actor.SetActorHiddenInGame(hidden);
                                                });
        }
    }

    found->placed = frame.toWorld;
    found->movable = frame.movable;
    found->hidden = hidden;
    return Visited::Success(found);
}

void TerrainGrassSystem::State::DropUnvisitedProxies(World& world) noexcept {
    if (framesError != ErrorCode::None) {
        // 보지 못한 까닭이 메모리일 수 있다. 다음 Tick에 정한다.
        return;
    }

    (void)proxies.EraseIf([&](const ObjectHandle&, const TerrainGrassProxy& proxy) noexcept {
        if (proxy.visited == this->frame) {
            return false;
        }

        if (!proxy.actor.IsNull()) {
            (void)world.DestroyActor(proxy.actor);
        }

        return true;
    });
}

void TerrainGrassSystem::State::RefreshEntries(World& world) noexcept {
    for (UniquePtr<TerrainGrassEntry>& item : entries) {
        TerrainGrassEntry& entry = *item;
        const TerrainGrassFrame* frame = FindFrame(entry.terrain);
        if (frame == nullptr && framesError != ErrorCode::None) {
            continue;
        }

        if (frame == nullptr || !frame->enabled) {
            ClearEntry(world, entry);
            continue;
        }

        auto visited = VisitProxy(world, entry.proxy, *frame);
        if (!visited) {
            entry.refreshError = visited.Error();
            continue;
        }

        const TerrainGrassProxy* proxy = visited.Value();
        if (entry.actorSerial != 0 && entry.actorSerial != proxy->actorSerial) {
            // grass Actor가 밖에서 지워졌다. 컴포넌트도 함께 사라졌으므로 처음부터 놓는다.
            ClearEntry(world, entry);
            entry.actorSerial = 0;
        }

        const Result<void> refreshed = RefreshPatches(world, entry, *proxy, *frame);
        entry.refreshError = refreshed ? ErrorCode::None : refreshed.Error();
        if (!refreshed) {
            ReportFailure(refreshed.Error());
        }

        if (entry.holdout != proxy->holdout) {
            entry.holdout = proxy->holdout;
            for (const TerrainGrassPatch& patch : entry.patches) {
                ApplyHoldout(world, patch, entry.holdout);
            }
        }
    }
}

void TerrainGrassSystem::State::ReportFailure(ErrorCode error) noexcept {
    if (failureReported) {
        return;
    }

    failureReported = true;
    Log::Warning(terrain::LogTerrain,
                 "Terrain grass could not be updated and will be tried again: {Error}",
                 ErrorCodeName(error));
}

} // namespace rocks

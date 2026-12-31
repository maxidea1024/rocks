// World 내비게이션 시스템(Docs/Design/Navigation 4.6절 NV2e — UE UNavigationSystemV1).
#include <Navigation/NavigationWorldSubsystem.h>

#include "NavBoundsTiles.h"
#include "NavBoxCorners.h"
#include "NavBuildLimits.h"
#include "NavRebuildPolicy.h"
#include "NavCrowdManager.h"
#include "NavDynamicState.h"
#include "NavElementCollection.h"
#include "NavLevelDataState.h"
#include "NavLevelLedger.h"
#include "NavCustomLinkTable.h"
#include "NavLevelDataAccess.h"
#include "NavLinkTable.h"
#include "NavMeshState.h"
#include "NavNames.h"
#include "NavNoticeOrigin.h"
#include "NavAsyncPathList.h"
#include "NavPathWatchList.h"
#include "NavigationLog.h"

#include <Config/ConfigContext.h>
#include <Core/Algorithms.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Function.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <Navigation/NavAreaDefinition.generated.h>
#include <Navigation/NavGeometryExport.h>
#include <Navigation/NavLinkSourceComponent.generated.h>
#include <Navigation/NavLinkSourceComponent.h>
#include <Navigation/NavMeshBoundsVolume.h>
#include <Navigation/NavModifierVolume.h>
#include <Navigation/NavRelevantComponent.generated.h>
#include <Navigation/NavRelevantComponent.h>
#include <Navigation/NavMeshBoundsVolume.generated.h>
#include <Navigation/NavModifierVolume.generated.h>
#include <Navigation/NavMeshBuilder.h>
#include <Navigation/NavigationAllocator.h>
#include <Navigation/NavigationSettings.generated.h>
#include <Navigation/NavigationSettings.h>
#include <Physics/PhysicsSettings.h>
#include <Physics/WorldPhysicsSettings.h>
#include <World/Actor.generated.h>
#include <World/Actor.h>
#include <World/Component.generated.h>
#include <World/Component.h>
#include <World/Debug/DebugTextSubsystem.h>
#include <World/Debug/LineBatchSubsystem.h>
#include <World/Primitives/PrimitiveComponent.generated.h>
#include <World/Primitives/PrimitiveComponent.h>
#include <World/SceneComponent.generated.h>
#include <World/SceneComponent.h>
#include <Task/WorkerScheduler.h>
#include <string.h>

ROCKS_DEFINE_NATIVE_TYPE_KEY(rocks::NavigationWorldSubsystem)

namespace rocks {

using navigation::BuildsOnBeginPlay;
using navigation::NavBoundsRebuildDelay;

namespace {

// 내비게이션을 두는 World 종류다(Game·Tryout·Editor — Preview·Inactive 제외).
bool WantsNavigation(const void* owner) noexcept {
    const WorldKind kind = static_cast<const World*>(owner)->Kind();
    return kind == WorldKind::Game || kind == WorldKind::Tryout || kind == WorldKind::Editor;
}

using NavKind = navigation::NavElementKind;

// 주인 Actor 컴포넌트를 스택에서 읽는 수다(넘으면 힙 — 42.13절 L-1).
constexpr usize NavOwnerComponentInlineCapacity = 16;

// Tick마다 agent 하나가 다시 짓는 대기 tile 수다(4.10절 NV4a3a — 동기 처리 상한).
constexpr usize NavMaxSyncTileRebuildsPerTick = 8;

// 경계 바뀜 한 번에 agent 하나가 tile로 다시 짓는 좌표 수 상한이다(넘으면 지연 전체 다시 짓기 —
// 4.10절 NV4a3b 리뷰 M1, 동기 4 Tick 분).
constexpr usize NavMaxBoundsTileRebuilds = 32;

// Submit 역압력(scheduler 동시 작업 한도)이 짓는 중 job 없이 이만큼 이어지면 Warning이다(4.10절
// NV4b 교차검증 L4 — 1초).
constexpr uint32 NavSubmitStallWarningTicks = 60;

// primitive가 navmesh에 무엇을 내는지다. volume 상자는 충돌 없음이라 관여가 아니어도 따라간다.
NavKind ClassifyElement(PrimitiveComponent& primitive) noexcept {
    World& world = primitive.GetWorld();
    const ObjectHandle self = primitive.Handle();
    const ObjectHandle owner = primitive.GetOwner();
    // link 컴포넌트는 충돌이 없어도 관여면 link다(6.3.2절).
    bool link = false;
    (void)world.With<NavLinkSourceComponent>(
        self, [&](NavLinkSourceComponent&) noexcept { link = true; });
    if (link) {
        return primitive.CanEverAffectNavigation() ? NavKind::Link : NavKind::None;
    }

    NavKind kind = NavKind::None;
    (void)world.With<NavModifierVolume>(owner, [&](NavModifierVolume& volume) noexcept {
        if (volume.VolumeComponentHandle() == self) {
            kind = NavKind::ModifierVolume;
        }
    });
    (void)world.With<NavMeshBoundsVolume>(owner, [&](NavMeshBoundsVolume& volume) noexcept {
        if (volume.BoundsComponentHandle() == self) {
            kind = NavKind::Bounds;
        }
    });
    if (kind != NavKind::None || !primitive.IsNavigationRelevant()) {
        return kind;
    }

    return primitive.IsNavigationObstacle() ? NavKind::Obstacle : NavKind::Geometry;
}

// 갱신 방식이 이 종류의 바뀜을 받는지다(DynamicModifiersOnly는 장애물·modifier volume·link만).
bool AcceptsKind(NavRuntimeGeneration generation, NavKind kind) noexcept {
    switch (generation) {
    case NavRuntimeGeneration::Static:
        return false;
    case NavRuntimeGeneration::DynamicModifiersOnly:
        return kind == NavKind::Obstacle || kind == NavKind::ModifierVolume ||
               kind == NavKind::Link || kind == NavKind::ComponentModifier;
    case NavRuntimeGeneration::Dynamic:
        return kind != NavKind::None;
    }

    return false;
}

// 받는 종류만 표지(Moved를 받음)를 켠다 — 표지 값은 종류다.
uint8 TrackTagOf(NavRuntimeGeneration generation, NavKind kind) noexcept {
    return AcceptsKind(generation, kind) ? static_cast<uint8>(kind) : uint8{0};
}

// 종류의 dirty 영역 표지다(형상 Geometry, 장애물·modifier volume DynamicModifier, 경계
// NavigationBounds).
uint8 DirtyFlagOf(NavKind kind) noexcept {
    switch (kind) {
    case NavKind::Geometry:
        return navigation::NavDirtyGeometry;
    case NavKind::Obstacle:
    case NavKind::ModifierVolume:
    case NavKind::Link:
    case NavKind::ComponentModifier:
        return navigation::NavDirtyDynamicModifier;
    case NavKind::Bounds:
        return navigation::NavDirtyNavigationBounds;
    case NavKind::None:
        break;
    }

    return 0;
}

// Primitive bounds의 상자다(navigation 입력이 없는 요소 — 경계 volume·충돌 없음. UE nav octree도
// component bounds).
Box<double> ElementBox(const PrimitiveComponent& primitive) noexcept {
    const ComponentBounds& bounds = primitive.Bounds();
    return Box<double>(bounds.origin - bounds.boxExtent, bounds.origin + bounds.boxExtent);
}

// 수집과 같은 컴포넌트 월드 transform이다(NavGeometryExport).
Transform ComponentToWorld(const PrimitiveComponent& primitive) noexcept {
    return Transform(primitive.WorldQuaternion(), primitive.WorldLocation(),
                     primitive.WorldScale3D());
}

// 한 요소가 수집 geometry에 낸 범위다(색인 상자·고정 삼각형).
struct NavCollectedRange {
    ObjectHandle handle;
    usize firstVertex = 0;
    usize vertexEnd = 0;
    usize firstIndex = 0;
    usize indexEnd = 0;
    usize firstModifier = 0;
    usize modifierEnd = 0;
    usize firstHeightfield = 0;
    usize heightfieldEnd = 0;
    usize firstInstanced = 0;
    usize instancedEnd = 0;
    usize firstFillMask = 0;
    usize fillMaskEnd = 0;

    // 지을 표면(삼각형, heightfield, 인스턴스 표면)을 냈는지다.
    bool HasSurface() const noexcept {
        return indexEnd != firstIndex || heightfieldEnd != firstHeightfield ||
               instancedEnd != firstInstanced;
    }

    navigation::NavFrozenRange FrozenRange() const noexcept {
        return {firstIndex,     indexEnd,       firstHeightfield,
                heightfieldEnd, firstInstanced, instancedEnd};
    }
};

// geometry 끝을 범위의 시작으로 잡는다.
NavCollectedRange BeginRange(ObjectHandle handle, const NavGeometry& geometry) noexcept {
    NavCollectedRange range;
    range.handle = handle;
    range.firstVertex = geometry.vertices.Size();
    range.firstIndex = geometry.indices.Size();
    range.firstModifier = geometry.modifiers.Size();
    range.firstHeightfield = geometry.heightfields.Size();
    range.firstInstanced = geometry.instancedSurfaces.Size();
    range.firstFillMask = geometry.fillMasks.Size();
    return range;
}

// geometry 끝을 범위의 끝으로 잡는다.
void EndRange(NavCollectedRange& range, const NavGeometry& geometry) noexcept {
    range.vertexEnd = geometry.vertices.Size();
    range.indexEnd = geometry.indices.Size();
    range.modifierEnd = geometry.modifiers.Size();
    range.heightfieldEnd = geometry.heightfields.Size();
    range.instancedEnd = geometry.instancedSurfaces.Size();
    range.fillMaskEnd = geometry.fillMasks.Size();
}

// 요소 값을 만든다(4.10절 NV4a3a 리뷰 M1). bounds는 navigation 입력(범위의 꼭짓점과
// heightfield·modifier·채우기 막기 상자)의 월드 AABB다 — 형상은 충돌 body에서 모으므로 render
// bounds(boundsScale 포함)와 다르다. localBounds는 같은 점들의 컴포넌트 공간 AABB다(Moved가 새
// transform으로 옮긴다). 입력이 없으면 primitive bounds다(localBounds 없음 — Moved가 다시 모은다).
navigation::NavIndexedElement MakeElement(const PrimitiveComponent& primitive, NavKind kind,
                                          const NavGeometry& geometry,
                                          const NavCollectedRange& range) noexcept {
    navigation::NavIndexedElement element;
    element.kind = kind;
    const Transform toWorld = ComponentToWorld(primitive);
    element.scale = toWorld.scale;
    // 인스턴스마다 놓은 형상은 표면을 쥔다. 옮기면 인스턴스마다 월드 상자가 바뀌므로 늘 다시
    // 모은다(localBounds 없음 — 13.2절).
    if (range.instancedEnd != range.firstInstanced) {
        element.instanced = geometry.instancedSurfaces[range.firstInstanced];
        element.bounds = element.instanced->bounds;
        return element;
    }

    Box<double> world = Box<double>::Empty();
    Box<double> local = Box<double>::Empty();
    bool localValid = true;
    bool any = false;
    auto include = [&](const Vec3d& point) noexcept {
        any = true;
        world = world.ExpandedToInclude(point);
        Result<Vec3d> inverse = toWorld.TryInverseTransformPoint(point);
        if (!inverse) {
            localValid = false;
            return;
        }

        local = local.ExpandedToInclude(inverse.Value());
    };
    for (usize i = range.firstVertex; i < range.vertexEnd; ++i) {
        include(geometry.vertices[i]);
    }

    for (usize i = range.firstHeightfield; i < range.heightfieldEnd; ++i) {
        const NavHeightfield& field = geometry.heightfields[i];
        navigation::ForEachCorner(field.localBounds, [&](const Vec3d& corner) noexcept {
            include(field.ToWorld(corner));
        });
    }

    for (usize i = range.firstFillMask; i < range.fillMaskEnd; ++i) {
        navigation::ForEachCorner(geometry.fillMasks[i].bounds, include);
    }

    for (usize i = range.firstModifier; i < range.modifierEnd; ++i) {
        navigation::ForEachCorner(geometry.modifiers[i].bounds, include);
        element.usesAgentHeight =
            element.usesAgentHeight || geometry.modifiers[i].includeAgentHeight;
    }

    if (!any) {
        element.bounds = ElementBox(primitive);
        return element;
    }

    element.bounds = world;
    element.localBounds = local;
    element.hasLocalBounds = localValid && local.IsValid();
    return element;
}

// localBounds를 toWorld로 옮긴 월드 AABB다(꼭짓점 8개).
Box<double> MovedBounds(const Box<double>& localBounds, const Transform& toWorld) noexcept {
    Box<double> moved = Box<double>::Empty();
    navigation::ForEachCorner(localBounds, [&](const Vec3d& corner) noexcept {
        moved = moved.ExpandedToInclude(toWorld.TransformPoint(corner));
    });
    return moved;
}

// nav 관여 컴포넌트 요소 값이다(2.7.1절 — 낸 modifier 상자 꼭짓점 AABB, localBounds 없음). range에
// modifier가 없으면 kind None이다(색인에 넣지 않는다).
navigation::NavIndexedElement MakeModifierElement(const NavGeometry& geometry,
                                                  const NavCollectedRange& range) noexcept {
    navigation::NavIndexedElement element;
    if (range.modifierEnd == range.firstModifier) {
        return element;
    }

    element.kind = NavKind::ComponentModifier;
    element.scale = Vec3d::One();
    Box<double> bounds = Box<double>::Empty();
    for (usize i = range.firstModifier; i < range.modifierEnd; ++i) {
        navigation::ForEachCorner(geometry.modifiers[i].bounds, [&](const Vec3d& corner) noexcept {
            bounds = bounds.ExpandedToInclude(corner);
        });
        element.usesAgentHeight =
            element.usesAgentHeight || geometry.modifiers[i].includeAgentHeight;
    }

    element.bounds = bounds;
    return element;
}

// 요소를 색인에 넣는다. 유효하지 않은 상자는 Warning 뒤 색인에서 뺀다(성공 — 다음 바뀜이 다시
// 넣는다). 반환은 색인 오류(할당 등)다.
Result<void> PlaceElement(navigation::NavElementIndex& index, ObjectHandle handle,
                          const navigation::NavIndexedElement& element) noexcept {
    if (!element.bounds.IsValid()) {
        Log::Warning(navigation::LogNavigation,
                     "Navigation element #{Slot} has non-finite bounds; it is left out of the "
                     "nav element index",
                     handle.slot);
        (void)index.Remove(handle);
        return Result<void>::Success();
    }

    return index.Set(handle, element);
}

// 좌표 순서((y, x))다.
bool CoordBefore(const NavTileCoord& a, const NavTileCoord& b) noexcept {
    return a.y != b.y ? a.y < b.y : a.x < b.x;
}

// 대기 tile 하나의 형상을 geometry에 모은다(CollectElementsInBox). 게임 스레드에서 부른다(worker
// job은 모은 형상을 소유한다 — 4.10절 NV4b). link는 link 표에서 입력 범위와 닿는 원소를 handle
// 순으로 더한다(6.3.2절).
Result<void> CollectPendingTile(World& world, const PhysicsSettings& physics,
                                const NavAreaTable& areas, const navigation::NavDynamicState& state,
                                const navigation::NavLinkTable& links, const NavMesh& navMesh,
                                NavTileCoord coord, Array<ObjectHandle>& handles,
                                NavCollectWarnings& warnings, NavGeometry& geometry) noexcept {
    Result<Box<double>> range = NavMeshBuilder::TileInputBounds(navMesh, coord);
    if (!range) {
        return Result<void>::Failure(range.Error());
    }

    if (Result<void> collected = navigation::CollectElementsInBox(
            world, physics, areas, state, range.Value(), handles, warnings, geometry);
        !collected) {
        return collected;
    }

    return navigation::AppendTableLinks(links, &range.Value(), nullptr, geometry);
}

// 대기 tile 하나를 게임 스레드에서 다시 짓는다(동기 경로 — 모으기 → tile 짓기).
Result<NavTileData> BuildPendingTile(World& world, const PhysicsSettings& physics,
                                     const NavAreaTable& areas,
                                     const navigation::NavDynamicState& state,
                                     const navigation::NavLinkTable& links, const NavMesh& navMesh,
                                     NavTileCoord coord, Array<ObjectHandle>& handles,
                                     NavCollectWarnings& warnings) noexcept {
    NavGeometry geometry;
    if (Result<void> collected = CollectPendingTile(world, physics, areas, state, links, navMesh,
                                                    coord, handles, warnings, geometry);
        !collected) {
        return Result<NavTileData>::Failure(collected.Error());
    }

    return NavMeshBuilder::BuildTile(navMesh, coord, geometry);
}

// 입력 오류로 다시 짓지 못한 tile Warning이다(그 tile은 이전 것).
void WarnTileSkipped(NavTileCoord coord, usize agent, ErrorCode error) noexcept {
    Log::Warning(navigation::LogNavigation,
                 "Navmesh tile ({X}, {Y}) of supported agent {Index} was not rebuilt: {Error}; "
                 "keeping the previous tile",
                 coord.x, coord.y, agent, ErrorCodeName(error));
}

// 할당 실패로 다음 Tick에 다시 짓는 tile Warning이다.
void WarnTileOutOfMemory(NavTileCoord coord, usize agent) noexcept {
    Log::Warning(navigation::LogNavigation,
                 "Navmesh tile ({X}, {Y}) of supported agent {Index} ran out of memory; retrying "
                 "on the next tick",
                 coord.x, coord.y, agent);
}

// 좌표를 대기에 다시 넣는다(이미 있으면 그대로 — 새로 넣으면 다음 정렬 대상). 할당 실패면 거짓.
bool RequeueTile(navigation::NavPendingTiles& pending, NavTileCoord coord) noexcept {
    const uint64 key = navigation::PendingTileKey(coord);
    if (pending.queued.Contains(key)) {
        return true;
    }

    if (!pending.queued.Add(key)) {
        return false;
    }

    if (!pending.queue.TryPushBack(navigation::NavPendingTile{coord, pending.nextSequence++})) {
        (void)pending.queued.Erase(key);
        return false;
    }

    pending.needsSort = true;
    return true;
}

// task가 끝났는지(terminal)다. 상태를 읽지 못하면(빈 handle) 끝난 것으로 본다.
bool TaskFinished(const WorkerTaskHandle& handle, WorkerTaskState& state) noexcept {
    Result<WorkerTaskStatus> status = handle.Status();
    if (!status) {
        state = WorkerTaskState::Cancelled;
        return true;
    }

    state = status.Value().state;
    return state == WorkerTaskState::Succeeded || state == WorkerTaskState::Failed ||
           state == WorkerTaskState::Cancelled;
}

// worker job 몸체다(4.10절 NV4b — 문맥 사본으로 짓고 결과를 job에 쓴다).
void RunTileJob(navigation::NavTileJob& job) noexcept {
    if (job.hooks != nullptr && job.hooks->beforeBuild != nullptr) {
        job.hooks->beforeBuild(job.hooks->context);
    }

    Result<NavTileData> built = NavMeshBuilder::BuildTile(job.context, job.coord, job.geometry);
    if (built) {
        job.data = Move(built.Value());
    } else {
        job.error = built.Error();
    }
}

template <class T>
const T* FindRegisteredSettings(World& world) noexcept {
    if (config::ConfigContext* context = world.Settings(); context != nullptr) {
        return static_cast<const T*>(context->FindSettings(GeneratedType<T>::Id()));
    }

    return nullptr;
}

// project area 이름을 World pool에 문자열로 다시 넣는다(설정 문맥 pool이 다를 때 — World 쪽
// Name(장애물·volume·질의 filter)이 project area를 찾게). renamed는 NavMaxProjectAreas개 자리다.
Result<Span<const NavAreaDefinition>> ReinternAreaNames(Span<const NavAreaDefinition> project,
                                                        NamePool& from, NamePool& to,
                                                        NavAreaDefinition* renamed) noexcept {
    if (project.Size() > NavMaxProjectAreas) {
        return Result<Span<const NavAreaDefinition>>::Success(project);
    }

    for (usize i = 0; i < project.Size(); ++i) {
        renamed[i] = project[i];
        Result<Name> interned = navigation::ReinternName(from, to, project[i].name);
        if (!interned) {
            return Result<Span<const NavAreaDefinition>>::Failure(interned.Error());
        }

        renamed[i].name = interned.Value();
    }

    return Result<Span<const NavAreaDefinition>>::Success(
        Span<const NavAreaDefinition>(renamed, project.Size()));
}

// 설정 area로 표를 만든다. 이름은 World registry pool로 해석한다 — 설정 문맥 pool이 다르면 project
// area 이름을 World pool에 다시 넣는다(agent 이름은 AdoptAgentNames). World pool이 없으면 이름으로
// 찾을 수 없다(Warning — 번호로 쓰는 기본 area만). 설정 area가 표를 만들지 못하면 기본 area만 쓴다.
Result<NavAreaTable> CreateAreaTable(World& world, const NavigationSettings* settings) noexcept {
    NamePool* worldNames = world.Objects().Names();
    const config::ConfigContext* context = world.Settings();
    NamePool* settingsNames = context != nullptr ? context->Names() : nullptr;
    Span<const NavAreaDefinition> project =
        settings != nullptr ? settings->areas.View() : Span<const NavAreaDefinition>();
    NavAreaDefinition renamed[NavMaxProjectAreas];
    if (worldNames == nullptr) {
        Log::Warning(navigation::LogNavigation,
                     "The world object registry has no name pool; navigation areas cannot be "
                     "found by name");
    } else if (settingsNames != nullptr && settingsNames != worldNames) {
        Log::Debug(navigation::LogNavigation,
                   "The settings context uses a different name pool from the world object "
                   "registry; navigation names are interned again in the world pool");
        Result<Span<const NavAreaDefinition>> reinterned =
            ReinternAreaNames(project, *settingsNames, *worldNames, renamed);
        if (!reinterned) {
            if (reinterned.Error() == ErrorCode::OutOfMemory) {
                return Result<NavAreaTable>::Failure(reinterned.Error());
            }

            Log::Warning(navigation::LogNavigation,
                         "Navigation settings area names could not be read ({Error}); using the "
                         "built-in areas only",
                         ErrorCodeName(reinterned.Error()));
            return NavAreaTable::Create(worldNames, Span<const NavAreaDefinition>());
        }

        project = reinterned.Value();
    }

    Result<NavAreaTable> table = NavAreaTable::Create(worldNames, project);
    if (table || project.IsEmpty() || table.Error() == ErrorCode::OutOfMemory) {
        return table;
    }

    Log::Warning(navigation::LogNavigation,
                 "Navigation settings areas were rejected ({Error}); using the built-in areas only",
                 ErrorCodeName(table.Error()));
    return NavAreaTable::Create(worldNames, Span<const NavAreaDefinition>());
}

// coord에 tile이 있는지다.
bool TileExistsAt(const NavMesh& navMesh, NavTileCoord coord) noexcept {
    const NavMesh::State* state = NavMeshInternal::StateOf(navMesh);
    return state != nullptr && state->mesh != nullptr &&
           state->mesh->getTileRefAt(coord.x, coord.y, 0) != 0;
}

// 요소 하나를 다시 모아 값을 만든다(등록·값 바뀜, localBounds가 없거나 scale이 바뀐 이동). 오류:
// 수집 오류(OutOfMemory).
Result<navigation::NavIndexedElement> CollectElement(World& world, const NavAreaTable& areas,
                                                     const PrimitiveComponent& primitive,
                                                     NavKind kind,
                                                     NavCollectWarnings& warnings) noexcept {
    const PhysicsSettings physics = WorldPhysicsSettings(world);
    const ObjectHandle handle = primitive.Handle();
    NavGeometry geometry;
    NavCollectedRange range = BeginRange(handle, geometry);
    if (Result<void> collected = CollectNavElements(
            world, physics, areas, Span<const ObjectHandle>(&handle, 1), geometry, &warnings);
        !collected) {
        return Result<navigation::NavIndexedElement>::Failure(collected.Error());
    }

    EndRange(range, geometry);
    return Result<navigation::NavIndexedElement>::Success(
        MakeElement(primitive, kind, geometry, range));
}

// 채우다 만 색인을 끈다. 고정 범위가 아직 옮기지 않은 형상을 가리키지 않게 함께 비운다.
void DropIndex(navigation::NavDynamicState& state) noexcept {
    state.index.Deactivate();
    state.frozenIndex.Deactivate();
    state.frozenRanges.Clear();
}

// 색인을 비우고 전체 빌드의 수집 범위(ranges — 수집 순)로 다시 채운다. 표지도 다시 맞춘다
// (navigation system을 늦게 꽂아 어긋난 표지 — 4.10절 NV4a1). 영역·대기를 비운다.
// DynamicModifiersOnly의 형상은 고정 색인·범위로 간다(geometry는 부른 쪽이 빌드 뒤 frozenGeometry로
// 옮긴다).
Result<void> FillIndex(World& world, NavRuntimeGeneration generation,
                       navigation::NavDynamicState& state, Span<const NavCollectedRange> ranges,
                       const NavGeometry& geometry) noexcept {
    state.dirtyAreas.Clear();
    for (navigation::NavPendingTiles& pending : state.pending) {
        pending.Clear();
    }

    state.boundsChanged = false;
    state.boundsRebuildScheduled = false;
    state.boundsRebuildRemaining = 0.0;
    state.frozenRanges.Clear();
    state.frozenByLevel.Clear();
    state.frozenGeometry = NavGeometry();
    state.frozenGarbage = 0;
    state.frozenHeightfieldGarbage = 0;
    state.frozenInstancedGarbage = 0;
    state.geometryPending = false;
    state.relevantPending.Clear();
    state.frozenIndex.Deactivate();
    const bool freezes = generation == NavRuntimeGeneration::DynamicModifiersOnly;
    if (Result<void> activated = state.index.Activate(); !activated) {
        return activated;
    }

    if (freezes) {
        if (Result<void> activated = state.frozenIndex.Activate(); !activated) {
            state.index.Deactivate();
            return activated;
        }
    }

    for (const NavCollectedRange& range : ranges) {
        Result<void> placed = Result<void>::Success();
        (void)world.With<PrimitiveComponent>(
            range.handle, [&](PrimitiveComponent& primitive) noexcept {
                if (!primitive.IsRegistered()) {
                    return;
                }

                const NavKind kind = ClassifyElement(primitive);
                primitive.SetNavigationTrackTag(TrackTagOf(generation, kind));
                // link는 link 표가 쥔다(6.3.2절).
                if (kind == NavKind::None || kind == NavKind::Link) {
                    return;
                }

                const navigation::NavIndexedElement element =
                    MakeElement(primitive, kind, geometry, range);
                if (!freezes || kind != NavKind::Geometry) {
                    placed = PlaceElement(state.index, range.handle, element);
                    return;
                }

                if (!range.HasSurface()) {
                    return;
                }

                placed = PlaceElement(state.frozenIndex, range.handle, element);
                if (placed && state.frozenIndex.Find(range.handle) != nullptr) {
                    if (auto inserted =
                            state.frozenRanges.Insert(range.handle, range.FrozenRange());
                        !inserted) {
                        placed = Result<void>::Failure(inserted.Error());
                    }
                }
            });
        // nav 관여 컴포넌트는 낸 modifier가 있으면 색인에 넣는다(2.7.1절).
        (void)world.With<NavRelevantComponent>(
            range.handle, [&](NavRelevantComponent& relevant) noexcept {
                const navigation::NavIndexedElement element = MakeModifierElement(geometry, range);
                if (!relevant.IsRegistered() || element.kind == NavKind::None) {
                    return;
                }

                placed = PlaceElement(state.index, range.handle, element);
            });
        if (!placed) {
            DropIndex(state);
            return placed;
        }
    }

    return Result<void>::Success();
}

// nav 관여 컴포넌트 하나가 낸 modifier의 색인 값이다. 낸 것이 없으면 종류가 None이다(2.7.1절).
Result<navigation::NavIndexedElement>
CollectRelevantElement(World& world, const NavAreaTable& areas, ObjectHandle handle,
                       NavCollectWarnings& warnings) noexcept {
    const PhysicsSettings physics = WorldPhysicsSettings(world);
    NavGeometry geometry;
    NavCollectedRange range = BeginRange(handle, geometry);
    if (Result<void> collected = CollectNavElements(
            world, physics, areas, Span<const ObjectHandle>(&handle, 1), geometry, &warnings);
        !collected) {
        return Result<navigation::NavIndexedElement>::Failure(collected.Error());
    }

    EndRange(range, geometry);
    return Result<navigation::NavIndexedElement>::Success(MakeModifierElement(geometry, range));
}

// 다시 모을 nav 관여 컴포넌트 하나와 합친 통지다.
struct PendingRelevant {
    ObjectHandle component;
    navigation::NavNoticeOrigin origin;
};

// invoker가 agent를 고르는지다(bit i가 설정 agent i).
bool InvokerSupportsAgent(const NavInvokerSettings& settings, usize agent) noexcept {
    return agent < NavMaxSupportedAgents && ((settings.supportedAgents >> agent) & 1u) != 0;
}

// invoker actor의 위치(root component의 월드 위치 — UE actor 위치)다. actor가 없거나 파괴
// 요청됐거나 root가 없으면 실패다.
Result<Vec3d> InvokerLocation(World& world, ObjectHandle actor) noexcept {
    if (world.IsPendingDestroy(actor)) {
        return Result<Vec3d>::Failure(ErrorCode::NotFound);
    }

    Result<ObjectHandle> root =
        world.With<Actor>(actor, [](Actor& owner) noexcept { return owner.RootComponent(); });
    if (!root || root.Value().IsNull()) {
        return Result<Vec3d>::Failure(ErrorCode::NotFound);
    }

    return world.With<SceneComponent>(
        root.Value(), [](SceneComponent& scene) noexcept { return scene.WorldLocation(); });
}

// invoker 하나의 생성·유지 범위 tile 열쇠를 더한다(UE ARecastNavMesh::UpdateActiveTiles —
// RecastNavMesh.cpp:4683–4716). rel = 원점 − invoker이고 tile 중심은 rel 공간에서 t × 폭 + 폭 / 2다
// (Rocks tile 축이 rel과 같은 방향). 살피는 범위는 경계 tile 외접 범위와 먼저 교집합하고(4.10절
// NV4c 리뷰 M4) 경계 tile 범위 밖 좌표는 넣지 않는다(차이 23). 오류: OutOfMemory.
Result<void> ScanInvoker(const NavTileBuildContext& context, const NavTileRange& bounds,
                         const navigation::NavInvokerSample& sample, HashSet<uint64>& generate,
                         HashSet<uint64>& keep) noexcept {
    const double width = context.TileWidth();
    const Vec3d origin = context.Origin();
    const double relX = origin.x - sample.location.x;
    const double relY = origin.y - sample.location.y;
    const double removal = sample.settings.removalRadius;
    const double minX =
        math::Max(math::Floor((relX - removal) / width), static_cast<double>(bounds.first.x));
    const double maxX =
        math::Min(math::Ceil((relX + removal) / width), static_cast<double>(bounds.last.x));
    const double minY =
        math::Max(math::Floor((relY - removal) / width), static_cast<double>(bounds.first.y));
    const double maxY =
        math::Min(math::Ceil((relY + removal) / width), static_cast<double>(bounds.last.y));
    if (minX > maxX || minY > maxY) {
        return Result<void>::Success();
    }

    const double half = width * math::Sqrt(2.0) * 0.5;
    const double keepSquared = (half + removal) * (half + removal);
    const double generateSquared =
        (half + sample.settings.generationRadius) * (half + sample.settings.generationRadius);
    for (int32 y = static_cast<int32>(minY); y <= static_cast<int32>(maxY); ++y) {
        for (int32 x = static_cast<int32>(minX); x <= static_cast<int32>(maxX); ++x) {
            const NavTileCoord coord{x, y};
            if (!context.IsBoundsTile(coord)) {
                continue;
            }

            const double dx = static_cast<double>(x) * width + width * 0.5 - relX;
            const double dy = static_cast<double>(y) * width + width * 0.5 - relY;
            const double distance = dx * dx + dy * dy;
            if (distance >= keepSquared) {
                continue;
            }

            const uint64 key = navigation::PendingTileKey(coord);
            if (!keep.Add(key) || (distance < generateSquared && !generate.Add(key))) {
                return Result<void>::Failure(ErrorCode::OutOfMemory);
            }
        }
    }

    return Result<void>::Success();
}

// 대기 집합에서 빠진 좌표를 대기열에서 지운다(차례는 지킨다).
void DropUnqueuedTiles(navigation::NavPendingTiles& pending) noexcept {
    usize kept = 0;
    for (usize i = 0; i < pending.queue.Size(); ++i) {
        if (pending.queued.Contains(navigation::PendingTileKey(pending.queue[i].coord))) {
            pending.queue[kept++] = pending.queue[i];
        }
    }

    (void)pending.queue.TryResize(kept);
}

} // namespace

NavigationWorldSubsystem::NavigationWorldSubsystem(Allocator& allocator) noexcept
    : agents_(allocator), navMeshes_(allocator), mapSettings_(allocator), overrides_(allocator),
      newOverrides_(allocator), waitingSettings_(allocator), invokers_(allocator),
      relevantOwners_(allocator) {
}

Result<void>
NavigationWorldSubsystem::RegisterNavigationInvoker(ObjectHandle actor,
                                                    const NavInvokerSettings& settings) noexcept {
    if (world_ == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    // 이 World의 살아 있는 Actor만 받는다(UE는 AActor& — 계약 위반을 갱신이 조용히 지우지 않게,
    // 4.10절 NV4c 리뷰 L2).
    if (actor.IsNull() || world_->IsPendingDestroy(actor) ||
        !world_->With<Actor>(actor, [](Actor&) noexcept {})) {
        Log::Warning(navigation::LogNavigation,
                     "Navigation invoker rejected: #{Slot} is not a live actor of this world",
                     actor.slot);
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (!NavInvokerRadiusValid(settings.generationRadius) ||
        !NavInvokerRadiusValid(settings.removalRadius)) {
        Log::Warning(navigation::LogNavigation,
                     "Navigation invoker rejected: a radius is not finite, negative or above {Max} "
                     "cm (generation {Generation} cm, removal {Removal} cm)",
                     NavInvokerMaxRadius, settings.generationRadius, settings.removalRadius);
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // UE Clamp(TileRemovalRadius, TileGenerationRadius, BIG_NUMBER) 규칙이다(계약에 적힌 정규화).
    NavInvokerSettings value = settings;
    if (value.removalRadius < value.generationRadius) {
        Log::Debug(navigation::LogNavigation,
                   "Navigation invoker #{Slot} removal radius {Removal} cm is below its generation "
                   "radius; using {Generation} cm",
                   actor.slot, value.removalRadius, value.generationRadius);
        value.removalRadius = value.generationRadius;
    }

    if (auto stored = invokers_.InsertOrAssign(actor, InvokerEntry{value, false}); !stored) {
        return Result<void>::Failure(stored.Error());
    }

    LogInvokerMode();
    return Result<void>::Success();
}

void NavigationWorldSubsystem::UnregisterNavigationInvoker(ObjectHandle actor) noexcept {
    (void)invokers_.Erase(actor);
}

bool NavigationWorldSubsystem::IsTileActive(usize agent, NavTileCoord coord) const noexcept {
    return dynamic_ && agent < dynamic_->pending.Size() &&
           dynamic_->pending[agent].active.Contains(navigation::PendingTileKey(coord));
}

usize NavigationWorldSubsystem::ActiveTileCount(usize agent) const noexcept {
    return dynamic_ && agent < dynamic_->pending.Size() ? dynamic_->pending[agent].active.Count()
                                                        : 0;
}

void NavigationWorldSubsystem::LogInvokerMode() noexcept {
    if (activeTiles_ || invokerModeLogged_ || !HasNavigation()) {
        return;
    }

    // 이유별 문구다(4.10절 NV4c 리뷰 L2 — Editor World는 의도한 차이 24라 Info).
    invokerModeLogged_ = true;
    if (world_->Kind() == WorldKind::Editor && generateOnlyAroundInvokers_) {
        Log::Info(navigation::LogNavigation,
                  "Editor worlds build the whole navmesh; navigation invokers only order pending "
                  "navmesh tiles here");
    } else if (runtimeGeneration_ == NavRuntimeGeneration::Static) {
        Log::Warning(navigation::LogNavigation,
                     "Navigation invokers are registered but runtimeGeneration is Static (project "
                     "settings, or strictlyStatic of the map); they have no effect");
    } else {
        Log::Warning(navigation::LogNavigation,
                     "Navigation invokers are registered but generateOnlyAroundInvokers is off; "
                     "they only order pending navmesh tiles");
    }
}

void NavigationWorldSubsystem::UpdateInvokers() noexcept {
    navigation::NavDynamicState& state = *dynamic_;
    if (state.worldTime < state.nextInvokerUpdate) {
        return;
    }

    state.nextInvokerUpdate = state.worldTime + invokerUpdateInterval_;

    // 위치를 읽는다. 없는 actor는 뺀다(UE GetLocation 거짓 → RemoveCurrent, 로그 없음).
    World& world = *world_;
    state.invokerSamples.Clear();
    Array<ObjectHandle> gone(NavigationAllocator());
    bool failed = false;
    for (auto [actor, entry] : invokers_) {
        Result<Vec3d> location = InvokerLocation(world, actor);
        if (!location) {
            failed = !gone.TryPushBack(actor) || failed;
            continue;
        }

        // 비유한 위치는 그 갱신에서 건너뛴다(invoker마다 처음 한 번 Warning — 리뷰 L3).
        const Vec3d& at = location.Value();
        if (!math::IsFinite(at.x) || !math::IsFinite(at.y) || !math::IsFinite(at.z)) {
            if (!entry.warnedLocation) {
                Log::Warning(navigation::LogNavigation,
                             "Navigation invoker #{Slot} has a non-finite location; it is skipped "
                             "until its location is finite",
                             actor.slot);
                entry.warnedLocation = true;
            }

            continue;
        }

        failed =
            !state.invokerSamples.TryPushBack(navigation::NavInvokerSample{at, entry.settings}) ||
            failed;
    }

    for (const ObjectHandle actor : gone) {
        (void)invokers_.Erase(actor);
    }

    if (failed) {
        RequestFullRebuild("navigation invokers", ErrorCode::OutOfMemory);
        return;
    }

    if (activeTiles_) {
        UpdateActiveTiles();
    }
}

bool NavigationWorldSubsystem::RequeueKeptTiles(uint64 replaced) noexcept {
    Array<NavTileCoord> coords(NavigationAllocator());
    for (usize agent = 0; agent < navMeshes_.Size(); ++agent) {
        navigation::NavPendingTiles& pending = dynamic_->pending[agent];
        if (((replaced >> agent) & 1u) != 0 || !navMeshes_[agent].IsValid()) {
            continue;
        }

        coords.Clear();
        if (activeTiles_) {
            for (const uint64 key : pending.active) {
                if (!coords.TryPushBack(navigation::PendingTileCoord(key))) {
                    return false;
                }
            }

            algo::Sort(coords.View(), &CoordBefore);
        } else if (StreamsCells(agent)) {
            if (!ListChangedTiles(agent, coords)) {
                return false;
            }
        } else if (Result<void> listed =
                       NavMeshBuilder::AppendBoundsTiles(navMeshes_[agent], coords);
                   !listed) {
            return false;
        }

        for (const NavTileCoord coord : coords) {
            if (!RequeueTile(pending, coord)) {
                return false;
            }
        }
    }

    return true;
}

void NavigationWorldSubsystem::UpdateActiveTiles() noexcept {
    navigation::NavDynamicState& state = *dynamic_;
    HashSet<uint64> generate(NavigationAllocator());
    HashSet<uint64> keep(NavigationAllocator());
    Array<NavTileCoord> removed(NavigationAllocator());
    Array<NavTileCoord> added(NavigationAllocator());
    Array<NavTileData> empties(NavigationAllocator());
    const NavGeometry nothing;
    for (usize agent = 0; agent < navMeshes_.Size(); ++agent) {
        navigation::NavPendingTiles& pending = state.pending[agent];
        NavMesh& navMesh = navMeshes_[agent];
        if (!navMesh.IsValid()) {
            pending.active.Clear();
            continue;
        }

        const NavTileBuildContext* context = TileContext(agent);
        if (context == nullptr) {
            // 문맥을 잡지 못했다(Warning) — 다음 Tick에 다시 센다.
            state.nextInvokerUpdate = state.worldTime;
            continue;
        }

        generate.Clear();
        keep.Clear();
        removed.Clear();
        added.Clear();
        empties.Clear();
        NavTileRange bounds;
        bool failed = false;
        if (context->BoundsTileRange(bounds)) {
            for (const navigation::NavInvokerSample& sample : state.invokerSamples) {
                if (InvokerSupportsAgent(sample.settings, agent) &&
                    !ScanInvoker(*context, bounds, sample, generate, keep)) {
                    failed = true;
                    break;
                }
            }
        }

        // 새 집합 = 생성 ∪ (이전 ∩ 유지)다: 빠진 좌표 = 이전 − 유지, 더한 좌표 = 생성 − 이전(UE와
        // 같다 — 생성 범위는 유지 범위 안이다).
        for (const uint64 key : pending.active) {
            if (!failed && !keep.Contains(key)) {
                failed = !removed.TryPushBack(navigation::PendingTileCoord(key));
            }
        }

        for (const uint64 key : generate) {
            if (!failed && !pending.active.Contains(key)) {
                failed = !added.TryPushBack(navigation::PendingTileCoord(key));
            }
        }

        // 할당 실패는 같은 Tick에 바로 돌아가고 다음 Tick Rebuild가 job·대기·집합을 모두 비운다(그
        // 사이 대기열·집합이 어긋나도 쓰지 않는다 — 아래 실패 경로도 같다).
        if (failed) {
            RequestFullRebuild("active navmesh tiles", ErrorCode::OutOfMemory);
            return;
        }

        algo::Sort(removed.View(), &CoordBefore);
        algo::Sort(added.View(), &CoordBefore);

        // 빠진 좌표는 대기에서 빼고 빈 tile 묶음으로 지운다(UE RemoveTiles — 없는 tile만이면 판은
        // 그대로). 짓는 중 결과는 거둘 때 버린다.
        bool dropped = false;
        for (const NavTileCoord coord : removed) {
            const uint64 key = navigation::PendingTileKey(coord);
            (void)pending.active.Erase(key);
            dropped = pending.queued.Erase(key) || dropped;
            Result<NavTileData> tile = NavMeshBuilder::BuildTile(navMesh, coord, nothing);
            if (!tile || !empties.TryPushBack(Move(tile.Value()))) {
                RequestFullRebuild("active navmesh tiles",
                                   tile ? ErrorCode::OutOfMemory : tile.Error());
                return;
            }
        }

        if (dropped) {
            DropUnqueuedTiles(pending);
        }

        if (!empties.IsEmpty()) {
            const usize count = empties.Size();
            if (Result<void> committed = NavMeshBuilder::CommitTiles(navMesh, empties.View());
                !committed) {
                RequestFullRebuild("tile commit", committed.Error());
                return;
            }

            tileRebuildCount_ += count;
        }

        // 더한 좌표는 대기에 넣는다(UE ReAddTiles — 정렬은 이번 Tick).
        for (const NavTileCoord coord : added) {
            if (!pending.active.Add(navigation::PendingTileKey(coord)) ||
                !RequeueTile(pending, coord)) {
                RequestFullRebuild("active navmesh tiles", ErrorCode::OutOfMemory);
                return;
            }
        }
    }
}

usize NavigationWorldSubsystem::PendingTileCount() const noexcept {
    usize count = 0;
    if (dynamic_) {
        for (const navigation::NavPendingTiles& pending : dynamic_->pending) {
            count += pending.queue.Size();
        }
    }

    return count;
}

usize NavigationWorldSubsystem::PendingNavRelevantCount() const noexcept {
    return dynamic_ ? dynamic_->relevantPending.Count() : 0;
}

usize NavigationWorldSubsystem::RunningTileJobCount() const noexcept {
    return dynamic_ ? dynamic_->jobs.Size() : 0;
}

bool NavigationWorldSubsystem::IsTilePending(usize agent, NavTileCoord coord) const noexcept {
    return dynamic_ && agent < dynamic_->pending.Size() &&
           dynamic_->pending[agent].queued.Contains(navigation::PendingTileKey(coord));
}

bool NavigationWorldSubsystem::IsTileBuilding(usize agent, NavTileCoord coord) const noexcept {
    return dynamic_ && agent < dynamic_->pending.Size() &&
           dynamic_->pending[agent].building.Contains(navigation::PendingTileKey(coord));
}

void NavigationWorldSubsystem::WaitForTileJobs() noexcept {
    if (!dynamic_) {
        return;
    }

    for (const UniquePtr<navigation::NavTileJob>& job : dynamic_->jobs) {
        (void)job->handle.Wait();
    }
}

Result<void>
NavigationWorldSubsystem::SetNavigationSeedLocations(Span<const Vec3d> seeds) noexcept {
    if (!dynamic_) {
        return Result<void>::Success();
    }

    Array<Vec3d> copy(NavigationAllocator());
    if (!copy.TryAppend(seeds)) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    dynamic_->seeds = Move(copy);
    return Result<void>::Success();
}

NavigationWorldSubsystem::~NavigationWorldSubsystem() = default;

WorldSubsystemType NavigationWorldSubsystem::Type() noexcept {
    WorldSubsystemType type;
    type.key = SubsystemKeyOf<NavigationWorldSubsystem>();
    type.name = "Navigation";
    type.create = [](Allocator& allocator) noexcept -> Result<UniquePtr<WorldSubsystem>> {
        auto created = UniquePtr<NavigationWorldSubsystem>::TryMake(allocator, allocator);
        if (!created) {
            return Result<UniquePtr<WorldSubsystem>>::Failure(created.Error());
        }

        return Result<UniquePtr<WorldSubsystem>>::Success(
            UniquePtr<WorldSubsystem>(Move(created.Value())));
    };
    // 디버그 표시 공급자를 등록하므로 있으면 먼저 초기화하고 나중에 정리한다(9.5절).
    static const SubsystemKey debugDisplays[] = {SubsystemKeyOf<LineBatchSubsystem>(),
                                                 SubsystemKeyOf<DebugTextSubsystem>()};
    type.optionalDependencies = Span<const SubsystemKey>(debugDisplays);
    type.shouldCreate = &WantsNavigation;
    return type;
}

Result<void> NavigationWorldSubsystem::Initialize(World& world) noexcept {
    // 설정 문맥의 값을 쓰고, 없거나 agent가 비면 기본 agent 하나다. 문맥은 Validate 훅을 통과한
    // 값만 게시한다(어긴 층은 얹을 때 거부한다).
    agents_.Clear();
    skipHeightCheck_ = false;
    const NavigationSettings* settings = FindRegisteredSettings<NavigationSettings>(world);
    Result<NavAreaTable> areas = CreateAreaTable(world, settings);
    if (!areas) {
        return Result<void>::Failure(areas.Error());
    }

    areas_ = areas.Value();
    if (settings != nullptr) {
        if (auto copied = agents_.TryAppend(settings->supportedAgents.View()); !copied) {
            return copied;
        }

        skipHeightCheck_ = settings->skipAgentHeightCheckWhenPickingNavData;
    }

    // Editor World는 편집을 따라가야 하므로 늘 Dynamic이다(UE 편집기 자동 갱신).
    ignoredChangeLogged_ = false;
    buildRetrying_ = false;
    collectWarnings_.Clear();
    projectGeneration_ = world.Kind() == WorldKind::Editor ? NavRuntimeGeneration::Dynamic
                         : settings != nullptr             ? settings->runtimeGeneration
                                                           : NavRuntimeGeneration::Static;
    allowClientSideNavigation_ = settings != nullptr && settings->allowClientSideNavigation;
    // 큰 영역 Warning은 Game·Tryout World만이다(UE GameMode — 편집은 큰 영역이 흔하다).
    dirtyAreaWarningSize_ = settings != nullptr && BuildsOnBeginPlay(world.Kind())
                                ? settings->dirtyAreaWarningSizeThreshold
                                : 0.0;
    maxTileJobs_ =
        settings != nullptr ? settings->maxSimultaneousTileJobs : NavDefaultMaxSimultaneousTileJobs;
    maxStreamedTiles_ =
        settings != nullptr ? settings->maxStreamedTilesPerTick : NavDefaultMaxStreamedTilesPerTick;
    playing_ = false;
    // 활성 tile 모드는 Game·Tryout World의 실행 중 갱신만이다(4.10절 NV4c — Editor는 전체, 차이
    // 24).
    invokers_.Clear();
    invokerModeLogged_ = false;
    generateOnlyAroundInvokers_ = settings != nullptr && settings->generateOnlyAroundInvokers;
    invokerUpdateInterval_ = settings != nullptr ? settings->activeTilesUpdateInterval
                                                 : NavDefaultActiveTilesUpdateInterval;
    if (generateOnlyAroundInvokers_ && projectGeneration_ == NavRuntimeGeneration::Static) {
        Log::Warning(navigation::LogNavigation,
                     "generateOnlyAroundInvokers needs a runtimeGeneration other than Static; "
                     "building the whole navmesh");
    }

    if (agents_.IsEmpty()) {
        if (auto added = agents_.TryPushBack(NavAgentConfig{}); !added) {
            return added;
        }
    }

    if (Result<void> named = AdoptAgentNames(world); !named) {
        return named;
    }

    ResetMapSettings();

    navMeshes_.Clear();
    if (!navMeshes_.TryReserve(agents_.Size())) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    for (usize i = 0; i < agents_.Size(); ++i) {
        (void)navMeshes_.TryPushBack(NavMesh());
    }

    // link 표는 모든 갱신 방식이 쓴다(시작 빌드 — 6.3.2절).
    auto madeLinks = UniquePtr<navigation::NavLinkTable>::TryMake(NavigationAllocator());
    if (!madeLinks) {
        return Result<void>::Failure(madeLinks.Error());
    }

    links_ = Move(madeLinks.Value());
    auto madeLedger = UniquePtr<navigation::NavLevelLedger>::TryMake(NavigationAllocator());
    if (!madeLedger) {
        return Result<void>::Failure(madeLedger.Error());
    }

    ledger_ = Move(madeLedger.Value());
    auto madeCustomLinks =
        UniquePtr<navigation::NavCustomLinkTable>::TryMake(NavigationAllocator());
    if (!madeCustomLinks) {
        return Result<void>::Failure(madeCustomLinks.Error());
    }

    customLinks_ = Move(madeCustomLinks.Value());
    auto madeWatches = UniquePtr<navigation::NavPathWatchList>::TryMake(NavigationAllocator());
    if (!madeWatches) {
        return Result<void>::Failure(madeWatches.Error());
    }

    watches_ = Move(madeWatches.Value());
    auto madePaths = UniquePtr<navigation::NavAsyncPathList>::TryMake(NavigationAllocator());
    if (!madePaths) {
        return Result<void>::Failure(madePaths.Error());
    }

    asyncPaths_ = Move(madePaths.Value());

    // 갱신 방식에 따라 갖는 것(색인·대기·레벨 데이터 상태)이다. 맵 설정은 맵을 읽은 뒤에
    // ApplyMapSettings가 더한다(12.5절).
    tileRebuildCount_ = 0;
    geometryBuilt_ = false;
    geometryFreezeCount_ = 0;
    dataRequeueRetrying_ = false;
    freezeRetrying_ = false;
    if (Result<void> configured = ConfigureGeneration(world, projectGeneration_); !configured) {
        return configured;
    }

    // crowd 관리자는 Game·Tryout World에서 crowd.enabled일 때 만들고 엔진 단계 CrowdUpdate에
    // 단다(7.6절 NV7b2 — 자리가 이미 있으면 Initialize 실패). world_는 아직 없으므로 관리자는
    // World를 직접 받는다.
    crowd_.Reset();
    const bool crowdEnabled = settings == nullptr || settings->crowd.enabled;
    if (crowdEnabled && BuildsOnBeginPlay(world.Kind())) {
        auto madeCrowd = navigation::NavCrowdManager::Create(*this, world);
        if (!madeCrowd) {
            return Result<void>::Failure(madeCrowd.Error());
        }

        if (auto staged = world.SetEngineStage(EngineStage::CrowdUpdate,
                                               &navigation::NavCrowdManager::RunStage,
                                               madeCrowd.Value().Get());
            !staged) {
            Log::Warning(navigation::LogNavigation,
                         "Navigation crowd needs the CrowdUpdate engine stage: {Error}",
                         ErrorCodeName(staged.Error()));
            return staged;
        }

        crowd_ = Move(madeCrowd.Value());
    }

    // 유효 WorldSettings가 바뀌면 맵 설정을 다시 읽는다(12.5절).
    if (auto listened = world.AddWorldSettingsListener(&OnWorldSettingsChanged, this); !listened) {
        DropCrowd(world);
        return listened;
    }

    const auto undo = [&]() noexcept {
        (void)world.RemoveWorldSettingsListener(&OnWorldSettingsChanged, this);
        DropCrowd(world);
    };
    if (auto plugged = world.SetNavigationSystem(this); !plugged) {
        undo();
        return plugged;
    }

    // 마지막 단계다. 실패한 Initialize는 Deinitialize를 받지 않으므로 건 것을 여기서 푼다.
    if (LineBatchSubsystem* lines = world.GetSubsystem<LineBatchSubsystem>()) {
        if (auto added = lines->AddSource(*this); !added) {
            (void)world.SetNavigationSystem(nullptr);
            undo();
            return added;
        }
    }

    if (DebugTextSubsystem* texts = world.GetSubsystem<DebugTextSubsystem>()) {
        if (auto added = texts->AddSource(*this); !added) {
            if (LineBatchSubsystem* lines = world.GetSubsystem<LineBatchSubsystem>()) {
                (void)lines->RemoveSource(*this);
            }

            (void)world.SetNavigationSystem(nullptr);
            undo();
            return added;
        }
    }

    debugDrawFailureLogged_ = false;
    world_ = &world;
    built_ = false;
    fullRebuildRequested_ = false;
    warnedUnknownName_ = false;
    warnedUnknownSize_ = false;
    return Result<void>::Success();
}

void NavigationWorldSubsystem::DropCrowd(World& world) noexcept {
    if (crowd_) {
        world.ClearEngineStage(EngineStage::CrowdUpdate);
        crowd_.Reset();
    }
}

void NavigationWorldSubsystem::OnWorldBeginPlay(World& world) noexcept {
    // 맵 설정은 여기까지만 받는다(12.5절 ND99). 이미 등록된 덮어쓰기는 짓기 전에 적용한다.
    ApplyMapSettings();
    if (BuildsOnBeginPlay(world.Kind()) && !overrides_.IsEmpty()) {
        ApplyOverrides(overrides_.View());
    }

    playing_ = true;
    if (!BuildsOnBeginPlay(world.Kind())) {
        return;
    }

    if (!HasNavigation()) {
        LogNavigationOff();
        ReleaseUnusedLevelBytes();
        return;
    }

    StartNavigation();
    ReleaseUnusedLevelBytes();
}

void NavigationWorldSubsystem::OnWorldEndPlay(World&) noexcept {
    // 게임이 끝난 World는 더 짓지 않는다(4.10절 NV4a3b — 정리 중 해제가 영역·Warning을 내지 않게).
    playing_ = false;
    built_ = false;
    startPending_ = false;
    fullRebuildRequested_ = false;
    invokers_.Clear();
    if (links_) {
        links_->pending.Clear();
    }

    ClearWatchedPaths("EndPlay");
    ClearAsyncPaths("EndPlay");
    // 줄에 남은 셀 tile은 붙이지도 떼지도 않는다(질의는 지금 navmesh로 한다).
    if (levelData_) {
        levelData_->cellWork.Clear();
    }

    if (crowd_) {
        crowd_->EndPlay();
    }

    if (!dynamic_) {
        return;
    }

    StopFollowingChanges();
}

void NavigationWorldSubsystem::StopFollowingChanges() noexcept {
    // 짓는 중 job은 기다려 버리고(4.10절 NV4b) seed·invoker 위치·활성 집합도 비운다.
    DiscardTileJobs();
    DropFollowedElements();
    navigation::NavDynamicState& state = *dynamic_;
    state.adoptingLevels.Clear();
    state.dirtyAreas.Clear();
    state.seeds.Clear();
    state.invokerSamples.Clear();
    for (navigation::NavPendingTiles& pending : state.pending) {
        pending.active.Clear();
    }

    state.boundsChanged = false;
    state.boundsRebuildScheduled = false;
}

void NavigationWorldSubsystem::DropFollowedElements() noexcept {
    if (!dynamic_) {
        return;
    }

    navigation::NavDynamicState& state = *dynamic_;
    state.index.Deactivate();
    state.frozenIndex.Deactivate();
    state.frozenRanges.Clear();
    state.frozenByLevel.Clear();
    state.frozenGeometry = NavGeometry();
    state.frozenGarbage = 0;
    state.frozenHeightfieldGarbage = 0;
    state.frozenInstancedGarbage = 0;
    state.geometryPending = false;
}

void NavigationWorldSubsystem::RetryOnNextTick(const char* when, ErrorCode error) noexcept {
    Log::Warning(navigation::LogNavigation,
                 "Navmesh build {When} failed: {Error}; retrying on the next tick",
                 StringView(when, strlen(when)), ErrorCodeName(error));
    built_ = true;
    fullRebuildRequested_ = true;
}

void NavigationWorldSubsystem::RequestFullRebuild(const char* reason, ErrorCode error) noexcept {
    Log::Warning(navigation::LogNavigation,
                 "Navmesh tile update failed ({Reason}: {Error}); rebuilding the navmesh of every "
                 "agent on the next tick",
                 StringView(reason, strlen(reason)), ErrorCodeName(error));
    fullRebuildRequested_ = true;
}

void NavigationWorldSubsystem::Deinitialize(World& world) noexcept {
    if (DebugTextSubsystem* texts = world.GetSubsystem<DebugTextSubsystem>()) {
        (void)texts->RemoveSource(*this);
    }

    if (LineBatchSubsystem* lines = world.GetSubsystem<LineBatchSubsystem>()) {
        (void)lines->RemoveSource(*this);
    }

    if (world_ != nullptr) {
        (void)world.RemoveWorldSettingsListener(&OnWorldSettingsChanged, this);
        (void)world.SetNavigationSystem(nullptr);
    }

    // crowd는 navmesh보다 먼저 지운다(Detour crowd가 navmesh 포인터를 쥔다).
    DropCrowd(world);
    if (dynamic_) {
        DiscardTileJobs();
    }

    ClearWatchedPaths("Deinitialize");
    // delegate 안에서 왔으면 목록은 부르기가 끝난 뒤 지운다(부르는 중인 관찰을 풀지 않는다).
    if (watches_ && !watches_->delivering) {
        watches_.Reset();
    }

    ClearAsyncPaths("Deinitialize");
    if (asyncPaths_ && !asyncPaths_->delivering) {
        asyncPaths_.Reset();
    }

    navMeshes_.Clear();
    agents_.Clear();
    areas_ = NavAreaTable();
    dynamic_.Reset();
    links_.Reset();
    customLinks_.Reset();
    // 쌓기·미상주 집합은 World 종료 때 레벨 떼기 없이 비운다(5.4절).
    levelData_.Reset();
    ledger_.Reset();
    playing_ = false;
    geometryBuilt_ = false;
    invokers_.Clear();
    relevantOwners_.Clear();
    activeTiles_ = false;
    ResetMapSettings();
    agentNames_ = nullptr;
    world_ = nullptr;
    buildCount_ = 0;
    tileRebuildCount_ = 0;
    built_ = false;
    fullRebuildRequested_ = false;
}

void NavigationWorldSubsystem::OnTick(World&, const TickContext& context) noexcept {
    // 비동기 경로 작업을 멈추고 끝난 결과를 전달한다(6.5절 ND31 — navmesh를 바꾸기 전).
    StopAsyncQueries();
    DeliverAsyncPaths();
    PollMapSettings(context.unscaledDeltaSeconds);
    if (startPending_) {
        // 새 주 Level의 Actor가 등록되었고, 그 덮어쓰기도 위에서 적용했다.
        startPending_ = false;
        StartNavigation();
        ReleaseUnusedLevelBytes();
    }

    // 이 레벨들의 Actor는 이미 시작했다. 더 기다려도 켜지지 않는 데이터를 알린다.
    if (playing_ && HasNavigation()) {
        WarnWaitingLevels();
    }

    PaintDirtyCustomLinks();
    DropGoneRetiredLevels();
    // 셀 tile을 정한 수만큼 붙이고 뗀다(8.6.1절). 0이면 줄에 남는 것이 없다.
    ProcessCellWork(static_cast<usize>(maxStreamedTiles_));
    TickNavMeshes(context);
    // 관찰과 비동기 경로 넘기기는 navmesh 갱신의 모든 경로 끝이다(6.4·6.5절 — 이른 return 포함).
    CheckWatchedPaths();
    SubmitAsyncPaths();
}

void NavigationWorldSubsystem::TickNavMeshes(const TickContext& context) noexcept {
    // 편입 창은 편입 다음 Tick 처음에 닫는다(5.5절 NV5d — 등록·배치 펼침은 그 프레임에 끝났다).
    if (dynamic_) {
        dynamic_->adoptingLevels.Clear();
    }

    if (!built_ || !HasNavigation()) {
        return;
    }

    // invoker 갱신 시각은 World 시간이다(일시정지·시간 배율을 따른다 — UE GetTimeSeconds).
    if (dynamic_) {
        dynamic_->worldTime += context.deltaSeconds;
        dynamic_->displayTime += context.unscaledDeltaSeconds;
    }

    // 지연 전체 다시 짓기는 일시정지·시간 배율과 상관없이 센다(편집기 끌기).
    if (dynamic_ && dynamic_->boundsRebuildScheduled) {
        dynamic_->boundsRebuildRemaining -= context.unscaledDeltaSeconds;
        if (dynamic_->boundsRebuildRemaining <= 0.0) {
            dynamic_->boundsRebuildScheduled = false;
            fullRebuildRequested_ = true;
        }
    }

    // 레벨 데이터가 붙어 있으면 다시 짓지 않고(Rebuild 거부) 색인을 다시 채워 모든 좌표를 다시
    // 짓는다(5.5절 NV5d).
    if (fullRebuildRequested_ && dynamic_ && AnyAgentCaptured()) {
        if (RequeueLevelDataTiles()) {
            fullRebuildRequested_ = false;
            if (dataRequeueRetrying_) {
                Log::Info(navigation::LogNavigation,
                          "Navmesh tiles of the level navigation data are queued again");
            }

            dataRequeueRetrying_ = false;
        } else if (!dataRequeueRetrying_) {
            dataRequeueRetrying_ = true;
            Log::Warning(navigation::LogNavigation,
                         "Navmesh tiles of the level navigation data could not be queued again "
                         "(OutOfMemory); retrying on the next tick");
        }

        return;
    }

    if (fullRebuildRequested_) {
        Log::Info(navigation::LogNavigation,
                  "Rebuilding the navmesh of every agent (navigation bounds or map settings "
                  "changed, or an update failed)");
        if (Result<void> built = Rebuild(); !built) {
            RetryOnNextTick("on tick", built.Error());
        }

        return;
    }

    if (!dynamic_ || !dynamic_->index.IsActive()) {
        return;
    }

    // link는 그 프레임 등록이 끝난 뒤 투영한다(6.3.2절 ND27 — dirty 처리 앞).
    ProjectPendingLinks();
    if (fullRebuildRequested_) {
        return;
    }

    // nav 관여 컴포넌트는 그 프레임 바뀜을 한 번에 모은다(2.7.1절 ND57 — dirty 처리 앞).
    ProcessPendingRelevant();
    if (fullRebuildRequested_) {
        return;
    }

    // invoker 갱신이 거두기 앞이라 빠진 좌표의 짓는 중 결과를 거두기가 버린다(4.10절 NV4c).
    UpdateInvokers();
    if (fullRebuildRequested_) {
        return;
    }

    // 끝난 job을 먼저 거둔다(같은 Tick에 낸 job이 끝났는지는 worker 속도에 달려 비결정적이다 —
    // 4.10절 NV4b). commit 실패는 다음 Tick 전체 다시 짓기다.
    HarvestTileJobs();
    if (fullRebuildRequested_) {
        return;
    }

    QueueDirtyTiles();
    // 데이터 모드의 첫 다시 짓기 앞에 형상을 고정한다(5.5절 NV5d — 실패는 다음 Tick에 다시).
    if (!fullRebuildRequested_ && dynamic_->geometryPending && PendingTileCount() > 0) {
        if (Result<void> frozen = FreezeWorldGeometry(); !frozen) {
            if (!freezeRetrying_) {
                freezeRetrying_ = true;
                Log::Warning(navigation::LogNavigation,
                             "Navigation geometry could not be frozen ({Error}); navmesh tiles "
                             "are rebuilt on a later tick",
                             ErrorCodeName(frozen.Error()));
            }

            dynamic_->index.Maintain();
            return;
        }

        freezeRetrying_ = false;
    }

    if (!fullRebuildRequested_) {
        SortPendingTiles();
        WorkerScheduler* scheduler = world_->GcScheduler();
        if (scheduler == nullptr || SubmitTileJobs(*scheduler)) {
            RebuildPendingTiles();
        }
    }

    dynamic_->index.Maintain();
}

void NavigationWorldSubsystem::QueueDirtyTiles() noexcept {
    navigation::NavDynamicState& state = *dynamic_;
    // 경계를 바꿨으면 agent마다 다시 지을 좌표다(agent i의 좌표는 boundsTileEnds[i - 1]부터
    // boundsTileEnds[i] 앞까지).
    Array<NavTileCoord> boundsTiles(NavigationAllocator());
    Array<usize> boundsTileEnds(NavigationAllocator());
    if (state.boundsChanged) {
        state.boundsChanged = false;
        if (state.boundsRebuildScheduled) {
            ScheduleBoundsRebuild("the navigation bounds changed again");
        } else {
            (void)ApplyBoundsChange(boundsTiles, boundsTileEnds);
        }

        if (fullRebuildRequested_) {
            state.dirtyAreas.Clear();
            return;
        }
    }

    if (state.dirtyAreas.IsEmpty() && boundsTiles.IsEmpty()) {
        return;
    }

    Array<NavTileCoord> coords(NavigationAllocator());
    for (usize agent = 0; agent < navMeshes_.Size(); ++agent) {
        navigation::NavPendingTiles& pending = state.pending[agent];
        const NavMesh& navMesh = navMeshes_[agent];
        if (!navMesh.IsValid()) {
            pending.Clear();
            continue;
        }

        // 한 Tick의 새 좌표(경계 비교·dirty 영역)는 (y, x) 순이고, 이미 대기 중인 좌표는 자리를
        // 지킨다.
        coords.Clear();
        if (!boundsTileEnds.IsEmpty()) {
            const usize first = agent == 0 ? 0 : boundsTileEnds[agent - 1];
            const Span<const NavTileCoord> changed(boundsTiles.Data() + first,
                                                   boundsTileEnds[agent] - first);
            if (!coords.TryAppend(changed)) {
                RequestFullRebuild("dirty tiles", ErrorCode::OutOfMemory);
                state.dirtyAreas.Clear();
                return;
            }
        }

        if (Result<void> listed = StreamsCells(agent) ? ListStreamedDirtyTiles(agent, coords)
                                                      : ListDirtyTiles(agent, coords);
            !listed) {
            // 영역은 남긴다. 전체 다시 짓기 대체가 실행 중 바뀜을 바뀐 좌표에 적은 뒤 비운다.
            RequestFullRebuild("dirty tiles", listed.Error());
            return;
        }

        algo::Sort(coords.View(), &CoordBefore);
        for (usize i = 0; i < coords.Size(); ++i) {
            if (i > 0 && !CoordBefore(coords[i - 1], coords[i])) {
                continue;
            }

            // 활성 tile 모드는 활성 좌표만 다시 짓는다(UE IsInActiveSet — 경계 바뀜 좌표는 바꾸기
            // 전 집합으로 거른다, 새 경계 밖 좌표는 빈 tile로 지워진다).
            const uint64 key = navigation::PendingTileKey(coords[i]);
            if (pending.queued.Contains(key) || (activeTiles_ && !pending.active.Contains(key))) {
                continue;
            }

            if (!RequeueTile(pending, coords[i])) {
                RequestFullRebuild("pending tiles", ErrorCode::OutOfMemory);
                return;
            }
        }
    }

    state.dirtyAreas.Clear();
}

Result<void> NavigationWorldSubsystem::ListDirtyTiles(usize agent,
                                                      Array<NavTileCoord>& coords) noexcept {
    for (const navigation::NavDirtyArea& area : dynamic_->dirtyAreas) {
        // 고정 형상과 저장하지 않은 요소의 영역은 셀로 나눈 맵의 agent만 본다(8.7.2절 규칙 6·9).
        if (area.frozen != navigation::NavDirtyFrozen::None || area.streamedAgentsOnly) {
            continue;
        }

        const usize first = coords.Size();
        if (Result<void> listed = AppendAreaTiles(navMeshes_[agent], area, coords); !listed) {
            return listed;
        }

        // 편입 통지는 그 레벨 데이터로 막 붙인 좌표를 빼고 쌓는다(저장 때 담았다 — 5.5절 NV5d).
        if (area.origin.adoptedLevel.IsNull()) {
            continue;
        }

        usize kept = first;
        for (usize i = first; i < coords.Size(); ++i) {
            if (!TileTopOwnedBy(agent, coords[i], area.origin.adoptedLevel)) {
                coords[kept++] = coords[i];
            }
        }

        (void)coords.TryResize(kept);
    }

    return Result<void>::Success();
}

bool NavigationWorldSubsystem::ApplyBoundsChange(Array<NavTileCoord>& tiles,
                                                 Array<usize>& tileEnds) noexcept {
    Array<Box<double>> bounds(NavigationAllocator());
    if (Result<void> collected = CollectNavBounds(*world_, bounds, RetiredLevels()); !collected) {
        RequestFullRebuild("navigation bounds", collected.Error());
        return false;
    }

    if (bounds.IsEmpty()) {
        ScheduleBoundsRebuild("no NavMeshBoundsVolume is left");
        return false;
    }

    // 먼저 모든 agent를 바꾸지 않고 검사한다(하나라도 안 되면 아무 agent도 바꾸지 않는다 — 리뷰
    // L1).
    auto schedule = [&](const char* reason) noexcept {
        tiles.Clear();
        tileEnds.Clear();
        ScheduleBoundsRebuild(reason);
        return false;
    };

    auto fail = [&](ErrorCode error) noexcept {
        if (error == ErrorCode::OutOfMemory) {
            tiles.Clear();
            tileEnds.Clear();
            RequestFullRebuild("navigation bounds", error);
            return false;
        }

        return schedule(error == ErrorCode::CapacityExceeded
                            ? "the bounds left the fixed navmesh range"
                            : "the bounds were rejected");
    };

    if (!tileEnds.TryReserve(navMeshes_.Size())) {
        return fail(ErrorCode::OutOfMemory);
    }

    for (usize agent = 0; agent < navMeshes_.Size(); ++agent) {
        if (!IsAgentEnabled(agent)) {
            (void)tileEnds.TryPushBack(tiles.Size());
            continue;
        }

        const NavMesh& navMesh = navMeshes_[agent];
        if (!navMesh.IsValid()) {
            return schedule("an agent has no navmesh to update");
        }

        const usize first = tiles.Size();
        if (Result<void> changed =
                NavMeshBuilder::BoundsChangedTiles(navMesh, bounds.View(), tiles);
            !changed) {
            return fail(changed.Error());
        }

        // 활성 tile 모드는 활성 좌표만 세고 다시 짓는다(4.10절 NV4c 리뷰 L5).
        if (activeTiles_) {
            const HashSet<uint64>& active = dynamic_->pending[agent].active;
            usize kept = first;
            for (usize i = first; i < tiles.Size(); ++i) {
                if (active.Contains(navigation::PendingTileKey(tiles[i]))) {
                    tiles[kept++] = tiles[i];
                }
            }

            (void)tiles.TryResize(kept);
        }

        if (tiles.Size() - first > NavMaxBoundsTileRebuilds) {
            return schedule("the bounds change touches too many tiles");
        }

        (void)tileEnds.TryPushBack(tiles.Size());
    }

    // 검사를 지났으면 바꾸기는 할당 실패뿐이다(그때는 다음 Tick 전체 다시 짓기가 모두를 덮는다).
    // 문맥 사본은 새 경계로 다시 잡는다(짓는 중 job은 이전 사본 — 4.10절 NV4b 교차검증 L1).
    ClearTileContexts();
    for (usize agent = 0; agent < navMeshes_.Size(); ++agent) {
        if (!IsAgentEnabled(agent)) {
            continue;
        }

        if (Result<void> updated = NavMeshBuilder::UpdateBounds(navMeshes_[agent], bounds.View());
            !updated) {
            return fail(updated.Error());
        }
    }

    // 다음 Tick 갱신이 새 경계 밖 좌표를 빼고 넓어진 경계의 생성 범위를 더한다(리뷰 M2·L6).
    dynamic_->nextInvokerUpdate = dynamic_->worldTime;
    return true;
}

void NavigationWorldSubsystem::ScheduleBoundsRebuild(const char* reason) noexcept {
    navigation::NavDynamicState& state = *dynamic_;
    if (!state.boundsRebuildScheduled) {
        Log::Info(navigation::LogNavigation,
                  "Navigation bounds changed ({Reason}); rebuilding the navmesh of every agent "
                  "{Delay} s after the last bounds change",
                  StringView(reason, strlen(reason)), NavBoundsRebuildDelay);
    }

    state.boundsRebuildScheduled = true;
    state.boundsRebuildRemaining = NavBoundsRebuildDelay;
}

void NavigationWorldSubsystem::WarnLargeArea(const Box<double>& bounds, uint8 flags,
                                             ObjectHandle source) const noexcept {
    if (dirtyAreaWarningSize_ <= 0.0) {
        return;
    }

    const Vec3d size = bounds.max - bounds.min;
    const double longest = math::Max(size.x, math::Max(size.y, size.z));
    if (longest <= dirtyAreaWarningSize_) {
        return;
    }

    Log::Warning(navigation::LogNavigation,
                 "Adding an oversized navigation dirty area from component #{Slot} (flags {Flags}, "
                 "size {X} x {Y} x {Z} cm, threshold {Threshold} cm)",
                 source.slot, flags, size.x, size.y, size.z, dirtyAreaWarningSize_);
}

void NavigationWorldSubsystem::RebuildPendingTiles() noexcept {
    navigation::NavDynamicState& state = *dynamic_;
    World& world = *world_;
    const PhysicsSettings physics = WorldPhysicsSettings(world);
    Array<ObjectHandle> handles(NavigationAllocator());
    Array<NavTileData> built(NavigationAllocator());
    for (usize agent = 0; agent < navMeshes_.Size(); ++agent) {
        navigation::NavPendingTiles& pending = state.pending[agent];
        NavMesh& navMesh = navMeshes_[agent];
        if (pending.queue.IsEmpty()) {
            continue;
        }

        if (!navMesh.IsValid()) {
            pending.Clear();
            continue;
        }

        // 앞에서 짓는 중이 아닌 좌표를 상한만큼 짓는다. 짓는 중 좌표는 남긴다(늦게 끝난 job이 새
        // 결과를 옛 결과로 덮지 않게 — 4.10절 NV4b 교차검증 M1). 할당 실패는 그 좌표부터 남기고
        // 다음 Tick에 다시 한다. 입력 오류는 그 좌표를 버린다(그 tile은 이전 것).
        built.Clear();
        usize kept = 0;
        usize attempted = 0;
        bool stopped = false;
        for (usize i = 0; i < pending.queue.Size(); ++i) {
            const navigation::NavPendingTile entry = pending.queue[i];
            const uint64 key = navigation::PendingTileKey(entry.coord);
            if (stopped || attempted == NavMaxSyncTileRebuildsPerTick ||
                pending.building.Contains(key)) {
                pending.queue[kept++] = entry;
                continue;
            }

            // 떼어 미상주가 된 좌표는 짓지 않는다(5.5절 NV5d 살아 있는 좌표).
            if (!TileLive(agent, entry.coord)) {
                (void)pending.queued.Erase(key);
                continue;
            }

            ++attempted;
            Result<NavTileData> tile =
                BuildPendingTile(world, physics, areas_, state, *links_, navMesh, entry.coord,
                                 handles, collectWarnings_);
            if (tile && built.TryPushBack(Move(tile.Value()))) {
                (void)pending.queued.Erase(key);
                continue;
            }

            if (!tile && tile.Error() != ErrorCode::OutOfMemory) {
                WarnTileSkipped(entry.coord, agent, tile.Error());
                (void)pending.queued.Erase(key);
                continue;
            }

            WarnTileOutOfMemory(entry.coord, agent);
            stopped = true;
            pending.queue[kept++] = entry;
        }

        (void)pending.queue.TryResize(kept);
        if (built.IsEmpty()) {
            continue;
        }

        const usize count = built.Size();
        if (Result<void> committed = CommitRebuiltTiles(agent, built.View()); !committed) {
            RequestFullRebuild("tile commit", committed.Error());
            continue;
        }

        tileRebuildCount_ += count;
    }
}

void NavigationWorldSubsystem::HarvestTileJobs() noexcept {
    navigation::NavDynamicState& state = *dynamic_;
    if (state.jobs.IsEmpty()) {
        return;
    }

    // agent마다 끝난 job을 낸 차례로 한 묶음 commit한다.
    Array<NavTileData> built(NavigationAllocator());
    for (usize agent = 0; agent < navMeshes_.Size(); ++agent) {
        navigation::NavPendingTiles& pending = state.pending[agent];
        NavMesh& navMesh = navMeshes_[agent];
        built.Clear();
        for (UniquePtr<navigation::NavTileJob>& slot : state.jobs) {
            navigation::NavTileJob* job = slot.Get();
            WorkerTaskState taskState = WorkerTaskState::Pending;
            if (job == nullptr || job->agent != agent || !TaskFinished(job->handle, taskState)) {
                continue;
            }

            const uint64 key = navigation::PendingTileKey(job->coord);
            (void)pending.building.Erase(key);
            bool requeue = false;
            if (activeTiles_ && !pending.active.Contains(key)) {
                // 활성 집합에서 빠진 좌표다(4.10절 NV4c — 결과를 버린다, 차이 23).
            } else if (taskState != WorkerTaskState::Succeeded) {
                // body 없이 끝남(scheduler Cancel 정지 등) — 다시 낸다.
                Log::Warning(navigation::LogNavigation,
                             "Navmesh tile ({X}, {Y}) job of supported agent {Index} ended without "
                             "a result; queueing it again",
                             job->coord.x, job->coord.y, agent);
                requeue = true;
            } else if (job->error == ErrorCode::OutOfMemory) {
                WarnTileOutOfMemory(job->coord, agent);
                requeue = true;
            } else if (job->error != ErrorCode::None) {
                WarnTileSkipped(job->coord, agent, job->error);
            } else if (job->stale || job->attachStamp != pending.attachStamp) {
                // 낸 뒤 레벨 데이터를 붙이거나 뗐다(5.5절 NV5d — 살아 있으면 짓기 때 다시 본다).
                requeue = true;
            } else if (job->data.BuildSerial() != navMesh.BuildSerial()) {
                // 세대 검사: 낸 뒤 다시 지은 navmesh다(그 빌드가 이 좌표를 담았다).
            } else if (!built.TryPushBack(Move(job->data))) {
                WarnTileOutOfMemory(job->coord, agent);
                requeue = true;
            }

            if (requeue && navMesh.IsValid() && !RequeueTile(pending, job->coord)) {
                RequestFullRebuild("pending tiles", ErrorCode::OutOfMemory);
            }

            slot.Reset();
        }

        if (built.IsEmpty()) {
            continue;
        }

        const usize count = built.Size();
        if (Result<void> committed = CommitRebuiltTiles(agent, built.View()); !committed) {
            RequestFullRebuild("tile commit", committed.Error());
            continue;
        }

        tileRebuildCount_ += count;
    }

    // 거둔 자리를 낸 차례를 지키며 지운다.
    usize kept = 0;
    for (usize i = 0; i < state.jobs.Size(); ++i) {
        if (state.jobs[i].Get() != nullptr) {
            if (kept != i) {
                state.jobs[kept] = Move(state.jobs[i]);
            }

            ++kept;
        }
    }

    (void)state.jobs.TryResize(kept);
}

bool NavigationWorldSubsystem::SubmitTileJobs(WorkerScheduler& scheduler) noexcept {
    navigation::NavDynamicState& state = *dynamic_;
    const usize agents = navMeshes_.Size();
    if (agents == 0) {
        return false;
    }

    // 모든 agent 합 상한이다(scheduler는 GC 표식·레벨 검증과 같은 것 — 4.10절 NV4b 교차검증 M2).
    const uint32 workers = scheduler.Stats().workerCount;
    const usize limit =
        math::Min(static_cast<usize>(workers > 0 ? workers : 1u), static_cast<usize>(maxTileJobs_));
    World& world = *world_;
    const PhysicsSettings physics = WorldPhysicsSettings(world);
    const navigation::NavTileJobTestHooks* hooks = navigation::TileJobHooksForTesting();
    Array<ObjectHandle> handles(NavigationAllocator());
    Array<NavTileData> empties(NavigationAllocator());
    bool backpressure = false;
    bool failed = false;
    bool submitted = false;
    const usize first = state.nextAgent % agents;
    state.nextAgent = (first + 1) % agents;
    for (usize step = 0; step < agents && !backpressure && !failed; ++step) {
        const usize agent = (first + step) % agents;
        navigation::NavPendingTiles& pending = state.pending[agent];
        NavMesh& navMesh = navMeshes_[agent];
        if (pending.queue.IsEmpty()) {
            continue;
        }

        if (!navMesh.IsValid()) {
            pending.Clear();
            continue;
        }

        // 앞에서부터 짓는 중이 아닌 좌표를 빈 칸만큼 낸다. 형상이 없는 좌표는 job 없이 여기서
        // 짓는다(UE HasDataToBuild 거짓 — 칸을 쓰지 않는다, 동기 상한만큼).
        const NavTileBuildContext* context = nullptr;
        empties.Clear();
        usize kept = 0;
        usize emptyCount = 0;
        bool stop = false;
        for (usize i = 0; i < pending.queue.Size(); ++i) {
            const navigation::NavPendingTile entry = pending.queue[i];
            const uint64 key = navigation::PendingTileKey(entry.coord);
            if (stop || pending.building.Contains(key)) {
                pending.queue[kept++] = entry;
                continue;
            }

            if (!TileLive(agent, entry.coord)) {
                (void)pending.queued.Erase(key);
                continue;
            }

            if (state.jobs.Size() >= limit || emptyCount == NavMaxSyncTileRebuildsPerTick) {
                stop = true;
                pending.queue[kept++] = entry;
                continue;
            }

            if (context == nullptr) {
                context = TileContext(agent);
            }

            auto made = UniquePtr<navigation::NavTileJob>::TryMake(NavigationAllocator());
            if (context == nullptr || !made) {
                if (context != nullptr) {
                    WarnTileOutOfMemory(entry.coord, agent);
                }

                stop = true;
                pending.queue[kept++] = entry;
                continue;
            }

            navigation::NavTileJob& job = *made.Value();
            job.agent = agent;
            job.coord = entry.coord;
            job.context = *context;
            job.hooks = hooks;
            job.attachStamp = pending.attachStamp;
            if (Result<void> collected =
                    CollectPendingTile(world, physics, areas_, state, *links_, navMesh, entry.coord,
                                       handles, collectWarnings_, job.geometry);
                !collected) {
                if (collected.Error() == ErrorCode::OutOfMemory) {
                    WarnTileOutOfMemory(entry.coord, agent);
                    stop = true;
                    pending.queue[kept++] = entry;
                } else {
                    WarnTileSkipped(entry.coord, agent, collected.Error());
                    (void)pending.queued.Erase(key);
                }

                continue;
            }

            if (!job.geometry.HasSurface()) {
                ++emptyCount;
                Result<NavTileData> tile =
                    NavMeshBuilder::BuildTile(navMesh, entry.coord, job.geometry);
                if (tile && empties.TryPushBack(Move(tile.Value()))) {
                    (void)pending.queued.Erase(key);
                } else if (!tile && tile.Error() != ErrorCode::OutOfMemory) {
                    WarnTileSkipped(entry.coord, agent, tile.Error());
                    (void)pending.queued.Erase(key);
                } else {
                    WarnTileOutOfMemory(entry.coord, agent);
                    stop = true;
                    pending.queue[kept++] = entry;
                }

                continue;
            }

            // 낸 뒤에는 job을 잃으면 안 되므로 자리를 먼저 잡는다.
            if (!state.jobs.TryReserve(state.jobs.Size() + 1) || !pending.building.Add(key)) {
                WarnTileOutOfMemory(entry.coord, agent);
                stop = true;
                pending.queue[kept++] = entry;
                continue;
            }

            ErrorCode error = hooks != nullptr ? hooks->failSubmit : ErrorCode::None;
            if (error == ErrorCode::None) {
                navigation::NavTileJob* raw = made.Value().Get();
                auto body = Function<void(WorkerTaskContext&)>::TryCreate(
                    NavigationAllocator(),
                    [raw](WorkerTaskContext&) noexcept { RunTileJob(*raw); });
                if (!body) {
                    error = body.Error();
                } else if (auto task = scheduler.Submit(Move(body.Value())); task) {
                    job.handle = Move(task.Value());
                } else {
                    error = task.Error();
                }
            }

            if (error != ErrorCode::None) {
                (void)pending.building.Erase(key);
                pending.queue[kept++] = entry;
                stop = true;
                if (error == ErrorCode::CapacityExceeded) {
                    backpressure = true;
                } else if (error == ErrorCode::OutOfMemory) {
                    WarnTileOutOfMemory(entry.coord, agent);
                } else {
                    if (!state.submitFailureWarned) {
                        Log::Warning(navigation::LogNavigation,
                                     "Navmesh tile job could not be submitted ({Error}); "
                                     "rebuilding pending tiles on the game thread",
                                     ErrorCodeName(error));
                        state.submitFailureWarned = true;
                    }

                    failed = true;
                }

                continue;
            }

            state.submitFailureWarned = false;
            submitted = true;
            (void)state.jobs.TryPushBack(Move(made.Value()));
            (void)pending.queued.Erase(key);
        }

        (void)pending.queue.TryResize(kept);
        if (empties.IsEmpty()) {
            continue;
        }

        const usize count = empties.Size();
        if (Result<void> committed = CommitRebuiltTiles(agent, empties.View()); !committed) {
            RequestFullRebuild("tile commit", committed.Error());
            continue;
        }

        tileRebuildCount_ += count;
    }

    // 다른 사용자가 scheduler를 오래 채우면 그 굶음을 알린다(교차검증 L4).
    if (backpressure && state.jobs.IsEmpty()) {
        ++state.submitStallTicks;
        if (state.submitStallTicks >= NavSubmitStallWarningTicks && !state.submitStallWarned) {
            Log::Warning(navigation::LogNavigation,
                         "Navmesh tile jobs cannot be submitted: the worker scheduler has been "
                         "full for {Ticks} ticks with no navmesh job running",
                         state.submitStallTicks);
            state.submitStallWarned = true;
        }
    } else {
        // 이어진 굶음만 센다(대기가 비었거나 짓는 중 job이 있는 Tick은 0 — 리뷰 L5).
        state.submitStallTicks = 0;
        if (submitted && state.submitStallWarned) {
            Log::Info(navigation::LogNavigation, "Navmesh tile jobs are being submitted again");
            state.submitStallWarned = false;
        }
    }

    return failed;
}

void NavigationWorldSubsystem::DiscardTileJobs() noexcept {
    navigation::NavDynamicState& state = *dynamic_;
    for (navigation::NavPendingTiles& pending : state.pending) {
        pending.Clear();
        pending.building.Clear();
        pending.rebuiltUntil.Clear();
    }

    // 시작 전 job은 회수하고 실행 중 job은 끝나기를 기다린다(UE EnsureCompletion — job 하나 길이).
    for (UniquePtr<navigation::NavTileJob>& job : state.jobs) {
        Result<bool> revoked = job->handle.TryRevoke();
        if (!revoked || !revoked.Value()) {
            (void)job->handle.Wait();
        }
    }

    state.jobs.Clear();
}

void NavigationWorldSubsystem::SortPendingTiles() noexcept {
    navigation::NavDynamicState& state = *dynamic_;
    struct SortKey {
        double distance;
        uint64 sequence;
        NavTileCoord coord;
    };

    Array<SortKey> keys(NavigationAllocator());
    Array<Vec3d> agentSeeds(NavigationAllocator());
    for (usize agent = 0; agent < state.pending.Size(); ++agent) {
        navigation::NavPendingTiles& pending = state.pending[agent];
        if (!pending.needsSort) {
            continue;
        }

        pending.needsSort = false;
        if (pending.queue.Size() < 2 || !navMeshes_[agent].IsValid()) {
            continue;
        }

        const NavTileBuildContext* context = TileContext(agent);
        if (context == nullptr) {
            continue;
        }

        keys.Clear();
        if (!keys.TryReserve(pending.queue.Size())) {
            Log::Warning(navigation::LogNavigation,
                         "Pending navmesh tiles of supported agent {Index} could not be sorted "
                         "(OutOfMemory); keeping their arrival order",
                         agent);
            continue;
        }

        // seed는 SetNavigationSeedLocations 목록과 그 agent를 고르는 invoker 위치다(4.10절 NV4c).
        // 없으면 경계 합 중심이다(UE TotalNavBounds 중심).
        agentSeeds.Clear();
        bool seeded = agentSeeds.TryAppend(state.seeds.View()).IsOk();
        for (const navigation::NavInvokerSample& sample : state.invokerSamples) {
            if (seeded && InvokerSupportsAgent(sample.settings, agent)) {
                seeded = agentSeeds.TryPushBack(sample.location).IsOk();
            }
        }

        if (!seeded) {
            Log::Warning(navigation::LogNavigation,
                         "Pending navmesh tiles of supported agent {Index} could not be sorted "
                         "(OutOfMemory); keeping their arrival order",
                         agent);
            continue;
        }

        const Vec3d center = context->BoundsCenter();
        const Span<const Vec3d> seeds =
            agentSeeds.IsEmpty() ? Span<const Vec3d>(&center, 1) : agentSeeds.View();
        for (const navigation::NavPendingTile& entry : pending.queue) {
            const Vec3d tile = context->TileCenter(entry.coord);
            double nearest = 0.0;
            for (usize s = 0; s < seeds.Size(); ++s) {
                const double dx = tile.x - seeds[s].x;
                const double dy = tile.y - seeds[s].y;
                const double distance = dx * dx + dy * dy;
                nearest = s == 0 ? distance : math::Min(nearest, distance);
            }

            (void)keys.TryPushBack(SortKey{nearest, entry.sequence, entry.coord});
        }

        algo::Sort(keys.View(), [](const SortKey& a, const SortKey& b) noexcept {
            return a.distance != b.distance ? a.distance < b.distance : a.sequence < b.sequence;
        });
        for (usize i = 0; i < keys.Size(); ++i) {
            pending.queue[i] = navigation::NavPendingTile{keys[i].coord, keys[i].sequence};
        }
    }
}

const NavTileBuildContext* NavigationWorldSubsystem::TileContext(usize agent) noexcept {
    navigation::NavPendingTiles& pending = dynamic_->pending[agent];
    const NavMesh& navMesh = navMeshes_[agent];
    if (pending.context.IsValid() && pending.context.BuildSerial() == navMesh.BuildSerial()) {
        return &pending.context;
    }

    Result<NavTileBuildContext> captured = NavMeshBuilder::CaptureTileContext(navMesh);
    if (!captured) {
        Log::Warning(navigation::LogNavigation,
                     "Navmesh build context of supported agent {Index} could not be captured "
                     "({Error}); retrying on the next tick",
                     agent, ErrorCodeName(captured.Error()));
        return nullptr;
    }

    pending.context = Move(captured.Value());
    return &pending.context;
}

void NavigationWorldSubsystem::ClearTileContexts() noexcept {
    for (navigation::NavPendingTiles& pending : dynamic_->pending) {
        pending.context = NavTileBuildContext();
    }
}

Result<void> NavigationWorldSubsystem::Rebuild() noexcept {
    if (world_ == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    // crowd Tick 도중 옛 Detour navmesh를 풀지 않는다(7.6절 NV7b2 ND39).
    if (crowd_ && crowd_->IsTicking()) {
        Log::Warning(navigation::LogNavigation,
                     "Navmesh rebuild rejected: called during the crowd tick; rebuild after it");
        return Result<void>::Failure(ErrorCode::Busy);
    }

    ApplyMapSettings();
    if (!HasNavigation()) {
        // 편집 World는 다시 켤 때 지어야 하므로 지은 것으로 센다(12.5절).
        DropNavigation();
        built_ = built_ || !BuildsOnBeginPlay(world_->Kind());
        return Result<void>::Success();
    }

    // 붙은 레벨 tile과 쌓기가 어긋나므로 다시 짓지 않는다(5.5절 — 다시 짓고 싶으면 레벨을 다시
    // 편입한다).
    if (UsesLevelData()) {
        Log::Warning(navigation::LogNavigation,
                     "Navmesh rebuild rejected: navigation data of {Count} levels is attached; "
                     "adopt the levels again to rebuild their navigation",
                     levelData_->levels.Count());
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    // 비동기 경로 작업이 navmesh를 읽고 있으면 멈추고 기다린다(6.5절 ND31).
    StopAsyncQueries();
    // 짓는 중 job은 이 빌드가 덮으므로 기다려 버린다(4.10절 NV4b — UE DiscardCurrentBuildingTasks).
    if (dynamic_) {
        DiscardTileJobs();
        ClearTileContexts();
    }

    // 첫 빌드 뒤 실패하면(버린 대기·job, 색인 채우기가 비운 dirty 영역) 다음 Tick에 전체 다시
    // 짓는다(리뷰 L6·재확인 L2 — Tick 경로는 이미 다시 시도 중이라 로그를 되풀이하지 않는다).
    Result<void> rebuilt = RebuildNavMeshes();
    if (!rebuilt && built_ && !fullRebuildRequested_) {
        RequestFullRebuild("full rebuild", rebuilt.Error());
    }

    return rebuilt;
}

Result<void> NavigationWorldSubsystem::RebuildNavMeshes() noexcept {
    World& world = *world_;
    Array<Box<double>> bounds(NavigationAllocator());
    if (auto collected = CollectNavBounds(world, bounds, RetiredLevels()); !collected) {
        return collected;
    }

    // 전체 빌드는 수집 Warning을 다시 알린다(고쳤다 다시 깨진 문제 — 4.10절 NV4a3b 리뷰 L2).
    collectWarnings_.Clear();
    const PhysicsSettings physics = WorldPhysicsSettings(world);
    Array<ObjectHandle> components(NavigationAllocator());
    if (auto listed = CollectNavComponentHandles(world, components, RetiredLevels()); !listed) {
        return listed;
    }

    // link는 수집 전에 모두 투영한다(6.3.2절 — Static은 통지를 받지 않는다).
    if (auto linked = RefreshLinkTable(components.View()); !linked) {
        return linked;
    }

    // Static이 아니면 요소마다 범위를 남기며 모아 같은 목록으로 색인을 다시 채운다(영역·대기는 이
    // 빌드가 담는다 — 색인 상자는 그 요소의 navigation 입력 범위다).
    NavGeometry geometry;
    if (dynamic_) {
        Array<NavCollectedRange> ranges(NavigationAllocator());
        if (!ranges.TryReserve(components.Size())) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        for (const ObjectHandle component : components) {
            NavCollectedRange range = BeginRange(component, geometry);
            if (auto collected = CollectNavElements(world, physics, areas_,
                                                    Span<const ObjectHandle>(&component, 1),
                                                    geometry, &collectWarnings_);
                !collected) {
                return collected;
            }

            EndRange(range, geometry);
            (void)ranges.TryPushBack(range);
        }

        if (auto filled = FillIndex(world, runtimeGeneration_, *dynamic_, ranges.View(), geometry);
            !filled) {
            return filled;
        }

        // 색인 채우기 전에 등록된 nav 관여 컴포넌트는 그 뒤 root가 정해졌을 수 있다 — 변환 구독을
        // 지금 맞춘다(42.13절 M-1).
        SyncRelevantSubscriptions();
    } else if (auto collected = CollectNavElements(world, physics, areas_, components.View(),
                                                   geometry, &collectWarnings_);
               !collected) {
        return collected;
    }

    // link 표의 link를 handle 순으로 더한다(tile 다시 짓기와 같은 차례 — 증분 = 전체 byte).
    if (auto linked = navigation::AppendTableLinks(*links_, nullptr, nullptr, geometry); !linked) {
        if (dynamic_) {
            DropIndex(*dynamic_);
        }

        return linked;
    }

    // 이 빌드가 지금까지의 바뀜을 담는다.
    built_ = true;
    startPending_ = false;
    fullRebuildRequested_ = false;
    mapRebuildPending_ = false;
    ++buildCount_;
    bool retry = false;
    // 새 navmesh로 바꾼 agent bit다(agent는 NavMaxSupportedAgents개까지).
    uint64 replaced = 0;
    if (bounds.IsEmpty()) {
        Log::Info(navigation::LogNavigation,
                  "No NavMeshBoundsVolume in the world; no navmesh is built");
        for (NavMesh& navMesh : navMeshes_) {
            navMesh = NavMesh();
        }

        if (activeTiles_) {
            for (navigation::NavPendingTiles& pending : dynamic_->pending) {
                pending.active.Clear();
            }
        }
    } else {
        // 활성 tile 모드는 tile 없는 navmesh(문맥·tile 자리)로 시작한다(4.10절 NV4c — 갱신이 활성
        // 좌표를 대기에 넣는다).
        const NavGeometry nothing;
        const NavGeometry& input = activeTiles_ ? nothing : geometry;
        for (usize i = 0; i < agents_.Size(); ++i) {
            // 맵이 끈 agent는 짓지 않는다. 옛 tile을 다시 넣지 않게 바꾼 것으로 센다(12.3절).
            if (!IsAgentEnabled(i)) {
                navMeshes_[i] = NavMesh();
                replaced |= uint64{1} << i;
                if (activeTiles_) {
                    dynamic_->pending[i].active.Clear();
                }

                continue;
            }

            if (!BuildAgentNavMesh(i, input, bounds.View(), retry)) {
                continue;
            }

            // 새 navmesh는 원점이 바뀔 수 있어 활성 집합을 비운다(4.10절 NV4c 리뷰 M1). 이전
            // navmesh를 둔 agent는 집합도 그대로 맞다(재리뷰 M1 — 비우면 옛 tile을 아무도 지우지
            // 않는다).
            replaced |= uint64{1} << i;
            if (activeTiles_) {
                dynamic_->pending[i].active.Clear();
            }
        }
    }

    // 형상 빌드가 바꾼 navmesh에는 레벨 tile이 없다(쌓기·base를 비운다 — 5.5절).
    geometryBuilt_ = true;
    ResetLevelAgents(replaced, bounds.IsEmpty());

    // 이전 navmesh를 둔 agent는 이 빌드가 비운 대기·dirty 영역을 잃었으므로 그 navmesh의 좌표(활성
    // 모드는 활성 좌표)를 모두 다시 짓는다(지금 형상 — 전체 빌드가 담을 바뀜, 5.2절 ND23).
    // 재시도 중 다시 모자라면 Warning을 되풀이하지 않는다(Build 실패 분기와 같다 — 재확인 L2).
    if (dynamic_ && !RequeueKeptTiles(replaced)) {
        if (!buildRetrying_) {
            Log::Warning(navigation::LogNavigation,
                         "Navmesh tiles of a kept navmesh could not be queued (OutOfMemory); "
                         "retrying the full build on the next tick");
        }

        retry = true;
    }

    // DynamicModifiersOnly는 이 빌드의 형상을 고정한다(FillIndex의 고정 범위가 가리킨다).
    if (dynamic_ && dynamic_->frozenIndex.IsActive()) {
        dynamic_->frozenGeometry = Move(geometry);
        ++geometryFreezeCount_;
    }

    // 다음 Tick에 바로 다시 센다(대기는 이 빌드가 비웠다).
    if (activeTiles_) {
        dynamic_->nextInvokerUpdate = dynamic_->worldTime;
    }

    if (buildRetrying_ && !retry) {
        Log::Info(navigation::LogNavigation,
                  "Navmesh build no longer runs out of memory; retries stopped");
    }

    buildRetrying_ = retry;
    fullRebuildRequested_ = retry;
    return Result<void>::Success();
}

bool NavigationWorldSubsystem::BuildAgentNavMesh(usize agent, const NavGeometry& geometry,
                                                 Span<const Box<double>> bounds,
                                                 bool& retry) noexcept {
    Result<NavMesh> built =
        NavMeshBuilder::Build(geometry, bounds, agents_[agent].agent, agents_[agent].generation,
                              areas_, world_->GcScheduler(), static_cast<uint32>(agent));
    if (!built) {
        // 쓰던 navmesh를 잃지 않게 이전 것을 둔다. 할당 실패는 다음 Tick에 다시 짓고(4.10절
        // NV4a3a 리뷰 L1), 입력 오류는 다음 바뀜까지 둔다(같은 입력이면 같은 오류). 재시도
        // 중 다시 모자라면 Warning을 되풀이하지 않는다(재확인 L3).
        const bool transient = built.Error() == ErrorCode::OutOfMemory;
        retry = retry || transient;
        if (!transient || !buildRetrying_) {
            Log::Warning(navigation::LogNavigation,
                         "Navmesh of supported agent {Index} was not built: {Error}; keeping "
                         "the previous navmesh ({Kept}){Retry}",
                         agent, ErrorCodeName(built.Error()),
                         navMeshes_[agent].IsValid() ? StringView("valid") : StringView("none"),
                         transient ? StringView("; retrying on the next tick") : StringView(""));
        }

        return false;
    }

    navMeshes_[agent] = Move(built.Value());
    // 새 tile의 smart link를 표와 맞춘다(6.11절 ND48).
    PaintCustomLinks(agent, {}, true);
    navigation::WarnDroppedLinks(*links_, agent, navMeshes_[agent].DroppedLinks());
    return true;
}

NavAgentSelection
NavigationWorldSubsystem::FindAgent(const NavAgentProperties& properties) const noexcept {
    return SelectNavAgent(agents_.View(), properties, skipHeightCheck_, enabledAgents_,
                          defaultAgent_);
}

usize NavigationWorldSubsystem::SelectAgent(const NavAgentProperties& properties) noexcept {
    const NavAgentSelection selection = FindAgent(properties);
    if (selection.unknownName && !warnedUnknownName_) {
        warnedUnknownName_ = true;
        Log::Warning(navigation::LogNavigation,
                     "Navigation agent properties name an unknown supported agent; picking by "
                     "size (reported once per world)");
    }

    if (selection.unknownSize && !warnedUnknownSize_) {
        warnedUnknownSize_ = true;
        Log::Warning(navigation::LogNavigation,
                     "Navigation agent properties have an unknown radius or height; picking the "
                     "closest supported agent (reported once per world)");
    }

    return selection.index;
}

NavMesh& NavigationWorldSubsystem::Selected(const NavAgentProperties& properties) noexcept {
    if (navMeshes_.IsEmpty()) {
        return empty_;
    }

    return navMeshes_[SelectAgent(properties)];
}

Result<double> NavigationWorldSubsystem::HeuristicScale(const NavAgentProperties& agent,
                                                        const NavQueryFilter* filter) noexcept {
    const NavMesh& navMesh = Selected(agent);
    if (!navMesh.IsValid()) {
        Log::Warning(navigation::LogNavigation,
                     "Navigation heuristic scale requested without a navmesh for the agent");
        return Result<double>::Failure(ErrorCode::NotReady);
    }

    return navMesh.HeuristicScale(filter);
}

NavPathResult NavigationWorldSubsystem::FindPath(const NavPathQuery& query,
                                                 const NavAgentProperties& agent) noexcept {
    return Selected(agent).FindPath(query);
}

Result<NavLocation> NavigationWorldSubsystem::ProjectPoint(const Vec3d& point,
                                                           const Optional<Vec3d>& extent,
                                                           const NavAgentProperties& agent,
                                                           const NavQueryFilter* filter) noexcept {
    return Selected(agent).ProjectPoint(point, extent, filter);
}

NavRaycastResult NavigationWorldSubsystem::Raycast(const Vec3d& start, const Vec3d& end,
                                                   const NavAgentProperties& agent,
                                                   const NavQueryFilter* filter) noexcept {
    return Selected(agent).Raycast(start, end, filter);
}

bool NavigationWorldSubsystem::HasNavMesh(const NavAgentProperties& agent) noexcept {
    return Selected(agent).IsValid();
}

Result<float> NavigationWorldSubsystem::AgentStepHeight(const NavAgentProperties& agent) noexcept {
    if (navMeshes_.IsEmpty()) {
        return Result<float>::Failure(ErrorCode::NotReady);
    }

    const usize index = SelectAgent(agent);
    return navMeshes_[index].IsValid() ? Result<float>::Success(agents_[index].agent.maxStepHeight)
                                       : Result<float>::Failure(ErrorCode::NotReady);
}

Result<void> NavigationWorldSubsystem::BatchProjectPoints(Span<NavProjectionWork> work,
                                                          const Optional<Vec3d>& extent,
                                                          const NavAgentProperties& agent,
                                                          const NavQueryFilter* filter) noexcept {
    return Selected(agent).BatchProjectPoints(work, extent, filter);
}

Result<void> NavigationWorldSubsystem::ProjectPointMulti(const Vec3d& point, const Vec3d& extent,
                                                         double minZ, double maxZ,
                                                         Array<NavLocation>& out,
                                                         const NavAgentProperties& agent,
                                                         const NavQueryFilter* filter) noexcept {
    return Selected(agent).ProjectPointMulti(point, extent, minZ, maxZ, out, filter);
}

Result<void> NavigationWorldSubsystem::SearchPathingDistance(
    const Vec3d& origin, double distance, NavPathingDistanceResult& out,
    const NavAgentProperties& agent, const NavQueryFilter* filter) noexcept {
    return Selected(agent).SearchPathingDistance(origin, distance, out, filter);
}

Result<NavLocation> NavigationWorldSubsystem::RandomReachablePointInRadius(
    const Vec3d& origin, double radius, RandomStream& random, const NavAgentProperties& agent,
    const NavQueryFilter* filter) noexcept {
    return Selected(agent).RandomReachablePointInRadius(origin, radius, random, filter);
}

Result<NavLocation> NavigationWorldSubsystem::RandomPointInNavigableRadius(
    const Vec3d& origin, double radius, RandomStream& random, const NavAgentProperties& agent,
    const NavQueryFilter* filter) noexcept {
    return Selected(agent).RandomPointInNavigableRadius(origin, radius, random, filter);
}

NavCrowd* NavigationWorldSubsystem::Crowd() noexcept {
    return crowd_.Get();
}

NavMesh* NavigationWorldSubsystem::CrowdQueryNavMesh(uint32 agentIndex) noexcept {
    // 초기화 전·정리 뒤에는 agent가 없어 빈 navmesh(NotReady)다.
    if (navMeshes_.IsEmpty()) {
        return &empty_;
    }

    return agentIndex < navMeshes_.Size() ? &navMeshes_[agentIndex] : nullptr;
}

Result<Vec3d> NavigationWorldSubsystem::PolyCenter(uint32 agentIndex, NavPolyRef poly) noexcept {
    NavMesh* navMesh = CrowdQueryNavMesh(agentIndex);
    if (navMesh == nullptr) {
        return Result<Vec3d>::Failure(ErrorCode::InvalidArgument);
    }

    return navMesh->PolyCenter(poly);
}

bool NavigationWorldSubsystem::LinkEndPoints(uint32 agentIndex, NavPolyRef poly, Vec3d& start,
                                             Vec3d& end) noexcept {
    NavMesh* navMesh = CrowdQueryNavMesh(agentIndex);
    return navMesh != nullptr && navMesh->LinkEndPoints(poly, start, end);
}

Result<Vec3d> NavigationWorldSubsystem::ClosestPointOnPoly(uint32 agentIndex, NavPolyRef poly,
                                                           const Vec3d& point) noexcept {
    NavMesh* navMesh = CrowdQueryNavMesh(agentIndex);
    if (navMesh == nullptr) {
        return Result<Vec3d>::Failure(ErrorCode::InvalidArgument);
    }

    return navMesh->ClosestPointOnPoly(poly, point);
}

Name NavigationWorldSubsystem::AgentNameFor(const NavAgentProperties& agent) noexcept {
    // World에 이름 pool이 없으면 agent 이름은 설정의 pool에 있고, 부른 쪽은 읽을 수 없다.
    const bool readable = world_ != nullptr && agentNames_ == world_->Objects().Names();
    if (!readable || agents_.IsEmpty() || FindAgent(agent).none) {
        return {};
    }

    return agents_[SelectAgent(agent)].name;
}

Result<Color> NavigationWorldSubsystem::PolyOutline(uint32 agentIndex, NavPolyRef poly,
                                                    Array<Vec3d>& vertices) noexcept {
    vertices.Clear();
    NavMesh* navMesh = CrowdQueryNavMesh(agentIndex);
    if (navMesh == nullptr) {
        return Result<Color>::Failure(ErrorCode::InvalidArgument);
    }

    const auto area = navMesh->PolyArea(poly);
    if (!area) {
        return Result<Color>::Failure(area.Error());
    }

    if (auto read = navMesh->PolyVertices(poly, vertices); !read) {
        return Result<Color>::Failure(read.Error());
    }

    return Result<Color>::Success(navMesh->Areas().DrawColor(area.Value()));
}

void NavigationWorldSubsystem::OnNavigationElementChanged(PrimitiveComponent& primitive,
                                                          NavElementChange change) noexcept {
    // 4.10절 NV4a3a: 색인을 고치고 바뀐 영역(이전·새 상자)을 쌓는다. Tick이 영역을 tile로 바꿔
    // 다시 짓는다. 게임을 끝내는 중(EndPlay의 Actor 정리 — OnWorldEndPlay 전)의 통지는 버린다.
    if (world_ != nullptr && world_->State() == WorldState::EndingPlay) {
        return;
    }

    if (runtimeGeneration_ == NavRuntimeGeneration::Static) {
        // Static(Game·Tryout 기본)은 따라가지 않는다(UE RequiresNavOctree). 빌드 뒤 버리는 바뀜은
        // 처음 한 번 알린다(BeginPlay 뒤 읽힌 메시 등이 조용히 빠지지 않게).
        if (built_ && !ignoredChangeLogged_ && change != NavElementChange::Moved &&
            ClassifyElement(primitive) != NavKind::None) {
            ignoredChangeLogged_ = true;
            Log::Info(navigation::LogNavigation,
                      "Navigation element #{Slot} changed after the navmesh build, but "
                      "Navigation.runtimeGeneration is Static; the navmesh keeps its build (set "
                      "it to Dynamic to follow world changes)",
                      primitive.Handle().slot);
        }

        return;
    }

    // 색인 채우기(첫 전체 빌드) 전 통지는 버린다 — 채우기가 World를 훑어 덮는다.
    if (!dynamic_ || !dynamic_->index.IsActive()) {
        return;
    }

    // 편입 창 레벨의 통지와 내려가는 저장 셀의 해제를 실행 중 바뀜과 가린다(5.5절 NV5d, 8.7.1절).
    const navigation::NavNoticeOrigin origin = change == NavElementChange::Unregistered
                                                   ? RemovalOrigin(primitive)
                                                   : ChangeOrigin(primitive);
    // 주인의 nav 관여 컴포넌트를 대기에 넣는다(2.7.1절 ND58 — 아래 모든 갈래 앞이라 어느 출구든
    // 따른다. 통지 안에서는 판정·대기 넣기만 한다).
    QueueOwnerRelevant(primitive, origin);

    // 이전 항목은 색인에서, 새 종류는 등록·값 바뀜만 다시 나눈다(해제·이동은 다시 판정하지 않는다 —
    // 소유 Actor가 먼저 빠지는 해제 순서).
    navigation::NavDynamicState& state = *dynamic_;
    const ObjectHandle handle = primitive.Handle();
    const navigation::NavIndexedElement* found = state.index.Find(handle);
    const bool indexed = found != nullptr;
    const navigation::NavIndexedElement previous =
        indexed ? *found : navigation::NavIndexedElement{};
    NavKind kind = NavKind::None;
    switch (change) {
    case NavElementChange::Registered:
    case NavElementChange::DataChanged:
        kind = ClassifyElement(primitive);
        break;
    case NavElementChange::Unregistered:
        break;
    case NavElementChange::Moved:
        kind = indexed ? previous.kind : ClassifyElement(primitive);
        break;
    }

    // link는 다음 Tick 처음에 투영한다(6.3.2절 ND27). 해제·관여 끝은 바로 뺀다.
    if (kind == NavKind::Link) {
        primitive.SetNavigationTrackTag(TrackTagOf(runtimeGeneration_, kind));
        if (Result<void> queued = navigation::QueueLinkProjection(*links_, handle, origin);
            !queued) {
            RequestFullRebuild("navigation link queue", queued.Error());
        }

        return;
    }

    if (!indexed && navigation::FindLinkEntry(*links_, handle) != nullptr) {
        primitive.SetNavigationTrackTag(0);
        RemoveNavLink(handle, origin);
        return;
    }

    // DynamicModifiersOnly의 형상은 전체 빌드 때 고정했다(따라가지 않는다 — 리뷰 M2). 버리는
    // 등록·값 바뀜은 Static처럼 처음 한 번 알린다(재확인 L2).
    if (state.frozenIndex.IsActive() && kind == NavKind::Geometry) {
        kind = NavKind::None;
        // 고정 뒤 편입한 데이터 레벨 형상은 고정 형상에 더한다(5.5절 NV5d — 데이터 없는 레벨 형상은
        // 어느 tile에도 없으므로 더하지 않는다, 리뷰 L-1). 셀로 나눈 맵의 저장 셀은 자기 tile이
        // 없어도 더한다. 다른 셀에 든 tile이 그 형상을 담고 있다(8.7.2절 규칙 6).
        const bool cell =
            !origin.adoptedLevel.IsNull() && navigation::IsCellLevel(*world_, origin.adoptedLevel);
        const bool freezes =
            cell ? origin.streaming && AnyAgentStreamsCells() : LevelHasData(origin.adoptedLevel);
        if (freezes && !state.geometryPending) {
            if (Result<void> frozen = FreezeElement(primitive, origin.adoptedLevel); !frozen) {
                Log::Warning(navigation::LogNavigation,
                             "Navigation geometry #{Slot} of an adopted level could not be "
                             "frozen ({Error}); rebuilt navmesh tiles leave it out",
                             handle.slot, ErrorCodeName(frozen.Error()));
            } else if (const navigation::NavIndexedElement* placed = state.frozenIndex.Find(handle);
                       placed != nullptr && cell) {
                PushFrozenDirty(placed->bounds, origin, navigation::NavDirtyFrozen::Added);
            }
        } else if (!cell && !state.geometryPending && !ignoredChangeLogged_ &&
                   change != NavElementChange::Moved) {
            ignoredChangeLogged_ = true;
            Log::Info(navigation::LogNavigation,
                      "Navigation geometry #{Slot} changed after the navmesh build, but "
                      "Navigation.runtimeGeneration is DynamicModifiersOnly; the navmesh keeps "
                      "its built geometry (set it to Dynamic to follow geometry changes)",
                      handle.slot);
        }
    }

    // 표지는 받는 종류만(Moved를 받음), 색인은 따라가는 None이 아닌 모든 종류다. 영역은 받는
    // 종류만 쌓는다.
    primitive.SetNavigationTrackTag(TrackTagOf(runtimeGeneration_, kind));
    if (indexed) {
        PushElementDirty(previous, handle, origin);
    }

    if (kind == NavKind::None) {
        (void)state.index.Remove(handle);
        return;
    }

    // 형상 이동은 scale이 같으면 localBounds를 새 transform으로 옮기고(강체 이동 — 삼각형이
    // transform을 그대로 따름), 아니면 다시 모은다. 장애물·modifier는 늘 다시 모은다(원기둥
    // modifier는 회전을 따르지 않고 수직이라 옮긴 상자가 덮지 못한다 — 재확인 L1, 원소 몇 개라 쌈).
    navigation::NavIndexedElement element;
    const Transform toWorld = ComponentToWorld(primitive);
    if (change == NavElementChange::Moved && indexed && kind == NavKind::Geometry &&
        previous.hasLocalBounds && previous.scale == toWorld.scale) {
        element = previous;
        element.bounds = MovedBounds(previous.localBounds, toWorld);
    } else {
        Result<navigation::NavIndexedElement> collected =
            CollectElement(*world_, areas_, primitive, kind, collectWarnings_);
        if (!collected) {
            RequestFullRebuild("nav element collection", collected.Error());
            return;
        }

        element = collected.Value();
    }

    if (Result<void> placed = PlaceElement(state.index, handle, element); !placed) {
        RequestFullRebuild("nav element index", placed.Error());
        return;
    }

    if (element.bounds.IsValid()) {
        PushElementDirty(element, handle, origin);
    }
}

void NavigationWorldSubsystem::PushElementDirty(
    const navigation::NavIndexedElement& element, ObjectHandle handle,
    const navigation::NavNoticeOrigin& origin) noexcept {
    if (!AcceptsKind(runtimeGeneration_, element.kind)) {
        return;
    }

    // 경계 volume 바뀜은 영역을 쌓지 않고 다음 Tick이 경계를 다시 모아 비교한다(4.10절 NV4a3b
    // 리뷰 M1).
    navigation::NavDynamicState& state = *dynamic_;
    uint8 flags = DirtyFlagOf(element.kind);
    if (element.usesAgentHeight) {
        flags |= navigation::NavDirtyUseAgentHeight;
    }

    WarnLargeArea(element.bounds, flags, handle);
    if (element.kind == NavKind::Bounds) {
        state.boundsChanged = true;
        return;
    }

    if (!state.dirtyAreas.TryPushBack(navigation::NavDirtyArea{element.bounds, flags, origin,
                                                               navigation::NavDirtyFrozen::None})) {
        RequestFullRebuild("dirty area", ErrorCode::OutOfMemory);
    }
}

template <class Visit>
bool NavigationWorldSubsystem::ForEachOwnerRelevant(ObjectHandle owner, Visit&& visit) noexcept {
    // 보통 Actor는 컴포넌트가 몇 개라 스택 버퍼로 한 번에 읽는다(42.13절 L-1).
    World& world = *world_;
    ObjectHandle inlineComponents[NavOwnerComponentInlineCapacity];
    auto count = world.GetComponents(
        owner, Span<ObjectHandle>(inlineComponents, NavOwnerComponentInlineCapacity));
    if (!count) {
        return true;
    }

    const ObjectHandle* first = inlineComponents;
    usize size = count.Value();
    Array<ObjectHandle> heap(NavigationAllocator());
    if (size > NavOwnerComponentInlineCapacity) {
        if (!heap.TryResize(size)) {
            return false;
        }

        (void)world.GetComponents(owner, heap.View());
        first = heap.Data();
    }

    for (usize i = 0; i < size; ++i) {
        const ObjectHandle component = first[i];
        (void)world.With<NavRelevantComponent>(component,
                                               [&](NavRelevantComponent& relevant) noexcept {
                                                   if (relevant.navigationRegistered_) {
                                                       visit(relevant);
                                                   }
                                               });
    }

    return true;
}

void NavigationWorldSubsystem::QueueOwnerRelevant(
    const PrimitiveComponent& primitive, const navigation::NavNoticeOrigin& origin) noexcept {
    const ObjectHandle owner = primitive.GetOwner();
    if (relevantOwners_.Find(owner) == nullptr) {
        return;
    }

    const ObjectHandle source = primitive.Handle();
    if (!ForEachOwnerRelevant(owner, [&](NavRelevantComponent& relevant) noexcept {
            if (relevant.FollowsChangeOf(source)) {
                QueueRelevant(relevant.Handle(), origin);
            }
        })) {
        RequestFullRebuild("nav relevant owner", ErrorCode::OutOfMemory);
    }
}

void NavigationWorldSubsystem::SyncRelevantSubscriptions() noexcept {
    for (auto [owner, registered] : relevantOwners_) {
        (void)registered;
        if (!ForEachOwnerRelevant(owner, [](NavRelevantComponent& relevant) noexcept {
                relevant.SyncTransformSubscription();
            })) {
            Log::Warning(navigation::LogNavigation,
                         "Nav relevant components of Actor #{Slot} could not be listed "
                         "(OutOfMemory); they follow their owner after their next refresh",
                         owner.slot);
        }
    }
}

void NavigationWorldSubsystem::QueueRelevant(ObjectHandle component,
                                             const navigation::NavNoticeOrigin& origin) noexcept {
    // 한 프레임의 여러 통지를 합친다. 처리는 다음 Tick이라 그때는 편입 창이 닫혀 있다.
    if (navigation::NavNoticeOrigin* queued = dynamic_->relevantPending.Find(component)) {
        *queued = navigation::MergeNoticeOrigins(*queued, origin);
    } else if (!dynamic_->relevantPending.Insert(component, origin)) {
        RequestFullRebuild("nav relevant queue", ErrorCode::OutOfMemory);
    }
}

bool NavigationWorldSubsystem::AcceptsRelevantChange() noexcept {
    if (world_ == nullptr || world_->State() == WorldState::EndingPlay) {
        return false;
    }

    if (runtimeGeneration_ == NavRuntimeGeneration::Static) {
        // 빌드 뒤 바뀜은 Primitive와 같이 처음 한 번 알린다.
        if (built_ && !ignoredChangeLogged_) {
            ignoredChangeLogged_ = true;
            Log::Info(navigation::LogNavigation,
                      "A nav relevant component changed after the navmesh build, but "
                      "Navigation.runtimeGeneration is Static; the navmesh keeps its build (set "
                      "it to Dynamic to follow world changes)");
        }

        return false;
    }

    // 색인 채우기 전 바뀜은 버린다 — 채우기가 World를 훑어 덮는다.
    return dynamic_ && dynamic_->index.IsActive();
}

Result<void>
NavigationWorldSubsystem::RegisterNavRelevant(NavRelevantComponent& component) noexcept {
    const ObjectHandle owner = component.GetOwner();
    if (uint32* registered = relevantOwners_.Find(owner)) {
        ++*registered;
    } else if (auto inserted = relevantOwners_.Insert(owner, 1u); !inserted) {
        Log::Warning(navigation::LogNavigation,
                     "Nav relevant component #{Slot} could not register with navigation: {Error}",
                     component.Handle().slot, ErrorCodeName(inserted.Error()));
        return Result<void>::Failure(inserted.Error());
    }

    if (AcceptsRelevantChange()) {
        QueueRelevant(component.Handle(), ChangeOrigin(component));
    }

    return Result<void>::Success();
}

void NavigationWorldSubsystem::UpdateNavRelevant(NavRelevantComponent& component) noexcept {
    if (AcceptsRelevantChange()) {
        QueueRelevant(component.Handle(), ChangeOrigin(component));
    }
}

void NavigationWorldSubsystem::UnregisterNavRelevant(NavRelevantComponent& component) noexcept {
    // 장부 일은 언제나 바로 한다(2.7.1절 — 관문은 색인·dirty에만).
    const ObjectHandle handle = component.Handle();
    if (uint32* registered = relevantOwners_.Find(component.GetOwner())) {
        if (--*registered == 0) {
            (void)relevantOwners_.Erase(component.GetOwner());
        }
    }

    if (!dynamic_) {
        return;
    }

    (void)dynamic_->relevantPending.Erase(handle);
    const navigation::NavIndexedElement* found = dynamic_->index.Find(handle);
    if (!dynamic_->index.IsActive() || found == nullptr) {
        return;
    }

    const navigation::NavIndexedElement previous = *found;
    (void)dynamic_->index.Remove(handle);
    // 게임을 끝내는 중(Actor 정리)에는 tile을 다시 짓지 않는다.
    if (world_ != nullptr && world_->State() != WorldState::EndingPlay) {
        PushElementDirty(previous, handle, RemovalOrigin(component));
    }
}

void NavigationWorldSubsystem::ProcessPendingRelevant() noexcept {
    navigation::NavDynamicState& state = *dynamic_;
    if (state.relevantPending.IsEmpty()) {
        return;
    }

    Array<PendingRelevant> items(NavigationAllocator());
    if (!items.TryReserve(state.relevantPending.Count())) {
        RequestFullRebuild("nav relevant queue", ErrorCode::OutOfMemory);
        return;
    }

    for (auto [component, origin] : state.relevantPending) {
        (void)items.TryPushBack(PendingRelevant{component, origin});
    }

    state.relevantPending.Clear();
    algo::Sort(items.View(), [](const PendingRelevant& a, const PendingRelevant& b) noexcept {
        return ObjectHandleLess(a.component, b.component);
    });
    for (const PendingRelevant& item : items) {
        const ObjectHandle handle = item.component;
        (void)world_->With<NavRelevantComponent>(
            handle, [&](NavRelevantComponent& component) noexcept {
                if (component.navigationRegistered_ && component.IsRegistered() &&
                    !world_->IsPendingDestroy(handle)) {
                    component.SyncTransformSubscription();
                    RecollectRelevant(component, item.origin);
                }
            });
        if (fullRebuildRequested_) {
            return;
        }
    }
}

void NavigationWorldSubsystem::RecollectRelevant(
    NavRelevantComponent& component, const navigation::NavNoticeOrigin& origin) noexcept {
    // Primitive 통지와 같은 규칙: 이전 상자 dirty → 다시 모음 → 색인 → 새 상자 dirty(2.7.1절).
    navigation::NavDynamicState& state = *dynamic_;
    const ObjectHandle handle = component.Handle();
    if (const navigation::NavIndexedElement* found = state.index.Find(handle)) {
        PushElementDirty(*found, handle, origin);
    }

    ++relevantCollectCount_;
    Result<navigation::NavIndexedElement> collected =
        CollectRelevantElement(*world_, areas_, handle, collectWarnings_);
    if (!collected) {
        RequestFullRebuild("nav relevant collection", collected.Error());
        return;
    }

    const navigation::NavIndexedElement& element = collected.Value();
    if (element.kind == NavKind::None) {
        (void)state.index.Remove(handle);
        return;
    }

    if (Result<void> placed = PlaceElement(state.index, handle, element); !placed) {
        RequestFullRebuild("nav element index", placed.Error());
        return;
    }

    if (element.bounds.IsValid()) {
        PushElementDirty(element, handle, origin);
    }
}

usize NavigationWorldSubsystem::FrozenIndexCount() const noexcept {
    return dynamic_ ? dynamic_->frozenGeometry.indices.Size() - dynamic_->frozenGarbage : 0;
}

usize NavigationWorldSubsystem::FrozenHeightfieldCount() const noexcept {
    return dynamic_
               ? dynamic_->frozenGeometry.heightfields.Size() - dynamic_->frozenHeightfieldGarbage
               : 0;
}

usize NavigationWorldSubsystem::FrozenStoredHeightfieldCount() const noexcept {
    return dynamic_ ? dynamic_->frozenGeometry.heightfields.Size() : 0;
}

usize NavigationWorldSubsystem::FrozenInstancedCount() const noexcept {
    return dynamic_ ? dynamic_->frozenGeometry.instancedSurfaces.Size() -
                          dynamic_->frozenInstancedGarbage
                    : 0;
}

usize NavigationWorldSubsystem::FrozenStoredIndexCount() const noexcept {
    return dynamic_ ? dynamic_->frozenGeometry.indices.Size() : 0;
}

Result<void> NavigationWorldSubsystem::FillModifierIndex() noexcept {
    navigation::NavDynamicState& state = *dynamic_;
    World& world = *world_;
    Array<ObjectHandle> components(NavigationAllocator());
    if (Result<void> listed = CollectNavComponentHandles(world, components); !listed) {
        return listed;
    }

    if (Result<void> linked = RefreshLinkTable(components.View()); !linked) {
        return linked;
    }

    state.index.Deactivate();
    if (Result<void> activated = state.index.Activate(); !activated) {
        return activated;
    }

    if (!state.frozenIndex.IsActive()) {
        if (Result<void> activated = state.frozenIndex.Activate(); !activated) {
            state.index.Deactivate();
            return activated;
        }

        state.geometryPending = true;
    }

    for (const ObjectHandle component : components) {
        Result<void> placed = Result<void>::Success();
        (void)world.With<PrimitiveComponent>(
            component, [&](PrimitiveComponent& primitive) noexcept {
                if (!primitive.IsRegistered()) {
                    return;
                }

                const NavKind kind = ClassifyElement(primitive);
                primitive.SetNavigationTrackTag(TrackTagOf(runtimeGeneration_, kind));
                if (kind == NavKind::None || kind == NavKind::Geometry || kind == NavKind::Link) {
                    return;
                }

                Result<navigation::NavIndexedElement> collected =
                    CollectElement(world, areas_, primitive, kind, collectWarnings_);
                placed = collected ? PlaceElement(state.index, component, collected.Value())
                                   : Result<void>::Failure(collected.Error());
            });
        // 색인을 켜기 전에 등록된 nav 관여 컴포넌트의 통지는 버렸다. 여기서 채운다(2.7.1절).
        (void)world.With<NavRelevantComponent>(
            component, [&](NavRelevantComponent& relevant) noexcept {
                if (!relevant.IsRegistered() || !relevant.navigationRegistered_) {
                    return;
                }

                Result<navigation::NavIndexedElement> collected =
                    CollectRelevantElement(world, areas_, component, collectWarnings_);
                if (!collected) {
                    placed = Result<void>::Failure(collected.Error());
                } else if (collected.Value().kind != NavKind::None) {
                    placed = PlaceElement(state.index, component, collected.Value());
                }
            });
        if (!placed) {
            state.index.Deactivate();
            return placed;
        }
    }

    SyncRelevantSubscriptions();
    if (Result<void> pushed = PushUnstoredElements(); !pushed) {
        state.index.Deactivate();
        return pushed;
    }

    return Result<void>::Success();
}

Result<void> NavigationWorldSubsystem::PushUnstoredElements() noexcept {
    // 셀로 나눈 맵의 저장한 tile은 주 Level과 저장 셀만 담았다. 색인을 켜기 전이나 새 주 데이터가
    // 붙기 전에 올라온 다른 레벨의 요소는 여기서 실행 중 바뀜으로 쌓는다. 실패하면 쌓은 것을
    // 되돌린다.
    if (!AnyAgentStreamsCells()) {
        return Result<void>::Success();
    }

    navigation::NavDynamicState& state = *dynamic_;
    World& world = *world_;
    const usize first = state.dirtyAreas.Size();
    bool pushed = true;
    auto push = [&](const Box<double>& bounds, uint8 flags, const Component& component) noexcept {
        if (!pushed || !bounds.IsValid() || IsStoredLevel(LevelOfComponent(component))) {
            return;
        }

        navigation::NavDirtyArea area;
        area.bounds = bounds;
        area.flags = flags;
        area.streamedAgentsOnly = true;
        pushed = state.dirtyAreas.TryPushBack(area).IsOk();
    };
    state.index.ForEach([&](ObjectHandle handle,
                            const navigation::NavIndexedElement& element) noexcept {
        if (!AcceptsKind(runtimeGeneration_, element.kind)) {
            return;
        }

        const uint8 height =
            element.usesAgentHeight ? navigation::NavDirtyUseAgentHeight : uint8{0};
        (void)world.With<Component>(handle, [&](Component& component) noexcept {
            push(element.bounds, static_cast<uint8>(DirtyFlagOf(element.kind) | height), component);
        });
    });
    for (const navigation::NavLinkEntry& entry : links_->entries) {
        (void)world.With<Component>(entry.component, [&](Component& component) noexcept {
            push(entry.bounds, DirtyFlagOf(NavKind::Link), component);
        });
    }

    if (!pushed) {
        (void)state.dirtyAreas.TryResize(first);
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    return Result<void>::Success();
}

Result<void> NavigationWorldSubsystem::FreezeElement(const PrimitiveComponent& primitive,
                                                     ObjectHandle level) noexcept {
    navigation::NavDynamicState& state = *dynamic_;
    const ObjectHandle handle = primitive.Handle();
    // 편입 창에서 값이 바뀐 요소는 옛 범위를 버리고 다시 고정한다(레벨 목록에는 이미 있다).
    bool listed = false;
    if (const navigation::NavFrozenRange* old = state.frozenRanges.Find(handle); old != nullptr) {
        state.DiscardFrozen(*old);
        (void)state.frozenRanges.Erase(handle);
        (void)state.frozenIndex.Remove(handle);
        listed = true;
    }

    NavGeometry& geometry = state.frozenGeometry;
    const PhysicsSettings physics = WorldPhysicsSettings(*world_);
    NavCollectedRange range = BeginRange(handle, geometry);
    // 실패·버림에서 더한 형상은 버린 것으로 센다(다음 다시 채우기가 거둔다).
    auto discard = [&]() noexcept {
        EndRange(range, geometry);
        state.DiscardFrozen(range.FrozenRange());
    };
    if (Result<void> collected =
            CollectNavElements(*world_, physics, areas_, Span<const ObjectHandle>(&handle, 1),
                               geometry, &collectWarnings_);
        !collected) {
        discard();
        return collected;
    }

    EndRange(range, geometry);
    if (!range.HasSurface()) {
        // 형상으로 나눈 요소에 표면이 없다(충돌 body 없음 등 — 조용히 빠지지 않게 남긴다).
        Log::Debug(navigation::LogNavigation,
                   "Navigation geometry #{Slot} has no surface to freeze", handle.slot);
        CompactFrozenGeometryIfWasteful();
        return Result<void>::Success();
    }

    const navigation::NavIndexedElement element =
        MakeElement(primitive, NavKind::Geometry, geometry, range);
    if (Result<void> placed = PlaceElement(state.frozenIndex, handle, element); !placed) {
        discard();
        return placed;
    }

    // 유효하지 않은 상자는 PlaceElement가 Warning 뒤 뺐다.
    if (state.frozenIndex.Find(handle) == nullptr) {
        discard();
        return Result<void>::Success();
    }

    auto rollback = [&](ErrorCode error) noexcept {
        (void)state.frozenIndex.Remove(handle);
        (void)state.frozenRanges.Erase(handle);
        discard();
        return Result<void>::Failure(error);
    };
    if (auto inserted = state.frozenRanges.Insert(handle, range.FrozenRange()); !inserted) {
        return rollback(inserted.Error());
    }

    if (level.IsNull() || listed) {
        CompactFrozenGeometryIfWasteful();
        return Result<void>::Success();
    }

    Array<ObjectHandle>* owned = state.frozenByLevel.Find(level);
    if (owned == nullptr) {
        if (auto inserted =
                state.frozenByLevel.Insert(level, Array<ObjectHandle>(NavigationAllocator()));
            !inserted) {
            return rollback(inserted.Error());
        }

        owned = state.frozenByLevel.Find(level);
    }

    if (owned == nullptr || !owned->TryPushBack(handle)) {
        return rollback(ErrorCode::OutOfMemory);
    }

    return Result<void>::Success();
}

Result<void> NavigationWorldSubsystem::FreezeWorldGeometry() noexcept {
    navigation::NavDynamicState& state = *dynamic_;
    World& world = *world_;
    Array<ObjectHandle> components(NavigationAllocator());
    if (Result<void> listed = CollectNavComponentHandles(world, components, RetiredLevels());
        !listed) {
        return listed;
    }

    auto reset = [&]() noexcept {
        state.frozenRanges.Clear();
        state.frozenByLevel.Clear();
        state.frozenGeometry = NavGeometry();
        state.frozenGarbage = 0;
        state.frozenHeightfieldGarbage = 0;
        state.frozenInstancedGarbage = 0;
        state.frozenIndex.Deactivate();
        return state.frozenIndex.Activate();
    };
    if (Result<void> activated = reset(); !activated) {
        return activated;
    }

    const bool streams = AnyAgentStreamsCells();
    for (const ObjectHandle component : components) {
        Result<void> frozen = Result<void>::Success();
        (void)world.With<PrimitiveComponent>(
            component, [&](PrimitiveComponent& primitive) noexcept {
                if (!primitive.IsRegistered() || ClassifyElement(primitive) != NavKind::Geometry) {
                    return;
                }

                // 저장한 navmesh에 들지 않은 셀의 형상은 넣지 않는다(8.7.2절 규칙 6 — Static의
                // 결과와 같게).
                const ObjectHandle level = LevelOfComponent(primitive);
                if (!streams || !LeavesGeometryOut(level)) {
                    frozen = FreezeElement(primitive, level);
                }
            });
        if (!frozen) {
            (void)reset();
            return frozen;
        }
    }

    state.geometryPending = false;
    ++geometryFreezeCount_;
    return Result<void>::Success();
}

void NavigationWorldSubsystem::DropFrozenLevel(ObjectHandle level) noexcept {
    navigation::NavDynamicState& state = *dynamic_;
    Array<ObjectHandle>* owned = state.frozenByLevel.Find(level);
    if (owned == nullptr) {
        return;
    }

    // 저장할 때 비어 있던 자리에 이 형상으로 지은 tile은 떼어 줄 셀이 없다. 다시 지어 지운다.
    const bool rebuilds =
        state.index.IsActive() && AnyAgentStreamsCells() && navigation::IsCellLevel(*world_, level);
    const navigation::NavNoticeOrigin origin{ObjectHandle{}, true};
    for (const ObjectHandle handle : *owned) {
        const navigation::NavFrozenRange* range = state.frozenRanges.Find(handle);
        if (range == nullptr) {
            continue;
        }

        const navigation::NavIndexedElement* element = state.frozenIndex.Find(handle);
        if (rebuilds && element != nullptr) {
            PushFrozenDirty(element->bounds, origin, navigation::NavDirtyFrozen::Removed);
        }

        state.DiscardFrozen(*range);
        (void)state.frozenRanges.Erase(handle);
        (void)state.frozenIndex.Remove(handle);
    }

    (void)state.frozenByLevel.Erase(level);
    CompactFrozenGeometryIfWasteful();
}

void NavigationWorldSubsystem::CompactFrozenGeometryIfWasteful() noexcept {
    navigation::NavDynamicState& state = *dynamic_;
    const usize liveIndices = state.frozenGeometry.indices.Size() - state.frozenGarbage;
    const usize liveHeightfields =
        state.frozenGeometry.heightfields.Size() - state.frozenHeightfieldGarbage;
    const usize liveInstanced =
        state.frozenGeometry.instancedSurfaces.Size() - state.frozenInstancedGarbage;
    if (state.frozenGarbage > liveIndices || state.frozenHeightfieldGarbage > liveHeightfields ||
        state.frozenInstancedGarbage > liveInstanced) {
        CompactFrozenGeometry();
    }
}

void NavigationWorldSubsystem::CompactFrozenGeometry() noexcept {
    navigation::NavDynamicState& state = *dynamic_;
    NavGeometry compacted;
    HashMap<ObjectHandle, navigation::NavFrozenRange> ranges(NavigationAllocator());
    bool ok = true;
    state.frozenRanges.ForEach([&](const ObjectHandle& handle,
                                   const navigation::NavFrozenRange& range) noexcept {
        if (!ok) {
            return;
        }

        NavCollectedRange copied = BeginRange(handle, compacted);
        ok =
            navigation::AppendFrozenSurface(state.frozenGeometry, range, nullptr, compacted).IsOk();
        EndRange(copied, compacted);
        ok = ok && ranges.Insert(handle, copied.FrozenRange()).IsOk();
    });
    // 할당에 실패하면 지금 형상을 둔다(다음 빼기 때 다시 한다 — 쓰레기는 쓰임에 영향이 없다).
    if (!ok) {
        return;
    }

    state.frozenGeometry = Move(compacted);
    state.frozenRanges = Move(ranges);
    state.frozenGarbage = 0;
    state.frozenHeightfieldGarbage = 0;
    state.frozenInstancedGarbage = 0;
}

void NavigationWorldSubsystem::BumpAttachStamp(usize agent) noexcept {
    if (dynamic_ && agent < dynamic_->pending.Size()) {
        ++dynamic_->pending[agent].attachStamp;
    }
}

void NavigationWorldSubsystem::QueueRestoredTile(usize agent, NavTileCoord coord) noexcept {
    if (!dynamic_ || agent >= dynamic_->pending.Size() || !dynamic_->index.IsActive()) {
        return;
    }

    if (!RequeueTile(dynamic_->pending[agent], coord)) {
        RequestFullRebuild("pending tiles", ErrorCode::OutOfMemory);
    }
}

Result<void> NavigationWorldSubsystem::CommitRebuiltTiles(usize agent,
                                                          Span<NavTileData> tiles) noexcept {
    if (const navigation::NavTileJobTestHooks* hooks = navigation::TileJobHooksForTesting();
        hooks != nullptr && hooks->failCommit != ErrorCode::None) {
        return Result<void>::Failure(hooks->failCommit);
    }

    NavMesh& navMesh = navMeshes_[agent];
    usize commitCount = tiles.Size();
    // 데이터 모드 navmesh는 데이터 tile 수만큼 자리를 잡았으므로 새 좌표가 자리를 넘을 수
    // 있다(5.5절 NV5d — 자리 키우기는 붙이기와 같은 두 배). 새 좌표(지금 tile이 없고 다각형이
    // 있음)를 뒤로 모아 상한이면 그것만 버린다(리뷰 N-3).
    if (DataModeCaptured(agent)) {
        usize kept = 0;
        for (usize i = 0; i < tiles.Size(); ++i) {
            const bool added = !tiles[i].IsEmpty() && !TileExistsAt(navMesh, tiles[i].Coord());
            if (!added) {
                if (i != kept) {
                    NavTileData moved = Move(tiles[i]);
                    tiles[i] = Move(tiles[kept]);
                    tiles[kept] = Move(moved);
                }

                ++kept;
            }
        }

        const usize added = tiles.Size() - kept;
        const uint64 needed = uint64{navMesh.TileCount()} + added;
        const uint64 pool = navMesh.TilePoolSize();
        if (needed > pool) {
            const uint64 grown = math::Min(math::Max(pool * 2u, needed), navigation::NavMaxTiles);
            ErrorCode error = ErrorCode::CapacityExceeded;
            if (needed <= grown) {
                Result<void> resized =
                    NavMeshBuilder::ResizeTilePool(navMesh, static_cast<uint32>(grown));
                if (!resized && resized.Error() == ErrorCode::OutOfMemory) {
                    return resized;
                }

                error = resized ? ErrorCode::None : resized.Error();
            }

            if (error != ErrorCode::None) {
                Log::Warning(navigation::LogNavigation,
                             "Navmesh of supported agent {Index} has no room for {Count} new "
                             "rebuilt tiles ({Error}); they are dropped",
                             agent, added, ErrorCodeName(error));
                commitCount = kept;
            }
        }
    }

    if (Result<void> committed =
            NavMeshBuilder::CommitTiles(navMesh, Span<NavTileData>(tiles.Data(), commitCount));
        !committed) {
        // 앞 tile은 붙었을 수 있다 — smart link를 표와 맞춘 뒤 돌아간다(6.11절 ND48).
        PaintCustomLinks(agent, {}, true);
        return committed;
    }

    // 쓸 수 없는 link를 알리고(6.2절 ND26 — link마다 agent마다 한 번) 붙인 tile의 smart link를 표와
    // 맞춘다(6.11절 ND48).
    for (usize i = 0; i < commitCount; ++i) {
        navigation::WarnDroppedLinks(*links_, agent, tiles[i].DroppedLinks());
        const NavTileCoord coord = tiles[i].Coord();
        PaintCustomLinks(agent, Span<const NavTileCoord>(&coord, 1), false);
    }

    // 다시 지어 tile이 생긴 좌표는 미상주가 아니다(리뷰 N-4 — 붙이기 commit과 같다).
    if (NavMesh::State* state = NavMeshInternal::MutableStateOf(navMesh);
        state != nullptr && !state->unloadedTiles.IsEmpty()) {
        for (usize i = 0; i < commitCount; ++i) {
            if (TileExistsAt(navMesh, tiles[i].Coord())) {
                (void)state->unloadedTiles.Erase(navigation::TileKeyOf(tiles[i].Coord()));
            }
        }
    }

    NoteRebuiltTiles(agent, Span<const NavTileData>(tiles.Data(), commitCount));
    return Result<void>::Success();
}

usize NavigationWorldSubsystem::NavLinkCount() const noexcept {
    usize count = 0;
    if (links_) {
        for (const navigation::NavLinkEntry& entry : links_->entries) {
            count += entry.links.Size();
        }
    }

    return count;
}

usize NavigationWorldSubsystem::PendingNavLinkCount() const noexcept {
    return links_ ? links_->pending.Size() : 0;
}

double NavigationWorldSubsystem::LinkBoundsHeight() const noexcept {
    // 빌더 높이 제외 여유(maxStepHeight + 2 × cellHeight — 6.3.1절 개정 55)보다 작지 않아야
    // 남는 link의 dirty·tile 수집이 그 tile 높이 범위에 닿는다.
    double height = 0.0;
    for (const NavAgentConfig& config : agents_) {
        height = math::Max(height, static_cast<double>(config.agent.maxStepHeight) +
                                       2.0 * static_cast<double>(config.generation.cellHeight));
    }

    return height;
}

Result<void>
NavigationWorldSubsystem::RefreshLinkTable(Span<const ObjectHandle> components) noexcept {
    navigation::NavLinkTable& table = *links_;
    World& world = *world_;
    // 옛 원소는 값이 같은 link의 번호·표지를 이어받는 데 쓴다(전체 다시 짓기가 Warning을
    // 되풀이하지 않는다 — 6.3.2절 개정 55).
    Array<navigation::NavLinkEntry> previous = Move(table.entries);
    table.entries = Array<navigation::NavLinkEntry>(previous.GetAllocator());
    table.pending.Clear();
    const double boundsHeight = LinkBoundsHeight();
    for (const ObjectHandle component : components) {
        if (world.IsPendingDestroy(component)) {
            continue;
        }

        navigation::NavLinkEntry entry;
        bool live = false;
        Result<void> projected = Result<void>::Success();
        (void)world.With<NavLinkSourceComponent>(
            component, [&](NavLinkSourceComponent& link) noexcept {
                if (!link.IsRegistered() || !link.CanEverAffectNavigation()) {
                    return;
                }

                live = true;
                projected = navigation::ProjectLinkComponent(
                    world, areas_, boundsHeight, link, {},
                    navigation::FindLinkEntryIn(previous.View(), component), table, entry);
            });
        if (!projected) {
            return projected;
        }

        if (!live) {
            continue;
        }

        if (Result<void> inserted =
                table.entries.TryInsert(Move(entry), navigation::LinkEntrySlot(table, component));
            !inserted) {
            return inserted;
        }
    }

    return Result<void>::Success();
}

void NavigationWorldSubsystem::ProjectPendingLinks() noexcept {
    navigation::NavLinkTable& table = *links_;
    if (table.pending.IsEmpty()) {
        return;
    }

    // handle 순으로 투영한다(owner 번호가 통지 차례와 무관하다).
    algo::Sort(table.pending.View(), [](const navigation::NavPendingLink& a,
                                        const navigation::NavPendingLink& b) noexcept {
        return ObjectHandleLess(a.component, b.component);
    });
    World& world = *world_;
    const double boundsHeight = LinkBoundsHeight();
    for (const navigation::NavPendingLink& item : table.pending) {
        navigation::NavLinkEntry fresh;
        bool live = false;
        Result<void> projected = Result<void>::Success();
        if (!world.IsPendingDestroy(item.component)) {
            (void)world.With<NavLinkSourceComponent>(
                item.component, [&](NavLinkSourceComponent& link) noexcept {
                    if (!link.IsRegistered() || !link.CanEverAffectNavigation()) {
                        return;
                    }

                    live = true;
                    projected = navigation::ProjectLinkComponent(
                        world, areas_, boundsHeight, link, {},
                        navigation::FindLinkEntry(table, item.component), table, fresh);
                });
        }

        if (!projected) {
            RequestFullRebuild("navigation link projection", projected.Error());
            continue;
        }

        const usize slot = navigation::LinkEntrySlot(table, item.component);
        const bool exists =
            slot < table.entries.Size() && table.entries[slot].component == item.component;
        if (exists) {
            PushLinkDirty(table.entries[slot].bounds, item.component, item.origin);
        }

        if (!live) {
            if (exists) {
                (void)table.entries.TryRemoveAt(slot);
            }

            continue;
        }

        PushLinkDirty(fresh.bounds, item.component, item.origin);
        if (exists) {
            table.entries[slot] = Move(fresh);
        } else if (Result<void> inserted = table.entries.TryInsert(Move(fresh), slot); !inserted) {
            RequestFullRebuild("navigation link table", inserted.Error());
        }
    }

    table.pending.Clear();
}

void NavigationWorldSubsystem::RemoveNavLink(ObjectHandle component,
                                             const navigation::NavNoticeOrigin& origin) noexcept {
    navigation::NavLinkTable& table = *links_;
    for (usize i = 0; i < table.pending.Size(); ++i) {
        if (table.pending[i].component == component) {
            (void)table.pending.TryRemoveAt(i);
            break;
        }
    }

    const usize slot = navigation::LinkEntrySlot(table, component);
    if (slot < table.entries.Size() && table.entries[slot].component == component) {
        PushLinkDirty(table.entries[slot].bounds, component, origin);
        (void)table.entries.TryRemoveAt(slot);
    }
}

void NavigationWorldSubsystem::PushLinkDirty(const Box<double>& bounds, ObjectHandle source,
                                             const navigation::NavNoticeOrigin& origin) noexcept {
    if (!dynamic_ || !bounds.IsValid() || !AcceptsKind(runtimeGeneration_, NavKind::Link)) {
        return;
    }

    const uint8 flags = DirtyFlagOf(NavKind::Link);
    WarnLargeArea(bounds, flags, source);
    if (!dynamic_->dirtyAreas.TryPushBack(
            navigation::NavDirtyArea{bounds, flags, origin, navigation::NavDirtyFrozen::None})) {
        RequestFullRebuild("dirty area", ErrorCode::OutOfMemory);
    }
}

bool NavigationWorldSubsystem::RequeueLevelDataTiles() noexcept {
    navigation::NavDynamicState& state = *dynamic_;
    // 채우기는 link 대기를 비우고 색인을 지금 상자로 바꾼다. 대기 중인 바뀜의 옛 상자가 사라지지
    // 않게 먼저 처리한다. 처리가 요청을 보고 도중에 그치지 않도록 요청을 잠시 내린다. 처리에
    // 실패해도 채우기가 World를 다시 읽는다.
    if (state.index.IsActive()) {
        fullRebuildRequested_ = false;
        ProjectPendingLinks();
        ProcessPendingRelevant();
        fullRebuildRequested_ = true;
    }

    // 실패하면 채우기가 쌓은 영역을 되돌린다(다음 Tick이 다시 채운다).
    const usize pushedFrom = state.dirtyAreas.Size();
    auto retry = [&]() noexcept {
        (void)state.dirtyAreas.TryResize(pushedFrom);
        return false;
    };
    if (Result<void> filled = FillModifierIndex(); !filled) {
        return retry();
    }

    // 아직 처리하지 않은 실행 중 바뀜은 올라오지 않은 좌표에도 닿는다. 버리기 전에 바뀐 좌표에
    // 적는다(8.7.2절 규칙 8).
    Array<NavTileCoord> coords(NavigationAllocator());
    for (usize agent = 0; agent < navMeshes_.Size(); ++agent) {
        coords.Clear();
        if (StreamsCells(agent) && !ListStreamedDirtyTiles(agent, coords)) {
            return retry();
        }
    }

    if (!RequeueKeptTiles(0)) {
        return retry();
    }

    state.dirtyAreas.Clear();
    return true;
}

} // namespace rocks

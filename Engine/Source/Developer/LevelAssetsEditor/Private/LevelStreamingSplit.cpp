#include "LevelStreamingSplit.h"

#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Base/Compiler.h>
#include <ContentHashing/DeriveGuid.h>
#include <Core/Algorithms.h>
#include <Core/Diagnostics/Log.h>
#include <LevelAssets/StreamingActorDescriptor.generated.h>
#include <LevelAssets/StreamingCellLimits.h>
#include <LevelAssets/StreamingCellRecord.h>
#include <LevelAssetsEditor/LevelAssetsEditor.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/String.h>
#include <World/Actor.generated.h>
#include <World/ActorReferences.h>
#include <World/EntityRemap.h>
#include <World/Level.generated.h>
#include <World/LevelCellSplit.h>
#include <World/LevelStrip.h>
#include <World/World.h>
#include <World/WorldSettings.generated.h>
#include <World/WorldSettings.h>

#include "LevelEntityOrder.h"
#include "LevelNavigationLayers.h"

namespace rocks::level_detail {

namespace level_streaming_split {

constexpr LogCategory LogLevelStreamingSplit{"LevelAssets"};

// 레벨 하나를 셀로 나눈다.
class LevelSplitter {
public:
    LevelSplitter(ObjectRegistry& registry, const ObjectAccessContext& access, ObjectHandle level,
                  LevelStreamingSplitState& state) noexcept
        : allocator_(state.allocator), registry_(registry), access_(access), level_(level),
          state_(state), actors_(allocator_), placements_(allocator_), referrers_(allocator_),
          layerAssets_(allocator_), layerTypes_(allocator_), actorRows_(allocator_),
          placementRows_(allocator_), matched_(allocator_), handleRows_(allocator_),
          referencesLevel_(allocator_) {
    }

    Result<void> Run(Array<RootRef<Level>>& cells) noexcept {
        if (auto read = ReadLevel(); !read) {
            return Forward(read.Error());
        }

        if (auto read = ReadSettings(); !read) {
            return Forward(read.Error());
        }

        if (enabled_ != state_.enabled) {
            return Stale(Guid{}, "the streaming setting changed");
        }

        if (!enabled_) {
            return Result<void>::Success();
        }

        if (auto read = ReadRecords(); !read) {
            return Forward(read.Error());
        }

        if (auto checked = CheckRows(); !checked) {
            return Forward(checked.Error());
        }

        if (auto opened = OpenLayers(); !opened) {
            return Forward(opened.Error());
        }

        if (auto built = BuildCells(); !built) {
            return Forward(built.Error());
        }

        state_.layerTypes = Move(layerTypes_);
        if (auto split = Split(cells); !split) {
            return Forward(split.Error());
        }

        return Result<void>::Success();
    }

    // 스트리밍 행을 본문과 대조만 한다.
    Result<void> Check() noexcept {
        if (auto read = ReadLevel(); !read) {
            return Forward(read.Error());
        }

        if (auto read = ReadRecords(); !read) {
            return Forward(read.Error());
        }

        auto checked = CheckRows();
        if (!checked) {
            return Forward(checked.Error());
        }

        return checked;
    }

private:
    // 배치 원소 하나다.
    struct PlacementFact {
        TypeId type{};
        // 원소의 행 값이다(구운 배치가 아니면 인스턴스 Guid). 원소가 비었거나 읽을 hook이 없으면 빈
        // 값이다.
        Guid instance;
    };

    // 진단을 이미 두었으면 그대로, 아니면 코드 없는 실패로 돌려준다.
    Result<void> Forward(ErrorCode error) noexcept {
        if (reported_) {
            return Result<void>::Failure(error);
        }

        return Report(AssetDiagnosticCode::None, error, AssetId{});
    }

    Result<void> Report(AssetDiagnosticCode code, ErrorCode error, AssetId related) noexcept {
        reported_ = true;
        return state_.host->Fail(code, error, related);
    }

    Result<void> Stale(const Guid& entity, StringView reason) noexcept {
        Log::Error(LogLevelStreamingSplit,
                   "Level {Level} streaming descriptors do not match its body: {Reason} (entity "
                   "{Entity}); resave the level",
                   state_.level.value, reason, entity);
        return Report(AssetDiagnosticCode::StreamingDescriptorsStale, ErrorCode::CorruptData,
                      AssetId{});
    }

    Result<void> ReadLevel() noexcept {
        auto borrowed = registry_.Resolve<Level>(access_, level_);
        if (!borrowed) {
            return Result<void>::Failure(borrowed.Error());
        }

        auto owner = borrowed.Value().Get();
        if (!owner) {
            return Result<void>::Failure(owner.Error());
        }

        script_ = owner.Value()->LevelScriptActor();
        return actors_.TryAppend(owner.Value()->Actors());
    }

    // 배치 기록과 펼친 노드 참조 행을 읽는다.
    Result<void> ReadRecords() noexcept {
        auto borrowed = registry_.Resolve<Level>(access_, level_);
        if (!borrowed) {
            return Result<void>::Failure(borrowed.Error());
        }

        auto owner = borrowed.Value().Get();
        if (!owner) {
            return Result<void>::Failure(owner.Error());
        }

        const Level& level = *owner.Value();
        for (const LevelExpandedReference& row : level.ExpandedReferences()) {
            if (IsLooseReferenceRow(registry_, access_, row)) {
                continue;
            }

            if (auto pushed = referrers_.TryPushBack(row.referrer.Handle()); !pushed) {
                return pushed;
            }
        }

        for (const InstancedStruct<>& element : level.Placements()) {
            auto fact = ReadPlacement(element);
            if (!fact) {
                return Result<void>::Failure(fact.Error());
            }

            if (auto pushed = placements_.TryPushBack(fact.Value()); !pushed) {
                return pushed;
            }
        }

        return Result<void>::Success();
    }

    Result<PlacementFact> ReadPlacement(const InstancedStruct<>& element) const noexcept {
        PlacementFact fact;
        if (element.IsEmpty()) {
            return Result<PlacementFact>::Success(fact);
        }

        fact.type = element.Type().Id();
        const auto* hook = static_cast<const EntityRemapPlacementHook*>(
            state_.hooks->FindExtension(fact.type, LevelPlacementRemapExtension));
        if (hook == nullptr || hook->instance == nullptr) {
            return Result<PlacementFact>::Success(fact);
        }

        auto instance = hook->instance(element);
        if (!instance) {
            return Result<PlacementFact>::Failure(instance.Error());
        }

        fact.instance = instance.Value();
        if (hook->embeddedIn == nullptr || fact.instance == Guid{}) {
            return Result<PlacementFact>::Success(fact);
        }

        // 구운 배치는 인스턴스 Guid가 안쪽 레벨의 값 그대로라 행과 같은 식으로 감싼다(3.8절 10).
        auto embedded = hook->embeddedIn(element);
        if (!embedded) {
            return Result<PlacementFact>::Failure(embedded.Error());
        }

        if (embedded.Value() != Guid{}) {
            fact.instance =
                DeriveGuid(World::LevelInstanceEntityDomain, embedded.Value(), fact.instance);
        }

        return Result<PlacementFact>::Success(fact);
    }

    // 맵이 쓰는 navigation agent를 글자로 적는다(이름은 임시 Registry의 pool에 있다).
    Result<void> ReadNavigation(const WorldNavigationSettings& settings) noexcept {
        LevelMapNavigation& map = state_.mapNavigation;
        map.enabled = settings.enabled;
        map.strictlyStatic = settings.strictlyStatic;
        map.agents.Clear();
        NamePool* const names = registry_.Names();
        for (const Name& agent : settings.supportedAgents) {
            if (agent.IsNone()) {
                continue;
            }

            if (names == nullptr) {
                return Result<void>::Failure(ErrorCode::NotReady);
            }

            auto lease = names->Acquire(agent);
            if (!lease) {
                return Result<void>::Failure(lease.Error());
            }

            String text(map.agents.GetAllocator());
            if (auto assigned = text.TryAssign(lease.Value().View()); !assigned) {
                return assigned;
            }

            if (auto pushed = map.agents.TryPushBack(Move(text)); !pushed) {
                return pushed;
            }
        }

        return Result<void>::Success();
    }

    // 쿠킹 검증이 actors 0번이 WorldSettings임을 보장했다.
    Result<void> ReadSettings() noexcept {
        if (actors_.IsEmpty()) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        auto borrowed = registry_.Resolve<WorldSettings>(access_, actors_[0]);
        if (!borrowed) {
            return Result<void>::Failure(borrowed.Error());
        }

        auto settings = borrowed.Value().Get();
        if (!settings) {
            return Result<void>::Failure(settings.Error());
        }

        if (auto read = ReadNavigation(settings.Value()->navigation); !read) {
            return read;
        }

        const WorldStreamingSettings& streaming = settings.Value()->streaming;
        enabled_ = streaming.enabled;
        for (const WorldLayerEntry& layer : streaming.layers) {
            if (auto pushed = layerAssets_.TryPushBack(layer.layer.asset); !pushed) {
                return pushed;
            }
        }

        if (auto listed = ListBaseNavigationLayers(streaming, state_.baseLayers); !listed) {
            return listed;
        }

        for (uint32 index = 0; index < streaming.GridCount(); ++index) {
            const StreamingGrid& grid = streaming.Grid(index);
            if (!state_.blockingGrids.TryPushBack(grid.blockOnSlowStreaming) ||
                !state_.clientOnlyGrids.TryPushBack(grid.clientOnlyVisible)) {
                return Result<void>::Failure(ErrorCode::OutOfMemory);
            }
        }

        return Result<void>::Success();
    }

    // 스트리밍 행을 본문과 대조한다(3.1절 2).
    Result<void> CheckRows() noexcept {
        for (usize index = 0; index < state_.descriptors.Size(); ++index) {
            const StreamingActorDescriptor& row = state_.descriptors[index];
            HashMap<Guid, uint32>& rows =
                row.kind == StreamingDescriptorKind::Placement ? placementRows_ : actorRows_;
            auto inserted = rows.Insert(row.entity, static_cast<uint32>(index));
            if (!inserted) {
                return Result<void>::Failure(inserted.Error());
            }

            if (inserted.Value() == InsertOutcome::AlreadyPresent) {
                return Stale(row.entity, "an entity has two rows");
            }

            if (auto pushed = matched_.TryPushBack(false); !pushed) {
                return pushed;
            }
        }

        if (auto matched = MatchActors(); !matched) {
            return matched;
        }

        if (auto matched = MatchPlacements(); !matched) {
            return matched;
        }

        return MatchReferences();
    }

    // row를 본문의 하나와 짝짓는다. 이미 짝이 있으면 거짓이다.
    bool TakeRow(uint32 row) noexcept {
        const bool first = !matched_[row];
        matched_[row] = true;
        return first;
    }

    // 짝이 없는 첫 kind 행을 낡은 행으로 알린다.
    Result<void> CheckRowsTaken(StreamingDescriptorKind kind, StringView reason) noexcept {
        for (usize index = 0; index < state_.descriptors.Size(); ++index) {
            const StreamingActorDescriptor& row = state_.descriptors[index];
            if (row.kind == kind && !matched_[index]) {
                return Stale(row.entity, reason);
            }
        }

        return Result<void>::Success();
    }

    Result<void> MatchActors() noexcept {
        for (const ObjectHandle actor : actors_) {
            if (actor.IsNull()) {
                continue;
            }

            auto type = registry_.AcquireType(access_, actor);
            if (!type) {
                return Result<void>::Failure(type.Error());
            }

            auto entity = EntityOf(actor);
            if (!entity) {
                return Result<void>::Failure(entity.Error());
            }

            const uint32* row = actorRows_.Find(entity.Value());
            if (row == nullptr) {
                return Stale(entity.Value(), "an actor has no row");
            }

            if (!(state_.descriptors[*row].type == type.Value().Id())) {
                return Stale(entity.Value(), "the class of an actor changed");
            }

            if (!TakeRow(*row)) {
                return Stale(entity.Value(), "two actors share an entity");
            }

            auto inserted = handleRows_.Insert(actor, *row);
            if (!inserted) {
                return Result<void>::Failure(inserted.Error());
            }
        }

        return CheckRowsTaken(StreamingDescriptorKind::Actor, "a row has no actor");
    }

    Result<Guid> EntityOf(ObjectHandle actor) const noexcept {
        auto borrowed = registry_.Resolve<Actor>(access_, actor);
        if (!borrowed) {
            return Result<Guid>::Failure(borrowed.Error());
        }

        auto object = borrowed.Value().Get();
        if (!object) {
            return Result<Guid>::Failure(object.Error());
        }

        return Result<Guid>::Success(object.Value()->GetEntityGuid());
    }

    // 인스턴스 Guid가 없는 원소는 행도 없고 주 본문에 남는다.
    Result<void> MatchPlacements() noexcept {
        for (const PlacementFact& placement : placements_) {
            if (placement.instance == Guid{}) {
                continue;
            }

            const uint32* row = placementRows_.Find(placement.instance);
            if (row == nullptr) {
                return Stale(placement.instance, "a placement has no row");
            }

            if (!(state_.descriptors[*row].type == placement.type)) {
                return Stale(placement.instance, "the type of a placement changed");
            }

            if (!TakeRow(*row)) {
                return Stale(placement.instance, "two placements share an instance");
            }
        }

        return CheckRowsTaken(StreamingDescriptorKind::Placement, "a row has no placement");
    }

    // 본문의 Actor 사이 참조가 모두 행에 있는지 본다(표에만 있는 참조는 묶음이 커질 뿐이다).
    Result<void> MatchReferences() noexcept {
        Array<ObjectHandle> targets(allocator_);
        for (const ObjectHandle actor : actors_) {
            if (auto pushed = referencesLevel_.TryPushBack(false); !pushed) {
                return pushed;
            }

            if (actor.IsNull()) {
                continue;
            }

            targets.Clear();
            // 느슨한 참조는 본문이 갈라져도 행으로 남는다(SplitLevelForCells).
            if (auto collected = CollectActorReferences(registry_, access_, actor, targets,
                                                        LooseReferences::Skip);
                !collected) {
                return collected;
            }

            const uint32 own = *handleRows_.Find(actor);
            const StreamingActorDescriptor& row = state_.descriptors[own];
            for (const ObjectHandle target : targets) {
                if (target == level_) {
                    referencesLevel_[referencesLevel_.Size() - 1] = true;
                    continue;
                }

                uint32 found = 0;
                auto located = FindRow(target, found);
                if (!located) {
                    return Result<void>::Failure(located.Error());
                }

                if (located.Value() && found != own &&
                    !level_entity_order::Contains(row.references.View(),
                                                  state_.descriptors[found].entity)) {
                    return Stale(row.entity, "an actor reference is missing");
                }
            }
        }

        return MatchExpandedReferences();
    }

    // 펼친 노드를 가리키는 Actor의 행은 배치를 하나라도 가리킨다. 아니면 저장할 때 그 노드를 찾지
    // 못해 지켜 둔 참조다(Docs/Design/Prefab/38-Pf10Stages.ko.md 16.45.16절). 다시 저장해도
    // 같으므로 경고 하나를 내고 그 Actor만의 셀로 나눈다. 게임에서는 노드가 같은 셀에 있을 때만
    // 이어진다.
    Result<void> MatchExpandedReferences() noexcept {
        uint32 missing = 0;
        Guid first;
        ObjectHandle previous;
        for (const ObjectHandle referrer : referrers_) {
            // 객체의 행은 이어져 있다.
            if (referrer == previous) {
                continue;
            }

            previous = referrer;
            uint32 own = 0;
            auto located = FindRow(referrer, own);
            if (!located) {
                return Result<void>::Failure(located.Error());
            }

            if (!located.Value()) {
                continue;
            }

            const StreamingActorDescriptor& row = state_.descriptors[own];
            bool placed = false;
            for (const Guid& reference : row.references) {
                placed = placed || placementRows_.Find(reference) != nullptr;
            }

            if (!placed) {
                first = missing == 0 ? row.entity : first;
                ++missing;
            }
        }

        if (missing == 0) {
            return Result<void>::Success();
        }

        Log::Warning(LogLevelStreamingSplit,
                     "Level {Level} has {Count} objects (first in entity {Entity}) that reference "
                     "prefab nodes missing when the level was saved; the references are null in "
                     "the game unless the nodes load in the same cell",
                     state_.level.value, missing, first);
        return Warn(AssetDiagnosticCode::UnresolvedEntityReference, AssetId{});
    }

    // object가 든 Actor의 행 번호다. 이 Level의 저장 Actor 아래가 아니거나 쿠킹이 빼는 객체면
    // 거짓이다.
    Result<bool> FindRow(ObjectHandle object, uint32& row) const noexcept {
        auto stripped = IsUnderEditorOnlyClass(registry_, access_, object);
        if (!stripped) {
            // 죽은 weak 대상은 본문에서도 null이다.
            const bool dead = stripped.Error() == ErrorCode::StaleHandle ||
                              stripped.Error() == ErrorCode::Destroyed;
            return dead ? Result<bool>::Success(false) : Result<bool>::Failure(stripped.Error());
        }

        if (stripped.Value()) {
            return Result<bool>::Success(false);
        }

        for (ObjectHandle current = object; !current.IsNull();) {
            if (const uint32* own = handleRows_.Find(current)) {
                row = *own;
                return Result<bool>::Success(true);
            }

            auto outer = registry_.GetOuter(access_, current);
            if (!outer) {
                return Result<bool>::Failure(outer.Error());
            }

            current = outer.Value();
        }

        return Result<bool>::Success(false);
    }

    // 층의 종류를 읽는다.
    Result<void> OpenLayers() noexcept {
        for (const AssetId& layer : layerAssets_) {
            auto type = state_.host->ReadLayerType(layer);
            if (!type) {
                // 원인은 host가 두었다.
                reported_ = true;
                return Result<void>::Failure(type.Error());
            }

            if (auto pushed = layerTypes_.TryPushBack(type.Value()); !pushed) {
                return pushed;
            }
        }

        return Result<void>::Success();
    }

    Result<void> BuildCells() noexcept {
        NamePool* names = registry_.Names();
        if (names == nullptr) {
            return Result<void>::Failure(ErrorCode::NotReady);
        }

        Result<void> built = Result<void>::Success();
        {
            auto borrowed = registry_.Resolve<WorldSettings>(access_, actors_[0]);
            if (!borrowed) {
                return Result<void>::Failure(borrowed.Error());
            }

            auto settings = borrowed.Value().Get();
            if (!settings) {
                return Result<void>::Failure(settings.Error());
            }

            const WorldStreamingSettings& streaming = settings.Value()->streaming;
            if (auto chunked = BuildNavigationRegions(streaming); !chunked) {
                return chunked;
            }

            if (auto placed = BuildVolumeRegions(); !placed) {
                return placed;
            }

            Array<StreamingRegion> regions(allocator_);
            if (!regions.TryAppend(state_.navigation.Regions()) ||
                !regions.TryAppend(state_.volumes.Regions())) {
                return Result<void>::Failure(ErrorCode::OutOfMemory);
            }

            const StreamingPartitionInput input{streaming, *names, layerTypes_.View(),
                                                state_.descriptors.View(), regions.View()};
            built = BuildStreamingPartition(input, state_.partition);
        }

        for (const StreamingPartitionIssue& issue : state_.partition.issues) {
            if (auto noted = NoteIssue(issue); !noted) {
                return noted;
            }
        }

        return built;
    }

    // navigation 데이터를 묶어 셀에 놓을 자료로 만든다(Docs/Design/Navigation 8.4절).
    Result<void> BuildNavigationRegions(const WorldStreamingSettings& streaming) noexcept {
#if ROCKS_WITH_EDITOR_DATA
        if (auto built =
                state_.navigation.BuildRegions(state_.level, streaming.navigationChunkSize);
            !built) {
            return built;
        }

        // 묶음은 늘 주 격자에 든다.
        if (state_.navigation.IsSplit() && streaming.mainGrid.clientOnlyVisible) {
            Log::Warning(LogLevelStreamingSplit,
                         "Level {Level} navigation data streams with the main grid, which "
                         "dedicated servers do not load; servers of this level have no navmesh",
                         state_.level.value);
        }
#else
        (void)streaming;
#endif
        return Result<void>::Success();
    }

    // 구운 볼륨의 고운 벽돌을 셀에 놓을 자료로 만든다(Docs/Design/Ignis 14.17.7절).
    Result<void> BuildVolumeRegions() noexcept {
        auto built = state_.volumes.BuildRegions(state_.level, state_.embeddedInstances.View());
        if (built || built.Error() != ErrorCode::CorruptData) {
            return built;
        }

        return Report(AssetDiagnosticCode::CorruptPackage, built.Error(),
                      state_.volumes.Lighting());
    }

    // 경고는 알리고 넘어가고 오류는 쿠킹을 멈춘다.
    Result<void> NoteIssue(const StreamingPartitionIssue& issue) noexcept {
        // 공간 자료의 issue에는 행이 없다.
        if (issue.kind == StreamingPartitionIssueKind::InvalidRegion ||
            issue.kind == StreamingPartitionIssueKind::RegionOutOfRange) {
            Log::Error(
                LogLevelStreamingSplit,
                "Level {Level} spatial data region {Region} has invalid bounds or is too far "
                "away for the streaming grid",
                state_.level.value, issue.region);
            return Report(AssetDiagnosticCode::StreamingCellTooLarge, ErrorCode::InvalidArgument,
                          AssetId{});
        }

        const StreamingActorDescriptor& row = state_.descriptors[issue.row];
        const Guid& level = state_.level.value;
        switch (issue.kind) {
        case StreamingPartitionIssueKind::UnknownGrid:
            Log::Warning(LogLevelStreamingSplit,
                         "Level {Level} has no streaming grid '{Grid}' (used by entity {Entity}); "
                         "the main grid is used",
                         level, row.runtimeGrid.View(), row.entity);
            return Warn(AssetDiagnosticCode::StreamingUnknownGrid, AssetId{});
        case StreamingPartitionIssueKind::UnknownLayer:
            Log::Warning(LogLevelStreamingSplit,
                         "Level {Level} does not list world layer {Layer} (used by entity "
                         "{Entity}); the layer is ignored",
                         level, issue.layer.value, row.entity);
            return Warn(AssetDiagnosticCode::StreamingUnknownLayer, issue.layer);
        case StreamingPartitionIssueKind::MixedSpatialLoading:
            return WarnCluster(row, "spatial loading", "always loaded");
        case StreamingPartitionIssueKind::MixedLayers:
            return WarnCluster(row, "world layers", "in no world layer");
        case StreamingPartitionIssueKind::MixedGrids:
            return WarnCluster(row, "streaming grids", "on the main grid");
        case StreamingPartitionIssueKind::InvalidBounds:
            return Stale(row.entity, "the bounds of a row are not valid");
        case StreamingPartitionIssueKind::DuplicateRow:
            return Stale(row.entity, "an entity has two rows");
        case StreamingPartitionIssueKind::ClusterOutOfRange:
        case StreamingPartitionIssueKind::InvalidRegion:
        case StreamingPartitionIssueKind::RegionOutOfRange:
            break;
        }

        Log::Error(LogLevelStreamingSplit,
                   "Level {Level} actors that reference each other (first entity {Entity}) are "
                   "too large or too far away for the streaming grid",
                   level, row.entity);
        return Report(AssetDiagnosticCode::StreamingCellTooLarge, ErrorCode::InvalidArgument,
                      AssetId{});
    }

    Result<void> Warn(AssetDiagnosticCode code, AssetId related) noexcept {
        return state_.host->Warn(code, related);
    }

    Result<void> WarnCluster(const StreamingActorDescriptor& row, StringView what,
                             StringView result) noexcept {
        Log::Warning(LogLevelStreamingSplit,
                     "Level {Level} actors that reference each other (first entity {Entity}) use "
                     "different {What}; all of them are {Result}",
                     state_.level.value, row.entity, what, result);
        return Warn(AssetDiagnosticCode::StreamingClusterFixed, AssetId{});
    }

    Result<void> Split(Array<RootRef<Level>>& cells) noexcept {
        Array<uint32> rowCells(allocator_);
        if (auto sized = rowCells.TryResize(state_.descriptors.Size()); !sized) {
            return sized;
        }

        for (uint32& cell : rowCells) {
            cell = LevelMainBodyCell;
        }

        const Array<StreamingCellPlan>& plans = state_.partition.cells;
        for (usize index = 0; index < plans.Size(); ++index) {
            for (const uint32 row : plans[index].rows) {
                rowCells[row] = static_cast<uint32>(index);
            }
        }

        Array<uint32> actorCells(allocator_);
        for (usize index = 0; index < actors_.Size(); ++index) {
            const ObjectHandle actor = actors_[index];
            uint32 cell = LevelMainBodyCell;
            if (!actor.IsNull()) {
                const uint32 row = *handleRows_.Find(actor);
                cell = rowCells[row];
                if (auto placed = NoteActorCell(index, row, cell); !placed) {
                    return placed;
                }
            }

            if (auto pushed = actorCells.TryPushBack(cell); !pushed) {
                return pushed;
            }
        }

        Array<uint32> placementCells(allocator_);
        for (const PlacementFact& placement : placements_) {
            const uint32 cell = placement.instance == Guid{}
                                    ? LevelMainBodyCell
                                    : rowCells[*placementRows_.Find(placement.instance)];
            if (auto pushed = placementCells.TryPushBack(cell); !pushed) {
                return pushed;
            }

            if (cell == LevelMainBodyCell) {
                continue;
            }

            if (auto noted = state_.placementCells.Insert(placement.instance, cell); !noted) {
                return Result<void>::Failure(noted.Error());
            }
        }

        const LevelCellSplit split{static_cast<uint32>(plans.Size()), actorCells.View(),
                                   placementCells.View()};
        return SplitLevelForCells(registry_, access_, level_, split, cells);
    }

    // actors_[index]가 cell로 가는 것을 적는다.
    Result<void> NoteActorCell(usize index, uint32 row, uint32 cell) noexcept {
        if (cell == LevelMainBodyCell) {
            return Result<void>::Success();
        }

        const Guid& entity = state_.descriptors[row].entity;
        // 저장은 이 두 Actor를 늘 읽는 행으로 적는다.
        if (index == 0 || actors_[index] == script_) {
            return Stale(entity, "the world settings and the level script must always be loaded");
        }

        if (referencesLevel_[index]) {
            Log::Warning(LogLevelStreamingSplit,
                         "Level {Level} entity {Entity} references its level object, which is not "
                         "part of its streaming cell; the reference is null in the game",
                         state_.level.value, entity);
        }

        auto inserted = state_.actorCells.Insert(entity, cell);
        return inserted ? Result<void>::Success() : Result<void>::Failure(inserted.Error());
    }

    Allocator& allocator_;
    ObjectRegistry& registry_;
    const ObjectAccessContext& access_;
    ObjectHandle level_;
    LevelStreamingSplitState& state_;
    // host에 실패 진단을 두었는지다.
    bool reported_ = false;
    bool enabled_ = false;
    ObjectHandle script_;
    Array<ObjectHandle> actors_;
    Array<PlacementFact> placements_;
    // 펼친 노드 참조 행의 참조하는 객체다(느슨한 행 제외).
    Array<ObjectHandle> referrers_;
    // 맵 층 에셋과 그 종류다(같은 순서).
    Array<AssetId> layerAssets_;
    Array<WorldLayerType> layerTypes_;
    // 종류마다 entity의 행 번호다.
    HashMap<Guid, uint32> actorRows_;
    HashMap<Guid, uint32> placementRows_;
    // 행마다 본문에 짝이 있는지다(행 번호 순).
    Array<bool> matched_;
    // 본문 Actor의 행 번호다.
    HashMap<ObjectHandle, uint32> handleRows_;
    // actors_와 같은 순서로, Actor가 자기 Level 객체를 가리키는지다.
    Array<bool> referencesLevel_;
};

} // namespace level_streaming_split

Span<const uint32> LevelStreamingSplitState::NavigationRegions(usize cell) const noexcept {
    const Array<uint32>& regions = partition.cells[cell].regions;
    return regions.View().Left(algo::LowerBound(regions.View(), FirstVolumeRegion()));
}

Span<const uint32> LevelStreamingSplitState::VolumeRegions(usize cell) const noexcept {
    const Array<uint32>& regions = partition.cells[cell].regions;
    const usize first = algo::LowerBound(regions.View(), FirstVolumeRegion());
    return regions.View().Slice(first, regions.Size() - first);
}

Result<void> DescribeStreamingCell(const LevelStreamingSplitState& state, usize cell,
                                   StreamingCellRecord& record) noexcept {
    const StreamingCellPlan& plan = state.partition.cells[cell];
    if (auto assigned = record.name.TryAssign(plan.name.View()); !assigned) {
        return assigned;
    }

    record.grid = plan.grid;
    record.spatial = plan.spatial;
    record.hierarchyLevel = plan.placement.hierarchyLevel;
    record.x = plan.placement.x;
    record.y = plan.placement.y;
    record.z = plan.placement.z;
    record.cellMin = plan.cellBounds.min;
    record.cellMax = plan.cellBounds.max;
    record.contentMin = plan.contentBounds.min;
    record.contentMax = plan.contentBounds.max;
    record.priority = plan.priority;
    record.blockOnSlowStreaming = state.blockingGrids[plan.grid];
    record.clientOnlyVisible = state.clientOnlyGrids[plan.grid];
    // 저장이 navmesh에서 뺀 Actor의 셀을 가른다(Docs/Design/Navigation 8.7.1절).
    record.baseNavigation = IsBaseNavigationCell(plan.layers.View(), state.baseLayers.View());
    const usize firstHlod = state.FirstHlodCell();
    if (cell >= firstHlod) {
        record.hlod = true;
        // HLOD 셀은 navmesh에 들지 않으므로 층과 무관하게 뺄 것이 없다.
        record.baseNavigation = true;
        if (auto copied = record.hlodSources.TryAppend(state.hlodSources[cell - firstHlod].View());
            !copied) {
            return copied;
        }
    }

    return record.layers.TryAppend(plan.layers.View());
}

Result<void> CheckStreamingRows(ObjectRegistry& registry, const ObjectAccessContext& access,
                                ObjectHandle level, LevelStreamingSplitState& state) noexcept {
    level_streaming_split::LevelSplitter splitter(registry, access, level, state);
    return splitter.Check();
}

Result<void> SplitLevelForStreaming(ObjectRegistry& registry, const ObjectAccessContext& access,
                                    ObjectHandle level, Array<RootRef<Level>>& cells,
                                    void* user) noexcept {
    LevelStreamingSplitState& state = *static_cast<LevelStreamingSplitState*>(user);
    level_streaming_split::LevelSplitter splitter(registry, access, level, state);
    return splitter.Run(cells);
}

} // namespace rocks::level_detail

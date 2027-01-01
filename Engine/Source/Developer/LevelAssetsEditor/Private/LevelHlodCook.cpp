#include "LevelHlodCook.h"
#include "LevelHlodStale.h"

#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Base/Guid.h>
#include <Base/NumericLimits.h>
#include <Core/Algorithms.h>
#include <Core/Containers/HashMap.h>
#include <Core/Containers/HashSet.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Memory/UniquePtr.h>
#include <LevelAssets/LevelBody.h>
#include <LevelAssets/LevelDiagnostics.h>
#include <LevelAssets/LevelHlodData.generated.h>
#include <LevelAssets/LevelHlodData.h>
#include <LevelAssetsEditor/LevelAssetsEditor.h>
#include <Object/ConstructionContext.h>
#include <TargetProfiles/TargetProfile.h>
#include <World/Actor.generated.h>
#include <World/Level.generated.h>
#include <World/LevelCellSplit.h>
#include <World/LevelStrip.h>
#include <World/WorldSettings.generated.h>
#include <WorldStreamingEditor/HlodCellPlanner.h>
#include <WorldStreamingEditor/StreamingCellId.h>

// 구운 HLOD를 셀로 나눈다(Docs/Design/Hlod 5.1절).
namespace rocks::level_detail {

namespace level_hlod_cook {

constexpr LogCategory LogLevelHlodCook{"LevelAssets"};

bool AssetLess(const AssetId& left, const AssetId& right) noexcept {
    return GuidLess(left.value, right.value);
}

// 굽기 결과와 HLOD 레벨을 읽는다.
class HlodReader {
public:
    explicit HlodReader(LevelHlodCookState& state) noexcept
        : state_(state), outer_(*state.context) {
    }

    Result<void> Run(AssetId data) noexcept {
        state_.looked = ProfileCooksHlod(outer_.profile);
        if (data.IsNull() || !state_.looked) {
            return Result<void>::Success();
        }

        const AssetId level = outer_.entry->id;
        if (!(data == LevelHlodDataId(level))) {
            Log::Warning(
                LogLevelHlodCook,
                "Level {Level} points at HLOD data {Data}, which belongs to another level; "
                "the level has no HLOD (bake the HLOD again)",
                level.value, data.value);
            state_.looked = false;
            return ReportStaleHlod(outer_, state_.failOnStale, data);
        }

        if (IsExcluded(data)) {
            state_.looked = false;
            return WarnExcluded(data);
        }

        state_.data = data;
        AssetId hlodLevel;
        AssetDiagnostic opened;
        if (auto read = ReadData(data, hlodLevel, opened); !read) {
            return Fail(opened.code, read.Error(), data, "HLOD data");
        }

        // 굽지 않았거나 대신이 하나도 없다.
        if (hlodLevel.IsNull()) {
            return Result<void>::Success();
        }

        if (!IsExcluded(hlodLevel)) {
            return ReadLevel(hlodLevel);
        }

        state_.baked = false;
        state_.looked = false;
        return WarnExcluded(hlodLevel);
    }

private:
    bool IsExcluded(AssetId asset) const noexcept {
        return algo::BinarySearch(outer_.excluded, asset, &AssetLess) != algo::NotFound;
    }

    Result<void> WarnExcluded(AssetId asset) noexcept {
        Log::Warning(LogLevelHlodCook,
                     "Level {Level} baked HLOD asset {Asset} is excluded from cooking (neverCook); "
                     "the level is cooked without HLOD",
                     outer_.entry->id.value, asset.value);
        auto warned = PushLevelCookWarning(outer_, AssetDiagnosticCode::NeverCookReferenced, asset,
                                           ErrorCode::None);
        return warned ? Result<void>::Success()
                      : LevelCookFail(outer_, AssetDiagnosticCode::None, warned.Error());
    }

    Result<void> Fail(AssetDiagnosticCode code, ErrorCode error, AssetId asset,
                      StringView what) noexcept {
        Log::Error(LogLevelHlodCook,
                   "Level {Level} {What} {Asset} could not be read: {Error}; bake the HLOD again",
                   outer_.entry->id.value, what, asset.value, ErrorCodeName(error));
        return LevelCookFail(outer_, code, error, asset);
    }

    // 자료의 표를 state에 옮긴다. 확정한 적 없는 자료면 hlodLevel이 비어 있다.
    Result<void> ReadData(AssetId data, AssetId& hlodLevel, AssetDiagnostic& opened) noexcept {
        opened.code = AssetDiagnosticCode::MissingDependency;
        if (auto indexed = outer_.index->FindById(data); !indexed) {
            return Result<void>::Failure(indexed.Error());
        }

        ObjectAccessScope scope(outer_.access);
        ObjectRegistry& registry = *outer_.registry;
        auto package = outer_.dependencies->Open(data, &opened);
        if (!package) {
            return Result<void>::Failure(package.Error());
        }

        opened.code = AssetDiagnosticCode::CorruptPackage;
        auto asset = registry.FindChild(outer_.access, package.Value(), StringView());
        if (!asset) {
            return Result<void>::Failure(asset.Error());
        }

        auto borrowed = registry.Resolve<LevelHlodData>(outer_.access, asset.Value());
        if (!borrowed) {
            opened.code = AssetDiagnosticCode::TypeMismatch;
            return Result<void>::Failure(borrowed.Error());
        }

        auto value = borrowed.Value().Get();
        if (!value) {
            return Result<void>::Failure(value.Error());
        }

        const LevelHlodData& baked = *value.Value();
        if (auto valid = baked.Validate(); !valid) {
            return valid;
        }

        if (baked.publishId == Guid{}) {
            return Result<void>::Success();
        }

        state_.baked = true;
        if (auto copied = state_.gridRows.TryAppend(baked.grids.View()); !copied) {
            return copied;
        }

        for (const HlodCellRecord& cell : baked.cells) {
            if (auto copied = CopyHlodCellRecord(cell, state_.cellRows); !copied) {
                return copied;
            }
        }

        for (const HlodActorRecord& actor : baked.actors) {
            if (auto copied = CopyHlodActorRecord(actor, state_.actorRows); !copied) {
                return copied;
            }
        }

        state_.grids = state_.gridRows.View();
        state_.cells = state_.cellRows.View();
        state_.actors = state_.actorRows.View();
        hlodLevel = baked.hlodLevel.asset;
        return Result<void>::Success();
    }

    Result<void> ReadLevel(AssetId level) noexcept {
        LevelEmbedCookState& embedding = *state_.embedding;
        Allocator& allocator = *outer_.allocator;
        auto made = UniquePtr<LevelEmbedSource>::TryMake(allocator, allocator, outer_,
                                                         embedding.components->cookers);
        if (!made) {
            return LevelCookFail(outer_, AssetDiagnosticCode::None, made.Error());
        }

        LevelEmbedSource& source = *made.Value();
        source.components.skipsBadRows = embedding.components->skipsBadRows;
        Array<LevelComponentData> rows(allocator);
        AssetDiagnostic opened;
        opened.code = AssetDiagnosticCode::MissingDependency;
        if (auto read = ReadLevelEmbedSource(level, embedding.cookComponents, source, rows, opened);
            !read) {
            return Fail(opened.code, read.Error(), level, "HLOD level");
        }

        if (embedding.cookComponents) {
            if (auto read = ReadLevelComponentCookRows(source.components, rows.View()); !read) {
                return read;
            }
        }

        if (auto pushed = embedding.sources.TryPushBack(Move(made.Value())); !pushed) {
            return LevelCookFail(outer_, AssetDiagnosticCode::None, pushed.Error());
        }

        state_.source = &source;
        state_.levelContext = &source.context;
        state_.body = source.body.View();
        state_.tables = WorldBodyTables{source.types.View(), source.subobjects.View()};
        if (embedding.cookComponents) {
            state_.levelRows = &source.components;
            state_.outerRows = embedding.components;
        }

        return Result<void>::Success();
    }

    LevelHlodCookState& state_;
    CookContext& outer_;
};

// 굽기 결과가 지금 셀과 맞는지 보고, 읽은 HLOD 레벨을 셀로 나눈다.
class HlodSplitter {
public:
    HlodSplitter(ObjectRegistry& registry, const ObjectAccessContext& access, ObjectHandle outer,
                 LevelHlodSplitState& state) noexcept
        : allocator_(*state.context->allocator), registry_(registry), access_(access),
          outer_(outer), state_(state), streaming_(*state.streaming),
          context_(state.levelContext != nullptr ? *state.levelContext : *state.context),
          plan_(allocator_), actorCells_(allocator_) {
    }

    Result<void> Run(Array<RootRef<Level>>& cells) noexcept {
        if (auto planned = Plan(); !planned) {
            return planned;
        }

        if (state_.levelContext == nullptr) {
            return Result<void>::Success();
        }

        AssetDiagnosticCode code = AssetDiagnosticCode::None;
        WorldBodyLoadOptions load;
        load.configuration = ClassDefaultsConfiguration::Editor;
        load.diagnostic = &code;
        auto stage = BeginLevelBody(allocator_, registry_, registry_.Types(), access_, state_.body,
                                    state_.tables, load);
        if (!stage) {
            return FailBody(code, stage.Error());
        }

        if (auto valid = ValidateWorldBody(*stage.Value()); !valid) {
            return FailBody(code, valid.Error());
        }

        ConstructionContext transaction(registry_, access_);
        auto root = CommitLevelBody(*stage.Value(), transaction, {});
        if (!root) {
            return FailBody(code, root.Error());
        }

        const ObjectHandle level = root.Value().Handle();
        // 행의 노드는 Strip 전에 찾는다(LevelRecodeComponentData와 같다).
        if (state_.levelRows != nullptr) {
            if (auto located = LocateLevelComponentRows(registry_, access_, level, *stage.Value(),
                                                        state_.levelRows);
                !located) {
                return located;
            }
        }

        if (auto stripped = Strip(level); !stripped) {
            return stripped;
        }

        if (auto matched = MatchActors(level); !matched) {
            return matched;
        }

        const LevelCellSplit split{static_cast<uint32>(plan_.cells.Size()), actorCells_.View(), {}};
        if (auto done = SplitLevelForCells(registry_, access_, level, split, cells); !done) {
            return FailBody(AssetDiagnosticCode::None, done.Error());
        }

        if (auto added = AddCells(); !added) {
            return Forward(added.Error());
        }

        return Result<void>::Success();
    }

private:
    // 원인 로그가 없는 실패(할당·객체 접근)를 진단으로 옮긴다.
    Result<void> Forward(ErrorCode error) noexcept {
        return LevelCookFail(context_, AssetDiagnosticCode::None, error);
    }

    Result<void> FailBody(AssetDiagnosticCode code, ErrorCode error) noexcept {
        Log::Error(
            LogLevelHlodCook,
            "HLOD level {Hlod} could not be split into cells of level {Level}: {Error}; bake "
            "the HLOD again",
            context_.entry->id.value, streaming_.level.value, ErrorCodeName(error));
        return LevelCookFail(context_, code, error);
    }

    Result<void> Corrupt(const Guid& entity, StringView reason) noexcept {
        Log::Error(LogLevelHlodCook,
                   "HLOD level {Hlod} does not match the HLOD data of level {Level}: {Reason} "
                   "(entity {Entity}); bake the HLOD again",
                   context_.entry->id.value, streaming_.level.value, reason, entity);
        return LevelCookFail(context_, AssetDiagnosticCode::CorruptPackage, ErrorCode::CorruptData);
    }

    // 보통 셀의 id로 HLOD 셀을 정한다. 설정은 바깥 레벨의 것이다.
    Result<void> Plan() noexcept {
        NamePool* const names = registry_.Names();
        if (names == nullptr) {
            return Forward(ErrorCode::NotReady);
        }

        ObjectHandle settingsActor;
        {
            auto borrowed = registry_.Resolve<Level>(access_, outer_);
            if (!borrowed) {
                return Forward(borrowed.Error());
            }

            auto level = borrowed.Value().Get();
            if (!level) {
                return Forward(level.Error());
            }

            // 쿠킹 검증이 actors 0번이 WorldSettings임을 보장했고 나누기는 그것을 남긴다.
            settingsActor = level.Value()->Actors()[0];
        }

        auto borrowed = registry_.Resolve<WorldSettings>(access_, settingsActor);
        if (!borrowed) {
            return Forward(borrowed.Error());
        }

        auto settings = borrowed.Value().Get();
        if (!settings) {
            return Forward(settings.Error());
        }

        const WorldStreamingSettings& streaming = settings.Value()->streaming;
        if (!state_.baked) {
            NoteNeverBaked(streaming);
            return Result<void>::Success();
        }

        gridCount_ = streaming.GridCount();
        Array<Guid> sourceCells(allocator_);
        for (const StreamingCellPlan& cell : streaming_.partition.cells) {
            auto id = StreamingCellPlanId(allocator_, *names, streaming, cell, SourceCellHlodStage);
            if (!id) {
                return Forward(id.Error());
            }

            if (auto pushed = sourceCells.TryPushBack(id.Value()); !pushed) {
                return Forward(pushed.Error());
            }
        }

        const HlodCellPlanInput input{
            streaming,          *names,       streaming_.layerTypes.View(),
            sourceCells.View(), state_.grids, state_.actors};
        if (auto planned = PlanHlodCells(input, plan_); !planned) {
            return FailPlan(planned.Error());
        }

        return !state_.reports ? Result<void>::Success()
                               : CheckStaleHlod(state_, *names, streaming, sourceCells.View(),
                                                plan_.dropped.View());
    }

    Result<void> FailPlan(ErrorCode error) noexcept {
        if (error == ErrorCode::InvalidArgument && !plan_.issues.IsEmpty()) {
            const StreamingPartitionIssue& issue = plan_.issues[plan_.issues.Size() - 1];
            Log::Error(LogLevelHlodCook,
                       "HLOD actor {Entity} of level {Level} is too large or too far away for the "
                       "HLOD grid; bake the HLOD again",
                       state_.actors[issue.row].entity, streaming_.level.value);
            return LevelCookFail(context_, AssetDiagnosticCode::StreamingCellTooLarge, error);
        }

        return FailBody(error == ErrorCode::CorruptData ? AssetDiagnosticCode::CorruptPackage
                                                        : AssetDiagnosticCode::None,
                        error);
    }

    void NoteNeverBaked(const WorldStreamingSettings& settings) noexcept {
        if (state_.reports && !settings.defaultHlodLayer.IsNull()) {
            Log::Info(LogLevelHlodCook,
                      "Level {Level} has a default HLOD layer but its HLOD was never baked; it has "
                      "no HLOD",
                      streaming_.level.value);
        }
    }

    Result<void> Strip(ObjectHandle level) noexcept {
        Array<LevelDiagnostic> found(allocator_);
        auto stripped = StripEditorOnlyLevelObjects(registry_, access_, level, found);
        if (stripped) {
            return Result<void>::Success();
        }

        if (stripped.Error() != ErrorCode::InvalidArgument || found.IsEmpty()) {
            return FailBody(AssetDiagnosticCode::None, stripped.Error());
        }

        LogLevelDiagnostics(context_.entry->id, LevelCheckPoint::Cook, found.View());
        return LevelCookFail(context_, LevelDiagnosticAssetCode(found[0].code), stripped.Error());
    }

    Result<Guid> EntityOf(ObjectHandle actor) const noexcept {
        auto borrowed = registry_.Resolve<Actor>(access_, actor);
        if (!borrowed) {
            return Result<Guid>::Failure(borrowed.Error());
        }

        auto value = borrowed.Value().Get();
        return value ? Result<Guid>::Success(value.Value()->GetEntityGuid())
                     : Result<Guid>::Failure(value.Error());
    }

    Result<bool> IsReplicated(ObjectHandle actor) const noexcept {
        auto borrowed = registry_.Resolve<Actor>(access_, actor);
        if (!borrowed) {
            return Result<bool>::Failure(borrowed.Error());
        }

        auto value = borrowed.Value().Get();
        return value ? Result<bool>::Success(value.Value()->Replication().enabled)
                     : Result<bool>::Failure(value.Error());
    }

    // HLOD 레벨의 Actor를 굽기 결과와 짝짓고 셀 번호를 정한다. WorldSettings와 뺀 Actor는 HLOD
    // 레벨에 남아 함께 버려진다.
    Result<void> MatchActors(ObjectHandle level) noexcept {
        Array<ObjectHandle> actors(allocator_);
        bool hasOthers = false;
        {
            auto borrowed = registry_.Resolve<Level>(access_, level);
            if (!borrowed) {
                return Forward(borrowed.Error());
            }

            auto value = borrowed.Value().Get();
            if (!value) {
                return Forward(value.Error());
            }

            hasOthers = !value.Value()->Placements().IsEmpty() ||
                        !value.Value()->LevelScriptActor().IsNull();
            if (auto copied = actors.TryAppend(value.Value()->Actors()); !copied) {
                return Forward(copied.Error());
            }
        }

        if (hasOthers) {
            return Corrupt(Guid{}, "it holds a placement or a level script");
        }

        HashMap<Guid, uint32> cellsByEntity(allocator_);
        if (auto listed = ListActorCells(cellsByEntity); !listed) {
            return listed;
        }

        HashSet<Guid, SeededHash<Guid>> seen(allocator_);
        for (usize index = 0; index < actors.Size(); ++index) {
            uint32 cell = LevelMainBodyCell;
            // 0번은 WorldSettings다(쿠킹 검증).
            if (index != 0) {
                auto entity = actors[index].IsNull() ? Result<Guid>::Success(Guid{})
                                                     : EntityOf(actors[index]);
                if (!entity) {
                    return Forward(entity.Error());
                }

                const uint32* planned = cellsByEntity.Find(entity.Value());
                if (planned == nullptr) {
                    return Corrupt(entity.Value(), "an actor has no record");
                }

                auto added = seen.Add(entity.Value());
                if (!added) {
                    return Forward(added.Error());
                }

                if (added.Value() == InsertOutcome::AlreadyPresent) {
                    return Corrupt(entity.Value(), "two actors share an entity");
                }

                auto replicated = IsReplicated(actors[index]);
                if (!replicated) {
                    return Forward(replicated.Error());
                }

                // 서버에는 HLOD 셀이 없다(7.5절).
                if (replicated.Value()) {
                    return Corrupt(entity.Value(), "an actor is replicated");
                }

                cell = *planned;
            }

            if (auto pushed = actorCells_.TryPushBack(cell); !pushed) {
                return Forward(pushed.Error());
            }
        }

        for (const HlodActorRecord& record : state_.actors) {
            if (!seen.Contains(record.entity)) {
                return Corrupt(record.entity, "a record has no actor");
            }
        }

        return Result<void>::Success();
    }

    // 기록마다의 셀 번호다(plan_.cells의 번호, 뺀 Actor는 LevelMainBodyCell).
    Result<void> ListActorCells(HashMap<Guid, uint32>& out) noexcept {
        Array<uint32> cells(allocator_);
        if (auto sized = cells.TryResize(state_.actors.Size()); !sized) {
            return Forward(sized.Error());
        }

        for (uint32& cell : cells) {
            cell = LevelMainBodyCell;
        }

        for (usize index = 0; index < plan_.cells.Size(); ++index) {
            for (const uint32 row : plan_.cells[index].cell.rows) {
                cells[row] = static_cast<uint32>(index);
            }
        }

        for (usize index = 0; index < cells.Size(); ++index) {
            auto inserted = out.Insert(state_.actors[index].entity, cells[index]);
            if (!inserted) {
                return Forward(inserted.Error());
            }

            if (inserted.Value() == InsertOutcome::AlreadyPresent) {
                return Corrupt(state_.actors[index].entity, "two records share an entity");
            }
        }

        return Result<void>::Success();
    }

    // 나눈 셀을 streaming의 표 뒤에 잇는다. 이 뒤로 셀 표와 componentData 행은 보통 셀과 같은 길로
    // 만들어진다.
    Result<void> AddCells() noexcept {
        const uint32 first = static_cast<uint32>(streaming_.partition.cells.Size());
        Array<uint32> gridNumbers(allocator_);
        if (auto added = AddGrids(gridNumbers); !added) {
            return added;
        }

        for (usize index = 0; index < plan_.cells.Size(); ++index) {
            HlodCellPlan& plan = plan_.cells[index];
            plan.cell.grid = static_cast<uint16>(gridNumbers[plan.cell.grid]);
            for (const HlodCellSource& source : plan.sources) {
                auto inserted =
                    streaming_.actorCells.Insert(source.actor, first + static_cast<uint32>(index));
                if (!inserted) {
                    return Result<void>::Failure(inserted.Error());
                }

                // entity는 층과 소스 셀에서 나오므로 바깥 레벨의 Actor와 겹치지 않는다.
                if (inserted.Value() == InsertOutcome::AlreadyPresent) {
                    return Result<void>::Failure(ErrorCode::CorruptData);
                }
            }

            if (auto pushed = streaming_.partition.cells.TryPushBack(Move(plan.cell)); !pushed) {
                return pushed;
            }

            if (auto pushed = streaming_.hlodSources.TryPushBack(Move(plan.sources)); !pushed) {
                return pushed;
            }
        }

        Log::Info(LogLevelHlodCook,
                  "Level {Level} has {Cells} HLOD streaming cells with {Actors} actors on {Grids} "
                  "grids",
                  streaming_.level.value, plan_.cells.Size(),
                  state_.actors.Size() - plan_.dropped.Size(), streaming_.hlodGrids.Size());
        return state_.levelRows != nullptr ? AddComponentRows() : Result<void>::Success();
    }

    // 셀이 있는 격자만 적고, 굽기 결과의 격자 번호를 레벨의 격자 번호로 바꿀 표를 만든다.
    Result<void> AddGrids(Array<uint32>& numbers) noexcept {
        Array<bool> used(allocator_);
        for (usize grid = 0; grid < state_.grids.Size(); ++grid) {
            if (auto pushed = used.TryPushBack(false); !pushed) {
                return pushed;
            }
        }

        for (const HlodCellPlan& plan : plan_.cells) {
            used[plan.cell.grid] = true;
        }

        for (usize grid = 0; grid < state_.grids.Size(); ++grid) {
            const usize number = gridCount_ + streaming_.hlodGrids.Size();
            if (number > NumericLimits<uint16>::Max()) {
                return Result<void>::Failure(ErrorCode::CapacityExceeded);
            }

            if (auto pushed = numbers.TryPushBack(static_cast<uint32>(number)); !pushed) {
                return pushed;
            }

            if (!used[grid]) {
                continue;
            }

            // HLOD 셀은 게임을 기다리게 하지 않고 전용 서버가 읽지 않는다.
            if (!streaming_.hlodGrids.TryPushBack(state_.grids[grid].grid) ||
                !streaming_.blockingGrids.TryPushBack(false) ||
                !streaming_.clientOnlyGrids.TryPushBack(true)) {
                return Result<void>::Failure(ErrorCode::OutOfMemory);
            }
        }

        return Result<void>::Success();
    }

    // 셀에 든 Actor의 행만 바깥 레벨의 표에 더한다.
    Result<void> AddComponentRows() noexcept {
        LevelComponentCookState& to = *state_.outerRows;
        const LevelComponentCookState& from = *state_.levelRows;
        for (usize index = 0; index < from.rows.Size(); ++index) {
            if (streaming_.actorCells.Find(from.rows[index].entity) == nullptr) {
                continue;
            }

            if (!to.rows.TryPushBack(from.rows[index]) ||
                !to.nodes.TryPushBack(from.nodes[index]) ||
                !to.owners.TryPushBack(from.owners[index])) {
                return Result<void>::Failure(ErrorCode::OutOfMemory);
            }
        }

        return SortLevelComponentRows(to);
    }

    Allocator& allocator_;
    ObjectRegistry& registry_;
    const ObjectAccessContext& access_;
    // 바깥 Level이다. 읽기만 한다.
    ObjectHandle outer_;
    LevelHlodSplitState& state_;
    LevelStreamingSplitState& streaming_;
    // HLOD 레벨의 문맥이다. 읽은 HLOD 레벨이 없으면 바깥 레벨의 것이다.
    CookContext& context_;
    HlodCellPlanSet plan_;
    // HLOD 레벨의 Actor마다의 셀 번호다.
    Array<uint32> actorCells_;
    usize gridCount_ = 0;
};

} // namespace level_hlod_cook

Result<void> CopyHlodActorRecord(const HlodActorRecord& from,
                                 Array<HlodActorRecord>& out) noexcept {
    HlodActorRecord copy(out.GetAllocator());
    copy.entity = from.entity;
    if (auto assigned = copy.layer.TryAssign(from.layer.asset, {}); !assigned) {
        return assigned;
    }

    copy.sourceCell = from.sourceCell;
    copy.stage = from.stage;
    copy.grid = from.grid;
    copy.boundsMin = from.boundsMin;
    copy.boundsMax = from.boundsMax;
    for (const SoftObjectRef<Object>& layer : from.worldLayers) {
        SoftObjectRef<Object> ref(out.GetAllocator());
        if (auto assigned = ref.TryAssign(layer); !assigned) {
            return assigned;
        }

        if (auto pushed = copy.worldLayers.TryPushBack(Move(ref)); !pushed) {
            return pushed;
        }
    }

    return out.TryPushBack(Move(copy));
}

Result<void> CopyHlodCellRecord(const HlodCellRecord& from, Array<HlodCellRecord>& out) noexcept {
    HlodCellRecord copy(out.GetAllocator());
    copy.cell = from.cell;
    copy.stage = from.stage;
    copy.rows = from.rows;
    if (auto named = copy.name.TryAssign(from.name.View()); !named) {
        return named;
    }

    return out.TryPushBack(Move(copy));
}

bool ProfileCooksHlod(const TargetProfile* profile) noexcept {
    return profile == nullptr || !profile->graphicsBackends.IsEmpty();
}

Result<void> ReadLevelHlod(LevelHlodCookState& state, AssetId data) noexcept {
    return level_hlod_cook::HlodReader(state).Run(data);
}

Result<void> SplitLevelWithHlod(ObjectRegistry& registry, const ObjectAccessContext& access,
                                ObjectHandle level, Array<RootRef<Level>>& cells,
                                void* user) noexcept {
    LevelHlodSplitState& state = *static_cast<LevelHlodSplitState*>(user);
    state.reached = false;
    LevelStreamingSplitState& streaming = *state.streaming;
    if (auto split = SplitLevelForStreaming(registry, access, level, cells, &streaming); !split) {
        return split;
    }

    if (!state.looked || !streaming.enabled) {
        return Result<void>::Success();
    }

    state.reached = true;
    level_hlod_cook::HlodSplitter splitter(registry, access, level, state);
    return splitter.Run(cells);
}

Result<void> CheckHlodParts(const LevelHlodSplitState& state,
                            Span<const LevelRecodePart> parts) noexcept {
    if (state.levelContext == nullptr) {
        return Result<void>::Success();
    }

    for (usize index = state.streaming->FirstHlodCell(); index < parts.Size(); ++index) {
        const Array<Guid>& entities = parts[index].body.crossLevelEntities;
        if (entities.IsEmpty()) {
            continue;
        }

        CookContext& context = *state.levelContext;
        Log::Error(level_hlod_cook::LogLevelHlodCook,
                   "HLOD level {Hlod} refers to entity {Entity} of another level; HLOD actors must "
                   "not refer to other actors, so bake the HLOD again",
                   context.entry->id.value, entities[0]);
        return LevelCookFail(context, AssetDiagnosticCode::CorruptPackage, ErrorCode::CorruptData);
    }

    return Result<void>::Success();
}

} // namespace rocks::level_detail

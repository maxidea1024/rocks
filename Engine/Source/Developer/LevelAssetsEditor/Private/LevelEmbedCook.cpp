#include "LevelEmbedCook.h"

#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Base/Compiler.h>

#include <ContentHashing/DeriveGuid.h>
#include <Core/Algorithms.h>
#include <Core/Containers/HashSet.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/BoxSphereBounds.h>
#include <LevelAssets/LevelAsset.generated.h>
#include <LevelAssets/LevelBody.h>
#include <LevelAssets/LevelComponentTable.h>
#include <LevelAssets/LevelDiagnostics.h>
#include <LevelAssets/LevelInstanceSubsystem.h>
#include <LevelAssetsEditor/LevelAssetsEditor.h>
#include <Object/ConstructionContext.h>
#include <World/Actor.generated.h>
#include <World/EntityRemap.h>
#include <World/Level.generated.h>
#include <World/LevelEmbed.h>
#include <World/LevelStrip.h>
#include <World/LevelTransform.h>
#include <World/World.h>
#include <World/WorldSettings.generated.h>
#include <math.h>

#include "LevelEmbeddedLevels.h"
#include "LevelEntityOrder.h"
#include "LevelPlacementCook.h"
#include "LevelRecode.h"

// 스트리밍 레벨에 안쪽 레벨을 굽는다(Docs/Design/WorldStreaming 3.8절).
namespace rocks::level_detail {

namespace level_embed_cook {

constexpr LogCategory LogLevelEmbedCook{"LevelAssets"};

// 배치 hook이 원형을 찾는 자리다(EntityRemapAssets::find — user = CookContext*).
Result<ObjectHandle> FindPrefab(void* user, AssetId asset) noexcept {
    CookContext& context = *static_cast<CookContext*>(user);
    ObjectAccessScope scope(context.access);
    auto package = context.dependencies->Open(asset, nullptr);
    if (!package) {
        return Result<ObjectHandle>::Failure(package.Error());
    }

    return context.registry->FindChild(context.access, package.Value(), StringView());
}

// 뺀 Actor의 Entity 값을 비우는 자리다(EntityRemapCallbacks의 user).
struct RemovedEntityRun {
    AssetId level;
    // from은 뺀 Actor의 값이고 to는 모두 빈 Guid다.
    Array<EntityRemap> table;
};

// 남은 Actor의 값은 그대로다(EntityRemapCallbacks::issue).
Result<Guid> KeepEntity(void* user, Guid old) noexcept {
    (void)user;
    return Result<Guid>::Success(old);
}

Result<void> AppendRemovedEntities(void* user, Array<EntityRemap>& out) noexcept {
    return out.TryAppend(static_cast<const RemovedEntityRun*>(user)->table.View());
}

Result<void> NoteClearedEntity(void* user, usize node, ObjectHandle object, Guid from) noexcept {
    (void)node;
    (void)object;
    Log::Warning(LogLevelEmbedCook,
                 "Level {Level} refers to entity {Entity}, an embedded level instance or the world "
                 "settings or level script of an embedded level; it does not exist in the game, so "
                 "the reference is cleared",
                 static_cast<const RemovedEntityRun*>(user)->level.value, from);
    return Result<void>::Success();
}

// 배치 원소 타입의 다시 매기기 hook이다(EntityRemapCallbacks::placement — user = CookContext*).
const EntityRemapPlacementHook* FindPlacementHook(void* user, TypeId type) noexcept {
    const CookContext& context = *static_cast<const CookContext*>(user);
    return static_cast<const EntityRemapPlacementHook*>(
        context.hooks->FindExtension(type, LevelPlacementRemapExtension));
}

bool AssetLess(const AssetId& left, const AssetId& right) noexcept {
    return level_entity_order::Less(left.value, right.value);
}

bool EntityRowLess(const LevelEntityLevel& left, const LevelEntityLevel& right) noexcept {
    return level_entity_order::Less(left.entity, right.entity);
}

// 레벨 하나에서 바깥 레벨로 가지 않는 Actor다.
struct LevelFacts {
    explicit LevelFacts(Allocator& allocator) noexcept
        : placed(allocator), instances(allocator), dropped(allocator) {
    }

    // 굽는 레벨 인스턴스 Actor다. 자리는 저장이 적은 값이다.
    Array<EmbeddedLevelActor> placed;
    // 그 Actor의 entity마다의 embeddedLevels 행 번호다.
    HashMap<Guid, uint32> instances;
    // 굽는 인스턴스와(안쪽 레벨이면) WorldSettings·레벨 스크립트의 entity다.
    HashSet<Guid, SeededHash<Guid>> dropped;
};

// 구울 레벨 인스턴스 하나다.
struct EmbedTask {
    explicit EmbedTask(Allocator& allocator) noexcept
        : ancestors(allocator), grid(allocator), layers(allocator) {
    }

    AssetId level;
    // 레벨 인스턴스 Actor의 World 안 Entity ID다(로그).
    Guid actor;
    // 그 Actor가 Standalone일 때 안쪽 Level이 받는 레벨 인스턴스 Guid다.
    Guid instance;
    // 바깥 레벨 좌표의 자리다.
    Transform transform;
    // 바깥 레벨부터 이 인스턴스가 든 레벨까지다.
    Array<AssetId> ancestors;
    // 인스턴스 Actor 사슬에서 물려받는 값이다.
    String grid;
    Array<AssetId> layers;
    bool spatial = true;
};

// 레벨 하나에 굽는다.
class LevelEmbedder {
public:
    LevelEmbedder(ObjectRegistry& registry, const ObjectAccessContext& access, ObjectHandle level,
                  LevelEmbedCookState& state) noexcept
        : allocator_(*state.context->allocator), registry_(registry), access_(access),
          level_(level), state_(state), tasks_(allocator_), removed_(allocator_),
          innerLevels_(allocator_) {
    }

    Result<void> Run() noexcept {
        CookContext& outer = *state_.context;
        LevelFacts facts(allocator_);
        if (auto found = FindInstances(level_, state_.embedded.View(), outer, false, facts);
            !found) {
            return found;
        }

        if (auto checked =
                CheckStandalone(level_, state_.embedded.View(), state_.standalone.View(), outer);
            !checked) {
            return checked;
        }

        if (facts.placed.IsEmpty()) {
            return Result<void>::Success();
        }

        // 나누기가 합친 결과를 다시 대조하지만, 뺀 Actor의 행은 여기서만 볼 수 있다.
        if (auto checked = CheckStreamingRows(registry_, access_, level_, *state_.streaming);
            !checked) {
            return checked;
        }

        if (auto taken = TakeOuterRows(facts); !taken) {
            return Forward(outer, taken);
        }

        if (auto removed = RemoveInstances(level_, facts, outer); !removed) {
            return removed;
        }

        // 넓이 우선이다. 안쪽 인스턴스는 처리하면서 뒤에 더한다.
        for (usize index = 0; index < tasks_.Size(); ++index) {
            const EmbedTask task = Move(tasks_[index]);
            if (auto embedded = EmbedOne(task); !embedded) {
                return embedded;
            }
        }

        if (auto sorted = SortRows(); !sorted) {
            return Forward(outer, sorted);
        }

        if (auto checked = CheckStrongReferences(); !checked) {
            return checked;
        }

        if (auto cleared = ClearRemovedEntities(); !cleared) {
            return cleared;
        }

        Log::Info(LogLevelEmbedCook,
                  "Level {Level} embeds {Instances} level instances of {Levels} levels",
                  outer.entry->id.value, tasks_.Size(), state_.sources.Size());
        return Result<void>::Success();
    }

    // 스트리밍을 켜지 않은 레벨에서 저장한 행이 없는 레벨 인스턴스를 알린다.
    Result<void> WarnUnsaved() noexcept {
        CookContext& outer = *state_.context;
        auto unsaved = FindUnsaved(level_, state_.embedded.View(), state_.standalone.View());
        if (!unsaved) {
            return Forward(outer, Result<void>::Failure(unsaved.Error()));
        }

        if (!unsaved.Value().level.IsNull()) {
            Log::Warning(LogLevelEmbedCook,
                         "Level {Level} was saved without its level instance rows, so level "
                         "{Inner} (level instance {Entity}) may be missing from the cook; resave "
                         "the level",
                         outer.entry->id.value, unsaved.Value().level.value,
                         unsaved.Value().entity);
        }

        return Result<void>::Success();
    }

private:
    Result<LevelInstanceRow> FindUnsaved(ObjectHandle level, Span<const LevelInstanceRow> embedded,
                                         Span<const LevelInstanceRow> standalone) noexcept {
        Array<ObjectHandle> actors(allocator_);
        ObjectHandle script;
        if (auto read = ReadActors(level, actors, script); !read) {
            return Result<LevelInstanceRow>::Failure(read.Error());
        }

        return FindUnsavedLevelInstance(registry_, access_, actors.View(), embedded, standalone);
    }

    // 따로 읽는 인스턴스에도 저장이 적은 행이 있는지 본다. 없으면 그 레벨이 쿠킹 대상에서 빠지고 셀
    // 상자도 점이다(3.10절).
    Result<void> CheckStandalone(ObjectHandle level, Span<const LevelInstanceRow> embedded,
                                 Span<const LevelInstanceRow> standalone,
                                 CookContext& context) noexcept {
        auto unsaved = FindUnsaved(level, embedded, standalone);
        if (!unsaved) {
            return Forward(context, Result<void>::Failure(unsaved.Error()));
        }

        return unsaved.Value().level.IsNull()
                   ? Result<void>::Success()
                   : Stale(context, unsaved.Value().entity, "a level instance has no row");
    }

    // 원인 로그가 없는 실패(할당·객체 접근)를 진단으로 옮긴다.
    Result<void> Forward(CookContext& context, const Result<void>& failed) noexcept {
        return LevelCookFail(context, AssetDiagnosticCode::None, failed.Error());
    }

    Result<void> Stale(CookContext& context, const Guid& entity, StringView reason) noexcept {
        Log::Error(LogLevelEmbedCook,
                   "Level {Level} saved level instances do not match its body: {Reason} (entity "
                   "{Entity}); resave the level",
                   context.entry->id.value, reason, entity);
        return LevelCookFail(context, AssetDiagnosticCode::StreamingDescriptorsStale,
                             ErrorCode::CorruptData);
    }

    Result<Guid> EntityOf(ObjectHandle actor) noexcept {
        auto borrowed = registry_.Resolve<Actor>(access_, actor);
        if (!borrowed) {
            return Result<Guid>::Failure(borrowed.Error());
        }

        auto value = borrowed.Value().Get();
        return value ? Result<Guid>::Success(value.Value()->GetEntityGuid())
                     : Result<Guid>::Failure(value.Error());
    }

    Result<void> ReadActors(ObjectHandle level, Array<ObjectHandle>& actors,
                            ObjectHandle& script) noexcept {
        auto borrowed = registry_.Resolve<Level>(access_, level);
        if (!borrowed) {
            return Result<void>::Failure(borrowed.Error());
        }

        auto owner = borrowed.Value().Get();
        if (!owner) {
            return Result<void>::Failure(owner.Error());
        }

        script = owner.Value()->LevelScriptActor();
        return actors.TryAppend(owner.Value()->Actors());
    }

    // level의 굽는 인스턴스를 저장이 적은 행(rows — entity 순)과 짝짓는다. inner면 WorldSettings와
    // 레벨 스크립트도 dropped에 넣는다.
    Result<void> FindInstances(ObjectHandle level, Span<const LevelInstanceRow> rows,
                               CookContext& context, bool inner, LevelFacts& facts) noexcept {
        Array<ObjectHandle> actors(allocator_);
        ObjectHandle script;
        if (auto read = ReadActors(level, actors, script); !read) {
            return Forward(context, read);
        }

        for (const ObjectHandle actor : actors) {
            if (actor.IsNull()) {
                continue;
            }

            auto type = registry_.AcquireType(access_, actor);
            auto target = EmbeddedLevelOf(registry_, access_, actor);
            auto entity = EntityOf(actor);
            if (!type || !target || !entity) {
                const ErrorCode error = !type     ? type.Error()
                                        : !target ? target.Error()
                                                  : entity.Error();
                return Forward(context, Result<void>::Failure(error));
            }

            const bool fixed =
                inner && (actor == script || type.Value().IsA(ObjectTypeIdOf<WorldSettings>()));
            if (!fixed && target.Value().IsNull()) {
                continue;
            }

            if (auto added = facts.dropped.Add(entity.Value()); !added) {
                return Forward(context, Result<void>::Failure(added.Error()));
            }

            if (fixed) {
                continue;
            }

            LevelInstanceRow key;
            key.entity = entity.Value();
            const usize row = algo::LowerBound(rows, key, &LevelInstanceRowLess);
            if (row >= rows.Size() || !(rows[row].entity == key.entity)) {
                return Stale(context, key.entity, "a level instance has no row");
            }

            if (!(rows[row].level == target.Value())) {
                return Stale(context, key.entity, "a level instance uses another level");
            }

            auto inserted = facts.instances.Insert(key.entity, static_cast<uint32>(row));
            if (!inserted) {
                return Forward(context, Result<void>::Failure(inserted.Error()));
            }

            if (inserted.Value() == InsertOutcome::AlreadyPresent) {
                return Stale(context, key.entity, "two level instances share an entity");
            }

            if (auto pushed =
                    facts.placed.TryPushBack(EmbeddedLevelActor{actor, rows[row].transform});
                !pushed) {
                return Forward(context, pushed);
            }
        }

        if (facts.placed.Size() != rows.Size()) {
            for (const LevelInstanceRow& row : rows) {
                if (!facts.instances.Contains(row.entity)) {
                    return Stale(context, row.entity, "a row has no embedded level instance");
                }
            }
        }

        return Result<void>::Success();
    }

    // 인스턴스 Actor를 level에서 뺀다.
    Result<void> RemoveInstances(ObjectHandle level, const LevelFacts& facts,
                                 CookContext& context) noexcept {
        for (const EmbeddedLevelActor& placed : facts.placed) {
            if (auto pushed = removed_.TryPushBack(placed.actor); !pushed) {
                return Forward(context, pushed);
            }
        }

        auto removed = RemoveEmbeddedLevelActors(registry_, access_, level, facts.placed.View());
        if (removed) {
            return removed;
        }

        if (removed.Error() == ErrorCode::CorruptData) {
            return Stale(context, Guid{}, "a level instance moved");
        }

        Log::Error(LogLevelEmbedCook,
                   "Level {Level} level instances could not be embedded: {Error}",
                   context.entry->id.value, ErrorCodeName(removed.Error()));
        return Forward(context, removed);
    }

    // 바깥 레벨의 행에서 인스턴스 행과 그 행을 가리키는 참조를 빼고 할 일을 만든다.
    Result<void> TakeOuterRows(const LevelFacts& facts) noexcept {
        Array<StreamingActorDescriptor>& rows = state_.streaming->descriptors;
        usize kept = 0;
        for (usize index = 0; index < rows.Size(); ++index) {
            StreamingActorDescriptor& row = rows[index];
            if (auto dropped = DropReferences(row, facts); !dropped) {
                return dropped;
            }

            if (!IsDropped(row, facts)) {
                if (kept != index) {
                    rows[kept] = Move(row);
                }

                ++kept;
                continue;
            }

            EmbedTask task(allocator_);
            if (auto pushed = task.ancestors.TryPushBack(state_.context->entry->id); !pushed) {
                return pushed;
            }

            if (auto added = AddTask(state_.embedded[*facts.instances.Find(row.entity)],
                                     Transform{}, row, Move(task));
                !added) {
                return added;
            }
        }

        return kept == rows.Size() ? Result<void>::Success()
                                   : rows.TryRemoveAt(kept, rows.Size() - kept);
    }

    static bool IsDropped(const StreamingActorDescriptor& row, const LevelFacts& facts) noexcept {
        return row.kind == StreamingDescriptorKind::Actor && facts.dropped.Contains(row.entity);
    }

    static Result<void> DropReferences(StreamingActorDescriptor& row,
                                       const LevelFacts& facts) noexcept {
        usize kept = 0;
        for (const Guid& reference : row.references) {
            if (!facts.dropped.Contains(reference)) {
                row.references[kept] = reference;
                ++kept;
            }
        }

        return row.references.TryResize(kept);
    }

    // 인스턴스 행 row(바깥 레벨의 값)가 가리키는 레벨을 할 일에 더한다. parent는 instance가 든
    // 레벨의 자리다.
    Result<void> AddTask(const LevelInstanceRow& instance, const Transform& parent,
                         const StreamingActorDescriptor& row, EmbedTask&& task) noexcept {
        task.level = instance.level;
        task.actor = row.entity;
        task.instance = LevelInstanceSubsystem::DeriveLevelInstanceGuid(row.entity);
        task.transform =
            ApplyLevelTransformTo(parent, instance.transform, LevelTransformParts::All());
        task.spatial = row.spatiallyLoaded;
        if (!task.grid.TryAssign(row.runtimeGrid.View()) ||
            !task.layers.TryAppend(row.worldLayers.View())) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        return tasks_.TryPushBack(Move(task));
    }

    // 레벨 인스턴스 하나의 안쪽 레벨을 바깥 Level에 합친다.
    Result<void> EmbedOne(const EmbedTask& task) noexcept {
        if (auto checked = CheckTask(task); !checked) {
            return checked;
        }

        LevelEmbedSource* source = nullptr;
        if (auto opened = OpenSource(task, source); !opened) {
            return opened;
        }

        CookContext& context = source->context;
        AssetDiagnosticCode code = AssetDiagnosticCode::None;
        WorldBodyLoadOptions load;
        load.configuration = ClassDefaultsConfiguration::Editor;
        load.diagnostic = &code;
        auto stage =
            BeginLevelBody(allocator_, registry_, registry_.Types(), access_, source->body.View(),
                           WorldBodyTables{source->types.View(), source->subobjects.View()}, load);
        if (!stage) {
            return FailBody(context, code, stage.Error());
        }

        if (auto valid = ValidateWorldBody(*stage.Value()); !valid) {
            return FailBody(context, code, valid.Error());
        }

        ConstructionContext transaction(registry_, access_);
        auto root = CommitLevelBody(*stage.Value(), transaction, {});
        if (!root) {
            return FailBody(context, code, root.Error());
        }

        const ObjectHandle inner = root.Value().Handle();
        // 행의 노드는 Strip 전에 찾는다(LevelRecodeComponentData와 같다).
        if (state_.cookComponents) {
            if (auto located = LocateLevelComponentRows(registry_, access_, inner, *stage.Value(),
                                                        &source->components);
                !located) {
                return located;
            }
        }

        if (auto stripped = StripInner(context, inner); !stripped) {
            return stripped;
        }

        if (auto checked = CheckInnerRows(*source, inner); !checked) {
            return checked;
        }

        LevelFacts facts(allocator_);
        if (auto found = FindInstances(inner, source->embedded.View(), context, true, facts);
            !found) {
            return found;
        }

        if (auto checked =
                CheckStandalone(inner, source->embedded.View(), source->standalone.View(), context);
            !checked) {
            return checked;
        }

        if (auto remapped = Remap(task, context, stage.Value()->Nodes()); !remapped) {
            return remapped;
        }

        if (state_.cookPlacements) {
            if (auto cooked = CookPlacements(context, inner); !cooked) {
                return cooked;
            }
        }

        if (auto removed = RemoveInstances(inner, facts, context); !removed) {
            return removed;
        }

        if (auto merged =
                MergeEmbeddedLevel(registry_, access_, level_, inner, task.transform, removed_);
            !merged) {
            Log::Error(LogLevelEmbedCook,
                       "Level {Inner} could not be embedded in level {Level}: {Error}",
                       context.entry->id.value, state_.context->entry->id.value,
                       ErrorCodeName(merged.Error()));
            return Forward(context, merged);
        }

        if (auto kept = innerLevels_.TryPushBack(inner); !kept) {
            return Forward(context, kept);
        }

        if (auto kept = state_.streaming->embeddedInstances.TryPushBack(task.instance); !kept) {
            return Forward(context, kept);
        }

        if (auto added = AddRows(task, *source, facts); !added) {
            return Forward(context, added);
        }

        return Result<void>::Success();
    }

    Result<void> CheckTask(const EmbedTask& task) noexcept {
        CookContext& outer = *state_.context;
        for (const AssetId& ancestor : task.ancestors) {
            if (ancestor == task.level) {
                Log::Error(LogLevelEmbedCook,
                           "Level {Level} would embed level {Inner} inside itself (level instance "
                           "{Entity}); remove the level instance or make it Standalone",
                           outer.entry->id.value, task.level.value, task.actor);
                return LevelCookFail(outer, AssetDiagnosticCode::UnsupportedCycle,
                                     ErrorCode::InvalidArgument, task.level);
            }
        }

        if (task.ancestors.Size() > MaxEmbeddedLevelDepth) {
            Log::Error(LogLevelEmbedCook,
                       "Level {Level} embeds level instances more than {Limit} levels deep (level "
                       "{Inner}); make one of them Standalone",
                       outer.entry->id.value, MaxEmbeddedLevelDepth, task.level.value);
            return LevelCookFail(outer, AssetDiagnosticCode::None, ErrorCode::CapacityExceeded,
                                 task.level);
        }

        if (!IsAcceptableLevelTransform(task.transform)) {
            Log::Error(LogLevelEmbedCook,
                       "Level {Level} cannot embed level {Inner}: the transform of level instance "
                       "{Entity} is not finite or has a zero scale",
                       outer.entry->id.value, task.level.value, task.actor);
            return LevelCookFail(outer, AssetDiagnosticCode::None, ErrorCode::InvalidArgument,
                                 task.level);
        }

        return Result<void>::Success();
    }

    Result<void> FailBody(CookContext& context, AssetDiagnosticCode code,
                          ErrorCode error) noexcept {
        Log::Error(LogLevelEmbedCook,
                   "Level {Inner} could not be read to embed it in level {Level}: {Error}",
                   context.entry->id.value, state_.context->entry->id.value, ErrorCodeName(error));
        return LevelCookFail(context, code, error);
    }

    // 쿠킹에서 뺀 레벨은 굽지 않는다. 그 레벨이 쓰는 에셋은 쿠킹 대상이 아니라 구운 셀을 읽지
    // 못한다.
    Result<void> CheckCooked(CookContext& outer, const EmbedTask& task) noexcept {
        const usize found = algo::BinarySearch(
            outer.excluded, task.level, [](AssetId left, AssetId right) noexcept {
                return left.value.high != right.value.high ? left.value.high < right.value.high
                                                           : left.value.low < right.value.low;
            });
        if (found == algo::NotFound) {
            return Result<void>::Success();
        }

        Log::Error(LogLevelEmbedCook,
                   "Level {Level} embeds level {Inner} (level instance {Entity}), which is "
                   "excluded from cooking (neverCook); remove the instance or cook the level",
                   outer.entry->id.value, task.level.value, task.actor);
        return LevelCookFail(outer, AssetDiagnosticCode::NeverCookReferenced,
                             ErrorCode::InvalidArgument, task.level);
    }

    // task의 레벨을 연다. 앞 인스턴스가 이미 열었으면 그것을 쓴다.
    Result<void> OpenSource(const EmbedTask& task, LevelEmbedSource*& out) noexcept {
        if (const uint32* known = state_.sourceIndices.Find(task.level)) {
            out = state_.sources[*known].Get();
            return Result<void>::Success();
        }

        CookContext& outer = *state_.context;
        if (auto checked = CheckCooked(outer, task); !checked) {
            return checked;
        }

        auto made = UniquePtr<LevelEmbedSource>::TryMake(allocator_, allocator_, outer,
                                                         state_.components->cookers);
        if (!made) {
            return LevelCookFail(outer, AssetDiagnosticCode::None, made.Error());
        }

        LevelEmbedSource& source = *made.Value();
        source.components.skipsBadRows = state_.components->skipsBadRows;
        AssetDiagnostic opened;
        opened.code = AssetDiagnosticCode::MissingDependency;
        if (auto read = ReadSource(task.level, source, opened); !read) {
            Log::Error(LogLevelEmbedCook,
                       "Level {Level} could not open level {Inner} to embed it (level instance "
                       "{Entity}): {Error}",
                       outer.entry->id.value, task.level.value, task.actor,
                       ErrorCodeName(read.Error()));
            return LevelCookFail(outer, opened.code, read.Error(), task.level);
        }

        // 저장한 좌표에서 바꾼다. 합칠 때 다른 행과 같이 옮긴다.
        if (auto widened = state_.bounds->Widen(task.level, source.standalone.View(),
                                                source.descriptors.View());
            !widened) {
            return widened;
        }

        if (state_.cookComponents) {
            if (auto rows = ReadLevelComponentCookRows(source.components, sourceTable_.View());
                !rows) {
                return rows;
            }
        }

        out = &source;
        auto inserted =
            state_.sourceIndices.Insert(task.level, static_cast<uint32>(state_.sources.Size()));
        if (!inserted) {
            return LevelCookFail(outer, AssetDiagnosticCode::None, inserted.Error());
        }

        auto pushed = state_.sources.TryPushBack(Move(made.Value()));
        return pushed ? Result<void>::Success() : Forward(outer, pushed);
    }

    // 에디터 패키지에서 레벨의 값과 본문을 읽는다. opened에 실패의 진단 코드를 둔다.
    Result<void> ReadSource(AssetId level, LevelEmbedSource& source,
                            AssetDiagnostic& opened) noexcept {
        CookContext& context = source.context;
        if (context.index == nullptr || context.dependencies == nullptr) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        auto indexed = context.index->FindById(level);
        if (!indexed) {
            return Result<void>::Failure(indexed.Error());
        }

        context.entry = indexed.Value();
        // 레벨 에셋은 편집기 패키지 Registry에 있다.
        ObjectAccessScope scope(context.access);
        auto package = context.dependencies->Open(level, &opened);
        if (!package) {
            return Result<void>::Failure(package.Error());
        }

        opened.code = AssetDiagnosticCode::CorruptPackage;
        context.package = package.Value();
        context.bulkSource = context.dependencies->BulkSource(level);
        if (context.bulkSource == nullptr) {
            return Result<void>::Failure(ErrorCode::NotFound);
        }

        auto asset = context.registry->FindChild(context.access, package.Value(), StringView());
        if (!asset) {
            return Result<void>::Failure(asset.Error());
        }

        auto borrowed = context.registry->Resolve<LevelAsset>(context.access, asset.Value());
        if (!borrowed) {
            opened.code = AssetDiagnosticCode::TypeMismatch;
            return Result<void>::Failure(borrowed.Error());
        }

        auto value = borrowed.Value().Get();
        return value ? CopySource(*value.Value(), source) : Result<void>::Failure(value.Error());
    }

    Result<void> CopySource(const LevelAsset& level, LevelEmbedSource& source) noexcept {
        auto stored = source.context.bulkSource->ReadBulk(level.body);
        if (!stored) {
            return Result<void>::Failure(stored.Error());
        }

        auto bytes = DecodeWorldBodyBytes(level.bodyCodec, level.bodyRawBytes, MaxLevelBodyBytes,
                                          stored.Value(), source.body);
        if (!bytes) {
            return Result<void>::Failure(bytes.Error());
        }

        // 압축하지 않은 본문은 저장소의 span이라 다음 읽기까지만 산다.
        if (bytes.Value().Data() != source.body.Data()) {
            source.body.Clear();
            if (auto copied = source.body.TryAppend(bytes.Value()); !copied) {
                return copied;
            }
        }

        sourceTable_.Clear();
        if (state_.cookComponents) {
            if (auto copied = CopyLevelComponentRows(level.componentData.View(), sourceTable_);
                !copied) {
                return copied;
            }
        } else {
            NoteUncookedLevelComponentTypes(source.context, level.componentData.View());
        }

        for (const LevelEntityLevel& row : level.entityLevels) {
            LevelEntityLevel copy(allocator_);
            copy.entity = row.entity;
            if (auto assigned = copy.level.TryAssign(row.level); !assigned) {
                return assigned;
            }

            if (auto pushed = source.entities.TryPushBack(Move(copy)); !pushed) {
                return pushed;
            }
        }

        for (const WorldBodySubobject& row : level.bodySubobjects) {
            if (auto pushed = source.subobjects.TryPushBack(row); !pushed) {
                return pushed;
            }
        }

        for (const WorldBodyType& row : level.bodyTypes) {
            if (auto pushed = source.types.TryPushBack(row); !pushed) {
                return pushed;
            }
        }

#if ROCKS_WITH_EDITOR_DATA
        if (auto copied = source.embedded.TryAppend(level.embeddedLevels.View()); !copied) {
            return copied;
        }

        if (auto copied = source.standalone.TryAppend(level.standaloneLevels.View()); !copied) {
            return copied;
        }

        return CopyStreamingDescriptors(level.streamingDescriptors.View(), source.descriptors);
#else
        return Result<void>::Success();
#endif
    }

    Result<void> StripInner(CookContext& context, ObjectHandle inner) noexcept {
        Array<LevelDiagnostic> found(allocator_);
        auto stripped = StripEditorOnlyLevelObjects(registry_, access_, inner, found);
        if (stripped) {
            return Result<void>::Success();
        }

        if (stripped.Error() != ErrorCode::InvalidArgument || found.IsEmpty()) {
            return FailBody(context, AssetDiagnosticCode::None, stripped.Error());
        }

        LogLevelDiagnostics(context.entry->id, LevelCheckPoint::Cook, found.View());
        auto failed =
            LevelCookFail(context, LevelDiagnosticAssetCode(found[0].code), stripped.Error());
        if (context.failure != nullptr) {
            context.failure->detail = found.Size();
        }

        return failed;
    }

    // 안쪽 레벨의 스트리밍 행을 그 본문과 대조한다(3.1절 2 — 다시 저장할 레벨을 알리려면 합치기
    // 앞에서 봐야 한다).
    Result<void> CheckInnerRows(LevelEmbedSource& source, ObjectHandle inner) noexcept {
        LevelStreamingSplitState check(allocator_);
        check.level = source.context.entry->id;
        check.hooks = source.context.hooks;
        check.host = &source.host;
        check.descriptors = Move(source.descriptors);
        auto checked = CheckStreamingRows(registry_, access_, inner, check);
        source.descriptors = Move(check.descriptors);
        return checked;
    }

    // 안쪽 본문의 Entity 값과 배치를 바깥 레벨의 값으로 바꾼다.
    Result<void> Remap(const EmbedTask& task, CookContext& context,
                       Span<const ObjectHandle> nodes) noexcept {
        EntityRemapEmbed embed;
        embed.levelInstance = task.instance;
        embed.levelTransform = task.transform;
        EntityRemapAssets assets;
        assets.registry = context.registry;
        assets.access = &context.access;
        assets.find = &FindPrefab;
        assets.user = &context;
        EntityRemapCallbacks callbacks;
        callbacks.embed = &embed;
        callbacks.placement = &FindPlacementHook;
        callbacks.assets = &assets;
        callbacks.user = &context;
        Array<EntityRemap> issued(allocator_);
        auto remapped =
            RemapEntities(registry_, registry_.Types(), access_, nodes, callbacks, issued);
        if (!remapped) {
            return FailBody(context, AssetDiagnosticCode::None, remapped.Error());
        }

        return remapped;
    }

    Result<void> CookPlacements(CookContext& context, ObjectHandle inner) noexcept {
        LevelPlacementCookRun run;
        run.context = &context;
        run.cookers = state_.placementCookers;
        run.countStale = true;
        LevelRecodePlacements placements;
        placements.cook = &CookLevelPlacements;
        placements.user = &run;
        if (context.failure != nullptr) {
            *context.failure = AssetDiagnostic{};
        }

        auto cooked = CookRecodedPlacements(allocator_, registry_, access_, inner, placements);
        if (cooked) {
            return cooked;
        }

        Log::Error(LogLevelEmbedCook,
                   "Level {Inner} placements could not be prepared to embed it in level {Level}: "
                   "{Error}",
                   context.entry->id.value, state_.context->entry->id.value,
                   ErrorCodeName(cooked.Error()));
        // 쿠커가 둔 진단은 그대로 둔다.
        const bool noted = context.failure != nullptr && context.failure->error != ErrorCode::None;
        if (!noted) {
            return Forward(context, cooked);
        }

        return cooked;
    }

    static Guid Embedded(const EmbedTask& task, const Guid& local) noexcept {
        return DeriveGuid(World::LevelInstanceEntityDomain, task.instance, local);
    }

    // 안쪽 레벨의 스트리밍 행, componentData 행, 다른 Level 행을 바깥 레벨의 것으로 더하고, 안쪽
    // 레벨의 인스턴스를 할 일에 더한다.
    Result<void> AddRows(const EmbedTask& task, const LevelEmbedSource& source,
                         const LevelFacts& facts) noexcept {
        Array<StreamingActorDescriptor> rows(allocator_);
        if (auto copied = CopyStreamingDescriptors(source.descriptors.View(), rows); !copied) {
            return copied;
        }

        for (StreamingActorDescriptor& row : rows) {
            const bool dropped = IsDropped(row, facts);
            const uint32* instance = dropped ? facts.instances.Find(row.entity) : nullptr;
            // WorldSettings와 레벨 스크립트의 행이다.
            if (dropped && instance == nullptr) {
                continue;
            }

            if (auto placed = PlaceRow(task, facts, row); !placed) {
                return placed;
            }

            if (instance == nullptr) {
                if (auto pushed = state_.streaming->descriptors.TryPushBack(Move(row)); !pushed) {
                    return pushed;
                }

                continue;
            }

            EmbedTask next(allocator_);
            if (!next.ancestors.TryAppend(task.ancestors.View()) ||
                !next.ancestors.TryPushBack(task.level)) {
                return Result<void>::Failure(ErrorCode::OutOfMemory);
            }

            if (auto added = AddTask(source.embedded[*instance], task.transform, row, Move(next));
                !added) {
                return added;
            }
        }

        if (auto added = AddEntityRows(source); !added) {
            return added;
        }

        return state_.cookComponents ? AddComponentRows(task, source) : Result<void>::Success();
    }

    // 안쪽 행의 지역 값을 바깥 레벨의 값으로 바꾸고 인스턴스 사슬의 값을 물려준다.
    Result<void> PlaceRow(const EmbedTask& task, const LevelFacts& facts,
                          StreamingActorDescriptor& row) noexcept {
        if (auto dropped = DropReferences(row, facts); !dropped) {
            return dropped;
        }

        row.entity = Embedded(task, row.entity);
        for (Guid& reference : row.references) {
            reference = Embedded(task, reference);
        }

        algo::Sort(row.references.View(), &level_entity_order::Less);
        const BoxSphereBounds<double> box =
            PlaceLevelBox(task.transform, row.boundsMin, row.boundsMax);
        row.boundsMin = box.origin - box.boxExtent;
        row.boundsMax = box.origin + box.boxExtent;
        row.spatiallyLoaded = row.spatiallyLoaded && task.spatial;
        // 가장 바깥에서 처음으로 비지 않은 격자가 이긴다.
        if (!task.grid.View().IsEmpty()) {
            if (auto assigned = row.runtimeGrid.TryAssign(task.grid.View()); !assigned) {
                return assigned;
            }
        }

        for (const AssetId& layer : task.layers) {
            const usize at = algo::LowerBound(row.worldLayers.View(), layer, &AssetLess);
            if (at < row.worldLayers.Size() && row.worldLayers[at] == layer) {
                continue;
            }

            if (auto inserted = row.worldLayers.TryInsert(layer, at); !inserted) {
                return inserted;
            }
        }

        return Result<void>::Success();
    }

    Result<void> AddEntityRows(const LevelEmbedSource& source) noexcept {
        for (const LevelEntityLevel& row : source.entities) {
            LevelEntityLevel copy(allocator_);
            copy.entity = row.entity;
            if (auto assigned = copy.level.TryAssign(row.level); !assigned) {
                return assigned;
            }

            if (auto pushed = state_.entities->TryPushBack(Move(copy)); !pushed) {
                return pushed;
            }
        }

        return Result<void>::Success();
    }

    Result<void> AddComponentRows(const EmbedTask& task, const LevelEmbedSource& source) noexcept {
        LevelComponentCookState& to = *state_.components;
        const LevelComponentCookState& from = source.components;
        const usize count = to.rows.Size() + from.rows.Size();
        if (!to.rows.TryReserve(count) || !to.nodes.TryReserve(count) ||
            !to.owners.TryReserve(count)) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        for (usize index = 0; index < from.rows.Size(); ++index) {
            LevelComponentCookRow row = from.rows[index];
            row.entity = Embedded(task, row.entity);
            (void)to.rows.TryPushBack(row);
            (void)to.nodes.TryPushBack(from.nodes[index]);
            (void)to.owners.TryPushBack(from.owners[index]);
        }

        return Result<void>::Success();
    }

    // 합친 표를 제 순서로 둔다.
    Result<void> SortRows() noexcept {
        algo::Sort(state_.streaming->descriptors.View(), &StreamingDescriptorLess);
        Array<LevelEntityLevel>& entities = *state_.entities;
        algo::Sort(entities.View(), &EntityRowLess);
        usize kept = 0;
        for (usize index = 0; index < entities.Size(); ++index) {
            // 두 레벨이 같은 대상을 가리키면 행이 겹친다.
            if (kept != 0 && entities[kept - 1].entity == entities[index].entity) {
                continue;
            }

            if (kept != index) {
                entities[kept] = Move(entities[index]);
            }

            ++kept;
        }

        if (kept != entities.Size()) {
            if (auto trimmed = entities.TryRemoveAt(kept, entities.Size() - kept); !trimmed) {
                return trimmed;
            }
        }

        return state_.cookComponents ? SortLevelComponentRows(*state_.components)
                                     : Result<void>::Success();
    }

    // 뺀 Actor를 남은 Actor가 강하게 가리키면 본문이 그 Actor를 담게 되므로 멈춘다(3.8절 5·6).
    Result<void> CheckStrongReferences() noexcept {
        CookContext& outer = *state_.context;
        // 뺀 Actor의 Component나 안쪽 Level을 가리켜도 그 Actor가 본문에 담긴다.
        Array<ObjectHandle> targets(allocator_);
        if (auto copied = targets.TryAppend(innerLevels_.View()); !copied) {
            return Forward(outer, copied);
        }

        for (const ObjectHandle actor : removed_) {
            if (auto pushed = targets.TryPushBack(actor); !pushed) {
                return Forward(outer, pushed);
            }

            if (auto collected =
                    registry_.CollectInners(access_, actor, InnerOrder::DepthFirst, targets);
                !collected) {
                return Forward(outer, collected);
            }
        }

        Array<StrongReferrer> referrers(allocator_);
        if (auto found = registry_.FindStrongReferrers(access_, targets.View(), referrers);
            !found) {
            return Forward(outer, found);
        }

        Array<ObjectHandle> actors(allocator_);
        ObjectHandle script;
        if (auto read = ReadActors(level_, actors, script); !read) {
            return Forward(outer, read);
        }

        algo::Sort(actors.View(), &ObjectHandleLess);
        for (const StrongReferrer& referrer : referrers) {
            for (ObjectHandle current = referrer.owner; !current.IsNull();) {
                const usize at = algo::LowerBound(actors.View(), current, &ObjectHandleLess);
                if (at < actors.Size() && actors[at] == current) {
                    return FailStrongReference(outer, current);
                }

                auto parent = registry_.GetOuter(access_, current);
                if (!parent) {
                    return Forward(outer, Result<void>::Failure(parent.Error()));
                }

                current = parent.Value();
            }
        }

        return Result<void>::Success();
    }

    // 남은 Actor의 SoftEntityId 가운데 뺀 Actor를 가리키는 값을 비운다. weak 참조가 null이 되는
    // 것과 같다(3.8절 5·6). 다시 매긴 뒤라 안쪽 Actor의 값도 바깥 레벨의 값이다.
    Result<void> ClearRemovedEntities() noexcept {
        CookContext& outer = *state_.context;
        RemovedEntityRun run{outer.entry->id, Array<EntityRemap>(allocator_)};
        for (const ObjectHandle actor : removed_) {
            auto entity = EntityOf(actor);
            if (!entity) {
                return Forward(outer, Result<void>::Failure(entity.Error()));
            }

            if (entity.Value() == Guid{}) {
                continue;
            }

            if (auto pushed = run.table.TryPushBack(EntityRemap{entity.Value(), Guid{}}); !pushed) {
                return Forward(outer, pushed);
            }
        }

        Array<ObjectHandle> actors(allocator_);
        ObjectHandle script;
        if (auto read = ReadActors(level_, actors, script); !read) {
            return Forward(outer, read);
        }

        Array<ObjectHandle> nodes(allocator_);
        for (const ObjectHandle actor : actors) {
            if (actor.IsNull()) {
                continue;
            }

            if (auto pushed = nodes.TryPushBack(actor); !pushed) {
                return Forward(outer, pushed);
            }

            if (auto collected =
                    registry_.CollectInners(access_, actor, InnerOrder::DepthFirst, nodes);
                !collected) {
                return Forward(outer, collected);
            }
        }

        EntityRemapCallbacks callbacks;
        callbacks.issue = &KeepEntity;
        callbacks.deriveExpanded = &AppendRemovedEntities;
        callbacks.cleared = &NoteClearedEntity;
        callbacks.user = &run;
        Array<EntityRemap> issued(allocator_);
        auto cleared =
            RemapEntities(registry_, registry_.Types(), access_, nodes.View(), callbacks, issued);
        if (!cleared) {
            return FailBody(outer, AssetDiagnosticCode::None, cleared.Error());
        }

        return cleared;
    }

    Result<void> FailStrongReference(CookContext& outer, ObjectHandle actor) noexcept {
        auto entity = EntityOf(actor);
        Log::Error(
            LogLevelEmbedCook,
            "Level {Level} entity {Entity} holds a strong reference to an embedded level "
            "instance, to the world settings or level script of an embedded level, or to the "
            "embedded level itself; those objects do not exist in the game, so clear the "
            "reference or make the level instance Standalone",
            outer.entry->id.value, entity ? entity.Value() : Guid{});
        return LevelCookFail(outer, AssetDiagnosticCode::None, ErrorCode::InvalidArgument);
    }

    Allocator& allocator_;
    ObjectRegistry& registry_;
    const ObjectAccessContext& access_;
    ObjectHandle level_;
    LevelEmbedCookState& state_;
    Array<EmbedTask> tasks_;
    // 바깥 레벨로 가지 않은 Actor다(인스턴스 Actor, 안쪽 WorldSettings와 레벨 스크립트).
    Array<ObjectHandle> removed_;
    // 합치고 난 안쪽 Level이다.
    Array<ObjectHandle> innerLevels_;
    // 지금 여는 레벨의 에디터 componentData 표다.
    Array<LevelComponentData> sourceTable_{allocator_};
};

} // namespace level_embed_cook

Result<void> EmbedLevelInstances(ObjectRegistry& registry, const ObjectAccessContext& access,
                                 ObjectHandle level, void* user) noexcept {
    LevelEmbedCookState& state = *static_cast<LevelEmbedCookState*>(user);
    level_embed_cook::LevelEmbedder embedder(registry, access, level, state);
    return state.streaming->enabled ? embedder.Run() : embedder.WarnUnsaved();
}

} // namespace rocks::level_detail

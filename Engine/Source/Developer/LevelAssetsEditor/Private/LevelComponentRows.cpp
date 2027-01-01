#include "LevelComponentRows.h"

#include <Base/Compiler.h>
#include <ContentHashing/ContentHasher.h>
#include <Core/Algorithms.h>
#include <Core/Diagnostics/Log.h>
#include <LevelAssets/LevelBody.h>
#include <LevelAssets/LevelComponentTable.h>
#include <LevelAssets/LevelEntityLookup.h>
#include <Object/NativeEditData.h>
#include <Object/ObjectAccessContext.h>
#include <Object/TypeLease.h>
#include <Object/TypeRegistry.h>
#include <World/Level.generated.h>
#include <WorldBody/WorldBody.h>

namespace rocks::level_detail {

namespace {

constexpr LogCategory LogLevelComponentRows{"LevelAssets"};

// handle 객체의 지금 형 이름이다(로그용 — 조회 실패면 빈 값). lease를 함께 쥐어 이름을 살려 둔다.
struct LevelComponentTypeName {
    LevelComponentTypeName(ObjectRegistry& registry, const ObjectAccessContext& access,
                           ObjectHandle node) noexcept
        : lease(registry.AcquireType(access, node)) {
    }

    StringView Name() const noexcept {
        if (!lease) {
            return StringView();
        }

        const Span<const char> name = lease.Value().Schema().name;
        return StringView(name.Data(), name.Size());
    }

    Result<TypeLease> lease;
};

bool LevelComponentDraftLess(const LevelComponentDraft& left,
                             const LevelComponentDraft& right) noexcept {
    return LevelComponentDataLess(left.row, right.row);
}

// 대조 실패 하나를 알린다(Warning).
void WarnLevelComponentRow(AssetId asset, usize index, const LevelComponentPending& row,
                           StringView reason, ErrorCode error) noexcept {
    Log::Warning(LogLevelComponentRows,
                 "Level {Level} component data row {Index} (entity {Entity}, path '{Path}', type "
                 "{Type}) was not applied: {Reason} ({Error}); the level opens read-only",
                 asset.value, index, row.key.entity, row.key.subPath.View(), row.type, reason,
                 ErrorCodeName(error));
}

// actor와 그 아래 객체(전위 깊이 우선)를 out에 둔다.
Result<void> CollectActorObjects(ObjectRegistry& registry, const ObjectAccessContext& access,
                                 ObjectHandle actor, Array<ObjectHandle>& out) noexcept {
    out.Clear();
    if (auto pushed = out.TryPushBack(actor); !pushed) {
        return pushed;
    }

    return registry.CollectInners(access, actor, InnerOrder::DepthFirst, out);
}

} // namespace

Result<void> CopyLevelComponentRows(Span<const LevelComponentData> rows,
                                    Array<LevelComponentData>& out) noexcept {
    const usize start = out.Size();
    if (auto reserved = out.TryReserve(start + rows.Size()); !reserved) {
        return reserved;
    }

    for (const LevelComponentData& row : rows) {
        LevelComponentData copy(out.GetAllocator());
        copy.entity = row.entity;
        copy.type = row.type;
        copy.data = row.data;
        copy.codec = row.codec;
        copy.rawBytes = row.rawBytes;
        copy.hash = row.hash;
        if (auto assigned = copy.subPath.TryAssign(row.subPath.View()); !assigned) {
            (void)out.TryRemoveAt(start, out.Size() - start);
            return assigned;
        }

        if (auto appended = copy.head.TryAppend(row.head.View()); !appended) {
            (void)out.TryRemoveAt(start, out.Size() - start);
            return appended;
        }

        (void)out.TryPushBack(Move(copy));
    }

    return Result<void>::Success();
}

Result<void> DraftLevelComponentData(Allocator& allocator, World& world, ObjectHandle level,
                                     AssetId asset, Span<const ObjectHandle> nodes,
                                     Span<const LevelComponentData> previous,
                                     Array<LevelComponentDraft>& out) noexcept {
    out.Clear();
    ObjectRegistry& registry = world.Objects();
    const ObjectAccessContext access = world.Access();
    for (const ObjectHandle node : nodes) {
        auto hooked = HasNativeEditData(registry, access, node);
        if (!hooked) {
            Log::Error(LogLevelComponentRows,
                       "Level {Level} object #{Slot} could not be checked for native edit data: "
                       "{Error}",
                       asset.value, node.slot, ErrorCodeName(hooked.Error()));
            return Result<void>::Failure(hooked.Error());
        }

        if (!hooked.Value()) {
            continue;
        }

        const LevelComponentTypeName type(registry, access, node);
        if (!type.lease) {
            return Result<void>::Failure(type.lease.Error());
        }

        auto ref = world.MakeEntityRef(allocator, node, level);
        if (!ref) {
            if (ref.Error() == ErrorCode::InvalidArgument) {
                Log::Error(LogLevelComponentRows,
                           "Level {Level} object #{Slot} of type {Type} has native edit data but "
                           "is neither an actor nor under one; only actor data is saved with a "
                           "level",
                           asset.value, node.slot, type.Name());
            } else {
                Log::Error(LogLevelComponentRows,
                           "Level {Level} object #{Slot} of type {Type} with native edit data "
                           "could not be named: {Error}",
                           asset.value, node.slot, type.Name(), ErrorCodeName(ref.Error()));
            }

            return Result<void>::Failure(ref.Error());
        }

        LevelComponentDraft draft(allocator);
        draft.row.entity = ref.Value().entity;
        draft.row.type = type.lease.Value().Id();
        if (auto assigned = draft.row.subPath.TryAssign(ref.Value().subPath.View()); !assigned) {
            return assigned;
        }

#if ROCKS_WITH_EDITOR_DATA
        const Result<void> written = WriteNodeNativeEditData(
            registry, access, node, NativeEditDataPurpose::LevelSave, draft.bytes);
#else
        // 에디터 데이터가 없는 빌드는 hook이 없다고 본다(HasNativeEditData가 늘 거짓).
        const Result<void> written = Result<void>::Failure(ErrorCode::Unsupported);
#endif
        if (!written) {
            Log::Error(LogLevelComponentRows,
                       "Level {Level} native edit data of {Type} at entity {Entity} path '{Path}' "
                       "could not be written for saving ({Error}); the level is not saved",
                       asset.value, type.Name(), draft.row.entity, draft.row.subPath.View(),
                       ErrorCodeName(written.Error()));
            return Result<void>::Failure(written.Error());
        }

        if (draft.bytes.Size() > MaxLevelBodyBytes) {
            Log::Error(LogLevelComponentRows,
                       "Level {Level} native edit data of {Type} at entity {Entity} path '{Path}' "
                       "is {Bytes} bytes; a level row holds at most {Max}",
                       asset.value, type.Name(), draft.row.entity, draft.row.subPath.View(),
                       draft.bytes.Size(), MaxLevelBodyBytes);
            return Result<void>::Failure(ErrorCode::CapacityExceeded);
        }

        draft.row.hash = ContentHasher::Hash(draft.bytes.View());
        const usize headBytes = draft.bytes.Size() < LevelComponentData::MaxHeadBytes
                                    ? draft.bytes.Size()
                                    : LevelComponentData::MaxHeadBytes;
        if (auto copied = draft.row.head.TryAppend(draft.bytes.View().Slice(0, headBytes));
            !copied) {
            return copied;
        }

        if (!draft.bytes.IsEmpty()) {
            // 같은 키·같은 byte의 이전 행은 그 bulk를 그대로 옮긴다(writer가 다시 압축하지 않는다).
            const LevelComponentData* kept =
                FindLevelComponentData(previous, draft.row.entity, draft.row.subPath.View());
            if (kept != nullptr && kept->type == draft.row.type && kept->hash == draft.row.hash &&
                !kept->data.IsEmpty() && kept->codec == WorldBodyCodec::None) {
                draft.row.data = kept->data;
                draft.bytes = Array<uint8>(allocator);
            } else {
                draft.stage = true;
            }
        }

        if (auto pushed = out.TryPushBack(Move(draft)); !pushed) {
            return pushed;
        }
    }

    if (out.Size() > MaxLevelObjects) {
        Log::Error(LogLevelComponentRows,
                   "Level {Level} has {Count} objects with native edit data; a level holds at "
                   "most {Max} component data rows",
                   asset.value, out.Size(), MaxLevelObjects);
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    algo::Sort(out.View(), &LevelComponentDraftLess);
    for (usize index = 1; index < out.Size(); ++index) {
        if (!LevelComponentDataLess(out[index - 1].row, out[index].row)) {
            Log::Error(LogLevelComponentRows,
                       "Level {Level} has two objects with native edit data at entity {Entity} "
                       "path '{Path}'",
                       asset.value, out[index].row.entity, out[index].row.subPath.View());
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    return Result<void>::Success();
}

void WarnExpandedLevelComponentData(World& world, ObjectHandle level, AssetId asset) noexcept {
    ObjectRegistry& registry = world.Objects();
    const ObjectAccessContext access = world.Access();
    Array<ObjectHandle> spawned(registry.ObjectAllocator());
    auto listed = world.With<Level>(level, [&spawned](Level& owner) noexcept -> Result<void> {
        return spawned.TryAppend(owner.SpawnedActors());
    });
    if (!listed) {
        Log::Warning(LogLevelComponentRows,
                     "Level {Level} placed actors could not be checked for native edit data that "
                     "is not saved: {Error}",
                     asset.value, ErrorCodeName(listed.Error()));
        return;
    }

    Array<ObjectHandle> objects(registry.ObjectAllocator());
    for (const ObjectHandle actor : spawned) {
        if (actor.IsNull()) {
            continue;
        }

#if ROCKS_WITH_EDITOR_DATA
        // 끌어 놓기의 미리보기는 레벨의 것이 아니다(RocksStrata 42.10절 6).
        if (world.IsEditorPreviewActor(actor)) {
            continue;
        }
#endif

        if (auto collected = CollectActorObjects(registry, access, actor, objects); !collected) {
            Log::Warning(LogLevelComponentRows,
                         "Level {Level} placed actor {Entity} could not be checked for native "
                         "edit data that is not saved: {Error}",
                         asset.value, world.GetEntityId(actor), ErrorCodeName(collected.Error()));
            continue;
        }

        for (const ObjectHandle object : objects) {
            auto hooked = HasNativeEditData(registry, access, object);
            if (!hooked || !hooked.Value()) {
                continue;
            }

            const LevelComponentTypeName type(registry, access, object);
            Log::Warning(LogLevelComponentRows,
                         "Level {Level} placed actor {Entity} holds {Type} #{Slot} with native "
                         "edit data; placed objects come from their prefab, so this data is not "
                         "saved with the level",
                         asset.value, world.GetEntityId(actor), type.Name(), object.slot);
        }
    }
}

Result<void> StageLevelComponentData(EditorPackageSet& set, AssetId asset,
                                     Array<LevelComponentDraft>& drafts,
                                     Array<LevelComponentData>& rows,
                                     Array<BulkDataRef>& staged) noexcept {
    rows.Clear();
    const usize stagedStart = staged.Size();
    usize toStage = 0;
    for (const LevelComponentDraft& draft : drafts) {
        toStage += draft.stage ? 1 : 0;
    }

    if (auto reserved = rows.TryReserve(drafts.Size()); !reserved) {
        return reserved;
    }

    if (auto reserved = staged.TryReserve(stagedStart + toStage); !reserved) {
        return reserved;
    }

    for (LevelComponentDraft& draft : drafts) {
        if (draft.stage) {
            auto added = set.StageBulk(asset, Move(draft.bytes));
            if (!added) {
                Log::Error(LogLevelComponentRows,
                           "Level {Level} component data at entity {Entity} path '{Path}' could "
                           "not be staged ({Error})",
                           asset.value, draft.row.entity, draft.row.subPath.View(),
                           ErrorCodeName(added.Error()));
                UnstageLevelComponentData(
                    set, asset, staged.View().Slice(stagedStart, staged.Size() - stagedStart));
                (void)staged.TryResize(stagedStart);
                rows.Clear();
                return Result<void>::Failure(added.Error());
            }

            draft.row.data = added.Value();
            draft.row.codec = WorldBodyCodec::None;
            draft.row.rawBytes = 0;
            draft.stage = false;
            (void)staged.TryPushBack(added.Value());
        }

        (void)rows.TryPushBack(Move(draft.row));
    }

    return Result<void>::Success();
}

void UnstageLevelComponentData(EditorPackageSet& set, AssetId asset,
                               Span<const BulkDataRef> staged) noexcept {
    for (const BulkDataRef& ref : staged) {
        if (auto removed = set.UnstageBulk(asset, ref); !removed) {
            Log::Error(LogLevelComponentRows,
                       "A staged component data bulk of level {Level} could not be removed "
                       "({Error})",
                       asset.value, ErrorCodeName(removed.Error()));
        }
    }
}

Result<void> ReadLevelComponentRows(PackageBulkSource& source, Span<const LevelComponentData> rows,
                                    Array<LevelComponentPending>& out) noexcept {
    out.Clear();
    Allocator& allocator = out.GetAllocator();
    if (auto reserved = out.TryReserve(rows.Size()); !reserved) {
        return reserved;
    }

    Array<uint8> scratch(allocator);
    for (const LevelComponentData& row : rows) {
        LevelComponentPending pending(allocator);
        pending.key.entity = row.entity;
        pending.type = row.type;
        if (auto assigned = pending.key.subPath.TryAssign(row.subPath.View()); !assigned) {
            return assigned;
        }

        if (!row.data.IsEmpty()) {
            auto stored = source.ReadBulk(row.data);
            Result<Span<const uint8>> bytes =
                stored ? DecodeWorldBodyBytes(row.codec, row.rawBytes, MaxLevelBodyBytes,
                                              stored.Value(), scratch)
                       : Result<Span<const uint8>>::Failure(stored.Error());
            if (!bytes) {
                if (bytes.Error() == ErrorCode::OutOfMemory) {
                    return Result<void>::Failure(bytes.Error());
                }

                pending.readError = bytes.Error();
            } else if (auto copied = pending.bytes.TryAppend(bytes.Value()); !copied) {
                return copied;
            }
        }

        (void)out.TryPushBack(Move(pending));
    }

    return Result<void>::Success();
}

Result<void> LevelVanishedRows::Collect(const WorldBodyStage& stage, ObjectRegistry& registry,
                                        const ObjectAccessContext& access) noexcept {
    rows_.Clear();
    Allocator& allocator = rows_.GetAllocator();
    Array<WorldBodyVanishedNode> nodes(allocator);
    if (auto read = CollectVanishedWorldBodyNodes(stage, nodes); !read) {
        return read;
    }

    for (const WorldBodyVanishedNode& node : nodes) {
        auto owner = MakeLevelEntityRef(allocator, registry, access, node.owner);
        if (!owner) {
            return Result<void>::Failure(owner.Error());
        }

        if (auto pushed = rows_.TryPushBack(Entry{owner.Value().entity, node.type}); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

bool LevelVanishedRows::Take(const Guid& entity, const TypeId& type) noexcept {
    for (Entry& entry : rows_) {
        if (!entry.taken && entry.entity == entity && entry.type == type) {
            entry.taken = true;
            return true;
        }
    }

    return false;
}

Result<void> MatchLevelComponentRows(Allocator& allocator, ObjectRegistry& registry,
                                     const ObjectAccessContext& access, ObjectHandle level,
                                     AssetId asset, Span<const LevelComponentPending> rows,
                                     uint32 skippedNodes, LevelVanishedRows& vanished,
                                     LevelComponentMatch& out, Array<usize>* failedRows) noexcept {
    out = LevelComponentMatch{};
    Array<LevelEntityActor> table(allocator);
    if (auto built = BuildLevelEntityTable(registry, access, level, table); !built) {
        return built;
    }

    Array<ObjectHandle> matched(allocator);
    if (auto reserved = matched.TryReserve(rows.Size()); !reserved) {
        return reserved;
    }

    EntityRef actorOnly(allocator);
    auto fail = [&](usize index, StringView reason, ErrorCode error) noexcept -> Result<void> {
        WarnLevelComponentRow(asset, index, rows[index], reason, error);
        ++out.failed;
        if (failedRows != nullptr) {
            return failedRows->TryPushBack(index);
        }

        return Result<void>::Success();
    };

    for (usize index = 0; index < rows.Size(); ++index) {
        const LevelComponentPending& row = rows[index];
        const ObjectHandle node = FindLevelEntityNode(registry, access, table.View(), row.key);
        // 클래스가 더는 선언하지 않는 Component의 행이다. 그 타입도 지웠을 수 있어 등록보다 먼저
        // 본다.
        bool resolved = !node.IsNull();
        if (resolved) {
            auto type = registry.AcquireType(access, node);
            resolved = !type || type.Value().Id() == row.type;
        }

        if (!resolved && vanished.Take(row.key.entity, row.type)) {
            ++out.vanished;
            continue;
        }

        // 등록되지 않은 형의 행은 그 노드를 건너뛰었다(LP9 — 건너뛰기가 이미 읽기 전용을 고른다).
        // 건너뛴 노드가 없는데 형이 없으면 노드와 맞지 않는 행이다(대조 실패 — 저장이 조용히 지우지
        // 않게).
        auto known = registry.Types().Acquire(row.type);
        if (!known && known.Error() == ErrorCode::NotFound && skippedNodes == 0) {
            if (auto noted = fail(index, "the row type is not registered and no object was skipped",
                                  ErrorCode::NotFound);
                !noted) {
                return noted;
            }

            continue;
        }

        if (!known && known.Error() == ErrorCode::NotFound) {
            Log::Info(LogLevelComponentRows,
                      "Level {Level} component data row {Index} (entity {Entity}, path '{Path}') "
                      "belongs to unregistered type {Type}; its object was skipped, so the row is "
                      "kept unread",
                      asset.value, index, row.key.entity, row.key.subPath.View(), row.type);
            ++out.skipped;
            continue;
        }

        if (node.IsNull()) {
            actorOnly.entity = row.key.entity;
            const bool actorMissing =
                FindLevelEntityNode(registry, access, table.View(), actorOnly).IsNull();
            if (actorMissing && skippedNodes != 0) {
                Log::Info(LogLevelComponentRows,
                          "Level {Level} component data row {Index} (entity {Entity}, path "
                          "'{Path}') has no actor; the actor may be one of the skipped objects, "
                          "so the row is kept unread",
                          asset.value, index, row.key.entity, row.key.subPath.View());
                ++out.skipped;
                continue;
            }

            if (auto noted =
                    fail(index, "no object is at this entity and path", ErrorCode::NotFound);
                !noted) {
                return noted;
            }

            continue;
        }

        (void)matched.TryPushBack(node);
        auto lease = registry.AcquireType(access, node);
        if (!lease) {
            if (auto noted = fail(index, "the object type could not be read", lease.Error());
                !noted) {
                return noted;
            }

            continue;
        }

        if (lease.Value().Id() != row.type) {
            if (auto noted = fail(index, "the object is of a different type than the row",
                                  ErrorCode::TypeMismatch);
                !noted) {
                return noted;
            }

            continue;
        }

        if (row.readError != ErrorCode::None) {
            if (auto noted = fail(index, "the row data could not be read", row.readError); !noted) {
                return noted;
            }

            continue;
        }

#if ROCKS_WITH_EDITOR_DATA
        const Result<void> read = ReadNodeNativeEditData(
            registry, access, node, NativeEditDataPurpose::LevelSave, row.bytes.View());
#else
        const Result<void> read = Result<void>::Failure(ErrorCode::NotFound);
#endif
        if (!read) {
            const StringView reason = read.Error() == ErrorCode::NotFound
                                          ? StringView("the object type reads no native edit data")
                                          : StringView("the object type rejected the data");
            if (auto noted = fail(index, reason, read.Error()); !noted) {
                return noted;
            }
        }
    }

    if (out.vanished != 0) {
        Log::Warning(LogLevelComponentRows,
                     "Level {Level} dropped {Count} component data row(s) of components that their "
                     "classes no longer declare; saving the level removes them",
                     asset.value, out.vanished);
    }

    // 행이 없는 hook 노드는 형의 생성 상태로 둔다(hook을 새로 더한 형의 옛 레벨 — Info).
    algo::Sort(matched.View(), &ObjectHandleLess);
    Array<ObjectHandle> objects(allocator);
    for (const LevelEntityActor& actor : table) {
        if (auto collected = CollectActorObjects(registry, access, actor.actor, objects);
            !collected) {
            return collected;
        }

        for (const ObjectHandle object : objects) {
            auto hooked = HasNativeEditData(registry, access, object);
            if (!hooked || !hooked.Value()) {
                continue;
            }

            const usize at = algo::LowerBound(matched.View(), object, &ObjectHandleLess);
            if (at >= matched.Size() || matched[at] != object) {
                ++out.missing;
            }
        }
    }

    if (out.missing != 0) {
        Log::Info(LogLevelComponentRows,
                  "Level {Level} has {Count} object(s) with native edit data but no saved row; "
                  "they keep their constructed state",
                  asset.value, out.missing);
    }

    return Result<void>::Success();
}

} // namespace rocks::level_detail

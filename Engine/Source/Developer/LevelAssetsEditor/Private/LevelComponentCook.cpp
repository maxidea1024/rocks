#include "LevelComponentCook.h"

#include <ContentHashing/ContentHasher.h>
#include <Core/Algorithms.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <LevelAssets/LevelBody.h>
#include <LevelAssets/LevelComponentTable.h>
#include <LevelAssets/LevelEntityLookup.h>
#include <LevelAssetsEditor/LevelCook.h>
#include <Object/CookedLevelData.h>
#include <Object/ObjectRegistry.h>
#include <Object/TypeLease.h>
#include <Object/TypeRegistry.h>
#include <WorldBody/WorldBody.h>

// 레벨 쿠킹의 componentData 행 쿠킹이다(Docs/Design/LevelPackage/07-ComponentData.ko.md 7.4절).
namespace rocks {

const LevelComponentCookRow* LevelComponentCookInput::Find(const Guid& entity,
                                                           StringView subPath) const noexcept {
    usize low = 0;
    usize high = rows.Size();
    while (low < high) {
        const usize middle = low + (high - low) / 2;
        const int order =
            CompareLevelComponentKey(rows[middle].entity, rows[middle].subPath, entity, subPath);
        if (order == 0) {
            return &rows[middle];
        }

        if (order < 0) {
            low = middle + 1;
        } else {
            high = middle;
        }
    }

    return nullptr;
}

namespace level_detail {

namespace {

constexpr LogCategory LogLevelComponentCook{"LevelAssets"};

// 형 base 사슬을 따라 올라가는 최대 단계다(등록이 순환을 막는다 — 넘으면 깨진 레코드다).
constexpr usize MaxCookerTypeDepth = 256;

AssetId CookedLevelId(const CookContext& context) noexcept {
    return context.entry != nullptr ? context.entry->id : AssetId{};
}

// 실패 진단을 두고 그 오류를 돌려준다(할당 실패는 진단 코드 없음). detail은 행 색인이거나
// LevelComponentDataNoRow다.
Result<void> FailComponentRow(CookContext& context, AssetDiagnosticCode code, ErrorCode error,
                              uint64 detail) noexcept {
    if (context.failure != nullptr) {
        *context.failure = AssetDiagnostic{};
        context.failure->code = error == ErrorCode::OutOfMemory ? AssetDiagnosticCode::None : code;
        context.failure->error = error;
        context.failure->asset = CookedLevelId(context);
        context.failure->detail = detail;
    }

    return Result<void>::Failure(error);
}

void ClearFailure(CookContext& context) noexcept {
    if (context.failure != nullptr) {
        *context.failure = AssetDiagnostic{};
    }
}

StringView LeaseTypeName(const TypeLease& lease) noexcept {
    const Span<const char> name = lease.Schema().name;
    return StringView(name.Data(), name.Size());
}

// type부터 base 사슬로 올라가며 처음 걸린 쿠커를 찾는다(없으면 null). cookerType에 쿠커가 걸린 형을
// 둔다. 오류: 형 조회 오류(사슬 중간 형이 등록되지 않음 등), 사슬이 MaxCookerTypeDepth를 넘음
// CorruptData(깨진 레코드).
Result<const LevelComponentDataCooker*>
FindComponentCooker(TypeRegistry& types, Span<const LevelComponentDataCookerRow> cookers,
                    TypeId type, TypeId& cookerType) noexcept {
    TypeId current = type;
    for (usize depth = 0; depth < MaxCookerTypeDepth; ++depth) {
        if (current == TypeId{}) {
            return Result<const LevelComponentDataCooker*>::Success(nullptr);
        }

        for (const LevelComponentDataCookerRow& row : cookers) {
            if (row.type == current) {
                cookerType = current;
                return Result<const LevelComponentDataCooker*>::Success(row.cooker);
            }
        }

        auto lease = types.Acquire(current);
        if (!lease) {
            return Result<const LevelComponentDataCooker*>::Failure(lease.Error());
        }

        current = lease.Value().Schema().baseType;
    }

    return Result<const LevelComponentDataCooker*>::Failure(ErrorCode::CorruptData);
}

bool ContainsType(Span<const TypeId> types, TypeId type) noexcept {
    for (const TypeId& known : types) {
        if (known == type) {
            return true;
        }
    }

    return false;
}

// 쿠커가 실패한 뒤 진단을 맞춘다: 쿠커가 둔 진단(code나 error)은 쓰고 error를 돌려준 오류로,
// 없으면 처리기 진단(code None)이다. 어느 쪽이든 asset = 레벨, detail = 행 색인이다.
Result<void> CookerFailed(CookContext& context, ErrorCode error, usize index) noexcept {
    if (context.failure != nullptr && (context.failure->code != AssetDiagnosticCode::None ||
                                       context.failure->error != ErrorCode::None)) {
        context.failure->error = error;
        context.failure->asset = CookedLevelId(context);
        context.failure->detail = index;
        return Result<void>::Failure(error);
    }

    return FailComponentRow(context, AssetDiagnosticCode::None, error, index);
}

// 행 하나를 쿠킹해 state.cooked 끝에 둔다(쿠커가 빈 byte를 내면 두지 않는다).
Result<void> CookComponentRow(LevelComponentCookState& state, ObjectRegistry& registry,
                              const ObjectAccessContext& access, ObjectHandle node, usize index,
                              TypeId nodeType, StringView typeName,
                              const LevelComponentDataCooker& cooker, TypeId cookerType) noexcept {
    CookContext& context = *state.context;
    Allocator& allocator = *context.allocator;
    const LevelComponentCookRow& row = state.rows[index];
    LevelComponentCookInput input;
    input.row = &row;
    input.rowIndex = index;
    input.cookerType = cookerType;
    input.registry = &registry;
    input.access = access;
    input.node = node;
    input.rows = state.rows.View();
    LevelComponentCooked cooked(allocator);
    // 쿠커가 진단을 두었는지 실패 뒤에 보므로 비운다(이 행 앞에는 실패가 없었다).
    ClearFailure(context);
    auto done = cooker.CookComponent(context, input, cooked.bytes);
    if (!done) {
        Log::Error(LogLevelComponentCook,
                   "Level {Level} component data of {Type} at entity {High}:{Low} path '{Path}' "
                   "(row {Row}) could not be cooked: {Error}",
                   CookedLevelId(context).value, typeName, row.entity.high, row.entity.low,
                   row.subPath, index, ErrorCodeName(done.Error()));
        return CookerFailed(context, done.Error(), index);
    }

    // 성공한 쿠커가 쓴 진단은 버린다(뒤 실패에 섞이지 않게).
    ClearFailure(context);
    if (cooked.bytes.IsEmpty()) {
        return Result<void>::Success();
    }

    if (cooked.bytes.Size() > MaxLevelBodyBytes) {
        Log::Error(LogLevelComponentCook,
                   "Level {Level} component data of {Type} at entity {High}:{Low} path '{Path}' "
                   "(row {Row}) cooked to {Bytes} bytes, more than the limit {Limit}",
                   CookedLevelId(context).value, typeName, row.entity.high, row.entity.low,
                   row.subPath, index, cooked.bytes.Size(), MaxLevelBodyBytes);
        return FailComponentRow(context, AssetDiagnosticCode::None, ErrorCode::CapacityExceeded,
                                index);
    }

    cooked.rowIndex = index;
    cooked.row.entity = row.entity;
    cooked.row.type = nodeType;
    cooked.row.hash = ContentHasher::Hash(cooked.bytes.View());
    if (auto assigned = cooked.row.subPath.TryAssign(row.subPath); !assigned) {
        return FailComponentRow(context, AssetDiagnosticCode::None, assigned.Error(), index);
    }

    if (auto pushed = state.cooked.TryPushBack(Move(cooked)); !pushed) {
        return FailComponentRow(context, AssetDiagnosticCode::None, pushed.Error(), index);
    }

    return Result<void>::Success();
}

} // namespace

void NoteUncookedLevelComponentTypes(CookContext& context,
                                     Span<const LevelComponentData> table) noexcept {
    for (usize index = 0; index < table.Size(); ++index) {
        bool seen = false;
        for (usize before = 0; before < index && !seen; ++before) {
            seen = table[before].type == table[index].type;
        }

        if (!seen) {
            Log::Info(LogLevelComponentCook,
                      "Level {Level} component data of type {Type} has no cooker; it is not cooked",
                      CookedLevelId(context).value, table[index].type);
        }
    }
}

Result<void> ReadLevelComponentCookRows(LevelComponentCookState& state,
                                        Span<const LevelComponentData> table) noexcept {
    CookContext& context = *state.context;
    if (auto checked = CheckLevelComponentDataTable(table, CookedLevelId(context)); !checked) {
        return FailComponentRow(context, AssetDiagnosticCode::CorruptPackage, checked.Error(),
                                LevelComponentDataNoRow);
    }

    if (auto read = ReadLevelComponentRows(*context.bulkSource, table, state.pending); !read) {
        return FailComponentRow(context, AssetDiagnosticCode::None, read.Error(),
                                LevelComponentDataNoRow);
    }

    if (auto reserved = state.rows.TryReserve(state.pending.Size()); !reserved) {
        return FailComponentRow(context, AssetDiagnosticCode::None, reserved.Error(),
                                LevelComponentDataNoRow);
    }

    if (auto reserved = state.nodes.TryReserve(state.pending.Size()); !reserved) {
        return FailComponentRow(context, AssetDiagnosticCode::None, reserved.Error(),
                                LevelComponentDataNoRow);
    }

    for (usize index = 0; index < state.pending.Size(); ++index) {
        const LevelComponentPending& pending = state.pending[index];
        if (pending.readError != ErrorCode::None) {
            Log::Error(LogLevelComponentCook,
                       "Level {Level} component data at entity {High}:{Low} path '{Path}' (row "
                       "{Row}) could not be read for cooking: {Error}",
                       CookedLevelId(context).value, pending.key.entity.high,
                       pending.key.entity.low, pending.key.subPath.View(), index,
                       ErrorCodeName(pending.readError));
            return FailComponentRow(context, AssetDiagnosticCode::CorruptPackage, pending.readError,
                                    index);
        }

        LevelComponentCookRow row;
        row.entity = pending.key.entity;
        row.subPath = pending.key.subPath.View();
        row.type = pending.type;
        row.bytes = pending.bytes.View();
        row.hash = table[index].hash;
        (void)state.rows.TryPushBack(row);
    }

    return Result<void>::Success();
}

Result<void> LocateLevelComponentRows(ObjectRegistry& registry, const ObjectAccessContext& access,
                                      ObjectHandle level, void* user) noexcept {
    LevelComponentCookState& state = *static_cast<LevelComponentCookState*>(user);
    CookContext& context = *state.context;
    state.nodes.Clear();
    if (state.rows.IsEmpty()) {
        return Result<void>::Success();
    }

    Array<LevelEntityActor> table(*context.allocator);
    if (auto built = BuildLevelEntityTable(registry, access, level, table); !built) {
        if (built.Error() != ErrorCode::OutOfMemory) {
            Log::Error(LogLevelComponentCook,
                       "Level {Level} actors could not be listed to find the objects of its "
                       "component data: {Error}",
                       CookedLevelId(context).value, ErrorCodeName(built.Error()));
        }

        return FailComponentRow(context, AssetDiagnosticCode::None, built.Error(),
                                LevelComponentDataNoRow);
    }

    for (usize index = 0; index < state.pending.Size(); ++index) {
        const LevelComponentPending& pending = state.pending[index];
        const ObjectHandle node = FindLevelEntityNode(registry, access, table.View(), pending.key);
        // 고아 행이다(entity가 레벨에 없음·경로가 풀리지 않음 — 에디터 열기는 읽기 전용으로
        // 막는다).
        if (node.IsNull()) {
            Log::Error(LogLevelComponentCook,
                       "Level {Level} component data at entity {High}:{Low} path '{Path}' (row "
                       "{Row}) has no object in the level; remove the row with level-data-drop "
                       "--mismatched",
                       CookedLevelId(context).value, pending.key.entity.high,
                       pending.key.entity.low, pending.key.subPath.View(), index);
            return FailComponentRow(context, AssetDiagnosticCode::CorruptPackage,
                                    ErrorCode::CorruptData, index);
        }

        (void)state.nodes.TryPushBack(node);
    }

    return Result<void>::Success();
}

Result<void> CookLevelComponentRows(ObjectRegistry& registry, const ObjectAccessContext& access,
                                    ObjectHandle, Span<const ObjectHandle> nodes,
                                    void* user) noexcept {
    LevelComponentCookState& state = *static_cast<LevelComponentCookState*>(user);
    CookContext& context = *state.context;
    if (state.rows.IsEmpty()) {
        return Result<void>::Success();
    }

    Allocator& allocator = *context.allocator;
    Array<ObjectHandle> carried(allocator);
    Array<TypeId> uncooked(allocator);
    if (auto copied = carried.TryAppend(nodes); !copied) {
        return FailComponentRow(context, AssetDiagnosticCode::None, copied.Error(),
                                LevelComponentDataNoRow);
    }

    algo::Sort(carried.View(), &ObjectHandleLess);
    TypeRegistry& types = registry.Types();
    uint64 dropped = 0;
    for (usize index = 0; index < state.rows.Size(); ++index) {
        const LevelComponentCookRow& row = state.rows[index];
        const ObjectHandle node = state.nodes[index];
        const usize at = algo::LowerBound(carried.View(), node, &ObjectHandleLess);
        // Strip이 뺀 EditorOnly 클래스 객체와 EditorOnly 필드로만 닿아 실리지 않은 객체의 행이다
        // (형이 달라도 버린다).
        if (at >= carried.Size() || carried[at] != node) {
            ++dropped;
            continue;
        }

        auto lease = registry.AcquireType(access, node);
        if (!lease) {
            Log::Error(LogLevelComponentCook,
                       "Level {Level} component data at entity {High}:{Low} path '{Path}' (row "
                       "{Row}) could not look up the type of its object: {Error}",
                       CookedLevelId(context).value, row.entity.high, row.entity.low, row.subPath,
                       index, ErrorCodeName(lease.Error()));
            return FailComponentRow(context, AssetDiagnosticCode::None, lease.Error(), index);
        }

        const TypeId nodeType = lease.Value().Schema().id;
        const StringView typeName = LeaseTypeName(lease.Value());
        if (nodeType != row.type) {
            Log::Error(LogLevelComponentCook,
                       "Level {Level} component data at entity {High}:{Low} path '{Path}' (row "
                       "{Row}) was saved for type {Saved} but the object is {Type}; remove the row "
                       "with level-data-drop --mismatched",
                       CookedLevelId(context).value, row.entity.high, row.entity.low, row.subPath,
                       index, row.type, typeName);
            return FailComponentRow(context, AssetDiagnosticCode::CorruptPackage,
                                    ErrorCode::CorruptData, index);
        }

        TypeId cookerType{};
        auto cooker = FindComponentCooker(types, state.cookers, nodeType, cookerType);
        if (!cooker) {
            Log::Error(LogLevelComponentCook,
                       "Level {Level} component data of {Type} (row {Row}) could not find its "
                       "cooker along the base types: {Error}",
                       CookedLevelId(context).value, typeName, index,
                       ErrorCodeName(cooker.Error()));
            return FailComponentRow(context, AssetDiagnosticCode::None, cooker.Error(), index);
        }

        if (cooker.Value() == nullptr) {
            if (!ContainsType(uncooked.View(), nodeType)) {
                if (auto pushed = uncooked.TryPushBack(nodeType); !pushed) {
                    return FailComponentRow(context, AssetDiagnosticCode::None, pushed.Error(),
                                            index);
                }
            }

            continue;
        }

        // 쿠킹 행을 읽을 곳이 없으면 로드가 늘 실패한다(7.4절 순서 3).
        auto hooked = TypeHasCookedLevelData(types, nodeType);
        if (!hooked) {
            Log::Error(LogLevelComponentCook,
                       "Level {Level} component data of {Type} (row {Row}) could not check the "
                       "cooked data hook: {Error}",
                       CookedLevelId(context).value, typeName, index,
                       ErrorCodeName(hooked.Error()));
            return FailComponentRow(context, AssetDiagnosticCode::None, hooked.Error(), index);
        }

        if (!hooked.Value()) {
            Log::Error(LogLevelComponentCook,
                       "Level {Level} component data of {Type} (row {Row}) has a cooker but the "
                       "type has no ReadCookedLevelData hook; a cooked game could never read it",
                       CookedLevelId(context).value, typeName, index);
            return FailComponentRow(context, AssetDiagnosticCode::None, ErrorCode::Unsupported,
                                    index);
        }

        if (auto done = CookComponentRow(state, registry, access, node, index, nodeType, typeName,
                                         *cooker.Value(), cookerType);
            !done) {
            return done;
        }
    }

    for (const TypeId& type : uncooked) {
        Log::Info(LogLevelComponentCook,
                  "Level {Level} component data of type {Type} has no cooker; it is not cooked",
                  CookedLevelId(context).value, type);
    }

    if (dropped != 0) {
        Log::Info(LogLevelComponentCook,
                  "Level {Level} component data rows of {Count} objects that are not in the "
                  "cooked body are not cooked",
                  CookedLevelId(context).value, dropped);
    }

    return Result<void>::Success();
}

Result<void> PlaceLevelComponentRows(LevelComponentCookState& state, bool packBulk,
                                     CookChainedBulkSource& bulk,
                                     Array<LevelComponentData>& out) noexcept {
    CookContext& context = *state.context;
    out.Clear();
    if (auto reserved = out.TryReserve(state.cooked.Size()); !reserved) {
        return FailComponentRow(context, AssetDiagnosticCode::None, reserved.Error(),
                                LevelComponentDataNoRow);
    }

    for (LevelComponentCooked& cooked : state.cooked) {
        Span<const uint8> stored = cooked.bytes.View();
        ErrorCode error = ErrorCode::None;
        if (packBulk) {
            if (auto compressed =
                    CompressWorldBodyBytes(cooked.bytes.View(), MaxLevelBodyBytes, cooked.packed);
                !compressed) {
                error = compressed.Error();
            } else {
                stored = cooked.packed.View();
                cooked.row.codec = WorldBodyCodec::Zstd;
                cooked.row.rawBytes = cooked.bytes.Size();
            }
        }

        if (error == ErrorCode::None) {
            auto added = bulk.Add(stored, PackageBulkPlacement::Sidecar);
            if (added) {
                cooked.row.data = added.Value();
            } else {
                error = added.Error();
            }
        }

        if (error != ErrorCode::None) {
            if (error != ErrorCode::OutOfMemory) {
                Log::Error(LogLevelComponentCook,
                           "Level {Level} cooked component data (row {Row}) could not be placed "
                           "in the cooked package: {Error}",
                           CookedLevelId(context).value, cooked.rowIndex, ErrorCodeName(error));
            }

            return FailComponentRow(context, AssetDiagnosticCode::None, error, cooked.rowIndex);
        }

        (void)out.TryPushBack(Move(cooked.row));
    }

    return Result<void>::Success();
}

} // namespace level_detail

} // namespace rocks

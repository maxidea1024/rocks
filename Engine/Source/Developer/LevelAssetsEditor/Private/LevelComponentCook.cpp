#include "LevelComponentCook.h"

#include <AssetNugget/NuggetCache.h>
#include <AssetNugget/NuggetKey.h>
#include <AssetRuntime/AssetDiagnosticCode.h>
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
#include <string.h>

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

// 행 로그의 머리 값이다(레벨·형·키·행 색인).
struct ComponentRowLabel {
    AssetId level{};
    StringView typeName{};
    const LevelComponentCookRow* row = nullptr;
    usize index = 0;
};

bool SameComponentBytes(Span<const uint8> left, Span<const uint8> right) noexcept {
    return left.Size() == right.Size() &&
           (left.IsEmpty() || memcmp(left.Data(), right.Data(), left.Size()) == 0);
}

// 행 너겟 키다(7.5절 세부 — 처리기 머리·노드 형·쿠커 형·프로필 설정·그 쿠커의 WriteLevelKey·
// 자기 에디터 byte hash·쿠커의 WriteComponentKey). 쿠커 설정·판(WriteLevelKey)과 자기 byte는
// 처리기가 넣으므로 쿠커가 빠뜨려도 낡은 byte를 다시 쓰지 않는다. 쿠커가 진단을 두었는지 실패 뒤에
// 보므로 부르기 전에 진단을 비운다. 오류: 쿠커 오류, writer 오류.
Result<ContentHash> ComponentNuggetKey(CookContext& context, NuggetCache& nuggets,
                                       const LevelComponentDataCooker& cooker,
                                       const LevelComponentCookInput& input,
                                       TypeId nodeType) noexcept {
    NuggetKeyWriter writer;
    WriteNuggetKeyHeader(writer, LevelCookProcessorId, nuggets.ProjectGeneration());
    writer.WriteGuid(nodeType);
    writer.WriteGuid(input.cookerType);
    writer.WriteDigest(context.profileSettings);
    ClearFailure(context);
    if (auto written = cooker.WriteLevelKey(writer, *context.entry, *context.index); !written) {
        return Result<ContentHash>::Failure(written.Error());
    }

    writer.WriteDigest(input.row->hash);
    if (auto written = cooker.WriteComponentKey(writer, input); !written) {
        return Result<ContentHash>::Failure(written.Error());
    }

    return writer.Finish();
}

// 너겟 캐시 실패(조회·치우기·넣기)다: required면 그 오류로 실패(진단 code None·detail 행 색인·
// Error 로그), 아니면 Warning만 남기고 계속한다.
Result<void> ComponentNuggetFailed(CookContext& context, usize index, StringView step,
                                   ErrorCode error) noexcept {
    const ErrorCode cause = error != ErrorCode::None ? error : ErrorCode::IoError;
    if (context.nuggets->IsRequired()) {
        Log::Error(LogLevelComponentCook,
                   "Level {Level} component data (row {Row}): {Step} the required nugget failed: "
                   "{Error}",
                   CookedLevelId(context).value, index, step, ErrorCodeName(cause));
        return FailComponentRow(context, AssetDiagnosticCode::None, cause, index);
    }

    Log::Warning(LogLevelComponentCook,
                 "Level {Level} component data (row {Row}): {Step} the nugget failed ({Error}); "
                 "cooking without it",
                 CookedLevelId(context).value, index, step, ErrorCodeName(cause));
    return Result<void>::Success();
}

// 행 너겟을 찾는다. 받아들인 적중이면 hit을 참으로 하고 bytes에 그 쿠킹 byte를 옮긴다. 꼴이 다른
// 적중 값(값 수가 1이 아님·id가 0이 아님·상한 초과)은 Reject하고 미적중이다(Warning).
Result<void> FindComponentNugget(CookContext& context, usize index, const ContentHash& key,
                                 Array<uint8>& bytes, bool& hit) noexcept {
    NuggetCache& nuggets = *context.nuggets;
    NuggetCacheGetResult got = nuggets.Get(NuggetCacheGet{LevelComponentDataNuggetBucket, key});
    if (got.failed) {
        return ComponentNuggetFailed(context, index, "reading", got.error);
    }

    if (got.status != NuggetStatus::Hit) {
        return Result<void>::Success();
    }

    if (got.values.Size() == 1 && got.values[0].id == 0 &&
        got.values[0].bytes.Size() <= MaxLevelBodyBytes) {
        bytes = Move(got.values[0].bytes);
        hit = true;
        return Result<void>::Success();
    }

    Log::Warning(LogLevelComponentCook,
                 "Level {Level} component data (row {Row}): the nugget value does not have the "
                 "expected shape; cooking again",
                 CookedLevelId(context).value, index);
    auto rejected = nuggets.Reject(LevelComponentDataNuggetBucket, key, got.digest);
    if (!rejected) {
        return ComponentNuggetFailed(context, index, "rejecting", rejected.Error());
    }

    return Result<void>::Success();
}

// 쿠커를 불러 out에 쿠킹 byte를 둔다. 오류: 쿠커 오류(쿠커 진단 유지 — Error 로그).
Result<void> RunComponentCooker(CookContext& context, const ComponentRowLabel& label,
                                const LevelComponentDataCooker& cooker,
                                const LevelComponentCookInput& input, Array<uint8>& out) noexcept {
    // 쿠커가 진단을 두었는지 실패 뒤에 보므로 비운다(이 행 앞에는 실패가 없었다).
    ClearFailure(context);
    auto done = cooker.CookComponent(context, input, out);
    if (!done) {
        Log::Error(LogLevelComponentCook,
                   "Level {Level} component data of {Type} at entity {High}:{Low} path '{Path}' "
                   "(row {Row}) could not be cooked: {Error}",
                   label.level.value, label.typeName, label.row->entity.high, label.row->entity.low,
                   label.row->subPath, label.index, ErrorCodeName(done.Error()));
        return CookerFailed(context, done.Error(), label.index);
    }

    // 성공한 쿠커가 쓴 진단은 버린다(뒤 실패에 섞이지 않게).
    ClearFailure(context);
    return Result<void>::Success();
}

// 행 하나를 쿠킹해 state.cooked 끝에 둔다(쿠킹 byte가 비면 두지 않는다). 너겟 캐시가 있으면 행
// 너겟을 먼저 찾는다(7.5절 — 적중이면 쿠커를 부르지 않는다, verify면 다시 쿠킹해 대조한다).
Result<void> CookComponentRow(LevelComponentCookState& state, ObjectRegistry& registry,
                              const ObjectAccessContext& access, ObjectHandle node, usize position,
                              TypeId nodeType, StringView typeName,
                              const LevelComponentDataCooker& cooker, TypeId cookerType) noexcept {
    const LevelComponentRowOwner owner = state.owners[position];
    CookContext& context = *owner.context;
    const usize index = owner.rowIndex;
    Allocator& allocator = *context.allocator;
    const LevelComponentCookRow& row = state.rows[position];
    LevelComponentCookInput input;
    input.row = &row;
    input.rowIndex = index;
    input.cookerType = cookerType;
    input.registry = &registry;
    input.access = access;
    input.node = node;
    input.rows = state.rows.View();
    input.index = context.index;
    const ComponentRowLabel label{CookedLevelId(context), typeName, &row, index};
    LevelComponentCooked cooked(allocator);
    ContentHash key{};
    bool hit = false;
    if (context.nuggets != nullptr) {
        auto made = ComponentNuggetKey(context, *context.nuggets, cooker, input, nodeType);
        if (!made) {
            Log::Error(LogLevelComponentCook,
                       "Level {Level} component data of {Type} at entity {High}:{Low} path "
                       "'{Path}' (row {Row}) could not write its nugget key: {Error}",
                       label.level.value, typeName, row.entity.high, row.entity.low, row.subPath,
                       index, ErrorCodeName(made.Error()));
            return CookerFailed(context, made.Error(), index);
        }

        ClearFailure(context);
        key = made.Value();
        if (auto found = FindComponentNugget(context, index, key, cooked.bytes, hit); !found) {
            return found;
        }
    }

    if (!hit || context.verifyNuggets) {
        Array<uint8> fresh(allocator);
        if (auto done = RunComponentCooker(context, label, cooker, input, fresh); !done) {
            return done;
        }

        if (hit && !SameComponentBytes(cooked.bytes.View(), fresh.View())) {
            Log::Error(LogLevelComponentCook,
                       "Level {Level} component data of {Type} at entity {High}:{Low} path "
                       "'{Path}' (row {Row}) cooked to different bytes than its nugget",
                       label.level.value, typeName, row.entity.high, row.entity.low, row.subPath,
                       index);
            return FailComponentRow(context, AssetDiagnosticCode::NuggetMismatch,
                                    ErrorCode::InvalidArgument, index);
        }

        cooked.bytes = Move(fresh);
    }

    if (cooked.bytes.Size() > MaxLevelBodyBytes) {
        Log::Error(LogLevelComponentCook,
                   "Level {Level} component data of {Type} at entity {High}:{Low} path '{Path}' "
                   "(row {Row}) cooked to {Bytes} bytes, more than the limit {Limit}",
                   label.level.value, typeName, row.entity.high, row.entity.low, row.subPath, index,
                   cooked.bytes.Size(), MaxLevelBodyBytes);
        return FailComponentRow(context, AssetDiagnosticCode::None, ErrorCode::CapacityExceeded,
                                index);
    }

    if (!cooked.bytes.IsEmpty()) {
        if (auto reported = cooker.ReportCooked(context, input, cooked.bytes.View()); !reported) {
            Log::Error(LogLevelComponentCook,
                       "Level {Level} component data of {Type} at entity {High}:{Low} path "
                       "'{Path}' (row {Row}) could not report its cooked bytes: {Error}",
                       label.level.value, typeName, row.entity.high, row.entity.low, row.subPath,
                       index, ErrorCodeName(reported.Error()));
            return CookerFailed(context, reported.Error(), index);
        }

        ClearFailure(context);
    }

    // 미적중이면 쿠킹 패키지를 다 쓴 뒤 넣는다(StoreLevelComponentNuggets — byte를 옮긴다).
    const bool store = context.nuggets != nullptr && !hit;
    LevelComponentNuggetPut put{key, LevelComponentNoCooked, owner};
    if (!cooked.bytes.IsEmpty()) {
        cooked.owner = owner;
        cooked.row.entity = row.entity;
        cooked.row.type = nodeType;
        cooked.row.hash = ContentHasher::Hash(cooked.bytes.View());
        if (auto assigned = cooked.row.subPath.TryAssign(row.subPath); !assigned) {
            return FailComponentRow(context, AssetDiagnosticCode::None, assigned.Error(), index);
        }

        put.cooked = state.cooked.Size();
        if (auto pushed = state.cooked.TryPushBack(Move(cooked)); !pushed) {
            return FailComponentRow(context, AssetDiagnosticCode::None, pushed.Error(), index);
        }
    }

    if (store) {
        if (auto pushed = state.puts.TryPushBack(put); !pushed) {
            return FailComponentRow(context, AssetDiagnosticCode::None, pushed.Error(), index);
        }
    }

    return Result<void>::Success();
}

// 노드 형 하나가 편집 행 없이 쿠킹하는 쿠커에 걸리는지다.
struct SourcelessType {
    TypeId type{};
    bool cooks = false;
};

bool SourcelessTypeLess(const SourcelessType& left, const SourcelessType& right) noexcept {
    return GuidLess(left.type, right.type);
}

// type이 편집 행 없이 쿠킹하는 쿠커에 걸리는지다. 찾은 답은 known(형 순)에 둔다.
Result<bool> CooksWithoutRow(LevelComponentCookState& state, TypeRegistry& types, TypeId type,
                             Array<SourcelessType>& known) noexcept {
    const usize at = algo::LowerBound(known.View(), SourcelessType{type}, &SourcelessTypeLess);
    if (at < known.Size() && known[at].type == type) {
        return Result<bool>::Success(known[at].cooks);
    }

    TypeId cookerType{};
    auto cooker = FindComponentCooker(types, state.cookers, type, cookerType);
    if (!cooker) {
        return Result<bool>::Failure(cooker.Error());
    }

    const bool cooks = cooker.Value() != nullptr && cooker.Value()->CooksWithoutEditData();
    if (auto inserted = known.TryInsert(SourcelessType{type, cooks}, at); !inserted) {
        return Result<bool>::Failure(inserted.Error());
    }

    return Result<bool>::Success(cooks);
}

// carried(handle 순) 가운데 편집 행 없이 쿠킹하는 노드마다 빈 행을 state에 더한다(7.4절). 그런
// 쿠커가 없으면 노드를 훑지 않는다. 오류: 형·키 조회 오류, 할당 실패(진단은 부른 쪽이 둔다).
Result<void> AddSourcelessRows(LevelComponentCookState& state, ObjectRegistry& registry,
                               const ObjectAccessContext& access,
                               Span<const ObjectHandle> carried) noexcept {
    bool any = false;
    for (const LevelComponentDataCookerRow& row : state.cookers) {
        any = any || row.cooker->CooksWithoutEditData();
    }

    if (!any) {
        return Result<void>::Success();
    }

    Allocator& allocator = *state.context->allocator;
    Array<ObjectHandle> withRows(allocator);
    if (auto copied = withRows.TryAppend(state.nodes.View()); !copied) {
        return copied;
    }

    algo::Sort(withRows.View(), &ObjectHandleLess);
    Array<SourcelessType> known(allocator);
    Array<ObjectHandle> nodes(allocator);
    Array<TypeId> nodeTypes(allocator);
    for (const ObjectHandle node : carried) {
        auto lease = registry.AcquireType(access, node);
        if (!lease) {
            return Result<void>::Failure(lease.Error());
        }

        const TypeId type = lease.Value().Schema().id;
        auto cooks = CooksWithoutRow(state, registry.Types(), type, known);
        if (!cooks) {
            return Result<void>::Failure(cooks.Error());
        }

        if (!cooks.Value()) {
            continue;
        }

        const usize at = algo::LowerBound(withRows.View(), node, &ObjectHandleLess);
        if (at < withRows.Size() && withRows[at] == node) {
            continue;
        }

        auto key = MakeLevelEntityRef(allocator, registry, access, node);
        if (!key) {
            return Result<void>::Failure(key.Error());
        }

        if (!state.sourceless.TryPushBack(Move(key.Value())) || !nodes.TryPushBack(node) ||
            !nodeTypes.TryPushBack(type)) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }
    }

    // 행이 경로를 빌리므로 키 배열을 다 채운 뒤에 더한다.
    const usize count = state.rows.Size() + nodes.Size();
    if (!state.rows.TryReserve(count) || !state.nodes.TryReserve(count) ||
        !state.owners.TryReserve(count)) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    for (usize index = 0; index < nodes.Size(); ++index) {
        LevelComponentCookRow row;
        row.entity = state.sourceless[index].entity;
        row.subPath = state.sourceless[index].subPath.View();
        row.type = nodeTypes[index];
        (void)state.rows.TryPushBack(row);
        (void)state.nodes.TryPushBack(nodes[index]);
        (void)state.owners.TryPushBack(
            LevelComponentRowOwner{state.context, LevelComponentDataNoRow});
    }

    return nodes.IsEmpty() ? Result<void>::Success() : SortLevelComponentRows(state);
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

    if (auto reserved = state.owners.TryReserve(state.pending.Size()); !reserved) {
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
            if (state.skipsBadRows && pending.readError != ErrorCode::OutOfMemory) {
                continue;
            }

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
        (void)state.owners.TryPushBack(LevelComponentRowOwner{&context, index});
    }

    return Result<void>::Success();
}

Result<void> LocateLevelComponentRows(ObjectRegistry& registry, const ObjectAccessContext& access,
                                      ObjectHandle level, const WorldBodyStage& stage,
                                      void* user) noexcept {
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

    LevelVanishedRows vanished(*context.allocator);
    if (auto collected = vanished.Collect(stage, registry, access); !collected) {
        return FailComponentRow(context, AssetDiagnosticCode::None, collected.Error(),
                                LevelComponentDataNoRow);
    }

    uint32 dropped = 0;
    for (usize position = 0; position < state.rows.Size();) {
        const usize index = state.owners[position].rowIndex;
        const LevelComponentPending& pending = state.pending[index];
        const ObjectHandle node = FindLevelEntityNode(registry, access, table.View(), pending.key);
        bool resolved = !node.IsNull();
        if (resolved) {
            auto type = registry.AcquireType(access, node);
            resolved = !type || type.Value().Id() == pending.type;
        }

        if (!resolved && vanished.Take(pending.key.entity, pending.type)) {
            (void)state.rows.TryRemoveAt(position);
            (void)state.owners.TryRemoveAt(position);
            ++dropped;
            continue;
        }

        // 고아 행이다(entity가 레벨에 없음·경로가 풀리지 않음 — 에디터 열기는 읽기 전용으로
        // 막는다).
        if (node.IsNull()) {
            Log::Error(LogLevelComponentCook,
                       "Level {Level} component data at entity {High}:{Low} path '{Path}' (row "
                       "{Row}) has no object in the level; remove the row with level-data-drop "
                       "--mismatched",
                       CookedLevelId(context).value, pending.key.entity.high,
                       pending.key.entity.low, pending.key.subPath.View(), index);
            if (!state.skipsBadRows) {
                return FailComponentRow(context, AssetDiagnosticCode::CorruptPackage,
                                        ErrorCode::CorruptData, index);
            }

            (void)state.rows.TryRemoveAt(position);
            (void)state.owners.TryRemoveAt(position);
            continue;
        }

        (void)state.nodes.TryPushBack(node);
        ++position;
    }

    if (dropped != 0) {
        Log::Warning(LogLevelComponentCook,
                     "Level {Level} is cooked without {Count} component data row(s) of components "
                     "that their classes no longer declare; save the level to remove them",
                     CookedLevelId(context).value, dropped);
    }

    return Result<void>::Success();
}

Result<void> SortLevelComponentRows(LevelComponentCookState& state) noexcept {
    struct Entry {
        LevelComponentCookRow row;
        ObjectHandle node;
        LevelComponentRowOwner owner;
    };

    Array<Entry> entries(state.rows.GetAllocator());
    if (auto reserved = entries.TryReserve(state.rows.Size()); !reserved) {
        return reserved;
    }

    for (usize index = 0; index < state.rows.Size(); ++index) {
        (void)entries.TryPushBack(
            Entry{state.rows[index], state.nodes[index], state.owners[index]});
    }

    algo::Sort(entries.View(), [](const Entry& left, const Entry& right) noexcept {
        return CompareLevelComponentKey(left.row.entity, left.row.subPath, right.row.entity,
                                        right.row.subPath) < 0;
    });
    for (usize index = 0; index < entries.Size(); ++index) {
        state.rows[index] = entries[index].row;
        state.nodes[index] = entries[index].node;
        state.owners[index] = entries[index].owner;
    }

    return Result<void>::Success();
}

Result<void> CookLevelComponentRows(ObjectRegistry& registry, const ObjectAccessContext& access,
                                    ObjectHandle, Span<const ObjectHandle> nodes,
                                    void* user) noexcept {
    LevelComponentCookState& state = *static_cast<LevelComponentCookState*>(user);
    CookContext& context = *state.context;
    Allocator& allocator = *context.allocator;
    Array<ObjectHandle> carried(allocator);
    Array<TypeId> uncooked(allocator);
    if (auto copied = carried.TryAppend(nodes); !copied) {
        return FailComponentRow(context, AssetDiagnosticCode::None, copied.Error(),
                                LevelComponentDataNoRow);
    }

    algo::Sort(carried.View(), &ObjectHandleLess);
    if (auto added = AddSourcelessRows(state, registry, access, carried.View()); !added) {
        if (added.Error() != ErrorCode::OutOfMemory) {
            Log::Error(LogLevelComponentCook,
                       "Level {Level} objects that are cooked without edit data could not be "
                       "listed: {Error}",
                       CookedLevelId(context).value, ErrorCodeName(added.Error()));
        }

        return FailComponentRow(context, AssetDiagnosticCode::None, added.Error(),
                                LevelComponentDataNoRow);
    }

    TypeRegistry& types = registry.Types();
    uint64 dropped = 0;
    for (usize position = 0; position < state.rows.Size(); ++position) {
        CookContext& owner = *state.owners[position].context;
        const usize index = state.owners[position].rowIndex;
        const LevelComponentCookRow& row = state.rows[position];
        const ObjectHandle node = state.nodes[position];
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
                       CookedLevelId(owner).value, row.entity.high, row.entity.low, row.subPath,
                       index, ErrorCodeName(lease.Error()));
            return FailComponentRow(owner, AssetDiagnosticCode::None, lease.Error(), index);
        }

        const TypeId nodeType = lease.Value().Schema().id;
        const StringView typeName = LeaseTypeName(lease.Value());
        if (nodeType != row.type) {
            Log::Error(LogLevelComponentCook,
                       "Level {Level} component data at entity {High}:{Low} path '{Path}' (row "
                       "{Row}) was saved for type {Saved} but the object is {Type}; remove the row "
                       "with level-data-drop --mismatched",
                       CookedLevelId(owner).value, row.entity.high, row.entity.low, row.subPath,
                       index, row.type, typeName);
            return FailComponentRow(owner, AssetDiagnosticCode::CorruptPackage,
                                    ErrorCode::CorruptData, index);
        }

        TypeId cookerType{};
        auto cooker = FindComponentCooker(types, state.cookers, nodeType, cookerType);
        if (!cooker) {
            Log::Error(LogLevelComponentCook,
                       "Level {Level} component data of {Type} (row {Row}) could not find its "
                       "cooker along the base types: {Error}",
                       CookedLevelId(owner).value, typeName, index, ErrorCodeName(cooker.Error()));
            return FailComponentRow(owner, AssetDiagnosticCode::None, cooker.Error(), index);
        }

        if (cooker.Value() == nullptr) {
            if (!ContainsType(uncooked.View(), nodeType)) {
                if (auto pushed = uncooked.TryPushBack(nodeType); !pushed) {
                    return FailComponentRow(owner, AssetDiagnosticCode::None, pushed.Error(),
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
                       CookedLevelId(owner).value, typeName, index, ErrorCodeName(hooked.Error()));
            return FailComponentRow(owner, AssetDiagnosticCode::None, hooked.Error(), index);
        }

        if (!hooked.Value()) {
            Log::Error(LogLevelComponentCook,
                       "Level {Level} component data of {Type} (row {Row}) has a cooker but the "
                       "type has no ReadCookedLevelData hook; a cooked game could never read it",
                       CookedLevelId(owner).value, typeName, index);
            return FailComponentRow(owner, AssetDiagnosticCode::None, ErrorCode::Unsupported,
                                    index);
        }

        if (auto done = CookComponentRow(state, registry, access, node, position, nodeType,
                                         typeName, *cooker.Value(), cookerType);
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
                           CookedLevelId(*cooked.owner.context).value, cooked.owner.rowIndex,
                           ErrorCodeName(error));
            }

            return FailComponentRow(*cooked.owner.context, AssetDiagnosticCode::None, error,
                                    cooked.owner.rowIndex);
        }

        (void)out.TryPushBack(Move(cooked.row));
    }

    return Result<void>::Success();
}

Result<void> StoreLevelComponentNuggets(LevelComponentCookState& state) noexcept {
    CookContext& context = *state.context;
    if (context.nuggets == nullptr) {
        return Result<void>::Success();
    }

    Allocator& allocator = *context.allocator;
    for (const LevelComponentNuggetPut& pending : state.puts) {
        CookContext& owner = *pending.owner.context;
        NuggetValue value(allocator);
        if (pending.cooked != LevelComponentNoCooked) {
            value.bytes = Move(state.cooked[pending.cooked].bytes);
        }

        NuggetCachePut put;
        put.bucket = LevelComponentDataNuggetBucket;
        put.key = pending.key;
        put.values = Span<NuggetValue>(&value, 1);
        const NuggetCachePutResult stored = context.nuggets->Put(put);
        if (stored.status == NuggetStatus::Conflict) {
            // 같은 키에 다른 값 — 쿠커 결정성 결함이거나 키에 빠진 입력이다.
            if (context.verifyNuggets) {
                Log::Error(LogLevelComponentCook,
                           "Level {Level} component data (row {Row}): the nugget conflicts with a "
                           "different value under the same key",
                           CookedLevelId(owner).value, pending.owner.rowIndex);
                return FailComponentRow(owner, AssetDiagnosticCode::NuggetMismatch,
                                        ErrorCode::InvalidArgument, pending.owner.rowIndex);
            }

            Log::Warning(LogLevelComponentCook,
                         "Level {Level} component data (row {Row}): the nugget conflicts with a "
                         "different value under the same key; the cooker is not deterministic or "
                         "its key misses an input",
                         CookedLevelId(owner).value, pending.owner.rowIndex);
            continue;
        }

        if (stored.failed) {
            if (auto failed =
                    ComponentNuggetFailed(owner, pending.owner.rowIndex, "storing", stored.error);
                !failed) {
                return failed;
            }
        }
    }

    state.puts.Clear();
    return Result<void>::Success();
}

} // namespace level_detail

} // namespace rocks

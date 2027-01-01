#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Meta/PropertyPathSchema.h>
#include <Object/FieldValueWire.h>
#include <Object/TypeRegistry.h>
#include <Serialization/Record.h>
#include <World/Actor.generated.h>
#include <World/SceneComponent.generated.h>

#include "PrefabOverrideMigrate.h"

// override 집합 마이그레이션이다(Docs/Design/Prefab/28-Pf7gOverrideMigration.ko.md 16.36.2절
// PF7g1). 한 주소의 값 항목과 key probe를 (타입, 저장 버전) 부분 Record 하나로 묶어 타입 migrate에
// 넘기고, 결과를 지금 스키마로 걸어 새 값 항목으로 푼다.
namespace rocks::prefab_override_apply {

namespace {

constexpr LogCategory LogPrefabMigrate{"Prefab"};
// 주소가 올릴 타입에 속하지 않는다는 표지다(MigrateRow 번호 자리).
constexpr uint32 MigrateNoRow = NumericLimits<uint32>::Max();
// 부분 Record 쓰기·결과 읽기의 필드 수 상한이다(크기는 마지막 형식 검증이 한도로 본다).
constexpr uint32 MigrateMaxFields = NumericLimits<uint32>::Max();

// typeVersions 행 하나의 마이그레이션 상태다.
enum class MigrateRowState : uint8 {
    // 올리지 않는다(같은 버전·높은 버전·migrate 없음·등록 안 됨).
    Keep,
    // 올릴 타입이다(낮은 버전이고 migrate가 있다).
    Pending,
    // 그 타입의 주소를 모두 올렸다.
    Done,
    // 한 주소라도 올리지 못했다(그 타입 전체를 그대로 둔다 — M5).
    Failed
};

struct MigrateRow {
    TypeLease lease;
    bool registered = false;
    MigrateRowState state = MigrateRowState::Keep;
};

// 부분 Record 한 층의 스키마다(최상위는 객체 타입 lease, 그 아래는 비Atomic struct view).
struct MigrateLevel {
    const TypeLease* lease = nullptr;
    StructView view{};

    const TypeSchema& Schema() const noexcept {
        return lease != nullptr ? lease->Schema() : view.Schema();
    }

    usize FieldIndex(const Guid& id) const noexcept {
        return lease != nullptr ? lease->FieldIndex(id) : view.FieldIndex(id);
    }

    StructView FieldStruct(usize index) const noexcept {
        return lease != nullptr ? lease->FieldStruct(index) : view.FieldStruct(index);
    }
};

// 부분 Record에 넣을 단위 하나다(값 항목 또는 key probe).
struct MigrateItem {
    Span<const Guid> path;
    uint32 wireType = 0;
    Span<const uint8> payload;
    // key probe면 probes 안 번호 + 1이다(값 항목은 0 — payload는 쓸 때 probe byte로 푼다).
    uint32 probe = 0;
};

// 같은 (주소, 경로)의 key 항목들을 Set·Map wire 하나로 묶은 것이다(M3).
struct MigrateProbe {
    explicit MigrateProbe(Allocator& allocator) noexcept : bytes(allocator) {
    }

    Span<const Guid> path;
    uint32 wireType = 0;
    Array<uint8> bytes;
    // 결과에서 같은 경로를 찾았는지다(M4).
    bool seen = false;
};

// 결과 걷기 문맥이다.
struct MigrateWalk {
    Allocator& scratch;
    Allocator& setAllocator;
    const Guid& type;
    uint32 address = 0;
    bool cooked = false;
    // 부분 Record에 넣은 단위다(입력에서 이미 고아였던 경로를 가린다).
    Span<const MigrateItem> items;
    Span<MigrateProbe> probes;
    Array<PrefabValueOverride>& out;
    Guid path[MaxPropertyPathSteps];
};

// 결과 필드 field를 경로 path의 새 값 항목으로 붙인다.
Result<void> MigratePushValue(MigrateWalk& walk, Span<const Guid> path,
                              const FieldView& field) noexcept {
    PrefabValueOverride value(walk.setAllocator);
    value.address = walk.address;
    value.wireType = field.wireType;
    if (!value.path.TryAppend(path) || !value.payload.TryAppend(field.payload) ||
        !walk.out.TryPushBack(Move(value))) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    return Result<void>::Success();
}

// 크기 한도 없는 Record 한도다(한도는 마지막 형식 검증이 본다).
RecordLimits MigrateRecordLimits() noexcept {
    RecordLimits limits;
    limits.archive.maxTotalBytes = NumericLimits<usize>::Max();
    limits.archive.maxValueBytes = NumericLimits<usize>::Max();
    limits.archive.maxOperations = NumericLimits<uint64>::Max();
    limits.archive.maxWork = NumericLimits<uint64>::Max();
    limits.maxFields = MigrateMaxFields;
    return limits;
}

// 경로 사전 순 비교다(집합 정렬 규칙 — Guid는 GuidLess, 접두가 앞).
bool MigratePathLess(Span<const Guid> left, Span<const Guid> right) noexcept {
    const usize shared = left.Size() < right.Size() ? left.Size() : right.Size();
    for (usize step = 0; step < shared; ++step) {
        if (!(left[step] == right[step])) {
            return GuidLess(left[step], right[step]);
        }
    }

    return left.Size() < right.Size();
}

bool MigratePathEqual(Span<const Guid> left, Span<const Guid> right) noexcept {
    if (left.Size() != right.Size()) {
        return false;
    }

    for (usize step = 0; step < left.Size(); ++step) {
        if (!(left[step] == right[step])) {
            return false;
        }
    }

    return true;
}

// fields에서 이름이 name인 필드 ID다(없으면 빈 Guid).
Guid MigrateFieldIdByName(Span<const FieldSchema> fields, StringView name) noexcept {
    for (const FieldSchema& field : fields) {
        if (StringView(field.name.Data(), field.name.Size()) == name) {
            return field.id;
        }
    }

    return Guid{};
}

// migrate 결과의 최상위 필드 id가 spawn이 정하는 단위일 수 있는가(적용 SpawnOwnedUnit과 같은 표 —
// Actor entityGuid는 늘, SceneComponent attachParent는 최상위 root면 spawn이 정한다). 입력에
// 같은 경로로 넣은 attachParent는 root가 아닌 노드의 값이라 통과다.
bool MigrateSpawnOwnedField(const MigrateWalk& walk, const Guid& id) noexcept {
    if (id == MigrateFieldIdByName(GeneratedType<Actor>::Schema().fields, "entityGuid")) {
        return true;
    }

    if (!(id ==
          MigrateFieldIdByName(GeneratedType<SceneComponent>::Schema().fields, "attachParent"))) {
        return false;
    }

    const Span<const Guid> path(&id, 1);
    for (const MigrateItem& item : walk.items) {
        if (item.probe == 0 && MigratePathEqual(item.path, path)) {
            return false;
        }
    }

    return true;
}

bool MigrateBytesEqual(Span<const uint8> left, Span<const uint8> right) noexcept {
    if (left.Size() != right.Size()) {
        return false;
    }

    for (usize index = 0; index < left.Size(); ++index) {
        if (left[index] != right[index]) {
            return false;
        }
    }

    return true;
}

// 비Atomic 단일 struct 필드(부분 Record가 멤버로 내려가는 단계)인지다(MakeUnitRecord와 같은 규칙).
bool MigrateSplitStruct(const FieldSchema& field, const StructView& nested) noexcept {
    return field.value.kind == ValueKind::Struct && !nested.IsEmpty() && !nested.IsAtomic();
}

// typeVersions(TypeId 정렬)에서 type 행 번호다(없으면 MigrateNoRow).
uint32 MigrateFindRow(Span<const PrefabTypeVersion> versions, const Guid& type) noexcept {
    usize low = 0;
    usize high = versions.Size();
    while (low < high) {
        const usize middle = low + (high - low) / 2;
        if (GuidLess(versions[middle].type, type)) {
            low = middle + 1;
        } else {
            high = middle;
        }
    }

    return low < versions.Size() && versions[low].type == type ? static_cast<uint32>(low)
                                                               : MigrateNoRow;
}

// path에 EditorOnly 단계가 있는지다(M2b). 에디터 데이터를 뺀 빌드는 스키마에 없는 EditorOnly 필드
// ID, cooked면 EditorOnly 플래그 필드도 본다. 지금 스키마에 없는 그 밖의 단계는 거짓이다(옛 버전
// 필드 — migrate가 옮긴다).
bool MigrateEditorOnlyStep(const TypeLease& lease, Span<const Guid> path, bool cooked) noexcept {
    MigrateLevel level{&lease, {}};
    for (usize step = 0; step < path.Size(); ++step) {
        const usize index = level.FieldIndex(path[step]);
        if (index == TypeLease::NoField) {
            return IsEditorOnlyFieldId(level.Schema(), path[step]);
        }

        const FieldSchema& field = level.Schema().fields[index];
        if (cooked && (field.flags & static_cast<uint32>(FieldFlags::EditorOnly)) != 0) {
            return true;
        }

        const StructView nested = level.FieldStruct(index);
        if (!MigrateSplitStruct(field, nested)) {
            return false;
        }

        level = MigrateLevel{nullptr, nested};
    }

    return false;
}

// path의 중간 단계가 모두 지금 스키마의 비Atomic 단일 struct 필드인지다(부분 Record로 묶을 수
// 있다). 아니면 그 항목은 지금 원형에 없는 경로라(적용이 고아로 본다) 올리지 않고 그대로 둔다.
bool MigratePackable(const TypeLease& lease, Span<const Guid> path) noexcept {
    MigrateLevel level{&lease, {}};
    for (usize step = 0; step + 1 < path.Size(); ++step) {
        const usize index = level.FieldIndex(path[step]);
        if (index == TypeLease::NoField) {
            return false;
        }

        const StructView nested = level.FieldStruct(index);
        if (!MigrateSplitStruct(level.Schema().fields[index], nested)) {
            return false;
        }

        level = MigrateLevel{nullptr, nested};
    }

    return true;
}

// lease 타입에서 path가 가리키는 지금 스키마 필드다(중간은 비Atomic struct — 없으면 null).
const FieldSchema* MigrateResolveField(const TypeLease& lease, Span<const Guid> path) noexcept {
    MigrateLevel level{&lease, {}};
    for (usize step = 0; step < path.Size(); ++step) {
        const usize index = level.FieldIndex(path[step]);
        if (index == TypeLease::NoField) {
            return nullptr;
        }

        const FieldSchema& field = level.Schema().fields[index];
        if (step + 1 == path.Size()) {
            return &field;
        }

        const StructView nested = level.FieldStruct(index);
        if (!MigrateSplitStruct(field, nested)) {
            return nullptr;
        }

        level = MigrateLevel{nullptr, nested};
    }

    return nullptr;
}

// 같은 (주소, 경로)의 key 항목 [first, last)를 Set·Map wire 하나로 묶는다(M3). 거짓이면 묶을 수
// 없다(로그를 남겼다 — 그 타입을 올리지 않는다).
Result<bool> MigrateMakeProbe(const TypeLease& lease, const PrefabOverrideSet& set, usize first,
                              usize last, MigrateProbe& probe) noexcept {
    const Span<const Guid> path = set.keys[first].path.View();
    probe.path = path;
    uint32 live = 0;
    uint32 keyKind = 0;
    uint32 valueWire = 0;
    bool mapEntries = false;
    bool mixed = false;
    for (usize index = first; index < last; ++index) {
        const PrefabKeyOverride& key = set.keys[index];
        if (key.removed) {
            continue;
        }

        const bool map = key.valueWireType != 0;
        if (live == 0) {
            keyKind = key.keyKind;
            valueWire = key.valueWireType;
            mapEntries = map;
        } else if (key.keyKind != keyKind || map != mapEntries || key.valueWireType != valueWire) {
            mixed = true;
        }

        ++live;
    }

    auto refuse = [&](const char* why) noexcept {
        Log::Warning(LogPrefabMigrate,
                     "Prefab override key entries of type {Type} at address {Address} cannot be "
                     "migrated: {Why}; the type's entries need review",
                     lease.Schema().id, set.keys[first].address, StringView(why));
        return Result<bool>::Success(false);
    };

    if (mixed) {
        return refuse("entries on one field differ in key kind or value wire type");
    }

    uint32 keyTag = 0;
    if (live != 0) {
        auto tag = detail::FieldWireType(static_cast<ValueKind>(keyKind),
                                         static_cast<uint32>(WireType::U32));
        if (!tag) {
            return refuse("the key kind has no wire type");
        }

        keyTag = tag.Value();
    } else {
        // 지운 항목만 있는 경로는 빈 컨테이너다(태그는 지금 스키마 필드에서 정한다).
        const FieldSchema* field = MigrateResolveField(lease, path);
        if (field == nullptr || !IsPrefabKeyField(*field)) {
            return refuse("a removed-only key field is not a keyed field of the current schema");
        }

        mapEntries = field->value.kind == ValueKind::Map;
        auto tag = detail::FieldWireType(mapEntries ? field->key.kind : field->element.kind,
                                         static_cast<uint32>(WireType::U32));
        if (!tag) {
            return refuse("the key kind has no wire type");
        }

        keyTag = tag.Value();
        if (mapEntries) {
            auto value =
                detail::FieldWireType(field->element.kind, static_cast<uint32>(WireType::U32));
            if (!value) {
                return refuse("the map value kind has no wire type");
            }

            valueWire = value.Value();
        }
    }

    // key byte는 PathKey 정규형이라 Set 원소·Map 키 wire payload 그대로다(Object/PathKey.h).
    ArchiveWriter writer(probe.bytes.GetAllocator(), MigrateRecordLimits().archive);
    auto wrote = writer.WriteU32(keyTag);
    if (wrote && mapEntries) {
        wrote = writer.WriteU32(valueWire);
    }

    if (wrote) {
        wrote = writer.WriteU32(live);
    }

    for (usize index = first; wrote && index < last; ++index) {
        const PrefabKeyOverride& key = set.keys[index];
        if (key.removed) {
            continue;
        }

        wrote = writer.WriteRaw(key.key.View());
        if (wrote && mapEntries) {
            wrote = writer.WriteRaw(key.value.View());
        }
    }

    if (!wrote) {
        return Result<bool>::Failure(wrote.Error());
    }

    probe.wireType = static_cast<uint32>(mapEntries ? WireType::Map : WireType::Set);
    probe.bytes = writer.TakeBytes();
    return Result<bool>::Success(true);
}

// items(경로 순)를 record의 필드로 쓴다(M3 — 같은 첫 단계는 중첩 Record 하나로 묶는다). 거짓이면
// 지금 스키마로 묶을 수 없다(로그를 남겼다).
Result<bool> MigrateWriteLevel(ArchiveWriter& out, RecordWriter& record, const MigrateLevel& level,
                               Span<const MigrateItem> items, usize depth,
                               Span<const MigrateProbe> probes, const Guid& type,
                               uint32 address) noexcept {
    auto refuse = [&](const char* why) noexcept {
        Log::Warning(LogPrefabMigrate,
                     "Prefab override entries of type {Type} at address {Address} cannot be packed "
                     "into a partial record: {Why}; the type's entries need review",
                     type, address, StringView(why));
        return Result<bool>::Success(false);
    };

    usize begin = 0;
    while (begin < items.Size()) {
        const Guid id = items[begin].path[depth];
        usize end = begin + 1;
        while (end < items.Size() && items[end].path[depth] == id) {
            ++end;
        }

        if (auto opened = record.BeginField(id); !opened) {
            return Result<bool>::Failure(opened.Error());
        }

        const MigrateItem& first = items[begin];
        if (end - begin == 1 && first.path.Size() == depth + 1) {
            const Span<const uint8> payload =
                first.probe != 0 ? probes[first.probe - 1].bytes.View() : first.payload;
            if (auto wrote = out.WriteRaw(payload); !wrote) {
                return Result<bool>::Failure(wrote.Error());
            }

            if (auto ended = record.EndField(first.wireType); !ended) {
                return Result<bool>::Failure(ended.Error());
            }

            begin = end;
            continue;
        }

        for (usize index = begin; index < end; ++index) {
            if (items[index].path.Size() == depth + 1) {
                return refuse("one entry path is a prefix of another");
            }
        }

        const usize index = level.FieldIndex(id);
        if (index == TypeLease::NoField) {
            return refuse("an intermediate step is not a field of the current schema");
        }

        const StructView nested = level.FieldStruct(index);
        if (!MigrateSplitStruct(level.Schema().fields[index], nested)) {
            return refuse("an intermediate step is not a non-atomic struct field");
        }

        auto inner = RecordWriter::Begin(out, nested.Schema().id, nested.Schema().version,
                                         MigrateRecordLimits());
        if (!inner) {
            return Result<bool>::Failure(inner.Error());
        }

        auto wrote =
            MigrateWriteLevel(out, inner.Value(), MigrateLevel{nullptr, nested},
                              items.Slice(begin, end - begin), depth + 1, probes, type, address);
        if (!wrote || !wrote.Value()) {
            return wrote;
        }

        if (auto ended = inner.Value().End(); !ended) {
            return Result<bool>::Failure(ended.Error());
        }

        if (auto ended = record.EndField(WireType::Record); !ended) {
            return Result<bool>::Failure(ended.Error());
        }

        begin = end;
    }

    return Result<bool>::Success(true);
}

// 읽기 오류를 결과로 바꾼다(할당 실패만 오류, 그 밖은 로그를 남기고 거짓).
Result<bool> MigrateReadFailure(const MigrateWalk& walk, ErrorCode error,
                                const char* what) noexcept {
    if (error == ErrorCode::OutOfMemory) {
        return Result<bool>::Failure(error);
    }

    Log::Error(LogPrefabMigrate,
               "Migrate of type {Type} for prefab override address {Address} returned an invalid "
               "record ({What}: {Error}); the type's entries need review",
               walk.type, walk.address, StringView(what), StringView(ErrorCodeName(error)));
    return Result<bool>::Success(false);
}

// migrate 결과 Record 한 층을 걷어 끝 필드를 새 값 항목으로 푼다(M4). 거짓이면 그 타입을 올리지
// 않는다(로그를 남겼다).
Result<bool> MigrateWalkRecord(MigrateWalk& walk, RecordReader& reader, const MigrateLevel& level,
                               usize depth, uint32 flags) noexcept {
    const TypeSchema& schema = level.Schema();
    for (;;) {
        auto next = reader.Next();
        if (!next) {
            if (next.Error() == ErrorCode::NotFound) {
                break;
            }

            return MigrateReadFailure(walk, next.Error(), "field");
        }

        const FieldView field = next.Value();
        const usize index = level.FieldIndex(field.id);
        if (index == TypeLease::NoField) {
            // 에디터 데이터를 뺀 빌드의 EditorOnly 필드는 이 빌드가 쓰지 않는다(M2b).
            if (IsEditorOnlyFieldId(schema, field.id)) {
                continue;
            }

            // 입력에 같은 경로로 있던 항목(이미 고아 — migrate가 모르는 옛 필드를 그대로 옮겼다)은
            // 값 항목으로 남긴다. 적용이 지금처럼 고아로 진단한다(M4).
            // 옛 key probe도 같은 byte로 그대로 왔으면 key 항목을 고아로 남긴다.
            walk.path[depth] = field.id;
            const Span<const Guid> orphan(walk.path, depth + 1);
            bool passed = false;
            for (const MigrateItem& item : walk.items) {
                passed = passed || (item.probe == 0 && MigratePathEqual(item.path, orphan));
            }

            bool probed = false;
            for (MigrateProbe& probe : walk.probes) {
                if (MigratePathEqual(probe.path, orphan) && field.wireType == probe.wireType &&
                    MigrateBytesEqual(field.payload, probe.bytes.View())) {
                    probe.seen = true;
                    probed = true;
                }
            }

            if (probed) {
                continue;
            }

            if (passed) {
                if (auto pushed = MigratePushValue(walk, orphan, field); !pushed) {
                    return Result<bool>::Failure(pushed.Error());
                }

                continue;
            }

            Log::Error(LogPrefabMigrate,
                       "Migrate of type {Type} for prefab override address {Address} wrote field "
                       "{Field}, which the current schema does not have; the type's entries need "
                       "review",
                       walk.type, walk.address, field.id);
            return Result<bool>::Success(false);
        }

        const FieldSchema& member = schema.fields[index];
        if (walk.cooked && (member.flags & static_cast<uint32>(FieldFlags::EditorOnly)) != 0) {
            continue;
        }

        const uint32 pathFlags = flags | member.flags;
        if (IsEventField(member) || (pathFlags & static_cast<uint32>(FieldFlags::Transient)) != 0 ||
            (pathFlags & PrefabSpawnSkippedFlags) != 0 ||
            (depth == 0 && field.id == schema.subobjectListField) ||
            (depth == 0 && MigrateSpawnOwnedField(walk, field.id))) {
            Log::Error(LogPrefabMigrate,
                       "Migrate of type {Type} for prefab override address {Address} wrote field "
                       "{Field}, which is not an override unit; the type's entries need review",
                       walk.type, walk.address, field.id);
            return Result<bool>::Success(false);
        }

        walk.path[depth] = field.id;
        const Span<const Guid> path(walk.path, depth + 1);
        const StructView nested = level.FieldStruct(index);
        if (MigrateSplitStruct(member, nested)) {
            if (field.wireType != static_cast<uint32>(WireType::Record) ||
                depth + 1 >= MaxPropertyPathSteps) {
                return MigrateReadFailure(walk, ErrorCode::TypeMismatch, "struct member");
            }

            const uint32 version = nested.Schema().version;
            auto inner = reader.OpenRecordField(walk.scratch, field, nested.Schema().id, version,
                                                version, MigrateMaxFields);
            if (!inner) {
                return MigrateReadFailure(walk, inner.Error(), "struct member");
            }

            auto walked = MigrateWalkRecord(walk, inner.Value(), MigrateLevel{nullptr, nested},
                                            depth + 1, pathFlags);
            if (!walked || !walked.Value()) {
                return walked;
            }

            continue;
        }

        // key probe 경로는 넣은 byte 그대로여야 한다(M4 — 바뀌면 key 항목과 버전이 어긋난다).
        MigrateProbe* probe = nullptr;
        for (MigrateProbe& candidate : walk.probes) {
            if (MigratePathEqual(candidate.path, path)) {
                probe = &candidate;
            }
        }

        if (probe != nullptr || IsPrefabKeyField(member)) {
            const bool same = probe != nullptr && field.wireType == probe->wireType &&
                              MigrateBytesEqual(field.payload, probe->bytes.View());
            if (!same) {
                Log::Warning(LogPrefabMigrate,
                             "Migrate of type {Type} for prefab override address {Address} "
                             "changed keyed field {Field}; the type's entries need review",
                             walk.type, walk.address, field.id);
                return Result<bool>::Success(false);
            }

            probe->seen = true;
            continue;
        }

        if (auto pushed = MigratePushValue(walk, path, field); !pushed) {
            return Result<bool>::Failure(pushed.Error());
        }
    }

    return Result<bool>::Success(true);
}

// 주소 address의 값 항목 [valueFirst, valueLast)와 key 항목 [keyFirst, keyLast)를 올려 out에
// 붙인다(M3·M4 — EditorOnly 경로·지금 스키마로 묶을 수 없는 경로의 값 항목은 그대로 붙이고 그
// key 항목은 probe에 넣지 않는다). 거짓이면 그 타입을 올리지 않는다.
Result<bool> MigrateAddress(Allocator& scratch, const TypeLease& lease, uint32 from,
                            const PrefabOverrideSet& set, uint32 address, usize valueFirst,
                            usize valueLast, usize keyFirst, usize keyLast, bool cooked,
                            Array<PrefabValueOverride>& out) noexcept {
    Allocator& setAllocator = out.GetAllocator();
    Array<MigrateItem> items(scratch);
    Array<MigrateProbe> probes(scratch);
    if (!items.TryReserve(valueLast - valueFirst + keyLast - keyFirst) ||
        !probes.TryReserve(keyLast - keyFirst)) {
        return Result<bool>::Failure(ErrorCode::OutOfMemory);
    }

    for (usize index = valueFirst; index < valueLast; ++index) {
        const PrefabValueOverride& value = set.values[index];
        if (MigrateEditorOnlyStep(lease, value.path.View(), cooked) ||
            !MigratePackable(lease, value.path.View())) {
            PrefabValueOverride kept(setAllocator);
            kept.address = value.address;
            kept.wireType = value.wireType;
            if (!kept.path.TryAppend(value.path.View()) ||
                !kept.payload.TryAppend(value.payload.View()) || !out.TryPushBack(Move(kept))) {
                return Result<bool>::Failure(ErrorCode::OutOfMemory);
            }

            continue;
        }

        (void)items.TryPushBack(
            MigrateItem{value.path.View(), value.wireType, value.payload.View(), 0});
    }

    usize group = keyFirst;
    while (group < keyLast) {
        usize end = group + 1;
        while (end < keyLast &&
               MigratePathEqual(set.keys[end].path.View(), set.keys[group].path.View())) {
            ++end;
        }

        const Span<const Guid> keyPath = set.keys[group].path.View();
        if (!MigrateEditorOnlyStep(lease, keyPath, cooked) && MigratePackable(lease, keyPath)) {
            MigrateProbe probe(scratch);
            auto made = MigrateMakeProbe(lease, set, group, end, probe);
            if (!made || !made.Value()) {
                return made;
            }

            (void)items.TryPushBack(MigrateItem{
                probe.path, probe.wireType, {}, static_cast<uint32>(probes.Size() + 1)});
            (void)probes.TryPushBack(Move(probe));
        }

        group = end;
    }

    if (items.IsEmpty()) {
        return Result<bool>::Success(true);
    }

    items.Sort([](const MigrateItem& left, const MigrateItem& right) noexcept {
        return MigratePathLess(left.path, right.path);
    });

    // (타입, 저장 버전) 부분 Record를 쓴다.
    const Guid& type = lease.Schema().id;
    ArchiveWriter writer(scratch, MigrateRecordLimits().archive);
    auto record = RecordWriter::Begin(writer, type, from, MigrateRecordLimits());
    if (!record) {
        return Result<bool>::Failure(record.Error());
    }

    auto wrote = MigrateWriteLevel(writer, record.Value(), MigrateLevel{&lease, {}}, items.View(),
                                   0, probes.View(), type, address);
    if (!wrote || !wrote.Value()) {
        return wrote;
    }

    if (auto ended = record.Value().End(); !ended) {
        return Result<bool>::Failure(ended.Error());
    }

    const Array<uint8> input = writer.TakeBytes();
    const uint32 to = lease.Schema().version;
    auto migrated = lease.Ops().migrate(scratch, type, from, to, input.View());
    if (!migrated) {
        if (migrated.Error() == ErrorCode::OutOfMemory) {
            return Result<bool>::Failure(migrated.Error());
        }

        Log::Error(LogPrefabMigrate,
                   "Migrate of type {Type} from version {From} failed for prefab override address "
                   "{Address} ({Error}); the type's entries need review",
                   type, from, address, StringView(ErrorCodeName(migrated.Error())));
        return Result<bool>::Success(false);
    }

    MigrateWalk walk{scratch,      setAllocator,  type, address, cooked,
                     items.View(), probes.View(), out,  {}};
    auto reader =
        RecordReader::Open(scratch, migrated.Value().View(), type, to, to, MigrateRecordLimits());
    if (!reader) {
        return MigrateReadFailure(walk, reader.Error(), "envelope");
    }

    auto walked = MigrateWalkRecord(walk, reader.Value(), MigrateLevel{&lease, {}}, 0, 0);
    if (!walked || !walked.Value()) {
        return walked;
    }

    for (const MigrateProbe& probe : probes) {
        if (!probe.seen) {
            Log::Warning(LogPrefabMigrate,
                         "Migrate of type {Type} for prefab override address {Address} dropped a "
                         "keyed field the overrides hold; the type's entries need review",
                         type, address);
            return Result<bool>::Success(false);
        }
    }

    return Result<bool>::Success(true);
}

// 추가 노드 Record 하나를 올린다(M6). 올리지 못하면 로그를 남기고 빈 배열이다.
Result<Array<uint8>> MigrateAddedRecord(Allocator& scratch, Allocator& setAllocator,
                                        const TypeLease& lease, const PrefabAddedNode& node,
                                        uint32 index) noexcept {
    using Out = Result<Array<uint8>>;
    const Guid& type = lease.Schema().id;
    const uint32 to = lease.Schema().version;
    auto migrated =
        lease.Ops().migrate(setAllocator, type, node.schemaVersion, to, node.record.View());
    if (!migrated) {
        if (migrated.Error() == ErrorCode::OutOfMemory) {
            return Out::Failure(migrated.Error());
        }

        Log::Error(LogPrefabMigrate,
                   "Migrate of type {Type} from version {From} failed for prefab override added "
                   "node {Index} ({Error}); the node needs review",
                   type, node.schemaVersion, index, StringView(ErrorCodeName(migrated.Error())));
        return Out::Success(Array<uint8>(setAllocator));
    }

    auto reader =
        RecordReader::Open(scratch, migrated.Value().View(), type, to, to, MigrateRecordLimits());
    if (!reader) {
        if (reader.Error() == ErrorCode::OutOfMemory) {
            return Out::Failure(reader.Error());
        }

        Log::Error(LogPrefabMigrate,
                   "Migrate of type {Type} returned an invalid record for prefab override added "
                   "node {Index} ({Error}); the node needs review",
                   type, index, StringView(ErrorCodeName(reader.Error())));
        return Out::Success(Array<uint8>(setAllocator));
    }

    // 필드 TLV를 끝까지 걷는다 — 깨진 결과를 넘기면 적용이 spawn 전체를 CorruptData로 막는다(올리기
    // 전에는 그 노드만 검토였다).
    for (;;) {
        auto next = reader.Value().Next();
        if (next) {
            continue;
        }

        if (next.Error() == ErrorCode::NotFound) {
            break;
        }

        if (next.Error() == ErrorCode::OutOfMemory) {
            return Out::Failure(next.Error());
        }

        Log::Error(LogPrefabMigrate,
                   "Migrate of type {Type} returned a record with a broken field for prefab "
                   "override added node {Index} ({Error}); the node needs review",
                   type, index, StringView(ErrorCodeName(next.Error())));
        return Out::Success(Array<uint8>(setAllocator));
    }

    return Out::Success(Move(migrated.Value()));
}

// 계획 plan에 맞춰 옛 스키마 버전의 항목을 올린다(MigrateOverrideSet의 앞 단계 — 계약이 같다).
Result<bool> MigrateOverrideSchema(Allocator& allocator, TypeRegistry& types,
                                   Span<const OverridePlanLayer> layers, const OverridePlan& plan,
                                   bool cooked, PrefabOverrideSet& out) noexcept {
    const PrefabOverrideSet& set = *plan.set;
    Allocator& setAllocator = out.addresses.GetAllocator();

    // 1. 행 상태(M2): 낮은 버전이고 migrate가 있는 등록 타입만 올린다.
    Array<MigrateRow> rows(allocator);
    if (!rows.TryReserve(set.typeVersions.Size())) {
        return Result<bool>::Failure(ErrorCode::OutOfMemory);
    }

    bool pending = false;
    for (const PrefabTypeVersion& version : set.typeVersions) {
        MigrateRow row;
        auto acquired = types.Acquire(version.type);
        if (!acquired && acquired.Error() != ErrorCode::NotFound) {
            return Result<bool>::Failure(acquired.Error());
        }

        if (acquired) {
            row.registered = true;
            row.lease = Move(acquired.Value());
            if (version.version < row.lease.Schema().version) {
                if (row.lease.Ops().migrate != nullptr) {
                    row.state = MigrateRowState::Pending;
                    pending = true;
                } else {
                    Log::Warning(LogPrefabMigrate,
                                 "Prefab override entries of type {Type} were saved at schema "
                                 "version {From} but the type declares no Migrate; they need "
                                 "review",
                                 version.type, version.version);
                }
            }
        }

        (void)rows.TryPushBack(Move(row));
    }

    // 2. 추가 노드(M6): 낮은 버전 Record를 노드마다 올린다.
    Array<Array<uint8>> records(allocator);
    if (!records.TryReserve(set.added.Size())) {
        return Result<bool>::Failure(ErrorCode::OutOfMemory);
    }

    bool added = false;
    for (uint32 index = 0; index < set.added.Size(); ++index) {
        (void)records.TryPushBack(Array<uint8>(setAllocator));
        const PrefabAddedNode& node = set.added[index];
        const AddedNodePlan& nodePlan = plan.added[index];
        // header 형이 표 형과 다른 Record(16.40.5절 개정 174)는 표 형의 migrate로 올리지 않는다.
        if (!nodePlan.known || nodePlan.stripped || nodePlan.retyped || node.record.IsEmpty() ||
            node.schemaVersion >= nodePlan.lease.Schema().version) {
            continue;
        }

        if (nodePlan.lease.Ops().migrate == nullptr) {
            Log::Warning(LogPrefabMigrate,
                         "Prefab override added node {Index} of type {Type} was saved at schema "
                         "version {From} but the type declares no Migrate; it needs review",
                         index, nodePlan.lease.Schema().id, node.schemaVersion);
            continue;
        }

        auto migrated = MigrateAddedRecord(allocator, setAllocator, nodePlan.lease, node, index);
        if (!migrated) {
            return Result<bool>::Failure(migrated.Error());
        }

        added = added || !migrated.Value().IsEmpty();
        records[index] = Move(migrated.Value());
    }

    if (!pending && !added) {
        return Result<bool>::Success(false);
    }

    // 3. 항목 범위: 주소 a의 값 항목은 [valueBegin[a], valueBegin[a + 1])다(집합은 주소 순).
    const uint32 addressCount = static_cast<uint32>(set.addresses.Size());
    Array<uint32> valueBegin(allocator);
    Array<uint32> keyBegin(allocator);
    Array<uint32> owner(allocator);
    if (!valueBegin.TryResize(addressCount + 2) || !keyBegin.TryResize(addressCount + 2) ||
        !owner.TryReserve(addressCount + 1)) {
        return Result<bool>::Failure(ErrorCode::OutOfMemory);
    }

    usize value = 0;
    usize key = 0;
    for (uint32 address = 1; address <= addressCount + 1; ++address) {
        while (value < set.values.Size() && set.values[value].address < address) {
            ++value;
        }

        while (key < set.keys.Size() && set.keys[key].address < address) {
            ++key;
        }

        valueBegin[address] = static_cast<uint32>(value);
        keyBegin[address] = static_cast<uint32>(key);
    }

    // 4. 주소 → 올릴 행(M1·M2a). 노드가 있으면 그 타입, 없으면 후보 규칙이다.
    (void)owner.TryPushBack(MigrateNoRow);
    Array<uint32> candidates(allocator);
    for (uint32 address = 1; address <= addressCount && pending; ++address) {
        (void)owner.TryPushBack(MigrateNoRow);
        const uint32 values = valueBegin[address + 1] - valueBegin[address];
        const uint32 keys = keyBegin[address + 1] - keyBegin[address];
        if (values == 0 && keys == 0) {
            continue;
        }

        TypeId type{};
        bool node = false;
        if (address <= set.archetypeNodes) {
            const uint32 effective = plan.nodes[address - 1];
            if (effective != MissingNode) {
                usize layer = 0;
                while (layer + 1 < layers.Size() && plan.layerStarts[layer + 1] <= effective) {
                    ++layer;
                }

                const PrefabArchetype& archetype = *layers[layer].archetype;
                auto resolved = ResolveArchetypeNodeTypes(
                    types, archetype, effective - plan.layerStarts[layer], archetype.NodeCount());
                if (!resolved) {
                    return Result<bool>::Failure(resolved.Error());
                }

                type = resolved.Value().type;
                node = !(type == TypeId{});
            }
        } else {
            const uint32 index = address - set.archetypeNodes - 1;
            if (plan.added[index].known) {
                type = plan.added[index].lease.Schema().id;
                node = true;
            } else if (set.added[index].kind == PrefabAddedNodeKind::Object) {
                // 모르는 타입 추가 Object는 그 타입이다(등록되지 않았으니 올리지 않는다).
                type = set.added[index].type;
                node = true;
            }
        }

        if (node) {
            // 교체가 바뀐 원형 선언 subobject 노드는 표 형에 행이 없으면 대신 행으로 올린다(Docs/
            // Design/Prefab 16.40.5절 개정 174 — 그 행 형의 migrate가 이 주소 항목을 쓴 형이다).
            uint32 row = MigrateFindRow(set.typeVersions.View(), type);
            if (row == MigrateNoRow) {
                row = plan.Retyped(address).row;
            }

            if (row != MigrateNoRow && rows[row].state == MigrateRowState::Pending) {
                owner[address] = row;
            }

            continue;
        }

        // 노드 없는 주소(M2a): 행 타입 가운데 지금 스키마에 항목 path[0]을 가진 등록 타입이 후보다.
        candidates.Clear();
        auto consider = [&](const Guid& field) noexcept {
            for (uint32 row = 0; row < rows.Size(); ++row) {
                if (!rows[row].registered ||
                    rows[row].lease.FieldIndex(field) == TypeLease::NoField) {
                    continue;
                }

                bool known = false;
                for (const uint32 candidate : candidates) {
                    known = known || candidate == row;
                }

                if (!known && !candidates.TryPushBack(row)) {
                    return false;
                }
            }

            return true;
        };

        for (uint32 index = valueBegin[address]; index < valueBegin[address + 1]; ++index) {
            if (!consider(set.values[index].path[0])) {
                return Result<bool>::Failure(ErrorCode::OutOfMemory);
            }
        }

        for (uint32 index = keyBegin[address]; index < keyBegin[address + 1]; ++index) {
            if (!consider(set.keys[index].path[0])) {
                return Result<bool>::Failure(ErrorCode::OutOfMemory);
            }
        }

        usize migrating = 0;
        for (const uint32 candidate : candidates) {
            migrating += rows[candidate].state == MigrateRowState::Pending ? 1 : 0;
        }

        if (migrating == 0) {
            continue;
        }

        if (candidates.Size() == 1) {
            owner[address] = candidates[0];
            continue;
        }

        for (const uint32 candidate : candidates) {
            if (rows[candidate].state != MigrateRowState::Pending) {
                continue;
            }

            Log::Warning(LogPrefabMigrate,
                         "Prefab override address {Address} has no node and its entries match "
                         "several types; type {Type} is not migrated and its entries need review",
                         address, set.typeVersions[candidate].type);
            rows[candidate].state = MigrateRowState::Failed;
        }
    }

    // 5. 타입마다 주소를 모두 올린다(M5 — 하나라도 실패하면 그 타입 전체를 그대로 둔다).
    Array<PrefabValueOverride> produced(setAllocator);
    Array<PrefabValueOverride> typed(setAllocator);
    bool migratedRows = false;
    for (uint32 row = 0; row < rows.Size() && pending; ++row) {
        if (rows[row].state != MigrateRowState::Pending) {
            continue;
        }

        typed.Clear();
        bool done = true;
        for (uint32 address = 1; address <= addressCount && done; ++address) {
            if (owner[address] != row) {
                continue;
            }

            auto migrated =
                MigrateAddress(allocator, rows[row].lease, set.typeVersions[row].version, set,
                               address, valueBegin[address], valueBegin[address + 1],
                               keyBegin[address], keyBegin[address + 1], cooked, typed);
            if (!migrated) {
                return Result<bool>::Failure(migrated.Error());
            }

            done = migrated.Value();
        }

        rows[row].state = done ? MigrateRowState::Done : MigrateRowState::Failed;
        if (!done) {
            continue;
        }

        migratedRows = true;
        if (!produced.TryReserve(produced.Size() + typed.Size())) {
            return Result<bool>::Failure(ErrorCode::OutOfMemory);
        }

        for (PrefabValueOverride& entry : typed) {
            (void)produced.TryPushBack(Move(entry));
        }
    }

    if (!migratedRows && !added) {
        return Result<bool>::Success(false);
    }

    // 6. 올린 집합(M7): 올린 타입 주소의 값 항목을 결과로 바꾸고 다시 정렬한다. 행은 지금 버전,
    // 올린 추가 노드는 새 Record다.
    if (auto copied = CopyPrefabOverrideSet(set, out); !copied) {
        return Result<bool>::Failure(copied.Error());
    }

    auto replaced = [&](uint32 address) noexcept {
        return owner.Size() > address && owner[address] != MigrateNoRow &&
               rows[owner[address]].state == MigrateRowState::Done;
    };

    Array<PrefabValueOverride> merged(setAllocator);
    if (!merged.TryReserve(out.values.Size() + produced.Size())) {
        ClearPrefabOverrideSet(out);
        return Result<bool>::Failure(ErrorCode::OutOfMemory);
    }

    for (PrefabValueOverride& entry : out.values) {
        if (!replaced(entry.address)) {
            (void)merged.TryPushBack(Move(entry));
        }
    }

    for (PrefabValueOverride& entry : produced) {
        (void)merged.TryPushBack(Move(entry));
    }

    out.values = Move(merged);
    SortOverrideValues(out);
    for (uint32 row = 0; row < rows.Size(); ++row) {
        if (rows[row].state == MigrateRowState::Done) {
            out.typeVersions[row].version = rows[row].lease.Schema().version;
        }
    }

    for (uint32 index = 0; index < out.added.Size(); ++index) {
        if (!records[index].IsEmpty()) {
            out.added[index].record = Move(records[index]);
            out.added[index].schemaVersion = plan.added[index].lease.Schema().version;
        }
    }

    AssetDiagnostic diagnostic;
    if (auto valid =
            ValidatePrefabOverrideSet(allocator, out, PrefabOverrideSource::Caller, &diagnostic);
        !valid) {
        ClearPrefabOverrideSet(out);
        if (valid.Error() == ErrorCode::OutOfMemory) {
            return Result<bool>::Failure(valid.Error());
        }

        Log::Error(LogPrefabMigrate,
                   "Migrated prefab overrides break the override set rules ({Error}, diagnostic "
                   "{Code}); the overrides are used as saved and need review",
                   StringView(ErrorCodeName(valid.Error())), static_cast<uint32>(diagnostic.code));
        return Result<bool>::Success(false);
    }

    return Result<bool>::Success(true);
}

} // namespace

void SortOverrideValues(PrefabOverrideSet& set) noexcept {
    set.values.Sort([](const PrefabValueOverride& left, const PrefabValueOverride& right) noexcept {
        if (left.address != right.address) {
            return left.address < right.address;
        }

        return MigratePathLess(left.path.View(), right.path.View());
    });
}

Result<bool> MigrateOverrideSet(Allocator& allocator, TypeRegistry& types,
                                Span<const OverridePlanLayer> layers, const OverridePlan& plan,
                                bool cooked, PrefabOverrideSet& out) noexcept {
    auto raised = MigrateOverrideSchema(allocator, types, layers, plan, cooked, out);
    if (!raised) {
        return raised;
    }

    PrefabOverrideSet moved(out.addresses.GetAllocator());
    auto replaced = MoveReplacedRootOverrides(allocator, types, layers,
                                              raised.Value() ? out : *plan.set, moved);
    if (!replaced) {
        return replaced;
    }

    if (replaced.Value()) {
        out = Move(moved);
    }

    return Result<bool>::Success(raised.Value() || replaced.Value());
}

} // namespace rocks::prefab_override_apply

namespace rocks {

Result<bool> MigratePrefabOverrideSet(Allocator& allocator, const PrefabArchetype& archetype,
                                      TypeRegistry& types, const PrefabOverrideSet& set,
                                      bool cooked, PrefabOverrideSet& out) noexcept {
    if (&set == &out) {
        return Result<bool>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto valid = ValidatePrefabOverrideSet(allocator, set, PrefabOverrideSource::Caller);
        !valid) {
        return Result<bool>::Failure(valid.Error());
    }

    prefab_override_apply::OverridePlan plan(allocator);
    AssetDiagnosticCode rejection = AssetDiagnosticCode::None;
    if (auto built = prefab_override_apply::BuildOverridePlan(archetype, types, set, cooked, plan,
                                                              rejection);
        !built) {
        return Result<bool>::Failure(built.Error());
    }

    const prefab_override_apply::OverridePlanLayer layer{&archetype, Guid{}};
    return prefab_override_apply::MigrateOverrideSet(
        allocator, types, Span<const prefab_override_apply::OverridePlanLayer>(&layer, 1), plan,
        cooked, out);
}

} // namespace rocks

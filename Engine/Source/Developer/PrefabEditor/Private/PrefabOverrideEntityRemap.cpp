#include "PrefabOverrideEntityRemap.h"

#include <Core/Diagnostics/Log.h>
#include <ObjectSerialization/ObjectRecord.h>
#include <Serialization/Archive.h>
#include <Serialization/Record.h>
#include <World/SoftEntityId.generated.h>

// override 집합 SoftEntityId 다시 쓰기다(Docs/Design/Prefab/20-Pf7c3Inner.ko.md 16.29.13절).
namespace rocks::prefab_editor_detail {

namespace {

constexpr LogCategory LogPrefabEntityRemap{"Prefab"};

Guid FindPrefabSoftEntityField() noexcept {
    for (const FieldSchema& field : GeneratedType<SoftEntityId>::Schema().fields) {
        if (StringView(field.name.Data(), field.name.Size()) == "entity") {
            return field.id;
        }
    }

    return Guid{};
}

// 대응표와 빈 대응(to = 빈 Guid)의 뜻이다.
struct PrefabEntityMap {
    Span<const EntityRemap> table;
    // 참이면 빈 대응이 값을 지운다(빈 Guid로 쓴다), 거짓이면 그대로 둔다.
    bool clear = false;
};

// map.table(from 정렬)에서 value의 새 값이다(없으면 그대로, 빈 대응은 map.clear에 따라 —
// RewriteRecordGuids map).
Result<Guid> MapPrefabEntity(Guid value, void* user) noexcept {
    const auto& map = *static_cast<const PrefabEntityMap*>(user);
    const Span<const EntityRemap> table = map.table;
    usize low = 0;
    usize high = table.Size();
    while (low < high) {
        const usize middle = low + (high - low) / 2;
        if (GuidLess(table[middle].from, value)) {
            low = middle + 1;
        } else {
            high = middle;
        }
    }

    if (low < table.Size() && table[low].from == value && (map.clear || table[low].to != Guid{})) {
        return Result<Guid>::Success(table[low].to);
    }

    return Result<Guid>::Success(value);
}

// 단위 끝이 SoftEntityId::entity인 wire Guid 값(16 byte)을 table로 고친다.
Result<void> RemapPrefabLeafGuid(Allocator& scratch, Array<uint8>& payload,
                                 PrefabEntityMap& map) noexcept {
    auto reader = ArchiveReader::Create(payload.View());
    if (!reader) {
        return Result<void>::Failure(reader.Error());
    }

    auto value = reader.Value().ReadGuid();
    if (!value) {
        return Result<void>::Failure(ErrorCode::CorruptData);
    }

    auto mapped = MapPrefabEntity(value.Value(), &map);
    if (!mapped) {
        return Result<void>::Failure(mapped.Error());
    }

    if (mapped.Value() == value.Value()) {
        return Result<void>::Success();
    }

    ArchiveWriter writer(scratch);
    if (auto written = writer.WriteGuid(mapped.Value()); !written) {
        return written;
    }

    const Span<const uint8> bytes = writer.View();
    if (bytes.Size() != payload.Size()) {
        return Result<void>::Failure(ErrorCode::CorruptData);
    }

    for (usize index = 0; index < bytes.Size(); ++index) {
        payload[index] = bytes[index];
    }

    return Result<void>::Success();
}

// 걷기가 만난 값을 모으고 그대로 돌려준다(CollectPrefabOverrideSetEntities — 값을 바꾸지 않는다).
Result<Guid> RecordPrefabEntity(Guid value, void* user) noexcept {
    auto& out = *static_cast<Array<Guid>*>(user);
    if (value != Guid{}) {
        if (auto pushed = out.TryPushBack(value); !pushed) {
            return Result<Guid>::Failure(pushed.Error());
        }
    }

    return Result<Guid>::Success(value);
}

// Record를 담을 수 없는 단일 값 wire인가(복사·걷기를 건너뛴다 — 모르는 tag는 걷기가 정한다).
bool PrefabWireHoldsNoRecord(uint32 wireType) noexcept {
    switch (static_cast<WireType>(wireType)) {
    case WireType::Bool:
    case WireType::U32:
    case WireType::U64:
    case WireType::I64:
    case WireType::F32:
    case WireType::F64:
    case WireType::Guid:
    case WireType::String:
    case WireType::Bytes:
    case WireType::SoftObjectReference:
    case WireType::Text:
        return true;
    default:
        return false;
    }
}

// payload를 buffer에 복사해 그 안 SoftEntityId 값을 out에 모은다(원본 byte는 바꾸지 않는다).
Result<void> RecordPrefabWireEntities(Array<uint8>& buffer, Allocator& scratch, uint32 wireType,
                                      Span<const uint8> payload, TypeId softEntity,
                                      const Guid& entityField, Array<Guid>& out) noexcept {
    if (PrefabWireHoldsNoRecord(wireType)) {
        return Result<void>::Success();
    }

    buffer.Clear();
    if (auto copied = buffer.TryAppend(payload); !copied) {
        return copied;
    }

    auto walked =
        RewriteWireValueGuids(scratch, wireType, Span<uint8>(buffer.Data(), buffer.Size()),
                              softEntity, entityField, &RecordPrefabEntity, &out);
    if (!walked) {
        return Result<void>::Failure(walked.Error());
    }

    return Result<void>::Success();
}

} // namespace

Guid PrefabSoftEntityFieldId() noexcept {
    static const Guid id = FindPrefabSoftEntityField();
    return id;
}

Result<void> RemapPrefabOverrideSetEntities(Allocator& scratch, PrefabOverrideSet& set,
                                            Span<const EntityRemap> table,
                                            bool clearEmpty) noexcept {
    PrefabEntityMap map{table, clearEmpty};
    const TypeId softEntity = GeneratedType<SoftEntityId>::Id();
    const Guid entityField = PrefabSoftEntityFieldId();
    if (entityField == Guid{}) {
        Log::Error(LogPrefabEntityRemap,
                   "SoftEntityId has no 'entity' member in its schema; prefab overrides cannot be "
                   "remapped");
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    for (PrefabValueOverride& value : set.values) {
        const bool leaf = !value.path.IsEmpty() &&
                          value.path[value.path.Size() - 1] == entityField &&
                          value.wireType == static_cast<uint32>(WireType::Guid);
        if (leaf) {
            if (auto rewritten = RemapPrefabLeafGuid(scratch, value.payload, map); !rewritten) {
                return rewritten;
            }

            continue;
        }

        auto rewritten = RewriteWireValueGuids(
            scratch, value.wireType, Span<uint8>(value.payload.Data(), value.payload.Size()),
            softEntity, entityField, &MapPrefabEntity, &map);
        if (!rewritten) {
            return Result<void>::Failure(rewritten.Error());
        }
    }

    for (PrefabKeyOverride& key : set.keys) {
        if (key.value.IsEmpty()) {
            continue;
        }

        auto rewritten = RewriteWireValueGuids(scratch, key.valueWireType,
                                               Span<uint8>(key.value.Data(), key.value.Size()),
                                               softEntity, entityField, &MapPrefabEntity, &map);
        if (!rewritten) {
            return Result<void>::Failure(rewritten.Error());
        }
    }

    for (PrefabAddedNode& added : set.added) {
        if (added.record.IsEmpty()) {
            continue;
        }

        auto rewritten =
            RewriteRecordGuids(scratch, Span<uint8>(added.record.Data(), added.record.Size()),
                               softEntity, entityField, &MapPrefabEntity, &map);
        if (!rewritten) {
            return Result<void>::Failure(rewritten.Error());
        }
    }

    return Result<void>::Success();
}

Result<void> CollectPrefabOverrideSetEntities(Allocator& scratch, const PrefabOverrideSet& set,
                                              Array<Guid>& out) noexcept {
    const TypeId softEntity = GeneratedType<SoftEntityId>::Id();
    const Guid entityField = PrefabSoftEntityFieldId();
    if (entityField == Guid{}) {
        Log::Error(LogPrefabEntityRemap,
                   "SoftEntityId has no 'entity' member in its schema; prefab override entity "
                   "values cannot be collected");
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    Array<uint8> buffer(scratch);
    for (const PrefabValueOverride& value : set.values) {
        const bool leaf = !value.path.IsEmpty() &&
                          value.path[value.path.Size() - 1] == entityField &&
                          value.wireType == static_cast<uint32>(WireType::Guid);
        if (leaf) {
            auto reader = ArchiveReader::Create(value.payload.View());
            if (!reader) {
                return Result<void>::Failure(reader.Error());
            }

            auto read = reader.Value().ReadGuid();
            if (!read) {
                return Result<void>::Failure(ErrorCode::CorruptData);
            }

            if (auto recorded = RecordPrefabEntity(read.Value(), &out); !recorded) {
                return Result<void>::Failure(recorded.Error());
            }

            continue;
        }

        if (auto walked =
                RecordPrefabWireEntities(buffer, scratch, value.wireType, value.payload.View(),
                                         softEntity, entityField, out);
            !walked) {
            return walked;
        }
    }

    for (const PrefabKeyOverride& key : set.keys) {
        if (key.value.IsEmpty()) {
            continue;
        }

        if (auto walked = RecordPrefabWireEntities(buffer, scratch, key.valueWireType,
                                                   key.value.View(), softEntity, entityField, out);
            !walked) {
            return walked;
        }
    }

    for (const PrefabAddedNode& added : set.added) {
        if (added.record.IsEmpty()) {
            continue;
        }

        buffer.Clear();
        if (auto copied = buffer.TryAppend(added.record.View()); !copied) {
            return copied;
        }

        auto walked = RewriteRecordGuids(scratch, Span<uint8>(buffer.Data(), buffer.Size()),
                                         softEntity, entityField, &RecordPrefabEntity, &out);
        if (!walked) {
            return Result<void>::Failure(walked.Error());
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::prefab_editor_detail

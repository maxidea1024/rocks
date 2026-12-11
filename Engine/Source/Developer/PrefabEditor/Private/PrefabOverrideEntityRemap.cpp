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

} // namespace rocks::prefab_editor_detail

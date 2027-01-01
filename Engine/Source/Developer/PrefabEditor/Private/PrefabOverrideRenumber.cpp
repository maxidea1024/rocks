#include "PrefabOverrideRenumber.h"

#include <Core/Diagnostics/Log.h>
#include <ObjectSerialization/ObjectRecord.h>
#include <Platform/Fatal.h>
#include <Prefab/PrefabLimits.h>
#include <Prefab/PrefabSpawn.h>
#include <Serialization/Record.h>

// override 집합 참조 번호 다시 쓰기 공용 부품이다(Docs/Design/Prefab 16.29.9·16.29.11절).
namespace rocks::prefab_editor_detail {

namespace {

constexpr LogCategory LogPrefabRenumber{"Prefab"};

constexpr uint32 RenumberRecordWire = static_cast<uint32>(WireType::Record);

// 참조 번호 다시 쓰기 콜백 문맥이다(map[wire − 1]이 새 번호 — 0은 null).
struct RenumberMap {
    Span<const uint32> map{};
};

Result<uint32> RenumberMapNumber(uint32 wire, void* user) noexcept {
    const auto& numbers = *static_cast<const RenumberMap*>(user);
    // payload 참조 번호는 집합 검증이 보지 않는다(spawn이 본다) — 범위 밖은 손상이다.
    if (wire == 0 || wire > numbers.map.Size()) {
        return Result<uint32>::Failure(ErrorCode::CorruptData);
    }

    return Result<uint32>::Success(numbers.map[wire - 1]);
}

// wire만 볼 때 바뀔 번호가 있는지 세는 문맥이다.
struct RenumberScan {
    Span<const uint32> map{};
    usize changed = 0;
};

Result<void> RenumberNoteNumber(uint32 value, void* user) noexcept {
    auto& scan = *static_cast<RenumberScan*>(user);
    // 주소 수보다 큰 값은 참조일 수 없다(spawn이 거부한다) — 정수다.
    if (value <= scan.map.Size() && scan.map[value - 1] != value) {
        ++scan.changed;
    }

    return Result<void>::Success();
}

// owner(TypeLease 또는 StructView)의 record에서 EditorOnly 필드를
// 뺀다(StripPrefabRecordEditorOnlyFields).
template <class Owner>
Result<bool> StripRecordEditorOnly(Allocator& allocator, const Owner& owner,
                                   Span<const uint8> record, Array<uint8>& out) noexcept {
    out.Clear();
    auto header = ReadRecordHeader(record);
    if (!header) {
        return Result<bool>::Failure(header.Error());
    }

    auto opened = RecordReader::Open(allocator, record, header.Value().schema,
                                     header.Value().schemaVersion, header.Value().schemaVersion);
    if (!opened) {
        return Result<bool>::Failure(opened.Error());
    }

    RecordReader& reader = opened.Value();
    RecordBuilder builder(allocator, header.Value().schema, header.Value().schemaVersion);
    const TypeSchema& schema = owner.Schema();
    bool stripped = false;
    Array<uint8> nested(allocator);
    while (true) {
        auto field = reader.Next();
        if (!field) {
            if (field.Error() == ErrorCode::NotFound) {
                break;
            }

            return Result<bool>::Failure(field.Error());
        }

        const FieldView& view = field.Value();
        const usize index = owner.FieldIndex(view.id);
        if (index == TypeLease::NoField
                ? IsEditorOnlyFieldId(schema, view.id)
                : HasFlag(schema.fields[index].flags, FieldFlags::EditorOnly)) {
            stripped = true;
            continue;
        }

        Span<const uint8> payload = view.payload;
        if (index != TypeLease::NoField && view.wireType == RenumberRecordWire &&
            !payload.IsEmpty()) {
            const StructView member = owner.FieldStruct(index);
            if (!member.IsEmpty()) {
                auto inner = StripRecordEditorOnly(allocator, member, payload, nested);
                if (!inner) {
                    return inner;
                }

                if (inner.Value()) {
                    stripped = true;
                    payload = nested.View();
                }
            }
        }

        if (auto added = builder.AddField(view.id, view.wireType, payload); !added) {
            return Result<bool>::Failure(added.Error());
        }
    }

    if (!stripped) {
        return Result<bool>::Success(false);
    }

    auto built = builder.Build();
    if (!built) {
        return Result<bool>::Failure(built.Error());
    }

    out = Move(built.Value());
    return Result<bool>::Success(true);
}

// 스키마로 풀 수 없는 byte에 바뀔 번호가 없는지 wire만 본다.
Result<bool> RenumberPlainSafe(Allocator& allocator, uint32 wire, Span<const uint8> payload,
                               Span<const uint32> map) noexcept {
    RenumberScan scan;
    scan.map = map;
    auto scanned = ScanWireNumbers(allocator, wire, payload, &RenumberNoteNumber, &scan);
    if (!scanned && scanned.Error() == ErrorCode::OutOfMemory) {
        return Result<bool>::Failure(ErrorCode::OutOfMemory);
    }

    return Result<bool>::Success(scanned && scanned.Value().opaque == 0 && scan.changed == 0);
}

} // namespace

Result<void> PrefabNodeTypeTable::Read(TypeRegistry& types,
                                       const PrefabArchetype& archetype) noexcept {
    types_.Clear();
    if (auto read = ReadPrefabArchetypeNodes(allocator_, archetype, table_); !read) {
        return read;
    }

    // 원형은 해석 때 노드 정보와 NodeTable을 대조했다 — 다르면 계약 위반이다.
    if (table_.Size() != archetype.NodeInfo().Size()) {
        platform::Fatal("Prefab override renumber: archetype node table differs from node info");
    }

    if (!types_.TryResize(table_.Size())) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    for (usize node = 0; node < table_.Size(); ++node) {
        const GraphNodeTableEntry& entry = table_[node];
        // 선언 subobject는 소유 노드 타입(앞 노드 — 이미 정했다)의 표에서 찾는다.
        TypeId type = entry.type;
        if (entry.kind == GraphNodeKindDeclaredSubobject) {
            type = TypeId{};
            for (const SubobjectSchema& subobject : types_[entry.outer - 1].Schema().subobjects) {
                if (subobject.id == entry.subobject) {
                    type = subobject.type;
                    break;
                }
            }

            // 해석한 뒤에 스크립트를 다시 올려 선언이 사라졌고 원형을 정리하지 못했다(Docs/Design/
            // Prefab/39-VanishedSubobjects.ko.md 16.46.2절 V8).
            if (type == TypeId{}) {
                Log::Error(LogPrefabRenumber,
                           "Prefab archetype node {Node} is a class subobject that its class no "
                           "longer declares; open the level again before editing this prefab",
                           archetype.NodeInfo()[node].node);
                return Result<void>::Failure(ErrorCode::Unsupported);
            }
        }

        auto lease = types.Acquire(type);
        if (!lease) {
            Log::Error(LogPrefabRenumber,
                       "Prefab archetype node {Node} type {Type} is not usable: {Error}",
                       archetype.NodeInfo()[node].node, type, ErrorCodeName(lease.Error()));
            return Result<void>::Failure(lease.Error());
        }

        types_[node] = Move(lease.Value());
    }

    return Result<void>::Success();
}

Result<TypeLease> AcquirePrefabAddedNodeType(TypeRegistry& types, const PrefabAddedNode& node,
                                             const TypeLease* owner) noexcept {
    Guid type;
    if (node.kind == PrefabAddedNodeKind::Object) {
        type = node.type;
    } else if (node.kind == PrefabAddedNodeKind::DeclaredSubobject && owner != nullptr &&
               owner->IsValid()) {
        for (const SubobjectSchema& subobject : owner->Schema().subobjects) {
            if (subobject.id == node.subobject) {
                type = subobject.type;
                break;
            }
        }
    }

    if (type == Guid{}) {
        return Result<TypeLease>::Success(TypeLease{});
    }

    auto lease = types.Acquire(type);
    if (!lease && lease.Error() == ErrorCode::NotFound) {
        return Result<TypeLease>::Success(TypeLease{});
    }

    return lease;
}

bool IsPrefabEditorOnlyPath(const TypeLease& lease, Span<const Guid> path) noexcept {
    StructView view{};
    for (usize step = 0; step < path.Size(); ++step) {
        const bool top = step == 0;
        const TypeSchema& owner = top ? lease.Schema() : view.Schema();
        const usize index = top ? lease.FieldIndex(path[step]) : view.FieldIndex(path[step]);
        if (index == TypeLease::NoField) {
            return IsEditorOnlyFieldId(owner, path[step]);
        }

        if (HasFlag(owner.fields[index].flags, FieldFlags::EditorOnly)) {
            return true;
        }

        view = top ? lease.FieldStruct(index) : view.FieldStruct(index);
        if (view.IsEmpty()) {
            return false;
        }
    }

    return false;
}

const PrefabTypeVersion* FindPrefabTypeVersion(Span<const PrefabTypeVersion> rows,
                                               const Guid& type) noexcept {
    for (const PrefabTypeVersion& row : rows) {
        if (row.type == type) {
            return &row;
        }
    }

    return nullptr;
}

Result<bool> RenumberPrefabValueReferences(Allocator& allocator, TypeRegistry& types,
                                           PrefabValueOverride& value, const TypeLease* lease,
                                           Span<const PrefabTypeVersion> versions,
                                           Span<const uint32> map) noexcept {
    // 타입을 모르면(고아 칸) wire만 본다. 단위 payload에는 버전이 없다 — 그 타입의 행이 지금 버전과
    // 다르면 지금 스키마 걷기를 믿지 않는다(옛 버전에서 참조였던 자리를 지금 스키마가 못 볼 수
    // 있다).
    const PrefabTypeVersion* row = lease != nullptr && lease->IsValid()
                                       ? FindPrefabTypeVersion(versions, lease->Schema().id)
                                       : nullptr;
    if (row == nullptr || row->version != lease->Schema().version) {
        return RenumberPlainSafe(allocator, value.wireType, value.payload.View(), map);
    }

    Array<uint8> original(allocator);
    if (!original.TryAppend(value.payload.View())) {
        return Result<bool>::Failure(ErrorCode::OutOfMemory);
    }

    RenumberMap numbers;
    numbers.map = map;
    auto rewritten = RewriteUnitReferences(
        allocator, types, *lease, value.path.View(), ReferenceUnitSlot::Whole, value.wireType,
        Span<uint8>(value.payload.Data(), value.payload.Size()), &RenumberMapNumber, &numbers);
    if (!rewritten && rewritten.Error() == ErrorCode::OutOfMemory) {
        return Result<bool>::Failure(ErrorCode::OutOfMemory);
    }

    if (rewritten && rewritten.Value().unknownMembers == 0) {
        return Result<bool>::Success(true);
    }

    // 스키마로 믿을 수 없으면 원본 byte로 되돌리고 wire만 본다.
    value.payload.Clear();
    if (!value.payload.TryAppend(original.View())) {
        return Result<bool>::Failure(ErrorCode::OutOfMemory);
    }

    return RenumberPlainSafe(allocator, value.wireType, value.payload.View(), map);
}

Result<bool> RenumberPrefabRecordReferences(Allocator& allocator, TypeRegistry& types,
                                            Array<uint8>& record, Span<const uint8> original,
                                            Span<const uint32> map) noexcept {
    // NestedInstance는 Record가 없다.
    if (record.IsEmpty()) {
        return Result<bool>::Success(true);
    }

    RenumberMap numbers;
    numbers.map = map;
    auto rewritten = RewriteRecordReferences(
        allocator, types, Span<uint8>(record.Data(), record.Size()), &RenumberMapNumber, &numbers);
    if (!rewritten && rewritten.Error() == ErrorCode::OutOfMemory) {
        return Result<bool>::Failure(ErrorCode::OutOfMemory);
    }

    if (rewritten && rewritten.Value().unknownMembers == 0 &&
        rewritten.Value().changedInMismatched == 0) {
        return Result<bool>::Success(true);
    }

    record.Clear();
    if (!record.TryAppend(original)) {
        return Result<bool>::Failure(ErrorCode::OutOfMemory);
    }

    return RenumberPlainSafe(allocator, RenumberRecordWire, original, map);
}

Result<bool> StripPrefabRecordEditorOnlyFields(Allocator& allocator, const TypeLease& lease,
                                               Span<const uint8> record,
                                               Array<uint8>& out) noexcept {
    out.Clear();
    if (record.IsEmpty() || !lease.IsValid()) {
        return Result<bool>::Success(false);
    }

    return StripRecordEditorOnly(allocator, lease, record, out);
}

} // namespace rocks::prefab_editor_detail

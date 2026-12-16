#include <Base/NumericLimits.h>
#include <Core/Diagnostics/Log.h>
#include <Object/ObjectAccessContext.h>
#include <ObjectSerialization/ClassDefaults.h>
#include <ObjectSerialization/ObjectGraph.h>
#include <ObjectSerialization/ObjectRecord.h>
#include <Prefab/PrefabArchetype.h>
#include <Prefab/PrefabSpawn.h>
#include <PrefabEditor/PrefabInheritedText.h>
#include <Serialization/Archive.h>
#include <Serialization/Record.h>
#include <Serialization/TextWire.h>
#include <World/World.h>

// 물려받은 에셋 문구 질의다(Docs/Design/Prefab/10-Pf4Override.ko.md 13.8.3절 LZ5c2b2): 추적
// 인스턴스·노드를 찾고 되돌리기와 같은 원형 값(본문 Record → 노드 기준 Record)의 Text를 읽는다.
// 되돌리기 계획 부품과 달리 대상 노드만 본다(인스턴스 전체 판정·참조 번호 옮기기 없음).
namespace rocks {

namespace {

constexpr LogCategory LogPrefabInheritedText{"Prefab"};

// 물려받지 않음(null id)이다.
Result<Guid> NotInherited() noexcept {
    return Result<Guid>::Success(Guid{});
}

// wire 읽기 오류다(할당 실패 밖은 손상 — 읽기 한도가 payload 크기라 길이 넘침도 손상이다).
Result<Guid> WireFailure(ErrorCode code) noexcept {
    return Result<Guid>::Failure(code == ErrorCode::OutOfMemory ? code : ErrorCode::CorruptData);
}

// payload 하나를 읽는 한도다(값 크기와 같다 — 기본 한도가 큰 정상 값을 거절하지 않게).
ArchiveLimits PayloadLimits(usize bytes) noexcept {
    ArchiveLimits limits;
    limits.maxTotalBytes = bytes;
    limits.maxValueBytes = bytes;
    limits.maxOperations = NumericLimits<uint64>::Max();
    limits.maxWork = NumericLimits<uint64>::Max();
    return limits;
}

// reader의 지금 위치에서 Text 값 하나를 읽어 Localized id를 돌려준다(그 밖 형태는 null).
Result<Guid> ReadLocalizedId(ArchiveReader& reader) noexcept {
    auto value = ReadTextWire(reader);
    if (!value) {
        return WireFailure(value.Error());
    }

    return Result<Guid>::Success(
        value.Value().form == TextWireForm::Localized ? value.Value().textId : Guid{});
}

// 단위 하나(wire·payload)의 Localized id다: Text면 그 값, 그 밖 wire는 null이다(Text는 Optional
// 안쪽 형이 될 수 없다 — RMC2306). 손상은 CorruptData다.
Result<Guid> UnitTextId(uint32 wire, Span<const uint8> payload) noexcept {
    if (wire != static_cast<uint32>(WireType::Text)) {
        return NotInherited();
    }

    auto created = ArchiveReader::Create(payload, PayloadLimits(payload.Size()));
    if (!created) {
        return WireFailure(created.Error());
    }

    ArchiveReader& reader = created.Value();
    auto id = ReadLocalizedId(reader);
    if (id && reader.Position() != payload.Size()) {
        return Result<Guid>::Failure(ErrorCode::CorruptData);
    }

    return id;
}

// 원소 wire Text인 ValueArray payload의 element 번째 원소의 Localized id다(원소 wire가 Text가
// 아니거나 범위 밖이면 null). 손상은 CorruptData다.
Result<Guid> ElementTextId(Span<const uint8> payload, uint32 element) noexcept {
    auto created = ArchiveReader::Create(payload, PayloadLimits(payload.Size()));
    if (!created) {
        return WireFailure(created.Error());
    }

    ArchiveReader& reader = created.Value();
    auto wire = reader.ReadU32();
    auto count = wire ? reader.ReadU32() : Result<uint32>::Failure(wire.Error());
    if (!count) {
        return WireFailure(count.Error());
    }

    if (wire.Value() != static_cast<uint32>(WireType::Text) || element >= count.Value()) {
        return NotInherited();
    }

    for (uint32 index = 0; index < element; ++index) {
        if (auto skipped = ReadTextWire(reader); !skipped) {
            return WireFailure(skipped.Error());
        }
    }

    return ReadLocalizedId(reader);
}

// target이 속한 추적 인스턴스다(Outer 사슬 위 첫 InstanceOf — 없으면 무효).
Result<PrefabInstanceId> OwningInstance(const PrefabWorld& prefabs, const ObjectRegistry& registry,
                                        const ObjectAccessContext& access,
                                        ObjectHandle target) noexcept {
    ObjectHandle current = target;
    while (!current.IsNull()) {
        const PrefabInstanceId id = prefabs.InstanceOf(current);
        if (id.IsValid()) {
            return Result<PrefabInstanceId>::Success(id);
        }

        auto outer = registry.GetOuter(access, current);
        if (!outer) {
            return Result<PrefabInstanceId>::Failure(outer.Error());
        }

        current = outer.Value();
    }

    return Result<PrefabInstanceId>::Success(PrefabInstanceId{});
}

// 원형 노드 node의 타입 lease다(수집 판정과 같은 규칙 — 선언 subobject는 소유 노드 타입의
// subobject 표에서 찾는다, 소유 노드는 앞 번호다). 표가 어긋나면 CorruptData다.
Result<TypeLease> ArchetypeNodeType(ObjectRegistry& registry, const ObjectAccessContext& access,
                                    Span<const GraphNodeTableEntry> table, usize node) noexcept {
    const GraphNodeTableEntry& entry = table[node];
    if (entry.kind != GraphNodeKindDeclaredSubobject) {
        return registry.AcquireRegisteredType(access, entry.type);
    }

    if (entry.outer == 0 || entry.outer - 1 >= node) {
        Log::Error(LogPrefabInheritedText,
                   "Prefab inherited text query: declared subobject node {Node} has no owner "
                   "before it",
                   node);
        return Result<TypeLease>::Failure(ErrorCode::CorruptData);
    }

    auto owner = ArchetypeNodeType(registry, access, table, entry.outer - 1);
    if (!owner) {
        return owner;
    }

    for (const SubobjectSchema& subobject : owner.Value().Schema().subobjects) {
        if (subobject.id == entry.subobject) {
            return registry.AcquireRegisteredType(access, subobject.type);
        }
    }

    Log::Error(LogPrefabInheritedText,
               "Prefab inherited text query: declared subobject node {Node} is missing from its "
               "owner type",
               node);
    return Result<TypeLease>::Failure(ErrorCode::CorruptData);
}

// record에서 chain 단위를 찾는다. 중간 단계 wire가 Record가 아니면(Optional struct 멤버·스키마가
// 바뀐 원형) 이 질의가 읽지 않는 자리라 found 거짓이고 skipped 참이다.
Result<void> FindUnit(Allocator& allocator, Span<const uint8> record, Span<const Guid> chain,
                      RecordUnit& unit, bool& found, bool& skipped) noexcept {
    auto read = FindRecordUnit(allocator, record, chain, unit, found);
    if (!read && read.Error() == ErrorCode::TypeMismatch) {
        found = false;
        skipped = true;
        return Result<void>::Success();
    }

    return read;
}

} // namespace

Result<Guid> FindPrefabInheritedTextId(PrefabWorld& prefabs, ObjectHandle target,
                                       PropertyPath path) noexcept {
    if (target.IsNull() || path.steps.IsEmpty()) {
        Log::Error(LogPrefabInheritedText,
                   "Prefab inherited text query got a null target or an empty path");
        return Result<Guid>::Failure(ErrorCode::InvalidArgument);
    }

    World& world = prefabs.GetWorld();
    ObjectRegistry& registry = world.Objects();
    if (target.registry != registry.HandleDomain()) {
        Log::Error(LogPrefabInheritedText,
                   "Prefab inherited text query target belongs to another registry");
        return Result<Guid>::Failure(ErrorCode::WrongContext);
    }

    // 경로: 필드 단계 사슬이고 마지막 단계만 원소일 수 있다(그 밖 자리는 읽지 않는다 — null).
    const usize count = path.steps.Size();
    for (usize step = 0; step < count; ++step) {
        const PathSelector selector = path.steps[step].selector;
        const bool lastElement = step + 1 == count && selector == PathSelector::Index;
        if (selector != PathSelector::None && !lastElement) {
            return NotInherited();
        }
    }

    const ObjectAccessContext access = world.Access();
    ObjectAccessScope scope(access);
    auto instance = OwningInstance(prefabs, registry, access, target);
    if (!instance) {
        return Result<Guid>::Failure(instance.Error());
    }

    const PrefabInstanceRecord* record =
        instance.Value().IsValid() ? prefabs.FindInstance(instance.Value()) : nullptr;
    if (record == nullptr || record->archetype == nullptr) {
        return NotInherited();
    }

    const PrefabArchetype& archetype = *record->archetype;
    if (archetype.Configuration() != ClassDefaultsConfiguration::Editor ||
        record->nodes.Size() != archetype.NodeInfo().Size()) {
        Log::Error(LogPrefabInheritedText,
                   "Prefab inherited text query needs an editor archetype that matches the "
                   "instance nodes");
        return Result<Guid>::Failure(ErrorCode::InvalidArgument);
    }

    // 노드: 추가 노드는 nodes에 없다(원형에 없는 객체 — 물려받지 않는다).
    usize node = record->nodes.Size();
    for (usize candidate = 0; candidate < record->nodes.Size(); ++candidate) {
        if (record->nodes[candidate] == target) {
            node = candidate;
            break;
        }
    }

    if (node == record->nodes.Size()) {
        return NotInherited();
    }

    Allocator& allocator = prefabs.GetAllocator();
    Array<Guid> chain(allocator);
    if (!chain.TryReserve(count)) {
        return Result<Guid>::Failure(ErrorCode::OutOfMemory);
    }

    for (const PathStep& step : path.steps) {
        (void)chain.TryPushBack(step.fieldId);
    }

    Array<GraphNodeTableEntry> table(allocator);
    if (auto read = ReadPrefabArchetypeNodes(allocator, archetype, table); !read) {
        return Result<Guid>::Failure(read.Error());
    }

    if (table.Size() != record->nodes.Size()) {
        Log::Error(LogPrefabInheritedText,
                   "Prefab inherited text query: archetype node table has {Table} nodes, not "
                   "{Nodes}",
                   table.Size(), record->nodes.Size());
        return Result<Guid>::Failure(ErrorCode::CorruptData);
    }

    // 원형 값: 본문 Record, 없으면 노드 기준 Record(되돌리기와 같은 고르기 — AcquireNodeBaseline).
    RecordUnit unit;
    bool found = false;
    bool skipped = false;
    if (auto body = FindUnit(allocator, table[node].record, chain.View(), unit, found, skipped);
        !body) {
        return Result<Guid>::Failure(body.Error());
    }

    // 기준 Record를 지키는 lease다(unit이 기준 Record를 가리키는 동안 산다).
    auto lease = Result<TypeLease>::Failure(ErrorCode::NotFound);
    auto owner = Result<TypeLease>::Failure(ErrorCode::NotFound);
    if (!found && !skipped) {
        const GraphNodeTableEntry& entry = table[node];
        const bool declared = entry.kind == GraphNodeKindDeclaredSubobject;
        lease = ArchetypeNodeType(registry, access, table.View(), node);
        if (!lease) {
            return Result<Guid>::Failure(lease.Error());
        }

        if (declared) {
            owner = ArchetypeNodeType(registry, access, table.View(), entry.outer - 1);
            if (!owner) {
                return Result<Guid>::Failure(owner.Error());
            }
        }

        auto baseline = AcquireNodeBaseline(lease.Value(), declared ? &owner.Value() : nullptr,
                                            declared ? entry.subobject : Guid{},
                                            ClassDefaultsConfiguration::Editor, allocator);
        if (!baseline) {
            return Result<Guid>::Failure(baseline.Error());
        }

        if (baseline.Value().present) {
            if (auto read = FindUnit(allocator, baseline.Value().record, chain.View(), unit, found,
                                     skipped);
                !read) {
                return Result<Guid>::Failure(read.Error());
            }
        }
    }

    if (!found) {
        return NotInherited();
    }

    const PathStep& last = path.steps[count - 1];
    if (last.selector == PathSelector::Index) {
        return unit.wireType == static_cast<uint32>(WireType::ValueArray)
                   ? ElementTextId(unit.payload, last.index)
                   : NotInherited();
    }

    return UnitTextId(unit.wireType, unit.payload);
}

} // namespace rocks

#include "PrefabOverrideMigrate.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Guid.h>
#include <Object/TypeRegistry.h>
#include <ObjectSerialization/ObjectRecord.h>
#include <Serialization/Record.h>
#include <World/SceneComponent.generated.h>

// 사라진 root의 배치 항목 옮기기다(Docs/Design/Prefab/39-VanishedSubobjects.ko.md 16.46.6절).
namespace rocks::prefab_override_apply {

namespace {

constexpr LogCategory LogPrefabReplacedRoots{"Prefab"};

// 값 항목이 root의 배치 필드(또는 그 멤버)를 고친 것인지다. schema.name은 C++ 멤버 이름이고
// 지정자 Name으로 준 도구 이름이 아니다.
bool IsPlacementField(const Guid& field) noexcept {
    const auto named = [&](const FieldSchema& schema, StringView name) noexcept {
        return StringView(schema.name.Data(), schema.name.Size()) == name;
    };
    for (const FieldSchema& schema : GeneratedType<SceneComponent>::Schema().fields) {
        if (schema.id == field) {
            return named(schema, "relative_") || named(schema, "attachParent_") ||
                   named(schema, "attachSocket_") || named(schema, "absoluteLocation_") ||
                   named(schema, "absoluteRotation_") || named(schema, "absoluteScale_");
        }
    }

    return false;
}

// 층 접두 attach(빈 Guid면 없음) 아래의 address가 set의 주소 at과 같은지다.
bool IsSameAddress(const PrefabNodeAddress& at, const Guid& attach,
                   const PrefabNodeAddress& address) noexcept {
    const usize prefix = attach == Guid{} ? 0 : 1;
    if (!(at.node == address.node) ||
        at.instancePath.Size() != prefix + address.instancePath.Size() ||
        (prefix != 0 && !(at.instancePath[0] == attach))) {
        return false;
    }

    for (usize step = 0; step < address.instancePath.Size(); ++step) {
        if (!(at.instancePath[prefix + step] == address.instancePath[step])) {
            return false;
        }
    }

    return true;
}

// 원형 노드 주소의 번호다(1부터, 없으면 0).
uint32 FindAddress(const PrefabOverrideSet& set, const Guid& attach,
                   const PrefabNodeAddress& address) noexcept {
    for (uint32 index = 0; index < set.archetypeNodes; ++index) {
        if (IsSameAddress(set.addresses[index], attach, address)) {
            return index + 1;
        }
    }

    return 0;
}

// 한쪽이 다른 쪽의 접두(같음 포함)인지다.
bool PathsOverlap(Span<const Guid> left, Span<const Guid> right) noexcept {
    const usize count = left.Size() < right.Size() ? left.Size() : right.Size();
    for (usize step = 0; step < count; ++step) {
        if (!(left[step] == right[step])) {
            return false;
        }
    }

    return true;
}

// 주소를 끼운 뒤의 번호다: last(원형 노드 주소의 마지막 번호)까지는 그대로, 그 뒤는 하나씩 밀린다.
struct ShiftedNumbers {
    uint32 last = 0;
    uint32 count = 0;
    bool moved = false;

    uint32 Map(uint32 number) const noexcept {
        return number > last ? number + 1 : number;
    }
};

Result<uint32> ShiftNumber(uint32 number, void* user) noexcept {
    const auto& shifted = *static_cast<const ShiftedNumbers*>(user);
    return number == 0 || number > shifted.count ? Result<uint32>::Failure(ErrorCode::CorruptData)
                                                 : Result<uint32>::Success(shifted.Map(number));
}

Result<void> NoteShifted(uint32 number, void* user) noexcept {
    auto& shifted = *static_cast<ShiftedNumbers*>(user);
    // 주소 수보다 큰 값은 참조일 수 없다.
    shifted.moved = shifted.moved || (number > shifted.last && number <= shifted.count);
    return Result<void>::Success();
}

// byte에 밀릴 번호가 없다고 wire만으로 말할 수 있는지다. 오류: 할당 실패.
Result<bool> HasNoShifted(Allocator& allocator, uint32 wire, Span<const uint8> payload,
                          ShiftedNumbers numbers) noexcept {
    numbers.moved = false;
    auto scanned = ScanWireNumbers(allocator, wire, payload, &NoteShifted, &numbers);
    if (!scanned) {
        return scanned.Error() == ErrorCode::OutOfMemory
                   ? Result<bool>::Failure(ErrorCode::OutOfMemory)
                   : Result<bool>::Success(false);
    }

    return Result<bool>::Success(scanned.Value().opaque == 0 && !numbers.moved);
}

// 주소 address의 노드 타입이다(모르면 빈 lease). 오류: 타입 조회의 NotFound 밖 오류.
Result<TypeLease> AcquireAddressType(TypeRegistry& types, Span<const OverridePlanLayer> layers,
                                     const PrefabOverrideSet& set, uint32 address) noexcept {
    TypeId type{};
    if (address > set.archetypeNodes) {
        type = set.added[address - set.archetypeNodes - 1].type;
    } else {
        const PrefabNodeAddress& at = set.addresses[address - 1];
        for (const OverridePlanLayer& layer : layers) {
            Span<const Guid> path = at.instancePath.View();
            if (!(layer.attach == Guid{})) {
                if (path.IsEmpty() || !(path[0] == layer.attach)) {
                    continue;
                }

                path = path.Slice(1, path.Size() - 1);
            }

            auto node = layer.archetype->FindNode(path, at.node);
            if (!node) {
                continue;
            }

            auto resolved = ResolveArchetypeNodeTypes(types, *layer.archetype, node.Value(),
                                                      layer.archetype->NodeCount());
            if (!resolved) {
                return Result<TypeLease>::Failure(resolved.Error());
            }

            type = resolved.Value().type;
            break;
        }
    }

    if (type == TypeId{}) {
        return Result<TypeLease>::Success(TypeLease{});
    }

    auto lease = types.Acquire(type);
    return !lease && lease.Error() == ErrorCode::NotFound ? Result<TypeLease>::Success(TypeLease{})
                                                          : Move(lease);
}

const PrefabTypeVersion* FindVersion(const PrefabOverrideSet& set, const TypeId& type) noexcept {
    for (const PrefabTypeVersion& row : set.typeVersions) {
        if (row.type == type) {
            return &row;
        }
    }

    return nullptr;
}

// 추가 노드를 가리키는 번호를 하나씩 민다. 거짓이면 스키마로 풀 수 없는 값이 있어 밀 수 없다(set은
// 버린다). 오류: 타입 조회의 NotFound 밖 오류, 할당 실패.
Result<bool> ShiftAddedNumbers(Allocator& allocator, TypeRegistry& types,
                               Span<const OverridePlanLayer> layers,
                               PrefabOverrideSet& set) noexcept {
    ShiftedNumbers numbers;
    numbers.last = set.archetypeNodes;
    numbers.count = static_cast<uint32>(set.addresses.Size());
    for (PrefabValueOverride& value : set.values) {
        auto same = HasNoShifted(allocator, value.wireType, value.payload.View(), numbers);
        if (!same) {
            return same;
        }

        if (!same.Value()) {
            auto lease = AcquireAddressType(types, layers, set, value.address);
            if (!lease) {
                return Result<bool>::Failure(lease.Error());
            }

            const TypeLease& type = lease.Value();
            const PrefabTypeVersion* version =
                type.IsValid() ? FindVersion(set, type.Schema().id) : nullptr;
            if (version == nullptr || version->version != type.Schema().version) {
                return Result<bool>::Success(false);
            }

            auto rewritten = RewriteUnitReferences(
                allocator, types, type, value.path.View(), ReferenceUnitSlot::Whole, value.wireType,
                Span<uint8>(value.payload.Data(), value.payload.Size()), &ShiftNumber, &numbers);
            if (!rewritten && rewritten.Error() == ErrorCode::OutOfMemory) {
                return Result<bool>::Failure(ErrorCode::OutOfMemory);
            }

            if (!rewritten || rewritten.Value().unknownMembers != 0) {
                return Result<bool>::Success(false);
            }
        }
    }

    for (PrefabAddedNode& node : set.added) {
        node.parent = numbers.Map(node.parent);
        if (node.record.IsEmpty()) {
            continue;
        }

        auto same = HasNoShifted(allocator, static_cast<uint32>(WireType::Record),
                                 node.record.View(), numbers);
        if (!same) {
            return same;
        }

        if (same.Value()) {
            continue;
        }

        auto rewritten = RewriteRecordReferences(
            allocator, types, Span<uint8>(node.record.Data(), node.record.Size()), &ShiftNumber,
            &numbers);
        if (!rewritten && rewritten.Error() == ErrorCode::OutOfMemory) {
            return Result<bool>::Failure(ErrorCode::OutOfMemory);
        }

        if (!rewritten || rewritten.Value().unknownMembers != 0 ||
            rewritten.Value().changedInMismatched != 0) {
            return Result<bool>::Success(false);
        }
    }

    // 값을 다 고친 뒤에 민다(위에서 항목의 주소로 타입을 찾는다).
    for (PrefabValueOverride& value : set.values) {
        value.address = numbers.Map(value.address);
    }

    for (PrefabKeyOverride& key : set.keys) {
        key.address = numbers.Map(key.address);
    }

    return Result<bool>::Success(true);
}

// to(층 접두 attach 아래)의 주소를 만든다.
Result<void> MakeAddress(const Guid& attach, const PrefabNodeAddress& to,
                         PrefabNodeAddress& out) noexcept {
    out.node = to.node;
    out.instancePath.Clear();
    if (!(attach == Guid{}) && !out.instancePath.TryPushBack(attach)) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    return out.instancePath.TryAppend(to.instancePath.View());
}

// 새 root 타입의 버전 행이 없으면 지금 버전으로 더한다(없으면 적용이 그 노드의 항목을 검토로
// 돌린다).
Result<void> AddVersion(PrefabOverrideSet& set, const TypeLease& type) noexcept {
    if (FindVersion(set, type.Schema().id) != nullptr) {
        return Result<void>::Success();
    }

    usize at = 0;
    while (at < set.typeVersions.Size() && GuidLess(set.typeVersions[at].type, type.Schema().id)) {
        ++at;
    }

    return set.typeVersions.TryInsert(PrefabTypeVersion{type.Schema().id, type.Schema().version},
                                      at);
}

// 옮길 항목 하나가 새 root의 항목과 같은 자리를 고치는지다.
bool IsTaken(const PrefabOverrideSet& set, uint32 address, Span<const Guid> path) noexcept {
    for (const PrefabValueOverride& value : set.values) {
        if (value.address == address && PathsOverlap(value.path.View(), path)) {
            return true;
        }
    }

    return false;
}

bool IsMovable(const PrefabValueOverride& value, uint32 address) noexcept {
    return value.address == address && !value.path.IsEmpty() && IsPlacementField(value.path[0]);
}

// 사라진 root 하나의 항목을 옮긴다. 결과: 옮겼으면 참(set이 바뀐다). 거짓이면 set은 그대로다.
Result<bool> MoveRoot(Allocator& allocator, TypeRegistry& types,
                      Span<const OverridePlanLayer> layers, const Guid& attach,
                      const PrefabReplacedRoot& row, PrefabOverrideSet& set) noexcept {
    const uint32 from = FindAddress(set, attach, row.from);
    if (from == 0) {
        return Result<bool>::Success(false);
    }

    usize movable = 0;
    bool stays = false;
    for (const PrefabValueOverride& value : set.values) {
        const bool moves = IsMovable(value, from);
        movable += moves ? 1 : 0;
        stays = stays || (value.address == from && !moves);
    }

    if (movable == 0) {
        return Result<bool>::Success(false);
    }

    for (const PrefabKeyOverride& key : set.keys) {
        stays = stays || key.address == from;
    }

    for (const PrefabAddedNode& node : set.added) {
        stays = stays || node.parent == from;
    }

    for (const uint32 removed : set.removed) {
        stays = stays || removed == from;
    }

    PrefabOverrideSet next(set.addresses.GetAllocator());
    if (auto copied = CopyPrefabOverrideSet(set, next); !copied) {
        return Result<bool>::Failure(copied.Error());
    }

    uint32 to = FindAddress(next, attach, row.to);
    if (to == 0) {
        PrefabNodeAddress address(next.addresses.GetAllocator());
        if (auto made = MakeAddress(attach, row.to, address); !made) {
            return Result<bool>::Failure(made.Error());
        }

        if (!stays) {
            // 옛 주소에 남을 것이 없으면 주소만 바꾼다. 옛 root를 가리키던 값도 새 root를 가리킨다.
            next.addresses[from - 1] = Move(address);
            to = from;
        } else {
            auto shifted = ShiftAddedNumbers(allocator, types, layers, next);
            if (!shifted) {
                return shifted;
            }

            if (!shifted.Value()) {
                Log::Warning(LogPrefabReplacedRoots,
                             "Prefab overrides place root {Root}, which its class no longer "
                             "declares, but a value whose type is unknown keeps them from moving "
                             "to the new root; the new root uses the prefab's own placement",
                             row.from.node);
                return Result<bool>::Success(false);
            }

            if (auto inserted = next.addresses.TryInsert(Move(address), next.archetypeNodes);
                !inserted) {
                return Result<bool>::Failure(inserted.Error());
            }

            ++next.archetypeNodes;
            to = next.archetypeNodes;
        }
    }

    auto type = AcquireAddressType(types, layers, next, to);
    if (!type) {
        return Result<bool>::Failure(type.Error());
    }

    // 새 root가 이 원형에 없으면(층이 지웠다) 옮겨도 쓸 곳이 없다.
    if (!type.Value().IsValid()) {
        return Result<bool>::Success(false);
    }

    if (auto added = AddVersion(next, type.Value()); !added) {
        return Result<bool>::Failure(added.Error());
    }

    if (to != from) {
        for (usize index = 0; index < next.values.Size();) {
            PrefabValueOverride& value = next.values[index];
            if (!IsMovable(value, from)) {
                ++index;
                continue;
            }

            if (IsTaken(next, to, value.path.View())) {
                if (auto removed = next.values.TryRemoveAt(index); !removed) {
                    return Result<bool>::Failure(removed.Error());
                }

                continue;
            }

            value.address = to;
            ++index;
        }

        SortOverrideValues(next);
    }

    set = Move(next);
    return Result<bool>::Success(true);
}

} // namespace

bool IsRootPlacementPath(Span<const Guid> path) noexcept {
    return !path.IsEmpty() && IsPlacementField(path[0]);
}

Result<bool> MoveReplacedRootOverrides(Allocator& allocator, TypeRegistry& types,
                                       Span<const OverridePlanLayer> layers,
                                       const PrefabOverrideSet& set,
                                       PrefabOverrideSet& out) noexcept {
    bool any = false;
    for (const OverridePlanLayer& layer : layers) {
        any = any || !layer.archetype->ReplacedRoots().IsEmpty();
    }

    if (!any) {
        return Result<bool>::Success(false);
    }

    PrefabOverrideSet moved(out.addresses.GetAllocator());
    if (auto copied = CopyPrefabOverrideSet(set, moved); !copied) {
        return Result<bool>::Failure(copied.Error());
    }

    any = false;
    for (const OverridePlanLayer& layer : layers) {
        for (const PrefabReplacedRoot& row : layer.archetype->ReplacedRoots()) {
            auto done = MoveRoot(allocator, types, layers, layer.attach, row, moved);
            if (!done) {
                return done;
            }

            any = any || done.Value();
        }
    }

    if (!any) {
        return Result<bool>::Success(false);
    }

    // 주소를 더해 한도를 넘을 수 있다.
    if (auto valid = ValidatePrefabOverrideSet(allocator, moved, PrefabOverrideSource::Caller);
        !valid) {
        if (valid.Error() == ErrorCode::OutOfMemory) {
            return Result<bool>::Failure(valid.Error());
        }

        Log::Error(LogPrefabReplacedRoots,
                   "Prefab overrides moved to a new root break the override set rules ({Error}); "
                   "they stay on the removed root",
                   ErrorCodeName(valid.Error()));
        return Result<bool>::Success(false);
    }

    out = Move(moved);
    return Result<bool>::Success(true);
}

} // namespace rocks::prefab_override_apply

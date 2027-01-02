#include <Object/ObjectAccessContext.h>
#include <Object/ObjectRegistry.h>
#include <Prefab/PrefabArchetype.h>
#include <Prefab/PrefabOverride.h>
#include <Prefab/PrefabSpawn.h>
#include <PrefabEditor/PrefabExplicitOverrides.h>
#include <PrefabEditor/PrefabExplicitSeed.h>
#include <World/World.h>

namespace rocks {

namespace {

// 항목 하나가 가리키는 살아 있는 원형 노드다.
struct SeedNode {
    explicit SeedNode(Allocator& allocator) noexcept : address(allocator) {
    }

    // 지금 원형의 정규 주소다.
    PrefabNodeAddress address;
    TypeLease lease;
};

bool IsUnapplied(const PrefabInstanceRecord& record, PrefabOverrideEntryKind kind,
                 usize entry) noexcept {
    const PrefabOverrideEntryRef wanted{kind, static_cast<uint32>(entry)};
    usize low = 0;
    usize high = record.unapplied.Size();
    while (low < high) {
        const usize middle = low + (high - low) / 2;
        if (record.unapplied[middle] < wanted) {
            low = middle + 1;
        } else {
            high = middle;
        }
    }

    return low < record.unapplied.Size() && record.unapplied[low] == wanted;
}

// 주소 번호 number(1부터)의 노드를 찾는다. 더한 노드이거나 지금 없으면 거짓이다.
Result<bool> ResolveSeedNode(PrefabWorld& prefabs, const PrefabInstanceRecord& record,
                             uint32 number, SeedNode& out) noexcept {
    const PrefabOverrideSet& set = record.overrides;
    if (number == 0 || number > set.archetypeNodes || number > set.addresses.Size()) {
        return Result<bool>::Success(false);
    }

    auto node = record.archetype->FindNode(set.addresses[number - 1]);
    if (!node || node.Value() >= record.nodes.Size() || record.nodes[node.Value()].IsNull()) {
        return Result<bool>::Success(false);
    }

    World& world = prefabs.GetWorld();
    auto lease = world.Objects().AcquireType(world.Access(), record.nodes[node.Value()]);
    if (!lease) {
        return lease.Error() == ErrorCode::StaleHandle ? Result<bool>::Success(false)
                                                       : Result<bool>::Failure(lease.Error());
    }

    if (auto made = record.archetype->NodeAddress(node.Value(), out.address); !made) {
        return Result<bool>::Failure(made.Error());
    }

    out.lease = Move(lease.Value());
    return Result<bool>::Success(true);
}

const FieldSchema* FindSeedField(const TypeLease& lease, const Guid& id) noexcept {
    for (const FieldSchema& field : lease.Schema().fields) {
        if (field.id == id) {
            return &field;
        }
    }

    return nullptr;
}

// 클래스가 바뀌어 이제 그 자리가 없다는 오류인지다.
bool IsGoneField(ErrorCode error) noexcept {
    return error == ErrorCode::NotFound || error == ErrorCode::TypeMismatch;
}

Result<void> SeedValue(const SeedNode& node, const PrefabValueOverride& value,
                       PrefabExplicitOverrides& marks) noexcept {
    const Span<const Guid> unit = value.path.View();
    const FieldSchema* field = unit.IsEmpty() ? nullptr : FindSeedField(node.lease, unit[0]);
    if (field == nullptr || unit.Size() > MaxPropertyPathSteps ||
        (unit.Size() == 1 && IsPrefabKeyField(*field))) {
        return Result<void>::Success();
    }

    PathStep steps[MaxPropertyPathSteps];
    for (usize index = 0; index < unit.Size(); ++index) {
        steps[index].fieldId = unit[index];
    }

    auto added = marks.Add(node.address, node.lease, Span<const PathStep>(steps, unit.Size()));
    return !added && IsGoneField(added.Error()) ? Result<void>::Success() : Move(added);
}

Result<void> SeedKey(const SeedNode& node, const PrefabKeyOverride& entry,
                     PrefabExplicitOverrides& marks) noexcept {
    // 명시 key는 최상위 key 단위 필드에만 있다.
    const FieldSchema* field =
        entry.path.Size() == 1 ? FindSeedField(node.lease, entry.path[0]) : nullptr;
    if (field == nullptr || !IsPrefabKeyField(*field)) {
        return Result<void>::Success();
    }

    const PathKey key{static_cast<ValueKind>(entry.keyKind), entry.key.View()};
    auto added = marks.AddKey(node.address, node.lease, entry.path[0], key);
    return !added && IsGoneField(added.Error()) ? Result<void>::Success() : Move(added);
}

} // namespace

Result<void> SeedPrefabExplicitOverrides(PrefabWorld& prefabs, const PrefabInstanceRecord& record,
                                         PrefabExplicitOverrides& marks) noexcept {
    const PrefabOverrideSet& set = record.overrides;
    SeedNode node(marks.GetAllocator());
    // 항목은 주소 순이라 같은 노드가 이어진다.
    uint32 resolved = 0;
    bool usable = false;
    auto resolve = [&](uint32 number) noexcept -> Result<bool> {
        if (number == resolved) {
            return Result<bool>::Success(usable);
        }

        auto found = ResolveSeedNode(prefabs, record, number, node);
        if (found) {
            resolved = number;
            usable = found.Value();
        }

        return found;
    };

    for (usize index = 0; index < set.values.Size(); ++index) {
        if (IsUnapplied(record, PrefabOverrideEntryKind::Value, index)) {
            continue;
        }

        auto live = resolve(set.values[index].address);
        if (!live) {
            return Result<void>::Failure(live.Error());
        }

        if (!live.Value()) {
            continue;
        }

        if (auto seeded = SeedValue(node, set.values[index], marks); !seeded) {
            return seeded;
        }
    }

    for (usize index = 0; index < set.keys.Size(); ++index) {
        if (IsUnapplied(record, PrefabOverrideEntryKind::Key, index)) {
            continue;
        }

        auto live = resolve(set.keys[index].address);
        if (!live) {
            return Result<void>::Failure(live.Error());
        }

        if (!live.Value()) {
            continue;
        }

        if (auto seeded = SeedKey(node, set.keys[index], marks); !seeded) {
            return seeded;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks

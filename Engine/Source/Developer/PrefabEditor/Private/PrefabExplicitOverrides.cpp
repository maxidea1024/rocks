#include <Object/DetachedPath.h>
#include <Object/FieldValueSame.h>
#include <Object/NameField.h>
#include <Object/ObjectAccessContext.h>
#include <Platform/Fatal.h>
#include <Prefab/PrefabAlias.h>
#include <Prefab/PrefabArchetype.h>
#include <Prefab/PrefabLimits.h>
#include <Prefab/PrefabOverride.h>
#include <Prefab/PrefabSpawn.h>
#include <PrefabEditor/PrefabExplicitOverrides.h>
#include <World/Actor.generated.h>

// 명시 override 집합과 key 추출이다(Docs/Design/Prefab/10-Pf4Override.ko.md 13.8.1절 PF4e2).
namespace rocks {

namespace {

// 접두 별칭 옛 경로 모으기 문맥이다(ApplyAliases — 옛 경로를 flat에 이어 붙이고 시작 칸을
// starts에).
struct ExplicitAliasPaths {
    Array<Guid>* flat = nullptr;
    Array<uint32>* starts = nullptr;
};

// VisitPrefabAliasSources 방문 함수다(옛 경로를 모은다).
Result<void> CollectExplicitAliasPath(Span<const Guid> oldPath, void* user) noexcept {
    auto& paths = *static_cast<ExplicitAliasPaths*>(user);
    if (!paths.starts->TryPushBack(static_cast<uint32>(paths.flat->Size())) ||
        !paths.flat->TryAppend(oldPath)) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    return Result<void>::Success();
}

// 명시 override가 될 수 없는 필드 플래그다(spawn이 정하는 복제 제외 — P4-D10, Transient — override
// 단위가 아니다).
constexpr uint32 ExplicitRejectedFlags =
    PrefabSpawnSkippedFlags | static_cast<uint32>(FieldFlags::Transient);

const FieldSchema* FindExplicitField(const TypeSchema& schema, const Guid& id) noexcept {
    for (const FieldSchema& field : schema.fields) {
        if (field.id == id) {
            return &field;
        }
    }

    return nullptr;
}

// Actor entityGuid 필드 ID다. 생성 스키마라 늘 있다 — 없으면 Fatal(spawn이 정하는 필드 거부가
// 조용히 꺼지지 않게).
Guid ActorEntityGuidField() noexcept {
    for (const FieldSchema& field : GeneratedType<Actor>::Schema().fields) {
        const Span<const char> effective = field.toolName.IsEmpty() ? field.name : field.toolName;
        if (StringView(effective.Data(), effective.Size()) == "entityGuid") {
            return field.id;
        }
    }

    platform::Fatal("Prefab explicit overrides: Actor entityGuid missing from generated schema");
}

int CompareExplicitBytes(Span<const uint8> left, Span<const uint8> right) noexcept {
    const usize count = left.Size() < right.Size() ? left.Size() : right.Size();
    for (usize index = 0; index < count; ++index) {
        if (left[index] != right[index]) {
            return left[index] < right[index] ? -1 : 1;
        }
    }

    if (left.Size() == right.Size()) {
        return 0;
    }

    return left.Size() < right.Size() ? -1 : 1;
}

// (field, keyKind, key byte) 순에서 key가 들어갈 자리다.
usize ExplicitKeyPosition(Span<const PrefabExplicitKey> keys, const Guid& field, uint32 kind,
                          Span<const uint8> wire, bool& found) noexcept {
    found = false;
    usize low = 0;
    usize high = keys.Size();
    while (low < high) {
        const usize middle = low + (high - low) / 2;
        const PrefabExplicitKey& key = keys[middle];
        int order = 0;
        if (!(key.field == field)) {
            order = GuidLess(key.field, field) ? -1 : 1;
        } else if (key.keyKind != kind) {
            order = key.keyKind < kind ? -1 : 1;
        } else {
            order = CompareExplicitBytes(key.key.View(), wire);
        }

        if (order == 0) {
            found = true;
            return middle;
        }

        if (order < 0) {
            low = middle + 1;
        } else {
            high = middle;
        }
    }

    return low;
}

// 명시 key의 정렬 순서다(field, keyKind, key byte).
int CompareExplicitKeys(const PrefabExplicitKey& left, const PrefabExplicitKey& right) noexcept {
    if (!(left.field == right.field)) {
        return GuidLess(left.field, right.field) ? -1 : 1;
    }

    if (left.keyKind != right.keyKind) {
        return left.keyKind < right.keyKind ? -1 : 1;
    }

    return CompareExplicitBytes(left.key.View(), right.key.View());
}

// key의 사본을 out 끝에 더한다. 오류: 할당 실패.
Result<void> AppendExplicitKeyCopy(const PrefabExplicitKey& key,
                                   Array<PrefabExplicitKey>& out) noexcept {
    PrefabExplicitKey copy(out.GetAllocator());
    copy.field = key.field;
    copy.keyKind = key.keyKind;
    if (auto copied = copy.key.TryAppend(key.key.View()); !copied) {
        return copied;
    }

    return out.TryPushBack(Move(copy));
}

// left에 있고 right에 없는 표지를 out에 더한다. 둘 다 정렬돼 있어 나란히 한 번 걷는다.
Result<void> AppendExplicitDifference(const PrefabExplicitNode& left,
                                      const PrefabExplicitNode& right,
                                      PrefabExplicitNode& out) noexcept {
    for (usize index = 0; index < left.units.Count(); ++index) {
        const Span<const Guid> unit = left.units.At(index);
        if (right.units.Contains(unit)) {
            continue;
        }

        if (auto added = out.units.Add(unit); !added) {
            return added;
        }
    }

    usize at = 0;
    for (const PrefabExplicitKey& key : left.keys) {
        while (at < right.keys.Size() && CompareExplicitKeys(right.keys[at], key) < 0) {
            ++at;
        }

        if (at < right.keys.Size() && CompareExplicitKeys(right.keys[at], key) == 0) {
            continue;
        }

        if (auto added = AppendExplicitKeyCopy(key, out.keys); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

// field가 명시 key를 받는 필드인지다(최상위 key 단위 필드 — 복제 제외·Transient 아님).
bool ExplicitKeyField(const FieldSchema& field) noexcept {
    return IsPrefabKeyField(field) && (field.flags & ExplicitRejectedFlags) == 0;
}

ValueKind ExplicitKeyKind(const FieldSchema& field) noexcept {
    return field.value.kind == ValueKind::Set ? field.element.kind : field.key.kind;
}

// 경로 키로 읽은 값(PathReadKeys)을 정규형 byte로 out에 붙인다(Name은 표시 문자열 — 저장 wire와
// 같다).
Result<void> AppendExplicitKey(NamePool* names, Allocator& scratch, const FieldValue& value,
                               Array<uint8>& out) noexcept {
    PathKeyValue key;
    key.kind = value.kind;
    switch (value.kind) {
    case ValueKind::Bool:
        key.boolean = value.boolean;
        break;
    case ValueKind::UInt8:
    case ValueKind::UInt16:
    case ValueKind::UInt32:
    case ValueKind::UInt64:
        key.unsignedInteger = value.unsignedInteger;
        break;
    case ValueKind::Int8:
    case ValueKind::Int16:
    case ValueKind::Int32:
    case ValueKind::Int64:
    case ValueKind::Enum:
        key.signedInteger = value.signedInteger;
        break;
    case ValueKind::Guid:
    case ValueKind::AssetId:
    case ValueKind::ClassReference:
        key.guid = value.guid;
        break;
    case ValueKind::Digest256:
        key.digest = value.digest;
        break;
    case ValueKind::Utf8String:
        key.text = value.string.View();
        break;
    case ValueKind::SoftObjectReference:
        key.guid = value.guid;
        key.text = value.string.View();
        break;
    case ValueKind::Name: {
        auto display = AcquireNameFieldText(names, value.name, scratch);
        if (!display) {
            return Result<void>::Failure(display.Error());
        }

        key.text = display.Value().View();
        return AppendPathKey(key, out);
    }
    default:
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return AppendPathKey(key, out);
}

// key 목록 하나(키 정규형 byte와 원래 위치)다.
struct ExplicitKeyRow {
    explicit ExplicitKeyRow(Allocator& allocator) noexcept : wire(allocator) {
    }

    Array<uint8> wire;
    usize index = 0;
};

Result<void> BuildExplicitRows(NamePool* names, Allocator& allocator, const Array<FieldValue>& keys,
                               Array<ExplicitKeyRow>& rows) noexcept {
    if (auto reserved = rows.TryReserve(keys.Size()); !reserved) {
        return reserved;
    }

    for (usize index = 0; index < keys.Size(); ++index) {
        ExplicitKeyRow row(allocator);
        row.index = index;
        if (auto made = AppendExplicitKey(names, allocator, keys[index], row.wire); !made) {
            return made;
        }

        if (auto pushed = rows.TryPushBack(Move(row)); !pushed) {
            return pushed;
        }
    }

    rows.Sort([](const ExplicitKeyRow& left, const ExplicitKeyRow& right) noexcept {
        return CompareExplicitBytes(left.wire.View(), right.wire.View()) < 0;
    });
    return Result<void>::Success();
}

} // namespace

PrefabNodeRef::PrefabNodeRef(const PrefabNodeAddress& address) noexcept
    : instancePath(address.instancePath.View()), node(address.node) {
}

PrefabExplicitOverrides::PrefabExplicitOverrides(Allocator& allocator) noexcept
    : allocator_(&allocator), nodes_(allocator) {
}

bool PrefabExplicitOverrides::KeyOf(PrefabNodeRef node, Guid& key) noexcept {
    if (node.node == Guid{} || node.instancePath.Size() > MaxPrefabNestingDepth) {
        return false;
    }

    for (const Guid& step : node.instancePath) {
        if (step == Guid{}) {
            return false;
        }
    }

    key = DerivePrefabAddressEntity(node.instancePath, node.node);
    return true;
}

Result<PrefabExplicitNode*> PrefabExplicitOverrides::Acquire(const Guid& node) noexcept {
    Allocator& allocator = *allocator_;
    auto entry = nodes_.FindOrAddWith(Guid(node), [&]() noexcept {
        return Result<PrefabExplicitNode>::Success(PrefabExplicitNode(allocator));
    });
    if (!entry) {
        return Result<PrefabExplicitNode*>::Failure(entry.Error());
    }

    return Result<PrefabExplicitNode*>::Success(entry.Value().value);
}

void PrefabExplicitOverrides::Trim(const Guid& node) noexcept {
    const PrefabExplicitNode* entry = nodes_.Find(node);
    if (entry != nullptr && entry->units.IsEmpty() && entry->keys.IsEmpty()) {
        (void)nodes_.Erase(node);
    }
}

Result<void> PrefabExplicitOverrides::Add(PrefabNodeRef address, const TypeLease& lease,
                                          Span<const PathStep> path) noexcept {
    Guid node;
    if (!KeyOf(address, node)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    OverrideSet normalized(*allocator_);
    if (auto added = AddOverrideUnits(lease, path, normalized); !added) {
        return added;
    }

    const TypeSchema& schema = lease.Schema();
    const bool actor = lease.IsNativeA(NativeTypeKey<Actor>());
    const Guid entityGuid = actor ? ActorEntityGuidField() : Guid{};
    for (usize index = 0; index < normalized.Count(); ++index) {
        const Span<const Guid> unit = normalized.At(index);
        const FieldSchema* field = FindExplicitField(schema, unit[0]);
        if (field == nullptr) {
            return Result<void>::Failure(ErrorCode::NotFound);
        }

        // key 단위 필드는 key로만, 소유 목록·spawn이 정하는 필드·Event는 override가 아니다.
        if ((unit.Size() == 1 && IsPrefabKeyField(*field)) ||
            field->id == schema.subobjectListField || (field->flags & ExplicitRejectedFlags) != 0 ||
            IsEventField(*field) || (actor && field->id == entityGuid)) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    auto entry = Acquire(node);
    if (!entry) {
        return Result<void>::Failure(entry.Error());
    }

    OverrideSet& units = entry.Value()->units;
    if (auto reserved = units.TryReserve(normalized.Count(), normalized.IdCount()); !reserved) {
        Trim(node);
        return reserved;
    }

    for (usize index = 0; index < normalized.Count(); ++index) {
        // 예약했으므로 실패하지 않는다.
        (void)units.Add(normalized.At(index));
    }

    return Result<void>::Success();
}

Result<void> PrefabExplicitOverrides::Remove(PrefabNodeRef address, const TypeLease& lease,
                                             Span<const PathStep> path) noexcept {
    Guid node;
    PrefabExplicitNode* entry = KeyOf(address, node) ? nodes_.Find(node) : nullptr;
    if (entry == nullptr) {
        return Result<void>::Success();
    }

    auto removed = RemoveOverrideUnits(lease, path, entry->units);
    Trim(node);
    return removed;
}

void PrefabExplicitOverrides::RemoveUnder(PrefabNodeRef address, Span<const Guid> unit) noexcept {
    Guid node;
    PrefabExplicitNode* entry = KeyOf(address, node) ? nodes_.Find(node) : nullptr;
    if (entry == nullptr || unit.IsEmpty()) {
        return;
    }

    entry->units.RemoveUnder(unit);
    Trim(node);
}

Result<bool> PrefabExplicitOverrides::IsMarked(PrefabNodeRef address, const TypeLease& lease,
                                               Span<const PathStep> path) const noexcept {
    OverrideSet normalized(*allocator_);
    if (auto added = AddOverrideUnits(lease, path, normalized); !added) {
        return Result<bool>::Failure(added.Error());
    }

    const OverrideSet* units = Units(address);
    for (usize index = 0; units != nullptr && index < normalized.Count(); ++index) {
        if (units->Contains(normalized.At(index))) {
            return Result<bool>::Success(true);
        }
    }

    if (path.Size() == 1) {
        for (const PrefabExplicitKey& key : Keys(address)) {
            if (key.field == path[0].fieldId) {
                return Result<bool>::Success(true);
            }
        }
    }

    return Result<bool>::Success(false);
}

Result<void> PrefabExplicitOverrides::Unmark(PrefabNodeRef address, const TypeLease& lease,
                                             Span<const PathStep> path) noexcept {
    Guid node;
    PrefabExplicitNode* entry = KeyOf(address, node) ? nodes_.Find(node) : nullptr;
    if (entry == nullptr) {
        return Result<void>::Success();
    }

    if (auto removed = RemoveOverrideUnits(lease, path, entry->units); !removed) {
        return removed;
    }

    if (path.Size() == 1) {
        for (usize index = entry->keys.Size(); index-- > 0;) {
            if (entry->keys[index].field == path[0].fieldId) {
                (void)entry->keys.TryRemoveAt(index);
            }
        }
    }

    Trim(node);
    return Result<void>::Success();
}

Result<void> PrefabExplicitOverrides::AddKey(PrefabNodeRef node, const TypeLease& lease,
                                             const Guid& field, const PathKey& key) noexcept {
    return AddKeys(node, lease, field, Span<const PathKey>(&key, 1));
}

Result<void> PrefabExplicitOverrides::AddKeys(PrefabNodeRef address, const TypeLease& lease,
                                              const Guid& field,
                                              Span<const PathKey> keys) noexcept {
    Guid node;
    if (!KeyOf(address, node)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const FieldSchema* schema = FindExplicitField(lease.Schema(), field);
    if (schema == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    if (!ExplicitKeyField(*schema)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const ValueKind expected = ExplicitKeyKind(*schema);
    for (const PathKey& key : keys) {
        if (key.kind != expected) {
            return Result<void>::Failure(ErrorCode::TypeMismatch);
        }

        if (auto canonical = ReadPathKey(key); !canonical) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    if (keys.IsEmpty()) {
        return Result<void>::Success();
    }

    // 새 key를 byte 순으로 복사하고(겹침 제거) 기존 목록과 한 번에 병합한다 — key마다 정렬 배열에
    // 넣으면 큰 Map 통째 대입이 제곱 이동이 된다(리뷰). 할당을 모두 먼저 해서 실패하면 그대로다.
    Allocator& allocator = *allocator_;
    const uint32 kind = static_cast<uint32>(expected);
    Array<PrefabExplicitKey> fresh(allocator);
    if (auto reserved = fresh.TryReserve(keys.Size()); !reserved) {
        return reserved;
    }

    for (const PathKey& key : keys) {
        PrefabExplicitKey copy(allocator);
        copy.field = field;
        copy.keyKind = kind;
        if (auto copied = copy.key.TryAppend(key.wire); !copied) {
            return copied;
        }

        (void)fresh.TryPushBack(Move(copy));
    }

    fresh.Sort([](const PrefabExplicitKey& left, const PrefabExplicitKey& right) noexcept {
        return CompareExplicitBytes(left.key.View(), right.key.View()) < 0;
    });
    auto entry = Acquire(node);
    if (!entry) {
        return Result<void>::Failure(entry.Error());
    }

    Array<PrefabExplicitKey>& existing = entry.Value()->keys;
    Array<PrefabExplicitKey> merged(allocator);
    if (auto reserved = merged.TryReserve(existing.Size() + fresh.Size()); !reserved) {
        Trim(node);
        return reserved;
    }

    // 예약했으므로 아래 TryPushBack은 실패하지 않는다.
    usize left = 0;
    usize right = 0;
    while (left < existing.Size() || right < fresh.Size()) {
        int order = 0;
        if (left == existing.Size()) {
            order = 1;
        } else if (right == fresh.Size()) {
            order = -1;
        } else {
            const PrefabExplicitKey& old = existing[left];
            if (!(old.field == field)) {
                order = GuidLess(old.field, field) ? -1 : 1;
            } else if (old.keyKind != kind) {
                order = old.keyKind < kind ? -1 : 1;
            } else {
                order = CompareExplicitBytes(old.key.View(), fresh[right].key.View());
            }
        }

        if (order < 0) {
            (void)merged.TryPushBack(Move(existing[left++]));
        } else if (order > 0) {
            (void)merged.TryPushBack(Move(fresh[right++]));
            // 같은 key가 여러 번 왔으면 하나만 둔다.
            const Span<const uint8> wire = merged[merged.Size() - 1].key.View();
            while (right < fresh.Size() &&
                   CompareExplicitBytes(fresh[right].key.View(), wire) == 0) {
                ++right;
            }
        } else {
            ++right;
        }
    }

    existing = Move(merged);
    return Result<void>::Success();
}

void PrefabExplicitOverrides::RemoveKey(PrefabNodeRef address, const Guid& field,
                                        const PathKey& key) noexcept {
    Guid node;
    PrefabExplicitNode* entry = KeyOf(address, node) ? nodes_.Find(node) : nullptr;
    if (entry == nullptr) {
        return;
    }

    bool found = false;
    const usize position = ExplicitKeyPosition(entry->keys.View(), field,
                                               static_cast<uint32>(key.kind), key.wire, found);
    if (found) {
        (void)entry->keys.TryRemoveAt(position);
        Trim(node);
    }
}

void PrefabExplicitOverrides::Forget(PrefabNodeRef address) noexcept {
    Guid node;
    if (KeyOf(address, node)) {
        (void)nodes_.Erase(node);
    }
}

Result<void> PrefabExplicitOverrides::ApplyAliases(const PrefabArchetype& archetype) noexcept {
    if (nodes_.IsEmpty()) {
        return Result<void>::Success();
    }

    Allocator& allocator = *allocator_;
    Array<Guid> flat(allocator);
    Array<uint32> starts(allocator);
    ExplicitAliasPaths paths{&flat, &starts};
    // 모은 옛 경로 [first, last)를 node로 옮긴다(starts는 끝 칸 하나를 더 가진다).
    auto moveCollected = [&](usize first, usize last, uint32 node) noexcept -> Result<void> {
        for (usize at = first; at < last; ++at) {
            const Span<const Guid> old(flat.Data() + starts[at], starts[at + 1] - starts[at]);
            if (auto moved = MoveIfResolves(archetype, old, node); !moved) {
                return moved;
            }
        }

        return Result<void>::Success();
    };
    for (const PrefabArchetypeAlias& alias : archetype.Aliases()) {
        if (auto moved = MoveIfMarked(
                DerivePrefabAddressEntity(alias.from.instancePath.View(), alias.from.node),
                archetype.NodeKey(alias.node));
            !moved) {
            return moved;
        }

        // 노드 별칭 from 경로로 풀리는 더 옛 경로(접두 별칭 — M'을 뒤에 완전히 풂).
        flat.Clear();
        starts.Clear();
        if (auto visited = VisitPrefabAliasSources(archetype, alias.from.instancePath.View(),
                                                   &CollectExplicitAliasPath, &paths);
            !visited) {
            return visited;
        }

        const usize count = starts.Size();
        if (!starts.TryPushBack(static_cast<uint32>(flat.Size()))) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        // 노드 별칭 from 주소는 그 노드로 풀리므로 넓힌 옛 주소의 node도 from 노드다.
        for (usize at = 0; at < count; ++at) {
            const Span<const Guid> old(flat.Data() + starts[at], starts[at + 1] - starts[at]);
            const Guid key = DerivePrefabAddressEntity(old, alias.from.node);
            if (nodes_.Find(key) == nullptr) {
                continue;
            }

            auto found = archetype.FindNode(old, alias.from.node);
            if (found && found.Value() == alias.node) {
                if (auto moved = MoveIfMarked(key, archetype.NodeKey(alias.node)); !moved) {
                    return moved;
                }
            }
        }
    }

    if (archetype.PathAliases().IsEmpty()) {
        return Result<void>::Success();
    }

    // 경로 행마다 옛 경로를 한 번만 넓힌다(노드는 행을 공유한다).
    const Span<const PrefabArchetypePath> rows = archetype.Paths();
    Array<uint32> rowFirst(allocator);
    flat.Clear();
    starts.Clear();
    if (!rowFirst.TryReserve(rows.Size() + 1)) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    for (const PrefabArchetypePath& row : rows) {
        (void)rowFirst.TryPushBack(static_cast<uint32>(starts.Size()));
        if (auto visited = VisitPrefabAliasSources(archetype, row.path.View(),
                                                   &CollectExplicitAliasPath, &paths);
            !visited) {
            return visited;
        }
    }

    (void)rowFirst.TryPushBack(static_cast<uint32>(starts.Size()));
    if (starts.IsEmpty()) {
        return Result<void>::Success();
    }

    if (!starts.TryPushBack(static_cast<uint32>(flat.Size()))) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    for (uint32 node = 0; node < archetype.NodeCount(); ++node) {
        const uint32 row = archetype.NodePaths()[node];
        if (auto moved = moveCollected(rowFirst[row], rowFirst[row + 1], node); !moved) {
            return moved;
        }
    }

    return Result<void>::Success();
}

Result<void> PrefabExplicitOverrides::MoveIfMarked(const Guid& from, const Guid& to) noexcept {
    if (from == to || nodes_.Find(from) == nullptr) {
        return Result<void>::Success();
    }

    return MoveEntry(from, to);
}

Result<void> PrefabExplicitOverrides::MoveIfResolves(const PrefabArchetype& archetype,
                                                     Span<const Guid> oldPath,
                                                     uint32 node) noexcept {
    const Guid nodeGuid = archetype.NodeInfo()[node].node;
    const Guid key = DerivePrefabAddressEntity(oldPath, nodeGuid);
    if (nodes_.Find(key) == nullptr) {
        return Result<void>::Success();
    }

    auto found = archetype.FindNode(oldPath, nodeGuid);
    if (!found || found.Value() != node) {
        return Result<void>::Success();
    }

    return MoveIfMarked(key, archetype.NodeKey(node));
}

Result<void> PrefabExplicitOverrides::MoveEntry(const Guid& from, const Guid& to) noexcept {
    Allocator& allocator = *allocator_;
    PrefabExplicitNode* target = nodes_.Find(to);
    if (target == nullptr) {
        // 대상 자리를 먼저 만든다(재해시가 원본 포인터를 무효로 하므로 뒤에 다시 찾는다).
        auto made = Acquire(to);
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        PrefabExplicitNode* source = nodes_.Find(from);
        *made.Value() = Move(*source);
        (void)nodes_.Erase(from);
        return Result<void>::Success();
    }

    const PrefabExplicitNode& source = *nodes_.Find(from);
    // 합친 단위와 key를 먼저 만든다(할당이 모두 끝난 뒤에 바꾼다).
    OverrideSet units(allocator);
    if (auto assigned = units.TryAssign(target->units); !assigned) {
        return assigned;
    }

    if (auto reserved = units.TryReserve(source.units.Count(), source.units.IdCount()); !reserved) {
        return reserved;
    }

    for (usize index = 0; index < source.units.Count(); ++index) {
        // 예약했으므로 실패하지 않는다.
        (void)units.Add(source.units.At(index));
    }

    Array<PrefabExplicitKey> keys(allocator);
    if (auto reserved = keys.TryReserve(target->keys.Size() + source.keys.Size()); !reserved) {
        return reserved;
    }

    usize left = 0;
    usize right = 0;
    while (left < target->keys.Size() || right < source.keys.Size()) {
        int compared = 0;
        if (left == target->keys.Size()) {
            compared = 1;
        } else if (right == source.keys.Size()) {
            compared = -1;
        } else {
            compared = CompareExplicitKeys(target->keys[left], source.keys[right]);
        }

        Result<void> pushed =
            AppendExplicitKeyCopy(compared <= 0 ? target->keys[left] : source.keys[right], keys);
        if (!pushed) {
            return pushed;
        }

        left += compared <= 0 ? 1 : 0;
        right += compared >= 0 ? 1 : 0;
    }

    target->units = Move(units);
    target->keys = Move(keys);
    (void)nodes_.Erase(from);
    return Result<void>::Success();
}

Result<void> PrefabExplicitOverrides::CopyNode(PrefabNodeRef address,
                                               PrefabExplicitNode& out) const noexcept {
    out.units = OverrideSet(*allocator_);
    out.keys.Clear();
    Guid node;
    const PrefabExplicitNode* entry = KeyOf(address, node) ? nodes_.Find(node) : nullptr;
    if (entry == nullptr) {
        return Result<void>::Success();
    }

    PrefabExplicitNode copy(*allocator_);
    if (auto assigned = copy.units.TryAssign(entry->units); !assigned) {
        return assigned;
    }

    for (const PrefabExplicitKey& key : entry->keys) {
        if (auto added = AppendExplicitKeyCopy(key, copy.keys); !added) {
            return added;
        }
    }

    out = Move(copy);
    return Result<void>::Success();
}

Result<void> PrefabExplicitOverrides::ChangeNode(PrefabNodeRef address,
                                                 const PrefabExplicitNode& add,
                                                 const PrefabExplicitNode& remove) noexcept {
    Guid node;
    if (!KeyOf(address, node)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 바뀐 뒤의 항목을 따로 만들고 할당이 모두 끝난 뒤에 바꾼다.
    Allocator& allocator = *allocator_;
    PrefabExplicitNode next(allocator);
    const PrefabExplicitNode empty(allocator);
    const PrefabExplicitNode* found = nodes_.Find(node);
    const PrefabExplicitNode& current = found != nullptr ? *found : empty;
    if (auto assigned = next.units.TryAssign(current.units); !assigned) {
        return assigned;
    }

    for (usize index = 0; index < remove.units.Count(); ++index) {
        next.units.Remove(remove.units.At(index));
    }

    for (usize index = 0; index < add.units.Count(); ++index) {
        if (auto added = next.units.Add(add.units.At(index)); !added) {
            return added;
        }
    }

    // 세 목록 모두 정렬돼 있다. 더하는 것이 빼는 것보다 먼저다.
    usize left = 0;
    usize right = 0;
    usize dropped = 0;
    while (left < current.keys.Size() || right < add.keys.Size()) {
        int compared = 0;
        if (left == current.keys.Size()) {
            compared = 1;
        } else if (right == add.keys.Size()) {
            compared = -1;
        } else {
            compared = CompareExplicitKeys(current.keys[left], add.keys[right]);
        }

        const PrefabExplicitKey& key = compared < 0 ? current.keys[left] : add.keys[right];
        while (dropped < remove.keys.Size() && CompareExplicitKeys(remove.keys[dropped], key) < 0) {
            ++dropped;
        }

        const bool removed = compared < 0 && dropped < remove.keys.Size() &&
                             CompareExplicitKeys(remove.keys[dropped], key) == 0;
        if (!removed) {
            if (auto added = AppendExplicitKeyCopy(key, next.keys); !added) {
                return added;
            }
        }

        left += compared <= 0 ? 1 : 0;
        right += compared >= 0 ? 1 : 0;
    }

    if (next.IsEmpty()) {
        (void)nodes_.Erase(node);
        return Result<void>::Success();
    }

    auto entry = Acquire(node);
    if (!entry) {
        return Result<void>::Failure(entry.Error());
    }

    *entry.Value() = Move(next);
    return Result<void>::Success();
}

const OverrideSet* PrefabExplicitOverrides::Units(PrefabNodeRef address) const noexcept {
    Guid node;
    const PrefabExplicitNode* entry = KeyOf(address, node) ? nodes_.Find(node) : nullptr;
    return entry != nullptr && !entry->units.IsEmpty() ? &entry->units : nullptr;
}

Span<const PrefabExplicitKey> PrefabExplicitOverrides::Keys(PrefabNodeRef address) const noexcept {
    Guid node;
    const PrefabExplicitNode* entry = KeyOf(address, node) ? nodes_.Find(node) : nullptr;
    return entry != nullptr ? entry->keys.View() : Span<const PrefabExplicitKey>();
}

Result<void> DiffPrefabExplicitNodes(const PrefabExplicitNode& before,
                                     const PrefabExplicitNode& after,
                                     PrefabExplicitChange& out) noexcept {
    Allocator& allocator = out.added.keys.GetAllocator();
    out = PrefabExplicitChange(allocator);
    PrefabExplicitChange change(allocator);
    if (auto added = AppendExplicitDifference(after, before, change.added); !added) {
        return added;
    }

    if (auto removed = AppendExplicitDifference(before, after, change.removed); !removed) {
        return removed;
    }

    out = Move(change);
    return Result<void>::Success();
}

Result<void> RecordPrefabKeyChanges(PrefabExplicitOverrides& explicitOverrides, PrefabNodeRef node,
                                    ObjectRegistry& registry, const ObjectAccessContext& access,
                                    ObjectHandle object, PropertyPath unit,
                                    DetachedValue& before) noexcept {
    if (unit.steps.Size() != 1 || unit.steps[0].selector != PathSelector::None) {
        return Result<void>::Success();
    }

    auto lease = registry.AcquireType(access, object);
    if (!lease) {
        return Result<void>::Failure(lease.Error());
    }

    const FieldSchema* field = FindExplicitField(lease.Value().Schema(), unit.steps[0].fieldId);
    if (field == nullptr || !ExplicitKeyField(*field)) {
        return Result<void>::Success();
    }

    Allocator& allocator = explicitOverrides.GetAllocator();
    Array<FieldValue> oldKeys(allocator);
    if (auto read = PathReadKeys(registry, access, PathTarget::Value(before), unit, oldKeys);
        !read) {
        return read;
    }

    Array<FieldValue> newKeys(allocator);
    if (auto read = PathReadKeys(registry, access, PathTarget(object), unit, newKeys); !read) {
        return read;
    }

    NamePool* names = registry.Names();
    Array<ExplicitKeyRow> oldRows(allocator);
    if (auto built = BuildExplicitRows(names, allocator, oldKeys, oldRows); !built) {
        return built;
    }

    Array<ExplicitKeyRow> newRows(allocator);
    if (auto built = BuildExplicitRows(names, allocator, newKeys, newRows); !built) {
        return built;
    }

    const ValueKind kind = ExplicitKeyKind(*field);
    const bool map = field->value.kind == ValueKind::Map;
    // 바뀐 key는 byte 순으로 모아 한 번에 병합한다(AddKeys).
    Array<PathKey> changed(allocator);
    auto record = [&](Span<const uint8> wire) noexcept {
        return changed.TryPushBack(PathKey{kind, wire});
    };

    // Map 값 비교: key 단계 경로로 양쪽 값을 읽는다(key 단위 Map의 값은 단일 값이다).
    auto valueChanged = [&](Span<const uint8> wire, bool& differs) noexcept -> Result<void> {
        const PathStep steps[] = {{field->id, 0, PathSelector::Key}};
        const PathKey keys[] = {{kind, wire}};
        const PropertyPath path{steps, keys};
        FieldValue oldValue(allocator);
        if (auto read = PathRead(registry, access, PathTarget::Value(before), path, oldValue);
            !read) {
            return read;
        }

        FieldValue newValue(allocator);
        if (auto read = PathRead(registry, access, PathTarget(object), path, newValue); !read) {
            return read;
        }

        differs = !SameFieldValue(oldValue, newValue);
        return Result<void>::Success();
    };

    usize left = 0;
    usize right = 0;
    while (left < oldRows.Size() || right < newRows.Size()) {
        int order = 0;
        if (left == oldRows.Size()) {
            order = 1;
        } else if (right == newRows.Size()) {
            order = -1;
        } else {
            order = CompareExplicitBytes(oldRows[left].wire.View(), newRows[right].wire.View());
        }

        if (order < 0) {
            if (auto added = record(oldRows[left++].wire.View()); !added) {
                return added;
            }
        } else if (order > 0) {
            if (auto added = record(newRows[right++].wire.View()); !added) {
                return added;
            }
        } else {
            const Span<const uint8> wire = newRows[right].wire.View();
            ++left;
            ++right;
            if (!map) {
                continue;
            }

            bool differs = false;
            if (auto compared = valueChanged(wire, differs); !compared) {
                return compared;
            }

            if (differs) {
                if (auto added = record(wire); !added) {
                    return added;
                }
            }
        }
    }

    return explicitOverrides.AddKeys(node, lease.Value(), field->id, changed.View());
}

} // namespace rocks

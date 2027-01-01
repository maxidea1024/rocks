#include "PrefabOverrideOrder.h"
#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Base/Guid.h>
#include <Core/Algorithms.h>
#include <Meta/PropertyPathSchema.h>
#include <Meta/TypeSchema.h>
#include <Object/PathKey.h>
#include <Prefab/PrefabLimits.h>
#include <Prefab/PrefabOverride.h>
#include <Serialization/Record.h>

// 프리팹 override 집합의 형식 검증이다(Docs/Design/Prefab/10-Pf4Override.ko.md 13.3절 PF4c).
namespace rocks {

namespace {

// 내용 byte 합의 칸 크기다(Guid·U32·bool·enum).
constexpr usize OverrideGuidBytes = sizeof(Guid);
constexpr usize OverrideU32Bytes = sizeof(uint32);
constexpr usize OverrideByteBytes = 1;
// 추가 노드 transform의 byte다(회전 4·이동 3·scale 3 double).
constexpr usize OverrideTransformBytes = 10 * sizeof(double);

// 검증 실패의 종류다.
enum class OverrideFailure : uint8 {
    Limit,
    Malformed,
    DuplicateNode
};

// 알려진 WireType인지다. default를 두지 않아 새 WireType을 더하면 컴파일러가 이 자리를 알린다.
bool KnownOverrideWire(uint32 wire) noexcept {
    switch (static_cast<WireType>(wire)) {
    case WireType::Bool:
    case WireType::U32:
    case WireType::U64:
    case WireType::I64:
    case WireType::F32:
    case WireType::F64:
    case WireType::Guid:
    case WireType::String:
    case WireType::Bytes:
    case WireType::Record:
    case WireType::RecordList:
    case WireType::SoftObjectReference:
    case WireType::ValueArray:
    case WireType::Optional:
    case WireType::Set:
    case WireType::Map:
    case WireType::InstancedStruct:
    case WireType::Text:
    case WireType::PropertyBag:
        return true;
    // 덮어쓴 값은 묶어 저장하지 않는다(Docs/Design/PackedStructArray.ko.md 6.2절).
    case WireType::PackedRecords:
        return false;
    }

    return false;
}

// Guid 사슬 사전 순 비교다(-1·0·1).
int CompareOverridePath(Span<const Guid> left, Span<const Guid> right) noexcept {
    const usize shared = left.Size() < right.Size() ? left.Size() : right.Size();
    for (usize index = 0; index < shared; ++index) {
        if (GuidLess(left[index], right[index])) {
            return -1;
        }

        if (GuidLess(right[index], left[index])) {
            return 1;
        }
    }

    return left.Size() < right.Size() ? -1 : (left.Size() > right.Size() ? 1 : 0);
}

// byte 사전 순 비교다(-1·0·1).
int CompareOverrideBytes(Span<const uint8> left, Span<const uint8> right) noexcept {
    const usize shared = left.Size() < right.Size() ? left.Size() : right.Size();
    for (usize index = 0; index < shared; ++index) {
        if (left[index] != right[index]) {
            return left[index] < right[index] ? -1 : 1;
        }
    }

    return left.Size() < right.Size() ? -1 : (left.Size() > right.Size() ? 1 : 0);
}

// prefix가 whole의 접두(같음 포함)인지다.
bool IsOverridePathPrefix(Span<const Guid> prefix, Span<const Guid> whole) noexcept {
    if (prefix.Size() > whole.Size()) {
        return false;
    }

    for (usize index = 0; index < prefix.Size(); ++index) {
        if (!(prefix[index] == whole[index])) {
            return false;
        }
    }

    return true;
}

// (주소, 사슬) 비교다.
int CompareOverrideUnit(uint32 leftAddress, Span<const Guid> leftPath, uint32 rightAddress,
                        Span<const Guid> rightPath) noexcept {
    if (leftAddress != rightAddress) {
        return leftAddress < rightAddress ? -1 : 1;
    }

    return CompareOverridePath(leftPath, rightPath);
}

// 사슬이 비지 않고 MaxPropertyPathSteps 이하이며 필드 ID 0이 없는지다(길이 상한이 사슬 비교를
// 상수 비용으로 묶는다 — MakeUnitRecord와 같은 상한).
bool ValidOverridePath(Span<const Guid> path) noexcept {
    if (path.Size() == 0 || path.Size() > MaxPropertyPathSteps) {
        return false;
    }

    for (const Guid& id : path) {
        if (id == Guid{}) {
            return false;
        }
    }

    return true;
}

// values(정렬됨)에서 (address, path) 이상인 첫 위치다.
usize LowerBoundValue(Span<const PrefabValueOverride> values, uint32 address,
                      Span<const Guid> path) noexcept {
    usize low = 0;
    usize high = values.Size();
    while (low < high) {
        const usize middle = low + (high - low) / 2;
        if (CompareOverrideUnit(values[middle].address, values[middle].path.View(), address, path) <
            0) {
            low = middle + 1;
        } else {
            high = middle;
        }
    }

    return low;
}

// 더하기가 limit를 넘으면 거짓이다(total은 limit 이하로 유지된다).
bool AddOverrideBytes(usize& total, usize bytes, usize limit) noexcept {
    if (bytes > limit - total) {
        return false;
    }

    total += bytes;
    return true;
}

// 한도를 본다(항목 합·주소 수·값 하나·내용 byte 합).
bool WithinOverrideLimits(const PrefabOverrideSet& set) noexcept {
    const uint64 entries =
        uint64{set.values.Size()} + set.keys.Size() + set.added.Size() + set.removed.Size();
    if (entries > MaxPrefabOverrides || set.addresses.Size() > MaxPrefabOverrideAddresses ||
        set.typeVersions.Size() > MaxPrefabOverrides) {
        return false;
    }

    usize total = 0;
    const usize limit = MaxPrefabOverrideSetBytes;
    bool fits = AddOverrideBytes(total, OverrideU32Bytes, limit);
    for (const PrefabNodeAddress& address : set.addresses) {
        fits =
            fits && address.instancePath.Size() <= limit / OverrideGuidBytes &&
            AddOverrideBytes(total, (address.instancePath.Size() + 1) * OverrideGuidBytes, limit);
    }

    for (const PrefabValueOverride& value : set.values) {
        fits = fits && value.payload.Size() <= MaxPrefabOverrideValueBytes &&
               value.path.Size() <= limit / OverrideGuidBytes &&
               AddOverrideBytes(total, OverrideU32Bytes * 2 + value.path.Size() * OverrideGuidBytes,
                                limit) &&
               AddOverrideBytes(total, value.payload.Size(), limit);
    }

    for (const PrefabKeyOverride& key : set.keys) {
        fits = fits && key.key.Size() <= MaxPrefabOverrideValueBytes &&
               key.value.Size() <= MaxPrefabOverrideValueBytes &&
               key.path.Size() <= limit / OverrideGuidBytes &&
               AddOverrideBytes(total,
                                OverrideU32Bytes * 3 + OverrideByteBytes +
                                    key.path.Size() * OverrideGuidBytes,
                                limit) &&
               AddOverrideBytes(total, key.key.Size(), limit) &&
               AddOverrideBytes(total, key.value.Size(), limit);
    }

    for (const PrefabAddedNode& node : set.added) {
        fits = fits && node.record.Size() <= MaxPrefabOverrideValueBytes &&
               AddOverrideBytes(total,
                                OverrideByteBytes + OverrideU32Bytes * 2 + OverrideGuidBytes * 3 +
                                    OverrideTransformBytes,
                                limit) &&
               AddOverrideBytes(total, node.record.Size(), limit) &&
               AddOverrideBytes(total, node.prefab.objectPath.ByteCount(), limit);
    }

    fits = fits && AddOverrideBytes(total, set.removed.Size() * OverrideU32Bytes, limit) &&
           AddOverrideBytes(total, set.typeVersions.Size() * (OverrideGuidBytes + OverrideU32Bytes),
                            limit);
    return fits;
}

// 값 항목 규칙이다(주소·사슬·WireType·정렬·접두).
bool ValidValueOverrides(const PrefabOverrideSet& set) noexcept {
    const uint32 count = static_cast<uint32>(set.addresses.Size());
    for (usize index = 0; index < set.values.Size(); ++index) {
        const PrefabValueOverride& value = set.values[index];
        if (value.address == 0 || value.address > count || !ValidOverridePath(value.path.View()) ||
            !KnownOverrideWire(value.wireType)) {
            return false;
        }

        if (index == 0) {
            continue;
        }

        // 엄격 오름차순이고(같은 단위 하나), 같은 주소에서 앞 사슬이 이 사슬의 접두가 아니다 —
        // 정렬 순서에서 접두 사슬 바로 뒤 항목은 그 접두를 가지므로 이웃만 보면 된다.
        const PrefabValueOverride& previous = set.values[index - 1];
        if (CompareOverrideUnit(previous.address, previous.path.View(), value.address,
                                value.path.View()) >= 0 ||
            (previous.address == value.address &&
             IsOverridePathPrefix(previous.path.View(), value.path.View()))) {
            return false;
        }
    }

    return true;
}

// key 항목 하나의 칸 규칙이다(주소·사슬·key 정규형·값 칸).
bool ValidKeyOverride(const PrefabKeyOverride& key, uint32 count) noexcept {
    if (key.address == 0 || key.address > count || !ValidOverridePath(key.path.View()) ||
        key.keyKind >= ValueKindCount) {
        return false;
    }

    const PathKey wire{static_cast<ValueKind>(key.keyKind), key.key.View()};
    if (!ReadPathKey(wire)) {
        return false;
    }

    if (key.removed) {
        return key.valueWireType == 0 && key.value.Size() == 0;
    }

    return key.valueWireType == 0 ? key.value.Size() == 0 : KnownOverrideWire(key.valueWireType);
}

// key 항목 규칙과 값 항목과의 공존 규칙이다.
bool ValidKeyOverrides(const PrefabOverrideSet& set) noexcept {
    const uint32 count = static_cast<uint32>(set.addresses.Size());
    const Span<const PrefabValueOverride> values = set.values.View();
    for (usize index = 0; index < set.keys.Size(); ++index) {
        const PrefabKeyOverride& key = set.keys[index];
        if (!ValidKeyOverride(key, count) ||
            (index != 0 && ComparePrefabKeyOverride(set.keys[index - 1], key) >= 0)) {
            return false;
        }

        // 같은 주소의 값 항목 사슬이 key 사슬의 접두(같음 포함)이거나 key 사슬을 접두로 가지면
        // 공존이다(값 항목이 필드나 그것을 담은 struct를 통째로 덮는다).
        const Span<const Guid> path = key.path.View();
        for (usize length = 1; length <= path.Size(); ++length) {
            const Span<const Guid> prefix = path.Left(length);
            const usize found = LowerBoundValue(values, key.address, prefix);
            if (found < values.Size() && values[found].address == key.address &&
                CompareOverridePath(values[found].path.View(), prefix) == 0) {
                return false;
            }
        }

        const usize after = LowerBoundValue(values, key.address, path);
        if (after < values.Size() && values[after].address == key.address &&
            IsOverridePathPrefix(path, values[after].path.View())) {
            return false;
        }
    }

    return true;
}

// address가 NestedInstance 추가 노드 주소인지다(범위 밖이면 거짓).
bool IsNestedInstanceAddress(const PrefabOverrideSet& set, uint32 address) noexcept {
    if (address <= set.archetypeNodes || address > set.addresses.Size()) {
        return false;
    }

    return set.added[address - set.archetypeNodes - 1].kind == PrefabAddedNodeKind::NestedInstance;
}

// 원형 노드 주소 경로의 첫 원소가 같은 집합의 추가 노드 NodeGuid면 그 노드가 NestedInstance인지다
// (추가 Object·선언 subobject "안"은 경로로 가리킬 수 없다). sorted는 AddressLess로 정렬한 모든
// 주소다 — 빈 경로 주소가 앞에 모이므로 그 구간에서 NodeGuid를 이진 탐색한다(주소 수 n에 n log n —
// 손상 입력에서도 이중 루프가 되지 않는다).
bool PathHeadsAreNestedInstances(const PrefabOverrideSet& set,
                                 Span<const PrefabNodeAddress* const> sorted) noexcept {
    usize emptyPaths = 0;
    while (emptyPaths < sorted.Size() && sorted[emptyPaths]->instancePath.Size() == 0) {
        ++emptyPaths;
    }

    const PrefabNodeAddress* first = set.addresses.Data();
    for (uint32 index = 0; index < set.archetypeNodes; ++index) {
        const Array<Guid>& path = set.addresses[index].instancePath;
        if (path.Size() == 0) {
            continue;
        }

        usize low = 0;
        usize high = emptyPaths;
        while (low < high) {
            const usize middle = low + (high - low) / 2;
            if (GuidLess(sorted[middle]->node, path[0])) {
                low = middle + 1;
            } else {
                high = middle;
            }
        }

        if (low == emptyPaths || !(sorted[low]->node == path[0])) {
            continue;
        }

        const usize found = static_cast<usize>(sorted[low] - first);
        if (found >= set.archetypeNodes &&
            set.added[found - set.archetypeNodes].kind != PrefabAddedNodeKind::NestedInstance) {
            return false;
        }
    }

    return true;
}

// 값·key 항목이 NestedInstance 추가 노드를 가리키지 않는지다(중첩 인스턴스는 노드가 아니다).
bool EntriesAvoidNestedInstances(const PrefabOverrideSet& set) noexcept {
    for (const PrefabValueOverride& value : set.values) {
        if (IsNestedInstanceAddress(set, value.address)) {
            return false;
        }
    }

    for (const PrefabKeyOverride& key : set.keys) {
        if (IsNestedInstanceAddress(set, key.address)) {
            return false;
        }
    }

    return true;
}

// 선언 subobject 추가 노드의 (parent, subobject) 쌍이다(중복 검사용).
struct AddedSubobjectKey {
    uint32 parent = 0;
    Guid subobject;
};

bool AddedSubobjectLess(const AddedSubobjectKey& left, const AddedSubobjectKey& right) noexcept {
    return left.parent != right.parent ? left.parent < right.parent
                                       : GuidLess(left.subobject, right.subobject);
}

// transform이 기본값(항등)인지다(비트가 아니라 성분 값 비교 — -0.0도 0이다).
bool IsDefaultOverrideTransform(const Transform& transform) noexcept {
    return transform.rotation == Quatd{} && transform.translation == Vec3d{} &&
           transform.scale == Vec3d::One();
}

// 추가 노드 규칙이다. 할당 실패는 OutOfMemory다.
Result<bool> ValidAddedNodes(Allocator& allocator, const PrefabOverrideSet& set) noexcept {
    Array<AddedSubobjectKey> subobjects(allocator);
    for (usize index = 0; index < set.added.Size(); ++index) {
        const PrefabAddedNode& node = set.added[index];
        const uint32 address = set.archetypeNodes + static_cast<uint32>(index) + 1;
        if (node.kind == PrefabAddedNodeKind::NestedInstance) {
            // 중첩 인스턴스는 노드가 아니다 — prefab·transform만 쓴다(15.3절).
            if (node.parent != 0 || !(node.type == Guid{}) || !(node.subobject == Guid{}) ||
                !node.name.IsNone() || node.schemaVersion != 0 || node.record.Size() != 0 ||
                node.prefab.asset.IsNull() || !node.transform.IsValid()) {
                return Result<bool>::Success(false);
            }

            continue;
        }

        if (!node.prefab.IsNull() || !IsDefaultOverrideTransform(node.transform)) {
            return Result<bool>::Success(false);
        }

        if (node.kind == PrefabAddedNodeKind::Object) {
            // 부모 있는 Object는 이름으로 묶인다(빈 이름은 묶을 수 없다 — 13.6.3절). 중첩
            // 인스턴스는 부모가 될 수 없다(그 안 노드를 경로로 가리킨다).
            if (node.type == Guid{} || !(node.subobject == Guid{}) || node.parent >= address ||
                (node.parent != 0 && node.name.IsNone()) ||
                IsNestedInstanceAddress(set, node.parent)) {
                return Result<bool>::Success(false);
            }

            continue;
        }

        if (node.kind != PrefabAddedNodeKind::DeclaredSubobject ||
            node.parent <= set.archetypeNodes || node.parent >= address ||
            node.subobject == Guid{} || !(node.type == Guid{}) || !node.name.IsNone() ||
            set.added[node.parent - set.archetypeNodes - 1].kind != PrefabAddedNodeKind::Object) {
            return Result<bool>::Success(false);
        }

        if (!subobjects.TryPushBack(AddedSubobjectKey{node.parent, node.subobject})) {
            return Result<bool>::Failure(ErrorCode::OutOfMemory);
        }
    }

    algo::Sort(subobjects.View(), &AddedSubobjectLess);
    for (usize index = 1; index < subobjects.Size(); ++index) {
        if (subobjects[index - 1].parent == subobjects[index].parent &&
            subobjects[index - 1].subobject == subobjects[index].subobject) {
            return Result<bool>::Success(false);
        }
    }

    return Result<bool>::Success(true);
}

// removed·typeVersions 규칙이다.
bool ValidRemovedAndVersions(const PrefabOverrideSet& set) noexcept {
    for (usize index = 0; index < set.removed.Size(); ++index) {
        const uint32 address = set.removed[index];
        if (address == 0 || address > set.archetypeNodes ||
            (index != 0 && set.removed[index - 1] >= address)) {
            return false;
        }
    }

    for (usize index = 0; index < set.typeVersions.Size(); ++index) {
        const Guid& type = set.typeVersions[index].type;
        if (type == Guid{} || (index != 0 && !GuidLess(set.typeVersions[index - 1].type, type))) {
            return false;
        }
    }

    return true;
}

// 실패 종류를 출처에 맞는 오류·진단으로 바꾼다.
Result<void> FailOverride(AssetDiagnostic* failure, PrefabOverrideSource source,
                          OverrideFailure kind) noexcept {
    const bool loaded = source == PrefabOverrideSource::Loaded;
    ErrorCode error = loaded ? ErrorCode::CorruptData : ErrorCode::InvalidArgument;
    AssetDiagnosticCode code = loaded ? AssetDiagnosticCode::CorruptPackage
                                      : AssetDiagnosticCode::PrefabOverridePathInvalid;
    if (kind == OverrideFailure::Limit) {
        error = ErrorCode::CapacityExceeded;
        code = AssetDiagnosticCode::PrefabOverrideLimit;
    } else if (kind == OverrideFailure::DuplicateNode) {
        code = AssetDiagnosticCode::PrefabDuplicateNodeGuid;
    }

    if (failure != nullptr) {
        failure->code = code;
        failure->error = error;
    }

    return Result<void>::Failure(error);
}

// 주소의 (instancePath, node) 사전 순이다(중복 검사 정렬).
bool AddressLess(const PrefabNodeAddress* left, const PrefabNodeAddress* right) noexcept {
    const int path = CompareOverridePath(left->instancePath.View(), right->instancePath.View());
    return path != 0 ? path < 0 : GuidLess(left->node, right->node);
}

// 정렬된 주소에 NodeGuid 0이나 이웃 (instancePath, node) 중복이 있는지다.
bool HasZeroOrDuplicateNode(Span<const PrefabNodeAddress* const> addresses) noexcept {
    for (usize index = 0; index < addresses.Size(); ++index) {
        if (addresses[index]->node == Guid{} ||
            (index != 0 && !AddressLess(addresses[index - 1], addresses[index]))) {
            return true;
        }
    }

    return false;
}

// 주소의 instancePath 규칙이다(15.3절 — 원형 노드는 MaxPrefabNestingDepth 이하·원소 0 없음, 추가
// 노드는 빔).
bool ValidAddressPath(const PrefabNodeAddress& address, bool archetype) noexcept {
    if (!archetype) {
        return address.instancePath.Size() == 0;
    }

    if (address.instancePath.Size() > MaxPrefabNestingDepth) {
        return false;
    }

    for (const Guid& step : address.instancePath) {
        if (step == Guid{}) {
            return false;
        }
    }

    return true;
}

} // namespace

bool IsPrefabKeyedMapValueKind(ValueKind kind) noexcept {
    switch (kind) {
    case ValueKind::Bool:
    case ValueKind::UInt8:
    case ValueKind::UInt16:
    case ValueKind::UInt32:
    case ValueKind::UInt64:
    case ValueKind::Int8:
    case ValueKind::Int16:
    case ValueKind::Int32:
    case ValueKind::Int64:
    case ValueKind::Enum:
    case ValueKind::Float32:
    case ValueKind::Float64:
    case ValueKind::Guid:
    case ValueKind::AssetId:
    case ValueKind::Utf8String:
        return true;
    default:
        return false;
    }
}

bool IsEmptyPrefabOverrideSet(const PrefabOverrideSet& set) noexcept {
    return set.addresses.Size() == 0 && set.archetypeNodes == 0 && set.values.Size() == 0 &&
           set.keys.Size() == 0 && set.added.Size() == 0 && set.removed.Size() == 0 &&
           set.typeVersions.Size() == 0;
}

bool IsPrefabKeyField(const FieldSchema& field) noexcept {
    return field.value.kind == ValueKind::Set ||
           (field.value.kind == ValueKind::Map && IsPrefabKeyedMapValueKind(field.element.kind));
}

Result<void> ValidatePrefabOverrideSet(Allocator& allocator, const PrefabOverrideSet& set,
                                       PrefabOverrideSource source,
                                       AssetDiagnostic* failure) noexcept {
    if (failure != nullptr) {
        *failure = AssetDiagnostic{};
    }

    auto fail = [&](OverrideFailure kind) noexcept { return FailOverride(failure, source, kind); };
    if (!WithinOverrideLimits(set)) {
        return fail(OverrideFailure::Limit);
    }

    // 주소: 원형 노드 수·추가 노드 수가 주소 표와 맞는다.
    if (set.archetypeNodes > set.addresses.Size() ||
        set.added.Size() != set.addresses.Size() - set.archetypeNodes) {
        return fail(OverrideFailure::Malformed);
    }

    // 할당 실패는 진단 없이 error만 남긴다.
    auto outOfMemory = [&]() noexcept {
        if (failure != nullptr) {
            failure->error = ErrorCode::OutOfMemory;
        }

        return Result<void>::Failure(ErrorCode::OutOfMemory);
    };
    Array<const PrefabNodeAddress*> nodes(allocator);
    if (!nodes.TryReserve(set.addresses.Size())) {
        return outOfMemory();
    }

    for (usize index = 0; index < set.addresses.Size(); ++index) {
        const PrefabNodeAddress& address = set.addresses[index];
        if (!ValidAddressPath(address, index < set.archetypeNodes)) {
            return fail(OverrideFailure::Malformed);
        }

        (void)nodes.TryPushBack(&address);
    }

    algo::Sort(nodes.View(), &AddressLess);
    if (HasZeroOrDuplicateNode(nodes.View())) {
        return fail(OverrideFailure::DuplicateNode);
    }

    if (!ValidValueOverrides(set) || !ValidKeyOverrides(set) || !EntriesAvoidNestedInstances(set) ||
        !PathHeadsAreNestedInstances(set, nodes.View())) {
        return fail(OverrideFailure::Malformed);
    }

    auto added = ValidAddedNodes(allocator, set);
    if (!added) {
        return outOfMemory();
    }

    if (!added.Value() || !ValidRemovedAndVersions(set)) {
        return fail(OverrideFailure::Malformed);
    }

    return Result<void>::Success();
}

void ClearPrefabOverrideSet(PrefabOverrideSet& set) noexcept {
    set.addresses.Clear();
    set.archetypeNodes = 0;
    set.values.Clear();
    set.keys.Clear();
    set.added.Clear();
    set.removed.Clear();
    set.typeVersions.Clear();
}

namespace {

// 원소마다 allocator를 받는 배열 둘째 단계 복사다(out은 비어 있다).
Result<void> CopyOverrideEntries(const PrefabOverrideSet& source, PrefabOverrideSet& out) noexcept {
    Allocator& allocator = out.addresses.GetAllocator();
    if (!out.addresses.TryReserve(source.addresses.Size()) ||
        !out.values.TryReserve(source.values.Size()) || !out.keys.TryReserve(source.keys.Size()) ||
        !out.added.TryReserve(source.added.Size()) ||
        !out.removed.TryAppend(source.removed.View()) ||
        !out.typeVersions.TryAppend(source.typeVersions.View())) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    out.archetypeNodes = source.archetypeNodes;
    for (const PrefabNodeAddress& address : source.addresses) {
        PrefabNodeAddress copy(allocator);
        copy.node = address.node;
        if (!copy.instancePath.TryAppend(address.instancePath.View())) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        (void)out.addresses.TryPushBack(Move(copy));
    }

    for (const PrefabValueOverride& value : source.values) {
        PrefabValueOverride copy(allocator);
        copy.address = value.address;
        copy.wireType = value.wireType;
        if (!copy.path.TryAppend(value.path.View()) ||
            !copy.payload.TryAppend(value.payload.View())) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        (void)out.values.TryPushBack(Move(copy));
    }

    for (const PrefabKeyOverride& key : source.keys) {
        PrefabKeyOverride copy(allocator);
        copy.address = key.address;
        copy.keyKind = key.keyKind;
        copy.removed = key.removed;
        copy.valueWireType = key.valueWireType;
        if (!copy.path.TryAppend(key.path.View()) || !copy.key.TryAppend(key.key.View()) ||
            !copy.value.TryAppend(key.value.View())) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        (void)out.keys.TryPushBack(Move(copy));
    }

    for (const PrefabAddedNode& node : source.added) {
        PrefabAddedNode copy(allocator);
        copy.kind = node.kind;
        copy.parent = node.parent;
        copy.subobject = node.subobject;
        copy.type = node.type;
        copy.name = node.name;
        copy.schemaVersion = node.schemaVersion;
        copy.transform = node.transform;
        if (!copy.record.TryAppend(node.record.View()) || !copy.prefab.TryAssign(node.prefab)) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        (void)out.added.TryPushBack(Move(copy));
    }

    return Result<void>::Success();
}

} // namespace

Result<void> CopyPrefabOverrideSet(const PrefabOverrideSet& source,
                                   PrefabOverrideSet& out) noexcept {
    if (&source == &out) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    ClearPrefabOverrideSet(out);
    if (auto copied = CopyOverrideEntries(source, out); !copied) {
        ClearPrefabOverrideSet(out);
        return copied;
    }

    return Result<void>::Success();
}

int ComparePrefabKeyOverride(const PrefabKeyOverride& left,
                             const PrefabKeyOverride& right) noexcept {
    const int unit =
        CompareOverrideUnit(left.address, left.path.View(), right.address, right.path.View());
    if (unit != 0) {
        return unit;
    }

    if (left.keyKind != right.keyKind) {
        return left.keyKind < right.keyKind ? -1 : 1;
    }

    return CompareOverrideBytes(left.key.View(), right.key.View());
}

} // namespace rocks

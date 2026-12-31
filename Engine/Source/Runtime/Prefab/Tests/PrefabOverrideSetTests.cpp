#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Text/NamePool.h>
#include <Meta/PropertyPathSchema.h>
#include <Meta/TypeSchema.h>
#include <ObjectSerialization/StructRecord.h>
#include <Prefab/PrefabLimits.h>
#include <Prefab/PrefabModule.h>
#include <Prefab/PrefabOverride.generated.h>
#include <Serialization/Record.h>
#include <TestSupport/Test.h>
#include <World/World.h>

// 프리팹 override 집합 형식 시험이다(Docs/Design/Prefab/10-Pf4Override.ko.md 13.3절 PF4c): 형식
// 규칙 위반(정렬·중복·접두 겹침·값/key 공존·추가 노드 부모 순서·종류 칸·removed·typeVersions)은
// 호출자 집합이면 InvalidArgument·PrefabOverridePathInvalid(NodeGuid는 PrefabDuplicateNodeGuid),
// 읽은 집합이면 CorruptData·CorruptPackage이고, 한도는 CapacityExceeded·PrefabOverrideLimit이며,
// struct Record 왕복이 같은 byte다.
using namespace rocks;
namespace prefab_override_set_tests_file {

namespace {

constexpr uint64 OverrideContextKind = 0x50524f56ull;
constexpr Guid NodeA{0x0a00000000000001ull, 1};
constexpr Guid NodeB{0x0a00000000000001ull, 2};
constexpr Guid NodeC{0x0a00000000000001ull, 3};
constexpr Guid NodeAdded{0x0a00000000000001ull, 4};
constexpr Guid NodeAddedPart{0x0a00000000000001ull, 5};
constexpr Guid NodeNested{0x0a00000000000001ull, 6};
constexpr Guid NodeLate{0x0a00000000000001ull, 7};
constexpr Guid NestedPrefab{0x0e00000000000001ull, 1};
constexpr Guid FieldOne{0x0f00000000000001ull, 1};
constexpr Guid FieldTwo{0x0f00000000000001ull, 2};
constexpr Guid FieldThree{0x0f00000000000001ull, 3};
constexpr Guid FieldMap{0x0f00000000000001ull, 4};
constexpr Guid FieldFive{0x0f00000000000001ull, 5};
constexpr Guid TypeFirst{0x7700000000000001ull, 1};
constexpr Guid TypeSecond{0x7700000000000001ull, 2};
constexpr Guid SubobjectPart{0x5500000000000001ull, 1};
// 원형 노드 수와 추가 노드 수다.
constexpr uint32 ArchetypeNodes = 3;
constexpr uint32 U32Wire = static_cast<uint32>(WireType::U32);
// 알려지지 않은 WireType이다.
constexpr uint32 UnknownWire = 99;

// 4 byte little-endian U32 값을 out에 담는다.
bool PutU32(Array<uint8>& out, uint32 value) noexcept {
    const uint8 bytes[] = {static_cast<uint8>(value), static_cast<uint8>(value >> 8),
                           static_cast<uint8>(value >> 16), static_cast<uint8>(value >> 24)};
    out.Clear();
    return out.TryAppend(Span<const uint8>(bytes)).IsOk();
}

bool SameBytes(Span<const uint8> left, Span<const uint8> right) noexcept {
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

bool PutPath(Array<Guid>& out, Span<const Guid> path) noexcept {
    out.Clear();
    return out.TryAppend(path).IsOk();
}

bool AddAddress(PrefabOverrideSet& set, Allocator& allocator, Guid node) noexcept {
    PrefabNodeAddress address(allocator);
    address.node = node;
    return set.addresses.TryPushBack(Move(address)).IsOk();
}

bool AddValue(PrefabOverrideSet& set, Allocator& allocator, uint32 address, Span<const Guid> path,
              uint32 payload) noexcept {
    PrefabValueOverride value(allocator);
    value.address = address;
    value.wireType = U32Wire;
    return PutPath(value.path, path) && PutU32(value.payload, payload) &&
           set.values.TryPushBack(Move(value));
}

bool AddKey(PrefabOverrideSet& set, Allocator& allocator, uint32 address, Span<const Guid> path,
            uint32 key, bool removed) noexcept {
    PrefabKeyOverride entry(allocator);
    entry.address = address;
    entry.keyKind = static_cast<uint32>(ValueKind::UInt32);
    entry.removed = removed;
    if (!removed) {
        entry.valueWireType = U32Wire;
        if (!PutU32(entry.value, key + 1)) {
            return false;
        }
    }

    return PutPath(entry.path, path) && PutU32(entry.key, key) && set.keys.TryPushBack(Move(entry));
}

bool AddNode(PrefabOverrideSet& set, Allocator& allocator, PrefabAddedNodeKind kind, uint32 parent,
             Guid type, Guid subobject) noexcept {
    PrefabAddedNode node(allocator);
    node.kind = kind;
    node.parent = parent;
    node.type = type;
    node.subobject = subobject;
    node.schemaVersion = 1;
    const uint8 record[] = {1, 2, 3};
    return node.record.TryAppend(Span<const uint8>(record)) && set.added.TryPushBack(Move(node));
}

// 구조만 맞는 Normal 이름이다(검증은 NamePool을 보지 않는다 — 저장 왕복은 pool 이름을 쓴다).
Name StructuralName() noexcept {
    Name name;
    name.kind = NameKind::Normal;
    name.domain = 1;
    name.id = 1;
    name.displayId = 1;
    return name;
}

// 규칙을 모두 지키는 집합이다: 원형 노드 셋(A·B·C) + 추가 노드 둘(Object — 부모 A·이름
// addedName, 그 선언 subobject), 값 항목 셋, key 항목 둘, 삭제 하나(C), 타입 버전 둘.
bool FillValid(PrefabOverrideSet& set, Allocator& allocator,
               const Name& addedName = StructuralName()) noexcept {
    const Guid one[] = {FieldOne};
    const Guid twoThree[] = {FieldTwo, FieldThree};
    const Guid map[] = {FieldMap};
    set.archetypeNodes = ArchetypeNodes;
    bool filled = AddAddress(set, allocator, NodeA) && AddAddress(set, allocator, NodeB) &&
                  AddAddress(set, allocator, NodeC) && AddAddress(set, allocator, NodeAdded) &&
                  AddAddress(set, allocator, NodeAddedPart);
    filled = filled && AddValue(set, allocator, 1, one, 7) &&
             AddValue(set, allocator, 1, twoThree, 8) && AddValue(set, allocator, 2, one, 9);
    filled = filled && AddKey(set, allocator, 1, map, 3, false) &&
             AddKey(set, allocator, 2, map, 4, true);
    filled =
        filled && AddNode(set, allocator, PrefabAddedNodeKind::Object, 1, TypeFirst, Guid{}) &&
        AddNode(set, allocator, PrefabAddedNodeKind::DeclaredSubobject, 4, Guid{}, SubobjectPart);
    if (filled) {
        set.added[0].name = addedName;
    }

    filled = filled && set.removed.TryPushBack(3u);
    filled = filled && set.typeVersions.TryPushBack(PrefabTypeVersion{TypeFirst, 1}) &&
             set.typeVersions.TryPushBack(PrefabTypeVersion{TypeSecond, 2});
    return filled;
}

// 유효한 집합에 mutate를 적용해 source로 검증한 결과다.
struct Verdict {
    ErrorCode error = ErrorCode::None;
    AssetDiagnosticCode code = AssetDiagnosticCode::None;
};

template <class Mutate>
Verdict Judge(Allocator& allocator, PrefabOverrideSource source, Mutate&& mutate) noexcept {
    PrefabOverrideSet set(allocator);
    Verdict verdict;
    if (!FillValid(set, allocator) || !mutate(set)) {
        verdict.error = ErrorCode::OutOfMemory;
        return verdict;
    }

    AssetDiagnostic failure;
    auto valid = ValidatePrefabOverrideSet(allocator, set, source, &failure);
    verdict.error = valid ? ErrorCode::None : valid.Error();
    verdict.code = failure.code;
    return verdict;
}

// 형식 위반 하나다(이름은 실패 메시지용).
struct Malformed {
    const char* name;
    bool (*mutate)(PrefabOverrideSet&) noexcept;
};

// 원형 노드 수가 주소 수보다 크다.
bool TooManyArchetypeNodes(PrefabOverrideSet& set) noexcept {
    set.archetypeNodes = 6;
    return true;
}

// added 수가 주소 수 − archetypeNodes와 다르다.
bool AddedCountMismatch(PrefabOverrideSet& set) noexcept {
    set.archetypeNodes = 2;
    return true;
}

// 추가 노드 주소는 경로가 비어 있다(원형 노드 주소만 중첩 경로를 갖는다 — 15.3절).
bool NestedPath(PrefabOverrideSet& set) noexcept {
    return set.addresses[3].instancePath.TryPushBack(NodeB).IsOk();
}

bool ValueAddressZero(PrefabOverrideSet& set) noexcept {
    set.values[0].address = 0;
    return true;
}

bool ValueAddressOutside(PrefabOverrideSet& set) noexcept {
    set.values[2].address = 6;
    return true;
}

bool ValuePathEmpty(PrefabOverrideSet& set) noexcept {
    set.values[0].path.Clear();
    return true;
}

bool ValuePathZeroField(PrefabOverrideSet& set) noexcept {
    set.values[1].path[1] = Guid{};
    return true;
}

bool ValueWireZero(PrefabOverrideSet& set) noexcept {
    set.values[0].wireType = 0;
    return true;
}

bool ValueWireUnknown(PrefabOverrideSet& set) noexcept {
    set.values[0].wireType = UnknownWire;
    return true;
}

bool ValuesUnordered(PrefabOverrideSet& set) noexcept {
    set.values[0].address = 2;
    set.values[2].address = 1;
    return true;
}

bool ValueDuplicate(PrefabOverrideSet& set) noexcept {
    const Guid one[] = {FieldOne};
    return PutPath(set.values[1].path, one);
}

// struct 통째(FieldTwo)와 그 멤버(FieldTwo·FieldThree)가 함께 있다.
bool ValuePrefix(PrefabOverrideSet& set) noexcept {
    const Guid two[] = {FieldTwo};
    PrefabValueOverride value(set.values.GetAllocator());
    value.address = 1;
    value.wireType = U32Wire;
    return PutPath(value.path, two) && PutU32(value.payload, 1) &&
           set.values.TryInsert(Move(value), 1);
}

bool KeyKindNotMapKey(PrefabOverrideSet& set) noexcept {
    set.keys[0].keyKind = static_cast<uint32>(ValueKind::Float32);
    return true;
}

bool KeyKindOutside(PrefabOverrideSet& set) noexcept {
    set.keys[0].keyKind = ValueKindCount;
    return true;
}

bool KeyBytesMalformed(PrefabOverrideSet& set) noexcept {
    return set.keys[0].key.TryPushBack(uint8{0}).IsOk();
}

bool RemovedKeyWithValue(PrefabOverrideSet& set) noexcept {
    return PutU32(set.keys[1].value, 1);
}

bool KeyValueWithoutWire(PrefabOverrideSet& set) noexcept {
    set.keys[0].valueWireType = 0;
    return true;
}

bool KeyValueWireUnknown(PrefabOverrideSet& set) noexcept {
    set.keys[0].valueWireType = UnknownWire;
    return true;
}

bool KeysUnordered(PrefabOverrideSet& set) noexcept {
    set.keys[0].address = 2;
    set.keys[1].address = 1;
    return true;
}

bool KeyDuplicate(PrefabOverrideSet& set) noexcept {
    set.keys[1].address = 1;
    set.keys[1].removed = false;
    set.keys[1].valueWireType = U32Wire;
    return PutU32(set.keys[1].key, 3) && PutU32(set.keys[1].value, 1);
}

// 값 항목 사슬과 key 사슬이 같다.
bool KeyEqualsValuePath(PrefabOverrideSet& set) noexcept {
    const Guid one[] = {FieldOne};
    return PutPath(set.keys[0].path, one);
}

// 값 항목(FieldOne)이 key 사슬(FieldOne·FieldFive)의 접두다.
bool ValueCoversKey(PrefabOverrideSet& set) noexcept {
    const Guid nested[] = {FieldOne, FieldFive};
    return PutPath(set.keys[0].path, nested);
}

// key 사슬(FieldTwo)이 값 항목 사슬(FieldTwo·FieldThree)의 접두다.
bool KeyCoversValue(PrefabOverrideSet& set) noexcept {
    const Guid two[] = {FieldTwo};
    return PutPath(set.keys[0].path, two);
}

bool AddedObjectWithoutType(PrefabOverrideSet& set) noexcept {
    set.added[0].type = Guid{};
    return true;
}

bool AddedObjectWithSubobject(PrefabOverrideSet& set) noexcept {
    set.added[0].subobject = SubobjectPart;
    return true;
}

// 부모가 자기 주소(4) 이상이다.
// 부모 있는 Object의 이름이 None이다(이름으로 묶을 수 없다).
bool AddedChildUnnamed(PrefabOverrideSet& set) noexcept {
    set.added[0].name = Name{};
    return true;
}

bool AddedParentNotBefore(PrefabOverrideSet& set) noexcept {
    set.added[0].parent = 4;
    return true;
}

bool AddedKindUnknown(PrefabOverrideSet& set) noexcept {
    set.added[1].kind = static_cast<PrefabAddedNodeKind>(7);
    return true;
}

bool DeclaredWithoutParent(PrefabOverrideSet& set) noexcept {
    set.added[1].parent = 0;
    return true;
}

// 선언 subobject의 부모가 원형 노드다(소유 추가 노드여야 한다).
bool DeclaredUnderArchetype(PrefabOverrideSet& set) noexcept {
    set.added[1].parent = 1;
    return true;
}

bool DeclaredWithoutSubobject(PrefabOverrideSet& set) noexcept {
    set.added[1].subobject = Guid{};
    return true;
}

bool DeclaredWithType(PrefabOverrideSet& set) noexcept {
    set.added[1].type = TypeFirst;
    return true;
}

// 선언 subobject의 부모가 선언 subobject다.
bool DeclaredUnderDeclared(PrefabOverrideSet& set) noexcept {
    return AddAddress(set, set.addresses.GetAllocator(), Guid{0x0a00000000000001ull, 6}) &&
           AddNode(set, set.added.GetAllocator(), PrefabAddedNodeKind::DeclaredSubobject, 5, Guid{},
                   FieldFive);
}

// 같은 (부모, subobject) 선언 subobject가 둘이다.
bool DeclaredTwice(PrefabOverrideSet& set) noexcept {
    return AddAddress(set, set.addresses.GetAllocator(), Guid{0x0a00000000000001ull, 6}) &&
           AddNode(set, set.added.GetAllocator(), PrefabAddedNodeKind::DeclaredSubobject, 4, Guid{},
                   SubobjectPart);
}

// 선언 subobject는 이름이 None이다(구조만 맞는 Normal 이름 — 검증은 NamePool을 보지 않는다).
bool DeclaredWithName(PrefabOverrideSet& set) noexcept {
    set.added[1].name.kind = NameKind::Normal;
    set.added[1].name.domain = 1;
    set.added[1].name.id = 1;
    set.added[1].name.displayId = 1;
    return true;
}

// 사슬이 MaxPropertyPathSteps를 넘는다(공존 탐색 비용 상한).
bool ValuePathTooLong(PrefabOverrideSet& set) noexcept {
    Array<Guid>& path = set.values[2].path;
    while (path.Size() <= MaxPropertyPathSteps) {
        if (!path.TryPushBack(FieldFive)) {
            return false;
        }
    }

    return true;
}

bool KeyPathTooLong(PrefabOverrideSet& set) noexcept {
    Array<Guid>& path = set.keys[1].path;
    while (path.Size() <= MaxPropertyPathSteps) {
        if (!path.TryPushBack(FieldFive)) {
            return false;
        }
    }

    return true;
}

bool RemovedZero(PrefabOverrideSet& set) noexcept {
    set.removed[0] = 0;
    return true;
}

// 추가 노드는 지울 수 없다(원형 노드 번호만).
bool RemovedAddedNode(PrefabOverrideSet& set) noexcept {
    set.removed[0] = 4;
    return true;
}

bool RemovedTwice(PrefabOverrideSet& set) noexcept {
    return set.removed.TryPushBack(3u).IsOk();
}

bool VersionZeroType(PrefabOverrideSet& set) noexcept {
    set.typeVersions[0].type = Guid{};
    return true;
}

bool VersionsUnordered(PrefabOverrideSet& set) noexcept {
    set.typeVersions[0].type = TypeSecond;
    set.typeVersions[1].type = TypeFirst;
    return true;
}

constexpr Malformed MalformedCases[] = {
    {"TooManyArchetypeNodes", &TooManyArchetypeNodes},
    {"AddedCountMismatch", &AddedCountMismatch},
    {"NestedPath", &NestedPath},
    {"ValueAddressZero", &ValueAddressZero},
    {"ValueAddressOutside", &ValueAddressOutside},
    {"ValuePathEmpty", &ValuePathEmpty},
    {"ValuePathZeroField", &ValuePathZeroField},
    {"ValueWireZero", &ValueWireZero},
    {"ValueWireUnknown", &ValueWireUnknown},
    {"ValuesUnordered", &ValuesUnordered},
    {"ValueDuplicate", &ValueDuplicate},
    {"ValuePrefix", &ValuePrefix},
    {"KeyKindNotMapKey", &KeyKindNotMapKey},
    {"KeyKindOutside", &KeyKindOutside},
    {"KeyBytesMalformed", &KeyBytesMalformed},
    {"RemovedKeyWithValue", &RemovedKeyWithValue},
    {"KeyValueWithoutWire", &KeyValueWithoutWire},
    {"KeyValueWireUnknown", &KeyValueWireUnknown},
    {"KeysUnordered", &KeysUnordered},
    {"KeyDuplicate", &KeyDuplicate},
    {"KeyEqualsValuePath", &KeyEqualsValuePath},
    {"ValueCoversKey", &ValueCoversKey},
    {"KeyCoversValue", &KeyCoversValue},
    {"AddedObjectWithoutType", &AddedObjectWithoutType},
    {"AddedObjectWithSubobject", &AddedObjectWithSubobject},
    {"AddedParentNotBefore", &AddedParentNotBefore},
    {"AddedChildUnnamed", &AddedChildUnnamed},
    {"AddedKindUnknown", &AddedKindUnknown},
    {"DeclaredWithoutParent", &DeclaredWithoutParent},
    {"DeclaredUnderArchetype", &DeclaredUnderArchetype},
    {"DeclaredWithoutSubobject", &DeclaredWithoutSubobject},
    {"DeclaredWithType", &DeclaredWithType},
    {"DeclaredUnderDeclared", &DeclaredUnderDeclared},
    {"DeclaredTwice", &DeclaredTwice},
    {"DeclaredWithName", &DeclaredWithName},
    {"ValuePathTooLong", &ValuePathTooLong},
    {"KeyPathTooLong", &KeyPathTooLong},
    {"RemovedZero", &RemovedZero},
    {"RemovedAddedNode", &RemovedAddedNode},
    {"RemovedTwice", &RemovedTwice},
    {"VersionZeroType", &VersionZeroType},
    {"VersionsUnordered", &VersionsUnordered},
};

bool DuplicateNodeGuid(PrefabOverrideSet& set) noexcept {
    set.addresses[4].node = NodeA;
    return true;
}

bool ZeroNodeGuid(PrefabOverrideSet& set) noexcept {
    set.addresses[1].node = Guid{};
    return true;
}

bool Unchanged(PrefabOverrideSet&) noexcept {
    return true;
}

// 추가 중첩 인스턴스 노드(NodeNested — 주소 6)를 덧붙인다.
bool AddNestedInstance(PrefabOverrideSet& set, Allocator& allocator) noexcept {
    PrefabAddedNode node(allocator);
    node.kind = PrefabAddedNodeKind::NestedInstance;
    node.prefab.asset = AssetId{NestedPrefab};
    node.transform.translation = Vec3d(10.0, 0.0, 0.0);
    return AddAddress(set, allocator, NodeNested) && set.added.TryPushBack(Move(node)).IsOk();
}

// 집합에 path를 단 원형 노드 주소 index의 경로를 path로 바꾼다.
bool SetAddressPath(PrefabOverrideSet& set, usize index, Span<const Guid> path) noexcept {
    return PutPath(set.addresses[index].instancePath, path);
}

// 유효 집합 + 추가 중첩 인스턴스에 mutate를 적용해 Caller로 검증한 결과다.
template <class Mutate>
Verdict JudgeNested(Allocator& allocator, PrefabOverrideSource source, Mutate&& mutate) noexcept {
    return Judge(allocator, source, [&](PrefabOverrideSet& set) noexcept {
        return AddNestedInstance(set, allocator) && mutate(set);
    });
}

// 집합 하나를 둔 World다(Name 칸 왕복에 NamePool이 필요하다).
struct OverrideWorld {
    OverrideWorld() noexcept : types(allocator), modules(types, allocator), names(allocator) {
        registered = names.Initialize().IsOk() && RegisterWorldTypes(modules).IsOk() &&
                     RegisterPrefabTypes(modules).IsOk();
        WorldDesc desc;
        desc.objects.names = &names;
        desc.name = "PrefabOverride";
        desc.context = {OverrideContextKind, 1};
        desc.timeStep = {1.0 / 60.0, 0.25, 8};
        auto made = UniquePtr<World>::TryMake(allocator, allocator, types, desc);
        if (made) {
            world = Move(made.Value());
            registered = registered && world->Initialize().IsOk();
        } else {
            registered = false;
        }
    }

    ~OverrideWorld() {
        if (world.Get() != nullptr) {
            CHECK(world->Shutdown());
        }

        world.Reset();
        CHECK(modules.Unregister().IsOk());
        CHECK(names.Shutdown().IsOk());
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    NamePool names;
    UniquePtr<World> world;
    bool registered = false;
};

} // namespace

TEST(PrefabOverrideSet_ValidateRejectsMalformed) {
    SystemAllocator allocator;
    const Verdict valid = Judge(allocator, PrefabOverrideSource::Caller, &Unchanged);
    CHECK(valid.error == ErrorCode::None && valid.code == AssetDiagnosticCode::None);
    for (const Malformed& entry : MalformedCases) {
        const Verdict verdict = Judge(allocator, PrefabOverrideSource::Caller, entry.mutate);
        if (verdict.error != ErrorCode::InvalidArgument ||
            verdict.code != AssetDiagnosticCode::PrefabOverridePathInvalid) {
            test::RecordFailure(entry.name, __FILE__, __LINE__);
        }
    }

    const Verdict duplicate = Judge(allocator, PrefabOverrideSource::Caller, &DuplicateNodeGuid);
    CHECK(duplicate.error == ErrorCode::InvalidArgument &&
          duplicate.code == AssetDiagnosticCode::PrefabDuplicateNodeGuid);
    const Verdict zero = Judge(allocator, PrefabOverrideSource::Caller, &ZeroNodeGuid);
    CHECK(zero.error == ErrorCode::InvalidArgument &&
          zero.code == AssetDiagnosticCode::PrefabDuplicateNodeGuid);
}

// 저장이 쓸 수 있는 WireType은 모두 값 항목으로 받는다. 상태 트리 매개변수(PropertyBag)를 바꾼
// 인스턴스의 집합이 통째로 거부되던 결함의 시험이다.
TEST(PrefabOverrideSet_AcceptsEveryWireType) {
    SystemAllocator allocator;
    constexpr uint32 First = static_cast<uint32>(WireType::Bool);
    constexpr uint32 Last = static_cast<uint32>(WireType::PropertyBag);
    for (uint32 wire = First; wire <= Last; ++wire) {
        const Verdict verdict =
            Judge(allocator, PrefabOverrideSource::Caller, [wire](PrefabOverrideSet& set) noexcept {
                set.values[0].wireType = wire;
                return true;
            });
        CHECK(verdict.error == ErrorCode::None);
    }

    const Verdict beyond =
        Judge(allocator, PrefabOverrideSource::Caller, [](PrefabOverrideSet& set) noexcept {
            set.values[0].wireType = Last + 1;
            return true;
        });
    CHECK(beyond.error == ErrorCode::InvalidArgument);
}

// 읽은 집합의 형식 위반은 본문 손상이다(CorruptData·CorruptPackage, NodeGuid는
// PrefabDuplicateNodeGuid).
TEST(PrefabOverrideSet_LoadPathCorruptPackage) {
    SystemAllocator allocator;
    const Verdict valid = Judge(allocator, PrefabOverrideSource::Loaded, &Unchanged);
    CHECK(valid.error == ErrorCode::None);
    for (const Malformed& entry : MalformedCases) {
        const Verdict verdict = Judge(allocator, PrefabOverrideSource::Loaded, entry.mutate);
        if (verdict.error != ErrorCode::CorruptData ||
            verdict.code != AssetDiagnosticCode::CorruptPackage) {
            test::RecordFailure(entry.name, __FILE__, __LINE__);
        }
    }

    const Verdict duplicate = Judge(allocator, PrefabOverrideSource::Loaded, &DuplicateNodeGuid);
    CHECK(duplicate.error == ErrorCode::CorruptData &&
          duplicate.code == AssetDiagnosticCode::PrefabDuplicateNodeGuid);
    const Verdict zero = Judge(allocator, PrefabOverrideSource::Loaded, &ZeroNodeGuid);
    CHECK(zero.error == ErrorCode::CorruptData &&
          zero.code == AssetDiagnosticCode::PrefabDuplicateNodeGuid);
}

// 한도: 항목 합·주소 수·값 하나·내용 byte 합을 넘으면 출처와 무관하게 CapacityExceeded·
// PrefabOverrideLimit이다(형식 검사보다 먼저). 배열 MaxElements는 한도와 같다.
TEST(PrefabOverrideSet_LimitExceeded) {
    SystemAllocator allocator;
    const PrefabOverrideSource sources[] = {PrefabOverrideSource::Caller,
                                            PrefabOverrideSource::Loaded};
    auto limited = [&](const PrefabOverrideSet& set) noexcept {
        bool all = true;
        for (const PrefabOverrideSource source : sources) {
            AssetDiagnostic failure;
            auto valid = ValidatePrefabOverrideSet(allocator, set, source, &failure);
            all = all && !valid && valid.Error() == ErrorCode::CapacityExceeded &&
                  failure.code == AssetDiagnosticCode::PrefabOverrideLimit;
        }

        return all;
    };

    // 항목 합: removed가 MaxPrefabOverrides + 1개(값·key는 그대로 — 합이 넘는다).
    {
        PrefabOverrideSet set(allocator);
        REQUIRE(FillValid(set, allocator));
        REQUIRE(set.removed.TryResize(MaxPrefabOverrides));
        CHECK(limited(set));
    }

    // 주소 수.
    {
        PrefabOverrideSet set(allocator);
        for (uint32 index = 0; index <= MaxPrefabOverrideAddresses; ++index) {
            REQUIRE(AddAddress(set, allocator, Guid{0x0b00000000000000ull, index + 1}));
        }

        CHECK(limited(set));
    }

    // 값 하나(payload·key·Map 값·추가 노드 Record).
    {
        PrefabOverrideSet set(allocator);
        REQUIRE(FillValid(set, allocator));
        REQUIRE(set.values[0].payload.TryResize(MaxPrefabOverrideValueBytes + 1));
        CHECK(limited(set));
    }

    {
        PrefabOverrideSet set(allocator);
        REQUIRE(FillValid(set, allocator));
        REQUIRE(set.added[0].record.TryResize(MaxPrefabOverrideValueBytes + 1));
        CHECK(limited(set));
    }

    {
        PrefabOverrideSet set(allocator);
        REQUIRE(FillValid(set, allocator));
        REQUIRE(set.keys[0].value.TryResize(MaxPrefabOverrideValueBytes + 1));
        CHECK(limited(set));
    }

    {
        PrefabOverrideSet set(allocator);
        REQUIRE(FillValid(set, allocator));
        REQUIRE(set.keys[0].key.TryResize(MaxPrefabOverrideValueBytes + 1));
        CHECK(limited(set));
    }

    // typeVersions 수(배열 MaxElements와 같다).
    {
        PrefabOverrideSet set(allocator);
        REQUIRE(set.typeVersions.TryResize(MaxPrefabOverrides + 1));
        CHECK(limited(set));
    }

    // 내용 byte 합 경계: archetypeNodes 4 + 값 항목마다 (address·wireType 8 + payload)가 꼭
    // MaxPrefabOverrideSetBytes면 한도를 지나 형식 규칙(빈 사슬)에서 걸리고, 1 byte 더하면 한도다.
    {
        PrefabOverrideSet set(allocator);
        constexpr usize ValueHeaderBytes = 8;
        constexpr usize SetHeaderBytes = 4;
        const usize count = MaxPrefabOverrideSetBytes / MaxPrefabOverrideValueBytes;
        for (usize index = 0; index < count; ++index) {
            PrefabValueOverride value(allocator);
            const usize trim = index + 1 == count ? SetHeaderBytes : 0;
            REQUIRE(value.payload.TryResize(MaxPrefabOverrideValueBytes - ValueHeaderBytes - trim));
            REQUIRE(set.values.TryPushBack(Move(value)));
        }

        AssetDiagnostic failure;
        auto atLimit =
            ValidatePrefabOverrideSet(allocator, set, PrefabOverrideSource::Caller, &failure);
        CHECK(!atLimit && atLimit.Error() == ErrorCode::InvalidArgument &&
              failure.code == AssetDiagnosticCode::PrefabOverridePathInvalid);
        REQUIRE(set.values[0].payload.TryPushBack(uint8{0}));
        CHECK(limited(set));
    }

    // 리플렉션 MaxElements(리터럴)는 한도 상수와 같다.
    usize matched = 0;
    for (const FieldSchema& field : GeneratedType<PrefabOverrideSet>::Schema().fields) {
        if (field.value.kind == ValueKind::Array) {
            CHECK(field.maxElements == MaxPrefabOverrides);
            ++matched;
        }
    }

    for (const FieldSchema& field : GeneratedType<PrefabValueOverride>::Schema().fields) {
        if (StringView(field.name.Data(), field.name.Size()) == "payload") {
            CHECK(field.maxElements == MaxPrefabOverrideValueBytes);
            ++matched;
        }
    }

    CHECK(matched == 7);
    static_assert(MaxPrefabOverrides == MaxPrefabOverrideAddresses);
}

// instancePath 규칙(15.3절): 원형 노드 주소는 MaxPrefabNestingDepth까지 원소 0 없이 경로를
// 갖고(넘거나 0이면 형식 위반), 추가 노드 주소는 빈 경로이며, 중복은 (경로, NodeGuid) 쌍이다.
// NestedInstance 추가 노드는 prefab·transform만 쓰고, 값·key 항목과 Object 부모가 될 수 없다.
TEST(PrefabOverrideSet_InstancePathRules) {
    SystemAllocator allocator;
    auto expectFor = [](PrefabOverrideSource source, AssetDiagnosticCode caller) noexcept {
        Verdict verdict;
        const bool loaded = source == PrefabOverrideSource::Loaded;
        verdict.error = loaded ? ErrorCode::CorruptData : ErrorCode::InvalidArgument;
        verdict.code = loaded && caller == AssetDiagnosticCode::PrefabOverridePathInvalid
                           ? AssetDiagnosticCode::CorruptPackage
                           : caller;
        return verdict;
    };
    auto same = [](const Verdict& left, const Verdict& right) noexcept {
        return left.error == right.error && left.code == right.code;
    };
    const PrefabOverrideSource sources[] = {PrefabOverrideSource::Caller,
                                            PrefabOverrideSource::Loaded};
    for (const PrefabOverrideSource source : sources) {
        const Verdict malformed = expectFor(source, AssetDiagnosticCode::PrefabOverridePathInvalid);
        const Verdict duplicate = expectFor(source, AssetDiagnosticCode::PrefabDuplicateNodeGuid);

        // 경로 길이: MaxPrefabNestingDepth는 통과, 하나 더하면 위반.
        Guid deep[MaxPrefabNestingDepth + 1];
        for (uint32 index = 0; index <= MaxPrefabNestingDepth; ++index) {
            deep[index] = Guid{0x0c00000000000001ull, index + 1};
        }

        CHECK(same(Judge(allocator, source,
                         [&](PrefabOverrideSet& set) noexcept {
                             return SetAddressPath(set, 0,
                                                   Span<const Guid>(deep, MaxPrefabNestingDepth));
                         }),
                   Verdict{}));
        CHECK(same(Judge(allocator, source,
                         [&](PrefabOverrideSet& set) noexcept {
                             return SetAddressPath(set, 0, Span<const Guid>(deep));
                         }),
                   malformed));
        // 0 원소.
        CHECK(same(Judge(allocator, source,
                         [&](PrefabOverrideSet& set) noexcept {
                             const Guid zero[] = {NodeC, Guid{}};
                             return SetAddressPath(set, 1, zero);
                         }),
                   malformed));
        // 추가 노드 주소의 경로.
        CHECK(same(Judge(allocator, source, &NestedPath), malformed));
        CHECK(same(JudgeNested(allocator, source,
                               [&](PrefabOverrideSet& set) noexcept {
                                   const Guid path[] = {NodeA};
                                   return SetAddressPath(set, 5, path);
                               }),
                   malformed));
        // 경로 첫 원소가 같은 집합의 추가 노드면 NestedInstance여야 한다(추가 Object 안은 위반).
        CHECK(same(JudgeNested(allocator, source,
                               [&](PrefabOverrideSet& set) noexcept {
                                   const Guid path[] = {NodeNested};
                                   return SetAddressPath(set, 2, path);
                               }),
                   Verdict{}));
        CHECK(same(Judge(allocator, source,
                         [&](PrefabOverrideSet& set) noexcept {
                             const Guid path[] = {NodeAdded};
                             return SetAddressPath(set, 2, path);
                         }),
                   malformed));
        // 같은 NodeGuid라도 경로가 다르면 다른 주소, 경로까지 같으면 중복.
        const Guid inner[] = {NodeC};
        CHECK(same(Judge(allocator, source,
                         [&](PrefabOverrideSet& set) noexcept {
                             set.addresses[1].node = NodeA;
                             return SetAddressPath(set, 1, inner);
                         }),
                   Verdict{}));
        CHECK(same(Judge(allocator, source,
                         [&](PrefabOverrideSet& set) noexcept {
                             set.addresses[1].node = NodeA;
                             return SetAddressPath(set, 0, inner) && SetAddressPath(set, 1, inner);
                         }),
                   duplicate));

        // NestedInstance 모양: 그대로는 통과, 칸 하나라도 어기면 위반.
        CHECK(same(JudgeNested(allocator, source, &Unchanged), Verdict{}));
        using NestedMutation = bool (*)(PrefabOverrideSet&) noexcept;
        const NestedMutation nestedCases[] = {
            [](PrefabOverrideSet& set) noexcept {
                set.added[2].parent = 1;
                return true;
            },
            [](PrefabOverrideSet& set) noexcept {
                set.added[2].type = TypeFirst;
                return true;
            },
            [](PrefabOverrideSet& set) noexcept {
                set.added[2].subobject = SubobjectPart;
                return true;
            },
            [](PrefabOverrideSet& set) noexcept {
                set.added[2].name = StructuralName();
                return true;
            },
            [](PrefabOverrideSet& set) noexcept {
                set.added[2].schemaVersion = 1;
                return true;
            },
            [](PrefabOverrideSet& set) noexcept {
                return set.added[2].record.TryPushBack(uint8{1}).IsOk();
            },
            [](PrefabOverrideSet& set) noexcept {
                set.added[2].prefab.asset = AssetId{};
                return true;
            },
            [](PrefabOverrideSet& set) noexcept {
                set.added[2].transform.rotation.w = 2.0;
                return true;
            },
            // Object·DeclaredSubobject는 prefab null·transform 기본값이다.
            [](PrefabOverrideSet& set) noexcept {
                set.added[0].prefab.asset = AssetId{NestedPrefab};
                return true;
            },
            [](PrefabOverrideSet& set) noexcept {
                set.added[1].transform.translation.x = 1.0;
                return true;
            },
            // 값·key 항목은 중첩 인스턴스(주소 6)를 가리킬 수 없다.
            [](PrefabOverrideSet& set) noexcept {
                const Guid one[] = {FieldOne};
                return AddValue(set, set.values.GetAllocator(), 6, one, 1);
            },
            [](PrefabOverrideSet& set) noexcept {
                const Guid map[] = {FieldMap};
                return AddKey(set, set.keys.GetAllocator(), 6, map, 1, true);
            },
            // 중첩 인스턴스는 Object의 부모가 될 수 없다.
            [](PrefabOverrideSet& set) noexcept {
                Allocator& nodes = set.added.GetAllocator();
                if (!AddAddress(set, nodes, NodeLate) ||
                    !AddNode(set, nodes, PrefabAddedNodeKind::Object, 6, TypeFirst, Guid{})) {
                    return false;
                }

                set.added[3].name = StructuralName();
                return true;
            },
        };
        for (usize index = 0; index < sizeof(nestedCases) / sizeof(nestedCases[0]); ++index) {
            if (!same(JudgeNested(allocator, source, nestedCases[index]), malformed)) {
                test::RecordFailure("NestedInstance shape", __FILE__, __LINE__);
            }
        }
    }

    // struct Record 왕복: NestedInstance의 prefab·transform과 경로 있는 주소가 같은 byte로
    // 돌아온다.
    OverrideWorld fixture;
    REQUIRE(fixture.registered);
    ObjectRegistry& registry = fixture.world->Objects();
    const ObjectAccessContext access = fixture.world->Access();
    auto lease =
        fixture.types.AcquireValueType(GeneratedType<PrefabOverrideSet>::Id(), TypeKind::Struct);
    REQUIRE(lease);
    auto child = fixture.names.TryIntern("Child");
    REQUIRE(child);
    PrefabOverrideSet source(fixture.allocator);
    const Guid inner[] = {NodeC};
    REQUIRE(FillValid(source, fixture.allocator, child.Value()) &&
            AddNestedInstance(source, fixture.allocator) && SetAddressPath(source, 1, inner));
    auto first = SaveStructRecord(fixture.allocator, registry, access, lease.Value(), &source);
    REQUIRE(first);
    PrefabOverrideSet loaded(registry.ObjectAllocator());
    REQUIRE(LoadStructRecord(fixture.allocator, registry, access, first.Value().View(),
                             lease.Value(), &loaded));
    CHECK(ValidatePrefabOverrideSet(fixture.allocator, loaded, PrefabOverrideSource::Loaded));
    REQUIRE(loaded.added.Size() == 3 && loaded.addresses.Size() == 6);
    CHECK(loaded.added[2].kind == PrefabAddedNodeKind::NestedInstance);
    CHECK(loaded.added[2].prefab.asset == AssetId{NestedPrefab});
    CHECK(loaded.added[2].transform.translation == Vec3d(10.0, 0.0, 0.0));
    CHECK(loaded.addresses[1].instancePath.Size() == 1 &&
          loaded.addresses[1].instancePath[0] == NodeC);
    auto second = SaveStructRecord(fixture.allocator, registry, access, lease.Value(), &loaded);
    REQUIRE(second);
    CHECK(SameBytes(second.Value().View(), first.Value().View()));

    // 깊은 사본도 새 칸을 옮긴다.
    PrefabOverrideSet copy(fixture.allocator);
    REQUIRE(CopyPrefabOverrideSet(source, copy));
    CHECK(copy.added[2].prefab.asset == AssetId{NestedPrefab} &&
          copy.added[2].transform.translation == Vec3d(10.0, 0.0, 0.0));
    CHECK(copy.addresses[1].instancePath.Size() == 1);
}

// struct Record 왕복: 저장 → 읽기 → 저장이 같은 byte이고 읽은 집합은 Loaded 검증을 통과한다.
TEST(PrefabOverrideSet_RoundTripDeterministic) {
    OverrideWorld fixture;
    REQUIRE(fixture.registered);
    ObjectRegistry& registry = fixture.world->Objects();
    const ObjectAccessContext access = fixture.world->Access();
    auto lease =
        fixture.types.AcquireValueType(GeneratedType<PrefabOverrideSet>::Id(), TypeKind::Struct);
    REQUIRE(lease);
    auto child = fixture.names.TryIntern("Child");
    REQUIRE(child);
    PrefabOverrideSet source(fixture.allocator);
    REQUIRE(FillValid(source, fixture.allocator, child.Value()));
    auto first = SaveStructRecord(fixture.allocator, registry, access, lease.Value(), &source);
    REQUIRE(first);
    {
        PrefabOverrideSet again(fixture.allocator);
        REQUIRE(FillValid(again, fixture.allocator, child.Value()));
        auto repeat = SaveStructRecord(fixture.allocator, registry, access, lease.Value(), &again);
        REQUIRE(repeat);
        CHECK(SameBytes(repeat.Value().View(), first.Value().View()));
    }

    PrefabOverrideSet loaded(registry.ObjectAllocator());
    REQUIRE(LoadStructRecord(fixture.allocator, registry, access, first.Value().View(),
                             lease.Value(), &loaded));
    CHECK(ValidatePrefabOverrideSet(fixture.allocator, loaded, PrefabOverrideSource::Loaded));
    CHECK(loaded.addresses.Size() == 5 && loaded.archetypeNodes == ArchetypeNodes);
    CHECK(loaded.values.Size() == 3 && loaded.keys.Size() == 2 && loaded.added.Size() == 2);
    CHECK(loaded.keys[1].removed && loaded.added[1].kind == PrefabAddedNodeKind::DeclaredSubobject);
    auto second = SaveStructRecord(fixture.allocator, registry, access, lease.Value(), &loaded);
    REQUIRE(second);
    CHECK(SameBytes(second.Value().View(), first.Value().View()));
}

} // namespace prefab_override_set_tests_file

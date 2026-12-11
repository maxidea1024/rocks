#include <ReflectionTestFixtures/FunctionFixture.generated.h>
#include <ReflectionTestFixtures/MathFixture.generated.h>
#include <ReflectionTestFixtures/ScriptClassRefFixture.generated.h>
#include <ReflectionTestFixtures/ReflectionTestFixtures.module.generated.h>
#include <Base/InitializerList.h>
#include <Core/Diagnostics/LogSystem.h>
#include <Core/Error.h>
#include <Core/Memory/SystemAllocator.h>
#include <Object/ModuleRegistration.h>
#include <Object/ObjectRegistry.h>
#include <Object/PathKey.h>
#include <Object/PropertyPath.h>
#include <ObjectSerialization/ObjectGraph.h>
#include <ScriptRuntime/ScriptHost.h>
#include <ScriptRuntime/ScriptRuntime.h>
#include <SparksVm/Vm.h>
#include <TestSupport/Test.h>
#include "ScriptRuntimeTestSupport.h"

// ScriptRuntime EI5g4c1(Docs/Design/ScriptRuntime/23-EI5g.ko.md 27.9·27.10절 — binding ClassRef
// 노출)의 시험이다: 엔진 ClassRef 필드(`Class<T>?`)·`Array<ClassRef>` 원소(`Class<T>`)·ClassRef
// 멤버 struct 필드를 스크립트가 읽고 쓰고, ClassRef 인자·반환 native 함수를 부른다(없음·있음, Base
// 밖 값 쓰기 거부, 반환 null → 없음, 원소 왕복). Sparks struct `Class<T>?` 멤버(g4a가 거부하던
// 자리)의 등록·이미지·쓰기·그래프 왕복도 본다. EI5g4d(27.11절)는 `Class<T>`의 `==`와 Set 원소·Map
// 키·Map 값(Sparks 필드·struct 멤버·엔진 fixture 필드)을 본다.
using namespace rocks;
using namespace rocks::test::script_runtime;
using reflection_fixture::CallTarget;
using reflection_fixture::CallTargetChild;
using reflection_fixture::ClassRefTarget;
using reflection_fixture::MathTarget;
namespace script_class_binding_tests_file {

namespace {

constexpr usize SchemaBytes = 4096;

constexpr StringView SchemaText =
    R"({ "format": 1, "package": "Rocks", "module": "Fixture", "types": [
{ "name": "CallTarget", "id": @{CallTarget}, "kind": "object" },
{ "name": "Slot", "id": @{ScriptClassSlot}, "kind": "struct", "fields": [
  { "name": "Kind", "id": @{ScriptClassSlot.kind}, "type": "Class<CallTarget>?", "access": "readWrite" },
  { "name": "Count", "id": @{ScriptClassSlot.count}, "type": "int32", "access": "readWrite" } ] },
{ "name": "ClassRefTarget", "id": @{ClassRefTarget}, "kind": "object", "scriptExtensible": true, "fields": [
  { "name": "Kind", "id": @{ClassRefTarget.kind}, "type": "Class<CallTarget>?", "access": "readWrite" },
  { "name": "Kinds", "id": @{ClassRefTarget.kinds}, "type": "Array<Class<CallTarget>>", "access": "readWrite" },
  { "name": "Holder", "id": @{ClassRefTarget.slot}, "type": "Slot", "access": "readWrite" },
  { "name": "KindSet", "id": @{ClassRefTarget.kindSet}, "type": "Set<Class<CallTarget>>", "access": "readWrite" },
  { "name": "Counts", "id": @{ClassRefTarget.counts}, "type": "Map<Class<CallTarget>, int32>", "access": "readWrite" } ],
  "functions": [
  { "name": "Pick", "id": @{ClassRefTarget:Pick}, "parameters": [ { "name": "index", "type": "int32" } ],
    "returns": "Class<CallTarget>?", "pure": true },
  { "name": "Matches", "id": @{ClassRefTarget:Matches}, "parameters": [ { "name": "at", "type": "int32" },
    { "name": "value", "type": "Class<CallTarget>?" } ], "returns": "bool", "pure": true } ] }
] })";

constexpr StringView Program = R"(struct Box {
    var Made: Class<CallTarget>?;
    var Count: int = 1;
}

class Arsenal : ClassRefTarget {
    @save var Pocket = Box();

    fn KindPresent(): bool {
        return Kind != null;
    }

    fn HolderPresent(): bool {
        return Holder.Kind != null;
    }

    fn PocketPresent(): bool {
        return Pocket.Made != null;
    }

    fn PickPresent(i: int32): bool {
        return Pick(i) != null;
    }

    fn MatchKind(): bool {
        return Matches(0, Kind);
    }

    fn MatchNull(): bool {
        return Matches(0, null);
    }

    fn MatchFirst(): bool {
        if (let k = Kinds[0]) {
            return Matches(0, k);
        }

        return false;
    }

    fn KindCount(): int {
        return Kinds.Count;
    }

    fn Copy() {
        if (let k = Kind) {
            Kinds = [k, k];
            Holder = Slot(Kind: k, Count: 3);
        }

        Pocket = Box(Made: Kind, Count: 2);
    }

    fn FromPick(i: int32) {
        Pocket = Box(Made: Pick(i));
    }

    fn Clear() {
        Kind = null;
        Pocket = Box();
    }
}
)";

constexpr StringView Manifest = R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Arsenal.Box", "id": "00000000000000000000000000000c81", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Arsenal.Arsenal", "id": "00000000000000000000000000000c82", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Arsenal.Box.Made", "id": "00000000000000000000000000000c91", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Arsenal.Box.Count", "id": "00000000000000000000000000000c92", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Arsenal.Arsenal.Pocket", "id": "00000000000000000000000000000c93", "aliases": [], "retired": false }
] })json";

constexpr TypeId BoxType{0, 0xc81};
constexpr TypeId ArsenalType{0, 0xc82};
constexpr Guid MadeId{0, 0xc91};
constexpr Guid BoxCountId{0, 0xc92};
constexpr Guid PocketId{0, 0xc93};

// 등록된 값 타입·클래스 schema에서 C++ 이름의 필드 ID다(없으면 빈 Guid).
Guid FieldNamed(TypeRegistry& types, TypeId type, TypeKind kind, StringView name) noexcept {
    auto lease = kind == TypeKind::Class ? types.Acquire(type) : types.AcquireValueType(type, kind);
    if (!lease) {
        return Guid{};
    }

    for (const FieldSchema& field : lease.Value().Schema().fields) {
        if (StringView(field.name.Data(), field.name.Size()) == name) {
            return field.id;
        }
    }

    return Guid{};
}

FieldValue ClassValue(Allocator& allocator, TypeId type) noexcept {
    FieldValue value(allocator);
    value.kind = ValueKind::ClassReference;
    value.guid = type;
    return value;
}

Result<void> ReadPath(ObjectRegistry& registry, ObjectHandle object,
                      std::initializer_list<PathStep> list, FieldValue& out) noexcept {
    PathStep steps[2] = {};
    usize count = 0;
    for (const PathStep& step : list) {
        steps[count++] = step;
    }

    return PathRead(registry, registry.OwnerAccess(), object,
                    PropertyPath{Span<const PathStep>(steps, count)}, out);
}

Result<void> WritePath(ObjectRegistry& registry, ObjectHandle object,
                       std::initializer_list<PathStep> list, const FieldValue& value) noexcept {
    PathStep steps[2] = {};
    usize count = 0;
    for (const PathStep& step : list) {
        steps[count++] = step;
    }

    return PathWrite(registry, registry.OwnerAccess(), object,
                     PropertyPath{Span<const PathStep>(steps, count)}, value);
}

constexpr StringView KeyProgram = R"(struct Pack {
    var Kinds: Set<Class<CallTarget>> = [];
    var ByKind: Map<Class<CallTarget>, int> = [];
}

class Depot : ClassRefTarget {
    @save var Seen: Set<Class<CallTarget>> = [];
    @save var Tally: Map<Class<CallTarget>, int> = [];
    @save var Named: Map<int32, Class<CallTarget>> = [];
    @save var Bag = Pack();

    fn Collect() {
        if (let k = Kind) {
            var picked: Set<Class<CallTarget>> = [];
            _ = picked.Add(k);
            Seen = picked;
            var scores: Map<Class<CallTarget>, int> = [];
            scores[k] = 2;
            Tally = scores;
            var byNumber: Map<int32, Class<CallTarget>> = [];
            byNumber[7] = k;
            Named = byNumber;
            Bag = Pack(Kinds: picked, ByKind: scores);
            KindSet = picked;
            var numbers: Map<Class<CallTarget>, int32> = [];
            numbers[k] = 5;
            Counts = numbers;
        }
    }

    fn Has(): bool {
        if (let k = Kind) {
            return Seen.Contains(k) && KindSet.Contains(k) && Bag.Kinds.Contains(k);
        }

        return false;
    }

    fn TallyOf(): int {
        if (let k = Kind) {
            if (let v = Tally[k]) {
                return v;
            }
        }

        return -1;
    }

    fn CountOf(): int32 {
        if (let k = Kind) {
            if (let v = Counts[k]) {
                return v;
            }
        }

        return -1;
    }

    fn Same(): bool {
        if (let k = Kind) {
            if (let n = Named[7]) {
                return n == k && !(n != k);
            }
        }

        return false;
    }

    fn Sizes(): int {
        return Tally.Count * 100 + Counts.Count * 10 + Seen.Count;
    }
}
)";

constexpr StringView KeyManifest = R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Depot.Pack", "id": "00000000000000000000000000000ca1", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Depot.Depot", "id": "00000000000000000000000000000ca2", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Depot.Pack.Kinds", "id": "00000000000000000000000000000cb1", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Depot.Pack.ByKind", "id": "00000000000000000000000000000cb2", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Depot.Depot.Seen", "id": "00000000000000000000000000000cb3", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Depot.Depot.Tally", "id": "00000000000000000000000000000cb4", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Depot.Depot.Named", "id": "00000000000000000000000000000cb5", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Depot.Depot.Bag", "id": "00000000000000000000000000000cb6", "aliases": [], "retired": false }
] })json";

constexpr TypeId PackType{0, 0xca1};
constexpr TypeId DepotType{0, 0xca2};
constexpr Guid PackKindsId{0, 0xcb1};
constexpr Guid ByKindId{0, 0xcb2};
constexpr Guid SeenId{0, 0xcb3};
constexpr Guid TallyId{0, 0xcb4};
constexpr Guid NamedId{0, 0xcb5};
constexpr Guid BagId{0, 0xcb6};

// 필드(멤버까지 둘) 뒤 마지막 단계가 키인 경로다(wire는 경로를 쓰는 동안 산다).
struct KeyPath {
    explicit KeyPath(Allocator& allocator) noexcept : wire(allocator) {
    }

    PropertyPath Class(std::initializer_list<Guid> fields, TypeId type) noexcept {
        PathKeyValue key;
        key.kind = ValueKind::ClassReference;
        key.guid = type;
        return Of(fields, key);
    }

    PropertyPath Int32(std::initializer_list<Guid> fields, int32 value) noexcept {
        PathKeyValue key;
        key.kind = ValueKind::Int32;
        key.signedInteger = value;
        return Of(fields, key);
    }

    PropertyPath Of(std::initializer_list<Guid> fields, const PathKeyValue& key) noexcept {
        wire.Clear();
        if (!AppendPathKey(key, wire)) {
            platform::Fatal("test path key encoding failed");
        }

        usize count = 0;
        for (const Guid& field : fields) {
            steps[count++] = PathStep{field};
        }

        steps[count - 1] = PathStep{steps[count - 1].fieldId, 0, PathSelector::Key};
        keys[0] = PathKey{key.kind, wire.View()};
        return PropertyPath{Span<const PathStep>(steps, count), Span<const PathKey>(keys, 1)};
    }

    Array<uint8> wire;
    PathStep steps[2] = {};
    PathKey keys[1] = {};
};

FieldValue IntValue(Allocator& allocator, ValueKind kind, int64 number) noexcept {
    FieldValue value(allocator);
    value.kind = kind;
    value.signedInteger = number;
    return value;
}

} // namespace

// 엔진 ClassRef 필드·원소·struct 멤버와 ClassRef 인자·반환 함수를 스크립트가 쓰고, Sparks struct
// `Class<T>?` 멤버가 저장 칸 ClassRef 하나로 등록·왕복한다.
TEST(ScriptClassBinding_FieldsFunctionsAndStructMembers) {
    ManualScriptLogs logs;
    LogInstallScope installed(logs.logs);
    SystemAllocator allocator;
    TypeRegistry types(allocator);
    ModuleRegistration registration(types, allocator);
    REQUIRE(generated::ReflectionTestFixtures::RegisterModuleTypes(registration));
    const TypeId base = TypeIdOf<CallTarget>();
    const TypeId child = TypeIdOf<CallTargetChild>();
    const TypeId target = TypeIdOf<ClassRefTarget>();
    const TypeId slotType = TypeIdOf<reflection_fixture::ScriptClassSlot>();
    const Guid kindId = FieldNamed(types, target, TypeKind::Class, "kind");
    const Guid kindsId = FieldNamed(types, target, TypeKind::Class, "kinds");
    const Guid slotId = FieldNamed(types, target, TypeKind::Class, "slot");
    const Guid slotKindId = FieldNamed(types, slotType, TypeKind::Struct, "kind");
    const Guid slotCountId = FieldNamed(types, slotType, TypeKind::Struct, "count");
    REQUIRE(kindId != Guid{} && kindsId != Guid{} && slotId != Guid{} && slotKindId != Guid{} &&
            slotCountId != Guid{});
    {
        ObjectRegistry registry(allocator, types, {0x5343, 41});
        const ObjectAccessContext access = registry.OwnerAccess();
        StringBuilder<SchemaBytes> schema(allocator);
        REQUIRE(ExpandSchema(types, {}, SchemaText, schema));
        Compiled compiled(allocator);
        const sparks::BytecodeModule* module =
            compiled.Build(schema.View(), Program, "Arsenal.spark", Manifest);
        if (module == nullptr) {
            FailWith("compile", compiled.FirstDiagnostic());
        }

        REQUIRE(module);
        ScriptRuntime runtime(allocator, registry, access);
        StringBuilder<256> reason(allocator);
        auto linked = runtime.AddModule(*module, reason);
        if (!linked) {
            FailWith("link", reason.View());
        }

        REQUIRE(linked);
        if (!runtime.RegisterClasses(*linked.Value(), reason)) {
            FailWith("register", reason.View());
        }

        // Sparks struct `Class<T>?` 멤버는 box 없이 ClassRef 하나다(g4c1-D3 — 없음은 null).
        {
            auto box = types.AcquireValueType(BoxType, TypeKind::Struct);
            REQUIRE(box);
            const FieldSchema& made = box.Value().Schema().fields[0];
            CHECK(made.id == MadeId && made.value.kind == ValueKind::ClassReference &&
                  made.value.type == base);
            CHECK(box.Value().Schema().fields[1].id == BoxCountId);
        }

        {
            auto made = registry.NewObject<ClassRefTarget>(access, ArsenalType, {}, {});
            REQUIRE(made);
            const ObjectHandle handle = made.Value().Handle();
            const uint32 instance = runtime.Session().Find(runtime.Host().ToVm(handle).Value());
            REQUIRE(instance != sparks::NoBytecodeIndex);
            const auto call = [&](StringView method, Span<const uint64> scalars) noexcept {
                StringBuilder<64> qualified(allocator);
                qualified.Append("Arsenal.").Append(method);
                auto called = runtime.Session().Call(instance, *linked.Value(),
                                                     FunctionNamed(*module, qualified.View()),
                                                     scalars, {}, {});
                return called && called.Value().outcome == sparks::VmOutcome::Returned;
            };
            const auto yes = [&](StringView method, Span<const uint64> scalars = {}) noexcept {
                return call(method, scalars) &&
                       runtime.Session().Execution().ReturnedSlots()[0] == 1;
            };
            const auto no = [&](StringView method, Span<const uint64> scalars = {}) noexcept {
                return call(method, scalars) &&
                       runtime.Session().Execution().ReturnedSlots()[0] == 0;
            };
            const uint64 first[] = {0};
            const uint64 second[] = {1};
            const uint64 outside[] = {5};

            // 지정 전: 필드·멤버·반환이 모두 없음이고, null 인자는 null 필드와 같다.
            CHECK(no("KindPresent"));
            CHECK(no("HolderPresent"));
            CHECK(no("PocketPresent"));
            CHECK(no("PickPresent", first));
            CHECK(yes("MatchNull"));
            CHECK(yes("MatchKind"));
            CHECK(runtime.Host().ClassNameCount() == 0);

            // 엔진 쓰기(파생 클래스) → 스크립트 있음, 인자로 넘긴 값이 엔진 값과 같다.
            REQUIRE(WritePath(registry, handle, {PathStep{kindId}}, ClassValue(allocator, child)));
            CHECK(yes("KindPresent"));
            CHECK(yes("MatchKind"));
            CHECK(no("MatchNull"));
            CHECK(runtime.Host().ClassNameCount() == 1);

            // 스크립트 쓰기 → 엔진: 배열 원소·엔진 struct 멤버·Sparks struct 멤버.
            REQUIRE(call("Copy", {}));
            runtime.FlushFieldWrites();
            FieldValue value(allocator);
            REQUIRE(ReadPath(registry, handle, {PathStep{kindsId, 1, PathSelector::Index}}, value));
            CHECK(value.kind == ValueKind::ClassReference && value.guid == child);
            REQUIRE(ReadPath(registry, handle, {PathStep{slotId}, PathStep{slotKindId}}, value));
            CHECK(value.guid == child);
            REQUIRE(ReadPath(registry, handle, {PathStep{slotId}, PathStep{slotCountId}}, value));
            CHECK(value.signedInteger == 3);
            REQUIRE(ReadPath(registry, handle, {PathStep{PocketId}, PathStep{MadeId}}, value));
            CHECK(value.kind == ValueKind::ClassReference && value.guid == child);
            CHECK(yes("HolderPresent"));
            CHECK(yes("PocketPresent"));
            {
                const uint64 count = 2;
                CHECK(call("KindCount", {}) &&
                      runtime.Session().Execution().ReturnedSlots()[0] == count);
            }

            CHECK(yes("MatchFirst"));

            // native 반환: 원소 → 있음, 범위 밖 null → 없음.
            CHECK(yes("PickPresent", second));
            CHECK(no("PickPresent", outside));

            // 엔진 원소 쓰기(기반 클래스) → 스크립트가 반환으로 받아 Sparks struct 멤버에 쓴다.
            // 엔진 필드는 VM이 읽을 때 번호를 받는다(쓰기만으로는 표가 늘지 않는다).
            REQUIRE(WritePath(registry, handle, {PathStep{kindsId, 1, PathSelector::Index}},
                              ClassValue(allocator, base)));
            CHECK(runtime.Host().ClassNameCount() == 1);
            REQUIRE(call("FromPick", second));
            CHECK(runtime.Host().ClassNameCount() == 2);
            runtime.FlushFieldWrites();
            REQUIRE(ReadPath(registry, handle, {PathStep{PocketId}, PathStep{MadeId}}, value));
            CHECK(value.guid == base);

            // 엔진 쓰기로 Sparks struct 멤버를 바꾸면 VM이 본다(이미지 → VM 칸).
            REQUIRE(WritePath(registry, handle, {PathStep{PocketId}, PathStep{MadeId}},
                              ClassValue(allocator, TypeId{})));
            CHECK(no("PocketPresent"));
            REQUIRE(WritePath(registry, handle, {PathStep{PocketId}, PathStep{MadeId}},
                              ClassValue(allocator, child)));
            CHECK(yes("PocketPresent"));

            // Base 밖 클래스의 엔진 쓰기는 필드·원소·struct 멤버 모두 거부되고 값이 그대로다.
            const TypeId stranger = TypeIdOf<MathTarget>();
            CHECK(
                !WritePath(registry, handle, {PathStep{kindId}}, ClassValue(allocator, stranger)));
            CHECK(!WritePath(registry, handle, {PathStep{kindsId, 0, PathSelector::Index}},
                             ClassValue(allocator, stranger)));
            CHECK(!WritePath(registry, handle, {PathStep{slotId}, PathStep{slotKindId}},
                             ClassValue(allocator, stranger)));
            CHECK(!WritePath(registry, handle, {PathStep{PocketId}, PathStep{MadeId}},
                             ClassValue(allocator, stranger)));
            REQUIRE(ReadPath(registry, handle, {PathStep{kindId}}, value));
            CHECK(value.guid == child);
            REQUIRE(ReadPath(registry, handle, {PathStep{PocketId}, PathStep{MadeId}}, value));
            CHECK(value.guid == child);
            CHECK(runtime.Host().ClassNameCount() == 2);

            // 그래프 왕복(Sparks struct 멤버는 저장 필드다).
            auto bytes = SaveObjectGraph(allocator, registry, access, handle);
            REQUIRE(bytes);
            {
                auto loaded =
                    LoadObjectGraph(allocator, registry, types, access, bytes.Value().View());
                REQUIRE(loaded);
                REQUIRE(ReadPath(registry, loaded.Value().Handle(),
                                 {PathStep{PocketId}, PathStep{MadeId}}, value));
                CHECK(value.guid == child);
            }

            // 스크립트 없음 쓰기 → 엔진 null.
            REQUIRE(call("Clear", {}));
            runtime.FlushFieldWrites();
            REQUIRE(ReadPath(registry, handle, {PathStep{kindId}}, value));
            CHECK(value.guid == TypeId{});
            REQUIRE(ReadPath(registry, handle, {PathStep{PocketId}, PathStep{MadeId}}, value));
            CHECK(value.guid == TypeId{});
            CHECK(no("KindPresent"));
            CHECK(no("PocketPresent"));
        }

        REQUIRE(registry.Shutdown(access));
        REQUIRE(runtime.UnregisterClasses());
    }

    REQUIRE(registration.Unregister());
    REQUIRE(types.Shutdown());
}

// `Class<T>`의 `==`와 Set 원소·Map 키·Map 값(23장 27.11절 EI5g4d): Sparks 필드·Sparks struct
// 멤버·엔진 fixture 필드의 등록 형식, VM → 엔진, 엔진 키 넣기 → VM, Base 밖 키·값 거부, 그래프
// 왕복.
TEST(ScriptClassBinding_SetAndMapKeys) {
    ManualScriptLogs logs;
    LogInstallScope installed(logs.logs);
    SystemAllocator allocator;
    TypeRegistry types(allocator);
    ModuleRegistration registration(types, allocator);
    REQUIRE(generated::ReflectionTestFixtures::RegisterModuleTypes(registration));
    const TypeId base = TypeIdOf<CallTarget>();
    const TypeId child = TypeIdOf<CallTargetChild>();
    const TypeId stranger = TypeIdOf<MathTarget>();
    const TypeId target = TypeIdOf<ClassRefTarget>();
    const Guid kindId = FieldNamed(types, target, TypeKind::Class, "kind");
    const Guid kindSetId = FieldNamed(types, target, TypeKind::Class, "kindSet");
    const Guid countsId = FieldNamed(types, target, TypeKind::Class, "counts");
    REQUIRE(kindId != Guid{} && kindSetId != Guid{} && countsId != Guid{});
    {
        ObjectRegistry registry(allocator, types, {0x5343, 42});
        const ObjectAccessContext access = registry.OwnerAccess();
        StringBuilder<SchemaBytes> schema(allocator);
        REQUIRE(ExpandSchema(types, {}, SchemaText, schema));
        Compiled compiled(allocator);
        const sparks::BytecodeModule* module =
            compiled.Build(schema.View(), KeyProgram, "Depot.spark", KeyManifest);
        if (module == nullptr) {
            FailWith("compile", compiled.FirstDiagnostic());
        }

        REQUIRE(module);
        ScriptRuntime runtime(allocator, registry, access);
        StringBuilder<256> reason(allocator);
        auto linked = runtime.AddModule(*module, reason);
        if (!linked) {
            FailWith("link", reason.View());
        }

        REQUIRE(linked);
        if (!runtime.RegisterClasses(*linked.Value(), reason)) {
            FailWith("register", reason.View());
        }

        // 등록 형식: Set 원소·Map 키·Map 값 모두 ClassReference·대상 CallTarget.
        {
            auto lease = types.Acquire(DepotType);
            REQUIRE(lease);
            const auto field = [&](Guid id) noexcept -> const FieldSchema* {
                const usize index = lease.Value().FieldIndex(id);
                return index == TypeLease::NoField ? nullptr
                                                   : &lease.Value().Schema().fields[index];
            };
            REQUIRE(field(SeenId) && field(TallyId) && field(NamedId));
            CHECK(field(SeenId)->value.kind == ValueKind::Set &&
                  field(SeenId)->element.kind == ValueKind::ClassReference &&
                  field(SeenId)->element.type == base);
            CHECK(field(TallyId)->key.kind == ValueKind::ClassReference &&
                  field(TallyId)->key.type == base);
            CHECK(field(NamedId)->element.kind == ValueKind::ClassReference &&
                  field(NamedId)->element.type == base);
            auto pack = types.AcquireValueType(PackType, TypeKind::Struct);
            REQUIRE(pack);
            const FieldSchema& kinds = pack.Value().Schema().fields[0];
            const FieldSchema& byKind = pack.Value().Schema().fields[1];
            CHECK(kinds.id == PackKindsId && kinds.element.kind == ValueKind::ClassReference);
            CHECK(byKind.id == ByKindId && byKind.key.kind == ValueKind::ClassReference);
        }

        {
            auto made = registry.NewObject<ClassRefTarget>(access, DepotType, {}, {});
            REQUIRE(made);
            const ObjectHandle handle = made.Value().Handle();
            const uint32 instance = runtime.Session().Find(runtime.Host().ToVm(handle).Value());
            REQUIRE(instance != sparks::NoBytecodeIndex);
            const auto call = [&](StringView method) noexcept {
                StringBuilder<64> qualified(allocator);
                qualified.Append("Depot.").Append(method);
                auto called =
                    runtime.Session().Call(instance, *linked.Value(),
                                           FunctionNamed(*module, qualified.View()), {}, {}, {});
                return called && called.Value().outcome == sparks::VmOutcome::Returned;
            };
            const auto returned = [&]() noexcept {
                return runtime.Session().Execution().ReturnedSlots()[0];
            };
            KeyPath path(allocator);
            FieldValue value(allocator);

            // VM → 엔진: Sparks Set·Map 키·Map 값·struct 멤버, 엔진 Set·Map 키.
            REQUIRE(WritePath(registry, handle, {PathStep{kindId}}, ClassValue(allocator, child)));
            REQUIRE(call("Collect"));
            runtime.FlushFieldWrites();
            {
                Array<FieldValue> keys(allocator);
                const PathStep seen{SeenId};
                REQUIRE(PathReadKeys(registry, access, handle,
                                     PropertyPath{Span<const PathStep>(&seen, 1)}, keys));
                REQUIRE(keys.Size() == 1);
                CHECK(keys[0].kind == ValueKind::ClassReference && keys[0].guid == child);
                keys.Clear();
                const PathStep engine{kindSetId};
                REQUIRE(PathReadKeys(registry, access, handle,
                                     PropertyPath{Span<const PathStep>(&engine, 1)}, keys));
                REQUIRE(keys.Size() == 1);
                CHECK(keys[0].guid == child);
            }

            REQUIRE(PathRead(registry, access, handle, path.Class({TallyId}, child), value));
            CHECK(value.signedInteger == 2);
            REQUIRE(PathRead(registry, access, handle, path.Int32({NamedId}, 7), value));
            CHECK(value.kind == ValueKind::ClassReference && value.guid == child);
            REQUIRE(
                PathRead(registry, access, handle, path.Class({BagId, ByKindId}, child), value));
            CHECK(value.signedInteger == 2);
            REQUIRE(PathRead(registry, access, handle, path.Class({countsId}, child), value));
            CHECK(value.signedInteger == 5);

            // VM `==`와 컨테이너 찾기(엔진 상자 → VM 번호가 같은 클래스에 같다).
            CHECK(call("Has") && returned() == 1);
            CHECK(call("TallyOf") && returned() == 2);
            CHECK(call("CountOf") && returned() == 5);
            CHECK(call("Same") && returned() == 1);
            CHECK(runtime.Host().ClassNameCount() == 1);

            // 엔진 키 넣기(기반 클래스) → VM이 새 키를 본다.
            REQUIRE(PathWrite(registry, access, handle, path.Class({TallyId}, base),
                              IntValue(allocator, ValueKind::Int64, 9)));
            REQUIRE(PathWrite(registry, access, handle, path.Class({countsId}, base),
                              IntValue(allocator, ValueKind::Int32, 1)));
            REQUIRE(PathWrite(registry, access, handle, path.Int32({NamedId}, 8),
                              ClassValue(allocator, base)));
            CHECK(call("Sizes") && returned() == 221);
            CHECK(runtime.Host().ClassNameCount() == 2);

            // Base 밖 클래스의 키·값은 거부되고 상자는 그대로다.
            CHECK(!PathWrite(registry, access, handle, path.Class({TallyId}, stranger),
                             IntValue(allocator, ValueKind::Int64, 1)));
            CHECK(!PathWrite(registry, access, handle, path.Class({countsId}, stranger),
                             IntValue(allocator, ValueKind::Int32, 1)));
            CHECK(!PathWrite(registry, access, handle, path.Int32({NamedId}, 9),
                             ClassValue(allocator, stranger)));
            CHECK(!PathWrite(registry, access, handle, path.Int32({NamedId}, 7),
                             ClassValue(allocator, stranger)));
            REQUIRE(PathRead(registry, access, handle, path.Int32({NamedId}, 7), value));
            CHECK(value.guid == child);
            CHECK(call("Sizes") && returned() == 221);

            // 그래프 왕복.
            auto bytes = SaveObjectGraph(allocator, registry, access, handle);
            REQUIRE(bytes);
            {
                auto loaded =
                    LoadObjectGraph(allocator, registry, types, access, bytes.Value().View());
                REQUIRE(loaded);
                const ObjectHandle copy = loaded.Value().Handle();
                REQUIRE(PathRead(registry, access, copy, path.Class({TallyId}, base), value));
                CHECK(value.signedInteger == 9);
                REQUIRE(PathRead(registry, access, copy, path.Int32({NamedId}, 8), value));
                CHECK(value.guid == base);
                REQUIRE(
                    PathRead(registry, access, copy, path.Class({BagId, ByKindId}, child), value));
                CHECK(value.signedInteger == 2);
                Array<FieldValue> keys(allocator);
                const PathStep seen{SeenId};
                REQUIRE(PathReadKeys(registry, access, copy,
                                     PropertyPath{Span<const PathStep>(&seen, 1)}, keys));
                REQUIRE(keys.Size() == 1);
                CHECK(keys[0].guid == child);
            }
        }

        REQUIRE(registry.Shutdown(access));
        REQUIRE(runtime.UnregisterClasses());
    }

    REQUIRE(registration.Unregister());
    REQUIRE(types.Shutdown());
}

} // namespace script_class_binding_tests_file

#include <ReflectionTestFixtures/ReflectionTestFixtures.module.generated.h>
#include <ReflectionTestFixtures/ScriptObjectRootFixture.generated.h>
#include <ReflectionTestFixtures/ScriptOverrideFixture.generated.h>
#include <Core/Error.h>
#include <Core/Memory/SystemAllocator.h>
#include <Object/FunctionCall.h>
#include <Object/ModuleRegistration.h>
#include <Object/ObjectRegistry.h>
#include <Object/PropertyPath.h>
#include <ScriptRuntime/ScriptHost.h>
#include <ScriptRuntime/ScriptRuntime.h>
#include <SparksVm/Vm.h>
#include <SparksVm/VmSession.h>
#include <TestSupport/Test.h>
#include "ScriptRuntimeTestSupport.h"

// Sparks 루트 객체 타입 `Object`의 엔진 쪽 시험이다(Docs/Design/ScriptRuntime/49-ObjectRoot.ko.md
// 36.3절). 엔진 ObjectHandle 인자가 `Object?`로 보여 Sparks class가 그 interface 함수를 구현하고
// (C++가 아무 객체를 넘기면 스크립트가 `as?`로 원래 타입을 되찾는다), 스크립트가 ObjectHandle 인자
// 엔진 함수에 객체·null을 넘기며, `Object?` 필드와 `Array<Object>` 필드가 대상 TypeId 없는 약한
// 참조로 등록된다(ob-D2·ob-D4). Sparks struct 멤버 `Object?`도 같다(struct 필드 Held가 있어도 class
// 등록이 성공한다).
using namespace rocks;
using namespace rocks::test::script_runtime;
using reflection_fixture::IFixtureItemTaker;
using reflection_fixture::ScriptItemShelf;
using reflection_fixture::ScriptOverrideMute;
namespace script_object_root_tests_file {

namespace {

constexpr usize SchemaBytes = 4096;
constexpr usize ReasonBytes = 256;

// Kind의 결과다(항목 없음·다른 타입·Shelf).
constexpr int64 NoItem = -1;
constexpr int64 OtherItem = 0;
constexpr int64 ShelfItem = 1;
// Run이 부르지 못했을 때의 값이다(Kind의 결과와 겹치지 않는다).
constexpr int64 RunFailed = -100;

constexpr StringView SchemaText =
    R"({ "format": 1, "package": "Rocks", "module": "Fixture", "types": [
{ "name": "ItemTaker", "id": @{IFixtureItemTaker}, "kind": "interface", "functions": [
  { "name": "Take", "id": @{IFixtureItemTaker:Take}, "parameters": [ { "name": "item", "type": "Object?" } ] } ] },
{ "name": "Shelf", "id": @{ScriptItemShelf}, "kind": "object", "scriptExtensible": true, "functions": [
  { "name": "Show", "id": @{ScriptItemShelf:Show}, "parameters": [ { "name": "item", "type": "Object?" } ] } ] }
] })";

constexpr StringView Program = R"(struct Slot {
    var Item: Object? = null;
}

class Entry : Shelf, ItemTaker {
    var Item: Object? = null;
    var Seen: Array<Object> = [];
    var Held: Slot = Slot();

    fn Take(item: Object?) {
        Item = item;
        if (let held = item) {
            Seen.Add(held);
        }
    }

    fn Kind(): int32 {
        if (Item == null) {
            return -1;
        }

        if (let shelf = Item as? Shelf) {
            _ = shelf;
            return 1;
        }

        return 0;
    }

    fn Pass(other: Shelf) {
        Show(other);
    }

    fn Clear() {
        Show(null);
    }

    fn SeenSlots(): int {
        return Seen.SlotCount;
    }
}
)";

constexpr TypeId EntryType{0, 0x501};
constexpr Guid ItemId{0, 0x5a1};
constexpr Guid SeenId{0, 0x5a2};

constexpr StringView Manifest = R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Main.Entry", "id": "00000000000000000000000000000501", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Entry.Item", "id": "000000000000000000000000000005a1", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Entry.Seen", "id": "000000000000000000000000000005a2", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Entry.Held", "id": "000000000000000000000000000005a4", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Main.Slot", "id": "00000000000000000000000000000502", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Slot.Item", "id": "000000000000000000000000000005a3", "aliases": [], "retired": false }
] })json";

// 타입 등록·binding schema·컴파일·Registry·runtime 한 벌이다(소멸 때 종료 순서 — 객체 회수,
// 타입 해제, runtime, Registry, 등록).
struct Bench {
    explicit Bench(Allocator& allocator) noexcept
        : memory(allocator), types(allocator), registration(types, allocator), schema(allocator),
          compiled(allocator), registry(allocator, types, {0x4f52, 1}),
          access(registry.OwnerAccess()), runtime(allocator, registry, access), reason(allocator) {
    }

    ~Bench() noexcept {
        static_cast<void>(registry.Shutdown(access));
        static_cast<void>(runtime.UnregisterClasses());
        static_cast<void>(registration.Unregister());
        static_cast<void>(types.Shutdown());
    }

    Bench(const Bench&) = delete;
    Bench& operator=(const Bench&) = delete;

    bool Start() noexcept {
        const NamedTypeId named[] = {
            {"IFixtureItemTaker", GeneratedType<IFixtureItemTaker>::Id()}};
        if (!generated::ReflectionTestFixtures::RegisterModuleTypes(registration) ||
            !ExpandSchema(types, named, SchemaText, schema)) {
            return FailWith("schema", schema.View());
        }

        module = compiled.Build(schema.View(), Program, "Main.spark", Manifest);
        if (module == nullptr) {
            return FailWith("compile", compiled.FirstDiagnostic());
        }

        auto linked = runtime.AddModule(*module, reason);
        if (!linked) {
            return FailWith("link", reason.View());
        }

        main = linked.Value();
        return runtime.RegisterClasses(*main, reason) || FailWith("register", reason.View());
    }

    template <class T>
    bool Make(TypeId type, RootRef<T>& root) noexcept {
        auto created = registry.NewObject<T>(access, type);
        if (!created) {
            return FailWith("make", ErrorCodeName(created.Error()));
        }

        root = Move(created.Value());
        return true;
    }

    // self의 interface 함수 Take를 item(null이면 없음)으로 부른다(C++ 리플렉션 함수 호출).
    ErrorCode Take(ObjectHandle self, ObjectHandle item) noexcept {
        auto found = types.FindFunctionByName(GeneratedType<IFixtureItemTaker>::Id(), "Take");
        if (!found) {
            return found.Error();
        }

        FunctionCall call(memory, Move(found.Value()));
        if (auto prepared = call.Prepare(); !prepared) {
            return prepared.Error();
        }

        FieldValue given(memory);
        given.kind = ValueKind::WeakObjectReference;
        given.reference = item;
        if (auto set = call.SetArgument(registry, access, 0, given); !set) {
            return set.Error();
        }

        auto invoked = call.Invoke(registry, access, self);
        return invoked ? ErrorCode::None : invoked.Error();
    }

    uint64 Vm(ObjectHandle handle) noexcept {
        auto vm = runtime.Host().ToVm(handle);
        return vm ? vm.Value() : 0;
    }

    // owner로 Entry의 name을 refs 인자로 부르고 반환 Scalar 0번을 돌려준다(실패하면 RunFailed).
    int64 Run(ObjectHandle owner, StringView name, Span<const uint64> refs = {}) noexcept {
        auto called = runtime.Session().Call(
            runtime.Session().Find(Vm(owner)), *main, FunctionNamed(main->Module(), name),
            Span<const uint64>(), refs, Span<sparks::VmBuffer* const>());
        if (!called || called.Value().outcome != sparks::VmOutcome::Returned) {
            static_cast<void>(FailWith("call", name));
            return RunFailed;
        }

        const auto returned = runtime.Session().Execution().ReturnedSlots();
        return returned.IsEmpty() ? 0 : static_cast<int64>(returned[0]);
    }

    // object의 필드 id를 읽은 약한 참조다(읽지 못하면 실패).
    Result<ObjectHandle> ReadReference(ObjectHandle object, Guid id) noexcept {
        FieldValue value(memory);
        const PathStep step{id};
        auto read = PathRead(registry, access, object, PropertyPath{Span<const PathStep>(&step, 1)},
                             value);
        if (!read) {
            return Result<ObjectHandle>::Failure(read.Error());
        }

        return Result<ObjectHandle>::Success(value.reference);
    }

    // 객체가 기록한 Show 결과다(Shelf가 아니면 실패).
    bool Shown(ObjectHandle shelf, ObjectHandle& shown, int32& shows) noexcept {
        auto borrow = registry.Resolve<ScriptItemShelf>(access, shelf);
        if (!borrow) {
            return false;
        }

        auto object = borrow.Value().Get();
        if (!object || object.Value() == nullptr) {
            return false;
        }

        shown = object.Value()->Shown();
        shows = object.Value()->Shows();
        return true;
    }

    Allocator& memory;
    TypeRegistry types;
    ModuleRegistration registration;
    StringBuilder<SchemaBytes> schema;
    Compiled compiled;
    const sparks::BytecodeModule* module = nullptr;
    ObjectRegistry registry;
    ObjectAccessContext access;
    ScriptRuntime runtime;
    StringBuilder<ReasonBytes> reason;
    const sparks::VmLinkedModule* main = nullptr;
};

const FieldSchema* FieldOf(const TypeLease& lease, Guid id) noexcept {
    const usize index = lease.FieldIndex(id);
    return index == TypeLease::NoField ? nullptr : &lease.Schema().fields[index];
}

} // namespace

// C++가 interface 함수 Take에 아무 객체를 넘기면 Sparks 구현이 `Object?`로 받고, `as?`로 원래
// 타입(Shelf)을 되찾는다. 다른 타입은 null, null은 항목 없음이다(ob-D1·ob-D2).
TEST(ScriptObjectRoot_InterfaceTakesAnyObject) {
    SystemAllocator allocator;
    Bench bench(allocator);
    REQUIRE(bench.Start());
    RootRef<ScriptItemShelf> entry;
    RootRef<ScriptItemShelf> shelf;
    RootRef<ScriptOverrideMute> mute;
    REQUIRE(bench.Make(EntryType, entry));
    REQUIRE(bench.Make(TypeIdOf<ScriptItemShelf>(), shelf));
    REQUIRE(bench.Make(TypeIdOf<ScriptOverrideMute>(), mute));
    const ObjectHandle self = entry.Handle();
    CHECK(bench.Run(self, "Entry.Kind") == NoItem);

    REQUIRE(bench.Take(self, shelf.Handle()) == ErrorCode::None);
    CHECK(bench.Run(self, "Entry.Kind") == ShelfItem);
    auto item = bench.ReadReference(self, ItemId);
    REQUIRE(item);
    CHECK(item.Value() == shelf.Handle());

    REQUIRE(bench.Take(self, mute.Handle()) == ErrorCode::None);
    CHECK(bench.Run(self, "Entry.Kind") == OtherItem);

    REQUIRE(bench.Take(self, ObjectHandle{}) == ErrorCode::None);
    CHECK(bench.Run(self, "Entry.Kind") == NoItem);
    item = bench.ReadReference(self, ItemId);
    REQUIRE(item);
    CHECK(item.Value().IsNull());

    // 받은 객체 둘이 `Array<Object>`에 남았다.
    CHECK(bench.Run(self, "Entry.SeenSlots") == 2);
}

// 스크립트가 ObjectHandle 인자 엔진 함수(Show)에 객체와 null을 넘긴다(ob-D4 — host는 타입을 묻지
// 않는다).
TEST(ScriptObjectRoot_ScriptPassesObjectToEngine) {
    SystemAllocator allocator;
    Bench bench(allocator);
    REQUIRE(bench.Start());
    RootRef<ScriptItemShelf> entry;
    RootRef<ScriptItemShelf> shelf;
    REQUIRE(bench.Make(EntryType, entry));
    REQUIRE(bench.Make(TypeIdOf<ScriptItemShelf>(), shelf));
    const ObjectHandle self = entry.Handle();

    const uint64 other[] = {bench.Vm(shelf.Handle())};
    REQUIRE(other[0] != 0);
    CHECK(bench.Run(self, "Entry.Pass", other) == 0);
    ObjectHandle shown;
    int32 shows = 0;
    REQUIRE(bench.Shown(self, shown, shows));
    CHECK(shown == shelf.Handle());
    CHECK(shows == 1);

    CHECK(bench.Run(self, "Entry.Clear") == 0);
    REQUIRE(bench.Shown(self, shown, shows));
    CHECK(shown.IsNull());
    CHECK(shows == 2);
}

// `Object?` 필드와 `Array<Object>` 필드는 대상 TypeId가 없는 약한 참조다(ob-D4 — 엔진
// WeakObjectRef<Object> 칸과 같다).
TEST(ScriptObjectRoot_FieldsAreUntargetedWeakReferences) {
    SystemAllocator allocator;
    Bench bench(allocator);
    REQUIRE(bench.Start());
    auto lease = bench.types.Acquire(EntryType);
    REQUIRE(lease);
    const FieldSchema* item = FieldOf(lease.Value(), ItemId);
    const FieldSchema* seen = FieldOf(lease.Value(), SeenId);
    REQUIRE(item);
    REQUIRE(seen);
    CHECK(item->value.kind == ValueKind::WeakObjectReference);
    CHECK(item->value.type == TypeId{});
    CHECK(seen->value.kind == ValueKind::Array);
    CHECK(seen->element.kind == ValueKind::WeakObjectReference);
    CHECK(seen->element.type == TypeId{});
}

} // namespace script_object_root_tests_file

#include <ReflectionTestFixtures/ScriptContainerFixture.generated.h>
#include <ReflectionTestFixtures/ReflectionTestFixtures.module.generated.h>
#include <Core/Error.h>
#include <Core/Memory/SystemAllocator.h>
#include <Object/FieldNotifications.h>
#include <Object/ModuleRegistration.h>
#include <Object/ObjectRegistry.h>
#include <Platform/Memory.h>
#include <ScriptRuntime/ScriptHost.h>
#include <ScriptRuntime/ScriptRuntime.h>
#include <SparksVm/Vm.h>
#include <TestSupport/Test.h>
#include "ScriptRuntimeTestSupport.h"

// ScriptRuntime EI2f6a(Docs/Design/ScriptRuntime/README.ko.md 12절 — 컨테이너 필드)의 시험이다:
// 엔진 Array·OrderedMap·OrderedSet 필드(ContainerTarget — ScriptContainerFixture.h)를 Sparks
// 컨테이너로 읽고 쓴다(수·문자열·vec3·struct·약한 참조 원소, 문자열 키 Map, 정수 Set), 통지 한 번,
// 원소 수 상한, 키 종류 거부.
using namespace rocks;
using namespace rocks::test::script_runtime;
using reflection_fixture::ContainerTarget;
using reflection_fixture::StructTarget;
namespace script_container_tests_file {

namespace {

constexpr usize SchemaBytes = 8192;

constexpr StringView SchemaText =
    R"({ "format": 1, "package": "Rocks", "module": "Fixture", "types": [
{ "name": "StructTarget", "id": @{StructTarget}, "kind": "object" },
{ "name": "Inner", "id": @{ScriptInner}, "kind": "struct", "fields": [
  { "name": "Depth", "id": @{ScriptInner.depth}, "type": "int32", "access": "readWrite" },
  { "name": "Tag", "id": @{ScriptInner.tag}, "type": "string", "access": "readWrite" } ] },
{ "name": "ContainerTarget", "id": @{ContainerTarget}, "kind": "object", "scriptExtensible": true, "fields": [
  { "name": "Numbers", "id": @{ContainerTarget.numbers}, "type": "Array<int32>", "access": "readWrite" },
  { "name": "Names", "id": @{ContainerTarget.names}, "type": "Array<string>", "access": "readWrite" },
  { "name": "Points", "id": @{ContainerTarget.points}, "type": "Array<vec3>", "access": "readWrite" },
  { "name": "Inners", "id": @{ContainerTarget.inners}, "type": "Array<Inner>", "access": "readWrite" },
  { "name": "Friends", "id": @{ContainerTarget.friends}, "type": "Array<StructTarget>", "access": "readWrite" },
  { "name": "Scores", "id": @{ContainerTarget.scores}, "type": "Map<string, int32>", "access": "readWrite" },
  { "name": "Tags", "id": @{ContainerTarget.tags}, "type": "Set<int32>", "access": "readWrite" },
  { "name": "Limited", "id": @{ContainerTarget.limited}, "type": "Array<int32>", "access": "readWrite" },
  { "name": "Owned", "id": @{ContainerTarget.owned}, "type": "Array<StructTarget>", "access": "readWrite" },
  { "name": "Named", "id": @{ContainerTarget.named}, "type": "Map<string, StructTarget>", "access": "readWrite" },
  { "name": "Links", "id": @{ContainerTarget.links}, "type": "Array<Link>", "access": "readWrite" } ], "functions": [
  { "name": "CopyNumbers", "id": @{ContainerTarget:CopyNumbers}, "returns": "Array<int32>" },
  { "name": "CopyNames", "id": @{ContainerTarget:CopyNames}, "returns": "Array<string>" },
  { "name": "CopyPoints", "id": @{ContainerTarget:CopyPoints}, "returns": "Array<vec3>" },
  { "name": "CopyInners", "id": @{ContainerTarget:CopyInners}, "returns": "Array<Inner>" },
  { "name": "CopyFriends", "id": @{ContainerTarget:CopyFriends}, "returns": "Array<StructTarget>" },
  { "name": "StoreNumbers", "id": @{ContainerTarget:StoreNumbers}, "parameters": [ { "name": "values", "type": "Array<int32>" } ] },
  { "name": "StoreNames", "id": @{ContainerTarget:StoreNames}, "parameters": [ { "name": "values", "type": "Array<string>" } ] },
  { "name": "StorePoints", "id": @{ContainerTarget:StorePoints}, "parameters": [ { "name": "values", "type": "Array<vec3>" } ] },
  { "name": "StoreInners", "id": @{ContainerTarget:StoreInners}, "parameters": [ { "name": "values", "type": "Array<Inner>" } ] },
  { "name": "StoreFriends", "id": @{ContainerTarget:StoreFriends}, "parameters": [ { "name": "values", "type": "Array<StructTarget>" } ] },
  { "name": "StoreMixed", "id": @{ContainerTarget:StoreMixed}, "parameters": [ { "name": "first", "type": "int32" },
    { "name": "newPoints", "type": "Array<vec3>" }, { "name": "text", "type": "string" },
    { "name": "newNumbers", "type": "Array<int32>" }, { "name": "scale", "type": "float64" } ], "returns": "int32" } ] },
{ "name": "Link", "id": @{ScriptLink}, "kind": "struct", "fields": [
  { "name": "Target", "id": @{ScriptLink.target}, "type": "StructTarget?", "access": "readWrite" },
  { "name": "Count", "id": @{ScriptLink.count}, "type": "int32", "access": "readWrite" } ] }
] })";

constexpr StringView Program = R"(class Bag : ContainerTarget {
    fn Fill(friend: StructTarget?) {
        Numbers = [3, 1, 2];
        Names = ["a", "", "c"];
        Points = [vec3(1.0, 2.0, 3.0)];
        Inners = [Inner(Depth: 4)];
        Scores = ["x": 1, "y": 2];
        var tags: Set<int32> = [];
        _ = tags.Add(5);
        _ = tags.Add(9);
        Tags = tags;
        if (let f = friend) {
            Friends = [f];
        }
    }

    fn NumberAt(i: int): int32 {
        if (let v = Numbers[i]) {
            return v;
        }

        return -1;
    }

    fn NameCount(): int {
        return Names.Count;
    }

    fn PointZ(): float {
        if (let p = Points[0]) {
            return p.Z;
        }

        return -1.0;
    }

    fn InnerTag(): string {
        if (let i = Inners[0]) {
            return i.Tag;
        }

        return "none";
    }

    fn ScoreOf(k: string): int32 {
        if (let v = Scores[k]) {
            return v;
        }

        return -1;
    }

    fn HasTag(t: int32): bool {
        return Tags.Contains(t);
    }

    fn FriendAlive(): bool {
        return Friends[0] != null;
    }

    fn ClearAll() {
        Numbers = [];
        var empty: Map<string, int32> = [];
        Scores = empty;
    }

    fn FillOwned(a: StructTarget?, b: StructTarget?) {
        if (let x = a) {
            if (let y = b) {
                Owned = [x, y];
                Named = ["first": x];
                Links = [Link(Target: y, Count: 2)];
            }
        }
    }

    fn OwnedAlive(): bool {
        return Owned[1] != null;
    }

    fn TooMany() {
        Limited = [1, 2, 3, 4];
    }

    fn CopiedCount(): int {
        return CopyNumbers().Count;
    }

    fn CopiedNumberAt(i: int): int32 {
        if (let v = CopyNumbers()[i]) {
            return v;
        }

        return -1;
    }

    fn CopiedName(i: int): string {
        if (let v = CopyNames()[i]) {
            return v;
        }

        return "none";
    }

    fn CopiedPointZ(): float {
        if (let p = CopyPoints()[0]) {
            return p.Z;
        }

        return -1.0;
    }

    fn CopiedInnerTag(): string {
        if (let i = CopyInners()[0]) {
            return i.Tag;
        }

        return "none";
    }

    fn CopiedInnerDepth(): int32 {
        if (let i = CopyInners()[0]) {
            return i.Depth;
        }

        return -1;
    }

    fn CopiedFriendAlive(): bool {
        return CopyFriends()[0] != null;
    }
}

class Sender : ContainerTarget {
    fn SendAll(friend: StructTarget?) {
        StoreNumbers([7, -2, 5]);
        StoreNames(["x", "", "long enough to leave the inline buffer"]);
        StorePoints([vec3(1.0, 2.0, 3.0), vec3(-4.0, 5.5, 6.0)]);
        StoreInners([Inner(Depth: 4, Tag: "a"), Inner(Depth: 9)]);
        if (let f = friend) {
            StoreFriends([f, f]);
        }
    }

    fn SendEmpty() {
        StoreNumbers([]);
        StoreNames([]);
        StorePoints([]);
        StoreInners([]);
        StoreFriends([]);
    }

    fn SendMixed(): int32 {
        return StoreMixed(100, [vec3(0.0, 0.0, 8.0)], "four", [1, 2], 30.0);
    }

    fn SendOwnField(): int {
        StoreNumbers([1, 2, 3]);
        StoreNumbers(Numbers);
        return Numbers.Count;
    }

    fn SendTooLarge() {
        StorePoints([vec3(1.0e200, 0.0, 0.0)]);
    }
}
)";

constexpr StringView Manifest = R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Main.Bag", "id": "00000000000000000000000000000b01", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Main.Sender", "id": "00000000000000000000000000000b02", "aliases": [], "retired": false }
] })json";

constexpr TypeId BagType{0, 0xb01};
constexpr TypeId SenderType{0, 0xb02};

const ContainerTarget* Read(ObjectRegistry& registry, ObjectHandle handle) noexcept {
    auto borrow = registry.Resolve<ContainerTarget>(registry.OwnerAccess(), handle);
    if (!borrow) {
        return nullptr;
    }

    auto target = borrow.Value().Get();
    return target ? target.Value() : nullptr;
}

Guid FieldIdOf(TypeRegistry& types, StringView name) noexcept {
    auto lease = types.Acquire(TypeIdOf<ContainerTarget>());
    if (!lease) {
        return Guid{};
    }

    for (const FieldSchema& entry : lease.Value().Schema().fields) {
        if (StringView(entry.name.Data(), entry.name.Size()) == name) {
            return entry.id;
        }
    }

    return Guid{};
}

Guid FunctionIdOf(TypeRegistry& types, StringView name) noexcept {
    auto lease = types.Acquire(TypeIdOf<ContainerTarget>());
    if (!lease) {
        return Guid{};
    }

    for (const FunctionSchema& entry : lease.Value().Schema().functions) {
        if (StringView(entry.name.Data(), entry.name.Size()) == name) {
            return entry.id;
        }
    }

    return Guid{};
}

} // namespace

// 컨테이너 필드 쓰기·읽기(원소 종류별), Map·Set, 통지 한 번, 비우기, 원소 수 상한, 키 종류 거부,
// Array 함수 결과(원소 종류별·빈 배열·건너뛴 호출·서술자 불일치 — 27장 31.4절 i3-D5).
TEST(ScriptContainer_MapsContainerFields) {
    SystemAllocator allocator;
    TypeRegistry types(allocator);
    ModuleRegistration registration(types, allocator);
    REQUIRE(generated::ReflectionTestFixtures::RegisterModuleTypes(registration));
    {
        ObjectRegistry registry(allocator, types, {0x5343, 8});
        const ObjectAccessContext access = registry.OwnerAccess();
        StringBuilder<SchemaBytes> schema(allocator);
        REQUIRE(ExpandSchema(types, {}, SchemaText, schema));
        Compiled compiled(allocator);
        const sparks::BytecodeModule* module =
            compiled.Build(schema.View(), Program, "Main.spark", Manifest);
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
        REQUIRE(runtime.RegisterClasses(*linked.Value(), reason));
        {
            auto bag = registry.NewObject<ContainerTarget>(access, BagType, {}, {});
            auto friendObject =
                registry.NewObject<StructTarget>(access, TypeIdOf<StructTarget>(), {}, {});
            REQUIRE(bag);
            REQUIRE(friendObject);
            const ObjectHandle handle = bag.Value().Handle();
            const uint32 instance = runtime.Session().Find(runtime.Host().ToVm(handle).Value());
            REQUIRE(instance != sparks::NoBytecodeIndex);
            const auto method = [&](StringView name, Span<const uint64> scalars,
                                    Span<const uint64> refs) noexcept {
                auto called = runtime.Session().Call(
                    instance, *linked.Value(), FunctionNamed(*module, name), scalars, refs, {});
                return called && called.Value().outcome == sparks::VmOutcome::Returned;
            };
            const auto returned = [&]() noexcept {
                return runtime.Session().Execution().ReturnedSlots()[0];
            };
            int32 numberChanges = 0;
            auto subscribed =
                registry.TrySubscribe(access, handle, NotifyTarget{FieldIdOf(types, "numbers")},
                                      FieldChangeDelegate::CreateLambda(
                                          [&](ObjectHandle, Guid) noexcept { ++numberChanges; }));
            REQUIRE(subscribed);

            const uint64 friendRef[] = {runtime.Host().ToVm(friendObject.Value().Handle()).Value()};
            REQUIRE(method("Bag.Fill", {}, friendRef));
            CHECK(numberChanges == 1);
            {
                const ContainerTarget* fields = Read(registry, handle);
                REQUIRE(fields);
                REQUIRE(fields->numbers.Size() == 3);
                CHECK(fields->numbers[0] == 3 && fields->numbers[1] == 1 &&
                      fields->numbers[2] == 2);
                REQUIRE(fields->names.Size() == 3);
                CHECK(fields->names[1].ByteCount() == 0);
                CHECK(fields->names[2].View() == StringView("c"));
                REQUIRE(fields->points.Size() == 1);
                CHECK(fields->points[0].z == 3.0f);
                REQUIRE(fields->inners.Size() == 1);
                CHECK(fields->inners[0].depth == 4);
                // struct 원소의 대응 멤버는 스크립트 값(기본값 포함)이다.
                CHECK(fields->inners[0].tag.View() == StringView("inner"));
                CHECK(fields->scores.Count() == 2);
                CHECK(fields->tags.Count() == 2);
                REQUIRE(fields->friends.Size() == 1);
                CHECK(fields->friends[0].Handle() == friendObject.Value().Handle());
            }

            // 읽기(원소마다 경로 → VM 컨테이너).
            const uint64 one[] = {1};
            REQUIRE(method("Bag.NumberAt", one, {}));
            CHECK(returned() == 1);
            REQUIRE(method("Bag.NameCount", {}, {}));
            CHECK(returned() == 3);
            REQUIRE(method("Bag.PointZ", {}, {}));
            CHECK(platform::BitCast<double>(returned()) == 3.0);
            REQUIRE(method("Bag.InnerTag", {}, {}));
            Span<sparks::VmBuffer* const> text = runtime.Session().Execution().ReturnedBuffers();
            REQUIRE(text.Size() == 1);
            CHECK(sparks::VmStringOf(text[0]) == StringView("inner"));
            runtime.Session().Execution().ReleaseReturned();
            const uint64 nine[] = {9};
            REQUIRE(method("Bag.HasTag", nine, {}));
            CHECK(returned() == 1);
            REQUIRE(method("Bag.FriendAlive", {}, {}));
            CHECK(returned() == 1);

            // Array 함수 결과(27장 31.4절 i3-D3): 원소마다 VM 배열로 읽는다.
            const auto returnedText = [&]() noexcept {
                Span<sparks::VmBuffer* const> buffers =
                    runtime.Session().Execution().ReturnedBuffers();
                const bool same = buffers.Size() == 1;
                String copy(allocator);
                if (same) {
                    static_cast<void>(copy.TryAssign(sparks::VmStringOf(buffers[0])));
                }

                runtime.Session().Execution().ReleaseReturned();
                return copy;
            };
            const uint64 two[] = {2};
            REQUIRE(method("Bag.CopiedCount", {}, {}));
            CHECK(returned() == 3);
            REQUIRE(method("Bag.CopiedNumberAt", two, {}));
            CHECK(returned() == 2);
            REQUIRE(method("Bag.CopiedName", two, {}));
            CHECK(returnedText().View() == StringView("c"));
            REQUIRE(method("Bag.CopiedName", one, {}));
            CHECK(returnedText().View() == StringView(""));
            REQUIRE(method("Bag.CopiedPointZ", {}, {}));
            CHECK(platform::BitCast<double>(returned()) == 3.0);
            REQUIRE(method("Bag.CopiedInnerDepth", {}, {}));
            CHECK(returned() == 4);
            REQUIRE(method("Bag.CopiedInnerTag", {}, {}));
            CHECK(returnedText().View() == StringView("inner"));
            REQUIRE(method("Bag.CopiedFriendAlive", {}, {}));
            CHECK(returned() == 1);

            // 파괴 지연 대상의 건너뛴 호출은 빈 배열이다(i3-D3).
            runtime.Host().SetPendingDestroyQuery([](void*, ObjectHandle) noexcept { return true; },
                                                  nullptr);
            REQUIRE(method("Bag.CopiedCount", {}, {}));
            CHECK(returned() == 0);
            runtime.Host().SetPendingDestroyQuery(nullptr, nullptr);

            // 비우기(빈 컨테이너 — Clear만).
            REQUIRE(method("Bag.ClearAll", {}, {}));
            CHECK(numberChanges == 2);
            {
                const ContainerTarget* fields = Read(registry, handle);
                REQUIRE(fields);
                CHECK(fields->numbers.Size() == 0);
                CHECK(fields->scores.Count() == 0);
            }

            REQUIRE(method("Bag.CopiedCount", {}, {}));
            CHECK(returned() == 0);

            // Registry 컨테이너(12절 EI2f6b): 강한 참조 Array·Map, 참조 struct Array — 통지 한 번.
            auto second =
                registry.NewObject<StructTarget>(access, TypeIdOf<StructTarget>(), {}, {});
            REQUIRE(second);
            int32 ownedChanges = 0;
            auto ownedSubscribed =
                registry.TrySubscribe(access, handle, NotifyTarget{FieldIdOf(types, "owned")},
                                      FieldChangeDelegate::CreateLambda(
                                          [&](ObjectHandle, Guid) noexcept { ++ownedChanges; }));
            REQUIRE(ownedSubscribed);
            const uint64 pair[] = {runtime.Host().ToVm(friendObject.Value().Handle()).Value(),
                                   runtime.Host().ToVm(second.Value().Handle()).Value()};
            REQUIRE(method("Bag.FillOwned", {}, pair));
            CHECK(ownedChanges == 1);
            {
                const ContainerTarget* fields = Read(registry, handle);
                REQUIRE(fields);
                CHECK(fields->owned.Size() == 2);
                CHECK(fields->named.Count() == 1);
                CHECK(fields->links.Size() == 1);
            }

            REQUIRE(method("Bag.OwnedAlive", {}, {}));
            CHECK(returned() == 1);

            // 원소 수 상한(MaxElements 3)을 넘는 쓰기는 B33 경고·값 유지다.
            REQUIRE(method("Bag.TooMany", {}, {}));
            {
                const ContainerTarget* fields = Read(registry, handle);
                REQUIRE(fields);
                CHECK(fields->limited.Size() == 0);
            }

            // 묶기: Guid 키 Map은 Sparks Map 키가 될 수 없다.
            ScriptHost host(allocator, registry, access);
            StringBuilder<256> why(allocator);
            sparks::VmBindRequest request;
            request.kind = sparks::BytecodeRefKind::Field;
            request.owner = sparks::BytecodeStableId{TypeIdOf<ContainerTarget>().high,
                                                     TypeIdOf<ContainerTarget>().low};
            const Guid guidKeyed = FieldIdOf(types, "guidKeyed");
            request.id = sparks::BytecodeStableId{guidKeyed.high, guidKeyed.low};
            request.name = "ContainerTarget.GuidKeyed";
            request.descriptor = ">M<st,i32>";
            CHECK(host.Bind(request, why).Error() == ErrorCode::Unsupported);

            // 묶기: Array 결과의 원소 글자가 어긋나면 거부한다(엔진 원소는 i32).
            request.kind = sparks::BytecodeRefKind::NativeFunction;
            const Guid copyNumbers = FunctionIdOf(types, "CopyNumbers");
            request.id = sparks::BytecodeStableId{copyNumbers.high, copyNumbers.low};
            request.name = "ContainerTarget.CopyNumbers";
            request.descriptor = "x>A<i64>";
            why.Clear();
            CHECK(host.Bind(request, why).Error() == ErrorCode::InvalidArgument);
        }

        REQUIRE(registry.Shutdown(access));
        REQUIRE(runtime.UnregisterClasses());
    }

    REQUIRE(registration.Unregister());
    REQUIRE(types.Shutdown());
}

// 스크립트가 엔진 함수에 배열을 넘긴다(27장 31.6절): 원소 종류마다 C++ 값, 빈 배열, 다른 인자와
// 섞인 순서, 자기 필드를 읽은 배열, 엔진 정밀도를 넘는 원소와 어긋난 서술자의 거부.
TEST(ScriptContainer_PassesArraysToEngineFunctions) {
    SystemAllocator allocator;
    TypeRegistry types(allocator);
    ModuleRegistration registration(types, allocator);
    REQUIRE(generated::ReflectionTestFixtures::RegisterModuleTypes(registration));
    {
        ObjectRegistry registry(allocator, types, {0x5344, 8});
        const ObjectAccessContext access = registry.OwnerAccess();
        StringBuilder<SchemaBytes> schema(allocator);
        REQUIRE(ExpandSchema(types, {}, SchemaText, schema));
        Compiled compiled(allocator);
        const sparks::BytecodeModule* module =
            compiled.Build(schema.View(), Program, "Main.spark", Manifest);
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
        REQUIRE(runtime.RegisterClasses(*linked.Value(), reason));
        {
            auto sender = registry.NewObject<ContainerTarget>(access, SenderType, {}, {});
            auto friendObject =
                registry.NewObject<StructTarget>(access, TypeIdOf<StructTarget>(), {}, {});
            REQUIRE(sender);
            REQUIRE(friendObject);
            const ObjectHandle handle = sender.Value().Handle();
            const uint32 instance = runtime.Session().Find(runtime.Host().ToVm(handle).Value());
            REQUIRE(instance != sparks::NoBytecodeIndex);
            const auto ends = [&](StringView name, Span<const uint64> refs,
                                  sparks::VmOutcome outcome) noexcept {
                auto called = runtime.Session().Call(instance, *linked.Value(),
                                                     FunctionNamed(*module, name), {}, refs, {});
                return called && called.Value().outcome == outcome;
            };
            const auto returned = [&]() noexcept {
                return runtime.Session().Execution().ReturnedSlots()[0];
            };

            const uint64 friendRef[] = {runtime.Host().ToVm(friendObject.Value().Handle()).Value()};
            REQUIRE(ends("Sender.SendAll", friendRef, sparks::VmOutcome::Returned));
            {
                const ContainerTarget* fields = Read(registry, handle);
                REQUIRE(fields);
                REQUIRE(fields->numbers.Size() == 3);
                CHECK(fields->numbers[0] == 7 && fields->numbers[1] == -2 &&
                      fields->numbers[2] == 5);
                REQUIRE(fields->names.Size() == 3);
                CHECK(fields->names[0].View() == StringView("x"));
                CHECK(fields->names[1].IsEmpty());
                CHECK(fields->names[2].View() ==
                      StringView("long enough to leave the inline buffer"));
                REQUIRE(fields->points.Size() == 2);
                CHECK(fields->points[0].x == 1.0f && fields->points[0].y == 2.0f &&
                      fields->points[0].z == 3.0f);
                CHECK(fields->points[1].x == -4.0f && fields->points[1].y == 5.5f &&
                      fields->points[1].z == 6.0f);
                REQUIRE(fields->inners.Size() == 2);
                CHECK(fields->inners[0].depth == 4);
                CHECK(fields->inners[0].tag.View() == StringView("a"));
                CHECK(fields->inners[1].depth == 9);
                CHECK(fields->inners[1].tag.View() == StringView("inner"));
                REQUIRE(fields->friends.Size() == 2);
                CHECK(fields->friends[0].Handle() == friendObject.Value().Handle());
                CHECK(fields->friends[1].Handle() == friendObject.Value().Handle());
            }

            // 다른 bank의 인자 사이에 낀 배열이다(100 + 4 byte + 30).
            REQUIRE(ends("Sender.SendMixed", {}, sparks::VmOutcome::Returned));
            CHECK(returned() == 134);
            {
                const ContainerTarget* fields = Read(registry, handle);
                REQUIRE(fields);
                REQUIRE(fields->points.Size() == 1);
                CHECK(fields->points[0].z == 8.0f);
                REQUIRE(fields->numbers.Size() == 2);
                CHECK(fields->numbers[0] == 1 && fields->numbers[1] == 2);
            }

            // 필드를 읽은 배열을 그 필드를 비우는 함수에 넘긴다(인자는 필드와 다른 저장소다).
            REQUIRE(ends("Sender.SendOwnField", {}, sparks::VmOutcome::Returned));
            CHECK(returned() == 3);

            // float로 담을 수 없는 원소는 계약 위반이고 함수를 부르지 않는다(필드 그대로).
            CHECK(ends("Sender.SendTooLarge", {}, sparks::VmOutcome::Faulted));
            {
                const ContainerTarget* fields = Read(registry, handle);
                REQUIRE(fields);
                REQUIRE(fields->points.Size() == 1);
                CHECK(fields->points[0].z == 8.0f);
            }

            REQUIRE(ends("Sender.SendEmpty", {}, sparks::VmOutcome::Returned));
            {
                const ContainerTarget* fields = Read(registry, handle);
                REQUIRE(fields);
                CHECK(fields->numbers.IsEmpty() && fields->names.IsEmpty() &&
                      fields->points.IsEmpty() && fields->inners.IsEmpty() &&
                      fields->friends.IsEmpty());
            }

            // 묶기: 배열 인자의 원소 글자가 어긋나면 거부하고 같으면 받는다.
            ScriptHost host(allocator, registry, access);
            StringBuilder<256> why(allocator);
            sparks::VmBindRequest request;
            request.kind = sparks::BytecodeRefKind::NativeFunction;
            request.owner = sparks::BytecodeStableId{TypeIdOf<ContainerTarget>().high,
                                                     TypeIdOf<ContainerTarget>().low};
            const Guid store = FunctionIdOf(types, "StoreNumbers");
            request.id = sparks::BytecodeStableId{store.high, store.low};
            request.name = "ContainerTarget.StoreNumbers";
            request.descriptor = "x,A<i64>>void";
            CHECK(host.Bind(request, why).Error() == ErrorCode::InvalidArgument);
            request.descriptor = "x,A<i32>>void";
            why.Clear();
            CHECK(host.Bind(request, why));
        }

        REQUIRE(registry.Shutdown(access));
        REQUIRE(runtime.UnregisterClasses());
    }

    REQUIRE(registration.Unregister());
    REQUIRE(types.Shutdown());
}

} // namespace script_container_tests_file

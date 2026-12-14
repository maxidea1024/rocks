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

constexpr usize SchemaBytes = 4096;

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
  { "name": "CopyFriends", "id": @{ContainerTarget:CopyFriends}, "returns": "Array<StructTarget>" } ] },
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
)";

constexpr StringView Manifest = R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Main.Bag", "id": "00000000000000000000000000000b01", "aliases": [], "retired": false }
] })json";

constexpr TypeId BagType{0, 0xb01};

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
            request.kind = sparks::BytecodeRefKind::Function;
            const Guid copyNumbers = FunctionIdOf(types, "CopyNumbers");
            request.id = sparks::BytecodeStableId{copyNumbers.high, copyNumbers.low};
            request.name = "ContainerTarget.CopyNumbers";
            request.descriptor = "x>A<i64>";
            why.Clear();
            CHECK(!host.Bind(request, why));
        }

        REQUIRE(registry.Shutdown(access));
        REQUIRE(runtime.UnregisterClasses());
    }

    REQUIRE(registration.Unregister());
    REQUIRE(types.Shutdown());
}

} // namespace script_container_tests_file

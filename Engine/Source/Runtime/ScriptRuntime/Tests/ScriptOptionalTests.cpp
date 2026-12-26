#include <ReflectionTestFixtures/ScriptOptionalFixture.generated.h>
#include <ReflectionTestFixtures/ReflectionTestFixtures.module.generated.h>
#include <Core/Error.h>
#include <Core/Memory/SystemAllocator.h>
#include <Object/FieldNotifications.h>
#include <Object/ModuleRegistration.h>
#include <Object/ObjectRegistry.h>
#include <Platform/Memory.h>
#include <ScriptRuntime/ScriptRuntime.h>
#include <SparksVm/Vm.h>
#include <TestSupport/Test.h>
#include "ScriptRuntimeTestSupport.h"

// ScriptRuntime EI2f5e(Docs/Design/ScriptRuntime/README.ko.md 12절 — Optional)의 시험이다: 엔진
// Optional 필드(OptionalTarget — ScriptOptionalFixture.h)를 Sparks `T?`로 읽고 쓴다 — 단일 값
// 내부(수·문자열)는 present, aggregate 내부(vec3·struct)는 Emplace·Reset, Optional 인자·반환, VM이
// 만들 수 없는 값의 거부, 파괴 지연의 없음.
using namespace rocks;
using namespace rocks::test::script_runtime;
using reflection_fixture::OptionalTarget;
namespace script_optional_tests_file {

namespace {

constexpr usize SchemaBytes = 4096;

constexpr StringView SchemaText =
    R"({ "format": 1, "package": "Rocks", "module": "Fixture", "types": [
{ "name": "Inner", "id": @{ScriptInner}, "kind": "struct", "fields": [
  { "name": "Depth", "id": @{ScriptInner.depth}, "type": "int32", "access": "readWrite" },
  { "name": "Tag", "id": @{ScriptInner.tag}, "type": "string", "access": "readWrite" } ] },
{ "name": "OptionalTarget", "id": @{OptionalTarget}, "kind": "object", "scriptExtensible": true, "fields": [
  { "name": "Count", "id": @{OptionalTarget.count}, "type": "int32?", "access": "readWrite" },
  { "name": "Ratio", "id": @{OptionalTarget.ratio}, "type": "float32?", "access": "readWrite" },
  { "name": "Label", "id": @{OptionalTarget.label}, "type": "string?", "access": "readWrite" },
  { "name": "Offset", "id": @{OptionalTarget.offset}, "type": "vec3?", "access": "readWrite" },
  { "name": "Nested", "id": @{OptionalTarget.inner}, "type": "Inner?", "access": "readWrite" } ], "functions": [
  { "name": "Twice", "id": @{OptionalTarget:Twice}, "parameters": [ { "name": "value", "type": "int32?" } ], "returns": "int32?" },
  { "name": "MakeInner", "id": @{OptionalTarget:MakeInner}, "parameters": [ { "name": "depth", "type": "int32" } ], "returns": "Inner?" },
  { "name": "MakePoint", "id": @{OptionalTarget:MakePoint}, "parameters": [ { "name": "x", "type": "float32" } ], "returns": "vec3?" } ] }
] })";

constexpr StringView Program = R"(class Keeper : OptionalTarget {
    fn GCount(): int32? {
        return Count;
    }

    fn SCount(v: int32?) {
        Count = v;
    }

    fn SRatio(v: float32?) {
        Ratio = v;
    }

    fn GLabel(): string? {
        return Label;
    }

    fn SLabelEmpty() {
        Label = "";
    }

    fn SLabelText() {
        Label = "hi";
    }

    fn ClearLabel() {
        Label = null;
    }

    fn GOffset(): vec3? {
        return Offset;
    }

    fn SOffset() {
        Offset = vec3(1.0, 2.0, 3.0);
    }

    fn ClearOffset() {
        Offset = null;
    }

    fn SetNested() {
        Nested = Inner(Depth: 3);
    }

    fn NestedDepth(): int32 {
        if (let n = Nested) {
            return n.Depth;
        }

        return -1;
    }

    fn ClearNested() {
        Nested = null;
    }

    fn CallTwice(v: int32?): int32? {
        return Twice(v);
    }

    fn MadeDepth(d: int32): int32 {
        if (let n = MakeInner(d)) {
            return n.Depth;
        }

        return -1;
    }

    fn MadeTagOk(d: int32): bool {
        if (let n = MakeInner(d)) {
            return n.Tag == "made";
        }

        return false;
    }

    fn MadePoint(x: float32): vec3? {
        return MakePoint(x);
    }
}
)";

constexpr StringView Manifest = R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Main.Keeper", "id": "00000000000000000000000000000901", "aliases": [], "retired": false }
] })json";

constexpr TypeId KeeperType{0, 0x901};

const OptionalTarget* Read(ObjectRegistry& registry, ObjectHandle handle) noexcept {
    auto borrow = registry.Resolve<OptionalTarget>(registry.OwnerAccess(), handle);
    if (!borrow) {
        return nullptr;
    }

    auto target = borrow.Value().Get();
    return target ? target.Value() : nullptr;
}

Guid FieldIdOf(TypeRegistry& types, StringView name) noexcept {
    auto lease = types.Acquire(TypeIdOf<OptionalTarget>());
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

} // namespace

// Optional 필드 읽기·쓰기(단일 값·문자열·vec3·struct), 인자·반환, 거부, 파괴 지연.
TEST(ScriptOptional_MapsOptionalValues) {
    SystemAllocator allocator;
    TypeRegistry types(allocator);
    ModuleRegistration registration(types, allocator);
    REQUIRE(generated::ReflectionTestFixtures::RegisterModuleTypes(registration));
    {
        ObjectRegistry registry(allocator, types, {0x534F, 6});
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
            const auto fresh = [&](ObjectHandle& handle) noexcept {
                auto made = registry.NewObject<OptionalTarget>(access, KeeperType, {}, {});
                if (!made) {
                    return sparks::NoBytecodeIndex;
                }

                handle = made.Value().Handle();
                return runtime.Session().Find(runtime.Host().ToVm(handle).Value());
            };
            const auto callOn = [&](uint32 target, StringView method, Span<const uint64> scalars,
                                    sparks::VmOutcome expected =
                                        sparks::VmOutcome::Returned) noexcept {
                StringBuilder<64> qualified(allocator);
                qualified.Append("Keeper.").Append(method);
                auto called = runtime.Session().Call(target, *linked.Value(),
                                                     FunctionNamed(*module, qualified.View()),
                                                     scalars, {}, {});
                return called && called.Value().outcome == expected;
            };
            const auto returned = [&](usize index) noexcept {
                return runtime.Session().Execution().ReturnedSlots()[index];
            };

            ObjectHandle handle{};
            const uint32 instance = fresh(handle);
            REQUIRE(instance != sparks::NoBytecodeIndex);

            // 단일 값 내부: unset 읽기는 [0, 0], 쓰기 있음·없음.
            REQUIRE(callOn(instance, "GCount", {}));
            CHECK(returned(0) == 0 && returned(1) == 0);
            const uint64 five[] = {1, 5};
            REQUIRE(callOn(instance, "SCount", five));
            REQUIRE(callOn(instance, "GCount", {}));
            CHECK(returned(0) == 1 && returned(1) == 5);
            {
                const OptionalTarget* fields = Read(registry, handle);
                REQUIRE(fields);
                CHECK(fields->count.HasValue() && fields->count.Value() == 5);
            }

            const uint64 none[] = {0, 0};
            REQUIRE(callOn(instance, "SCount", none));
            {
                const OptionalTarget* fields = Read(registry, handle);
                REQUIRE(fields);
                CHECK(!fields->count.HasValue());
            }

            // 문자열 내부: null이 없음, 빈 글자도 있음.
            REQUIRE(callOn(instance, "GLabel", {}));
            CHECK(runtime.Session().Execution().ReturnedBuffers()[0] == nullptr);
            REQUIRE(callOn(instance, "SLabelEmpty", {}));
            {
                const OptionalTarget* fields = Read(registry, handle);
                REQUIRE(fields);
                CHECK(fields->label.HasValue() && fields->label.Value().ByteCount() == 0);
            }

            REQUIRE(callOn(instance, "GLabel", {}));
            CHECK(runtime.Session().Execution().ReturnedBuffers()[0] != nullptr);
            runtime.Session().Execution().ReleaseReturned();
            REQUIRE(callOn(instance, "SLabelText", {}));
            REQUIRE(callOn(instance, "ClearLabel", {}));
            {
                const OptionalTarget* fields = Read(registry, handle);
                REQUIRE(fields);
                CHECK(!fields->label.HasValue());
            }

            // 수학 미러 내부: Emplace·Reset, 읽기 [있음, x, y, z].
            REQUIRE(callOn(instance, "GOffset", {}));
            CHECK(returned(0) == 0 && returned(3) == 0);
            REQUIRE(callOn(instance, "SOffset", {}));
            REQUIRE(callOn(instance, "GOffset", {}));
            CHECK(returned(0) == 1);
            CHECK(platform::BitCast<double>(returned(3)) == 3.0);
            REQUIRE(callOn(instance, "ClearOffset", {}));
            {
                const OptionalTarget* fields = Read(registry, handle);
                REQUIRE(fields);
                CHECK(!fields->offset.HasValue());
            }

            // struct 내부: 상자 하나로 Emplace·멤버 쓰기·Reset, 통지 한 번씩.
            int32 nestedChanges = 0;
            auto subscribed =
                registry.TrySubscribe(access, handle, NotifyTarget{FieldIdOf(types, "inner")},
                                      FieldChangeDelegate::CreateLambda(
                                          [&](ObjectHandle, Guid) noexcept { ++nestedChanges; }));
            REQUIRE(subscribed);
            REQUIRE(callOn(instance, "NestedDepth", {}));
            CHECK(static_cast<int64>(returned(0)) == -1);
            REQUIRE(callOn(instance, "SetNested", {}));
            CHECK(nestedChanges == 1);
            {
                const OptionalTarget* fields = Read(registry, handle);
                REQUIRE(fields);
                REQUIRE(fields->inner.HasValue());
                CHECK(fields->inner.Value().depth == 3);
                CHECK(fields->inner.Value().tag.View() == StringView("inner"));
            }

            REQUIRE(callOn(instance, "NestedDepth", {}));
            CHECK(returned(0) == 3);
            REQUIRE(callOn(instance, "ClearNested", {}));
            CHECK(nestedChanges == 2);
            {
                const OptionalTarget* fields = Read(registry, handle);
                REQUIRE(fields);
                CHECK(!fields->inner.HasValue());
            }

            // Optional 인자·반환.
            const uint64 four[] = {1, 4};
            REQUIRE(callOn(instance, "CallTwice", four));
            CHECK(returned(0) == 1 && returned(1) == 8);
            REQUIRE(callOn(instance, "CallTwice", none));
            CHECK(returned(0) == 0 && returned(1) == 0);

            // Optional<엔진 struct> 반환(27장 31.1절 i-D5): 있으면 멤버를 읽고, 없으면 null이다.
            const uint64 depthFive[] = {5};
            const uint64 negative[] = {static_cast<uint64>(int64{-1})};
            REQUIRE(callOn(instance, "MadeDepth", depthFive));
            CHECK(returned(0) == 5);
            REQUIRE(callOn(instance, "MadeTagOk", depthFive));
            CHECK(returned(0) == 1);
            REQUIRE(callOn(instance, "MadeDepth", negative));
            CHECK(static_cast<int32>(returned(0)) == -1);
            REQUIRE(callOn(instance, "MadeTagOk", negative));
            CHECK(returned(0) == 0);

            // Optional<수학 값> 반환(27장 31.5절): 있으면 [있음, 성분…], 없으면 모두 0이다.
            const uint64 pointAtFour[] = {platform::BitCast<uint64>(4.0)};
            REQUIRE(callOn(instance, "MadePoint", pointAtFour));
            CHECK(returned(0) == 1 && platform::BitCast<double>(returned(1)) == 4.0);
            CHECK(platform::BitCast<double>(returned(3)) == 3.0);
            const uint64 pointAtMinusOne[] = {platform::BitCast<uint64>(-1.0)};
            REQUIRE(callOn(instance, "MadePoint", pointAtMinusOne));
            for (usize index = 0; index < 4; ++index) {
                CHECK(returned(index) == 0);
            }

            // 파괴 지연 대상의 Optional 반환 함수는 부르지 않고 없음을 돌려준다.
            int32 calls = 0;
            {
                const OptionalTarget* fields = Read(registry, handle);
                REQUIRE(fields);
                calls = fields->calls;
            }

            runtime.Host().SetPendingDestroyQuery([](void*, ObjectHandle) noexcept { return true; },
                                                  nullptr);
            REQUIRE(callOn(instance, "CallTwice", four));
            CHECK(returned(0) == 0 && returned(1) == 0);
            runtime.Host().SetPendingDestroyQuery(nullptr, nullptr);
            {
                const OptionalTarget* fields = Read(registry, handle);
                REQUIRE(fields);
                CHECK(fields->calls == calls);
            }

            // VM이 만들 수 없는 값(표지 0·1 밖, 0이 아닌 slot을 단 없음)은 계약 위반이고 필드는
            // 그대로다(새 객체 — 세 번째 fault 격리).
            {
                ObjectHandle other{};
                const uint32 target = fresh(other);
                REQUIRE(target != sparks::NoBytecodeIndex);
                const uint64 strange[] = {2, 5};
                const uint64 dirty[] = {0, 5};
                CHECK(callOn(target, "SCount", strange, sparks::VmOutcome::Faulted));
                CHECK(callOn(target, "SCount", dirty, sparks::VmOutcome::Faulted));
                const OptionalTarget* fields = Read(registry, other);
                REQUIRE(fields);
                CHECK(!fields->count.HasValue());
            }
        }

        REQUIRE(registry.Shutdown(access));
        REQUIRE(runtime.UnregisterClasses());
    }

    REQUIRE(registration.Unregister());
    REQUIRE(types.Shutdown());
}

} // namespace script_optional_tests_file

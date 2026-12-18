#include <ReflectionTestFixtures/FunctionFixture.generated.h>
#include <ReflectionTestFixtures/ReflectionTestFixtures.module.generated.h>
#include <ReflectionTestFixtures/ScriptOverrideFixture.generated.h>
#include <Core/Error.h>
#include <Core/Memory/SystemAllocator.h>
#include <Object/ModuleRegistration.h>
#include <Object/ObjectRegistry.h>
#include <ScriptRuntime/ScriptHost.h>
#include <ScriptRuntime/ScriptRuntime.h>
#include <SparksVm/Vm.h>
#include <TestSupport/Test.h>
#include "ScriptRuntimeTestSupport.h"

// ScriptRuntime EI10d(Docs/Design/ScriptRuntime/44-EI10d.ko.md 33.10절 — FR3 dispatch)의
// 시험이다. d1: 엔진 기반 구현 호출(`base.F(...)` — NativeBaseFunction)이 C++ 구현을 부르고,
// 생성자 없는 추상 엔진 기반도 대리 생성으로 받으며, 재정의가 엔진 함수와 맞지 않거나(재정의 가능이
// 아님·시그니처 다름·사슬 밖) 변환이 없는 모양이면 사유와 함께 등록을 거부한다.
using namespace rocks;
using namespace rocks::test::script_runtime;
using reflection_fixture::CallTarget;
using reflection_fixture::ScriptOverrideAbstract;
using reflection_fixture::ScriptOverrideBase;
using reflection_fixture::ScriptOverrideQuiet;
namespace script_override_tests_file {

namespace {

constexpr usize SchemaBytes = 4096;

constexpr StringView SchemaText =
    R"({ "format": 1, "package": "Rocks", "module": "Fixture", "types": [
{ "name": "Probe", "id": @{ScriptOverrideBase}, "kind": "object", "scriptExtensible": true, "functions": [
  { "name": "Score", "id": @{ScriptOverrideBase:Score}, "overridable": true, "parameters": [ { "name": "start", "type": "int32" } ], "returns": "int32" },
  { "name": "Ping", "id": @{ScriptOverrideBase:Ping}, "overridable": true, "parameters": [ { "name": "value", "type": "int32" } ] },
  { "name": "Sum", "id": @{ScriptOverrideBase:Sum}, "overridable": true, "parameters": [ { "name": "values", "type": "Array<int32>" } ], "returns": "int32" } ] },
{ "name": "Judged", "id": @{ScriptOverrideAbstract}, "kind": "object", "scriptExtensible": true, "functions": [
  { "name": "Signal", "id": @{ScriptOverrideAbstract:Signal}, "overridable": true, "abstract": true, "parameters": [ { "name": "value", "type": "int32" } ] },
  { "name": "Evaluate", "id": @{ScriptOverrideAbstract:Evaluate}, "overridable": true, "abstract": true, "parameters": [ { "name": "value", "type": "int32" } ], "returns": "Result<int32>" } ] }
] })";

constexpr StringView Program = R"(class Doubler : Probe {
    override fn Score(start: int32): int32 {
        return base.Score(start) * 2;
    }

    override fn Ping(value: int32) {
        base.Ping(value + 1);
    }
}

class Judge : Judged {
    override fn Signal(value: int32) {
        _ = value;
    }

    override fn Evaluate(value: int32): Result<int32> {
        return value;
    }
}
)";

constexpr TypeId DoublerType{0, 0x301};
constexpr TypeId JudgeType{0, 0x302};

constexpr StringView Manifest = R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Main.Doubler", "id": "00000000000000000000000000000301", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Main.Judge", "id": "00000000000000000000000000000302", "aliases": [], "retired": false }
] })json";

constexpr TypeId BadType{0, 0x303};
constexpr TypeId HushType{0, 0x304};

constexpr StringView BadManifest = R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Main.Bad", "id": "00000000000000000000000000000303", "aliases": [], "retired": false }
] })json";

constexpr StringView HushManifest = R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Main.Hush", "id": "00000000000000000000000000000304", "aliases": [], "retired": false }
] })json";

// 거부되는 모듈 하나다. stage는 거부가 나는 단계(링크 AddModule 또는 클래스 등록), owner가 비지
// 않으면 컴파일한 bytecode의 Override 항목 owner를 그 TypeId로 바꾼다(손상된 bytecode 흉내).
enum class RejectStage : uint8 {
    Link,
    Register,
};

struct Rejection {
    StringView schema;
    StringView program;
    RejectStage stage;
    ErrorCode error;
    StringView text;
    TypeId owner{};
};

// 경우마다 같은 Registry에서 새 runtime으로 링크·등록하고, 거부 단계·오류·사유 글자를 보고 Bad
// 클래스가 남지 않았는지 본다.
void ExpectRejected(Span<const Rejection> cases, uint64 tag) noexcept {
    SystemAllocator allocator;
    TypeRegistry types(allocator);
    ModuleRegistration registration(types, allocator);
    REQUIRE(generated::ReflectionTestFixtures::RegisterModuleTypes(registration));
    {
        ObjectRegistry registry(allocator, types, {tag, 1});
        const ObjectAccessContext access = registry.OwnerAccess();
        for (const Rejection& entry : cases) {
            StringBuilder<SchemaBytes> schema(allocator);
            REQUIRE(ExpandSchema(types, {}, entry.schema, schema));
            Compiled compiled(allocator);
            const sparks::BytecodeModule* module =
                compiled.Build(schema.View(), entry.program, "Main.spark", BadManifest);
            if (module == nullptr) {
                FailWith("compile", compiled.FirstDiagnostic());
            }

            REQUIRE(module);
            if (entry.owner != TypeId{}) {
                auto& bytecode = *const_cast<sparks::BytecodeModule*>(module);
                for (sparks::BytecodeClassNative& native : bytecode.classNatives) {
                    native.owner = sparks::BytecodeStableId{entry.owner.high, entry.owner.low};
                }
            }

            ScriptRuntime runtime(allocator, registry, access);
            StringBuilder<512> reason(allocator);
            auto linked = runtime.AddModule(*module, reason);
            Result<void> outcome = Result<void>::Success();
            if (entry.stage == RejectStage::Link) {
                outcome = linked ? Result<void>::Success() : Result<void>::Failure(linked.Error());
            } else {
                if (!linked) {
                    FailWith("link", reason.View());
                }

                REQUIRE(linked);
                outcome = runtime.RegisterClasses(*linked.Value(), reason);
            }

            REQUIRE(!outcome);
            if (outcome.Error() != entry.error ||
                !reason.View().Contains(entry.text, StringComparison::CaseSensitive)) {
                FailWith("reject", reason.View());
            }

            CHECK(outcome.Error() == entry.error);
            CHECK(reason.View().Contains(entry.text, StringComparison::CaseSensitive));
            CHECK(runtime.ClassCount() == 0);
            CHECK(!types.Acquire(BadType));
        }

        REQUIRE(registry.Shutdown(access));
    }

    REQUIRE(registration.Unregister());
    REQUIRE(types.Shutdown());
}

const ScriptOverrideBase* Read(ObjectRegistry& registry, ObjectHandle handle) noexcept {
    auto borrow = registry.Resolve<ScriptOverrideBase>(registry.OwnerAccess(), handle);
    if (!borrow) {
        return nullptr;
    }

    auto target = borrow.Value().Get();
    return target ? target.Value() : nullptr;
}

} // namespace

// `base.F(...)`가 같은 객체의 C++ 구현을 부르고(반환 값·인자 전달), 추상 엔진 기반 아래 Sparks
// 클래스가 등록·생성된다(대리 생성 — d-D4).
TEST(ScriptOverride_NativeBaseCalls) {
    SystemAllocator allocator;
    TypeRegistry types(allocator);
    ModuleRegistration registration(types, allocator);
    REQUIRE(generated::ReflectionTestFixtures::RegisterModuleTypes(registration));
    {
        ObjectRegistry registry(allocator, types, {0x5348, 1});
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
        {
            ScriptRuntime runtime(allocator, registry, access);
            StringBuilder<256> reason(allocator);
            auto linked = runtime.AddModule(*module, reason);
            if (!linked) {
                FailWith("link", reason.View());
            }

            REQUIRE(linked);
            auto registered = runtime.RegisterClasses(*linked.Value(), reason);
            if (!registered) {
                FailWith("register", reason.View());
            }

            REQUIRE(registered);
            CHECK(runtime.ClassCount() == 2);
            {
                auto doubler = registry.NewObject<ScriptOverrideBase>(access, DoublerType, {}, {});
                auto judge = registry.NewObject<ScriptOverrideAbstract>(access, JudgeType, {}, {});
                REQUIRE(doubler);
                REQUIRE(judge);
                const ObjectHandle handle = doubler.Value().Handle();
                const uint32 instance = runtime.Session().Find(runtime.Host().ToVm(handle).Value());
                REQUIRE(instance != sparks::NoBytecodeIndex);

                const uint64 start[] = {3};
                auto scored =
                    runtime.Session().Call(instance, *linked.Value(),
                                           FunctionNamed(*module, "Doubler.Score"), start, {}, {});
                REQUIRE(scored);
                CHECK(scored.Value().outcome == sparks::VmOutcome::Returned);
                CHECK(static_cast<int32>(runtime.Session().Execution().ReturnedSlots()[0]) == 8);
                const ScriptOverrideBase* object = Read(registry, handle);
                REQUIRE(object);
                CHECK(object->calls == 1);

                const uint64 value[] = {4};
                auto pinged =
                    runtime.Session().Call(instance, *linked.Value(),
                                           FunctionNamed(*module, "Doubler.Ping"), value, {}, {});
                REQUIRE(pinged);
                CHECK(pinged.Value().outcome == sparks::VmOutcome::Returned);
                CHECK(object->calls == 2);
                CHECK(object->lastValue == 5);
            }

            // 종료 순서: 객체 회수 → 타입 해제 → runtime.
            REQUIRE(registry.Shutdown(access));
            CHECK(runtime.Session().AttachedCount() == 0);
            REQUIRE(runtime.UnregisterClasses());
            CHECK(runtime.ClassCount() == 0);
        }
    }

    REQUIRE(registration.Unregister());
    REQUIRE(types.Shutdown());
}

// 링크 대조(d-D3): 재정의 가능이 아니거나 시그니처가 다르거나(다른 bank·같은 bank의 다른 형식·결과
// — 서술자 대조) 엔진 기반 사슬 밖이면 InvalidArgument("recompile the script"), 변환이 없는
// 모양(배열 인자·Array 결과·객체 참조를 담은 struct 결과)이면 Unsupported다.
TEST(ScriptOverride_LinkRejects) {
    constexpr StringView ProbeScore =
        R"({ "format": 1, "package": "Rocks", "module": "Fixture", "types": [
{ "name": "Probe", "id": @{ScriptOverrideBase}, "kind": "object", "scriptExtensible": true, "functions": [
  { "name": "Score", "id": @{ScriptOverrideBase:Score}, "overridable": true, "parameters": [ { "name": "start", "type": "int32" } ], "returns": "int32" } ] }
] })";
    constexpr StringView ScoreProgram = R"(class Bad : Probe {
    override fn Score(start: int32): int32 {
        return start;
    }
}
)";
    const Rejection cases[] = {
        // 재정의 가능이 아닌 엔진 함수(위조 schema).
        {R"({ "format": 1, "package": "Rocks", "module": "Fixture", "types": [
{ "name": "CallTarget", "id": @{CallTarget}, "kind": "object", "scriptExtensible": true, "functions": [
  { "name": "Total", "id": @{CallTarget:Total}, "overridable": true, "returns": "int32" } ] }
] })",
         R"(class Bad : CallTarget {
    override fn Total(): int32 {
        return 1;
    }
}
)",
         RejectStage::Register, ErrorCode::InvalidArgument,
         "Sparks class 'Bad' overrides Total, which is no longer overridable or has a different "
         "signature; recompile the script (the engine function is not script overridable)"},
        // 다른 bank의 인자(string은 Buf, 엔진은 int32 Scalar).
        {R"({ "format": 1, "package": "Rocks", "module": "Fixture", "types": [
{ "name": "Probe", "id": @{ScriptOverrideBase}, "kind": "object", "scriptExtensible": true, "functions": [
  { "name": "Score", "id": @{ScriptOverrideBase:Score}, "overridable": true, "parameters": [ { "name": "start", "type": "string" } ], "returns": "int32" } ] }
] })",
         R"(class Bad : Probe {
    override fn Score(start: string): int32 {
        _ = start;
        return 1;
    }
}
)",
         RejectStage::Register, ErrorCode::InvalidArgument,
         "(the compiled signature 'x,s>i32' differs from the engine signature 'x,i32>i32')"},
        // 같은 bank의 다른 형식(float64도 Scalar 1 slot — slot 수로는 못 잡는다, 리뷰 S1).
        {R"({ "format": 1, "package": "Rocks", "module": "Fixture", "types": [
{ "name": "Probe", "id": @{ScriptOverrideBase}, "kind": "object", "scriptExtensible": true, "functions": [
  { "name": "Score", "id": @{ScriptOverrideBase:Score}, "overridable": true, "parameters": [ { "name": "start", "type": "float64" } ], "returns": "int32" } ] }
] })",
         R"(class Bad : Probe {
    override fn Score(start: float64): int32 {
        _ = start;
        return 1;
    }
}
)",
         RejectStage::Register, ErrorCode::InvalidArgument,
         "(the compiled signature 'x,f64>i32' differs from the engine signature 'x,i32>i32')"},
        // 결과 형식이 다르다.
        {R"({ "format": 1, "package": "Rocks", "module": "Fixture", "types": [
{ "name": "Probe", "id": @{ScriptOverrideBase}, "kind": "object", "scriptExtensible": true, "functions": [
  { "name": "Score", "id": @{ScriptOverrideBase:Score}, "overridable": true, "parameters": [ { "name": "start", "type": "int32" } ], "returns": "string" } ] }
] })",
         R"(class Bad : Probe {
    override fn Score(start: int32): string {
        _ = start;
        return "a";
    }
}
)",
         RejectStage::Register, ErrorCode::InvalidArgument,
         "(the compiled signature 'x,i32>s' differs from the engine signature 'x,i32>i32')"},
        // 엔진 기반 사슬 밖의 함수(위조 schema가 Probe에 CallTarget.Total ID를 둔다).
        {R"({ "format": 1, "package": "Rocks", "module": "Fixture", "types": [
{ "name": "Probe", "id": @{ScriptOverrideBase}, "kind": "object", "scriptExtensible": true, "functions": [
  { "name": "Total", "id": @{CallTarget:Total}, "overridable": true, "returns": "int32" } ] }
] })",
         R"(class Bad : Probe {
    override fn Total(): int32 {
        return 1;
    }
}
)",
         RejectStage::Register, ErrorCode::InvalidArgument,
         "(the engine function is not in the class's engine base chain)"},
        // 엔진 기반이 아닌 owner(손상된 bytecode).
        {ProbeScore, ScoreProgram, RejectStage::Register, ErrorCode::InvalidArgument,
         "(the engine function's owner is not an engine base of the class)",
         TypeIdOf<CallTarget>()},
        // IR-D14 재정의인데 구현 클래스가 override를 리플렉션하지 않았다.
        {R"({ "format": 1, "package": "Rocks", "module": "Fixture", "types": [
{ "name": "Mute", "id": @{ScriptOverrideMute}, "kind": "object", "scriptExtensible": true, "functions": [
  { "name": "Whisper", "id": @{IScriptOverrideQuiet:Whisper}, "overridable": true, "parameters": [ { "name": "value", "type": "int32" } ], "returns": "int32" } ] }
] })",
         R"(class Bad : Mute {
    override fn Whisper(value: int32): int32 {
        return value;
    }
}
)",
         RejectStage::Register, ErrorCode::InvalidArgument,
         "(the class does not reflect its override of the interface function)"},
        // 변환이 없는 매개변수(배열).
        {R"({ "format": 1, "package": "Rocks", "module": "Fixture", "types": [
{ "name": "Probe", "id": @{ScriptOverrideBase}, "kind": "object", "scriptExtensible": true, "functions": [
  { "name": "Sum", "id": @{ScriptOverrideBase:Sum}, "overridable": true, "parameters": [ { "name": "values", "type": "Array<int32>" } ], "returns": "int32" } ] }
] })",
         R"(class Bad : Probe {
    override fn Sum(values: Array<int32>): int32 {
        _ = values;
        return 1;
    }
}
)",
         RejectStage::Register, ErrorCode::Unsupported,
         "Sparks class 'Bad' overrides Sum, whose parameter 'values' has no script override "
         "conversion"},
        // 변환이 없는 결과(Array).
        {R"({ "format": 1, "package": "Rocks", "module": "Fixture", "types": [
{ "name": "Shapes", "id": @{ScriptOverrideShapes}, "kind": "object", "scriptExtensible": true, "functions": [
  { "name": "List", "id": @{ScriptOverrideShapes:List}, "overridable": true, "returns": "Array<int32>" } ] }
] })",
         R"(class Bad : Shapes {
    override fn List(): Array<int32> {
        return [1];
    }
}
)",
         RejectStage::Register, ErrorCode::Unsupported,
         "Sparks class 'Bad' overrides List, whose result has no script override conversion (a "
         "container or tag value)"},
    };
    ExpectRejected(cases, 0x5349);
}

// 엔진 기반 구현 호출(d-D5)은 인스턴스의 재정의 가능 함수만 받는다: 위조 schema가 static
// `CallTarget.Twice`를 인스턴스·재정의 가능으로 두거나, 재정의 가능이 아닌 `Total`을 부르면 링크가
// InvalidArgument다.
TEST(ScriptOverride_NativeBaseRejects) {
    const Rejection cases[] = {
        {R"({ "format": 1, "package": "Rocks", "module": "Fixture", "types": [
{ "name": "Target", "id": @{CallTarget}, "kind": "object", "scriptExtensible": true, "functions": [
  { "name": "Twice", "id": @{CallTarget:Twice}, "overridable": true, "parameters": [ { "name": "value", "type": "int32" } ], "returns": "int32" } ] }
] })",
         R"(class Bad : Target {
    override fn Twice(value: int32): int32 {
        return base.Twice(value);
    }
}
)",
         RejectStage::Link, ErrorCode::InvalidArgument,
         "a base implementation call needs an instance function"},
        {R"({ "format": 1, "package": "Rocks", "module": "Fixture", "types": [
{ "name": "Target", "id": @{CallTarget}, "kind": "object", "scriptExtensible": true, "functions": [
  { "name": "Total", "id": @{CallTarget:Total}, "overridable": true, "returns": "int32" } ] }
] })",
         R"(class Bad : Target {
    override fn Total(): int32 {
        return base.Total();
    }
}
)",
         RejectStage::Link, ErrorCode::InvalidArgument,
         "a base implementation call needs a script overridable engine function"},
    };
    ExpectRejected(cases, 0x534A);
}

// 대리가 없는 추상 C++ 기반(재정의 가능 함수가 없는 ClassBase)의 class는 만들 수 없다(d-D4).
TEST(ScriptOverride_AbstractBaseRefused) {
    const Rejection cases[] = {
        {R"({ "format": 1, "package": "Rocks", "module": "Fixture", "types": [
{ "name": "Base", "id": @{ClassBase}, "kind": "object", "scriptExtensible": true }
] })",
         R"(class Bad : Base {
    fn Use(): int32 {
        return 1;
    }
}
)",
         RejectStage::Register, ErrorCode::Unsupported,
         "the C++ base class is abstract and has no script overridable functions"},
    };
    ExpectRejected(cases, 0x534B);
}

// IR-D14 재정의(41장 33.8.7): 구현 클래스가 리플렉션한 override(ScriptOverridable)가 있는 interface
// 함수는 interface 함수 ID로 재정의되고, 등록·객체 생성이 된다.
TEST(ScriptOverride_InterfaceOverride) {
    SystemAllocator allocator;
    TypeRegistry types(allocator);
    ModuleRegistration registration(types, allocator);
    REQUIRE(generated::ReflectionTestFixtures::RegisterModuleTypes(registration));
    {
        ObjectRegistry registry(allocator, types, {0x534C, 1});
        const ObjectAccessContext access = registry.OwnerAccess();
        StringBuilder<SchemaBytes> schema(allocator);
        REQUIRE(ExpandSchema(types, {},
                             R"({ "format": 1, "package": "Rocks", "module": "Fixture", "types": [
{ "name": "Quiet", "id": @{ScriptOverrideQuiet}, "kind": "object", "scriptExtensible": true, "functions": [
  { "name": "Whisper", "id": @{IScriptOverrideQuiet:Whisper}, "overridable": true, "parameters": [ { "name": "value", "type": "int32" } ], "returns": "int32" } ] }
] })",
                             schema));
        Compiled compiled(allocator);
        const sparks::BytecodeModule* module = compiled.Build(schema.View(), R"(class Hush : Quiet {
    override fn Whisper(value: int32): int32 {
        return value * 2;
    }
}
)",
                                                              "Main.spark", HushManifest);
        if (module == nullptr) {
            FailWith("compile", compiled.FirstDiagnostic());
        }

        REQUIRE(module);
        {
            ScriptRuntime runtime(allocator, registry, access);
            StringBuilder<256> reason(allocator);
            auto linked = runtime.AddModule(*module, reason);
            if (!linked) {
                FailWith("link", reason.View());
            }

            REQUIRE(linked);
            auto registered = runtime.RegisterClasses(*linked.Value(), reason);
            if (!registered) {
                FailWith("register", reason.View());
            }

            REQUIRE(registered);
            CHECK(runtime.ClassCount() == 1);
            {
                auto hush = registry.NewObject<ScriptOverrideQuiet>(access, HushType, {}, {});
                REQUIRE(hush);
            }

            REQUIRE(registry.Shutdown(access));
            REQUIRE(runtime.UnregisterClasses());
            CHECK(runtime.ClassCount() == 0);
        }
    }

    REQUIRE(registration.Unregister());
    REQUIRE(types.Shutdown());
}

} // namespace script_override_tests_file

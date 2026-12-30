#include <ReflectionTestFixtures/FunctionFixture.generated.h>
#include <ReflectionTestFixtures/ReflectionTestFixtures.module.generated.h>
#include <ReflectionTestFixtures/ScriptOverrideFixture.generated.h>
#include <Core/Error.h>
#include <Core/Memory/SystemAllocator.h>
#include <Object/EditorScriptScope.h>
#include <Object/FieldNotifications.h>
#include <Object/ModuleRegistration.h>
#include <Object/ObjectRegistry.h>
#include <Object/PropertyPath.h>
#include <Object/ScriptProxy.h>
#include <Platform/Memory.h>
#include <ScriptRuntime/ScriptHost.h>
#include <ScriptRuntime/ScriptRuntime.h>
#include <ScriptRuntime/ScriptTypeShare.h>
#include <SparksVm/Vm.h>
#include <SparksVm/VmSession.h>
#include <TestSupport/Test.h>
#include "ScriptRuntimeTestSupport.h"

// ScriptRuntime EI10d(Docs/Design/ScriptRuntime/44-EI10d.ko.md 33.10절 — FR3 dispatch)의
// 시험이다. d1: 엔진 기반 구현 호출(`base.F(...)` — NativeBaseFunction)이 C++ 구현을 부르고,
// 생성자 없는 추상 엔진 기반도 대리 생성으로 받으며, 재정의가 엔진 함수와 맞지 않거나(재정의 가능이
// 아님·시그니처 다름·사슬 밖) 변환이 없는 모양이면 사유와 함께 등록을 거부한다. d2: C++ 가상 호출이
// Sparks 재정의를 부르고(인자·결과 변환, 33.4절 행), reload가 재정의 표를 바꾸거나 다시 잇는다.
using namespace rocks;
using namespace rocks::test::script_runtime;
using reflection_fixture::CallMode;
using reflection_fixture::CallTarget;
using reflection_fixture::ScriptInner;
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

constexpr StringView Program = R"(open class Doubler : Probe {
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
        // 변환이 없는 결과(Optional<엔진 struct> — 결과 칸이 상자라 struct 경로 쓰기 대상이 없다).
        {R"({ "format": 1, "package": "Rocks", "module": "Fixture", "types": [
{ "name": "Inner", "id": @{ScriptInner}, "kind": "struct", "fields": [
  { "name": "Depth", "id": @{ScriptInner.depth}, "type": "int32", "access": "readWrite" } ] },
{ "name": "Shapes", "id": @{ScriptOverrideShapes}, "kind": "object", "scriptExtensible": true, "functions": [
  { "name": "Spare", "id": @{ScriptOverrideShapes:Spare}, "overridable": true, "returns": "Inner?" } ] }
] })",
         R"(class Bad : Shapes {
    override fn Spare(): Inner? {
        return null;
    }
}
)",
         RejectStage::Register, ErrorCode::Unsupported,
         "Sparks class 'Bad' overrides Spare, whose result has no script override conversion (an "
         "Optional of an engine struct)"},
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

namespace {

// ---- EI10d2: C++ 호출 → Sparks 재정의(d-D6–D10) ----

constexpr usize CallSchemaBytes = 8192;

constexpr StringView CallSchemaText =
    R"({ "format": 1, "package": "Rocks", "module": "Fixture", "types": [
{ "name": "Error", "id": "53524553000000000000000000000001", "kind": "enum", "cases": [ "NotFound", "InvalidArgument", "LoadFailed", "SpawnFailed", "NotAuthority", "AlreadyTraveling", "ModuleUnloading", "Unsupported", "Busy", "Failed" ] },
{ "name": "CallMode", "id": @{CallMode}, "kind": "enum", "cases": [ "Plain", "Doubled" ] },
{ "name": "Inner", "id": @{ScriptInner}, "kind": "struct", "fields": [
  { "name": "Depth", "id": @{ScriptInner.depth}, "type": "int32", "access": "readWrite" },
  { "name": "Tag", "id": @{ScriptInner.tag}, "type": "string", "access": "readWrite" } ] },
{ "name": "Probe", "id": @{ScriptOverrideBase}, "kind": "object", "scriptExtensible": true, "fields": [
  { "name": "LastValue", "id": @{ScriptOverrideBase.lastValue}, "type": "int32", "access": "readWrite" } ], "functions": [
  { "name": "Score", "id": @{ScriptOverrideBase:Score}, "overridable": true, "parameters": [ { "name": "start", "type": "int32" } ], "returns": "int32" },
  { "name": "Ping", "id": @{ScriptOverrideBase:Ping}, "overridable": true, "parameters": [ { "name": "value", "type": "int32" } ] },
  { "name": "Check", "id": @{ScriptOverrideBase:Check}, "overridable": true, "parameters": [ { "name": "value", "type": "int32" } ], "returns": "Result<bool>" },
  { "name": "Peek", "id": @{ScriptOverrideBase:Peek}, "overridable": true, "returns": "int32" },
  { "name": "Measure", "id": @{ScriptOverrideBase:Measure}, "overridable": true, "parameters": [ { "name": "text", "type": "string" } ], "returns": "int32" },
  { "name": "Deepen", "id": @{ScriptOverrideBase:Deepen}, "overridable": true, "parameters": [ { "name": "value", "type": "Inner" } ], "returns": "Inner" },
  { "name": "Scale", "id": @{ScriptOverrideBase:Scale}, "overridable": true, "parameters": [ { "name": "value", "type": "float32" } ], "returns": "float32" },
  { "name": "Mode", "id": @{ScriptOverrideBase:Mode}, "overridable": true, "parameters": [ { "name": "value", "type": "int32" } ], "returns": "CallMode" },
  { "name": "Aim", "id": @{ScriptOverrideBase:Aim}, "overridable": true, "parameters": [ { "name": "value", "type": "vec3" } ], "returns": "vec3" },
  { "name": "Find", "id": @{ScriptOverrideBase:Find}, "overridable": true, "parameters": [ { "name": "value", "type": "int32" } ], "returns": "int32?" },
  { "name": "Label", "id": @{ScriptOverrideBase:Label}, "overridable": true, "parameters": [ { "name": "value", "type": "int32" } ], "returns": "Result<string>" },
  { "name": "Apply", "id": @{ScriptOverrideBase:Apply}, "overridable": true, "parameters": [ { "name": "code", "type": "int32" } ], "returns": "Result<void>" },
  { "name": "Partner", "id": @{ScriptOverrideBase:Partner}, "overridable": true, "returns": "Probe?" } ] },
{ "name": "Judged", "id": @{ScriptOverrideAbstract}, "kind": "object", "scriptExtensible": true, "functions": [
  { "name": "Signal", "id": @{ScriptOverrideAbstract:Signal}, "overridable": true, "abstract": true, "parameters": [ { "name": "value", "type": "int32" } ] },
  { "name": "Evaluate", "id": @{ScriptOverrideAbstract:Evaluate}, "overridable": true, "abstract": true, "parameters": [ { "name": "value", "type": "int32" } ], "returns": "Result<int32>" } ] }
] })";

constexpr StringView CallProgram = R"(open class Doubler : Probe {
    var Hits: int32 = 0;

    override fn Score(start: int32): int32 {
        return base.Score(start) * 2;
    }

    override fn Ping(value: int32) {
        Hits = Hits + 1;
        base.Ping(value * 10);
    }

    override fn Check(value: int32): Result<bool> {
        if (value < 0) {
            return Error.NotFound;
        }

        if (value == 0) {
            return Error.LoadFailed;
        }

        return value > 10;
    }

    override fn Peek(): int32 {
        return 42;
    }

    override fn Measure(text: string): int32 {
        if (text == "hello") {
            return 50;
        }

        return -1;
    }

    override fn Deepen(value: Inner): Inner {
        return Inner(Depth: value.Depth + 10, Tag: "deep");
    }

    override fn Scale(value: float32): float32 {
        return value + 0.5;
    }

    override fn Mode(value: int32): CallMode {
        _ = value;
        return CallMode.Plain;
    }

    override fn Aim(value: vec3): vec3 {
        return value;
    }

    override fn Find(value: int32): int32? {
        if (value < 0) {
            return null;
        }

        return value + 1;
    }

    override fn Label(value: int32): Result<string> {
        if (value < 0) {
            return Error.Busy;
        }

        return "sparks";
    }

    override fn Apply(code: int32): Result<void> {
        if (code != 0) {
            return Error.Unsupported;
        }

        return;
    }

    override fn Partner(): Probe? {
        return this;
    }
}

class Plain : Probe {
    override fn Score(start: int32): int32 {
        return 100 + start;
    }
}

class Twice : Doubler {
    override fn Score(start: int32): int32 {
        return start + 4;
    }
}

class Judge : Judged {
    var Signals: int32 = 0;

    override fn Signal(value: int32) {
        Signals = Signals + value;
    }

    override fn Evaluate(value: int32): Result<int32> {
        if (value < 0) {
            return Error.InvalidArgument;
        }

        return value * 3;
    }
}

class Relay : Probe {
    fn Through(other: Probe): int32 {
        return other.Score(3);
    }

    fn Direct(other: Doubler): int32 {
        return other.Score(3);
    }

    fn Poke(other: Probe) {
        other.Ping(1);
    }
}

class Deep : Probe {
    override fn Score(start: int32): int32 {
        if (start <= 0) {
            return 0;
        }

        let me: Probe = this;
        return me.Score(start - 1) + 1;
    }
}

class Faulty : Probe {
    override fn Score(start: int32): int32 {
        return Math.Div(10, start);
    }
}

class Writer : Probe {
    override fn Ping(value: int32) {
        LastValue = value;
    }
}
)";

constexpr TypeId DoublerCallType{0, 0x311};
constexpr TypeId PlainCallType{0, 0x312};
constexpr TypeId TwiceCallType{0, 0x313};
constexpr TypeId JudgeCallType{0, 0x314};
constexpr TypeId CallerCallType{0, 0x315};
constexpr TypeId DeepCallType{0, 0x316};
constexpr TypeId FaultyCallType{0, 0x317};
constexpr TypeId WriterCallType{0, 0x318};
constexpr Guid HitsId{0, 0x3a1};
constexpr Guid SignalsId{0, 0x3a2};

constexpr StringView CallManifest = R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Main.Doubler", "id": "00000000000000000000000000000311", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Main.Plain", "id": "00000000000000000000000000000312", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Main.Twice", "id": "00000000000000000000000000000313", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Main.Judge", "id": "00000000000000000000000000000314", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Main.Relay", "id": "00000000000000000000000000000315", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Main.Deep", "id": "00000000000000000000000000000316", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Main.Faulty", "id": "00000000000000000000000000000317", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Main.Writer", "id": "00000000000000000000000000000318", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Doubler.Hits", "id": "000000000000000000000000000003a1", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Judge.Signals", "id": "000000000000000000000000000003a2", "aliases": [], "retired": false }
] })json";

// 합류 runtime의 같은 등록·다른 본문 build다(Score가 세 배).
constexpr StringView SharedProgram = R"(open class Doubler : Probe {
    override fn Score(start: int32): int32 {
        return base.Score(start) * 3;
    }
}
)";

constexpr StringView SharedFirstProgram = R"(open class Doubler : Probe {
    override fn Score(start: int32): int32 {
        return base.Score(start) * 2;
    }
}
)";

constexpr StringView SharedManifest = R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Main.Doubler", "id": "00000000000000000000000000000311", "aliases": [], "retired": false }
] })json";

// reload 시험의 기반(Lib)·파생(Main) 모듈이다. V2는 본문만(R1), V3은 Ping 재정의를 더한다(R2).
constexpr StringView ReloadLibV1 = R"(open class Base : Probe {
    override fn Score(start: int32): int32 {
        return 100 + start;
    }
}
)";

constexpr StringView ReloadLibV2 = R"(open class Base : Probe {
    override fn Score(start: int32): int32 {
        return 200 + start;
    }
}
)";

constexpr StringView ReloadLibV3 = R"(open class Base : Probe {
    override fn Score(start: int32): int32 {
        return 100 + start;
    }

    override fn Ping(value: int32) {
        base.Ping(value + 1000);
    }
}
)";

constexpr StringView ReloadMain = R"(import Lib;

class Leaf : Base {
}
)";

constexpr TypeId ReloadBaseType{0, 0x321};
constexpr TypeId ReloadLeafType{0, 0x322};

constexpr StringView ReloadManifest = R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Lib.Base", "id": "00000000000000000000000000000321", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Main.Leaf", "id": "00000000000000000000000000000322", "aliases": [], "retired": false }
] })json";

// 타입 등록과 binding schema다(Bench보다 오래 산다).
struct Stage {
    explicit Stage(Allocator& allocator) noexcept
        : types(allocator), registration(types, allocator), schema(allocator) {
    }

    ~Stage() noexcept {
        static_cast<void>(registration.Unregister());
        static_cast<void>(types.Shutdown());
    }

    Stage(const Stage&) = delete;
    Stage& operator=(const Stage&) = delete;

    bool Prepare() noexcept {
        const NamedTypeId named[] = {{"CallMode", GeneratedType<CallMode>::Id()}};
        return generated::ReflectionTestFixtures::RegisterModuleTypes(registration) &&
               ExpandSchema(types, named, CallSchemaText, schema);
    }

    // ScriptOverrideBase의 함수 name의 ID다(없으면 빈 ID).
    Guid FunctionId(StringView name) noexcept {
        auto function = types.FindFunctionByName(TypeIdOf<ScriptOverrideBase>(), name);
        return function ? function.Value().Schema().id : Guid{};
    }

    TypeRegistry types;
    ModuleRegistration registration;
    StringBuilder<CallSchemaBytes> schema;
};

// 한 프로그램의 컴파일이다(모듈 하나, 또는 Lib·Main 둘 — runtime보다 오래 산다).
struct Modules {
    Modules(Allocator& allocator, Stage& stage, StringView main, StringView manifest) noexcept
        : compiled(allocator) {
        modules[0] = compiled.Build(stage.schema.View(), main, "Main.spark", manifest);
        count = 1;
        built = modules[0] != nullptr || FailWith("compile", compiled.FirstDiagnostic());
    }

    Modules(Allocator& allocator, Stage& stage, StringView lib, StringView main,
            StringView manifest) noexcept
        : compiled(allocator) {
        built = compiled.BuildPair(stage.schema.View(), "Lib.spark", lib, "Main.spark", main,
                                   manifest) ||
                FailWith("compile", compiled.FirstDiagnostic());
        modules[0] = compiled.Module(0);
        modules[1] = compiled.Module(1);
        count = 2;
    }

    Span<const sparks::BytecodeModule* const> All() const noexcept {
        return Span<const sparks::BytecodeModule* const>(modules, count);
    }

    // 마지막 모듈(Main)이다.
    const sparks::BytecodeModule& Main() const noexcept {
        return *modules[count - 1];
    }

    Compiled compiled;
    const sparks::BytecodeModule* modules[2] = {};
    usize count = 0;
    bool built = false;
};

// Registry·runtime 한 벌이다(소멸 때 종료 순서 — 객체 회수, 타입 해제, runtime, Registry).
struct Bench {
    Bench(Allocator& allocator, Stage& owner, ScriptTypeShare* share = nullptr,
          uint32 serial = 1) noexcept
        : memory(allocator), stage(owner), registry(allocator, owner.types, {0x5344, serial}),
          access(registry.OwnerAccess()), runtime(allocator, registry, access, share),
          reason(allocator) {
    }

    ~Bench() noexcept {
        static_cast<void>(registry.Shutdown(access));
        static_cast<void>(runtime.UnregisterClasses());
    }

    Bench(const Bench&) = delete;
    Bench& operator=(const Bench&) = delete;

    // 프로그램의 모듈을 모두 더하고 클래스를 등록한다(마지막 모듈이 main).
    bool Start(const Modules& program) noexcept {
        for (const sparks::BytecodeModule* module : program.All()) {
            auto linked = runtime.AddModule(*module, reason);
            if (!linked) {
                return FailWith("link", reason.View());
            }

            if (auto registered = runtime.RegisterClasses(*linked.Value(), reason); !registered) {
                return FailWith("register", reason.View());
            }

            main = linked.Value();
        }

        return true;
    }

    // type 객체를 만들고 C++ 포인터를 돌려준다(root가 객체를 붙잡는다 — 실패하면 null).
    template <class T>
    T* Make(TypeId type, RootRef<T>& root) noexcept {
        auto created = registry.NewObject<T>(access, type);
        if (!created) {
            static_cast<void>(FailWith("make", ErrorCodeName(created.Error())));
            return nullptr;
        }

        root = Move(created.Value());
        auto borrow = registry.ResolveForWrite<T>(access, root.Handle());
        if (!borrow) {
            return nullptr;
        }

        auto target = borrow.Value().Get();
        return target ? target.Value() : nullptr;
    }

    uint64 Vm(ObjectHandle handle) noexcept {
        auto vm = runtime.Host().ToVm(handle);
        return vm ? vm.Value() : 0;
    }

    uint32 Instance(ObjectHandle handle) noexcept {
        return runtime.Session().Find(Vm(handle));
    }

    // owner 객체로 main의 name(Ref 인자 other 하나)을 부르고 반환 Scalar 0번을 돌려준다(실패하면
    // -1).
    int64 CallWith(ObjectHandle owner, StringView name, ObjectHandle other) noexcept {
        const uint64 refs[] = {Vm(other)};
        auto called =
            runtime.Session().Call(Instance(owner), *main, FunctionNamed(main->Module(), name),
                                   Span<const uint64>(), refs, Span<sparks::VmBuffer* const>());
        if (!called || called.Value().outcome != sparks::VmOutcome::Returned) {
            static_cast<void>(FailWith("call", name));
            return -1;
        }

        const auto returned = runtime.Session().Execution().ReturnedSlots();
        return returned.IsEmpty() ? 0 : static_cast<int32>(returned[0]);
    }

    // Sparks 정수 필드 경로 읽기다(읽을 수 없으면 -1).
    int64 Field(ObjectHandle handle, Guid field) noexcept {
        FieldValue value(memory);
        const PathStep step{field};
        auto read =
            PathRead(registry, access, handle, PropertyPath{Span<const PathStep>(&step, 1)}, value);
        return read ? value.signedInteger : -1;
    }

    Result<ScriptReloadReport> Reload(const Modules& program) noexcept {
        reason.Clear();
        return runtime.ReloadModules(program.All(), sparks::VmReloadExecutions::Cancel, reason);
    }

    Allocator& memory;
    Stage& stage;
    ObjectRegistry registry;
    ObjectAccessContext access;
    ScriptRuntime runtime;
    StringBuilder<256> reason;
    const sparks::VmLinkedModule* main = nullptr;
};

bool Applied(const Result<ScriptReloadReport>& report, Bench& bench) noexcept {
    return report || FailWith("reload", bench.reason.View());
}

// 붙잡은 로그 가운데 fragment가 든 기록 수다.
uint32 LogCount(StringView fragment) noexcept {
    uint32 count = 0;
    for (uint32 index = 0; index < CapturedScriptLogs.count; ++index) {
        if (StringView(CapturedScriptLogs.messages[index])
                .Find(fragment, StringComparison::CaseSensitive) != StringView::NotFound) {
            ++count;
        }
    }

    return count;
}

// 재정의 항목의 서술자다(module의 Override 항목 가운데 function의 것 — 없으면 빈 글자).
StringView DescriptorOf(const sparks::BytecodeModule& module, const Guid& function) noexcept {
    for (const sparks::BytecodeClassNative& native : module.classNatives) {
        if (native.kind == sparks::BytecodeClassNativeKind::Override &&
            native.function.high == function.high && native.function.low == function.low) {
            return module.String(native.descriptor);
        }
    }

    return StringView();
}

constexpr uint32 ScalarBankIndex = static_cast<uint32>(sparks::BytecodeBank::Scalar);
constexpr uint32 BufBankIndex = static_cast<uint32>(sparks::BytecodeBank::Buf);

} // namespace

// 등록이 Sparks 클래스 ops에 overrides·invoke를 싣는다: 재정의한 Score는 참, 하지 않은 Ping은
// 거짓이다. 구체 기반 객체도 대리로 만들어져(리뷰 N2) C++ 가상 호출이 Sparks 구현에 닿는다.
TEST(ScriptOverride_RegistersProxy) {
    SystemAllocator allocator;
    Stage stage(allocator);
    REQUIRE(stage.Prepare());
    Modules program(allocator, stage, CallProgram, CallManifest);
    REQUIRE(program.built);
    Bench bench(allocator, stage);
    REQUIRE(bench.Start(program));
    const Guid score = stage.FunctionId("Score");
    const Guid ping = stage.FunctionId("Ping");
    REQUIRE(score != Guid{} && ping != Guid{});
    {
        auto lease = stage.types.Acquire(PlainCallType);
        REQUIRE(lease);
        const RuntimeExternalInstanceOps& ops = lease.Value().Ops().externalInstance;
        REQUIRE(ops.overrides != nullptr);
        REQUIRE(ops.invoke != nullptr);
        CHECK(ops.overrides(ops, score));
        CHECK(!ops.overrides(ops, ping));
    }

    RootRef<ScriptOverrideBase> root;
    ScriptOverrideBase* object = bench.Make<ScriptOverrideBase>(PlainCallType, root);
    REQUIRE(object != nullptr);
    CHECK(detail::ScriptOverrides(*object, score) == ScriptOverrideCheck::Overridden);
    CHECK(detail::ScriptOverrides(*object, ping) == ScriptOverrideCheck::NotOverridden);
    CHECK(object->Score(5) == 105);
    CHECK(object->calls == 0);
    object->Ping(3);
    CHECK(object->calls == 1);
    CHECK(object->lastValue == 3);
}

// C++ 가상 호출이 Sparks 구현을 부른다: 값 반환·void·`Result<bool>`(성공과 Sparks `Error` case →
// 실패 코드)·const·문자열 인자·엔진 struct 인자와 결과·float32. 재정의 안의 `base.Score`는 C++
// 구현을 한 번만 부른다(리뷰 N1 — InvokeBase가 dispatch를 건너뛴다).
TEST(ScriptOverride_CppCallRunsOverride) {
    SystemAllocator allocator;
    Stage stage(allocator);
    REQUIRE(stage.Prepare());
    Modules program(allocator, stage, CallProgram, CallManifest);
    REQUIRE(program.built);
    Bench bench(allocator, stage);
    REQUIRE(bench.Start(program));
    RootRef<ScriptOverrideBase> root;
    ScriptOverrideBase* object = bench.Make<ScriptOverrideBase>(DoublerCallType, root);
    REQUIRE(object != nullptr);

    CHECK(object->Score(3) == 8);
    CHECK(object->calls == 1);

    object->Ping(2);
    CHECK(object->calls == 2);
    CHECK(object->lastValue == 20);
    CHECK(bench.Field(root.Handle(), HitsId) == 1);

    auto big = object->Check(20);
    REQUIRE(big);
    CHECK(big.Value());
    auto small = object->Check(5);
    REQUIRE(small);
    CHECK(!small.Value());
    auto missing = object->Check(-1);
    REQUIRE(!missing);
    CHECK(missing.Error() == ErrorCode::NotFound);
    auto load = object->Check(0);
    REQUIRE(!load);
    CHECK(load.Error() == ErrorCode::IoError);

    const ScriptOverrideBase& view = *object;
    CHECK(view.Peek() == 42);
    CHECK(object->Measure("hello") == 50);
    CHECK(object->Measure("x") == -1);

    ScriptInner input(allocator);
    input.depth = 1;
    REQUIRE(input.tag.TryAssign("given"));
    ScriptInner deeper = object->Deepen(input);
    CHECK(deeper.depth == 11);
    CHECK(deeper.tag.View() == "deep");

    CHECK(object->Scale(1.5f) == 2.0f);
    CHECK(object->Mode(3) == CallMode::Plain);
    const Vec3 aimed = object->Aim(Vec3(1.0f, 2.0f, 3.0f));
    CHECK(aimed.x == 1.0f && aimed.y == 2.0f && aimed.z == 3.0f);

    Optional<int32> found = object->Find(4);
    REQUIRE(found.HasValue());
    CHECK(*found == 5);
    CHECK(!object->Find(-1).HasValue());

    // Buf Result(결과 버퍼 — 0번 코드, 1번 값 버퍼)와 그 Error case.
    auto label = object->Label(1);
    REQUIRE(label);
    CHECK(label.Value().View() == "sparks");
    auto busy = object->Label(-1);
    REQUIRE(!busy);
    CHECK(busy.Error() == ErrorCode::Busy);

    CHECK(object->Apply(0));
    auto unsupported = object->Apply(1);
    REQUIRE(!unsupported);
    CHECK(unsupported.Error() == ErrorCode::Unsupported);

    CHECK(object->Partner().Handle() == root.Handle());
    CHECK(object->calls == 2);
}

// 인자 변환 실패(d-D6 7행 — float NaN은 VM 값이 없다)는 C++ 구현이고 원인 Error가 남는다.
TEST(ScriptOverride_ArgumentRefused) {
    ManualScriptLogs logs;
    LogInstallScope installed(logs.logs);
    SystemAllocator allocator;
    Stage stage(allocator);
    REQUIRE(stage.Prepare());
    Modules program(allocator, stage, CallProgram, CallManifest);
    REQUIRE(program.built);
    Bench bench(allocator, stage);
    REQUIRE(bench.Start(program));
    RootRef<ScriptOverrideBase> root;
    ScriptOverrideBase* object = bench.Make<ScriptOverrideBase>(DoublerCallType, root);
    REQUIRE(object != nullptr);
    constexpr uint32 QuietNaNBits = 0x7fc00000u;
    const float nan = platform::BitCast<float>(QuietNaNBits);
    const float scaled = object->Scale(nan);
    CHECK(scaled != scaled);
    CHECK(object->calls == 1);
    CHECK(object->Scale(1.5f) == 2.0f);
    CHECK(object->calls == 1);
    logs.Pump();
    CHECK(LogCount("Sparks override Doubler.Scale could not take its arguments") == 1);
}

// Sparks가 엔진 타입으로 잡힌 참조로 Score를 부르면(NativeFunction → C++ 가상 호출 → 대리 → 중첩
// 진입) 같은 Sparks 구현이다. Sparks 클래스로 잡힌 참조의 가상 호출(VirtualFunction)과 같다.
TEST(ScriptOverride_SparksCallThroughEngine) {
    SystemAllocator allocator;
    Stage stage(allocator);
    REQUIRE(stage.Prepare());
    Modules program(allocator, stage, CallProgram, CallManifest);
    REQUIRE(program.built);
    Bench bench(allocator, stage);
    REQUIRE(bench.Start(program));
    RootRef<ScriptOverrideBase> callerRoot;
    RootRef<ScriptOverrideBase> doublerRoot;
    REQUIRE(bench.Make<ScriptOverrideBase>(CallerCallType, callerRoot) != nullptr);
    ScriptOverrideBase* doubler = bench.Make<ScriptOverrideBase>(DoublerCallType, doublerRoot);
    REQUIRE(doubler != nullptr);
    CHECK(bench.CallWith(callerRoot.Handle(), "Relay.Through", doublerRoot.Handle()) == 8);
    CHECK(bench.CallWith(callerRoot.Handle(), "Relay.Direct", doublerRoot.Handle()) == 8);
    CHECK(doubler->calls == 2);
}

// 합친 표(d-D1): Twice(Doubler 파생)는 Score만 재정의했으므로 Ping은 Doubler 것이다.
TEST(ScriptOverride_MergedTable) {
    SystemAllocator allocator;
    Stage stage(allocator);
    REQUIRE(stage.Prepare());
    Modules program(allocator, stage, CallProgram, CallManifest);
    REQUIRE(program.built);
    Bench bench(allocator, stage);
    REQUIRE(bench.Start(program));
    RootRef<ScriptOverrideBase> root;
    ScriptOverrideBase* twice = bench.Make<ScriptOverrideBase>(TwiceCallType, root);
    REQUIRE(twice != nullptr);
    twice->Ping(4);
    CHECK(twice->lastValue == 40);
    CHECK(twice->calls == 1);
}

// 재정의의 재정의: Twice가 Doubler의 `override fn Score`를 다시 재정의하면 C++ 호출은 Twice
// 것이고, Doubler 객체는 그대로 Doubler 것이다.
TEST(ScriptOverride_OverrideOfOverride) {
    SystemAllocator allocator;
    Stage stage(allocator);
    REQUIRE(stage.Prepare());
    Modules program(allocator, stage, CallProgram, CallManifest);
    REQUIRE(program.built);
    Bench bench(allocator, stage);
    REQUIRE(bench.Start(program));
    RootRef<ScriptOverrideBase> twiceRoot;
    RootRef<ScriptOverrideBase> doublerRoot;
    ScriptOverrideBase* twice = bench.Make<ScriptOverrideBase>(TwiceCallType, twiceRoot);
    ScriptOverrideBase* doubler = bench.Make<ScriptOverrideBase>(DoublerCallType, doublerRoot);
    REQUIRE(twice != nullptr && doubler != nullptr);
    CHECK(twice->Score(3) == 7);
    CHECK(twice->calls == 0);
    CHECK(doubler->Score(3) == 8);
}

// 순수 가상 Signal(void)·Evaluate(`Result<int32>`)의 C++ 호출이 Sparks 구현을 부른다.
TEST(ScriptOverride_AbstractVoidAndResult) {
    SystemAllocator allocator;
    Stage stage(allocator);
    REQUIRE(stage.Prepare());
    Modules program(allocator, stage, CallProgram, CallManifest);
    REQUIRE(program.built);
    Bench bench(allocator, stage);
    REQUIRE(bench.Start(program));
    RootRef<ScriptOverrideAbstract> root;
    ScriptOverrideAbstract* judge = bench.Make<ScriptOverrideAbstract>(JudgeCallType, root);
    REQUIRE(judge != nullptr);
    judge->Signal(4);
    judge->Signal(5);
    CHECK(bench.Field(root.Handle(), SignalsId) == 9);
    auto value = judge->Evaluate(5);
    REQUIRE(value);
    CHECK(value.Value() == 15);
    auto refused = judge->Evaluate(-1);
    REQUIRE(!refused);
    CHECK(refused.Error() == ErrorCode::InvalidArgument);
}

// 같은 모듈을 넣은 합류 runtime(JoinClass)의 객체도 재정의로 가고, 그 runtime의 본문을 쓴다(리뷰
// N5 — d-D2의 "등록 기록 하나", 합류 build는 본문만 다르다).
TEST(ScriptOverride_SharedRuntimeTable) {
    SystemAllocator allocator;
    Stage stage(allocator);
    REQUIRE(stage.Prepare());
    Modules first(allocator, stage, SharedFirstProgram, SharedManifest);
    Modules body(allocator, stage, SharedProgram, SharedManifest);
    REQUIRE(first.built && body.built);
    ScriptTypeShare share(allocator, stage.types);
    Bench owner(allocator, stage, &share);
    REQUIRE(owner.Start(first));
    Bench joined(allocator, stage, &share, 2);
    REQUIRE(joined.Start(body));
    RootRef<ScriptOverrideBase> a;
    RootRef<ScriptOverrideBase> b;
    ScriptOverrideBase* own = owner.Make<ScriptOverrideBase>(DoublerCallType, a);
    ScriptOverrideBase* other = joined.Make<ScriptOverrideBase>(DoublerCallType, b);
    REQUIRE(own != nullptr && other != nullptr);
    CHECK(own->Score(3) == 8);
    CHECK(other->Score(3) == 12);
}

// 33.4절 행 — 편집 모드: VM 밖의 C++ 호출은 C++ 구현(WrongContext), VM 실행 안(중첩)은 Sparks
// 구현이다. Detach 뒤(instance 없음)는 C++ 구현(NotReady)이다. 다른 스레드·기본값 레코드 행은
// 대리 쪽 판정이라 ObjectRuntime 시험(ScriptProxy_OffThreadCall·WithoutRegistry)이 맡는다.
TEST(ScriptOverride_EditModeAndDetach) {
    SystemAllocator allocator;
    Stage stage(allocator);
    REQUIRE(stage.Prepare());
    Modules program(allocator, stage, CallProgram, CallManifest);
    REQUIRE(program.built);
    Bench bench(allocator, stage);
    REQUIRE(bench.Start(program));
    RootRef<ScriptOverrideBase> callerRoot;
    RootRef<ScriptOverrideBase> doublerRoot;
    REQUIRE(bench.Make<ScriptOverrideBase>(CallerCallType, callerRoot) != nullptr);
    ScriptOverrideBase* doubler = bench.Make<ScriptOverrideBase>(DoublerCallType, doublerRoot);
    REQUIRE(doubler != nullptr);

    bench.runtime.SetEditMode(ScriptEditMode::World);
    CHECK(doubler->Score(3) == 4);
    CHECK(doubler->calls == 1);
    CHECK(bench.CallWith(callerRoot.Handle(), "Relay.Through", doublerRoot.Handle()) == 8);
    CHECK(doubler->calls == 2);
    bench.runtime.SetEditMode(ScriptEditMode::None);

    // Destroy hook(수명 통로)가 instance를 뗀다 — 객체는 회수 전이라 C++ 호출이 닿는다.
    {
        auto lease = stage.types.Acquire(DoublerCallType);
        REQUIRE(lease);
        const RuntimeExternalInstanceOps& ops = lease.Value().Ops().externalInstance;
        REQUIRE(ops.lifecycle != nullptr);
        ExternalLifecycleCall call;
        call.hook = ExternalLifecycleHook::Destroy;
        auto ended = ops.lifecycle(ops, doublerRoot.Handle(), call);
        REQUIRE(ended);
    }

    CHECK(bench.Instance(doublerRoot.Handle()) == sparks::NoBytecodeIndex);
    CHECK(doubler->Score(3) == 4);
    CHECK(doubler->calls == 3);
}

// 편집 호출 구간(55장 13a-D1·D5): 구간 안의 C++ 호출만 Sparks 구현이다. 겹친 구간은 마지막 것이
// 닫힐 때 끝나고, 다른 Registry의 구간과 임시 Registry의 구간은 열지 않는다.
TEST(ScriptOverride_EditorScope) {
    SystemAllocator allocator;
    Stage stage(allocator);
    REQUIRE(stage.Prepare());
    Modules program(allocator, stage, CallProgram, CallManifest);
    REQUIRE(program.built);
    Bench bench(allocator, stage);
    REQUIRE(bench.Start(program));
    RootRef<ScriptOverrideBase> root;
    ScriptOverrideBase* doubler = bench.Make<ScriptOverrideBase>(DoublerCallType, root);
    REQUIRE(doubler != nullptr);
    bench.runtime.SetEditMode(ScriptEditMode::World);
    CHECK(doubler->Score(3) == 4);
    {
        EditorScriptScope outer(bench.registry);
        CHECK(doubler->Score(3) == 8);
        {
            EditorScriptScope inner(bench.registry);
            CHECK(doubler->Score(3) == 8);
        }

        CHECK(bench.registry.InEditorScriptScope());
        CHECK(doubler->Score(3) == 8);
    }

    CHECK(!bench.registry.InEditorScriptScope());
    CHECK(doubler->Score(3) == 4);
    {
        ObjectRegistry other(allocator, stage.types, {0x5344, 9});
        {
            EditorScriptScope elsewhere(other);
            CHECK(doubler->Score(3) == 4);
        }

        REQUIRE(other.Shutdown(other.OwnerAccess()));
    }

    // 스크립트 안의 중첩 호출은 구간과 무관하게 Sparks 구현이다.
    RootRef<ScriptOverrideBase> callerRoot;
    REQUIRE(bench.Make<ScriptOverrideBase>(CallerCallType, callerRoot) != nullptr);
    {
        EditorScriptScope scope(bench.registry);
        CHECK(bench.CallWith(callerRoot.Handle(), "Relay.Through", root.Handle()) == 8);
    }

    bench.runtime.SetEditMode(ScriptEditMode::Detached);
    {
        EditorScriptScope scope(bench.registry);
        CHECK(doubler->Score(3) == 4);
        CHECK(bench.CallWith(callerRoot.Handle(), "Relay.Through", root.Handle()) == 8);
    }

    // 게임 모드로 돌아가면 구간 없이도 Sparks 구현이다.
    bench.runtime.SetEditMode(ScriptEditMode::None);
    CHECK(!bench.runtime.Session().ClockStopped());
    CHECK(doubler->Score(3) == 8);
}

// 구간 안의 fault는 C++ 구현이고 격리에 세지 않는다(13a-D7): 세 번을 넘겨도 정상 인자는 Sparks
// 구현이다. fault 기록은 남는다.
TEST(ScriptOverride_EditorScopeFaultsDoNotIsolate) {
    SystemAllocator allocator;
    Stage stage(allocator);
    REQUIRE(stage.Prepare());
    Modules program(allocator, stage, CallProgram, CallManifest);
    REQUIRE(program.built);
    Bench bench(allocator, stage);
    REQUIRE(bench.Start(program));
    RootRef<ScriptOverrideBase> root;
    ScriptOverrideBase* faulty = bench.Make<ScriptOverrideBase>(FaultyCallType, root);
    REQUIRE(faulty != nullptr);
    bench.runtime.SetEditMode(ScriptEditMode::World);
    EditorScriptScope scope(bench.registry);
    for (int32 round = 0; round < 5; ++round) {
        CHECK(faulty->Score(0) == 1);
    }

    CHECK(faulty->calls == 5);
    CHECK(faulty->Score(2) == 5);
    CHECK(faulty->calls == 5);
    REQUIRE(bench.runtime.Session().Faults().Size() == 1);
    CHECK(bench.runtime.Session().Faults()[0].count == 5);
}

// 구간이 열린 채 reload하면 다음 호출이 새 본문이다(13a-D9).
TEST(ScriptOverride_EditorScopeKeepsAcrossReload) {
    SystemAllocator allocator;
    Stage stage(allocator);
    REQUIRE(stage.Prepare());
    Modules first(allocator, stage, ReloadLibV1, ReloadMain, ReloadManifest);
    Modules body(allocator, stage, ReloadLibV2, ReloadMain, ReloadManifest);
    REQUIRE(first.built && body.built);
    Bench bench(allocator, stage);
    REQUIRE(bench.Start(first));
    RootRef<ScriptOverrideBase> root;
    ScriptOverrideBase* base = bench.Make<ScriptOverrideBase>(ReloadBaseType, root);
    REQUIRE(base != nullptr);
    bench.runtime.SetEditMode(ScriptEditMode::World);
    EditorScriptScope scope(bench.registry);
    CHECK(base->Score(1) == 101);
    auto reloaded = bench.Reload(body);
    REQUIRE(Applied(reloaded, bench));
    CHECK(base->Score(1) == 201);
    CHECK(base->calls == 0);
}

// 33.4절 행 — 스레드 동기 진입 깊이(d-D9): 자기를 엔진 타입으로 다시 부르는 재정의가
// ScriptMaxSyncNesting 겹을 넘으면 그 호출은 C++ 구현이고(CapacityExceeded) Error는 기록·함수마다
// 한 번이다.
TEST(ScriptOverride_SyncNestingLimit) {
    ManualScriptLogs logs;
    LogInstallScope installed(logs.logs);
    SystemAllocator allocator;
    Stage stage(allocator);
    REQUIRE(stage.Prepare());
    Modules program(allocator, stage, CallProgram, CallManifest);
    REQUIRE(program.built);
    Bench bench(allocator, stage);
    REQUIRE(bench.Start(program));
    RootRef<ScriptOverrideBase> root;
    ScriptOverrideBase* deep = bench.Make<ScriptOverrideBase>(DeepCallType, root);
    REQUIRE(deep != nullptr);
    // 32겹(ScriptMaxSyncNesting)이 Sparks(+1씩)이고 33번째가 C++ Score(40 - 32) = 9라 41이다.
    static_assert(ScriptMaxSyncNesting == 32);
    constexpr int32 Start = 40;
    constexpr int32 Expected = 41;
    CHECK(deep->Score(Start) == Expected);
    CHECK(deep->calls == 1);
    CHECK(deep->Score(Start) == Expected);
    CHECK(deep->Score(3) == 3);
    logs.Pump();
    CHECK(LogCount("levels deep in synchronous script calls") == 1);
}

// 33.4절 행 — fault는 C++ 구현이다(DependencyFailed). 격리(세 번째 fault) 뒤에는 정상 인자도 C++
// 구현이다(call.skipped).
TEST(ScriptOverride_FaultAndIsolation) {
    SystemAllocator allocator;
    Stage stage(allocator);
    REQUIRE(stage.Prepare());
    Modules program(allocator, stage, CallProgram, CallManifest);
    REQUIRE(program.built);
    Bench bench(allocator, stage);
    REQUIRE(bench.Start(program));
    RootRef<ScriptOverrideBase> root;
    ScriptOverrideBase* faulty = bench.Make<ScriptOverrideBase>(FaultyCallType, root);
    REQUIRE(faulty != nullptr);
    CHECK(faulty->Score(2) == 5);
    CHECK(faulty->calls == 0);
    for (int32 round = 0; round < 3; ++round) {
        CHECK(faulty->Score(0) == 1);
    }

    CHECK(faulty->calls == 3);
    CHECK(faulty->Score(2) == 3);
    CHECK(faulty->calls == 4);
}

// 진입 경계(d-D8): 새 진입인 재정의가 쓴 Sparks 필드는 호출이 끝나면 통지된다. VM 실행 안의
// 중첩 재정의는 바깥 진입 끝(여기서는 시험이 연 진입 — FlushFieldWrites)에서 통지된다.
TEST(ScriptOverride_EntryFlushes) {
    SystemAllocator allocator;
    Stage stage(allocator);
    REQUIRE(stage.Prepare());
    Modules program(allocator, stage, CallProgram, CallManifest);
    REQUIRE(program.built);
    Bench bench(allocator, stage);
    REQUIRE(bench.Start(program));
    RootRef<ScriptOverrideBase> callerRoot;
    RootRef<ScriptOverrideBase> doublerRoot;
    REQUIRE(bench.Make<ScriptOverrideBase>(CallerCallType, callerRoot) != nullptr);
    ScriptOverrideBase* doubler = bench.Make<ScriptOverrideBase>(DoublerCallType, doublerRoot);
    REQUIRE(doubler != nullptr);
    uint32 changes = 0;
    auto subscribed = bench.registry.TrySubscribe(
        bench.access, doublerRoot.Handle(), NotifyTarget{HitsId},
        FieldChangeDelegate::CreateLambda([&](ObjectHandle, Guid) noexcept { ++changes; }));
    REQUIRE(subscribed);

    doubler->Ping(1);
    CHECK(changes == 1);

    const uint64 refs[] = {bench.Vm(doublerRoot.Handle())};
    auto poked =
        bench.runtime.Session().Call(bench.Instance(callerRoot.Handle()), *bench.main,
                                     FunctionNamed(program.Main(), "Relay.Poke"),
                                     Span<const uint64>(), refs, Span<sparks::VmBuffer* const>());
    REQUIRE(poked);
    CHECK(poked.Value().outcome == sparks::VmOutcome::Returned);
    CHECK(bench.Field(doublerRoot.Handle(), HitsId) == 2);
    CHECK(changes == 1);
    bench.runtime.FlushFieldWrites();
    CHECK(changes == 2);
}

// 재정의 안(엔진 필드 쓰기 통지 — VM 실행 중)의 reload 적용은 거부된다(d-D10 — WrongContext).
TEST(ScriptOverride_NoReloadDuringCall) {
    SystemAllocator allocator;
    Stage stage(allocator);
    REQUIRE(stage.Prepare());
    Modules program(allocator, stage, CallProgram, CallManifest);
    REQUIRE(program.built);
    Bench bench(allocator, stage);
    REQUIRE(bench.Start(program));
    RootRef<ScriptOverrideBase> root;
    ScriptOverrideBase* writer = bench.Make<ScriptOverrideBase>(WriterCallType, root);
    REQUIRE(writer != nullptr);
    Guid lastValueId{};
    {
        auto lease = stage.types.Acquire(TypeIdOf<ScriptOverrideBase>());
        REQUIRE(lease);
        for (const FieldSchema& field : lease.Value().Schema().fields) {
            if (StringView(field.name.Data(), field.name.Size()) == "lastValue") {
                lastValueId = field.id;
            }
        }
    }

    REQUIRE(lastValueId != Guid{});
    ErrorCode nested = ErrorCode::None;
    uint32 notified = 0;
    auto subscribed = bench.registry.TrySubscribe(
        bench.access, root.Handle(), NotifyTarget{lastValueId},
        FieldChangeDelegate::CreateLambda([&](ObjectHandle, Guid) noexcept {
            ++notified;
            if (bench.runtime.Session().Running()) {
                auto reloaded = bench.Reload(program);
                nested = reloaded ? ErrorCode::None : reloaded.Error();
            }
        }));
    REQUIRE(subscribed);
    writer->Ping(5);
    CHECK(notified >= 1);
    CHECK(nested == ErrorCode::WrongContext);
    CHECK(
        bench.reason.View().Contains("inside a script execution", StringComparison::CaseSensitive));
    CHECK(writer->lastValue == 5);
    CHECK(writer->calls == 0);
}

// R1(본문만 — 등록 서명 같음): 옛 모듈을 놓은 뒤에도 C++ 호출이 새 본문이다. 다른 모듈의 파생(물려
// 받은 항목)도 같다(d-D10 — RelinkScriptOverrides).
TEST(ScriptOverride_BodyReloadRelinks) {
    SystemAllocator allocator;
    Stage stage(allocator);
    REQUIRE(stage.Prepare());
    Modules first(allocator, stage, ReloadLibV1, ReloadMain, ReloadManifest);
    Modules body(allocator, stage, ReloadLibV2, ReloadMain, ReloadManifest);
    REQUIRE(first.built && body.built);
    Bench bench(allocator, stage);
    REQUIRE(bench.Start(first));
    RootRef<ScriptOverrideBase> baseRoot;
    RootRef<ScriptOverrideBase> leafRoot;
    ScriptOverrideBase* base = bench.Make<ScriptOverrideBase>(ReloadBaseType, baseRoot);
    ScriptOverrideBase* leaf = bench.Make<ScriptOverrideBase>(ReloadLeafType, leafRoot);
    REQUIRE(base != nullptr && leaf != nullptr);
    CHECK(base->Score(1) == 101);
    CHECK(leaf->Score(1) == 101);
    auto reloaded = bench.Reload(body);
    REQUIRE(Applied(reloaded, bench));
    CHECK(reloaded.Value().typeRevisions == 0);
    CHECK(reloaded.Value().released >= 1);
    CHECK(bench.runtime.RetiredModules() == 0);
    CHECK(base->Score(1) == 201);
    CHECK(leaf->Score(1) == 201);
    CHECK(base->calls == 0 && leaf->calls == 0);
}

// R2로 기반의 재정의를 더하면 다음 C++ 호출부터 Sparks이고 다른 모듈의 파생 객체도 새 기반 표를
// 쓴다(BaseReloadRebuildsDerived — 리뷰 S4). 다시 지우면 C++ 구현이다.
TEST(ScriptOverride_ReloadAddsAndRemoves) {
    SystemAllocator allocator;
    Stage stage(allocator);
    REQUIRE(stage.Prepare());
    Modules first(allocator, stage, ReloadLibV1, ReloadMain, ReloadManifest);
    Modules added(allocator, stage, ReloadLibV3, ReloadMain, ReloadManifest);
    REQUIRE(first.built && added.built);
    Bench bench(allocator, stage);
    REQUIRE(bench.Start(first));
    RootRef<ScriptOverrideBase> baseRoot;
    RootRef<ScriptOverrideBase> leafRoot;
    ScriptOverrideBase* base = bench.Make<ScriptOverrideBase>(ReloadBaseType, baseRoot);
    ScriptOverrideBase* leaf = bench.Make<ScriptOverrideBase>(ReloadLeafType, leafRoot);
    REQUIRE(base != nullptr && leaf != nullptr);
    leaf->Ping(1);
    CHECK(leaf->lastValue == 1);

    auto grown = bench.Reload(added);
    REQUIRE(Applied(grown, bench));
    CHECK(grown.Value().typeRevisions >= 2);
    base->Ping(2);
    CHECK(base->lastValue == 1002);
    leaf->Ping(3);
    CHECK(leaf->lastValue == 1003);
    CHECK(leaf->Score(1) == 101);

    auto shrunk = bench.Reload(first);
    REQUIRE(Applied(shrunk, bench));
    leaf->Ping(4);
    CHECK(leaf->lastValue == 4);
    base->Ping(5);
    CHECK(base->lastValue == 5);
    CHECK(leaf->Score(1) == 101);
}

// 결과 쓰기(d-D7)의 단위 시험: Result의 Sparks `Error` case마다 실패 칸 ErrorCode(역 테이블), 범위
// 밖 코드·모양이 다른 반환은 CorruptData, 엔진 float로 담을 수 없는 값은 InvalidArgument다(VM
// float32 연산은 범위를 넘으면 NonFinite fault라 정상 스크립트로는 오지 않는 방어 분기).
TEST(ScriptOverride_ResultWriting) {
    SystemAllocator allocator;
    Stage stage(allocator);
    REQUIRE(stage.Prepare());
    Modules program(allocator, stage, CallProgram, CallManifest);
    REQUIRE(program.built);
    Bench bench(allocator, stage);
    REQUIRE(bench.Start(program));
    const sparks::BytecodeModule& module = program.Main();
    ScriptHost& host = bench.runtime.Host();
    const TypeId owner = TypeIdOf<ScriptOverrideBase>();
    // name 재정의의 계획을 세운다(Doubler 본문).
    const auto plan = [&](StringView name, StringView body, ScriptOverridePlan& out) noexcept {
        const Guid function = stage.FunctionId(name);
        StringBuilder<256> why(allocator);
        auto planned =
            host.PlanOverride(owner, owner, function, module.functions[FunctionNamed(module, body)],
                              DescriptorOf(module, function), out, why);
        return planned || FailWith("plan", why.View());
    };
    alignas(16) unsigned char frame[256] = {};

    ScriptOverridePlan check(allocator);
    REQUIRE(plan("Check", "Doubler.Check", check));
    REQUIRE(check.function->frameSize <= sizeof(frame));
    const ErrorCode expected[] = {
        ErrorCode::NotFound,         ErrorCode::InvalidArgument,  ErrorCode::IoError,
        ErrorCode::DependencyFailed, ErrorCode::PermissionDenied, ErrorCode::Busy,
        ErrorCode::ShuttingDown,     ErrorCode::Unsupported,      ErrorCode::Busy,
        ErrorCode::DependencyFailed};
    const auto* error = reinterpret_cast<const ErrorCode*>(frame + check.functionOps->errorOffset);
    for (uint32 at = 0; at < sizeof(expected) / sizeof(expected[0]); ++at) {
        REQUIRE(check.functionOps->construct(frame, allocator));
        sparks::VmSyncResult synced;
        synced.bank = ScalarBankIndex;
        synced.slots = 2;
        synced.values[0] = sparks::VmErrorResultCode(static_cast<sparks::VmScriptError>(at));
        CHECK(host.WriteOverrideResult(check, synced, frame));
        CHECK(*error == expected[at]);
        check.functionOps->destroy(frame);
    }

    {
        REQUIRE(check.functionOps->construct(frame, allocator));
        sparks::VmSyncResult synced;
        synced.bank = ScalarBankIndex;
        synced.slots = 2;
        synced.values[0] = sparks::VmErrorResultCode(sparks::VmScriptError::Failed) + 1;
        auto written = host.WriteOverrideResult(check, synced, frame);
        REQUIRE(!written);
        CHECK(written.Error() == ErrorCode::CorruptData);
        synced.values[0] = 0;
        synced.values[1] = 1;
        CHECK(host.WriteOverrideResult(check, synced, frame));
        CHECK(*error == ErrorCode::None);
        CHECK(*reinterpret_cast<const bool*>(frame + check.function->result.offset));
        synced.slots = 3;
        auto shaped = host.WriteOverrideResult(check, synced, frame);
        REQUIRE(!shaped);
        CHECK(shaped.Error() == ErrorCode::CorruptData);
        check.functionOps->destroy(frame);
    }

    ScriptOverridePlan scale(allocator);
    REQUIRE(plan("Scale", "Doubler.Scale", scale));
    REQUIRE(scale.function->frameSize <= sizeof(frame));
    {
        REQUIRE(scale.functionOps->construct(frame, allocator));
        sparks::VmSyncResult synced;
        synced.bank = ScalarBankIndex;
        synced.slots = 1;
        synced.values[0] = platform::BitCast<uint64>(2.5);
        CHECK(host.WriteOverrideResult(scale, synced, frame));
        CHECK(*reinterpret_cast<const float*>(frame + scale.function->result.offset) == 2.5f);
        synced.values[0] = platform::BitCast<uint64>(1.0e300);
        auto wide = host.WriteOverrideResult(scale, synced, frame);
        REQUIRE(!wide);
        CHECK(wide.Error() == ErrorCode::InvalidArgument);
        synced.bank = BufBankIndex;
        synced.values[0] = 0;
        auto banked = host.WriteOverrideResult(scale, synced, frame);
        REQUIRE(!banked);
        CHECK(banked.Error() == ErrorCode::CorruptData);
        scale.functionOps->destroy(frame);
    }

    ScriptOverridePlan deepen(allocator);
    REQUIRE(plan("Deepen", "Doubler.Deepen", deepen));
    REQUIRE(deepen.function->frameSize <= sizeof(frame));
    {
        REQUIRE(deepen.functionOps->construct(frame, allocator));
        sparks::VmSyncResult synced;
        synced.bank = BufBankIndex;
        synced.slots = 1;
        auto empty = host.WriteOverrideResult(deepen, synced, frame);
        REQUIRE(!empty);
        CHECK(empty.Error() == ErrorCode::CorruptData);
        deepen.functionOps->destroy(frame);
    }
}

} // namespace script_override_tests_file

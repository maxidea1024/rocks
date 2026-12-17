#include <ReflectionTestFixtures/ScriptExposureFixture.generated.h>
#include <ReflectionTestFixtures/ScriptOverrideFixture.generated.h>
#include <ReflectionTestFixtures/ReflectionTestFixtures.module.generated.h>
#include <Core/Error.h>
#include <Core/Memory/SystemAllocator.h>
#include <Object/ModuleRegistration.h>
#include <Object/ObjectRegistry.h>
#include <ScriptRuntime/ScriptHost.h>
#include <ScriptRuntime/ScriptRuntime.h>
#include <TestSupport/Test.h>
#include "ScriptRuntimeTestSupport.h"

// ScriptRuntime EI2g(Docs/Design/ScriptRuntime/10-EI2g.ko.md — Sparks 노출 표지)의 시험이다: host는
// 노출 표지가 없는 엔진 필드·함수·계산 속성 접근자를 묶지 않고(g-D4), 읽기 노출(ScriptReadOnly)
// 멤버의 일반 쓰기는 거부하되 struct 생성 직후의 멤버 초기화는 받는다(g-D6). 묶기 요청을 직접 주는
// 시험과, 위조한 binding schema(읽기 노출 멤버를 readWrite로 적은 것)로 컴파일한 모듈의 링크
// 시험이다 — 컴파일러가 놓친 쓰기도 host가 막는지 본다.
using namespace rocks;
using namespace rocks::test::script_runtime;
using reflection_fixture::IScriptOverrideQuiet;
using reflection_fixture::ScriptExposurePair;
using reflection_fixture::ScriptExposureTarget;
using reflection_fixture::ScriptOverrideBase;
using reflection_fixture::ScriptOverrideQuiet;
namespace script_exposure_tests_file {

namespace {

constexpr usize SchemaBytes = 4096;

sparks::BytecodeStableId StableOf(const Guid& id) noexcept {
    return sparks::BytecodeStableId{id.high, id.low};
}

sparks::BytecodeStableId FunctionOf(TypeRegistry& types, StringView name) noexcept {
    auto function = types.FindFunctionByName(TypeIdOf<ScriptExposureTarget>(), name);
    return function ? StableOf(function.Value().Schema().id) : sparks::BytecodeStableId{};
}

// type(클래스 또는 struct)의 C++ 필드 name의 안정 ID다(없으면 0).
sparks::BytecodeStableId FieldOf(TypeRegistry& types, TypeId type, StringView name) noexcept {
    auto lease = types.Acquire(type);
    if (!lease) {
        lease = types.AcquireValueType(type, TypeKind::Struct);
    }

    if (!lease) {
        return sparks::BytecodeStableId{};
    }

    for (const FieldSchema& entry : lease.Value().Schema().fields) {
        if (StringView(entry.name.Data(), entry.name.Size()) == name) {
            return StableOf(entry.id);
        }
    }

    return sparks::BytecodeStableId{};
}

// 묶기 결과가 기대(error가 None이면 성공)와 같고, 거부면 사유에 expected가 있는지 본다.
void Expect(ScriptHost& host, const sparks::VmBindRequest& request, ErrorCode error,
            StringView expected, Allocator& allocator) noexcept {
    StringBuilder<256> reason(allocator);
    auto bound = host.Bind(request, reason);
    if (error == ErrorCode::None) {
        if (!bound) {
            FailWith("bind", reason.View());
        }

        CHECK(bound);
        return;
    }

    CHECK(!bound && bound.Error() == error);
    if (reason.View().Find(expected, StringComparison::CaseSensitive) == StringView::NotFound) {
        FailWith("reason", reason.View());
    }
}

// binding schema다. forged면 읽기 노출 멤버(Seen·Pair.Fixed)를 readWrite로 적는다(컴파일러는 쓰기를
// 받고 host가 막아야 한다).
void BuildSchema(StringBuilderBase& out, bool forged) noexcept {
    const StringView seen = forged ? "readWrite" : "read";
    out.Append(R"({ "format": 1, "package": "Rocks", "module": "Fixture", "types": [
{ "name": "Pair", "id": @{ScriptExposurePair}, "kind": "struct", "fields": [
  { "name": "Fixed", "id": @{ScriptExposurePair.fixed}, "type": "int32", "access": ")")
        .Append(seen)
        .Append(R"(" },
  { "name": "Open", "id": @{ScriptExposurePair.open}, "type": "int32", "access": "readWrite" } ] },
{ "name": "ExposureTarget", "id": @{ScriptExposureTarget}, "kind": "object", "scriptExtensible": true, "fields": [
  { "name": "Seen", "id": @{ScriptExposureTarget.seen}, "type": "int32", "access": ")")
        .Append(seen)
        .Append(R"(" },
  { "name": "Open", "id": @{ScriptExposureTarget.open}, "type": "int32", "access": "readWrite" },
  { "name": "Duo", "id": @{ScriptExposureTarget.pair}, "type": "Pair", "access": "readWrite" },
  { "name": "View", "computed": true, "getter": @{ScriptExposureTarget:GetView}, "type": "int32", "access": "read" } ],
  "functions": [ { "name": "Touch", "id": @{ScriptExposureTarget:Touch} } ] }
] })");
}

} // namespace

// 묶기 요청을 직접 준다: 표지 없는 함수·필드·struct 멤버·접근자는 거부, 읽기 노출 멤버는 읽기와
// 생성 초기화만 받고 일반 쓰기는 거부, getter만 있는 계산 속성은 쓰기·초기화를 거부한다.
TEST(ScriptExposure_RefusesUnexposedBindings) {
    SystemAllocator allocator;
    TypeRegistry types(allocator);
    ModuleRegistration registration(types, allocator);
    REQUIRE(generated::ReflectionTestFixtures::RegisterModuleTypes(registration));
    {
        ObjectRegistry registry(allocator, types, {0x5345, 1});
        const ObjectAccessContext access = registry.OwnerAccess();
        ScriptHost host(allocator, registry, access);
        const TypeId target = TypeIdOf<ScriptExposureTarget>();
        const TypeId pair = TypeIdOf<ScriptExposurePair>();

        // 함수: ScriptCallable만 묶는다.
        {
            sparks::VmBindRequest request;
            request.kind = sparks::BytecodeRefKind::NativeFunction;
            request.owner = StableOf(target);
            request.name = "ExposureTarget.Touch";
            request.descriptor = "x>void";
            request.id = FunctionOf(types, "Touch");
            REQUIRE(!request.id.IsZero());
            Expect(host, request, ErrorCode::None, {}, allocator);
            request.name = "ExposureTarget.Secret";
            request.id = FunctionOf(types, "Secret");
            REQUIRE(!request.id.IsZero());
            Expect(host, request, ErrorCode::InvalidArgument,
                   "the engine function is not exposed to scripts (ScriptCallable)", allocator);
        }

        // 클래스 필드와 struct 멤버: 표지 없으면 읽기도 거부, 읽기 노출은 일반 쓰기만 거부한다.
        struct MemberCase {
            sparks::BytecodeRefKind kind;
            TypeId owner;
            StringView field;
            bool written;
            bool initialized;
            ErrorCode error;
            StringView expected;
        };
        constexpr StringView Hidden = "the engine field is not exposed to scripts";
        constexpr StringView ReadOnly = "the module writes an engine field that is read-only";
        const MemberCase members[] = {
            {sparks::BytecodeRefKind::Field, target, "seen", false, false, ErrorCode::None, {}},
            {sparks::BytecodeRefKind::Field, target, "seen", true, false,
             ErrorCode::InvalidArgument, ReadOnly},
            {sparks::BytecodeRefKind::Field, target, "open", true, false, ErrorCode::None, {}},
            {sparks::BytecodeRefKind::Field, target, "hidden", false, false,
             ErrorCode::InvalidArgument, Hidden},
            {sparks::BytecodeRefKind::Field, target, "hidden", false, true,
             ErrorCode::InvalidArgument, Hidden},
            {sparks::BytecodeRefKind::StructField,
             pair,
             "fixed",
             false,
             false,
             ErrorCode::None,
             {}},
            {sparks::BytecodeRefKind::StructField, pair, "fixed", false, true, ErrorCode::None, {}},
            {sparks::BytecodeRefKind::StructField, pair, "fixed", true, true,
             ErrorCode::InvalidArgument, ReadOnly},
            {sparks::BytecodeRefKind::StructField, pair, "open", true, true, ErrorCode::None, {}},
            {sparks::BytecodeRefKind::StructField, pair, "hidden", false, false,
             ErrorCode::InvalidArgument, Hidden},
            {sparks::BytecodeRefKind::StructField, pair, "hidden", false, true,
             ErrorCode::InvalidArgument, Hidden},
        };
        for (const MemberCase& entry : members) {
            sparks::VmBindRequest request;
            request.kind = entry.kind;
            request.owner = StableOf(entry.owner);
            request.name = "Exposure.Member";
            request.descriptor = ">i32";
            request.id = FieldOf(types, entry.owner, entry.field);
            request.written = entry.written;
            request.initialized = entry.initialized;
            REQUIRE(!request.id.IsZero());
            Expect(host, request, entry.error, entry.expected, allocator);
        }

        // 계산 속성: getter는 ScriptGetter, setter는 ScriptSetter가 있어야 하고 setter 없는 속성에
        // 쓰는(초기화 포함) 모듈은 거부한다.
        struct ComputedCase {
            StringView getter;
            StringView setter;
            bool written;
            bool initialized;
            ErrorCode error;
            StringView expected;
        };
        const ComputedCase computed[] = {
            {"GetView", "", false, false, ErrorCode::None, {}},
            {"Peek", "", false, false, ErrorCode::InvalidArgument,
             "the getter is not exposed to scripts (ScriptGetter)"},
            {"GetView", "SetView", false, false, ErrorCode::InvalidArgument,
             "the setter is not exposed to scripts (ScriptSetter)"},
            {"GetView", "", true, false, ErrorCode::InvalidArgument,
             "the module writes a computed property that has no setter"},
            {"GetView", "", false, true, ErrorCode::InvalidArgument,
             "the module writes a computed property that has no setter"},
        };
        for (const ComputedCase& entry : computed) {
            sparks::VmBindRequest request;
            request.kind = sparks::BytecodeRefKind::Field;
            request.owner = StableOf(target);
            request.name = "ExposureTarget.View";
            request.descriptor = ">i32";
            request.getter = FunctionOf(types, entry.getter);
            request.setter = entry.setter.IsEmpty() ? sparks::BytecodeStableId{}
                                                    : FunctionOf(types, entry.setter);
            request.written = entry.written;
            request.initialized = entry.initialized;
            REQUIRE(!request.getter.IsZero());
            Expect(host, request, entry.error, entry.expected, allocator);
        }

        REQUIRE(registry.Shutdown(access));
    }

    REQUIRE(registration.Unregister());
    REQUIRE(types.Shutdown());
}

// 재정의 가능 함수(ScriptOverridable — 노출 포함, 40장 e10-D1)는 ScriptCallable 없이 묶인다. IR-D14
// 재정의는 클래스 owner와 interface 함수 ID로 묶이고, interface 함수에 노출 표지가 없어도 클래스
// override의 표지로 받는다(41장 33.8.7). interface 자신을 owner로 주면 그 함수의 표지만 본다.
TEST(ScriptExposure_OverridableFunctionsBind) {
    SystemAllocator allocator;
    TypeRegistry types(allocator);
    ModuleRegistration registration(types, allocator);
    REQUIRE(generated::ReflectionTestFixtures::RegisterModuleTypes(registration));
    {
        ObjectRegistry registry(allocator, types, {0x5346, 1});
        const ObjectAccessContext access = registry.OwnerAccess();
        ScriptHost host(allocator, registry, access);
        auto ping = types.FindFunctionByName(TypeIdOf<ScriptOverrideBase>(), "Ping");
        auto whisper = types.FindFunctionByName(TypeIdOf<IScriptOverrideQuiet>(), "Whisper");
        REQUIRE(ping);
        REQUIRE(whisper);
        sparks::VmBindRequest request;
        request.kind = sparks::BytecodeRefKind::NativeFunction;
        request.owner = StableOf(TypeIdOf<ScriptOverrideBase>());
        request.name = "ScriptOverrideBase.Ping";
        request.descriptor = "x,i32>void";
        request.id = StableOf(ping.Value().Schema().id);
        Expect(host, request, ErrorCode::None, {}, allocator);

        request.owner = StableOf(TypeIdOf<ScriptOverrideQuiet>());
        request.name = "ScriptOverrideQuiet.Whisper";
        request.descriptor = "x,i32>i32";
        request.id = StableOf(whisper.Value().Schema().id);
        Expect(host, request, ErrorCode::None, {}, allocator);

        request.owner = StableOf(TypeIdOf<IScriptOverrideQuiet>());
        request.name = "IScriptOverrideQuiet.Whisper";
        Expect(host, request, ErrorCode::InvalidArgument,
               "the engine function is not exposed to scripts (ScriptCallable)", allocator);
        REQUIRE(registry.Shutdown(access));
    }

    REQUIRE(registration.Unregister());
    REQUIRE(types.Shutdown());
}

// IR-D14 호출(41장 33.8.10 리뷰 S5): 클래스 owner와 interface 함수 ID로 묶은 호출이 interface
// 함수 handle의 thunk를 거쳐 클래스의 C++ 구현에 닿는다.
TEST(ScriptExposure_InterfaceOverrideCalls) {
    SystemAllocator allocator;
    TypeRegistry types(allocator);
    ModuleRegistration registration(types, allocator);
    REQUIRE(generated::ReflectionTestFixtures::RegisterModuleTypes(registration));
    {
        ObjectRegistry registry(allocator, types, {0x5346, 2});
        const ObjectAccessContext access = registry.OwnerAccess();
        StringBuilder<SchemaBytes> schema(allocator);
        REQUIRE(ExpandSchema(types, {},
                             R"({ "format": 1, "package": "Rocks", "module": "Fixture", "types": [
{ "name": "Quiet", "id": @{ScriptOverrideQuiet}, "kind": "object", "scriptExtensible": true, "functions": [
  { "name": "Whisper", "id": @{IScriptOverrideQuiet:Whisper}, "parameters": [ { "name": "value", "type": "int32" } ], "returns": "int32" } ] }
] })",
                             schema));
        Compiled compiled(allocator);
        const sparks::BytecodeModule* module =
            compiled.Build(schema.View(), R"(class Listener : Quiet {
    fn Use(): int32 {
        return Whisper(4);
    }
}
)");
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
            auto quiet = registry.NewObject<ScriptOverrideQuiet>(
                access, TypeIdOf<ScriptOverrideQuiet>(), {}, {});
            REQUIRE(quiet);
            sparks::VmCallResult init;
            auto instance = runtime.Session().CreateInstance(
                runtime.Host().ToVm(quiet.Value().Handle()).Value(), *linked.Value(), 0, init);
            REQUIRE(instance);
            REQUIRE(instance.Value() != sparks::NoBytecodeIndex);
            auto called =
                runtime.Session().Call(instance.Value(), *linked.Value(),
                                       FunctionNamed(*module, "Listener.Use"), {}, {}, {});
            REQUIRE(called);
            CHECK(called.Value().outcome == sparks::VmOutcome::Returned);
            CHECK(static_cast<int32>(runtime.Session().Execution().ReturnedSlots()[0]) == 5);
            runtime.Session().DetachAll();
        }

        REQUIRE(registry.Shutdown(access));
    }

    REQUIRE(registration.Unregister());
    REQUIRE(types.Shutdown());
}

// 엔진 기반 구현 호출(`base.F(...)` — ScriptRuntime 41장 33.8.3)은 CALLN과 NativeBaseFunction
// 참조로 컴파일되지만, 그 참조의 묶음은 EI10d다. 그 전까지 host가 그 참조를 거부하고 링크는
// InvalidArgument로 끝난다(조용히 다른 함수로 묶지 않는다).
TEST(ScriptExposure_NativeBaseRefused) {
    SystemAllocator allocator;
    TypeRegistry types(allocator);
    ModuleRegistration registration(types, allocator);
    REQUIRE(generated::ReflectionTestFixtures::RegisterModuleTypes(registration));
    {
        ObjectRegistry registry(allocator, types, {0x5347, 2});
        const ObjectAccessContext access = registry.OwnerAccess();
        StringBuilder<SchemaBytes> schema(allocator);
        REQUIRE(ExpandSchema(types, {},
                             R"({ "format": 1, "package": "Rocks", "module": "Fixture", "types": [
{ "name": "Probe", "id": @{ScriptOverrideBase}, "kind": "object", "scriptExtensible": true, "functions": [
  { "name": "Score", "id": @{ScriptOverrideBase:Score}, "overridable": true, "parameters": [ { "name": "start", "type": "int32" } ], "returns": "int32" } ] }
] })",
                             schema));
        Compiled compiled(allocator);
        const sparks::BytecodeModule* module =
            compiled.Build(schema.View(), R"(class Doubler : Probe {
    override fn Score(start: int32): int32 {
        return base.Score(start) * 2;
    }
}
)");
        if (module == nullptr) {
            FailWith("compile", compiled.FirstDiagnostic());
        }

        REQUIRE(module);
        bool based = false;
        for (const sparks::BytecodeRef& ref : module->refs) {
            based = based || ref.kind == sparks::BytecodeRefKind::NativeBaseFunction;
        }

        CHECK(based);
        {
            ScriptRuntime runtime(allocator, registry, access);
            StringBuilder<256> reason(allocator);
            auto linked = runtime.AddModule(*module, reason);
            REQUIRE(!linked);
            if (linked.Error() != ErrorCode::InvalidArgument) {
                FailWith("link", reason.View());
            }

            CHECK(linked.Error() == ErrorCode::InvalidArgument);
            CHECK(reason.View().Contains("not bound by the host", StringComparison::CaseSensitive));
        }

        REQUIRE(registry.Shutdown(access));
    }

    REQUIRE(registration.Unregister());
    REQUIRE(types.Shutdown());
}

// 컴파일한 모듈의 링크: 노출 멤버의 읽기·쓰기·호출·생성은 링크되고, 위조 schema로 컴파일된 읽기
// 노출 멤버의 일반 쓰기는 host가 막는다. 같은 위조 schema에서도 struct 생성 인자(초기화)는 받는다.
TEST(ScriptExposure_LinkClassifiesWrites) {
    SystemAllocator allocator;
    TypeRegistry types(allocator);
    ModuleRegistration registration(types, allocator);
    REQUIRE(generated::ReflectionTestFixtures::RegisterModuleTypes(registration));
    {
        ObjectRegistry registry(allocator, types, {0x5345, 2});
        const ObjectAccessContext access = registry.OwnerAccess();
        struct Case {
            bool forged;
            StringView program;
            StringView refused; // 비면 링크된다
        };
        const Case cases[] = {
            {false,
             R"(class D : ExposureTarget {
    fn Use(): int32 {
        Open = Seen + View;
        Touch();
        var p = Pair(Fixed: 3, Open: 4);
        p.Open = 5;
        Duo = p;
        Duo.Open = 6;
        return Duo.Fixed + p.Fixed;
    }
}
)",
             {}},
            {true,
             R"(class D : ExposureTarget {
    fn Use(): int32 {
        let p = Pair(Fixed: 3);
        return p.Fixed + Seen;
    }
}
)",
             {}},
            {true, R"(class D : ExposureTarget {
    fn Use() {
        Seen = 1;
    }
}
)",
             "the module writes an engine field that is read-only to scripts"},
            {true, R"(fn Use(): int32 {
    var p = Pair(Open: 1);
    p.Fixed = 3;
    return p.Fixed;
}
)",
             "the module writes an engine field that is read-only to scripts"},
            {true, R"(class D : ExposureTarget {
    fn Use() {
        Duo.Fixed = 3;
    }
}
)",
             "the module writes an engine field that is read-only to scripts"},
        };
        for (const Case& entry : cases) {
            StringBuilder<SchemaBytes> text(allocator);
            BuildSchema(text, entry.forged);
            StringBuilder<SchemaBytes> schema(allocator);
            REQUIRE(ExpandSchema(types, {}, text.View(), schema));
            Compiled compiled(allocator);
            const sparks::BytecodeModule* module = compiled.Build(schema.View(), entry.program);
            if (module == nullptr) {
                FailWith("compile", compiled.FirstDiagnostic());
            }

            REQUIRE(module);
            ScriptRuntime runtime(allocator, registry, access);
            StringBuilder<256> reason(allocator);
            auto linked = runtime.AddModule(*module, reason);
            if (entry.refused.IsEmpty()) {
                if (!linked) {
                    FailWith("link", reason.View());
                }

                CHECK(linked);
                continue;
            }

            CHECK(!linked);
            if (reason.View().Find(entry.refused, StringComparison::CaseSensitive) ==
                StringView::NotFound) {
                FailWith("reason", reason.View());
            }

            CHECK(runtime.Host().BindingCount() == 0);
        }

        REQUIRE(registry.Shutdown(access));
    }

    REQUIRE(registration.Unregister());
    REQUIRE(types.Shutdown());
}

} // namespace script_exposure_tests_file

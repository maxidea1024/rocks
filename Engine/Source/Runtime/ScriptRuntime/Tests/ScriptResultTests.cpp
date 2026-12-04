#include <ReflectionTestFixtures/FunctionFixture.generated.h>
#include <ReflectionTestFixtures/ResultFixture.generated.h>
#include <ReflectionTestFixtures/ReflectionTestFixtures.module.generated.h>
#include <Core/Error.h>
#include <Core/Memory/SystemAllocator.h>
#include <Object/ModuleRegistration.h>
#include <Object/ObjectRegistry.h>
#include <Platform/Memory.h>
#include <ScriptRuntime/ScriptRuntime.h>
#include <SparksVm/Vm.h>
#include <TestSupport/Test.h>
#include "ScriptRuntimeTestSupport.h"

// ScriptRuntime EI2f1(Docs/Design/ScriptRuntime/README.ko.md 12절 — Result 반환)의 시험이다:
// Result를 돌려주는 엔진 함수(ResultTarget — ResultFixture.h)를 Sparks 메서드가 부르고, 성공
// 값(int32·bool·float32·enum· string — Buf Result), 함수 실패의 `Error` case 대응(표의 행),
// Result<void>, 문맥 오류의 계약 위반, 파괴 지연 대상의 실패(Error.Failed)를 본다.
using namespace rocks;
using namespace rocks::test::script_runtime;
using reflection_fixture::CallMode;
using reflection_fixture::ResultTarget;
namespace script_result_tests_file {

namespace {

constexpr usize SchemaBytes = 4096;

constexpr StringView SchemaText =
    R"({ "format": 1, "package": "Rocks", "module": "Fixture", "types": [
{ "name": "Error", "id": "53524553000000000000000000000001", "kind": "enum", "cases": [ "NotFound", "InvalidArgument", "LoadFailed", "SpawnFailed", "NotAuthority", "AlreadyTraveling", "ModuleUnloading", "Unsupported", "Busy", "Failed" ] },
{ "name": "CallMode", "id": @{CallMode}, "kind": "enum", "cases": [ "Plain", "Doubled" ] },
{ "name": "ResultTarget", "id": @{ResultTarget}, "kind": "object", "scriptExtensible": true, "functions": [
  { "name": "Half", "id": @{ResultTarget:Half}, "parameters": [ { "name": "value", "type": "int32" } ], "returns": "Result<int32>" },
  { "name": "Check", "id": @{ResultTarget:Check}, "parameters": [ { "name": "code", "type": "int32" } ], "returns": "Result<bool>" },
  { "name": "Scale", "id": @{ResultTarget:Scale}, "parameters": [ { "name": "value", "type": "float32" } ], "returns": "Result<float32>" },
  { "name": "Mode", "id": @{ResultTarget:Mode}, "parameters": [ { "name": "doubled", "type": "bool" } ], "returns": "Result<CallMode>" },
  { "name": "Describe", "id": @{ResultTarget:Describe}, "parameters": [ { "name": "value", "type": "int32" } ], "returns": "Result<string>" },
  { "name": "Touch", "id": @{ResultTarget:Touch}, "parameters": [ { "name": "code", "type": "int32" } ], "returns": "Result<void>" } ] }
] })";

constexpr StringView Program = R"(fn CaseOf(e: Error): int32 {
    if (e == Error.NotFound) {
        return 10;
    }

    if (e == Error.InvalidArgument) {
        return 11;
    }

    if (e == Error.Unsupported) {
        return 17;
    }

    if (e == Error.Busy) {
        return 18;
    }

    if (e == Error.Failed) {
        return 19;
    }

    return 99;
}

class Invoker : ResultTarget {
    fn Halve(v: int32): int32 {
        let r = Half(v);
        if (let value = r.Value) {
            return value;
        }

        if (let e = r.Error) {
            return -CaseOf(e);
        }

        return -1;
    }

    fn CheckCode(code: int32): int32 {
        let r = Check(code);
        if (let e = r.Error) {
            return CaseOf(e);
        }

        if (r.Value == true) {
            return 1;
        }

        return 0;
    }

    fn Scaled(v: float32): float32 {
        let r = Scale(v);
        if (let x = r.Value) {
            return x;
        }

        return -1.0;
    }

    fn ModeOf(d: bool): CallMode {
        let r = Mode(d);
        if (let m = r.Value) {
            return m;
        }

        return CallMode.Plain;
    }

    fn Described(v: int32): string {
        let r = Describe(v);
        if (let text = r.Value) {
            return text;
        }

        if (let e = r.Error) {
            return "error ${CaseOf(e)}";
        }

        return "none";
    }

    fn Touched(code: int32): int32 {
        let r = Touch(code);
        if (let e = r.Error) {
            return CaseOf(e);
        }

        return 0;
    }
}
)";

constexpr StringView Manifest = R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Main.Invoker", "id": "00000000000000000000000000000501", "aliases": [], "retired": false }
] })json";

constexpr TypeId InvokerType{0, 0x501};

uint64 Signed(int64 value) noexcept {
    return static_cast<uint64>(value);
}

int64 Code(ErrorCode error) noexcept {
    return static_cast<int64>(error);
}

} // namespace

// Result 반환 엔진 함수의 성공 값·실패 case·Result<void>·Buf Result·문맥 오류·파괴 지연.
TEST(ScriptResult_MapsValuesAndErrors) {
    SystemAllocator allocator;
    TypeRegistry types(allocator);
    ModuleRegistration registration(types, allocator);
    REQUIRE(generated::ReflectionTestFixtures::RegisterModuleTypes(registration));
    {
        ObjectRegistry registry(allocator, types, {0x5352, 9});
        const ObjectAccessContext access = registry.OwnerAccess();
        StringBuilder<SchemaBytes> schema(allocator);
        const NamedTypeId named[] = {{"CallMode", GeneratedType<CallMode>::Id()}};
        REQUIRE(ExpandSchema(types, named, SchemaText, schema));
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
            auto invoker = registry.NewObject<ResultTarget>(access, InvokerType, {}, {});
            REQUIRE(invoker);
            const uint64 handle = runtime.Host().ToVm(invoker.Value().Handle()).Value();
            const uint32 instance = runtime.Session().Find(handle);
            REQUIRE(instance != sparks::NoBytecodeIndex);
            const auto call = [&](StringView method, uint64 argument,
                                  sparks::VmOutcome expected =
                                      sparks::VmOutcome::Returned) noexcept {
                const uint64 scalars[] = {argument};
                auto called = runtime.Session().Call(
                    instance, *linked.Value(), FunctionNamed(*module, method), scalars, {}, {});
                return called && called.Value().outcome == expected;
            };
            const auto returned = [&]() noexcept {
                return runtime.Session().Execution().ReturnedSlots()[0];
            };

            // 성공 값과 함수 실패(InvalidArgument case).
            REQUIRE(call("Invoker.Halve", 8));
            CHECK(returned() == 4);
            REQUIRE(call("Invoker.Halve", 7));
            CHECK(static_cast<int64>(returned()) == -11);

            // 실패 코드 → `Error` case 표의 행(문맥·스레드·종료와 메모리 고갈은 아래).
            struct Row {
                ErrorCode error;
                uint64 expected;
            };
            const Row rows[] = {{ErrorCode::None, 1},
                                {ErrorCode::NotFound, 10},
                                {ErrorCode::InvalidArgument, 11},
                                {ErrorCode::Overflow, 11},
                                {ErrorCode::TypeMismatch, 11},
                                {ErrorCode::AlreadyExists, 11},
                                {ErrorCode::AlreadyRegistered, 11},
                                {ErrorCode::CycleDetected, 11},
                                {ErrorCode::Unsupported, 17},
                                {ErrorCode::UnsupportedCapability, 17},
                                {ErrorCode::Busy, 18},
                                {ErrorCode::NotReady, 18},
                                {ErrorCode::StaleHandle, 19},
                                {ErrorCode::Destroyed, 19},
                                {ErrorCode::ScopeClosed, 19},
                                {ErrorCode::Cancelled, 19},
                                {ErrorCode::CapacityExceeded, 19},
                                {ErrorCode::DependencyFailed, 19},
                                {ErrorCode::IoError, 19},
                                {ErrorCode::CorruptData, 19},
                                {ErrorCode::AuthenticationFailed, 19}};
            for (const Row& row : rows) {
                REQUIRE(call("Invoker.CheckCode", Signed(Code(row.error))));
                CHECK(returned() == row.expected);
            }

            // 문맥 오류는 계약 위반 fault다(스크립트가 처리할 실패가 아니다).
            CHECK(call("Invoker.CheckCode", Signed(Code(ErrorCode::WrongContext)),
                       sparks::VmOutcome::Faulted));

            // float32·enum·Result<void>.
            REQUIRE(call("Invoker.Scaled", platform::BitCast<uint64>(double(3.0f))));
            CHECK(platform::BitCast<double>(returned()) == 1.5);
            REQUIRE(call("Invoker.ModeOf", 1));
            CHECK(returned() == 1);
            REQUIRE(call("Invoker.Touched", 0));
            CHECK(returned() == 0);
            REQUIRE(call("Invoker.Touched", Signed(Code(ErrorCode::Busy))));
            CHECK(returned() == 18);

            // 문자열 결과(Buf Result).
            REQUIRE(call("Invoker.Described", 0));
            Span<sparks::VmBuffer* const> text = runtime.Session().Execution().ReturnedBuffers();
            REQUIRE(text.Size() == 1);
            CHECK(sparks::VmStringOf(text[0]) == StringView("zero"));
            runtime.Session().Execution().ReleaseReturned();
            REQUIRE(call("Invoker.Described", Signed(-1)));
            text = runtime.Session().Execution().ReturnedBuffers();
            REQUIRE(text.Size() == 1);
            CHECK(sparks::VmStringOf(text[0]) == StringView("error 10"));
            runtime.Session().Execution().ReleaseReturned();

            // 파괴 지연 대상의 Result 함수는 부르지 않고 실패(Error.Failed)를 돌려준다.
            const ResultTarget* before = nullptr;
            int32 hits = 0;
            {
                auto borrow = registry.Resolve<ResultTarget>(access, invoker.Value().Handle());
                REQUIRE(borrow);
                before = borrow.Value().Get().Value();
                hits = before->hits;
            }

            runtime.Host().SetPendingDestroyQuery([](void*, ObjectHandle) noexcept { return true; },
                                                  nullptr);
            REQUIRE(call("Invoker.Touched", 0));
            CHECK(returned() == 19);
            runtime.Host().SetPendingDestroyQuery(nullptr, nullptr);
            {
                auto borrow = registry.Resolve<ResultTarget>(access, invoker.Value().Handle());
                REQUIRE(borrow);
                CHECK(borrow.Value().Get().Value()->hits == hits);
            }
        }

        REQUIRE(registry.Shutdown(access));
        REQUIRE(runtime.UnregisterClasses());
    }

    REQUIRE(registration.Unregister());
    REQUIRE(types.Shutdown());
}

// 모든 ErrorCode가 Result 실패 분류에 있다(새 ErrorCode를 더하면 이 시험이 대응을 정하라고 알린다).
TEST(ScriptResult_ErrorTableCoversEveryCode) {
    // 이름이 있는 코드는 모두 본다(끝에 더한 새 코드도 — 이름 표가 "Unknown"을 주는 첫 값에서
    // 멈춘다).
    uint32 checked = 0;
    for (uint32 code = static_cast<uint32>(ErrorCode::InvalidArgument);
         StringView(ErrorCodeName(static_cast<ErrorCode>(code))) != StringView("Unknown"); ++code) {
        ++checked;
        if (!ScriptHost::KnowsErrorCode(static_cast<ErrorCode>(code))) {
            FailWith("unmapped", ErrorCodeName(static_cast<ErrorCode>(code)));
        }
    }

    CHECK(checked >= static_cast<uint32>(ErrorCode::CorruptData));
}

} // namespace script_result_tests_file

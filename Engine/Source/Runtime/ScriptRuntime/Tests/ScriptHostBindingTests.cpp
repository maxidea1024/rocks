#include <ReflectionTestFixtures/FunctionFixture.generated.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/StringBuilder.h>
#include <Object/FunctionCall.h>
#include <Object/ObjectRegistry.h>
#include <Object/TypeRegistry.h>
#include <ScriptRuntime/ScriptRuntime.h>
#include <SparksVm/Vm.h>
#include <TestSupport/Test.h>
#include "ScriptRuntimeTestSupport.h"

// ScriptRuntime EI2c2(Docs/Design/ScriptRuntime/README.ko.md SR-D4–SR-D6·8절)의 시험이다: 리플렉션
// fixture CallTarget(FunctionFixture.h)을 등록하고, 등록된 ID로 binding schema를 만들어 Sparks
// 모듈을 컴파일한 뒤 host가 엔진 함수(인스턴스·static·const, int32·string·enum·객체 인자)와
// 필드(int32· string 읽기·쓰기)를 ID로 묶어 부르는지, `as?`(엔진 파생 클래스), 엔진 enum 이름 보간,
// World 파괴 지연 대상의 건너뛰기, 묶기 거부(서술자 불일치·Result 반환·없는 ID·ID 없음)를 본다.
using namespace rocks;
using namespace rocks::test::script_runtime;
using reflection_fixture::CallMode;
using reflection_fixture::CallTarget;
using reflection_fixture::CallTargetChild;
namespace script_host_binding_tests_file {

namespace {

constexpr usize SchemaBytes = 4096;

// binding schema의 변형이다(묶기 거부 시험 — 하나만 어긋난다).
enum class SchemaVariant : uint8 {
    Good,
    WrongParameter, // Add의 매개변수가 int64(엔진은 int32)
    WrongField,     // Amount가 int64(엔진은 int32)
    UnknownFunction // Add의 id가 등록되지 않은 FunctionId
};

Guid FieldId(TypeRegistry& types, StringView name) noexcept {
    auto lease = types.Acquire(TypeIdOf<CallTarget>());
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

Guid FunctionId(TypeRegistry& types, StringView name) noexcept {
    auto function = types.FindFunctionByName(TypeIdOf<CallTarget>(), name);
    return function ? function.Value().Schema().id : Guid{};
}

// fixture의 binding schema다(이름은 Sparks 쪽 이름 — host는 ID로만 묶는다).
void BuildSchema(StringBuilderBase& out, TypeRegistry& types, SchemaVariant variant) noexcept {
    const auto function = [&](StringView name, const Guid& id, StringView rest) noexcept {
        out.AppendFormat(R"({{ "name": "{}", "id": )", name);
        AppendStableId(out, id);
        out.Append(rest).Append(" }");
    };

    out.Append(R"({ "format": 1, "package": "Rocks", "module": "Fixture", "types": [
{ "name": "CallMode", "id": )");
    AppendStableId(out, GeneratedType<CallMode>::Id());
    out.Append(R"(, "kind": "enum", "cases": [ "Plain", "Doubled" ] },
{ "name": "CallTarget", "id": )");
    AppendStableId(out, TypeIdOf<CallTarget>());
    out.Append(
        R"(, "kind": "object", "scriptExtensible": true, "fields": [ { "name": "Amount", "id": )");
    AppendStableId(out, FieldId(types, "total"));
    out.Append(variant == SchemaVariant::WrongField ? R"(, "type": "int64")"
                                                    : R"(, "type": "int32")");
    out.Append(R"(, "access": "readWrite" }, { "name": "Label", "id": )");
    AppendStableId(out, FieldId(types, "label"));
    out.Append(R"(, "type": "string", "access": "readWrite" } ], "functions": [
)");
    function("Add",
             variant == SchemaVariant::UnknownFunction ? Guid{0x5352, 0x99}
                                                       : FunctionId(types, "Add"),
             variant == SchemaVariant::WrongParameter
                 ? R"(, "parameters": [ { "name": "amount", "type": "int64" } ])"
                 : R"(, "parameters": [ { "name": "amount", "type": "int32" } ])");
    out.Append(",\n");
    function("Total", FunctionId(types, "Total"), R"(, "returns": "int32", "pure": true)");
    out.Append(",\n");
    function(
        "Twice", FunctionId(types, "Twice"),
        R"(, "static": true, "parameters": [ { "name": "value", "type": "int32" } ], "returns": "int32", "pure": true)");
    out.Append(",\n");
    function("Note", FunctionId(types, "Note"),
             R"(, "parameters": [ { "name": "text", "type": "string" } ])");
    out.Append(",\n");
    function("Choose", FunctionId(types, "Choose"),
             R"(, "parameters": [ { "name": "mode", "type": "CallMode" } ])");
    out.Append(",\n");
    function(
        "Same", FunctionId(types, "Same"),
        R"(, "parameters": [ { "name": "other", "type": "CallTarget?" }, { "name": "weak", "type": "CallTarget?" } ], "returns": "bool", "pure": true)");
    out.Append(",\n");
    function("Remember", FunctionId(types, "Remember"),
             R"(, "parameters": [ { "name": "other", "type": "CallTarget?" } ])");
    out.Append(",\n");
    function("Rename", FunctionId(types, "Rename"),
             R"(, "parameters": [ { "name": "text", "type": "string" } ])");
    out.Append(R"( ] },
{ "name": "CallTargetChild", "id": )");
    AppendStableId(out, TypeIdOf<CallTargetChild>());
    out.Append(R"(, "kind": "object", "base": "CallTarget" }
] })");
}

bool RegisterFixture(TypeRegistry& types) noexcept {
    return GeneratedType<CallMode>::Register(types) && GeneratedType<CallTarget>::Register(types) &&
           GeneratedType<CallTargetChild>::Register(types);
}

const CallTarget* Read(ObjectRegistry& registry, ObjectHandle handle) noexcept {
    auto borrow = registry.Resolve<CallTarget>(registry.OwnerAccess(), handle);
    if (!borrow) {
        return nullptr;
    }

    auto target = borrow.Value().Get();
    return target ? target.Value() : nullptr;
}

// 상태를 바꾸는 엔진 호출은 메서드에서만 된다(최상위 함수는 조회만) — Driver instance를 엔진
// 객체에 붙여 부른다.
constexpr StringView Program = R"(class Driver : CallTarget {
    fn Run(): int32 {
        Add(5);
        Note("abc");
        Choose(CallMode.Doubled);
        Amount = Amount + 1;
        Label = "hi";
        Remember(this);
        return Total() + CallTarget.Twice(21);
    }
}

fn Labelled(t: CallTarget): bool {
    return t.Label == "hi" && t.Same(t, t);
}

fn IsChild(t: CallTarget): bool {
    if (let child = t as? CallTargetChild) {
        return child.Same(child, child);
    }

    return false;
}

fn ModeName(): string {
    return "${CallMode.Doubled}";
}
)";

} // namespace

// 엔진 함수·필드를 ID로 묶어 부르고, `as?`·enum 이름·파괴 요청 대상 건너뛰기를 본다.
TEST(ScriptHost_BindsAndCallsEngineMembers) {
    SystemAllocator allocator;
    TypeRegistry types(allocator);
    REQUIRE(RegisterFixture(types));
    {
        ObjectRegistry registry(allocator, types, {0x5348, 1});
        const ObjectAccessContext access = registry.OwnerAccess();
        StringBuilder<SchemaBytes> schema(allocator);
        BuildSchema(schema, types, SchemaVariant::Good);
        REQUIRE(!schema.HasFailed());
        Compiled compiled(allocator);
        const sparks::BytecodeModule* module = compiled.Build(schema.View(), Program);
        CHECK(compiled.FirstDiagnostic() == StringView());
        REQUIRE(module);
        {
            ScriptRuntime runtime(allocator, registry, access);
            // 실패한 REQUIRE로 빠져나가도 runtime 소멸 전에 instance를 뗀다(종료 순서 — SR-D2).
            struct DetachAtExit {
                sparks::VmSession& session;

                ~DetachAtExit() {
                    session.DetachAll();
                }
            } detach{runtime.Session()};
            StringBuilder<256> reason(allocator);
            auto linked = runtime.AddModule(*module, reason);
            CHECK(reason.View() == StringView());
            REQUIRE(linked);
            auto target = registry.NewObject<CallTarget>(access, TypeIdOf<CallTarget>(), {}, {});
            auto child =
                registry.NewObject<CallTargetChild>(access, TypeIdOf<CallTargetChild>(), {}, {});
            auto doomed = registry.NewObject<CallTarget>(access, TypeIdOf<CallTarget>(), {}, {});
            REQUIRE(target);
            REQUIRE(child);
            REQUIRE(doomed);
            const auto call = [&](StringView name, ObjectHandle handle) noexcept {
                const uint64 refs[] = {runtime.Host().ToVm(handle).Value()};
                const uint32 function = FunctionNamed(*module, name);
                auto called = runtime.Session().CallFunction(
                    *linked.Value(), function, {},
                    handle.IsNull() ? Span<const uint64>() : Span<const uint64>(refs), {});
                return called && called.Value().outcome == sparks::VmOutcome::Returned;
            };
            // Driver instance를 붙이고 메서드를 부른다(this는 엔진 객체).
            const auto run = [&](ObjectHandle handle) noexcept {
                sparks::VmCallResult init;
                auto instance = runtime.Session().CreateInstance(
                    runtime.Host().ToVm(handle).Value(), *linked.Value(), 0, init);
                if (!instance || instance.Value() == sparks::NoBytecodeIndex) {
                    return false;
                }

                auto called =
                    runtime.Session().Call(instance.Value(), *linked.Value(),
                                           FunctionNamed(*module, "Driver.Run"), {}, {}, {});
                return called && called.Value().outcome == sparks::VmOutcome::Returned;
            };
            const auto scalar = [&]() noexcept {
                return runtime.Session().Execution().ReturnedSlots()[0];
            };

            // 인스턴스 함수(int32·string·enum·객체 인자), 필드 읽기·쓰기, const·static
            // 결과.
            REQUIRE(run(target.Value().Handle()));
            CHECK(static_cast<int32>(scalar()) == 1017 + 42);
            const CallTarget* read = Read(registry, target.Value().Handle());
            REQUIRE(read);
            CHECK(read->total == 1017);
            CHECK(read->label.View() == StringView("hi"));
            REQUIRE(call("Labelled", target.Value().Handle()));
            CHECK(scalar() == 1);

            // `as?`: 엔진 파생 클래스만 통과한다.
            REQUIRE(call("IsChild", child.Value().Handle()));
            CHECK(scalar() == 1);
            REQUIRE(call("IsChild", target.Value().Handle()));
            CHECK(scalar() == 0);

            // 엔진 enum의 case 이름(AppendEnumName).
            REQUIRE(call("ModeName", ObjectHandle{}));
            Span<sparks::VmBuffer* const> text = runtime.Session().Execution().ReturnedBuffers();
            REQUIRE(text.Size() == 1);
            CHECK(sparks::VmStringOf(text[0]) == StringView("Doubled"));
            runtime.Session().Execution().ReleaseReturned();

            // World 파괴 지연 대상(Registry로는 Alive): 비 const 호출과 쓰기는 건너뛰고
            // 읽기·const· static만 부른다(B12).
            struct Pending {
                ObjectHandle object;
            } pending{doomed.Value().Handle()};
            runtime.Host().SetPendingDestroyQuery(
                [](void* context, ObjectHandle object) noexcept {
                    return static_cast<Pending*>(context)->object == object;
                },
                &pending);
            REQUIRE(run(doomed.Value().Handle()));
            CHECK(static_cast<int32>(scalar()) == 42);
            const CallTarget* untouched = Read(registry, doomed.Value().Handle());
            REQUIRE(untouched);
            CHECK(untouched->total == 0);
            CHECK(untouched->label.IsEmpty());
            runtime.Host().SetPendingDestroyQuery(nullptr, nullptr);

            // Registry 파괴 요청 대상은 죽었다(null로 읽힌다 — FD8).
            REQUIRE(registry.RequestDestroy(access, doomed.Value().Handle()));
            CHECK(!runtime.Host().IsAlive(runtime.Host().ToVm(doomed.Value().Handle()).Value()));
        }

        REQUIRE(registry.Shutdown(access));
    }

    REQUIRE(types.Shutdown());
}

// 서술자 불일치·없는 ID·Result 반환 함수는 모듈 추가를 사유와 함께 거부하고 아무것도 묶지
// 않는다.
TEST(ScriptHost_RefusesMismatchedEngineBindings) {
    SystemAllocator allocator;
    TypeRegistry types(allocator);
    REQUIRE(RegisterFixture(types));
    {
        ObjectRegistry registry(allocator, types, {0x5348, 2});
        const ObjectAccessContext access = registry.OwnerAccess();
        struct Case {
            SchemaVariant variant;
            StringView program;
            StringView expected;
        };
        // 상태를 바꾸는 엔진 호출은 메서드에서만 된다.
        constexpr StringView Mutating =
            "class D : CallTarget {\n    fn F() {\n        Add(1);\n    }\n}\n";
        const Case cases[] = {
            {SchemaVariant::WrongParameter, Mutating,
             "differs from the engine signature 'x,i32>void'"},
            {SchemaVariant::WrongField, "fn F(t: CallTarget): int64 {\n    return t.Amount;\n}\n",
             "differs from the engine field '>i32'"},
            {SchemaVariant::UnknownFunction, Mutating, "no engine function with this stable ID"},
            {SchemaVariant::Good,
             "class D : CallTarget {\n    fn F() {\n        Rename(\"x\");\n    }\n}\n",
             "differs from the engine signature 'x,s>R<void>'"},
        };
        for (const Case& entry : cases) {
            StringBuilder<SchemaBytes> schema(allocator);
            BuildSchema(schema, types, entry.variant);
            Compiled compiled(allocator);
            const sparks::BytecodeModule* module = compiled.Build(schema.View(), entry.program);
            CHECK(compiled.FirstDiagnostic() == StringView());
            REQUIRE(module);
            ScriptRuntime runtime(allocator, registry, access);
            StringBuilder<256> reason(allocator);
            CHECK(!runtime.AddModule(*module, reason));
            CHECK(reason.View().Find(entry.expected, StringComparison::CaseSensitive) !=
                  StringView::NotFound);
            CHECK(runtime.Host().BindingCount() == 0);
        }

        // ID 없는 엔진 함수 요청은 이름으로 대신 찾지 않고 거부한다.
        ScriptHost host(allocator, registry, access);
        sparks::VmBindRequest request;
        request.kind = sparks::BytecodeRefKind::NativeFunction;
        request.name = "CallTarget.Add";
        request.descriptor = "x,i32>void";
        StringBuilder<256> reason(allocator);
        CHECK(host.Bind(request, reason).Error() == ErrorCode::InvalidArgument);
        CHECK(reason.View().Find("no stable ID", StringComparison::CaseSensitive) !=
              StringView::NotFound);

        REQUIRE(registry.Shutdown(access));
    }

    REQUIRE(types.Shutdown());
}

} // namespace script_host_binding_tests_file

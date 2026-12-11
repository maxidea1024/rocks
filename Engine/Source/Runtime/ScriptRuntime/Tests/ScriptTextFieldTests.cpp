#include <ReflectionTestFixtures/ScriptTextFixture.generated.h>
#include <ReflectionTestFixtures/ReflectionTestFixtures.module.generated.h>
#include <Core/Error.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/StringBuilder.h>
#include <Localization/Text.h>
#include <Localization/TextContext.h>
#include <Object/ModuleRegistration.h>
#include <Object/ObjectRegistry.h>
#include <Object/TypeRegistry.h>
#include <ScriptRuntime/ScriptRuntime.h>
#include <SparksVm/Vm.h>
#include <SparksVm/VmBuffer.h>
#include <TestSupport/Test.h>
#include "ScriptRuntimeTestSupport.h"

// ScriptRuntime EI5b3c 시험이다(Docs/Design/ScriptRuntime/19-EI5b.ko.md 23.10절 — b-D9 경계): 엔진
// `Text` 필드(CaptionTarget::caption)의 GETF·SETF 왕복(빈 Text는 null, null 쓰기는 빈 Text, `Loc`
// 결과 저장), native `Text` 인자·반환·`Result<Text>`(빈 값·실패), 서술자가 다른 필드 묶기의 거부
// 사유, 모든 Text 버퍼의 해제를 본다.
using namespace rocks;
using namespace rocks::test::script_runtime;
using reflection_fixture::CaptionTarget;
namespace script_text_field_tests_file {

namespace {

constexpr usize SchemaBytes = 2048;

constexpr StringView SchemaText =
    R"({ "format": 1, "package": "Rocks", "module": "Fixture", "types": [
{ "name": "Error", "id": "53524553000000000000000000000001", "kind": "enum", "cases": [ "NotFound", "InvalidArgument", "LoadFailed", "SpawnFailed", "NotAuthority", "AlreadyTraveling", "ModuleUnloading", "Unsupported", "Busy", "Failed" ] },
{ "name": "CaptionTarget", "id": @{CaptionTarget}, "kind": "object", "scriptExtensible": true, "fields": [
  { "name": "Caption", "id": @{CaptionTarget.caption}, "type": "Text", "access": "readWrite" } ], "functions": [
  { "name": "Show", "id": @{CaptionTarget:Show}, "parameters": [ { "name": "value", "type": "Text" } ] },
  { "name": "Shown", "id": @{CaptionTarget:Shown}, "returns": "Text", "pure": true },
  { "name": "Pick", "id": @{CaptionTarget:Pick}, "parameters": [ { "name": "which", "type": "int32" } ], "returns": "Result<Text>", "pure": true } ] }
] })";

// 엔진 필드가 Text인데 schema가 string이라 한다(묶기 거부 — 서술자 `>s` ≠ `>zb1`).
constexpr StringView WrongSchemaText =
    R"({ "format": 1, "package": "Rocks", "module": "Fixture", "types": [
{ "name": "CaptionTarget", "id": @{CaptionTarget}, "kind": "object", "scriptExtensible": true, "fields": [
  { "name": "Caption", "id": @{CaptionTarget.caption}, "type": "string", "access": "readWrite" } ] }
] })";

constexpr StringView Program = R"(class Captioned : CaptionTarget {
    fn Read(): Text {
        return Caption;
    }

    fn Write(t: Text) {
        Caption = t;
    }

    fn Greet(who: string) {
        Caption = Loc("ScriptTextField.Hello", "Hello {Name}", Name: who);
    }

    fn ShowIt(t: Text) {
        Show(t);
    }

    fn Last(): Text {
        return Shown();
    }

    fn Picked(which: int32): Text {
        let r = Pick(which);
        if (let t = r.Value) {
            return t;
        }

        if (r.Error != null) {
            return Loc("ScriptTextField.Failed", "failed");
        }

        return Loc("ScriptTextField.Empty", "empty");
    }
}
)";

constexpr StringView WrongProgram = R"(class Captioned : CaptionTarget {
    fn Read(): string {
        return Caption;
    }
}
)";

constexpr StringView Manifest = R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Main.Captioned", "id": "00000000000000000000000000000501", "aliases": [], "retired": false }
] })json";

constexpr TypeId CaptionedType{0, 0x501};

// text를 원문 언어로 푼다(빈·무효 Text는 "").
String SourceOf(Allocator& allocator, const Text& text) noexcept {
    String out(allocator);
    if (!text.IsValid() || text.IsEmpty()) {
        return out;
    }

    if (auto resolved = ResolveText(text, TextContextSnapshot::Source()); resolved) {
        static_cast<void>(out.TryAssign(resolved.Value().value.View()));
    } else {
        static_cast<void>(out.TryAssign("<unresolved>"));
    }

    return out;
}

} // namespace

// 엔진 Text 필드 왕복과 native Text 인자·반환·Result<Text>.
TEST(ScriptTextField_RoundTripsFieldsAndNativeCalls) {
    SystemAllocator allocator;
    TypeRegistry types(allocator);
    ModuleRegistration registration(types, allocator);
    REQUIRE(generated::ReflectionTestFixtures::RegisterModuleTypes(registration));
    {
        ObjectRegistry registry(allocator, types, {0x5446, 1});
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
        sparks::VmExecution& execution = runtime.Session().Execution();
        {
            auto object = registry.NewObject<CaptionTarget>(access, CaptionedType, {}, {});
            REQUIRE(object);
            const ObjectHandle handle = object.Value().Handle();
            const uint32 instance = runtime.Session().Find(runtime.Host().ToVm(handle).Value());
            REQUIRE(instance != sparks::NoBytecodeIndex);
            const auto target = [&]() noexcept -> CaptionTarget* {
                auto borrow = registry.Resolve<CaptionTarget>(access, handle);
                return borrow && borrow.Value().Get() ? borrow.Value().Get().Value() : nullptr;
            };
            const auto call = [&](StringView method, Span<const uint64> scalars,
                                  Span<sparks::VmBuffer* const> buffers) noexcept {
                auto called =
                    runtime.Session().Call(instance, *linked.Value(),
                                           FunctionNamed(*module, method), scalars, {}, buffers);
                return called && called.Value().outcome == sparks::VmOutcome::Returned;
            };
            // method의 반환 Text를 푼다(null은 "<none>", 실패는 "<fail>").
            const auto returned = [&](StringView method, Span<const uint64> scalars = {}) noexcept {
                String out(allocator);
                if (!call(method, scalars, {}) || execution.ReturnedBuffers().Size() != 1) {
                    static_cast<void>(out.TryAssign("<fail>"));
                    return out;
                }

                const Text* text = nullptr;
                if (!ScriptHost::TextOfBuffer(execution.ReturnedBuffers()[0], text)) {
                    static_cast<void>(out.TryAssign("<kind>"));
                } else if (text == nullptr) {
                    static_cast<void>(out.TryAssign("<none>"));
                } else {
                    out = SourceOf(allocator, *text);
                }

                execution.ReleaseReturned();
                return out;
            };
            // value를 Text 버퍼로 넘겨 method를 부른다(빈 value는 null).
            const auto pass = [&](StringView method, const Text& value) noexcept {
                auto buffer = runtime.Host().TextBufferOf(execution, value);
                if (!buffer) {
                    return false;
                }

                sparks::VmBuffer* const buffers[] = {buffer.Value()};
                const bool called = call(method, {}, buffers);
                execution.Release(buffer.Value());
                return called;
            };

            // GETF: 엔진 값 → Text 버퍼, 빈 Text → null.
            REQUIRE(target() != nullptr);
            target()->caption = Text::FromValue("Engine caption");
            CHECK(returned("Captioned.Read").View() == StringView("Engine caption"));
            target()->caption = Text();
            CHECK(returned("Captioned.Read").View() == StringView("<none>"));

            // SETF: Text 버퍼 → 엔진 값, null → 빈 Text, `Loc` 결과(Format)도 그대로 둔다.
            REQUIRE(pass("Captioned.Write", Text::FromValue("Script caption")));
            CHECK(SourceOf(allocator, target()->caption).View() == StringView("Script caption"));
            CHECK(returned("Captioned.Read").View() == StringView("Script caption"));
            REQUIRE(pass("Captioned.Write", Text()));
            CHECK(target()->caption.IsEmpty());
            CHECK(returned("Captioned.Read").View() == StringView("<none>"));
            auto who = execution.NewString("Kim");
            REQUIRE(who);
            sparks::VmBuffer* const greetArguments[] = {who.Value()};
            REQUIRE(call("Captioned.Greet", {}, greetArguments));
            execution.Release(who.Value());
            CHECK(SourceOf(allocator, target()->caption).View() == StringView("Hello Kim"));

            // native 인자·반환: 넘긴 Text가 엔진 함수에 가고, 빈 Text 인자·반환은 null이다.
            REQUIRE(pass("Captioned.ShowIt", Text::FromValue("Shown once")));
            CHECK(target()->shows == 1);
            CHECK(SourceOf(allocator, target()->shown).View() == StringView("Shown once"));
            CHECK(returned("Captioned.Last").View() == StringView("Shown once"));
            REQUIRE(pass("Captioned.ShowIt", Text()));
            CHECK(target()->shows == 2);
            CHECK(target()->shown.IsEmpty());
            CHECK(returned("Captioned.Last").View() == StringView("<none>"));

            // Result<Text>: 성공 값, 빈 성공 값(값 없음), 함수 실패.
            const uint64 zero[] = {0};
            const uint64 one[] = {1};
            const uint64 minus[] = {static_cast<uint64>(int64(-1))};
            CHECK(returned("Captioned.Picked", zero).View() == StringView("Hello Kim"));
            CHECK(returned("Captioned.Picked", one).View() == StringView("empty"));
            CHECK(returned("Captioned.Picked", minus).View() == StringView("failed"));
            CHECK(execution.LiveTexts() == 0);
        }

        REQUIRE(registry.Shutdown(access));
        REQUIRE(runtime.UnregisterClasses());
    }
}

// 엔진 Text 필드를 string으로 적은 schema는 서술자 대조에서 거부된다(사유에 엔진 서술자).
TEST(ScriptTextField_RefusesAStringDescriptor) {
    SystemAllocator allocator;
    TypeRegistry types(allocator);
    ModuleRegistration registration(types, allocator);
    REQUIRE(generated::ReflectionTestFixtures::RegisterModuleTypes(registration));
    {
        ObjectRegistry registry(allocator, types, {0x5446, 2});
        const ObjectAccessContext access = registry.OwnerAccess();
        StringBuilder<SchemaBytes> schema(allocator);
        REQUIRE(ExpandSchema(types, {}, WrongSchemaText, schema));
        Compiled compiled(allocator);
        const sparks::BytecodeModule* module =
            compiled.Build(schema.View(), WrongProgram, "Main.spark", Manifest);
        if (module == nullptr) {
            FailWith("compile", compiled.FirstDiagnostic());
        }

        REQUIRE(module);
        ScriptRuntime runtime(allocator, registry, access);
        StringBuilder<256> reason(allocator);
        auto linked = runtime.AddModule(*module, reason);
        CHECK(!linked);
        CHECK(reason.View().Contains("differs from the engine field '>zb1'"));
    }
}

} // namespace script_text_field_tests_file

#include <ReflectionTestFixtures/ScriptTextFixture.generated.h>
#include <ReflectionTestFixtures/ReflectionTestFixtures.module.generated.h>
#include <Base/InitializerList.h>
#include <Base/NumericLimits.h>
#include <Core/Error.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/StringBuilder.h>
#include <Platform/Fatal.h>
#include <Localization/Text.h>
#include <Localization/TextContext.h>
#include <Object/ModuleRegistration.h>
#include <Object/ObjectRegistry.h>
#include <Object/PathKey.h>
#include <Object/PropertyPath.h>
#include <Object/TypeRegistry.h>
#include <ScriptRuntime/ScriptRuntime.h>
#include <SparksVm/Vm.h>
#include <SparksVm/VmBuffer.h>
#include <TestSupport/Test.h>
#include "ScriptRuntimeTestSupport.h"

// ScriptRuntime EI5b3c 시험이다(Docs/Design/ScriptRuntime/19-EI5b.ko.md 23.10절 — b-D9 경계): 엔진
// `Text` 필드(CaptionTarget::caption)의 GETF·SETF 왕복(빈 Text는 null, null 쓰기는 빈 Text, `Loc`
// 결과 저장), native `Text` 인자·반환·`Result<Text>`(빈 값·실패), 서술자가 다른 필드 묶기의 거부
// 사유, 모든 Text 버퍼의 해제를 본다. EI5b4a(23.11절)는 Sparks 클래스 `Text`·`Text?` 필드가 엔진
// Text 필드로 등록되어 캡처 초기값·VM 쓰기 → 엔진 읽기·엔진 쓰기 → VM 읽기가 오가는지 본다. EI5b4b
// (23.12절)는 Sparks struct의 `Text`·`Text?` 멤버(엔진 Text 상자 멤버)를 같은 길로 본다. EI5b4c1
// (23.13절)은 `Array<Text>` 클래스 필드·struct 멤버(빈 Text 원소는 null)와 `Map<K, Text>`의 거부
// 사유를 본다.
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

// EI5b4a: Sparks 클래스의 `Text`·`Text?` 필드다(`@save`는 S1001 — 저장 없음).
constexpr StringView FieldProgram = R"(class Labeled : CaptionTarget {
    var Title: Text = Loc("ScriptTextField.Title", "Title");
    var Note: Text? = null;

    fn SetNote(who: string) {
        Note = Loc("ScriptTextField.Note", "Note for {Who}", Who: who);
    }

    fn TitleOf(): Text {
        return Title;
    }

    fn NoteOf(): Text? {
        return Note;
    }
}
)";

constexpr StringView FieldManifest = R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Main.Labeled", "id": "00000000000000000000000000000502", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Labeled.Title", "id": "00000000000000000000000000000511", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Labeled.Note", "id": "00000000000000000000000000000512", "aliases": [], "retired": false }
] })json";

constexpr TypeId LabeledType{0, 0x502};
constexpr Guid TitleId{0, 0x511};
constexpr Guid NoteId{0, 0x512};

// EI5b4b: `Text`·`Text?` 멤버를 가진 Sparks struct 필드다.
constexpr StringView StructProgram = R"(struct Badge {
    var Label: Text = Loc("ScriptTextField.Badge", "Badge");
    var Hint: Text? = null;
    var Amount = 0;
}

class Pinned : CaptionTarget {
    var Pack = Badge();

    fn Relabel(who: string) {
        Pack = Badge(Label: Loc("ScriptTextField.Owner", "Owner {Who}", Who: who), Amount: 2);
    }

    fn LabelOf(): Text {
        return Pack.Label;
    }

    fn HintOf(): Text? {
        return Pack.Hint;
    }
}
)";

constexpr StringView StructManifest = R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Main.Pinned", "id": "00000000000000000000000000000503", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Main.Badge", "id": "00000000000000000000000000000504", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Pinned.Pack", "id": "00000000000000000000000000000521", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Badge.Label", "id": "00000000000000000000000000000531", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Badge.Hint", "id": "00000000000000000000000000000532", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Badge.Amount", "id": "00000000000000000000000000000533", "aliases": [], "retired": false }
] })json";

constexpr TypeId PinnedType{0, 0x503};
constexpr TypeId BadgeType{0, 0x504};
constexpr Guid PackId{0, 0x521};
constexpr Guid LabelId{0, 0x531};
constexpr Guid HintId{0, 0x532};

// EI5b4c1: `Array<Text>` 클래스 필드와 struct 멤버다.
constexpr StringView ArrayProgram = R"(struct Shelf {
    var Names: Array<Text> = [];
}

class Listed : CaptionTarget {
    var Lines: Array<Text> = [Loc("ScriptTextField.First", "First")];
    var Blank: Text;
    var Box = Shelf();

    fn Fill(who: string) {
        Lines = [Loc("ScriptTextField.Hello", "Hello {Name}", Name: who), Blank];
        Box = Shelf(Names: [Loc("ScriptTextField.Shelf", "Shelf")]);
    }

    fn LineAt(i: int): Text? {
        return Lines[i];
    }

    fn LineCount(): int {
        return Lines.Count;
    }
}
)";

constexpr StringView ArrayManifest = R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Main.Listed", "id": "00000000000000000000000000000505", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Main.Shelf", "id": "00000000000000000000000000000506", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Listed.Lines", "id": "00000000000000000000000000000541", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Listed.Blank", "id": "00000000000000000000000000000542", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Listed.Box", "id": "00000000000000000000000000000543", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Shelf.Names", "id": "00000000000000000000000000000551", "aliases": [], "retired": false }
] })json";

constexpr TypeId ListedType{0, 0x505};
constexpr Guid LinesId{0, 0x541};
constexpr Guid BoxId{0, 0x543};
constexpr Guid NamesId{0, 0x551};

// EI5b4c2: `Map<int32, Text>` 클래스 필드와 struct 멤버다(형식 지움 Map의 Text 값 칸).
constexpr StringView MapProgram = R"(struct Shelf {
    var Names: Map<int32, Text> = [];
}

class Listed : CaptionTarget {
    var Captions: Map<int32, Text> = [1: Loc("ScriptTextField.One", "One")];
    var Blank: Text;
    var Box = Shelf();

    fn Fill(who: string) {
        Captions = [1: Loc("ScriptTextField.Hello", "Hello {Name}", Name: who), 2: Blank];
        Box = Shelf(Names: [7: Loc("ScriptTextField.Shelf", "Shelf")]);
    }

    fn CaptionAt(key: int32): Text? {
        return Captions[key];
    }

    fn ShelfAt(key: int32): Text? {
        return Box.Names[key];
    }

    fn CaptionCount(): int {
        return Captions.Count;
    }
}
)";

constexpr StringView MapManifest = R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Main.Listed", "id": "00000000000000000000000000000505", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Main.Shelf", "id": "00000000000000000000000000000506", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Listed.Captions", "id": "00000000000000000000000000000544", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Listed.Blank", "id": "00000000000000000000000000000542", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Listed.Box", "id": "00000000000000000000000000000543", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Shelf.Names", "id": "00000000000000000000000000000551", "aliases": [], "retired": false }
] })json";

constexpr Guid CaptionsId{0, 0x544};

// outer(0이면 없음)·field[key](int32 키) 경로다(binary 키 — wire는 경로가 산다).
struct KeyedPath {
    explicit KeyedPath(Allocator& allocator) noexcept : wire(allocator) {
    }

    PropertyPath Make(Guid outer, Guid field, int32 key) noexcept {
        PathKeyValue value;
        value.kind = ValueKind::Int32;
        value.signedInteger = key;
        wire.Clear();
        if (!AppendPathKey(value, wire)) {
            platform::Fatal("test path key encoding failed");
        }

        usize count = 0;
        if (outer != Guid{}) {
            steps[count++] = PathStep{outer};
        }

        steps[count++] = PathStep{field, 0, PathSelector::Key};
        keys[0] = PathKey{value.kind, wire.View()};
        return PropertyPath{Span<const PathStep>(steps, count), Span<const PathKey>(keys, 1)};
    }

    Array<uint8> wire;
    PathStep steps[2] = {};
    PathKey keys[1] = {};
};

struct DetachAtExit {
    sparks::VmSession& session;

    ~DetachAtExit() {
        session.DetachAll();
    }
};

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

// Sparks 클래스 `Text`·`Text?` 필드는 엔진 Text 필드다: 캡처 초기값(`Loc`·null), VM 쓰기 → 엔진
// 읽기, 엔진 쓰기(값·빈 Text) → VM 읽기.
TEST(ScriptTextField_SparksClassFieldsAreEngineTexts) {
    SystemAllocator allocator;
    TypeRegistry types(allocator);
    ModuleRegistration registration(types, allocator);
    REQUIRE(generated::ReflectionTestFixtures::RegisterModuleTypes(registration));
    {
        ObjectRegistry registry(allocator, types, {0x5446, 3});
        const ObjectAccessContext access = registry.OwnerAccess();
        StringBuilder<SchemaBytes> schema(allocator);
        REQUIRE(ExpandSchema(types, {}, SchemaText, schema));
        Compiled compiled(allocator);
        const sparks::BytecodeModule* module =
            compiled.Build(schema.View(), FieldProgram, "Main.spark", FieldManifest);
        if (module == nullptr) {
            FailWith("compile", compiled.FirstDiagnostic());
        }

        REQUIRE(module);
        ScriptRuntime runtime(allocator, registry, access);
        DetachAtExit detach{runtime.Session()};
        StringBuilder<256> reason(allocator);
        auto linked = runtime.AddModule(*module, reason);
        if (!linked) {
            FailWith("link", reason.View());
        }

        REQUIRE(linked);
        if (!runtime.RegisterClasses(*linked.Value(), reason)) {
            FailWith("register", reason.View());
        }

        {
            auto lease = types.Acquire(LabeledType);
            REQUIRE(lease);
            const usize title = lease.Value().FieldIndex(TitleId);
            const usize note = lease.Value().FieldIndex(NoteId);
            REQUIRE(title != TypeLease::NoField && note != TypeLease::NoField);
            const Span<const FieldSchema> fields = lease.Value().Schema().fields;
            CHECK(fields[title].value.kind == ValueKind::Text);
            CHECK(fields[note].value.kind == ValueKind::Text);
        }

        sparks::VmExecution& execution = runtime.Session().Execution();
        {
            auto made = registry.NewObject<CaptionTarget>(access, LabeledType, {}, {});
            REQUIRE(made);
            const ObjectHandle handle = made.Value().Handle();
            const uint32 instance = runtime.Session().Find(runtime.Host().ToVm(handle).Value());
            REQUIRE(instance != sparks::NoBytecodeIndex);
            const auto call = [&](StringView method,
                                  Span<sparks::VmBuffer* const> buffers = {}) noexcept {
                auto called = runtime.Session().Call(
                    instance, *linked.Value(), FunctionNamed(*module, method), {}, {}, buffers);
                return called && called.Value().outcome == sparks::VmOutcome::Returned;
            };
            const auto returned = [&](StringView method) noexcept {
                String out(allocator);
                const Text* text = nullptr;
                if (!call(method) || execution.ReturnedBuffers().Size() != 1 ||
                    !ScriptHost::TextOfBuffer(execution.ReturnedBuffers()[0], text)) {
                    static_cast<void>(out.TryAssign("<fail>"));
                } else if (text == nullptr) {
                    static_cast<void>(out.TryAssign("<none>"));
                } else {
                    out = SourceOf(allocator, *text);
                }

                execution.ReleaseReturned();
                return out;
            };
            const auto read = [&](Guid field) noexcept {
                FieldValue value(allocator);
                const PathStep step{field};
                if (!PathRead(registry, access, handle,
                              PropertyPath{Span<const PathStep>(&step, 1)}, value) ||
                    value.kind != ValueKind::Text) {
                    String failed(allocator);
                    static_cast<void>(failed.TryAssign("<fail>"));
                    return failed;
                }

                return SourceOf(allocator, value.text);
            };
            const auto write = [&](Guid field, Text text) noexcept {
                FieldValue value(allocator);
                value.kind = ValueKind::Text;
                value.text = Move(text);
                const PathStep step{field};
                return PathWrite(registry, access, handle,
                                 PropertyPath{Span<const PathStep>(&step, 1)}, value)
                    .IsOk();
            };

            // 캡처 초기값: Title은 `Loc` 결과, Note는 null(빈 Text)이다.
            CHECK(read(TitleId).View() == StringView("Title"));
            CHECK(read(NoteId).View() == StringView(""));

            // VM 쓰기 → 엔진 읽기.
            auto who = execution.NewString("Kim");
            REQUIRE(who);
            sparks::VmBuffer* const arguments[] = {who.Value()};
            REQUIRE(call("Labeled.SetNote", arguments));
            execution.Release(who.Value());
            CHECK(read(NoteId).View() == StringView("Note for Kim"));

            // 엔진 쓰기 → VM 읽기(빈 Text는 null).
            REQUIRE(write(TitleId, Text::FromValue("Engine title")));
            CHECK(returned("Labeled.TitleOf").View() == StringView("Engine title"));
            REQUIRE(write(NoteId, Text()));
            CHECK(returned("Labeled.NoteOf").View() == StringView("<none>"));
            REQUIRE(write(TitleId, Text::FromValue("")));
            CHECK(returned("Labeled.TitleOf").View() == StringView("<none>"));
        }

        REQUIRE(registry.Shutdown(access));
        runtime.Session().DetachAll();
        REQUIRE(runtime.UnregisterClasses());
    }
}

// Sparks struct의 `Text`·`Text?` 멤버는 엔진 Text 상자 멤버다: 등록 형식, 캡처 초기값, VM struct
// 쓰기 → 엔진 멤버 읽기, 엔진 멤버 쓰기(값·빈 Text) → VM 읽기.
TEST(ScriptTextField_SparksStructMembersAreEngineTexts) {
    SystemAllocator allocator;
    TypeRegistry types(allocator);
    ModuleRegistration registration(types, allocator);
    REQUIRE(generated::ReflectionTestFixtures::RegisterModuleTypes(registration));
    {
        ObjectRegistry registry(allocator, types, {0x5446, 4});
        const ObjectAccessContext access = registry.OwnerAccess();
        StringBuilder<SchemaBytes> schema(allocator);
        REQUIRE(ExpandSchema(types, {}, SchemaText, schema));
        Compiled compiled(allocator);
        const sparks::BytecodeModule* module =
            compiled.Build(schema.View(), StructProgram, "Main.spark", StructManifest);
        if (module == nullptr) {
            FailWith("compile", compiled.FirstDiagnostic());
        }

        REQUIRE(module);
        ScriptRuntime runtime(allocator, registry, access);
        DetachAtExit detach{runtime.Session()};
        StringBuilder<256> reason(allocator);
        auto linked = runtime.AddModule(*module, reason);
        if (!linked) {
            FailWith("link", reason.View());
        }

        REQUIRE(linked);
        if (!runtime.RegisterClasses(*linked.Value(), reason)) {
            FailWith("register", reason.View());
        }

        {
            auto lease = types.AcquireValueType(BadgeType, TypeKind::Struct);
            REQUIRE(lease);
            usize texts = 0;
            for (const FieldSchema& field : lease.Value().Schema().fields) {
                texts += field.value.kind == ValueKind::Text ? 1 : 0;
            }

            CHECK(texts == 2);
        }

        sparks::VmExecution& execution = runtime.Session().Execution();
        {
            auto made = registry.NewObject<CaptionTarget>(access, PinnedType, {}, {});
            REQUIRE(made);
            const ObjectHandle handle = made.Value().Handle();
            const uint32 instance = runtime.Session().Find(runtime.Host().ToVm(handle).Value());
            REQUIRE(instance != sparks::NoBytecodeIndex);
            const auto call = [&](StringView method,
                                  Span<sparks::VmBuffer* const> buffers = {}) noexcept {
                auto called = runtime.Session().Call(
                    instance, *linked.Value(), FunctionNamed(*module, method), {}, {}, buffers);
                return called && called.Value().outcome == sparks::VmOutcome::Returned;
            };
            const auto returned = [&](StringView method) noexcept {
                String out(allocator);
                const Text* text = nullptr;
                if (!call(method) || execution.ReturnedBuffers().Size() != 1 ||
                    !ScriptHost::TextOfBuffer(execution.ReturnedBuffers()[0], text)) {
                    static_cast<void>(out.TryAssign("<fail>"));
                } else if (text == nullptr) {
                    static_cast<void>(out.TryAssign("<none>"));
                } else {
                    out = SourceOf(allocator, *text);
                }

                execution.ReleaseReturned();
                return out;
            };
            const auto read = [&](Guid member) noexcept {
                FieldValue value(allocator);
                const PathStep steps[] = {{PackId}, {member}};
                if (!PathRead(registry, access, handle,
                              PropertyPath{Span<const PathStep>(steps, 2)}, value) ||
                    value.kind != ValueKind::Text) {
                    String failed(allocator);
                    static_cast<void>(failed.TryAssign("<fail>"));
                    return failed;
                }

                return SourceOf(allocator, value.text);
            };
            const auto write = [&](Guid member, Text text) noexcept {
                FieldValue value(allocator);
                value.kind = ValueKind::Text;
                value.text = Move(text);
                const PathStep steps[] = {{PackId}, {member}};
                return PathWrite(registry, access, handle,
                                 PropertyPath{Span<const PathStep>(steps, 2)}, value)
                    .IsOk();
            };

            // 캡처 초기값: Label은 `Loc` 결과, Hint는 null이다.
            CHECK(read(LabelId).View() == StringView("Badge"));
            CHECK(read(HintId).View() == StringView(""));

            // VM struct 쓰기 → 엔진 멤버 읽기.
            auto who = execution.NewString("Kim");
            REQUIRE(who);
            sparks::VmBuffer* const arguments[] = {who.Value()};
            REQUIRE(call("Pinned.Relabel", arguments));
            execution.Release(who.Value());
            CHECK(read(LabelId).View() == StringView("Owner Kim"));

            // 엔진 멤버 쓰기 → VM 읽기(빈 Text는 null).
            REQUIRE(write(HintId, Text::FromValue("Engine hint")));
            CHECK(returned("Pinned.HintOf").View() == StringView("Engine hint"));
            CHECK(returned("Pinned.LabelOf").View() == StringView("Owner Kim"));
            REQUIRE(write(LabelId, Text()));
            CHECK(returned("Pinned.LabelOf").View() == StringView("<none>"));
        }

        REQUIRE(registry.Shutdown(access));
        runtime.Session().DetachAll();
        REQUIRE(runtime.UnregisterClasses());
    }
}

// `Array<Text>`·`Map<int32, Text>` 클래스 필드·struct 멤버는 엔진 Array<Text>·형식 지움 Map의
// Text 값이다: 캡처 초기값, VM 쓰기 → 엔진 원소·값 읽기(빈 Text), 엔진 쓰기(교체·없는 키 넣기·빈
// Text) → VM 읽기.
TEST(ScriptTextField_TextArraysAndMaps) {
    SystemAllocator allocator;
    TypeRegistry types(allocator);
    ModuleRegistration registration(types, allocator);
    REQUIRE(generated::ReflectionTestFixtures::RegisterModuleTypes(registration));
    StringBuilder<SchemaBytes> schema(allocator);
    REQUIRE(ExpandSchema(types, {}, SchemaText, schema));
    {
        ObjectRegistry registry(allocator, types, {0x5446, 5});
        const ObjectAccessContext access = registry.OwnerAccess();
        Compiled compiled(allocator);
        const sparks::BytecodeModule* module =
            compiled.Build(schema.View(), ArrayProgram, "Main.spark", ArrayManifest);
        if (module == nullptr) {
            FailWith("compile", compiled.FirstDiagnostic());
        }

        REQUIRE(module);
        ScriptRuntime runtime(allocator, registry, access);
        DetachAtExit detach{runtime.Session()};
        StringBuilder<256> reason(allocator);
        auto linked = runtime.AddModule(*module, reason);
        if (!linked) {
            FailWith("link", reason.View());
        }

        REQUIRE(linked);
        if (!runtime.RegisterClasses(*linked.Value(), reason)) {
            FailWith("register", reason.View());
        }

        sparks::VmExecution& execution = runtime.Session().Execution();
        {
            auto made = registry.NewObject<CaptionTarget>(access, ListedType, {}, {});
            REQUIRE(made);
            const ObjectHandle handle = made.Value().Handle();
            const uint32 instance = runtime.Session().Find(runtime.Host().ToVm(handle).Value());
            REQUIRE(instance != sparks::NoBytecodeIndex);
            const auto call = [&](StringView method, Span<const uint64> scalars = {},
                                  Span<sparks::VmBuffer* const> buffers = {}) noexcept {
                auto called =
                    runtime.Session().Call(instance, *linked.Value(),
                                           FunctionNamed(*module, method), scalars, {}, buffers);
                return called && called.Value().outcome == sparks::VmOutcome::Returned;
            };
            const auto lineAt = [&](uint64 index) noexcept {
                String out(allocator);
                const uint64 scalars[] = {index};
                const Text* text = nullptr;
                if (!call("Listed.LineAt", scalars) || execution.ReturnedBuffers().Size() != 1 ||
                    !ScriptHost::TextOfBuffer(execution.ReturnedBuffers()[0], text)) {
                    static_cast<void>(out.TryAssign("<fail>"));
                } else if (text == nullptr) {
                    static_cast<void>(out.TryAssign("<none>"));
                } else {
                    out = SourceOf(allocator, *text);
                }

                execution.ReleaseReturned();
                return out;
            };
            // outer(0이면 없음)·field의 index 원소를 푼다.
            const auto element = [&](Guid outer, Guid field, uint32 index) noexcept {
                FieldValue value(allocator);
                PathStep steps[2] = {};
                usize count = 0;
                if (outer != Guid{}) {
                    steps[count++] = PathStep{outer};
                }

                steps[count++] = PathStep{field, index, PathSelector::Index};
                if (!PathRead(registry, access, handle,
                              PropertyPath{Span<const PathStep>(steps, count)}, value) ||
                    value.kind != ValueKind::Text) {
                    String failed(allocator);
                    static_cast<void>(failed.TryAssign("<fail>"));
                    return failed;
                }

                return SourceOf(allocator, value.text);
            };
            const auto count = [&](Guid outer, Guid field) noexcept -> usize {
                PathStep steps[2] = {};
                usize used = 0;
                if (outer != Guid{}) {
                    steps[used++] = PathStep{outer};
                }

                steps[used++] = PathStep{field};
                auto counted = PathCount(registry, access, handle,
                                         PropertyPath{Span<const PathStep>(steps, used)});
                return counted ? counted.Value() : NumericLimits<usize>::Max();
            };

            // 캡처 초기값.
            CHECK(count(Guid{}, LinesId) == 1);
            CHECK(element(Guid{}, LinesId, 0).View() == StringView("First"));
            CHECK(count(BoxId, NamesId) == 0);

            // VM 쓰기 → 엔진 원소 읽기(빈 Text 원소).
            auto who = execution.NewString("Kim");
            REQUIRE(who);
            sparks::VmBuffer* const arguments[] = {who.Value()};
            REQUIRE(call("Listed.Fill", {}, arguments));
            execution.Release(who.Value());
            REQUIRE(count(Guid{}, LinesId) == 2);
            CHECK(element(Guid{}, LinesId, 0).View() == StringView("Hello Kim"));
            CHECK(element(Guid{}, LinesId, 1).View() == StringView(""));
            REQUIRE(count(BoxId, NamesId) == 1);
            CHECK(element(BoxId, NamesId, 0).View() == StringView("Shelf"));

            // 엔진 원소 쓰기 → VM 읽기.
            FieldValue value(allocator);
            value.kind = ValueKind::Text;
            value.text = Text::FromValue("Engine line");
            const PathStep second[] = {{LinesId, 1, PathSelector::Index}};
            REQUIRE(PathWrite(registry, access, handle,
                              PropertyPath{Span<const PathStep>(second, 1)}, value));
            CHECK(lineAt(1).View() == StringView("Engine line"));
            CHECK(lineAt(0).View() == StringView("Hello Kim"));
            value.text = Text();
            REQUIRE(PathWrite(registry, access, handle,
                              PropertyPath{Span<const PathStep>(second, 1)}, value));
            CHECK(lineAt(1).View() == StringView("<none>"));
        }

        REQUIRE(registry.Shutdown(access));
        runtime.Session().DetachAll();
        REQUIRE(runtime.UnregisterClasses());
    }

    // Map<int32, Text>: 클래스 필드와 struct 멤버.
    {
        ObjectRegistry registry(allocator, types, {0x5446, 6});
        const ObjectAccessContext access = registry.OwnerAccess();
        Compiled compiled(allocator);
        const sparks::BytecodeModule* module =
            compiled.Build(schema.View(), MapProgram, "Main.spark", MapManifest);
        if (module == nullptr) {
            FailWith("compile", compiled.FirstDiagnostic());
        }

        REQUIRE(module);
        ScriptRuntime runtime(allocator, registry, access);
        DetachAtExit detach{runtime.Session()};
        StringBuilder<256> reason(allocator);
        auto linked = runtime.AddModule(*module, reason);
        if (!linked) {
            FailWith("link", reason.View());
        }

        REQUIRE(linked);
        if (!runtime.RegisterClasses(*linked.Value(), reason)) {
            FailWith("register", reason.View());
        }

        sparks::VmExecution& execution = runtime.Session().Execution();
        {
            auto made = registry.NewObject<CaptionTarget>(access, ListedType, {}, {});
            REQUIRE(made);
            const ObjectHandle handle = made.Value().Handle();
            const uint32 instance = runtime.Session().Find(runtime.Host().ToVm(handle).Value());
            REQUIRE(instance != sparks::NoBytecodeIndex);
            KeyedPath path(allocator);
            const auto call = [&](StringView method, Span<const uint64> scalars = {},
                                  Span<sparks::VmBuffer* const> buffers = {}) noexcept {
                auto called =
                    runtime.Session().Call(instance, *linked.Value(),
                                           FunctionNamed(*module, method), scalars, {}, buffers);
                return called && called.Value().outcome == sparks::VmOutcome::Returned;
            };
            // method(key)가 돌려준 Text를 푼다.
            const auto returned = [&](StringView method, int32 key) noexcept {
                String out(allocator);
                const uint64 scalars[] = {static_cast<uint64>(key)};
                const Text* text = nullptr;
                if (!call(method, scalars) || execution.ReturnedBuffers().Size() != 1 ||
                    !ScriptHost::TextOfBuffer(execution.ReturnedBuffers()[0], text)) {
                    static_cast<void>(out.TryAssign("<fail>"));
                } else if (text == nullptr) {
                    static_cast<void>(out.TryAssign("<none>"));
                } else {
                    out = SourceOf(allocator, *text);
                }

                execution.ReleaseReturned();
                return out;
            };
            const auto value = [&](Guid outer, Guid field, int32 key) noexcept {
                FieldValue read(allocator);
                if (!PathRead(registry, access, handle, path.Make(outer, field, key), read) ||
                    read.kind != ValueKind::Text) {
                    String failed(allocator);
                    static_cast<void>(failed.TryAssign("<fail>"));
                    return failed;
                }

                return SourceOf(allocator, read.text);
            };
            const auto write = [&](Guid outer, Guid field, int32 key, Text text) noexcept {
                FieldValue written(allocator);
                written.kind = ValueKind::Text;
                written.text = Move(text);
                return PathWrite(registry, access, handle, path.Make(outer, field, key), written)
                    .IsOk();
            };
            const auto count = [&](Guid outer, Guid field) noexcept -> usize {
                PathStep steps[2] = {};
                usize used = 0;
                if (outer != Guid{}) {
                    steps[used++] = PathStep{outer};
                }

                steps[used++] = PathStep{field};
                auto counted = PathCount(registry, access, handle,
                                         PropertyPath{Span<const PathStep>(steps, used)});
                return counted ? counted.Value() : NumericLimits<usize>::Max();
            };

            // 캡처 초기값(`Loc` 값 하나, 빈 멤버 Map).
            CHECK(count(Guid{}, CaptionsId) == 1);
            CHECK(value(Guid{}, CaptionsId, 1).View() == StringView("One"));
            CHECK(count(BoxId, NamesId) == 0);

            // VM 쓰기 → 엔진 값 읽기(빈 Text 값 — 0 값 필드를 넣은 항목).
            auto who = execution.NewString("Kim");
            REQUIRE(who);
            sparks::VmBuffer* const arguments[] = {who.Value()};
            REQUIRE(call("Listed.Fill", {}, arguments));
            execution.Release(who.Value());
            REQUIRE(count(Guid{}, CaptionsId) == 2);
            CHECK(value(Guid{}, CaptionsId, 1).View() == StringView("Hello Kim"));
            CHECK(value(Guid{}, CaptionsId, 2).View() == StringView(""));
            REQUIRE(count(BoxId, NamesId) == 1);
            CHECK(value(BoxId, NamesId, 7).View() == StringView("Shelf"));

            // 엔진 쓰기 → VM 읽기: 있는 키 교체, 없는 키 넣기, 빈 Text(null), struct 멤버 값.
            REQUIRE(write(Guid{}, CaptionsId, 2, Text::FromValue("Engine caption")));
            CHECK(returned("Listed.CaptionAt", 2).View() == StringView("Engine caption"));
            CHECK(returned("Listed.CaptionAt", 1).View() == StringView("Hello Kim"));
            REQUIRE(write(Guid{}, CaptionsId, 5, Text::FromValue("Fresh")));
            REQUIRE(call("Listed.CaptionCount"));
            REQUIRE(execution.ReturnedSlots().Size() == 1);
            CHECK(execution.ReturnedSlots()[0] == 3);
            execution.ReleaseReturned();
            CHECK(returned("Listed.CaptionAt", 5).View() == StringView("Fresh"));
            REQUIRE(write(Guid{}, CaptionsId, 2, Text()));
            CHECK(returned("Listed.CaptionAt", 2).View() == StringView("<none>"));
            REQUIRE(write(BoxId, NamesId, 7, Text::FromValue("Engine shelf")));
            CHECK(returned("Listed.ShelfAt", 7).View() == StringView("Engine shelf"));
        }

        REQUIRE(registry.Shutdown(access));
        runtime.Session().DetachAll();
        REQUIRE(runtime.UnregisterClasses());
    }
}

} // namespace script_text_field_tests_file

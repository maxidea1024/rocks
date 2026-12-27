#include <ReflectionTestFixtures/InterfaceFixture.generated.h>
#include <ReflectionTestFixtures/ReflectionTestFixtures.module.generated.h>
#include <ReflectionTestFixtures/ScriptOverrideFixture.generated.h>
#include <Core/Error.h>
#include <Core/Memory/SystemAllocator.h>
#include <Object/FunctionCall.h>
#include <Object/Interface.h>
#include <Object/ModuleRegistration.h>
#include <Object/ObjectRegistry.h>
#include <Object/ScriptProxy.h>
#include <ScriptRuntime/ScriptHost.h>
#include <ScriptRuntime/ScriptRuntime.h>
#include <SparksVm/Vm.h>
#include <SparksVm/VmSession.h>
#include <TestSupport/Test.h>
#include "ScriptRuntimeTestSupport.h"

// ScriptRuntime EI10e(Docs/Design/ScriptRuntime/45-EI10e.ko.md 33.11 — IF3)의 시험이다. Sparks
// 클래스가 엔진 interface를 base 목록에 쓰고 Sparks 메서드로 구현하면 C++의 interface 호출
// (FunctionCall — 생성 interface thunk)이 Sparks 구현에 닿고(void·값·`Result<T>`), 타입 구현 표에
// ScriptImplemented 항목이 생겨 Implements·`as?`가 참이며 ObjectCast는 null이다. 조상 interface만
// C++ 구현인 경우, Sparks 기반에서 물려받은 구현(같은 모듈·다른 모듈, 파생의 재정의), 33.4절 순수
// 가상 열, IR-D14(C++ 구현을 Sparks가 재정의), 링크 대조 거부, reload(interface 추가·삭제·본문
// relink — 물려받은 항목 포함, instance가 있는 배치 변경)를 본다.
using namespace rocks;
using namespace rocks::test::script_runtime;
using reflection_fixture::IFixtureMarked;
using reflection_fixture::IFixtureRanked;
using reflection_fixture::IFixtureScored;
using reflection_fixture::IFixtureSignaled;
using reflection_fixture::IScriptOverrideQuiet;
using reflection_fixture::ScriptOverrideMute;
using reflection_fixture::ScriptOverrideQuiet;
using reflection_fixture::ScriptScoreHolder;
namespace script_interface_tests_file {

namespace {

constexpr usize SchemaBytes = 8192;

// Mute는 interface 함수와 이름이 겹치지 않는 엔진 기반이다(C++로 IScriptOverrideQuiet를 구현한다 —
// 바인딩에는 싣지 않는다). Holder는 Scored를 C++로 구현한다.
constexpr StringView SchemaText =
    R"({ "format": 1, "package": "Rocks", "module": "Fixture", "types": [
{ "name": "Error", "id": "53524553000000000000000000000001", "kind": "enum", "cases": [ "NotFound", "InvalidArgument", "LoadFailed", "SpawnFailed", "NotAuthority", "AlreadyTraveling", "ModuleUnloading", "Unsupported", "Busy", "Failed" ] },
{ "name": "Scored", "id": @{IFixtureScored}, "kind": "interface", "functions": [
  { "name": "Score", "id": @{IFixtureScored:Score}, "parameters": [ { "name": "bonus", "type": "int32" } ], "returns": "int32" },
  { "name": "Peek", "id": @{IFixtureScored:Peek}, "returns": "int32" },
  { "name": "Spend", "id": @{IFixtureScored:Spend}, "parameters": [ { "name": "amount", "type": "int32" } ], "returns": "Result<int32>" } ] },
{ "name": "Ranked", "id": @{IFixtureRanked}, "kind": "interface", "base": "Scored", "functions": [
  { "name": "Rank", "id": @{IFixtureRanked:Rank}, "returns": "int32" } ] },
{ "name": "Signaled", "id": @{IFixtureSignaled}, "kind": "interface", "functions": [
  { "name": "Signal", "id": @{IFixtureSignaled:Signal}, "parameters": [ { "name": "value", "type": "int32" } ] } ] },
{ "name": "Marked", "id": @{IFixtureMarked}, "kind": "interface" },
{ "name": "Mute", "id": @{ScriptOverrideMute}, "kind": "object", "scriptExtensible": true },
{ "name": "Holder", "id": @{ScriptScoreHolder}, "kind": "object", "scriptExtensible": true, "interfaces": [ "Scored" ] },
{ "name": "Quiet", "id": @{ScriptOverrideQuiet}, "kind": "object", "scriptExtensible": true, "functions": [
  { "name": "Whisper", "id": @{IScriptOverrideQuiet:Whisper}, "overridable": true, "parameters": [ { "name": "value", "type": "int32" } ], "returns": "int32" } ] }
] })";

// Spend의 시그니처가 int64로 바뀐 binding이다(엔진은 int32 — 등록의 서술자 대조가 거부한다).
constexpr StringView WideSchemaText =
    R"({ "format": 1, "package": "Rocks", "module": "Fixture", "types": [
{ "name": "Scored", "id": @{IFixtureScored}, "kind": "interface", "functions": [
  { "name": "Score", "id": @{IFixtureScored:Score}, "parameters": [ { "name": "bonus", "type": "int32" } ], "returns": "int32" },
  { "name": "Peek", "id": @{IFixtureScored:Peek}, "returns": "int32" },
  { "name": "Spend", "id": @{IFixtureScored:Spend}, "parameters": [ { "name": "amount", "type": "int64" } ], "returns": "Result<int64>" } ] },
{ "name": "Mute", "id": @{ScriptOverrideMute}, "kind": "object", "scriptExtensible": true }
] })";

constexpr StringView Program = R"(open class Keeper : Mute, Ranked, Signaled, Marked {
    var Total: int32 = 0;

    fn Score(bonus: int32): int32 {
        Total = Total + bonus;
        return Total;
    }

    fn Peek(): int32 {
        return Total;
    }

    fn Spend(amount: int32): Result<int32> {
        if (amount > Total) {
            return Error.InvalidArgument;
        }

        Total = Total - amount;
        return Total;
    }

    fn Rank(): int32 {
        return 7;
    }

    fn Signal(value: int32) {
        Total = Total + value * 100;
    }

    fn Kinds(other: Mute): int32 {
        var found: int32 = 0;
        if (let ranked = other as? Ranked) {
            found = found + ranked.Rank();
        }

        if (let marked = other as? Marked) {
            _ = marked;
            found = found + 10;
        }

        return found;
    }
}

open class Plain : Mute {
    open fn Score(bonus: int32): int32 {
        return bonus + 1000;
    }

    fn Peek(): int32 {
        return -5;
    }

    fn Spend(amount: int32): Result<int32> {
        return amount;
    }
}

open class Late : Plain, Scored {
}

class Again : Late {
    override fn Score(bonus: int32): int32 {
        return bonus + 2000;
    }
}

class Ranker : Holder, Ranked {
    fn Rank(): int32 {
        return 3;
    }
}

class Tagged : Mute, Marked {
}

class Hush : Quiet {
    override fn Whisper(value: int32): int32 {
        return value * 2;
    }
}
)";

constexpr TypeId KeeperType{0, 0x401};
constexpr TypeId PlainType{0, 0x402};
constexpr TypeId LateType{0, 0x403};
constexpr TypeId AgainType{0, 0x404};
constexpr TypeId RankerType{0, 0x405};
constexpr TypeId TaggedType{0, 0x406};
constexpr TypeId HushType{0, 0x407};

constexpr StringView Manifest = R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Main.Keeper", "id": "00000000000000000000000000000401", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Main.Plain", "id": "00000000000000000000000000000402", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Main.Late", "id": "00000000000000000000000000000403", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Main.Again", "id": "00000000000000000000000000000404", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Main.Ranker", "id": "00000000000000000000000000000405", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Main.Tagged", "id": "00000000000000000000000000000406", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Main.Hush", "id": "00000000000000000000000000000407", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Keeper.Total", "id": "000000000000000000000000000004a1", "aliases": [], "retired": false }
] })json";

// 다른 모듈 기반에서 물려받은 구현(33.8.10 — 항목 body가 NoIndex, host가 Lib 기록에서 잇는다)이다.
constexpr StringView LibProgram = R"(open class Plain : Mute {
    fn Score(bonus: int32): int32 {
        return bonus + 3000;
    }

    fn Peek(): int32 {
        return -7;
    }

    fn Spend(amount: int32): Result<int32> {
        return amount;
    }
}
)";

// LibProgram의 본문만 바꾼 판이다(R1 — Main의 물려받은 항목이 relink로 새 본문에 이어진다).
constexpr StringView LibProgramV2 = R"(open class Plain : Mute {
    fn Score(bonus: int32): int32 {
        return bonus + 4000;
    }

    fn Peek(): int32 {
        return -7;
    }

    fn Spend(amount: int32): Result<int32> {
        return amount;
    }
}
)";

constexpr StringView MainProgram = R"(import Lib;

class Late : Plain, Scored {
}
)";

constexpr TypeId LibPlainType{0, 0x411};
constexpr TypeId MainLateType{0, 0x412};

constexpr StringView PairManifest = R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Lib.Plain", "id": "00000000000000000000000000000411", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Main.Late", "id": "00000000000000000000000000000412", "aliases": [], "retired": false }
] })json";

// 링크 대조 거부의 프로그램이다(Spend가 int64 — WideSchemaText로 컴파일한다).
constexpr StringView WideProgram = R"(class Wide : Mute, Scored {
    fn Score(bonus: int32): int32 {
        return bonus;
    }

    fn Peek(): int32 {
        return 0;
    }

    fn Spend(amount: int64): Result<int64> {
        return amount;
    }
}
)";

constexpr StringView WideManifest = R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Main.Wide", "id": "00000000000000000000000000000421", "aliases": [], "retired": false }
] })json";

// reload 시험이다: V1은 Scored만, V2는 Signaled를 더하고(R2 — 새 revision), V3은 V2의 본문만
// 바꾼다(R1 — relink).
constexpr StringView GrowV1 = R"(class Grow : Mute, Scored {
    fn Score(bonus: int32): int32 {
        return bonus + 10;
    }

    fn Peek(): int32 {
        return 1;
    }

    fn Spend(amount: int32): Result<int32> {
        return amount;
    }
}
)";

constexpr StringView GrowV2 = R"(class Grow : Mute, Scored, Signaled {
    fn Score(bonus: int32): int32 {
        return bonus + 10;
    }

    fn Peek(): int32 {
        return 1;
    }

    fn Spend(amount: int32): Result<int32> {
        return amount;
    }

    fn Signal(value: int32) {
        _ = value;
    }
}
)";

constexpr StringView GrowV3 = R"(class Grow : Mute, Scored, Signaled {
    fn Score(bonus: int32): int32 {
        return bonus + 20;
    }

    fn Peek(): int32 {
        return 1;
    }

    fn Spend(amount: int32): Result<int32> {
        return amount;
    }

    fn Signal(value: int32) {
        _ = value;
    }
}
)";

constexpr TypeId GrowType{0, 0x431};

constexpr StringView GrowManifest = R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Main.Grow", "id": "00000000000000000000000000000431", "aliases": [], "retired": false }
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

    bool Prepare(StringView text = SchemaText) noexcept {
        const NamedTypeId named[] = {{"IFixtureScored", GeneratedType<IFixtureScored>::Id()},
                                     {"IFixtureRanked", GeneratedType<IFixtureRanked>::Id()},
                                     {"IFixtureSignaled", GeneratedType<IFixtureSignaled>::Id()},
                                     {"IFixtureMarked", GeneratedType<IFixtureMarked>::Id()}};
        return generated::ReflectionTestFixtures::RegisterModuleTypes(registration) &&
               ExpandSchema(types, named, text, schema);
    }

    TypeRegistry types;
    ModuleRegistration registration;
    StringBuilder<SchemaBytes> schema;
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

    Compiled compiled;
    const sparks::BytecodeModule* modules[2] = {};
    usize count = 0;
    bool built = false;
};

// interface 함수 호출 하나의 결과다: 호출 실패(invoke), 함수의 실패 칸(Result<T> — function),
// int32 결과(value).
struct Called {
    ErrorCode invoke = ErrorCode::None;
    ErrorCode function = ErrorCode::None;
    int64 value = 0;
};

// Registry·runtime 한 벌이다(소멸 때 종료 순서 — 객체 회수, 타입 해제, runtime, Registry).
struct Bench {
    Bench(Allocator& allocator, Stage& owner) noexcept
        : memory(allocator), stage(owner), registry(allocator, owner.types, {0x5349, 1}),
          access(registry.OwnerAccess()), runtime(allocator, registry, access), reason(allocator) {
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

    // type 객체를 만든다(root가 붙잡는다 — 실패하면 거짓).
    template <class T>
    bool Make(TypeId type, RootRef<T>& root) noexcept {
        auto created = registry.NewObject<T>(access, type);
        if (!created) {
            return FailWith("make", ErrorCodeName(created.Error()));
        }

        root = Move(created.Value());
        return true;
    }

    // self로 interface owner의 함수 name을 부른다(int32 인자 argument가 있으면 그것 하나).
    Called Call(TypeId owner, const char* name, ObjectHandle self,
                const int32* argument = nullptr) noexcept {
        Called out;
        auto found = stage.types.FindFunctionByName(owner, name);
        if (!found) {
            out.invoke = found.Error();
            return out;
        }

        FunctionCall call(memory, Move(found.Value()));
        if (auto prepared = call.Prepare(); !prepared) {
            out.invoke = prepared.Error();
            return out;
        }

        if (argument != nullptr) {
            FieldValue given(memory);
            given.kind = ValueKind::Int32;
            given.signedInteger = *argument;
            if (auto set = call.SetArgument(registry, access, 0, given); !set) {
                out.invoke = set.Error();
                return out;
            }
        }

        if (auto invoked = call.Invoke(registry, access, self); !invoked) {
            out.invoke = invoked.Error();
            return out;
        }

        out.function = call.FunctionError();
        if (out.function == ErrorCode::None &&
            call.Function().Schema().result.value.kind == ValueKind::Int32) {
            FieldValue result(memory);
            if (call.ReadResult(result)) {
                out.value = result.signedInteger;
            }
        }

        return out;
    }

    Called Call(TypeId owner, const char* name, ObjectHandle self, int32 argument) noexcept {
        return Call(owner, name, self, &argument);
    }

    uint64 Vm(ObjectHandle handle) noexcept {
        auto vm = runtime.Host().ToVm(handle);
        return vm ? vm.Value() : 0;
    }

    // owner 객체로 main의 name(Ref 인자 other 하나)을 부르고 반환 Scalar 0번을 돌려준다(실패하면
    // -1).
    int64 CallWith(ObjectHandle owner, StringView name, ObjectHandle other) noexcept {
        const uint64 refs[] = {Vm(other)};
        auto called = runtime.Session().Call(
            runtime.Session().Find(Vm(owner)), *main, FunctionNamed(main->Module(), name),
            Span<const uint64>(), refs, Span<sparks::VmBuffer* const>());
        if (!called || called.Value().outcome != sparks::VmOutcome::Returned) {
            static_cast<void>(FailWith("call", name));
            return -1;
        }

        const auto returned = runtime.Session().Execution().ReturnedSlots();
        return returned.IsEmpty() ? 0 : static_cast<int32>(returned[0]);
    }

    // handle 객체의 실제 타입이 interfaceType을 구현하는지다(TypeLease::Implements).
    bool Implements(ObjectHandle handle, TypeId interfaceType) noexcept {
        auto lease = registry.AcquireType(access, handle);
        return lease && lease.Value().Implements(interfaceType);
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

template <class I>
TypeId InterfaceId() noexcept {
    return GeneratedType<I>::Id();
}

// reason에 fragment가 있는지다.
bool Mentions(StringView reason, StringView fragment) noexcept {
    return reason.Find(fragment, StringComparison::CaseSensitive) != StringView::NotFound;
}

} // namespace

// interface 호출이 Sparks 구현을 부른다: 값 반환·const·`Result<int32>`(성공과 Sparks `Error` case →
// 실패 칸)·void·조상 interface(Ranked : Scored — Score도 Sparks). 구현 표에 Sparks 항목이 생기고
// (Implements·ScriptImplementsInterface 참, 엔진 기반의 C++ 항목은 그대로) ObjectCast는 null,
// Sparks `as?`도 엔진 interface를 본다(표지 interface 포함).
TEST(ScriptInterface_CallsSparksImplementation) {
    SystemAllocator allocator;
    Stage stage(allocator);
    REQUIRE(stage.Prepare());
    Modules program(allocator, stage, Program, Manifest);
    REQUIRE(program.built);
    Bench bench(allocator, stage);
    REQUIRE(bench.Start(program));
    RootRef<ScriptOverrideMute> keeper;
    RootRef<ScriptOverrideMute> tagged;
    RootRef<ScriptOverrideMute> plain;
    REQUIRE(bench.Make(KeeperType, keeper));
    REQUIRE(bench.Make(TaggedType, tagged));
    REQUIRE(bench.Make(PlainType, plain));
    const ObjectHandle self = keeper.Handle();
    const TypeId scored = InterfaceId<IFixtureScored>();
    const TypeId ranked = InterfaceId<IFixtureRanked>();
    const TypeId signaled = InterfaceId<IFixtureSignaled>();
    const TypeId marked = InterfaceId<IFixtureMarked>();

    Called called = bench.Call(scored, "Score", self, 5);
    CHECK(called.invoke == ErrorCode::None && called.value == 5);
    called = bench.Call(scored, "Score", self, 3);
    CHECK(called.invoke == ErrorCode::None && called.value == 8);
    called = bench.Call(scored, "Peek", self);
    CHECK(called.invoke == ErrorCode::None && called.value == 8);
    called = bench.Call(scored, "Spend", self, 2);
    CHECK(called.invoke == ErrorCode::None && called.function == ErrorCode::None &&
          called.value == 6);
    called = bench.Call(scored, "Spend", self, 100);
    CHECK(called.invoke == ErrorCode::None && called.function == ErrorCode::InvalidArgument);
    called = bench.Call(ranked, "Rank", self);
    CHECK(called.invoke == ErrorCode::None && called.value == 7);
    called = bench.Call(signaled, "Signal", self, 2);
    CHECK(called.invoke == ErrorCode::None);
    called = bench.Call(scored, "Peek", self);
    CHECK(called.value == 206);

    CHECK(bench.Implements(self, scored) && bench.Implements(self, ranked));
    CHECK(bench.Implements(self, signaled) && bench.Implements(self, marked));
    CHECK(bench.Implements(self, InterfaceId<IScriptOverrideQuiet>()));
    CHECK(!bench.Implements(plain.Handle(), scored));
    CHECK(bench.Implements(tagged.Handle(), marked) && !bench.Implements(tagged.Handle(), scored));
    {
        auto borrow = bench.registry.Resolve<Object>(bench.access, self);
        REQUIRE(borrow);
        auto object = borrow.Value().Get();
        REQUIRE(object);
        CHECK(detail::ScriptImplementsInterface(*object.Value(), ranked));
        CHECK(!detail::ScriptImplementsInterface(*object.Value(),
                                                 InterfaceId<IScriptOverrideQuiet>()));
        auto cast = ObjectCast<IFixtureScored>(borrow.Value());
        CHECK(cast && cast.Value() == nullptr);
        auto quiet = ObjectCast<IScriptOverrideQuiet>(borrow.Value());
        CHECK(quiet && quiet.Value() != nullptr);
    }

    // Sparks `as?`(host IsA — Implements)와 interface 타입으로 부른 Sparks 메서드.
    CHECK(bench.CallWith(self, "Keeper.Kinds", self) == 17);
    CHECK(bench.CallWith(self, "Keeper.Kinds", tagged.Handle()) == 10);
    CHECK(bench.CallWith(self, "Keeper.Kinds", plain.Handle()) == 0);

    // 구현하지 않은 객체는 TypeMismatch다.
    called = bench.Call(scored, "Score", plain.Handle(), 1);
    CHECK(called.invoke == ErrorCode::TypeMismatch);
}

// 조상 interface만 C++ 구현(Holder가 Scored — 33.8.5): Ranked를 쓴 Sparks 파생의 Score·Spend 호출은
// C++ 구현이고 Rank는 Sparks다. Scored는 ObjectCast가 C++ 포인터, Ranked는 null이다.
TEST(ScriptInterface_AncestorImplementedInCpp) {
    SystemAllocator allocator;
    Stage stage(allocator);
    REQUIRE(stage.Prepare());
    Modules program(allocator, stage, Program, Manifest);
    REQUIRE(program.built);
    Bench bench(allocator, stage);
    REQUIRE(bench.Start(program));
    RootRef<ScriptScoreHolder> ranker;
    REQUIRE(bench.Make(RankerType, ranker));
    const TypeId scored = InterfaceId<IFixtureScored>();
    const TypeId ranked = InterfaceId<IFixtureRanked>();
    Called called = bench.Call(scored, "Score", ranker.Handle(), 4);
    CHECK(called.invoke == ErrorCode::None && called.value == 4);
    called = bench.Call(scored, "Spend", ranker.Handle(), 1);
    CHECK(called.invoke == ErrorCode::None && called.value == 3);
    called = bench.Call(scored, "Peek", ranker.Handle());
    CHECK(called.invoke == ErrorCode::None && called.value == -1); // interface 기본 본문
    called = bench.Call(ranked, "Rank", ranker.Handle());
    CHECK(called.invoke == ErrorCode::None && called.value == 3);
    CHECK(bench.Implements(ranker.Handle(), scored) && bench.Implements(ranker.Handle(), ranked));
    auto borrow = bench.registry.Resolve<Object>(bench.access, ranker.Handle());
    REQUIRE(borrow);
    auto cpp = ObjectCast<IFixtureScored>(borrow.Value());
    auto scripted = ObjectCast<IFixtureRanked>(borrow.Value());
    CHECK(cpp && cpp.Value() != nullptr);
    CHECK(scripted && scripted.Value() == nullptr);
}

// Sparks 기반에서 물려받은 구현(33.8.2 (b) — 항목 body NoIndex): Late는 Plain의 메서드로 Scored를
// 구현한다. Late를 다시 파생한 Again이 Score를 재정의하면 Again 구현이다(나머지는 물려받는다).
TEST(ScriptInterface_InheritedImplementation) {
    SystemAllocator allocator;
    Stage stage(allocator);
    REQUIRE(stage.Prepare());
    Modules program(allocator, stage, Program, Manifest);
    REQUIRE(program.built);
    Bench bench(allocator, stage);
    REQUIRE(bench.Start(program));
    RootRef<ScriptOverrideMute> late;
    RootRef<ScriptOverrideMute> again;
    REQUIRE(bench.Make(LateType, late));
    REQUIRE(bench.Make(AgainType, again));
    const TypeId scored = InterfaceId<IFixtureScored>();
    CHECK(bench.Call(scored, "Score", late.Handle(), 1).value == 1001);
    CHECK(bench.Call(scored, "Peek", late.Handle()).value == -5);
    CHECK(bench.Call(scored, "Score", again.Handle(), 1).value == 2001);
    CHECK(bench.Call(scored, "Peek", again.Handle()).value == -5);
    const Called spent = bench.Call(scored, "Spend", again.Handle(), 9);
    CHECK(spent.invoke == ErrorCode::None && spent.value == 9);
}

// 다른 모듈 기반에서 물려받은 구현(33.8.10): Main의 Late 항목이 Lib 기록의 메서드로 이어진다.
TEST(ScriptInterface_InheritedAcrossModules) {
    SystemAllocator allocator;
    Stage stage(allocator);
    REQUIRE(stage.Prepare());
    Modules program(allocator, stage, LibProgram, MainProgram, PairManifest);
    // reload 판도 runtime보다 오래 살아야 한다(링크한 모듈이 bytecode를 가리킨다).
    Modules body(allocator, stage, LibProgramV2, MainProgram, PairManifest);
    REQUIRE(program.built && body.built);
    Bench bench(allocator, stage);
    REQUIRE(bench.Start(program));
    RootRef<ScriptOverrideMute> late;
    REQUIRE(bench.Make(MainLateType, late));
    const TypeId scored = InterfaceId<IFixtureScored>();
    CHECK(bench.Call(scored, "Score", late.Handle(), 1).value == 3001);
    CHECK(bench.Call(scored, "Peek", late.Handle()).value == -7);
    RootRef<ScriptOverrideMute> plain;
    REQUIRE(bench.Make(LibPlainType, plain));
    CHECK(bench.Call(scored, "Score", plain.Handle(), 1).invoke == ErrorCode::TypeMismatch);

    // Lib 본문만 바꾼 reload(R1) 뒤 Main 항목은 기반 사슬 재조회로 새 본문에 이어진다(e-D4 relink).
    auto reloaded = bench.Reload(body);
    REQUIRE(reloaded || FailWith("reload", bench.reason.View()));
    CHECK(reloaded.Value().typeRevisions == 0);
    CHECK(bench.Call(scored, "Score", late.Handle(), 1).value == 4001);
}

// IR-D14: C++이 구현한 interface 함수(Quiet의 Whisper — 재정의 가능 override)를 Sparks가 재정의하면
// interface 호출(FunctionCall)이 C++ 포인터의 가상 호출로 대리를 거쳐 Sparks 구현에 닿는다.
TEST(ScriptInterface_CppImplementedOverride) {
    SystemAllocator allocator;
    Stage stage(allocator);
    REQUIRE(stage.Prepare());
    Modules program(allocator, stage, Program, Manifest);
    REQUIRE(program.built);
    Bench bench(allocator, stage);
    REQUIRE(bench.Start(program));
    RootRef<ScriptOverrideQuiet> hush;
    REQUIRE(bench.Make(HushType, hush));
    const Called called =
        bench.Call(InterfaceId<IScriptOverrideQuiet>(), "Whisper", hush.Handle(), 21);
    CHECK(called.invoke == ErrorCode::None && called.value == 42);
    auto borrow = bench.registry.Resolve<Object>(bench.access, hush.Handle());
    REQUIRE(borrow);
    auto cpp = ObjectCast<IScriptOverrideQuiet>(borrow.Value());
    CHECK(cpp && cpp.Value() != nullptr);
}

// 33.4절 순수 가상 열: 편집 모드의 멈춘 VM은 WrongContext, instance를 뗀 뒤(Destroy hook)는
// NotReady다 — void는 아무것도 하지 않고 성공, `Result<T>`는 실패 칸, 값 반환은 호출 실패다.
TEST(ScriptInterface_PureVirtualRows) {
    SystemAllocator allocator;
    Stage stage(allocator);
    REQUIRE(stage.Prepare());
    Modules program(allocator, stage, Program, Manifest);
    REQUIRE(program.built);
    Bench bench(allocator, stage);
    REQUIRE(bench.Start(program));
    RootRef<ScriptOverrideMute> keeper;
    REQUIRE(bench.Make(KeeperType, keeper));
    const ObjectHandle self = keeper.Handle();
    const TypeId scored = InterfaceId<IFixtureScored>();
    const TypeId signaled = InterfaceId<IFixtureSignaled>();

    bench.runtime.SetEditMode(ScriptEditMode::World);
    CHECK(bench.Call(scored, "Score", self, 1).invoke == ErrorCode::WrongContext);
    CHECK(bench.Call(scored, "Spend", self, 1).function == ErrorCode::WrongContext);
    CHECK(bench.Call(signaled, "Signal", self, 1).invoke == ErrorCode::None);
    bench.runtime.SetEditMode(ScriptEditMode::None);
    CHECK(bench.Call(scored, "Peek", self).value == 0);

    {
        auto lease = stage.types.Acquire(KeeperType);
        REQUIRE(lease);
        const RuntimeExternalInstanceOps& ops = lease.Value().Ops().externalInstance;
        REQUIRE(ops.lifecycle != nullptr);
        ExternalLifecycleCall call;
        call.hook = ExternalLifecycleHook::Destroy;
        REQUIRE(ops.lifecycle(ops, self, call));
    }

    CHECK(bench.Call(scored, "Score", self, 1).invoke == ErrorCode::NotReady);
    const Called spent = bench.Call(scored, "Spend", self, 1);
    CHECK(spent.invoke == ErrorCode::None && spent.function == ErrorCode::NotReady);
    CHECK(bench.Call(signaled, "Signal", self, 1).invoke == ErrorCode::None);
}

// 링크 대조(e-D4): interface 함수 시그니처가 바뀐 binding으로 컴파일한 클래스, 물려받은 구현의 기반
// 메서드가 없는 항목(손상된 bytecode 흉내 — member를 다른 이름으로)은 사유와 함께 등록 거부다.
TEST(ScriptInterface_LinkRejects) {
    SystemAllocator allocator;
    {
        Stage wide(allocator);
        REQUIRE(wide.Prepare(WideSchemaText));
        Modules program(allocator, wide, WideProgram, WideManifest);
        REQUIRE(program.built);
        Bench bench(allocator, wide);
        auto linked = bench.runtime.AddModule(*program.modules[0], bench.reason);
        REQUIRE(linked);
        auto registered = bench.runtime.RegisterClasses(*linked.Value(), bench.reason);
        CHECK(!registered && registered.Error() == ErrorCode::InvalidArgument);
        CHECK(Mentions(bench.reason.View(), "Sparks class 'Wide' implements "));
        CHECK(
            Mentions(bench.reason.View(), ".Spend, which no longer matches the engine interface"));
        CHECK(bench.runtime.ClassCount() == 0);
    }

    Stage stage(allocator);
    REQUIRE(stage.Prepare());
    Modules program(allocator, stage, Program, Manifest);
    REQUIRE(program.built);
    auto& bytecode = *const_cast<sparks::BytecodeModule*>(program.modules[0]);
    uint32 tampered = 0;
    for (const sparks::BytecodeClass& entry : bytecode.classes) {
        if (bytecode.String(entry.name) != StringView("Late")) {
            continue;
        }

        for (uint32 at = entry.firstNative; at < entry.firstNative + entry.nativeCount; ++at) {
            if (bytecode.classNatives[at].body == sparks::NoBytecodeIndex) {
                bytecode.classNatives[at].member = entry.name;
                ++tampered;
            }
        }
    }

    REQUIRE(tampered == 3);
    Bench bench(allocator, stage);
    auto linked = bench.runtime.AddModule(bytecode, bench.reason);
    REQUIRE(linked);
    auto registered = bench.runtime.RegisterClasses(*linked.Value(), bench.reason);
    CHECK(!registered && registered.Error() == ErrorCode::InvalidArgument);
    CHECK(Mentions(bench.reason.View(), "through a Sparks base that has no method 'Late'"));
}

// reload(e-D7): instance 없는 클래스의 interface 추가·삭제는 새 revision이고 Implements가 바뀐다.
// 본문만 바꾸면 relink로 interface 호출이 새 본문이다. instance가 있으면 interface 집합 변경은
// 배치가 달라 (R3) 재생성 처리기 없이 Unsupported다.
TEST(ScriptInterface_Reload) {
    SystemAllocator allocator;
    Stage stage(allocator);
    REQUIRE(stage.Prepare());
    Modules first(allocator, stage, GrowV1, GrowManifest);
    Modules grown(allocator, stage, GrowV2, GrowManifest);
    Modules body(allocator, stage, GrowV3, GrowManifest);
    REQUIRE(first.built && grown.built && body.built);
    Bench bench(allocator, stage);
    REQUIRE(bench.Start(first));
    const TypeId scored = InterfaceId<IFixtureScored>();
    const TypeId signaled = InterfaceId<IFixtureSignaled>();
    {
        auto lease = stage.types.Acquire(GrowType);
        REQUIRE(lease);
        CHECK(lease.Value().Implements(scored) && !lease.Value().Implements(signaled));
    }

    auto added = bench.Reload(grown);
    REQUIRE(added || FailWith("reload", bench.reason.View()));
    CHECK(added.Value().typeRevisions >= 1);
    {
        auto lease = stage.types.Acquire(GrowType);
        REQUIRE(lease);
        CHECK(lease.Value().Implements(signaled));
    }

    // instance 없는 삭제도 새 revision이다.
    auto removed = bench.Reload(first);
    REQUIRE(removed || FailWith("reload", bench.reason.View()));
    CHECK(removed.Value().typeRevisions >= 1);
    {
        auto lease = stage.types.Acquire(GrowType);
        REQUIRE(lease);
        CHECK(lease.Value().Implements(scored) && !lease.Value().Implements(signaled));
    }

    auto again = bench.Reload(grown);
    REQUIRE(again || FailWith("reload", bench.reason.View()));
    RootRef<ScriptOverrideMute> grow;
    REQUIRE(bench.Make(GrowType, grow));
    CHECK(bench.Implements(grow.Handle(), signaled));
    CHECK(bench.Call(scored, "Score", grow.Handle(), 1).value == 11);
    CHECK(bench.Call(signaled, "Signal", grow.Handle(), 1).invoke == ErrorCode::None);

    auto relinked = bench.Reload(body);
    REQUIRE(relinked || FailWith("reload", bench.reason.View()));
    CHECK(relinked.Value().typeRevisions == 0);
    CHECK(bench.Call(scored, "Score", grow.Handle(), 1).value == 21);

    auto shrunk = bench.Reload(first);
    CHECK(!shrunk && shrunk.Error() == ErrorCode::Unsupported);
    CHECK(bench.Call(scored, "Score", grow.Handle(), 1).value == 21);
}

} // namespace script_interface_tests_file

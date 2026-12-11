#include <ReflectionTestFixtures/ScriptTextFixture.generated.h>
#include <ReflectionTestFixtures/ReflectionTestFixtures.module.generated.h>
#include <Core/Error.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/StringBuilder.h>
#include <Object/ModuleRegistration.h>
#include <Object/ObjectRegistry.h>
#include <Object/TypeLease.h>
#include <Object/TypeRegistry.h>
#include <ScriptRuntime/ScriptRuntime.h>
#include <SparksVm/Vm.h>
#include <TestSupport/Test.h>
#include "ScriptRuntimeTestSupport.h"

// ScriptRuntime EI5c2a 시험이다(Docs/Design/ScriptRuntime/20-EI5c.ko.md 24.5절): host 값 배치
// (c2-D1)와 종류 질의 등록 규칙·host 해석(c2-D2 — IsAlive·IsVisible·IsA·IsPendingDestroy·FromVm),
// VM 값 같음·있음, `InputAction` 클래스 필드의 VM 전용(엔진 필드 없음·VM 값 유지)과 노출 attribute
// 거부(c2-D4). 시험 공급자는 `Action(...)`을 이름 표의 번호 host 값으로 만들고 "Gone"은 죽은
// 번호다.
using namespace rocks;
using namespace rocks::test::script_runtime;
using reflection_fixture::CaptionTarget;
namespace script_host_value_kind_tests_file {

namespace {

constexpr usize SchemaBytes = 1024;

// 클래스 기반은 클래스 기본값 레코드가 있는 반사 fixture 클래스다(등록의 기본값 대조).
constexpr StringView SchemaText =
    R"({ "format": 1, "package": "Rocks", "module": "Fixture", "types": [
{ "name": "Thing", "id": @{CaptionTarget}, "kind": "object", "scriptExtensible": true }
] })";

constexpr StringView Program = R"(fn Same(): bool {
    return Action("Jump") == Action("Jump");
}

fn Differ(): bool {
    return Action("Jump") != Action("Fire");
}

fn Present(): bool {
    var some: InputAction? = Action("Fire");
    return some != null;
}

fn GoneIsNull(): bool {
    var gone: InputAction? = Action("Gone");
    return gone == null;
}

fn Make(): InputAction {
    return Action("Fire");
}

class Pad : Thing {
    var Jump: InputAction = Action("Jump");
    var Spare: InputAction? = null;
    var Count = 0;

    fn Check(): bool {
        return Jump == Action("Jump") && Spare == null;
    }

    fn Swap(): bool {
        Spare = Jump;
        Jump = Action("Fire");
        Count = Count + 1;
        return Jump == Action("Fire") && Spare == Action("Jump");
    }

    fn Swapped(): bool {
        return Jump == Action("Fire") && Spare == Action("Jump") && Count == 1;
    }
}
)";

constexpr StringView Manifest = R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Main.Pad", "id": "00000000000000000000000000000601", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Pad.Jump", "id": "00000000000000000000000000000611", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Pad.Spare", "id": "00000000000000000000000000000612", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Pad.Count", "id": "00000000000000000000000000000613", "aliases": [], "retired": false }
] })json";

constexpr TypeId PadType{0, 0x601};
constexpr Guid JumpFieldId{0, 0x611};
constexpr Guid SpareFieldId{0, 0x612};
constexpr Guid CountFieldId{0, 0x613};

// 시험 공급자의 이름 표다(번호 = 위치 + 1). Gone(3)은 질의가 죽었다고 답한다.
constexpr StringView ActionNames[] = {"Jump", "Fire", "Gone"};
constexpr uint64 GoneIndex = 3;

struct TestActions {
    uint32 queries = 0;
    uint32 makes = 0;

    static Result<ScriptLiteralValue> Bind(void*, const ScriptLiteralRequest& request,
                                           StringBuilderBase& reason) noexcept {
        for (usize at = 0; at < sizeof(ActionNames) / sizeof(ActionNames[0]); ++at) {
            if (ActionNames[at] == request.text) {
                ScriptLiteralValue value;
                value.value = at + 1;
                value.bank = static_cast<uint8>(sparks::BytecodeBank::Ref);
                value.slots = 1;
                return Result<ScriptLiteralValue>::Success(value);
            }
        }

        reason.Append("unknown test action");
        return Result<ScriptLiteralValue>::Failure(ErrorCode::NotFound);
    }

    static sparks::VmFaultKind Make(void* context, uint64 value,
                                    sparks::VmHostCall& call) noexcept {
        if (call.Refs().Size() < 1) {
            return sparks::VmFaultKind::ContractViolation;
        }

        ++static_cast<TestActions*>(context)->makes;
        call.Refs()[0] = MakeScriptHostValue(ScriptHostValueKind::InputAction, value);
        return sparks::VmFaultKind::None;
    }

    static bool Alive(void* context, uint64 index) noexcept {
        ++static_cast<TestActions*>(context)->queries;
        return index >= 1 && index < GoneIndex;
    }
};

struct DetachAtExit {
    sparks::VmSession& session;

    ~DetachAtExit() {
        session.DetachAll();
    }
};

struct Scene {
    explicit Scene(Allocator& allocator) noexcept
        : types(allocator), registration(types, allocator),
          registered(generated::ReflectionTestFixtures::RegisterModuleTypes(registration).IsOk()),
          registry(allocator, types, {0x5348, 1}), schema(allocator), compiled(allocator),
          runtime(allocator, registry, registry.OwnerAccess()), detach{runtime.Session()} {
        registered = registered && ExpandSchema(types, {}, SchemaText, schema);
    }

    // 시험 공급자를 등록한다.
    bool Install(TestActions& actions) noexcept {
        const ScriptLiteralProvider provider{"InputAction", &actions, &TestActions::Bind,
                                             &TestActions::Make};
        return runtime.RegisterLiteralProvider(provider).IsOk() &&
               runtime
                   .RegisterHostValueKind(ScriptHostValueKind::InputAction, &TestActions::Alive,
                                          &actions)
                   .IsOk();
    }

    // program을 컴파일해 더한다. 실패하면 reason에 사유를 남긴다.
    bool Add(StringView program, StringBuilderBase& reason) noexcept {
        module = compiled.Build(schema.View(), program, "Main.spark", Manifest);
        if (module == nullptr) {
            reason.Append(compiled.FirstDiagnostic());
            return false;
        }

        auto added = runtime.AddModule(*module, reason);
        linked = added ? added.Value() : nullptr;
        return linked != nullptr;
    }

    bool CallTrue(StringView name) noexcept {
        auto called =
            runtime.Session().CallFunction(*linked, FunctionNamed(*module, name), {}, {}, {});
        if (!called || called.Value().outcome != sparks::VmOutcome::Returned) {
            return FailWith("call", name);
        }

        return runtime.Session().Execution().ReturnedSlots()[0] == 1;
    }

    TypeRegistry types;
    ModuleRegistration registration;
    bool registered;
    ObjectRegistry registry;
    StringBuilder<SchemaBytes> schema;
    Compiled compiled;
    ScriptRuntime runtime;
    DetachAtExit detach;
    const sparks::BytecodeModule* module = nullptr;
    const sparks::VmLinkedModule* linked = nullptr;
};

} // namespace

// c2-D1: 배치 왕복, 객체 handle과 겹치지 않음.
TEST(ScriptHostValue_Layout) {
    const uint64 value = MakeScriptHostValue(ScriptHostValueKind::InputAction, 7);
    CHECK(IsScriptHostValue(value));
    CHECK(ScriptHostValueKindOf(value) == ScriptHostValueKind::InputAction);
    CHECK(ScriptHostValueIndexOf(value) == 7);
    CHECK(value == (ScriptHostValueBit | (uint64(1) << ScriptHostValueKindShift) | 7));

    const uint64 largest =
        MakeScriptHostValue(ScriptHostValueKind::InputAction, ScriptHostValueIndexMask);
    CHECK(ScriptHostValueIndexOf(largest) == ScriptHostValueIndexMask);
    CHECK(ScriptHostValueKindOf(largest) == ScriptHostValueKind::InputAction);
    CHECK(MakeScriptHostValue(ScriptHostValueKind::InputAction, 0) != 0);

    // 객체 handle(slot << 32 | generation)·0은 host 값이 아니다. 모르는 종류 번호는 None이다.
    const uint64 object = (uint64((1u << 29) - 1) << 32) | 0xffffffffu;
    CHECK(!IsScriptHostValue(object));
    CHECK(ScriptHostValueKindOf(object) == ScriptHostValueKind::None);
    CHECK(!IsScriptHostValue(0));
    CHECK(ScriptHostValueKindOf(ScriptHostValueBit | (uint64(0x7f) << ScriptHostValueKindShift)) ==
          ScriptHostValueKind::None);
}

// c2-D2: 등록 규칙(범위·null·중복·모듈 뒤)과 host 해석.
TEST(ScriptHostValue_KindRegistrationAndHostQueries) {
    SystemAllocator allocator;
    ManualScriptLogs logs;
    LogInstallScope installed(logs.logs);
    Scene scene(allocator);
    REQUIRE(scene.registered);
    TestActions actions;
    ScriptHost& host = scene.runtime.Host();

    // 질의가 없으면 host 값은 죽었다.
    const uint64 jump = MakeScriptHostValue(ScriptHostValueKind::InputAction, 1);
    CHECK(!host.IsAlive(jump));
    CHECK(!host.IsVisible(jump, 0));

    CHECK(scene.runtime
              .RegisterHostValueKind(ScriptHostValueKind::None, &TestActions::Alive, &actions)
              .Error() == ErrorCode::InvalidArgument);
    CHECK(scene.runtime
              .RegisterHostValueKind(ScriptHostValueKind::Count, &TestActions::Alive, &actions)
              .Error() == ErrorCode::InvalidArgument);
    CHECK(scene.runtime.RegisterHostValueKind(ScriptHostValueKind::InputAction, nullptr, &actions)
              .Error() == ErrorCode::InvalidArgument);
    REQUIRE(scene.Install(actions));
    CHECK(
        scene.runtime
            .RegisterHostValueKind(ScriptHostValueKind::InputAction, &TestActions::Alive, &actions)
            .Error() == ErrorCode::AlreadyExists);

    // 살아 있음·보임은 종류 질의, 파괴 대기·IsA는 없다, FromVm은 로그 뒤 null이다.
    const uint64 gone = MakeScriptHostValue(ScriptHostValueKind::InputAction, GoneIndex);
    CHECK(host.IsAlive(jump));
    CHECK(host.IsVisible(jump, 0));
    CHECK(!host.IsAlive(gone));
    CHECK(!host.IsVisible(gone, 0));
    CHECK(!host.IsPendingDestroy(jump));
    CHECK(!host.IsA(jump, 0));
    CHECK(host.FromVm(jump).IsNull());
    host.ReleaseHeld(jump);

    StringBuilder<256> reason(allocator);
    REQUIRE(scene.Add(Program, reason));
    CHECK(
        scene.runtime
            .RegisterHostValueKind(ScriptHostValueKind::InputAction, &TestActions::Alive, &actions)
            .Error() == ErrorCode::WrongContext);
    logs.Pump();
    CHECK(CapturedScriptLogs.Contains("was used as an object handle"));
    CHECK(CapturedScriptLogs.Contains("the kind is out of range or the query is null"));
    CHECK(CapturedScriptLogs.Contains("a query for this kind already exists"));
    CHECK(CapturedScriptLogs.Contains("must be registered before any module is added"));
}

// VM 값: 같은 이름은 같은 값, 다른 이름은 다른 값, 있음은 종류 질의(죽은 번호는 null로 읽힌다).
TEST(ScriptHostValue_VmEqualityAndPresence) {
    SystemAllocator allocator;
    Scene scene(allocator);
    REQUIRE(scene.registered);
    TestActions actions;
    REQUIRE(scene.Install(actions));
    StringBuilder<256> reason(allocator);
    if (!scene.Add(Program, reason)) {
        FailWith("add", reason.View());
    }

    REQUIRE(scene.linked != nullptr);
    CHECK(scene.CallTrue("Same"));
    CHECK(scene.CallTrue("Differ"));
    CHECK(scene.CallTrue("Present"));
    CHECK(scene.CallTrue("GoneIsNull"));
    CHECK(actions.queries > 0);

    auto made = scene.runtime.Session().CallFunction(
        *scene.linked, FunctionNamed(*scene.module, "Make"), {}, {}, {});
    REQUIRE(made);
    REQUIRE(made.Value().outcome == sparks::VmOutcome::Returned);
    const Span<const uint64> refs = scene.runtime.Session().Execution().ReturnedSlots();
    REQUIRE(refs.Size() == 1);
    CHECK(refs[0] == MakeScriptHostValue(ScriptHostValueKind::InputAction, 2));
}

// c2-D4: InputAction 필드는 엔진 필드가 아니고 VM 값은 instance에 남는다.
TEST(ScriptHostValue_InputActionFieldsAreVmOnly) {
    SystemAllocator allocator;
    Scene scene(allocator);
    REQUIRE(scene.registered);
    TestActions actions;
    REQUIRE(scene.Install(actions));
    StringBuilder<256> reason(allocator);
    if (!scene.Add(Program, reason)) {
        FailWith("add", reason.View());
    }

    REQUIRE(scene.linked != nullptr);
    if (!scene.runtime.RegisterClasses(*scene.linked, reason)) {
        FailWith("register", reason.View());
    }

    {
        auto lease = scene.types.Acquire(PadType);
        REQUIRE(lease);
        CHECK(lease.Value().FieldIndex(JumpFieldId) == TypeLease::NoField);
        CHECK(lease.Value().FieldIndex(SpareFieldId) == TypeLease::NoField);
        CHECK(lease.Value().FieldIndex(CountFieldId) != TypeLease::NoField);
    }

    const ObjectAccessContext access = scene.registry.OwnerAccess();
    auto made = scene.registry.NewObject<CaptionTarget>(access, PadType, {}, {});
    REQUIRE(made);
    const uint32 instance =
        scene.runtime.Session().Find(scene.runtime.Host().ToVm(made.Value().Handle()).Value());
    REQUIRE(instance != sparks::NoBytecodeIndex);
    const auto call = [&](StringView method) noexcept {
        auto called = scene.runtime.Session().Call(
            instance, *scene.linked, FunctionNamed(*scene.module, method), {}, {}, {});
        StringBuilder<128> what(allocator);
        if (!called || called.Value().outcome != sparks::VmOutcome::Returned) {
            (void)what.TryAppendFormat("{} (function {} instance {}): {} fault {}", method,
                                       FunctionNamed(*scene.module, method), instance,
                                       called ? "not returned" : ErrorCodeName(called.Error()),
                                       called ? sparks::VmFaultKindName(called.Value().fault.kind)
                                              : "-");
            return FailWith("call", what.View());
        }

        const Span<const uint64> slots = scene.runtime.Session().Execution().ReturnedSlots();
        if (slots.Size() != 1 || slots[0] != 1) {
            (void)what.TryAppendFormat("{}: {} slots, first {}", method, slots.Size(),
                                       slots.Size() > 0 ? slots[0] : 0);
            return FailWith("returned", what.View());
        }

        return true;
    };

    // 캡처 초기값(Action 리터럴)이 VM에 있고, VM 쓰기 뒤에도 남는다.
    CHECK(call("Pad.Check"));
    CHECK(call("Pad.Swap"));
    CHECK(call("Pad.Swapped"));

    // 정리 순서: 객체·Registry 닫기 → instance 떼기 → 클래스 해제.
    made.Value().Reset();
    REQUIRE(scene.registry.Shutdown(access));
    scene.runtime.Session().DetachAll();
    REQUIRE(scene.runtime.UnregisterClasses());
}

// c2-D4: 노출 attribute(`@edit`·`@save`·`@net`)가 붙은 InputAction 필드는 사유와 함께 거부한다.
TEST(ScriptHostValue_ExposedInputActionFieldsAreRefused) {
    SystemAllocator allocator;
    // `@save`·`@net` InputAction 필드는 컴파일러가 먼저 거부하므로 bytecode의 attribute를 바꿔 host
    // 검사를 본다(손상·다른 도구의 bytecode).
    struct Case {
        StringView field;
        uint32 attributes;
    };
    const Case cases[] = {
        {"Jump", sparks::BytecodeFieldEdit},
        {"Jump", sparks::BytecodeFieldSave},
        {"Spare", sparks::BytecodeFieldNet},
    };
    for (const Case& item : cases) {
        Scene scene(allocator);
        REQUIRE(scene.registered);
        TestActions actions;
        REQUIRE(scene.Install(actions));
        StringBuilder<256> reason(allocator);
        scene.module = scene.compiled.Build(scene.schema.View(), Program, "Main.spark", Manifest);
        REQUIRE(scene.module != nullptr);
        auto& fields = const_cast<sparks::BytecodeModule*>(scene.module)->classFields;
        bool marked = false;
        for (sparks::BytecodeTypeField& field : fields) {
            if (scene.module->String(field.name) == item.field) {
                field.attributes |= item.attributes;
                marked = true;
            }
        }

        REQUIRE(marked);
        auto added = scene.runtime.AddModule(*scene.module, reason);
        if (!added) {
            FailWith("add", reason.View());
        }

        scene.linked = added ? added.Value() : nullptr;

        REQUIRE(scene.linked != nullptr);
        CHECK(!scene.runtime.RegisterClasses(*scene.linked, reason));
        const bool found =
            reason.View().Find("InputAction fields stay in the script; engine exposure arrives "
                               "in EI5g",
                               StringComparison::CaseSensitive) != StringView::NotFound;
        if (!found) {
            FailWith("reason", reason.View());
        }

        CHECK(found);
    }
}

} // namespace script_host_value_kind_tests_file

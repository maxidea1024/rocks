#include <ReflectionTestFixtures/ScriptTextFixture.generated.h>
#include <ReflectionTestFixtures/ReflectionTestFixtures.module.generated.h>
#include <Core/Error.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/StringBuilder.h>
#include <Object/ModuleRegistration.h>
#include <Object/ObjectRegistry.h>
#include <Object/PropertyPath.h>
#include <Object/TypeLease.h>
#include <Object/TypeRegistry.h>
#include <ObjectSerialization/ObjectGraph.h>
#include <ScriptRuntime/ScriptRuntime.h>
#include <SparksVm/Vm.h>
#include <TestSupport/Test.h>
#include "ScriptRuntimeTestSupport.h"

// ScriptRuntime EI5c2a 시험이다(Docs/Design/ScriptRuntime/20-EI5c.ko.md 24.5절): host 값 배치
// (c2-D1)와 종류 질의 등록 규칙·host 해석(c2-D2 — IsAlive·IsVisible·IsA·IsPendingDestroy·FromVm),
// VM 값 같음·있음, `InputAction` 클래스 필드의 엔진 칸(23장 27.13절 g5a — 액션 id Guid, VM·엔진
// 왕복, 사전에 없는 id 거부, 변환 없는 종류 거부, 그래프 왕복). 시험 공급자는 `Action(...)`을 이름
// 표의 번호 host 값으로 만들고 "Gone"은 죽은 번호다. id 변환은 번호 n ↔ Guid{0, ActionIdBase +
// n}다.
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
    @edit var Jump: InputAction = Action("Jump");
    @save var Spare: InputAction? = null;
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

    fn Loaded(): bool {
        return Jump == Action("Fire") && Spare == Action("Jump") && Count == 0;
    }
}
)";

constexpr StringView Manifest = R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Main.Pad", "id": "00000000000000000000000000000601", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Pad.Jump", "id": "00000000000000000000000000000611", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Pad.Spare", "id": "00000000000000000000000000000612", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Pad.Count", "id": "00000000000000000000000000000613", "aliases": [], "retired": false }
] })json";

// g5b 전(컨테이너 원소 InputAction)의 등록 거부를 보는 program이다.
constexpr StringView ContainerProgram = R"(class Box : Thing {
    @save var Many: Array<InputAction> = [];
}
)";

constexpr StringView ContainerManifest = R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Main.Box", "id": "00000000000000000000000000000602", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Box.Many", "id": "00000000000000000000000000000614", "aliases": [], "retired": false }
] })json";

constexpr TypeId PadType{0, 0x601};
constexpr Guid JumpFieldId{0, 0x611};
constexpr Guid SpareFieldId{0, 0x612};
constexpr Guid CountFieldId{0, 0x613};

// 시험 공급자의 이름 표다(번호 = 위치 + 1). Gone(3)은 질의가 죽었다고 답한다.
constexpr StringView ActionNames[] = {"Jump", "Fire", "Gone"};
constexpr uint64 GoneIndex = 3;
// 시험 id 변환의 Guid 하위 기준이다(번호 n ↔ Guid{0, ActionIdBase + n}).
constexpr uint64 ActionIdBase = 0x7000;
constexpr Guid JumpActionId{0, ActionIdBase + 1};
constexpr Guid FireActionId{0, ActionIdBase + 2};
// 시험 사전에 없는 id다.
constexpr Guid UnknownActionId{0, ActionIdBase + 0x999};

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

    // 번호 → id(죽은 번호도 모른다).
    static bool ToId(void*, uint64 index, Guid& out) noexcept {
        if (index < 1 || index >= GoneIndex) {
            return false;
        }

        out = Guid{0, ActionIdBase + index};
        return true;
    }

    // id → 번호.
    static bool FromId(void*, const Guid& id, uint64& index) noexcept {
        if (id.high != 0 || id.low <= ActionIdBase || id.low >= ActionIdBase + GoneIndex) {
            return false;
        }

        index = id.low - ActionIdBase;
        return true;
    }
};

Result<void> Read(ObjectRegistry& registry, ObjectHandle object, Guid id,
                  FieldValue& out) noexcept {
    const PathStep step{id};
    return PathRead(registry, registry.OwnerAccess(), object,
                    PropertyPath{Span<const PathStep>(&step, 1)}, out);
}

Result<void> Write(ObjectRegistry& registry, ObjectHandle object, Guid id,
                   const FieldValue& value) noexcept {
    const PathStep step{id};
    return PathWrite(registry, registry.OwnerAccess(), object,
                     PropertyPath{Span<const PathStep>(&step, 1)}, value);
}

// 필드의 엔진 값(Guid)이 expected인지다(아니면 사유를 남긴다).
bool HoldsId(ObjectRegistry& registry, ObjectHandle object, Guid field, Guid expected) noexcept {
    SystemAllocator allocator;
    FieldValue value(allocator);
    if (auto read = Read(registry, object, field, value); !read) {
        return FailWith("read", ErrorCodeName(read.Error()));
    }

    if (value.kind != ValueKind::Guid || value.guid != expected) {
        return FailWith("id", value.kind == ValueKind::Guid ? "another id" : "not a Guid");
    }

    return true;
}

// 필드에 Guid id를 쓴다.
Result<void> WriteId(ObjectRegistry& registry, ObjectHandle object, Guid field, Guid id) noexcept {
    SystemAllocator allocator;
    FieldValue value(allocator);
    value.kind = ValueKind::Guid;
    value.guid = id;
    return Write(registry, object, field, value);
}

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

    // 시험 공급자를 등록한다. withIds면 id 변환도 둔다(g5-D2).
    bool Install(TestActions& actions, bool withIds = true) noexcept {
        const ScriptLiteralProvider provider{"InputAction", &actions, &TestActions::Bind,
                                             &TestActions::Make};
        ScriptHostValueIds ids;
        if (withIds) {
            ids.toId = &TestActions::ToId;
            ids.fromId = &TestActions::FromId;
        }

        return runtime.RegisterLiteralProvider(provider).IsOk() &&
               runtime
                   .RegisterHostValueKind(ScriptHostValueKind::InputAction, &TestActions::Alive,
                                          &actions, ids)
                   .IsOk();
    }

    // program을 더하고 클래스를 등록한다.
    bool AddAndRegister(StringBuilderBase& reason) noexcept {
        if (!Add(Program, reason)) {
            return FailWith("add", reason.View());
        }

        if (!runtime.RegisterClasses(*linked, reason)) {
            return FailWith("register", reason.View());
        }

        return true;
    }

    // instance의 method를 불러 참이 돌아왔는지다.
    bool CallOn(uint32 instance, StringView method) noexcept {
        auto called =
            runtime.Session().Call(instance, *linked, FunctionNamed(*module, method), {}, {}, {});
        if (!called || called.Value().outcome != sparks::VmOutcome::Returned) {
            return FailWith("call", method);
        }

        const Span<const uint64> slots = runtime.Session().Execution().ReturnedSlots();
        return (slots.Size() == 1 && slots[0] == 1) || FailWith("returned", method);
    }

    // program을 컴파일해 더한다. 실패하면 reason에 사유를 남긴다.
    bool Add(StringView program, StringBuilderBase& reason,
             StringView manifest = Manifest) noexcept {
        module = compiled.Build(schema.View(), program, "Main.spark", manifest);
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
    ScriptHostValueIds half;
    half.toId = &TestActions::ToId;
    CHECK(scene.runtime
              .RegisterHostValueKind(ScriptHostValueKind::InputAction, &TestActions::Alive,
                                     &actions, half)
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
    CHECK(CapturedScriptLogs.Contains("the engine id conversion needs both directions"));

    // id 변환: 0과 빈 Guid는 없음, 다른 종류·죽은 번호·사전에 없는 id는 거부다.
    Guid id{};
    CHECK(host.HostValueToId(ScriptHostValueKind::InputAction, 0, "Probe", id));
    CHECK(id == Guid{});
    CHECK(host.HostValueToId(ScriptHostValueKind::InputAction, jump, "Probe", id));
    CHECK(id == JumpActionId);
    CHECK(host.HostValueToId(ScriptHostValueKind::InputAction, gone, "Probe", id).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(id == Guid{});
    CHECK(host.HostValueToId(ScriptHostValueKind::InputAction, 7, "Probe", id).Error() ==
          ErrorCode::TypeMismatch);
    auto empty = host.HostValueOfId(ScriptHostValueKind::InputAction, Guid{}, "Probe");
    REQUIRE(empty);
    CHECK(empty.Value() == 0);
    auto fire = host.HostValueOfId(ScriptHostValueKind::InputAction, FireActionId, "Probe");
    REQUIRE(fire);
    CHECK(fire.Value() == MakeScriptHostValue(ScriptHostValueKind::InputAction, 2));
    CHECK(host.HostValueOfId(ScriptHostValueKind::InputAction, UnknownActionId, "Probe").Error() ==
          ErrorCode::InvalidArgument);
    logs.Pump();
    CHECK(CapturedScriptLogs.Contains("which its bridge does not know"));
    CHECK(CapturedScriptLogs.Contains("is not a host value of kind"));
    CHECK(CapturedScriptLogs.Contains("is not known to host value kind"));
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

// g5a: InputAction 필드는 Guid 엔진 필드다(`@edit`·`@save` 수용). VM 쓰기 → 엔진 id, 엔진 쓰기
// → VM 값, 없음은 빈 Guid, 사전에 없는 id는 거부하고 값을 유지한다. 그래프 왕복은 id로 간다.
TEST(ScriptHostValue_InputActionFieldsAreEngineFields) {
    SystemAllocator allocator;
    ManualScriptLogs logs;
    LogInstallScope installed(logs.logs);
    Scene scene(allocator);
    REQUIRE(scene.registered);
    TestActions actions;
    REQUIRE(scene.Install(actions));
    StringBuilder<256> reason(allocator);
    REQUIRE(scene.AddAndRegister(reason));

    {
        auto lease = scene.types.Acquire(PadType);
        REQUIRE(lease);
        const Guid actionFields[] = {JumpFieldId, SpareFieldId};
        for (const Guid id : actionFields) {
            const usize index = lease.Value().FieldIndex(id);
            REQUIRE(index != TypeLease::NoField);
            const FieldSchema& field = lease.Value().Schema().fields[index];
            CHECK(field.value.kind == ValueKind::Guid);
            CHECK((field.flags & static_cast<uint32>(FieldFlags::Transient)) == 0);
        }

        CHECK(lease.Value().FieldIndex(CountFieldId) != TypeLease::NoField);
        const usize spare = lease.Value().FieldIndex(SpareFieldId);
        CHECK((lease.Value().Schema().fields[spare].flags &
               static_cast<uint32>(FieldFlags::SaveGame)) != 0);
    }

    const ObjectAccessContext access = scene.registry.OwnerAccess();
    auto made = scene.registry.NewObject<CaptionTarget>(access, PadType, {}, {});
    REQUIRE(made);
    const ObjectHandle pad = made.Value().Handle();
    const uint32 instance = scene.runtime.Session().Find(scene.runtime.Host().ToVm(pad).Value());
    REQUIRE(instance != sparks::NoBytecodeIndex);

    // 캡처 초기값: Jump는 Action("Jump")의 id, Spare는 없음(빈 Guid).
    CHECK(scene.CallOn(instance, "Pad.Check"));
    CHECK(HoldsId(scene.registry, pad, JumpFieldId, JumpActionId));
    CHECK(HoldsId(scene.registry, pad, SpareFieldId, Guid{}));

    // VM 쓰기 → 엔진 id.
    CHECK(scene.CallOn(instance, "Pad.Swap"));
    scene.runtime.FlushFieldWrites();
    CHECK(HoldsId(scene.registry, pad, JumpFieldId, FireActionId));
    CHECK(HoldsId(scene.registry, pad, SpareFieldId, JumpActionId));

    // 엔진 쓰기 → VM 값(같은 id는 같은 번호라 리터럴과 같다), 빈 Guid는 없음.
    CHECK(WriteId(scene.registry, pad, JumpFieldId, JumpActionId));
    CHECK(WriteId(scene.registry, pad, SpareFieldId, Guid{}));
    CHECK(scene.CallOn(instance, "Pad.Check"));

    // 사전에 없는 id는 원인 로그 뒤 거부이고 값은 그대로다.
    CHECK(WriteId(scene.registry, pad, JumpFieldId, UnknownActionId).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(HoldsId(scene.registry, pad, JumpFieldId, JumpActionId));
    CHECK(scene.CallOn(instance, "Pad.Check"));
    logs.Pump();
    CHECK(CapturedScriptLogs.Contains("is not known to host value kind"));

    // 그래프 왕복: 저장 칸은 id이고 로드는 사전으로 VM 값을 다시 만든다.
    CHECK(WriteId(scene.registry, pad, JumpFieldId, FireActionId));
    CHECK(WriteId(scene.registry, pad, SpareFieldId, JumpActionId));
    auto bytes = SaveObjectGraph(allocator, scene.registry, access, pad);
    REQUIRE(bytes);
    {
        auto loaded =
            LoadObjectGraph(allocator, scene.registry, scene.types, access, bytes.Value().View());
        REQUIRE(loaded);
        const ObjectHandle copy = loaded.Value().Handle();
        CHECK(copy != pad);
        CHECK(HoldsId(scene.registry, copy, JumpFieldId, FireActionId));
        CHECK(HoldsId(scene.registry, copy, SpareFieldId, JumpActionId));
        const uint32 copied = scene.runtime.Session().Find(scene.runtime.Host().ToVm(copy).Value());
        REQUIRE(copied != sparks::NoBytecodeIndex);
        CHECK(scene.CallOn(copied, "Pad.Loaded"));
    }

    // 정리 순서: 객체·Registry 닫기 → instance 떼기 → 클래스 해제.
    made.Value().Reset();
    REQUIRE(scene.registry.Shutdown(access));
    scene.runtime.Session().DetachAll();
    REQUIRE(scene.runtime.UnregisterClasses());
}

// g5-D2: id 변환이 없는 종류는 0이 아닌 값을 엔진 id로 바꾸지 못한다(WrongContext·원인 로그).
// 없음(0·빈 Guid)은 변환 없이 오간다. InputAction 필드의 캡처 초기값이 있는 클래스는 기본값
// 대조(엔진 읽기)에서 등록이 거부된다(조용히 빈 Guid로 바꾸지 않는다).
TEST(ScriptHostValue_InputActionFieldsWithoutIdsAreRefused) {
    SystemAllocator allocator;
    ManualScriptLogs logs;
    LogInstallScope installed(logs.logs);
    Scene scene(allocator);
    REQUIRE(scene.registered);
    TestActions actions;
    REQUIRE(scene.Install(actions, false));
    ScriptHost& host = scene.runtime.Host();

    Guid id{};
    CHECK(host.HostValueToId(ScriptHostValueKind::InputAction, 0, "Probe", id));
    CHECK(id == Guid{});
    CHECK(host.HostValueToId(ScriptHostValueKind::InputAction,
                             MakeScriptHostValue(ScriptHostValueKind::InputAction, 1), "Probe", id)
              .Error() == ErrorCode::WrongContext);
    auto empty = host.HostValueOfId(ScriptHostValueKind::InputAction, Guid{}, "Probe");
    REQUIRE(empty);
    CHECK(empty.Value() == 0);
    CHECK(host.HostValueOfId(ScriptHostValueKind::InputAction, JumpActionId, "Probe").Error() ==
          ErrorCode::WrongContext);

    StringBuilder<256> reason(allocator);
    REQUIRE(scene.Add(Program, reason));
    CHECK(!scene.runtime.RegisterClasses(*scene.linked, reason));
    const bool found = reason.View().Find("the class defaults check could not run (WrongContext)",
                                          StringComparison::CaseSensitive) != StringView::NotFound;
    if (!found) {
        FailWith("reason", reason.View());
    }

    CHECK(found);
    logs.Pump();
    CHECK(CapturedScriptLogs.Contains("has no id conversion (install its bridge)"));
}

// g5-D4: 컨테이너 원소 InputAction은 g5b까지 사유와 함께 등록 거부다(컴파일러는 저장을 받는다).
TEST(ScriptHostValue_InputActionElementsWaitForG5b) {
    SystemAllocator allocator;
    Scene scene(allocator);
    REQUIRE(scene.registered);
    TestActions actions;
    REQUIRE(scene.Install(actions));
    StringBuilder<256> reason(allocator);
    if (!scene.Add(ContainerProgram, reason, ContainerManifest)) {
        FailWith("add", reason.View());
    }

    REQUIRE(scene.linked != nullptr);
    CHECK(!scene.runtime.RegisterClasses(*scene.linked, reason));
    const bool found =
        reason.View().Find("EI5g5b", StringComparison::CaseSensitive) != StringView::NotFound;
    if (!found) {
        FailWith("reason", reason.View());
    }

    CHECK(found);
}

} // namespace script_host_value_kind_tests_file

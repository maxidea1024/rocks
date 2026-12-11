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

// 원소·키·값·struct 멤버 InputAction(23장 27.15절 g5b)을 보는 program이다. 수는 Sparks `int`
// (엔진 Int64)다.
constexpr StringView ContainerProgram = R"(struct Binds {
    var Main: InputAction;
    var Spare: InputAction?;
    var Pool: Array<InputAction>;
}

class Box : Thing {
    @save var Many: Array<InputAction> = [];
    @save var Unique: Set<InputAction> = [];
    @save var Counts: Map<InputAction, int> = [];
    @save var Named: Map<int, InputAction> = [];
    @save var Group = Binds(Main: Action("Jump"), Spare: null, Pool: []);

    fn Fill() {
        Many = [Action("Jump"), Action("Fire")];
        var picked: Set<InputAction> = [];
        _ = picked.Add(Action("Fire"));
        Unique = picked;
        var tally: Map<InputAction, int> = [];
        tally[Action("Jump")] = 3;
        Counts = tally;
        var byNumber: Map<int, InputAction> = [];
        byNumber[7] = Action("Fire");
        Named = byNumber;
        Group = Binds(Main: Action("Fire"), Spare: Action("Jump"), Pool: [Action("Fire")]);
    }

    fn FirstIsFire(): bool {
        return Many.Count == 1 && Many[0] == Action("Fire");
    }

    fn HasJump(): bool {
        return Unique.Contains(Action("Jump")) && !Unique.Contains(Action("Fire"));
    }

    fn CountOfFire(): int {
        if (let v = Counts[Action("Fire")]) {
            return v;
        }

        return -1;
    }

    fn NamedIsJump(): bool {
        if (let a = Named[8]) {
            return a == Action("Jump");
        }

        return false;
    }

    fn GroupIsBack(): bool {
        return Group.Main == Action("Jump") && Group.Spare == null && Group.Pool.Count == 2 &&
               Group.Pool[1] == Action("Jump");
    }

    fn Loaded(): bool {
        return Many.Count == 2 && Many[1] == Action("Fire") && Unique.Contains(Action("Fire")) &&
               Group.Main == Action("Fire") && Group.Spare == Action("Jump");
    }
}
)";

constexpr StringView ContainerManifest = R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Main.Binds", "id": "00000000000000000000000000000603", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Main.Box", "id": "00000000000000000000000000000602", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Binds.Main", "id": "00000000000000000000000000000621", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Binds.Spare", "id": "00000000000000000000000000000622", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Binds.Pool", "id": "00000000000000000000000000000623", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Box.Many", "id": "00000000000000000000000000000614", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Box.Unique", "id": "00000000000000000000000000000615", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Box.Counts", "id": "00000000000000000000000000000616", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Box.Named", "id": "00000000000000000000000000000617", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Box.Group", "id": "00000000000000000000000000000618", "aliases": [], "retired": false }
] })json";

constexpr TypeId BindsType{0, 0x603};
constexpr TypeId BoxType{0, 0x602};
constexpr Guid MainMemberId{0, 0x621};
constexpr Guid SpareMemberId{0, 0x622};
constexpr Guid PoolMemberId{0, 0x623};
constexpr Guid ManyFieldId{0, 0x614};
constexpr Guid UniqueFieldId{0, 0x615};
constexpr Guid CountsFieldId{0, 0x616};
constexpr Guid NamedFieldId{0, 0x617};
constexpr Guid GroupFieldId{0, 0x618};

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
    static bool FromId(void*, const Guid& id, TypeId, uint64& index) noexcept {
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

// 마지막 단계가 키인 경로다(wire는 경로를 쓰는 동안 산다).
struct KeyPath {
    explicit KeyPath(Allocator& allocator) noexcept : wire(allocator) {
    }

    PropertyPath Action(Guid field, Guid id) noexcept {
        PathKeyValue key;
        key.kind = ValueKind::Guid;
        key.guid = id;
        return Of(field, key);
    }

    PropertyPath Number(Guid field, int64 value) noexcept {
        PathKeyValue key;
        key.kind = ValueKind::Int64;
        key.signedInteger = value;
        return Of(field, key);
    }

    PropertyPath Of(Guid field, const PathKeyValue& key) noexcept {
        wire.Clear();
        if (!AppendPathKey(key, wire)) {
            platform::Fatal("test path key encoding failed");
        }

        step = PathStep{field, 0, PathSelector::Key};
        keyStep = PathKey{key.kind, wire.View()};
        return PropertyPath{Span<const PathStep>(&step, 1), Span<const PathKey>(&keyStep, 1)};
    }

    Array<uint8> wire;
    PathStep step{};
    PathKey keyStep{};
};

// steps 경로 읽기 값이 Guid expected인지다.
bool PathHoldsId(ObjectRegistry& registry, ObjectHandle object, Span<const PathStep> steps,
                 Guid expected) noexcept {
    SystemAllocator allocator;
    FieldValue value(allocator);
    if (auto read = PathRead(registry, registry.OwnerAccess(), object, PropertyPath{steps}, value);
        !read) {
        return FailWith("read", ErrorCodeName(read.Error()));
    }

    return (value.kind == ValueKind::Guid && value.guid == expected) || FailWith("id", "differs");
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
        ScriptHostValueOps ids;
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
    ScriptHostValueOps half;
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
    CHECK(CapturedScriptLogs.Contains("was not taken by host value kind"));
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
    CHECK(CapturedScriptLogs.Contains("was not taken by host value kind"));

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

// g5b: 원소·Set 원소·Map 키·Map 값·Sparks struct 멤버 InputAction은 Guid 칸이다. VM 쓰기 → 엔진
// id, 엔진 쓰기 → VM 값, 사전 밖 id 원소·키 거부와 값 유지, 그래프 왕복.
TEST(ScriptHostValue_InputActionElementsAndMembers) {
    SystemAllocator allocator;
    ManualScriptLogs logs;
    LogInstallScope installed(logs.logs);
    Scene scene(allocator);
    REQUIRE(scene.registered);
    TestActions actions;
    REQUIRE(scene.Install(actions));
    StringBuilder<256> reason(allocator);
    if (!scene.Add(ContainerProgram, reason, ContainerManifest)) {
        FailWith("add", reason.View());
    }

    REQUIRE(scene.linked != nullptr);
    if (!scene.runtime.RegisterClasses(*scene.linked, reason)) {
        FailWith("register", reason.View());
    }

    // 등록 형식: 원소·키·값·멤버가 Guid다.
    {
        auto lease = scene.types.Acquire(BoxType);
        REQUIRE(lease);
        const auto field = [&](Guid id) noexcept -> const FieldSchema* {
            const usize index = lease.Value().FieldIndex(id);
            return index == TypeLease::NoField ? nullptr : &lease.Value().Schema().fields[index];
        };
        REQUIRE(field(ManyFieldId) && field(UniqueFieldId) && field(CountsFieldId) &&
                field(NamedFieldId));
        CHECK(field(ManyFieldId)->element.kind == ValueKind::Guid);
        CHECK(field(UniqueFieldId)->element.kind == ValueKind::Guid);
        CHECK(field(CountsFieldId)->key.kind == ValueKind::Guid);
        CHECK(field(NamedFieldId)->element.kind == ValueKind::Guid);
        auto binds = scene.types.AcquireValueType(BindsType, TypeKind::Struct);
        REQUIRE(binds);
        const Span<const FieldSchema> members = binds.Value().Schema().fields;
        REQUIRE(members.Size() == 3);
        CHECK(members[0].value.kind == ValueKind::Guid);
        CHECK(members[1].value.kind == ValueKind::Guid);
        CHECK(members[2].element.kind == ValueKind::Guid);
    }

    const ObjectAccessContext access = scene.registry.OwnerAccess();
    auto made = scene.registry.NewObject<CaptionTarget>(access, BoxType, {}, {});
    REQUIRE(made);
    const ObjectHandle box = made.Value().Handle();
    const uint32 instance = scene.runtime.Session().Find(scene.runtime.Host().ToVm(box).Value());
    REQUIRE(instance != sparks::NoBytecodeIndex);
    const auto call = [&](StringView method) noexcept {
        auto called = scene.runtime.Session().Call(
            instance, *scene.linked, FunctionNamed(*scene.module, method), {}, {}, {});
        return (called && called.Value().outcome == sparks::VmOutcome::Returned) ||
               FailWith("call", method);
    };
    const auto returned = [&]() noexcept {
        return scene.runtime.Session().Execution().ReturnedSlots()[0];
    };
    KeyPath path(allocator);
    FieldValue value(allocator);

    // 캡처 초기값: struct 멤버 Main은 Jump id, Spare는 빈 Guid.
    {
        const PathStep main[] = {PathStep{GroupFieldId}, PathStep{MainMemberId}};
        const PathStep spare[] = {PathStep{GroupFieldId}, PathStep{SpareMemberId}};
        CHECK(PathHoldsId(scene.registry, box, main, JumpActionId));
        CHECK(PathHoldsId(scene.registry, box, spare, Guid{}));
    }

    // VM 쓰기 → 엔진 id.
    REQUIRE(call("Box.Fill"));
    scene.runtime.FlushFieldWrites();
    {
        const PathStep many1[] = {PathStep{ManyFieldId, 1, PathSelector::Index}};
        CHECK(PathHoldsId(scene.registry, box, many1, FireActionId));
        Array<FieldValue> keys(allocator);
        const PathStep unique{UniqueFieldId};
        REQUIRE(PathReadKeys(scene.registry, access, box,
                             PropertyPath{Span<const PathStep>(&unique, 1)}, keys));
        REQUIRE(keys.Size() == 1);
        CHECK(keys[0].kind == ValueKind::Guid && keys[0].guid == FireActionId);
        REQUIRE(
            PathRead(scene.registry, access, box, path.Action(CountsFieldId, JumpActionId), value));
        CHECK(value.signedInteger == 3);
        REQUIRE(PathRead(scene.registry, access, box, path.Number(NamedFieldId, 7), value));
        CHECK(value.kind == ValueKind::Guid && value.guid == FireActionId);
        const PathStep main[] = {PathStep{GroupFieldId}, PathStep{MainMemberId}};
        const PathStep spare[] = {PathStep{GroupFieldId}, PathStep{SpareMemberId}};
        const PathStep pool0[] = {PathStep{GroupFieldId},
                                  PathStep{PoolMemberId, 0, PathSelector::Index}};
        CHECK(PathHoldsId(scene.registry, box, main, FireActionId));
        CHECK(PathHoldsId(scene.registry, box, spare, JumpActionId));
        CHECK(PathHoldsId(scene.registry, box, pool0, FireActionId));
    }

    // 그래프 왕복(엔진 쓰기 전 — VM이 쓴 값): 로드된 사본의 VM 값이 같다.
    {
        auto bytes = SaveObjectGraph(allocator, scene.registry, access, box);
        REQUIRE(bytes);
        auto loaded =
            LoadObjectGraph(allocator, scene.registry, scene.types, access, bytes.Value().View());
        REQUIRE(loaded);
        const ObjectHandle copy = loaded.Value().Handle();
        const uint32 copied = scene.runtime.Session().Find(scene.runtime.Host().ToVm(copy).Value());
        REQUIRE(copied != sparks::NoBytecodeIndex);
        CHECK(scene.CallOn(copied, "Box.Loaded"));
    }

    // 엔진 쓰기 → VM 값: Array 원소 지우기, Set 원소·Map 키·Map 값 넣기, struct 멤버 쓰기.
    {
        const PathStep many0[] = {PathStep{ManyFieldId, 0, PathSelector::Index}};
        REQUIRE(PathRemoveElement(scene.registry, access, box, PropertyPath{many0}));
        REQUIRE(
            PathInsertKey(scene.registry, access, box, path.Action(UniqueFieldId, JumpActionId)));
        REQUIRE(
            PathEraseKey(scene.registry, access, box, path.Action(UniqueFieldId, FireActionId)));
        FieldValue count(allocator);
        count.kind = ValueKind::Int64;
        count.signedInteger = 9;
        REQUIRE(PathWrite(scene.registry, access, box, path.Action(CountsFieldId, FireActionId),
                          count));
        FieldValue jump(allocator);
        jump.kind = ValueKind::Guid;
        jump.guid = JumpActionId;
        REQUIRE(PathWrite(scene.registry, access, box, path.Number(NamedFieldId, 8), jump));
        const PathStep main[] = {PathStep{GroupFieldId}, PathStep{MainMemberId}};
        const PathStep spare[] = {PathStep{GroupFieldId}, PathStep{SpareMemberId}};
        const PathStep poolEnd[] = {PathStep{GroupFieldId},
                                    PathStep{PoolMemberId, 1, PathSelector::Index}};
        REQUIRE(PathWrite(scene.registry, access, box, PropertyPath{main}, jump));
        FieldValue none(allocator);
        none.kind = ValueKind::Guid;
        REQUIRE(PathWrite(scene.registry, access, box, PropertyPath{spare}, none));
        REQUIRE(PathInsertElement(scene.registry, access, box, PropertyPath{poolEnd}, &jump));
    }

    CHECK(call("Box.FirstIsFire") && returned() == 1);
    CHECK(call("Box.HasJump") && returned() == 1);
    CHECK(call("Box.CountOfFire") && returned() == 9);
    CHECK(call("Box.NamedIsJump") && returned() == 1);
    CHECK(call("Box.GroupIsBack") && returned() == 1);

    // 사전 밖 id: 원소·키·값·멤버 쓰기 거부와 값 유지.
    {
        FieldValue unknown(allocator);
        unknown.kind = ValueKind::Guid;
        unknown.guid = UnknownActionId;
        const PathStep many0[] = {PathStep{ManyFieldId, 0, PathSelector::Index}};
        CHECK(!PathWrite(scene.registry, access, box, PropertyPath{many0}, unknown));
        CHECK(!PathInsertKey(scene.registry, access, box,
                             path.Action(UniqueFieldId, UnknownActionId)));
        CHECK(!PathWrite(scene.registry, access, box, path.Number(NamedFieldId, 8), unknown));
        const PathStep main[] = {PathStep{GroupFieldId}, PathStep{MainMemberId}};
        CHECK(!PathWrite(scene.registry, access, box, PropertyPath{main}, unknown));
        CHECK(PathHoldsId(scene.registry, box, many0, FireActionId));
        CHECK(PathHoldsId(scene.registry, box, main, JumpActionId));
        CHECK(call("Box.HasJump") && returned() == 1);
        CHECK(call("Box.NamedIsJump") && returned() == 1);
        logs.Pump();
        CHECK(CapturedScriptLogs.Contains("was not taken by host value kind"));
    }

    // 빈 id: `InputAction?` 자리(Spare)는 없음이고, `InputAction` 자리(배열 원소·Map 값·Main)는
    // 거부와 값 유지다(25장 29.7절 a2-D5 — VM의 null 아님 불변식).
    {
        FieldValue empty(allocator);
        empty.kind = ValueKind::Guid;
        const PathStep many0[] = {PathStep{ManyFieldId, 0, PathSelector::Index}};
        const PathStep main[] = {PathStep{GroupFieldId}, PathStep{MainMemberId}};
        const PathStep spare[] = {PathStep{GroupFieldId}, PathStep{SpareMemberId}};
        CHECK(!PathWrite(scene.registry, access, box, PropertyPath{many0}, empty));
        CHECK(!PathWrite(scene.registry, access, box, path.Number(NamedFieldId, 8), empty));
        CHECK(!PathWrite(scene.registry, access, box, PropertyPath{main}, empty));
        CHECK(PathWrite(scene.registry, access, box, PropertyPath{spare}, empty));
        CHECK(PathHoldsId(scene.registry, box, many0, FireActionId));
        CHECK(PathHoldsId(scene.registry, box, main, JumpActionId));
        CHECK(call("Box.NamedIsJump") && returned() == 1);
        logs.Pump();
        CHECK(CapturedScriptLogs.Contains("is empty, but the Sparks value is not optional"));
    }

    made.Value().Reset();
    REQUIRE(scene.registry.Shutdown(access));
    scene.runtime.Session().DetachAll();
    REQUIRE(scene.runtime.UnregisterClasses());
}

} // namespace script_host_value_kind_tests_file

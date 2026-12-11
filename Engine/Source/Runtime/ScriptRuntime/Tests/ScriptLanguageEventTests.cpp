#include <ReflectionTestFixtures/ScriptTextFixture.generated.h>
#include <ReflectionTestFixtures/ReflectionTestFixtures.module.generated.h>
#include <Base/InitializerList.h>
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

// ScriptRuntime EI5c3a 시험이다(Docs/Design/ScriptRuntime/20-EI5c.ko.md 24.8절 c3-D3): 언어 이벤트
// 공급자의 등록 규칙, 안정 ID 없는 Event 참조의 이름 묶기(값·같은 묶음·공급자 거부·공급자 없음
// 문구), 연결 통지가 공급자로 가는지(구독자 handle·정규 key·원천 변경·Detach 짝), 공급자 key로 낸
// PostNativeTo 전달을 본다. 시험 공급자는 `Action(...)`을 이름 표 번호 host 값으로, phase 이벤트를
// 값 번호(Started 1, Completed 4)로 묶는다.
using namespace rocks;
using namespace rocks::test::script_runtime;
using reflection_fixture::CaptionTarget;
namespace script_language_event_tests_file {

namespace {

constexpr usize SchemaBytes = 1024;

constexpr StringView SchemaText =
    R"({ "format": 1, "package": "Rocks", "module": "Fixture", "types": [
{ "name": "Actor", "id": @{CaptionTarget}, "kind": "object", "scriptExtensible": true }
] })";

constexpr StringView Program = R"(class Pad : Actor {
    var Jump: InputAction = Action("Jump");
    var Starts = 0;
    var Ends = 0;

    on Jump.Started() {
        Starts = Starts + 1;
    }

    on Jump.Completed() {
        Ends = Ends + 1;
    }

    fn Tally(): int {
        return Starts * 10 + Ends;
    }

    fn Retarget() {
        Jump = Action("Fire");
    }
}
)";

constexpr StringView Manifest = R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Main.Pad", "id": "00000000000000000000000000000d01", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Pad.Jump", "id": "00000000000000000000000000000d11", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Pad.Starts", "id": "00000000000000000000000000000d12", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Pad.Ends", "id": "00000000000000000000000000000d13", "aliases": [], "retired": false }
] })json";

constexpr TypeId PadType{0, 0xd01};

constexpr StringView ActionNames[] = {"Jump", "Fire"};
constexpr uint64 JumpIndex = 1;
constexpr uint64 FireIndex = 2;

// phase 값 번호다(시험 공급자가 정한다).
constexpr uint64 StartedValue = 1;
constexpr uint64 CompletedValue = 4;
constexpr usize PhaseSlots = 8;

struct TestActions {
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

    static sparks::VmFaultKind Make(void*, uint64 value, sparks::VmHostCall& call) noexcept {
        if (call.Refs().Size() < 1) {
            return sparks::VmFaultKind::ContractViolation;
        }

        call.Refs()[0] = MakeScriptHostValue(ScriptHostValueKind::InputAction, value);
        return sparks::VmFaultKind::None;
    }

    static bool Alive(void*, uint64 index) noexcept {
        return index == JumpIndex || index == FireIndex;
    }
};

// 연결 통지를 세고 마지막 연결의 발행자·구독자·key를 남기는 시험 phase 공급자다.
struct TestPhases {
    uint32 binds = 0;
    uint32 connects = 0;
    uint32 disconnects = 0;
    int32 live[PhaseSlots] = {};
    uint64 lastPublisher = 0;
    uint64 lastSubscriber = 0;
    sparks::VmEventKey keys[PhaseSlots] = {};

    static Result<uint64> Bind(void* context, StringView name, StringView descriptor,
                               StringBuilderBase& reason) noexcept {
        ++static_cast<TestPhases*>(context)->binds;
        if (descriptor != "x>void") {
            reason.AppendFormat("test phase descriptor '{}' is not 'x>void'", descriptor);
            return Result<uint64>::Failure(ErrorCode::InvalidArgument);
        }

        return Result<uint64>::Success(name == "InputAction.Started" ? StartedValue
                                                                     : CompletedValue);
    }

    static Result<void> Connect(void* context, uint64 value, uint64 publisher, uint64 subscriber,
                                const sparks::VmEventKey& key) noexcept {
        auto& phases = *static_cast<TestPhases*>(context);
        ++phases.connects;
        ++phases.live[value];
        phases.lastPublisher = publisher;
        phases.lastSubscriber = subscriber;
        phases.keys[value] = key;
        return Result<void>::Success();
    }

    static void Disconnect(void* context, uint64 value, uint64, uint64) noexcept {
        auto& phases = *static_cast<TestPhases*>(context);
        ++phases.disconnects;
        --phases.live[value];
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
          registry(allocator, types, {0x4c45, 1}), schema(allocator), compiled(allocator),
          runtime(allocator, registry, registry.OwnerAccess()), detach{runtime.Session()} {
        registered = registered && ExpandSchema(types, {}, SchemaText, schema);
    }

    bool InstallActions() noexcept {
        const ScriptLiteralProvider provider{"InputAction", &actions, &TestActions::Bind,
                                             &TestActions::Make};
        return runtime.RegisterLiteralProvider(provider).IsOk() &&
               runtime
                   .RegisterHostValueKind(ScriptHostValueKind::InputAction, &TestActions::Alive,
                                          &actions)
                   .IsOk();
    }

    bool InstallPhases() noexcept {
        for (const StringView name :
             {StringView("InputAction.Started"), StringView("InputAction.Completed")}) {
            const ScriptLanguageEvent event{name, &phases, &TestPhases::Bind, &TestPhases::Connect,
                                            &TestPhases::Disconnect};
            if (!runtime.RegisterLanguageEvent(event)) {
                return false;
            }
        }

        return true;
    }

    bool Add(StringBuilderBase& reason) noexcept {
        module = compiled.Build(schema.View(), Program, "Main.spark", Manifest);
        if (module == nullptr) {
            reason.Append(compiled.FirstDiagnostic());
            return false;
        }

        auto added = runtime.AddModule(*module, reason);
        linked = added ? added.Value() : nullptr;
        return linked != nullptr;
    }

    TypeRegistry types;
    ModuleRegistration registration;
    bool registered;
    ObjectRegistry registry;
    StringBuilder<SchemaBytes> schema;
    Compiled compiled;
    // 공급자는 runtime보다 오래 산다(떼기의 해제 통지가 runtime 소멸 전에 온다).
    TestActions actions;
    TestPhases phases;
    ScriptRuntime runtime;
    DetachAtExit detach;
    const sparks::BytecodeModule* module = nullptr;
    const sparks::VmLinkedModule* linked = nullptr;
};

bool Mentions(StringView text, StringView fragment) noexcept {
    return text.Find(fragment, StringComparison::CaseSensitive) != StringView::NotFound
               ? true
               : FailWith("reason", text);
}

ScriptLanguageEvent EventNamed(StringView name, TestPhases& phases) noexcept {
    return ScriptLanguageEvent{name, &phases, &TestPhases::Bind, &TestPhases::Connect,
                               &TestPhases::Disconnect};
}

} // namespace

// 등록 규칙: 이름 없음·함수 null InvalidArgument, 같은 이름 AlreadyExists, 상한 CapacityExceeded,
// 모듈을 더한 뒤 WrongContext. 공급자 없는 phase 이벤트는 링크가 단계 문구로 거부한다.
TEST(ScriptLanguageEvent_RegistrationRules) {
    SystemAllocator allocator;
    {
        Scene scene(allocator);
        REQUIRE(scene.registered);
        TestPhases& phases = scene.phases;
        CHECK(scene.runtime.RegisterLanguageEvent(EventNamed("", phases)).Error() ==
              ErrorCode::InvalidArgument);
        ScriptLanguageEvent broken = EventNamed("Broken.Event", phases);
        broken.disconnect = nullptr;
        CHECK(scene.runtime.RegisterLanguageEvent(broken).Error() == ErrorCode::InvalidArgument);
        REQUIRE(scene.runtime.RegisterLanguageEvent(EventNamed("InputAction.Started", phases)));
        CHECK(scene.runtime.RegisterLanguageEvent(EventNamed("InputAction.Started", phases))
                  .Error() == ErrorCode::AlreadyExists);
        StringBuilder<64> name(allocator);
        for (usize at = 1; at < ScriptHost::MaxLanguageEvents; ++at) {
            name.Clear();
            name.AppendFormat("Filler.Event{}", at);
            REQUIRE(scene.runtime.RegisterLanguageEvent(EventNamed(name.View(), phases)));
        }

        CHECK(scene.runtime.RegisterLanguageEvent(EventNamed("Filler.Last", phases)).Error() ==
              ErrorCode::CapacityExceeded);
    }

    // 공급자 없음: phase 이벤트 참조의 링크 거부 문구, 모듈 뒤 등록 WrongContext.
    Scene scene(allocator);
    REQUIRE(scene.registered);
    REQUIRE(scene.InstallActions());
    StringBuilder<512> reason(allocator);
    CHECK(!scene.Add(reason));
    CHECK(Mentions(reason.View(), "no language event provider for 'InputAction."));
    CHECK(Mentions(reason.View(), "(registered by the ScriptInput bridge)"));

    Scene ready(allocator);
    REQUIRE(ready.registered);
    REQUIRE(ready.InstallActions());
    REQUIRE(ready.InstallPhases());
    reason.Clear();
    if (!ready.Add(reason)) {
        FailWith("add", reason.View());
    }

    REQUIRE(ready.linked != nullptr);
    CHECK(ready.runtime.RegisterLanguageEvent(EventNamed("InputAction.Ongoing", ready.phases))
              .Error() == ErrorCode::WrongContext);
}

// 묶기: 이름으로 공급자 값을 정하고 같은 이름은 묶음 하나다. 공급자의 서술자 거부는 그 사유다.
// 안정 ID 없는 그 밖 이름은 지금 문구 그대로다.
TEST(ScriptLanguageEvent_BindByName) {
    SystemAllocator allocator;
    Scene scene(allocator);
    REQUIRE(scene.registered);
    REQUIRE(scene.InstallActions());
    REQUIRE(scene.InstallPhases());
    sparks::VmBindRequest request;
    request.kind = sparks::BytecodeRefKind::Event;
    request.name = "InputAction.Started";
    request.descriptor = "x>void";
    StringBuilder<256> reason(allocator);
    auto first = scene.runtime.Host().Bind(request, reason);
    auto second = scene.runtime.Host().Bind(request, reason);
    REQUIRE(first);
    REQUIRE(second);
    CHECK(first.Value().id == second.Value().id);
    CHECK(first.Value().eventKey.path.IsEmpty());
    CHECK(first.Value().eventKey.name == "InputAction.Started");
    request.name = "InputAction.Completed";
    auto other = scene.runtime.Host().Bind(request, reason);
    REQUIRE(other);
    CHECK(other.Value().id != first.Value().id);

    request.descriptor = "x,i32>void";
    reason.Clear();
    auto refused = scene.runtime.Host().Bind(request, reason);
    REQUIRE(!refused);
    CHECK(refused.Error() == ErrorCode::InvalidArgument);
    CHECK(Mentions(reason.View(), "test phase descriptor 'x,i32>void' is not 'x>void'"));

    request.name = "Door.Opened";
    request.descriptor = "x>void";
    reason.Clear();
    auto unknown = scene.runtime.Host().Bind(request, reason);
    REQUIRE(!unknown);
    CHECK(Mentions(reason.View(), "'Door.Opened': the engine event has no stable ID"));
}

// 연결 통지는 공급자로 간다: handler마다 한 쌍(구독자 handle·액션 host 값·정규 key), 원천이
// 바뀌면 옛 발행자 해제·새 발행자 연결, Detach가 남은 짝을 맞춘다. 공급자 key로 낸 PostNativeTo가
// 그 handler를 부른다.
TEST(ScriptLanguageEvent_ConnectionsReachProvider) {
    SystemAllocator allocator;
    Scene scene(allocator);
    REQUIRE(scene.registered);
    REQUIRE(scene.InstallActions());
    REQUIRE(scene.InstallPhases());
    StringBuilder<256> reason(allocator);
    if (!scene.Add(reason)) {
        FailWith("add", reason.View());
    }

    REQUIRE(scene.linked != nullptr);
    if (!scene.runtime.RegisterClasses(*scene.linked, reason)) {
        FailWith("register", reason.View());
    }

    const ObjectAccessContext access = scene.registry.OwnerAccess();
    auto made = scene.registry.NewObject<CaptionTarget>(access, PadType, {}, {});
    REQUIRE(made);
    const uint64 handle = scene.runtime.Host().ToVm(made.Value().Handle()).Value();
    sparks::VmSession& session = scene.runtime.Session();
    const uint32 instance = session.Find(handle);
    REQUIRE(instance != sparks::NoBytecodeIndex);
    REQUIRE(session.RunHook(instance, sparks::BytecodeHookKind::Enable, {}, {}));
    TestPhases& phases = scene.phases;
    const uint64 jump = MakeScriptHostValue(ScriptHostValueKind::InputAction, JumpIndex);
    const uint64 fire = MakeScriptHostValue(ScriptHostValueKind::InputAction, FireIndex);
    CHECK(phases.connects == 2);
    CHECK(phases.live[StartedValue] == 1 && phases.live[CompletedValue] == 1);
    CHECK(phases.lastPublisher == jump);
    CHECK(phases.lastSubscriber == handle);
    CHECK(phases.keys[StartedValue].name == "InputAction.Started");

    const auto tally = [&]() noexcept -> int64 {
        auto called = session.Call(instance, *scene.linked,
                                   FunctionNamed(*scene.module, "Pad.Tally"), {}, {}, {});
        if (!called || called.Value().outcome != sparks::VmOutcome::Returned) {
            FailWith("call", "Pad.Tally");
            return -1;
        }

        return static_cast<int64>(session.Execution().ReturnedSlots()[0]);
    };

    // 공급자 key로 그 구독자에게 낸다(다음 OpenPhase에 전달).
    REQUIRE(session.PostNativeTo(handle, jump, phases.keys[StartedValue], {}, {}, {}));
    REQUIRE(session.PostNativeTo(handle, jump, phases.keys[CompletedValue], {}, {}, {}));
    REQUIRE(session.OpenPhase());
    CHECK(tally() == 11);
    // 다른 발행자(Fire)의 발행은 이 handler에 가지 않는다.
    REQUIRE(session.PostNativeTo(handle, fire, phases.keys[StartedValue], {}, {}, {}));
    REQUIRE(session.OpenPhase());
    CHECK(tally() == 11);

    // 원천 변경: Jump → Fire면 옛 연결 해제·새 연결.
    auto retargeted = session.Call(instance, *scene.linked,
                                   FunctionNamed(*scene.module, "Pad.Retarget"), {}, {}, {});
    REQUIRE(retargeted);
    CHECK(phases.connects == 4 && phases.disconnects == 2);
    CHECK(phases.lastPublisher == fire);
    REQUIRE(session.PostNativeTo(handle, fire, phases.keys[StartedValue], {}, {}, {}));
    REQUIRE(session.OpenPhase());
    CHECK(tally() == 21);

    // 정리: 객체·Registry 닫기 → instance 떼기(남은 연결 해제) → 클래스 해제.
    made.Value().Reset();
    REQUIRE(scene.registry.Shutdown(access));
    session.DetachAll();
    CHECK(phases.connects == phases.disconnects);
    CHECK(phases.live[StartedValue] == 0 && phases.live[CompletedValue] == 0);
    REQUIRE(scene.runtime.UnregisterClasses());
}

} // namespace script_language_event_tests_file

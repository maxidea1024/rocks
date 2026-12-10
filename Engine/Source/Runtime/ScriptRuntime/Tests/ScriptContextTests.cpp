#include <ReflectionTestFixtures/MathFixture.generated.h>
#include <ReflectionTestFixtures/ReflectionTestFixtures.module.generated.h>
#include <ReflectionTestFixtures/ScriptEventFixture.generated.h>
#include <Core/Diagnostics/LogSystem.h>
#include <Core/Error.h>
#include <Core/Memory/SystemAllocator.h>
#include <Object/ModuleRegistration.h>
#include <Object/ObjectRegistry.h>
#include <Object/PropertyPath.h>
#include <ScriptRuntime/ScriptHost.h>
#include <ScriptRuntime/ScriptRuntime.h>
#include <SparksVm/Vm.h>
#include <TestSupport/Test.h>
#include "ScriptRuntimeTestSupport.h"

// 문맥 이름의 host 묶기 시험이다(Docs/Design/ScriptRuntime/15-EI3f.ko.md 19.1절 f1). World 없는
// runtime: `World` 문맥을 쓰는 프로그램도 링크되고, 문맥을 두지 않으면 `on World.X` 연결이 없고
// `World`를 값으로 읽는 함수는 ContractViolation fault다(원인 Error 하나). 문맥을 두면 값 읽기가
// 그 객체이고 그 이벤트가 다음 단계에 온다. 아직 없는 문맥 종류는 원인과 함께 거부한다.
using namespace rocks;
using namespace rocks::test::script_runtime;
using reflection_fixture::EventBeacon;
using reflection_fixture::MathTarget;
namespace script_context_tests_file {

namespace {

constexpr usize SchemaBytes = 1024;

// Actor는 MathTarget이고 World는 EventBeacon이다(GameStarted는 인자 없는 pinged).
constexpr StringView SchemaText =
    R"({ "format": 1, "package": "Rocks", "module": "Fixture", "types": [
{ "name": "Actor", "id": @{MathTarget}, "kind": "object", "scriptExtensible": true },
{ "name": "World", "id": @{EventBeacon}, "kind": "object", "events": [
  { "name": "GameStarted", "id": @{EventBeacon.pinged} } ] }
] })";

constexpr StringView Program = R"(class Peeker : Actor {
    var Seen: int = 0;
    var Last: World? = null;

    fn Peek() { Last = World; }

    on World.GameStarted() { Seen = Seen + 1; }
}
)";

constexpr StringView Manifest = R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Main.Peeker", "id": "0000000000000000000000000000073a", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Peeker.Seen", "id": "0000000000000000000000000000083b", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Peeker.Last", "id": "0000000000000000000000000000083c", "aliases": [], "retired": false }
] })json";

constexpr TypeId PeekerType{0, 0x73a};
constexpr Guid SeenId{0, 0x83b};
constexpr Guid LastId{0, 0x83c};
constexpr StringView MissingContext = "The 'World' context is not set";

struct Bench {
    explicit Bench(Allocator& allocator) noexcept
        : memory(allocator), types(allocator), registration(types, allocator), schema(allocator),
          compiled(allocator), registry(allocator, types, {0x5358, 3}),
          access(registry.OwnerAccess()), runtime(allocator, registry, access), reason(allocator) {
    }

    bool Start() noexcept {
        if (!generated::ReflectionTestFixtures::RegisterModuleTypes(registration) ||
            !ExpandSchema(types, Span<const NamedTypeId>(), SchemaText, schema)) {
            return FailWith("schema", schema.View());
        }

        module = compiled.Build(schema.View(), Program, "Main.spark", Manifest);
        if (module == nullptr) {
            return FailWith("compile", compiled.FirstDiagnostic());
        }

        auto added = runtime.AddModule(*module, reason);
        if (!added) {
            return FailWith("link", reason.View());
        }

        linked = added.Value();
        return runtime.RegisterClasses(*linked, reason) || FailWith("register", reason.View());
    }

    bool Lifecycle(ObjectHandle object, ExternalLifecycleHook hook) noexcept {
        auto lease = types.Acquire(PeekerType);
        if (!lease) {
            return false;
        }

        const RuntimeExternalInstanceOps& ops = lease.Value().Ops().externalInstance;
        ExternalLifecycleCall call;
        call.hook = hook;
        call.frameIndex = 1;
        call.spawning = true;
        call.fresh = hook == ExternalLifecycleHook::Awake;
        auto ran = ops.lifecycle(ops, object, call);
        return (ran && ran.Value() == ExternalLifecycleOutcome::Done) ||
               FailWith("lifecycle",
                        ran ? StringView("not done") : StringView(ErrorCodeName(ran.Error())));
    }

    // Awake·Enable까지 마친 Peeker다(Enable이 `on World.GameStarted` 연결을 맺는다).
    ObjectHandle MakePeeker() noexcept {
        auto made = registry.NewObject<MathTarget>(access, PeekerType, {}, {});
        if (!made) {
            return ObjectHandle{};
        }

        const ObjectHandle handle = made.Value().Handle();
        return Lifecycle(handle, ExternalLifecycleHook::Awake) &&
                       Lifecycle(handle, ExternalLifecycleHook::Enable)
                   ? handle
                   : ObjectHandle{};
    }

    // peeker의 Peek를 부르고 결과를 돌려준다.
    sparks::VmCallResult Peek(ObjectHandle peeker) noexcept {
        const uint32 instance = runtime.Session().Find(runtime.Host().ToVm(peeker).Value());
        auto called = runtime.Session().Call(
            instance, *linked, FunctionNamed(*module, "Peeker.Peek"), Span<const uint64>(),
            Span<const uint64>(), Span<sparks::VmBuffer* const>());
        if (!called) {
            FailWith("call", ErrorCodeName(called.Error()));
            sparks::VmCallResult failed;
            failed.outcome = sparks::VmOutcome::Ended;
            return failed;
        }

        return called.Value();
    }

    bool Read(ObjectHandle object, Guid field, FieldValue& value) noexcept {
        const PathStep step{field};
        return static_cast<bool>(PathRead(registry, access, object,
                                          PropertyPath{Span<const PathStep>(&step, 1)}, value));
    }

    int64 Seen(ObjectHandle peeker) noexcept {
        FieldValue value(memory);
        return Read(peeker, SeenId, value) ? value.signedInteger : -1;
    }

    ObjectHandle Last(ObjectHandle peeker) noexcept {
        FieldValue value(memory);
        return Read(peeker, LastId, value) ? value.reference : ObjectHandle{};
    }

    bool Finish() noexcept {
        return registry.Shutdown(access) && runtime.UnregisterClasses();
    }

    Allocator& memory;
    TypeRegistry types;
    ModuleRegistration registration;
    StringBuilder<SchemaBytes> schema;
    Compiled compiled;
    const sparks::BytecodeModule* module = nullptr;
    ObjectRegistry registry;
    ObjectAccessContext access;
    ScriptRuntime runtime;
    StringBuilder<256> reason;
    const sparks::VmLinkedModule* linked = nullptr;
};

} // namespace

// 문맥 없는 runtime: 링크는 되고, 연결은 원천이 없으며, 값 읽기는 fault(원인 Error 하나)다. 문맥을
// 두면 값 읽기가 그 객체이고, 그 뒤 맺은 연결은 실행 밖 발행을 다음 단계에 받는다.
TEST(ScriptContext_WorldUnsetFaultsAndSetBinds) {
    ManualScriptLogs logs;
    LogInstallScope installed(logs.logs);
    SystemAllocator allocator;
    {
        Bench bench(allocator);
        REQUIRE(bench.Start());
        {
            CHECK(bench.runtime.Host().Context(ScriptContextKind::World).IsNull());
            const ObjectHandle early = bench.MakePeeker();
            REQUIRE(!early.IsNull());
            const sparks::VmCallResult faulted = bench.Peek(early);
            CHECK(faulted.outcome == sparks::VmOutcome::Faulted);
            CHECK(faulted.fault.kind == sparks::VmFaultKind::ContractViolation);
            logs.Pump();
            CHECK(CapturedScriptLogs.Contains(MissingContext));
            uint32 reports = 0;
            for (uint32 index = 0; index < CapturedScriptLogs.count; ++index) {
                if (StringView(CapturedScriptLogs.messages[index])
                        .Find(MissingContext, StringComparison::CaseSensitive) !=
                    StringView::NotFound) {
                    ++reports;
                }
            }

            CHECK(reports == 1);

            auto beacon = bench.registry.NewObject<EventBeacon>(bench.access,
                                                                TypeIdOf<EventBeacon>(), {}, {});
            REQUIRE(beacon);
            const ObjectHandle world = beacon.Value().Handle();
            REQUIRE(bench.runtime.Host().SetContext(ScriptContextKind::World, world));
            const ObjectHandle late = bench.MakePeeker();
            REQUIRE(!late.IsNull());
            CHECK(bench.Peek(late).outcome == sparks::VmOutcome::Returned);
            CHECK(bench.Last(late) == world);

            // 실행 밖 발행은 다음 단계에 한 번 온다. 문맥 없이 맺은 early 연결은 원천이 없다.
            {
                auto borrow = bench.registry.Resolve<EventBeacon>(bench.access, world);
                REQUIRE(borrow);
                REQUIRE(borrow.Value().Get());
                borrow.Value().Get().Value()->pinged.Broadcast(
                    EventContext{bench.registry, bench.access, world});
            }

            REQUIRE(bench.runtime.OpenStage());
            CHECK(bench.Seen(late) == 1);
            CHECK(bench.Seen(early) == 0);
            REQUIRE(bench.runtime.Host().SetContext(ScriptContextKind::World, ObjectHandle{}));
        }

        REQUIRE(bench.Finish());
    }
}

// 아직 없는 문맥 종류는 링크 묶기가 원인과 함께 거부한다(f1-D1).
TEST(ScriptContext_UnknownKindRefused) {
    SystemAllocator allocator;
    TypeRegistry types(allocator);
    {
        ObjectRegistry registry(allocator, types, {0x5358, 4});
        const ObjectAccessContext access = registry.OwnerAccess();
        ScriptHost host(allocator, registry, access);
        StringBuilder<256> reason(allocator);
        sparks::VmBindRequest request;
        request.kind = sparks::BytecodeRefKind::Context;
        request.name = "World";
        auto world = host.Bind(request, reason);
        REQUIRE(world);
        CHECK(world.Value().slots == 1);

        request.name = "Time";
        auto time = host.Bind(request, reason);
        CHECK(!time && time.Error() == ErrorCode::Unsupported);
        CHECK(reason.View().Find("the context is not available yet",
                                 StringComparison::CaseSensitive) != StringView::NotFound);
        REQUIRE(registry.Shutdown(access));
    }

    REQUIRE(types.Shutdown());
}

} // namespace script_context_tests_file

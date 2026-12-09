#include <ReflectionTestFixtures/MathFixture.generated.h>
#include <ReflectionTestFixtures/ReflectionTestFixtures.module.generated.h>
#include <ReflectionTestFixtures/ScriptComputedFixture.generated.h>
#include <Core/Error.h>
#include <Core/Memory/SystemAllocator.h>
#include <Object/FieldNotifications.h>
#include <Object/ModuleRegistration.h>
#include <Object/ObjectRegistry.h>
#include <Object/PropertyPath.h>
#include <ScriptRuntime/ScriptHost.h>
#include <ScriptRuntime/ScriptRuntime.h>
#include <SparksVm/Vm.h>
#include <TestSupport/Test.h>
#include "ScriptRuntimeTestSupport.h"

// ScriptRuntime EI3e1a(Docs/Design/ScriptRuntime/14-EI3e.ko.md 18절)의 시험이다: 엔진 필드·계산
// 속성의 `on X.F.Changed`가 CN 구독으로 이어지고, 다음 스크립트 단계 시작에 값 기준으로 판정된다
// (같은 값·A→B→A는 없음, 두 번 쓰기는 한 번). 원천 바꾸기의 구독 이동, 비활성 발행자의 사본만
// 갱신, 발행자 파괴 뒤 연결 정리, 통지 대상이 아닌 필드 감시의 링크 거부를 본다.
using namespace rocks;
using namespace rocks::test::script_runtime;
using reflection_fixture::ComputedTarget;
using reflection_fixture::MathTarget;
namespace script_changed_tests_file {

namespace {

constexpr usize SchemaBytes = 2048;

// Actor는 MathTarget(Notify 필드 offset·ratio, 통지하지 않는 fixed)이고 Ranked는 ComputedTarget의
// 통지 대상 계산 속성 Rank다.
constexpr StringView SchemaText =
    R"({ "format": 1, "package": "Rocks", "module": "Fixture", "types": [
{ "name": "Actor", "id": @{MathTarget}, "kind": "object", "scriptExtensible": true, "fields": [
  { "name": "Offset", "id": @{MathTarget.offset}, "type": "vec3", "access": "readWrite", "changed": true },
  { "name": "Ratio", "id": @{MathTarget.ratio}, "type": "float32", "access": "readWrite", "changed": true },
  { "name": "Fixed", "id": @{MathTarget.fixed}, "type": "vec3", "access": "read", "changed": true } ] },
{ "name": "Ranked", "id": @{ComputedTarget}, "kind": "object", "fields": [
  { "name": "Rank", "computed": true, "getter": @{ComputedTarget:Rank}, "type": "int32", "access": "read", "changed": true } ] }
] })";

// Hits 자리: Target.Offset 1, Target.Ratio 100, Box.Rank 10000, 자기 Offset 1000000.
constexpr StringView Program = R"(class Watcher : Actor {
    var Hits: int = 0;
    var Target: Actor? = null;
    var Box: Ranked? = null;

    fn Watch(who: Actor?) { Target = who; }
    fn WatchBox(what: Ranked?) { Box = what; }
    fn Bump() { Offset.X = Offset.X + 1.0; }
    fn Keep() { Offset.X = Offset.X; }

    on Target.Offset.Changed() { Hits = Hits + 1; }
    on Target.Ratio.Changed() { Hits = Hits + 100; }
    on Box.Rank.Changed() { Hits = Hits + 10000; }
    on Offset.Changed() { Hits = Hits + 1000000; }
}
)";

// 통지 대상이 아닌 엔진 필드(fixed)를 감시한다 — 링크가 거부한다.
constexpr StringView BadProgram = R"(class Strict : Actor {
    var Target: Actor? = null;

    on Target.Fixed.Changed() { }
}
)";

constexpr StringView Manifest = R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Main.Watcher", "id": "00000000000000000000000000000731", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Watcher.Hits", "id": "00000000000000000000000000000831", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Watcher.Target", "id": "00000000000000000000000000000832", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Watcher.Box", "id": "00000000000000000000000000000833", "aliases": [], "retired": false }
] })json";

constexpr StringView BadManifest = R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Main.Strict", "id": "00000000000000000000000000000732", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Strict.Target", "id": "00000000000000000000000000000834", "aliases": [], "retired": false }
] })json";

constexpr TypeId WatcherType{0, 0x731};
constexpr Guid HitsId{0, 0x831};

struct Scene {
    explicit Scene(Allocator& allocator) noexcept
        : types(allocator), registration(types, allocator), schema(allocator), compiled(allocator) {
    }

    TypeRegistry types;
    ModuleRegistration registration;
    StringBuilder<SchemaBytes> schema;
    Compiled compiled;
    const sparks::BytecodeModule* module = nullptr;

    bool Prepare(StringView program, StringView manifest) noexcept {
        if (!generated::ReflectionTestFixtures::RegisterModuleTypes(registration) ||
            !ExpandSchema(types, Span<const NamedTypeId>(), SchemaText, schema)) {
            return false;
        }

        module = compiled.Build(schema.View(), program, "Main.spark", manifest);
        return module != nullptr || FailWith("compile", compiled.FirstDiagnostic());
    }
};

Guid FieldIdOf(TypeRegistry& types, StringView name) noexcept {
    auto lease = types.Acquire(TypeIdOf<MathTarget>());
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

struct Bench {
    Bench(Allocator& allocator, Scene& owner) noexcept
        : memory(allocator), scene(owner), registry(allocator, owner.types, {0x5343, 7}),
          access(registry.OwnerAccess()), runtime(allocator, registry, access), reason(allocator) {
    }

    bool Start() noexcept {
        auto added = runtime.AddModule(*scene.module, reason);
        if (!added) {
            return FailWith("link", reason.View());
        }

        linked = added.Value();
        return runtime.RegisterClasses(*linked, reason) || FailWith("register", reason.View());
    }

    bool Lifecycle(ObjectHandle object, ExternalLifecycleHook hook, bool spawning) noexcept {
        auto lease = scene.types.Acquire(WatcherType);
        if (!lease) {
            return false;
        }

        const RuntimeExternalInstanceOps& ops = lease.Value().Ops().externalInstance;
        ExternalLifecycleCall call;
        call.hook = hook;
        call.frameIndex = 1;
        call.spawning = spawning;
        call.fresh = spawning && hook == ExternalLifecycleHook::Awake;
        auto ran = ops.lifecycle(ops, object, call);
        return (ran && ran.Value() == ExternalLifecycleOutcome::Done) ||
               FailWith("lifecycle",
                        ran ? StringView("not done") : StringView(ErrorCodeName(ran.Error())));
    }

    ObjectHandle MakeWatcher() noexcept {
        auto made = registry.NewObject<MathTarget>(access, WatcherType, {}, {});
        if (!made) {
            return ObjectHandle{};
        }

        const ObjectHandle handle = made.Value().Handle();
        const bool spawned = Lifecycle(handle, ExternalLifecycleHook::Awake, true) &&
                             Lifecycle(handle, ExternalLifecycleHook::Enable, true);
        return spawned ? handle : ObjectHandle{};
    }

    uint64 Vm(ObjectHandle object) noexcept {
        return runtime.Host().ToVm(object).Value();
    }

    // watcher의 인자 없는 function을 부른다.
    bool CallPlain(ObjectHandle watcher, StringView function) noexcept {
        const uint32 instance = runtime.Session().Find(Vm(watcher));
        auto called = runtime.Session().Call(
            instance, *linked, FunctionNamed(*scene.module, function), Span<const uint64>(),
            Span<const uint64>(), Span<sparks::VmBuffer* const>());
        return (called && called.Value().outcome == sparks::VmOutcome::Returned) ||
               FailWith("call", function);
    }

    // watcher의 function(Ref 인자 하나)을 부른다.
    bool CallWith(ObjectHandle watcher, StringView function, ObjectHandle argument) noexcept {
        const uint32 instance = runtime.Session().Find(Vm(watcher));
        const uint64 refs[] = {argument.IsNull() ? 0 : Vm(argument)};
        auto called =
            runtime.Session().Call(instance, *linked, FunctionNamed(*scene.module, function),
                                   Span<const uint64>(), refs, Span<sparks::VmBuffer* const>());
        return (called && called.Value().outcome == sparks::VmOutcome::Returned) ||
               FailWith("call", function);
    }

    int64 Hits(ObjectHandle watcher) noexcept {
        FieldValue value(memory);
        const PathStep step{HitsId};
        auto read = PathRead(registry, access, watcher,
                             PropertyPath{Span<const PathStep>(&step, 1)}, value);
        return read ? value.signedInteger : -1;
    }

    // C++ 코드가 값을 바꾸고 알린다(CN-D9 — 통지는 "바뀌었을 수 있음").
    bool SetRatio(ObjectHandle object, float ratio) noexcept {
        {
            auto borrow = registry.Resolve<MathTarget>(access, object);
            if (!borrow || !borrow.Value().Get()) {
                return false;
            }

            borrow.Value().Get().Value()->ratio = ratio;
        }

        return static_cast<bool>(
            registry.Notify(access, object, NotifyTarget{FieldIdOf(scene.types, "ratio")}));
    }

    bool SetOffsetX(ObjectHandle object, float x) noexcept {
        {
            auto borrow = registry.Resolve<MathTarget>(access, object);
            if (!borrow || !borrow.Value().Get()) {
                return false;
            }

            borrow.Value().Get().Value()->offset.x = x;
        }

        return static_cast<bool>(
            registry.Notify(access, object, NotifyTarget{FieldIdOf(scene.types, "offset")}));
    }

    bool SetLevel(ObjectHandle object, int32 level) noexcept {
        {
            auto borrow = registry.Resolve<ComputedTarget>(access, object);
            if (!borrow || !borrow.Value().Get()) {
                return false;
            }

            borrow.Value().Get().Value()->level = level;
        }

        auto rank = scene.types.FindFunctionByName(TypeIdOf<ComputedTarget>(), "Rank");
        return rank && static_cast<bool>(
                           registry.Notify(access, object, NotifyTarget{rank.Value().Schema().id}));
    }

    bool Finish() noexcept {
        return registry.Shutdown(access) && runtime.UnregisterClasses();
    }

    Allocator& memory;
    Scene& scene;
    ObjectRegistry registry;
    ObjectAccessContext access;
    ScriptRuntime runtime;
    StringBuilder<256> reason;
    const sparks::VmLinkedModule* linked = nullptr;
};

} // namespace

// native 필드·계산 속성 Changed: 다음 단계 시작에 값으로 판정한다(같은 값·A→B→A 없음, 두 번
// 쓰기 한 번), 자기 엔진 필드, 원천 바꾸기의 구독 이동, 비활성 발행자, 발행자 파괴 뒤 정리.
TEST(ScriptChanged_NativeValueJudgedAtStage) {
    SystemAllocator allocator;
    Scene scene(allocator);
    REQUIRE(scene.Prepare(Program, Manifest));
    {
        Bench bench(allocator, scene);
        REQUIRE(bench.Start());
        {
            const ObjectHandle watcher = bench.MakeWatcher();
            const ObjectHandle other = bench.MakeWatcher();
            auto mover =
                bench.registry.NewObject<MathTarget>(bench.access, TypeIdOf<MathTarget>(), {}, {});
            auto spare =
                bench.registry.NewObject<MathTarget>(bench.access, TypeIdOf<MathTarget>(), {}, {});
            auto box = bench.registry.NewObject<ComputedTarget>(bench.access,
                                                                TypeIdOf<ComputedTarget>(), {}, {});
            REQUIRE(!watcher.IsNull());
            REQUIRE(!other.IsNull());
            REQUIRE(mover);
            REQUIRE(spare);
            REQUIRE(box);
            const ObjectHandle moved = mover.Value().Handle();
            const ObjectHandle spared = spare.Value().Handle();
            const ObjectHandle boxed = box.Value().Handle();
            REQUIRE(bench.CallWith(watcher, "Watcher.Watch", moved));
            REQUIRE(bench.CallWith(watcher, "Watcher.WatchBox", boxed));
            // 자기 Offset 둘(watcher·other) + watcher→mover Offset·Ratio + watcher→box Rank. 원천을
            // 채운 연결은 다시 연결한 뒤 Changed를 한 번 전달한다(SL 5.5절 — Offset 1 + Ratio 100 +
            // Rank 10000).
            CHECK(bench.runtime.EngineWatchSlots() == 5);

            // 바뀐 값은 다음 단계 시작에 한 번이다.
            REQUIRE(bench.SetRatio(moved, 2.0f));
            CHECK(bench.Hits(watcher) == 10101);
            REQUIRE(bench.runtime.OpenStage());
            CHECK(bench.Hits(watcher) == 10201);

            // 같은 값 쓰기·A→B→A는 Changed가 없다(엔진 batch 하나가 조각 하나 — SL 5.3절).
            REQUIRE(bench.SetRatio(moved, 2.0f));
            REQUIRE(bench.runtime.OpenStage());
            CHECK(bench.Hits(watcher) == 10201);
            REQUIRE(bench.SetRatio(moved, 5.0f));
            REQUIRE(bench.SetRatio(moved, 2.0f));
            REQUIRE(bench.runtime.OpenStage());
            CHECK(bench.Hits(watcher) == 10201);

            // 두 번 바꿔도 한 번이다. 다른 필드는 따로다.
            REQUIRE(bench.SetRatio(moved, 3.0f));
            REQUIRE(bench.SetRatio(moved, 4.0f));
            REQUIRE(bench.SetOffsetX(moved, 1.0f));
            REQUIRE(bench.runtime.OpenStage());
            CHECK(bench.Hits(watcher) == 10302);

            // 계산 속성은 getter 값으로 판정한다(Rank는 level의 십의 자리).
            REQUIRE(bench.SetLevel(boxed, 5));
            REQUIRE(bench.runtime.OpenStage());
            CHECK(bench.Hits(watcher) == 10302);
            REQUIRE(bench.SetLevel(boxed, 15));
            REQUIRE(bench.runtime.OpenStage());
            CHECK(bench.Hits(watcher) == 20302);

            // 자기 엔진 필드(`on Offset.Changed`).
            REQUIRE(bench.SetOffsetX(watcher, 7.0f));
            REQUIRE(bench.runtime.OpenStage());
            CHECK(bench.Hits(watcher) == 1020302);

            // 원천을 바꾸면 구독이 옮겨 간다(다시 연결의 Changed 한 번 — Offset·Ratio 101).
            REQUIRE(bench.CallWith(watcher, "Watcher.Watch", spared));
            CHECK(bench.runtime.EngineWatchSlots() == 5);
            REQUIRE(bench.SetRatio(moved, 9.0f));
            REQUIRE(bench.runtime.OpenStage());
            CHECK(bench.Hits(watcher) == 1020403);
            REQUIRE(bench.SetRatio(spared, 1.0f));
            REQUIRE(bench.runtime.OpenStage());
            CHECK(bench.Hits(watcher) == 1020503);

            // 비활성 instance 발행자는 사본만 바꾼다: 다시 켠 뒤 낡은 Changed가 없고, 그 뒤 변경은
            // 전달된다(원천 바꾸기의 101은 먼저).
            REQUIRE(bench.CallWith(watcher, "Watcher.Watch", other));
            REQUIRE(bench.Lifecycle(other, ExternalLifecycleHook::Disable, false));
            REQUIRE(bench.SetOffsetX(other, 3.0f));
            REQUIRE(bench.runtime.OpenStage());
            CHECK(bench.Hits(watcher) == 1020604);
            REQUIRE(bench.Lifecycle(other, ExternalLifecycleHook::Enable, false));
            REQUIRE(bench.runtime.OpenStage());
            CHECK(bench.Hits(watcher) == 1020604);
            CHECK(bench.Hits(other) == 0);
            REQUIRE(bench.SetOffsetX(other, 4.0f));
            REQUIRE(bench.runtime.OpenStage());
            CHECK(bench.Hits(watcher) == 1020605);
            CHECK(bench.Hits(other) == 1000000);

            // 발행자 파괴(CN 구독이 알림 없이 사라진다): 단계 시작이 칸을 수리 대기로 두고 진입
            // 끝이 연결을 지운다. 칸은 (발행자, 원천)마다 하나다 — watcher→other Offset은 other의
            // 자기 Offset 칸을 같이 쓴다(넷에서 box Rank가 빠져 셋).
            const uint64 boxVm = bench.Vm(boxed);
            CHECK(bench.runtime.Session().HasListeners(boxVm));
            REQUIRE(bench.registry.RequestDestroy(bench.access, boxed));
            REQUIRE(bench.runtime.OpenStage());
            CHECK(!bench.runtime.Session().HasListeners(boxVm));
            CHECK(bench.runtime.EngineWatchSlots() == 3);
            CHECK(bench.runtime.EngineEventRepairs() == 0);
        }

        REQUIRE(bench.Finish());
        CHECK(bench.runtime.EngineWatchSlots() == 0);
    }
}

// 스크립트 조각 안의 엔진 값 변경은 그 조각 끝에 판정해 같은 진입이 전달한다(18절 e1b): 같은 값
// 쓰기는 없고, 판정한 변경은 다음 단계 시작에 다시 나지 않는다.
TEST(ScriptChanged_FragmentWriteJudgedAtFragmentEnd) {
    SystemAllocator allocator;
    Scene scene(allocator);
    REQUIRE(scene.Prepare(Program, Manifest));
    {
        Bench bench(allocator, scene);
        REQUIRE(bench.Start());
        const ObjectHandle watcher = bench.MakeWatcher();
        REQUIRE(!watcher.IsNull());
        REQUIRE(bench.CallPlain(watcher, "Watcher.Bump"));
        CHECK(bench.Hits(watcher) == 1000000);
        REQUIRE(bench.runtime.OpenStage());
        CHECK(bench.Hits(watcher) == 1000000);
        REQUIRE(bench.CallPlain(watcher, "Watcher.Keep"));
        REQUIRE(bench.runtime.OpenStage());
        CHECK(bench.Hits(watcher) == 1000000);
        REQUIRE(bench.Finish());
    }
}

// 통지 대상이 아닌 엔진 필드의 Changed 감시는 링크가 원인과 함께 거부한다(e1-D2).
TEST(ScriptChanged_NonNotifyFieldRefused) {
    SystemAllocator allocator;
    Scene scene(allocator);
    REQUIRE(scene.Prepare(BadProgram, BadManifest));
    {
        Bench bench(allocator, scene);
        auto added = bench.runtime.AddModule(*scene.module, bench.reason);
        CHECK(!added);
        CHECK(bench.reason.View().Contains("does not send change notifications"));
        CHECK(bench.runtime.EngineWatchSlots() == 0);
    }
}

} // namespace script_changed_tests_file

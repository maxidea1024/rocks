#include <ReflectionTestFixtures/MathFixture.generated.h>
#include <ReflectionTestFixtures/ReflectionTestFixtures.module.generated.h>
#include <Core/Error.h>
#include <Core/Memory/SystemAllocator.h>
#include <Object/ModuleRegistration.h>
#include <Object/ObjectRegistry.h>
#include <Object/PropertyPath.h>
#include <ScriptRuntime/ScriptHost.h>
#include <ScriptRuntime/ScriptRuntime.h>
#include <ScriptRuntime/ScriptTypeShare.h>
#include <SparksVm/Vm.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>
#include "ScriptRuntimeTestSupport.h"

// ScriptRuntime R1 본문 교체 reload(Docs/Design/ScriptRuntime/28-EI6-Plan.ko.md 32.4절 EI6a1)의
// 시험이다: 본문을 바꾼 revision으로 reload 뒤 함수 결과가 바뀌고 필드 값은 그대로, 묶음에 import
// 폐포가 들어감, 바뀐 것 없는 요청은 0, interface·기본값 변경은 Unsupported와 이전 revision 유지,
// 모듈 목록 변경 InvalidArgument, 정지 실행의 Keep·Cancel과 옛 revision 놓기, 공유 runtime의 등록
// 서명 합류, 할당 실패 전수.
using namespace rocks;
using namespace rocks::test::script_runtime;
using reflection_fixture::MathTarget;
namespace script_reload_tests_file {

namespace {

constexpr usize SchemaBytes = 1024;

constexpr StringView SchemaText =
    R"({ "format": 1, "package": "Rocks", "module": "Fixture", "types": [
{ "name": "Actor", "id": @{MathTarget}, "kind": "object", "scriptExtensible": true, "fields": [
  { "name": "Offset", "id": @{MathTarget.offset}, "type": "vec3", "access": "readWrite" } ] }
] })";

// Lib는 Main이 import하는 함수 모듈이다(본문만 바꾼 revision이 v2).
constexpr StringView LibV1 = R"(fn Step(): int {
    return 1;
}
)";

constexpr StringView LibV2 = R"(fn Step(): int {
    return 10;
}
)";

// Tick마다 Score에 Step()(Lib)과 Local()(자기 모듈)을 더한다. Later는 한 번 정지한 뒤 Step의
// 1000배를 더한다(정지 실행 — Keep·Cancel).
constexpr StringView MainV1 = R"(import Lib;

class Counter : Actor {
    var Score: int = 0;

    on Tick() {
        Score = Score + Step() + Local();
    }

    fn Local(): int {
        return 0;
    }

    async fn Later() {
        await NextTick();
        Score = Score + Step() * 1000;
    }
}
)";

// 자기 본문만 바꾼 revision이다.
constexpr StringView MainV2 = R"(import Lib;

class Counter : Actor {
    var Score: int = 0;

    on Tick() {
        Score = Score + Step() + Local();
    }

    fn Local(): int {
        return 100;
    }

    async fn Later() {
        await NextTick();
        Score = Score + Step() * 1000;
    }
}
)";

// 필드를 더한 revision이다(R2).
constexpr StringView MainField = R"(import Lib;

class Counter : Actor {
    var Score: int = 0;
    var Extra: int = 0;

    on Tick() {
        Score = Score + Step() + Local();
    }

    fn Local(): int {
        return 0;
    }

    async fn Later() {
        await NextTick();
        Score = Score + Step() * 1000;
    }
}
)";

// 기본값을 바꾼 revision이다(R2 — `$init`).
constexpr StringView MainDefault = R"(import Lib;

class Counter : Actor {
    var Score: int = 5;

    on Tick() {
        Score = Score + Step() + Local();
    }

    fn Local(): int {
        return 0;
    }

    async fn Later() {
        await NextTick();
        Score = Score + Step() * 1000;
    }
}
)";

constexpr TypeId CounterType{0, 0x701};
constexpr Guid ScoreId{0, 0x711};

constexpr StringView Manifest = R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Main.Counter", "id": "00000000000000000000000000000701", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Counter.Score", "id": "00000000000000000000000000000711", "aliases": [], "retired": false }
] })json";

// MainField의 manifest다(Extra 필드 ID가 더해졌다).
constexpr StringView FieldManifest = R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Main.Counter", "id": "00000000000000000000000000000701", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Counter.Score", "id": "00000000000000000000000000000711", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Counter.Extra", "id": "00000000000000000000000000000712", "aliases": [], "retired": false }
] })json";

constexpr double Frame = 1.0 / 60.0;

// 할당 실패 전수의 시도 상한이다(reload 한 번의 할당 수보다 넉넉하다 — 넘으면 시험 실패).
constexpr uint64 MaxReloadAllocations = 2000;

// 등록한 fixture 타입과 schema다.
struct Scene {
    explicit Scene(Allocator& allocator) noexcept
        : types(allocator), registration(types, allocator), schema(allocator) {
    }

    TypeRegistry types;
    ModuleRegistration registration;
    StringBuilder<SchemaBytes> schema;

    bool Prepare() noexcept {
        return generated::ReflectionTestFixtures::RegisterModuleTypes(registration) &&
               ExpandSchema(types, Span<const NamedTypeId>(), SchemaText, schema);
    }
};

// 한 프로그램(Lib·Main)의 컴파일이다(runtime보다 오래 산다).
struct Program {
    Program(Allocator& allocator, Scene& scene, StringView lib, StringView main,
            StringView manifest = Manifest) noexcept
        : compiled(allocator) {
        built = compiled.BuildPair(scene.schema.View(), "Lib.spark", lib, "Main.spark", main,
                                   manifest) ||
                FailWith("compile", compiled.FirstDiagnostic());
        modules[0] = compiled.Module(0);
        modules[1] = compiled.Module(1);
    }

    Span<const sparks::BytecodeModule* const> All() const noexcept {
        return Span<const sparks::BytecodeModule* const>(modules, 2);
    }

    Compiled compiled;
    const sparks::BytecodeModule* modules[2] = {};
    bool built = false;
};

// Registry·runtime 한 벌이다(소멸 때 종료 순서 — 객체 회수, 타입 해제, runtime, Registry).
struct Bench {
    // runtimeAllocator는 runtime만 쓰는 allocator다(null이면 allocator — 할당 실패 시험).
    Bench(Allocator& allocator, Scene& owner, ScriptTypeShare* share = nullptr, uint32 serial = 1,
          Allocator* runtimeAllocator = nullptr) noexcept
        : memory(allocator), scene(owner), registry(allocator, owner.types, {0x5352, serial}),
          access(registry.OwnerAccess()),
          runtime(runtimeAllocator != nullptr ? *runtimeAllocator : allocator, registry, access,
                  share),
          reason(allocator) {
    }

    ~Bench() noexcept {
        static_cast<void>(registry.Shutdown(access));
        static_cast<void>(runtime.UnregisterClasses());
    }

    // 프로그램의 두 모듈을 더하고 Main의 클래스를 등록한다.
    Result<void> Start(const Program& program) noexcept {
        auto lib = runtime.AddModule(*program.modules[0], reason);
        if (!lib) {
            static_cast<void>(FailWith("link", reason.View()));
            return Result<void>::Failure(lib.Error());
        }

        auto linked = runtime.AddModule(*program.modules[1], reason);
        if (!linked) {
            static_cast<void>(FailWith("link", reason.View()));
            return Result<void>::Failure(linked.Error());
        }

        main = linked.Value();
        if (auto registered = runtime.RegisterClasses(*lib.Value(), reason); !registered) {
            return registered;
        }

        return runtime.RegisterClasses(*main, reason);
    }

    // Counter 객체를 만들고 Awake·Enable을 부른다(실패하면 null handle).
    ObjectHandle Spawn() noexcept {
        auto made = registry.NewObject<MathTarget>(access, CounterType, {}, {});
        if (!made) {
            return ObjectHandle{};
        }

        const ObjectHandle handle = made.Value().Handle();
        return Hook(handle, ExternalLifecycleHook::Awake, true) &&
                       Hook(handle, ExternalLifecycleHook::Enable, true)
                   ? handle
                   : ObjectHandle{};
    }

    bool Hook(ObjectHandle handle, ExternalLifecycleHook hook, bool spawning = false) noexcept {
        auto lease = scene.types.Acquire(CounterType);
        if (!lease || lease.Value().Ops().externalInstance.lifecycle == nullptr) {
            return FailWith("lifecycle", "Counter has no lifecycle");
        }

        const RuntimeExternalInstanceOps& ops = lease.Value().Ops().externalInstance;
        ExternalLifecycleCall call;
        call.hook = hook;
        call.frameIndex = 1;
        call.spawning = spawning;
        call.fresh = spawning && hook == ExternalLifecycleHook::Awake;
        auto outcome = ops.lifecycle(ops, handle, call);
        if (!outcome) {
            return FailWith("lifecycle", ErrorCodeName(outcome.Error()));
        }

        return outcome.Value() == ExternalLifecycleOutcome::Done ||
               FailWith("lifecycle", "the hook did not finish");
    }

    bool Tick(ObjectHandle handle) noexcept {
        return Hook(handle, ExternalLifecycleHook::Tick);
    }

    int64 Score(ObjectHandle handle) noexcept {
        FieldValue value(memory);
        const PathStep step{ScoreId};
        auto read =
            PathRead(registry, access, handle, PropertyPath{Span<const PathStep>(&step, 1)}, value);
        return read ? value.signedInteger : -1;
    }

    // handle의 Later를 부른다(이 Bench가 더한 첫 Main revision으로 — 정지해야 한다).
    bool Later(ObjectHandle handle) noexcept {
        auto vm = runtime.Host().ToVm(handle);
        if (!vm) {
            return FailWith("later", ErrorCodeName(vm.Error()));
        }

        const uint32 instance = runtime.Session().Find(vm.Value());
        auto called = runtime.Session().Call(
            instance, *main, FunctionNamed(main->Module(), "Counter.Later"), Span<const uint64>(),
            Span<const uint64>(), Span<sparks::VmBuffer* const>());
        return (called && called.Value().outcome == sparks::VmOutcome::Suspended) ||
               FailWith("later", "Counter.Later did not suspend");
    }

    Result<ScriptReloadReport>
    Reload(const Program& program,
           sparks::VmReloadExecutions executions = sparks::VmReloadExecutions::Cancel) noexcept {
        reason.Clear();
        return runtime.ReloadModules(program.All(), executions, reason);
    }

    bool ReasonHas(StringView fragment) const noexcept {
        return reason.View().Find(fragment, StringComparison::CaseSensitive) !=
                   StringView::NotFound ||
               FailWith("reason", reason.View());
    }

    Allocator& memory;
    Scene& scene;
    ObjectRegistry registry;
    ObjectAccessContext access;
    ScriptRuntime runtime;
    StringBuilder<256> reason;
    const sparks::VmLinkedModule* main = nullptr;
};

bool Applied(const Result<ScriptReloadReport>& report, Bench& bench) noexcept {
    return report || FailWith("reload", bench.reason.View());
}

} // namespace

// 본문 교체: Lib 본문을 바꾸면 Main(import하는 모듈)도 묶음이고, 필드 값은 그대로 새 함수 결과가
// 더해진다. Main 본문만 바꾸면 Main만, 같은 객체·같은 원문의
// 다시 컴파일은 0이다. 참조 없는 옛 revision은 reload 끝에 놓는다.
TEST(ScriptReload_BodyChangeKeepsFields) {
    SystemAllocator allocator;
    Scene scene(allocator);
    REQUIRE(scene.Prepare());
    Program first(allocator, scene, LibV1, MainV1);
    Program again(allocator, scene, LibV1, MainV1);
    Program lib(allocator, scene, LibV2, MainV1);
    Program main(allocator, scene, LibV2, MainV2);
    REQUIRE(first.built && again.built && lib.built && main.built);
    Bench bench(allocator, scene);
    REQUIRE(bench.Start(first));
    const ObjectHandle counter = bench.Spawn();
    REQUIRE(!counter.IsNull());
    REQUIRE(bench.Tick(counter));
    CHECK(bench.Score(counter) == 1);

    auto same = bench.Reload(first);
    REQUIRE(Applied(same, bench));
    CHECK(same.Value().modules == 0);
    CHECK(same.Value().vm.instances == 0);
    auto recompiled = bench.Reload(again);
    REQUIRE(Applied(recompiled, bench));
    CHECK(recompiled.Value().modules == 0);

    auto changed = bench.Reload(lib);
    REQUIRE(Applied(changed, bench));
    CHECK(changed.Value().modules == 2);
    CHECK(changed.Value().vm.modules == 2);
    CHECK(changed.Value().vm.instances == 1);
    CHECK(changed.Value().released == 2);
    CHECK(bench.runtime.RetiredModules() == 0);
    CHECK(bench.Score(counter) == 1);
    REQUIRE(bench.Tick(counter));
    CHECK(bench.Score(counter) == 11);

    auto local = bench.Reload(main);
    REQUIRE(Applied(local, bench));
    CHECK(local.Value().modules == 1);
    CHECK(local.Value().released == 1);
    REQUIRE(bench.Tick(counter));
    CHECK(bench.Score(counter) == 121);

    // 새 revision의 클래스로 새 객체도 만든다(기록과 초기값 캡처가 옮겨졌다).
    const ObjectHandle fresh = bench.Spawn();
    REQUIRE(!fresh.IsNull());
    REQUIRE(bench.Tick(fresh));
    CHECK(bench.Score(fresh) == 110);
}

// R1이 아닌 변경(필드 추가·기본값 변경)은 Unsupported, 모듈 목록 변경은 InvalidArgument이고 이전
// revision이 그대로 돈다(원인 로그). 거부 뒤에도 R1 reload는 된다.
TEST(ScriptReload_RefusesOtherChanges) {
    ManualScriptLogs logs;
    LogInstallScope installed(logs.logs);
    SystemAllocator allocator;
    Scene scene(allocator);
    REQUIRE(scene.Prepare());
    Program first(allocator, scene, LibV1, MainV1);
    Program field(allocator, scene, LibV1, MainField, FieldManifest);
    Program initial(allocator, scene, LibV1, MainDefault);
    Program lib(allocator, scene, LibV2, MainV1);
    REQUIRE(first.built && field.built && initial.built && lib.built);
    Bench bench(allocator, scene);
    REQUIRE(bench.Start(first));
    const ObjectHandle counter = bench.Spawn();
    REQUIRE(!counter.IsNull());

    CHECK(bench.Reload(field).Error() == ErrorCode::Unsupported);
    CHECK(bench.ReasonHas("'Main' changes its interface or defaults"));
    CHECK(bench.Reload(initial).Error() == ErrorCode::Unsupported);
    CHECK(bench.ReasonHas("needs an R2 reload"));

    const sparks::BytecodeModule* const fewer[] = {first.modules[1]};
    bench.reason.Clear();
    CHECK(bench.runtime.ReloadModules(fewer, sparks::VmReloadExecutions::Cancel, bench.reason)
              .Error() == ErrorCode::InvalidArgument);
    CHECK(bench.ReasonHas("the module list changed (2 modules now, 1 requested)"));
    const sparks::BytecodeModule* const twice[] = {first.modules[1], first.modules[1]};
    bench.reason.Clear();
    CHECK(bench.runtime.ReloadModules(twice, sparks::VmReloadExecutions::Cancel, bench.reason)
              .Error() == ErrorCode::InvalidArgument);
    CHECK(bench.ReasonHas("module 'Lib' is missing, repeated or has no path"));
    CHECK(bench.runtime.RetiredModules() == 0);

    REQUIRE(bench.Tick(counter));
    CHECK(bench.Score(counter) == 1);
    auto changed = bench.Reload(lib);
    REQUIRE(Applied(changed, bench));
    REQUIRE(bench.Tick(counter));
    CHECK(bench.Score(counter) == 11);

    logs.Pump();
    CHECK(CapturedScriptLogs.Contains("Sparks reload rejected (Unsupported)"));
    CHECK(CapturedScriptLogs.Contains("previous revision kept"));
    CHECK(CapturedScriptLogs.Contains("Sparks reload applied: 2 modules, 1 instances"));
}

// 정지 실행: Keep은 옛 revision 코드로 끝까지 가고(옛 Step 1 — 끝날 때까지 옛 revision을 쥔다,
// 프레임 끝에 놓는다), Cancel은 바뀐 함수를 import로 부르는 실행을 취소한다.
TEST(ScriptReload_KeepAndCancelExecutions) {
    SystemAllocator allocator;
    Scene scene(allocator);
    REQUIRE(scene.Prepare());
    Program first(allocator, scene, LibV1, MainV1);
    Program lib(allocator, scene, LibV2, MainV1);
    REQUIRE(first.built && lib.built);
    {
        Bench bench(allocator, scene);
        REQUIRE(bench.Start(first));
        const ObjectHandle counter = bench.Spawn();
        REQUIRE(!counter.IsNull());
        REQUIRE(bench.Later(counter));
        auto kept = bench.Reload(lib, sparks::VmReloadExecutions::Keep);
        REQUIRE(Applied(kept, bench));
        CHECK(kept.Value().vm.previous == 1);
        CHECK(kept.Value().vm.cancelled == 0);
        CHECK(kept.Value().released == 0);
        CHECK(bench.runtime.RetiredModules() == 2);
        REQUIRE(bench.runtime.Advance(Frame, Frame));
        CHECK(bench.Score(counter) == 1000);
        bench.runtime.NotifyFrameEnd();
        CHECK(bench.runtime.RetiredModules() == 0);
        REQUIRE(bench.Tick(counter));
        CHECK(bench.Score(counter) == 1010);
    }

    Bench bench(allocator, scene);
    REQUIRE(bench.Start(first));
    const ObjectHandle counter = bench.Spawn();
    REQUIRE(!counter.IsNull());
    REQUIRE(bench.Later(counter));
    auto cancelled = bench.Reload(lib, sparks::VmReloadExecutions::Cancel);
    REQUIRE(Applied(cancelled, bench));
    CHECK(cancelled.Value().vm.cancelled == 1);
    CHECK(cancelled.Value().vm.previous == 0);
    CHECK(cancelled.Value().released == 2);
    REQUIRE(bench.runtime.Advance(Frame, Frame));
    CHECK(bench.Score(counter) == 0);
}

// 공유 runtime: 본문만 다른 빌드는 공유 등록에 합류하고(등록 서명이 같다), 필드가 다른 빌드는
// 거부된다. 합류한 쪽도 R1 reload를 한다.
TEST(ScriptReload_SharedRuntimesJoin) {
    SystemAllocator allocator;
    Scene scene(allocator);
    REQUIRE(scene.Prepare());
    Program first(allocator, scene, LibV1, MainV1);
    Program body(allocator, scene, LibV2, MainV2);
    Program field(allocator, scene, LibV1, MainField, FieldManifest);
    REQUIRE(first.built && body.built && field.built);
    ScriptTypeShare share(allocator, scene.types);
    Bench owner(allocator, scene, &share);
    REQUIRE(owner.Start(first));
    {
        Bench other(allocator, scene, &share, 2);
        CHECK(other.Start(field).Error() == ErrorCode::InvalidArgument);
        CHECK(other.ReasonHas("loaded a build of it with other declarations or defaults"));
    }

    Bench joined(allocator, scene, &share, 3);
    REQUIRE(joined.Start(body));
    const ObjectHandle a = owner.Spawn();
    const ObjectHandle b = joined.Spawn();
    REQUIRE(!a.IsNull() && !b.IsNull());
    REQUIRE(owner.Tick(a));
    REQUIRE(joined.Tick(b));
    CHECK(owner.Score(a) == 1);
    CHECK(joined.Score(b) == 110);

    auto reloaded = owner.Reload(body);
    REQUIRE(Applied(reloaded, owner));
    CHECK(reloaded.Value().modules == 2);
    REQUIRE(owner.Tick(a));
    CHECK(owner.Score(a) == 111);
    auto back = joined.Reload(first);
    REQUIRE(Applied(back, joined));
    REQUIRE(joined.Tick(b));
    CHECK(joined.Score(b) == 111);
}

// 할당 실패 전수: reload의 n번째 할당이 실패하면 OutOfMemory와 이전 revision 그대로(옛 Step —
// 쥔 옛 revision 없음), 상한 안에서 성공한다.
TEST(ScriptReload_AllocationFailures) {
    SystemAllocator allocator;
    test::NFailAllocator failing(allocator);
    Scene scene(allocator);
    REQUIRE(scene.Prepare());
    Program first(allocator, scene, LibV1, MainV1);
    Program lib(allocator, scene, LibV2, MainV1);
    REQUIRE(first.built && lib.built);
    bool applied = false;
    uint64 failures = 0;
    for (uint64 attempt = 1; !applied && attempt < MaxReloadAllocations; ++attempt) {
        Bench bench(allocator, scene, nullptr, 1, &failing);
        REQUIRE(bench.Start(first));
        const ObjectHandle counter = bench.Spawn();
        REQUIRE(!counter.IsNull());
        failing.FailOnAttempt(attempt);
        auto report = bench.Reload(lib);
        failing.DisableFailure();
        REQUIRE(bench.Tick(counter));
        if (report) {
            applied = true;
            CHECK(report.Value().modules == 2);
            CHECK(bench.Score(counter) == 10);
            continue;
        }

        ++failures;
        CHECK(report.Error() == ErrorCode::OutOfMemory);
        CHECK(bench.Score(counter) == 1);
        CHECK(bench.runtime.RetiredModules() == 0);
    }

    CHECK(applied);
    CHECK(failures > 0);
}

} // namespace script_reload_tests_file

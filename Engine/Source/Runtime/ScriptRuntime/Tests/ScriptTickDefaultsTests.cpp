#include <ReflectionTestFixtures/MathFixture.generated.h>
#include <ReflectionTestFixtures/ReflectionTestFixtures.module.generated.h>
#include <Core/Error.h>
#include <Core/Memory/SystemAllocator.h>
#include <Object/ModuleRegistration.h>
#include <Object/ObjectRegistry.h>
#include <ScriptRuntime/ScriptRuntime.h>
#include <SparksVm/Vm.h>
#include <TestSupport/Test.h>
#include "ScriptRuntimeTestSupport.h"

// Sparks `@tick` 클래스 Tick 기본값(Docs/Design/ScriptRuntime/11-EI3-Plan.ko.md 14절 EI3b1d)의
// 등록 시험이다: hook 종류마다 기반 사슬부터 값마다 파생이 이기고(기반 Phase + 파생 Interval),
// 기반만 정해도 파생 클래스 칸에 실리며, 사슬의 hook들이 Interval·Priority에 다른 값을 주면 등록이
// reason과 InvalidArgument로 거부한다.
using namespace rocks;
using namespace rocks::test::script_runtime;
using reflection_fixture::MathTarget;
namespace script_tick_defaults_tests_file {

namespace {

constexpr usize SchemaBytes = 1024;

constexpr StringView SchemaText =
    R"({ "format": 1, "package": "Rocks", "module": "Fixture", "types": [
{ "name": "Actor", "id": @{MathTarget}, "kind": "object", "scriptExtensible": true, "fields": [] }
] })";

constexpr StringView Program = R"(open class Base : Actor {
    @tick(Phase: PostPhysics, Priority: -3)
    on Tick() {
    }
}

class Derived : Base {
    @tick(Interval: 0.25)
    on Tick() {
    }

    @tick(Interval: 0.25)
    on FixedTick() {
    }
}

class Inherits : Base {
}

class Plain : Actor {
    on Tick() {
    }
}
)";

constexpr TypeId BaseType{0, 0x901};
constexpr TypeId DerivedType{0, 0x902};
constexpr TypeId InheritsType{0, 0x903};
constexpr TypeId PlainType{0, 0x904};

constexpr StringView Manifest = R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Main.Base", "id": "00000000000000000000000000000901", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Main.Derived", "id": "00000000000000000000000000000902", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Main.Inherits", "id": "00000000000000000000000000000903", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Main.Plain", "id": "00000000000000000000000000000904", "aliases": [], "retired": false }
] })json";

// 기반 `on Tick`의 Interval 0.5와 파생 `on LateTick`의 Interval 1이 갈린다(같은 클래스가 아니라
// 컴파일러는 받는다).
constexpr StringView ConflictProgram = R"(open class Base : Actor {
    @tick(Interval: 0.5)
    on Tick() {
    }
}

class Derived : Base {
    @tick(Interval: 1.0)
    on LateTick() {
    }
}
)";

constexpr StringView ConflictManifest = R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Main.Base", "id": "00000000000000000000000000000901", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Main.Derived", "id": "00000000000000000000000000000902", "aliases": [], "retired": false }
] })json";

// 등록할 fixture·schema·모듈과 Registry·runtime 한 벌이다.
struct Bench {
    explicit Bench(Allocator& allocator) noexcept
        : types(allocator), registration(types, allocator), schema(allocator), compiled(allocator),
          registry(allocator, types, {0x5444, 2}), access(registry.OwnerAccess()),
          runtime(allocator, registry, access), reason(allocator) {
    }

    ~Bench() noexcept {
        static_cast<void>(registry.Shutdown(access));
        static_cast<void>(runtime.UnregisterClasses());
    }

    // program을 컴파일·링크한다(등록은 Register).
    const sparks::BytecodeModule* Prepare(StringView program, StringView manifest) noexcept {
        if (!generated::ReflectionTestFixtures::RegisterModuleTypes(registration) ||
            !ExpandSchema(types, Span<const NamedTypeId>(), SchemaText, schema)) {
            return nullptr;
        }

        const sparks::BytecodeModule* module =
            compiled.Build(schema.View(), program, "Main.spark", manifest);
        if (module == nullptr) {
            FailWith("compile", compiled.FirstDiagnostic());
        }

        return module;
    }

    Result<void> Register(const sparks::BytecodeModule& module) noexcept {
        auto linked = runtime.AddModule(module, reason);
        if (!linked) {
            FailWith("link", reason.View());
            return Result<void>::Failure(linked.Error());
        }

        return runtime.RegisterClasses(*linked.Value(), reason);
    }

    const ExternalTickDefaults* DefaultsOf(TypeId type) noexcept {
        auto lease = types.Acquire(type);
        return lease ? &lease.Value().Ops().externalInstance.tickDefaults : nullptr;
    }

    TypeRegistry types;
    ModuleRegistration registration;
    StringBuilder<SchemaBytes> schema;
    Compiled compiled;
    ObjectRegistry registry;
    ObjectAccessContext access;
    ScriptRuntime runtime;
    StringBuilder<256> reason;
};

bool DefaultsAre(const ExternalTickDefaults* defaults, uint8 set, ExternalTickPhase phase,
                 double interval, int32 priority) noexcept {
    if (defaults == nullptr) {
        return FailWith("defaults", "type not registered");
    }

    return defaults->set == set && defaults->phase == phase &&
           defaults->intervalSeconds == interval && defaults->priority == priority;
}

} // namespace

// 사슬: 파생은 기반 Phase·Priority를 물려받고 자기 Interval을 더한다. 기반만 정한 파생도 칸에
// 실린다. `@tick` 없는 클래스는 표지 0이다.
TEST(ScriptTickDefaults_ChainDerivedWins) {
    SystemAllocator allocator;
    Bench bench(allocator);
    const sparks::BytecodeModule* module = bench.Prepare(Program, Manifest);
    REQUIRE(module);
    REQUIRE(bench.Register(*module));
    CHECK(DefaultsAre(bench.DefaultsOf(BaseType), ExternalTickPhaseSet | ExternalTickPrioritySet,
                      ExternalTickPhase::PostPhysics, 0.0, -3));
    CHECK(DefaultsAre(bench.DefaultsOf(DerivedType), ExternalTickAllSet,
                      ExternalTickPhase::PostPhysics, 0.25, -3));
    CHECK(DefaultsAre(bench.DefaultsOf(InheritsType),
                      ExternalTickPhaseSet | ExternalTickPrioritySet,
                      ExternalTickPhase::PostPhysics, 0.0, -3));
    CHECK(DefaultsAre(bench.DefaultsOf(PlainType), 0, ExternalTickPhase::PrePhysics, 0.0, 0));
}

// 사슬의 hook 사이 Interval 다름은 등록 거부다(reason에 클래스와 두 hook).
TEST(ScriptTickDefaults_ChainConflictRefused) {
    SystemAllocator allocator;
    Bench bench(allocator);
    const sparks::BytecodeModule* module = bench.Prepare(ConflictProgram, ConflictManifest);
    REQUIRE(module);
    auto registered = bench.Register(*module);
    REQUIRE(!registered);
    CHECK(registered.Error() == ErrorCode::InvalidArgument);
    CHECK(bench.reason.View().Contains("Derived"));
    CHECK(bench.reason.View().Contains("'on Tick' and 'on LateTick'"));
    CHECK(bench.reason.View().Contains("Interval"));
}

} // namespace script_tick_defaults_tests_file

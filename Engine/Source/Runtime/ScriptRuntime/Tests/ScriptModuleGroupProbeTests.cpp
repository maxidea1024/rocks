#include <ReflectionTestFixtures/MathFixture.generated.h>
#include <ReflectionTestFixtures/ReflectionTestFixtures.module.generated.h>
#include <Core/Error.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/StringBuilder.h>
#include <Object/ModuleRegistration.h>
#include <Object/ObjectRegistry.h>
#include <Object/TypeRegistry.h>
#include <ScriptRuntime/ScriptRuntime.h>
#include <TestSupport/Test.h>
#include "ScriptRuntimeTestSupport.h"

// 묶음 등록의 기본값 탐침 시험이다(Docs/Design/ScriptRuntime/34-EI6e.ko.md 32.92절 e-D8 리뷰
// S1·S3): 묶음 뒤 모듈의 탐침 대조가 어긋나면 앞 모듈 등록까지 되돌리고(Fatal 없음) 링크도 뺄 수
// 있어 같은 runtime에 다시 더할 수 있다. 탐침 객체를 회수하지 못하면 되돌리지 않고 남은 대조를
// 건너뛴다. 같은 클래스 ID를 가진 두 모듈은 둘째 클래스의 등록이 거부한다(순서 계산은 처음 것만
// 본다).
using namespace rocks;
using namespace rocks::test::script_runtime;
namespace script_module_group_probe_tests_file {

namespace {

constexpr usize SchemaBytes = 1024;

constexpr StringView SchemaText =
    R"({ "format": 1, "package": "Rocks", "module": "Fixture", "types": [
{ "name": "Actor", "id": @{MathTarget}, "kind": "object", "scriptExtensible": true }
] })";

// 서로 의존하지 않는 두 모듈이다(목록 순서 그대로 등록 — Xo 탐침이 1번, Yo 탐침이 2번).
constexpr StringView LibProgram = R"(class Xo : Actor {
    var V: int = 1;
}
)";

constexpr StringView MainProgram = R"(class Yo : Actor {
    var V: int = 2;
}
)";

constexpr StringView Manifest = R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Lib.Xo", "id": "000000000000000000000000000007a1", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Lib.Xo.V", "id": "000000000000000000000000000007a2", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Main.Yo", "id": "000000000000000000000000000007a3", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Yo.V", "id": "000000000000000000000000000007a4", "aliases": [], "retired": false }
] })json";

constexpr TypeId XoType{0, 0x7a1};
constexpr TypeId YoType{0, 0x7a3};

// 타입·컴파일·Registry·runtime 한 벌이다(소멸 때 Registry를 닫고 클래스를 해제한다).
struct Bench {
    Bench() noexcept
        : types(allocator), registration(types, allocator), schema(allocator), compiled(allocator),
          registry(allocator, types, {0x5347, 1}), access(registry.OwnerAccess()),
          runtime(allocator, registry, access), reason(allocator) {
        prepared = Prepare();
    }

    ~Bench() noexcept {
        static_cast<void>(registry.Shutdown(access));
        static_cast<void>(runtime.UnregisterClasses());
    }

    bool Prepare() noexcept {
        if (!generated::ReflectionTestFixtures::RegisterModuleTypes(registration) ||
            !ExpandSchema(types, Span<const NamedTypeId>(), SchemaText, schema)) {
            return FailWith("schema", schema.View());
        }

        if (!compiled.BuildPair(schema.View(), "Lib.spark", LibProgram, "Main.spark", MainProgram,
                                Manifest)) {
            return FailWith("compile", compiled.FirstDiagnostic());
        }

        modules[0] = compiled.Module(0);
        modules[1] = compiled.Module(1);
        return modules[0] != nullptr && modules[1] != nullptr;
    }

    Span<const sparks::BytecodeModule* const> Group() const noexcept {
        return Span<const sparks::BytecodeModule* const>(modules, 2);
    }

    // 묶음을 더한다(linked에 링크 모듈).
    bool Add(Array<const sparks::VmLinkedModule*>& linked) noexcept {
        reason.Clear();
        return runtime.AddModules(Group(), linked, reason).IsOk() || FailWith("add", reason.View());
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration registration;
    StringBuilder<SchemaBytes> schema;
    Compiled compiled;
    ObjectRegistry registry;
    ObjectAccessContext access;
    ScriptRuntime runtime;
    StringBuilder<512> reason;
    const sparks::BytecodeModule* modules[2] = {};
    bool prepared = false;
};

} // namespace

// 뒤 모듈(Main)의 탐침 대조가 어긋나면 앞 모듈(Lib)의 등록까지 되돌린다: 클래스 수·TypeRegistry가
// 그대로다. RemoveAddedModules로 링크를 빼면 같은 묶음을 같은 runtime에 다시 더해 등록할 수 있다.
TEST(ScriptModuleGroup_ProbeFailureUndoesGroup) {
    Bench bench;
    REQUIRE(bench.prepared);
    Array<const sparks::VmLinkedModule*> linked(bench.allocator);
    REQUIRE(bench.Add(linked));
    REQUIRE(linked.Size() == 2);
    bench.runtime.InjectProbe(2, ScriptRuntime::ProbeInjection::Fail);
    CHECK(bench.runtime.RegisterClasses(linked.View(), bench.reason).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(bench.reason.View().Contains("Sparks class 'Yo'"));
    CHECK(bench.runtime.InjectedProbeCount() == 2);
    CHECK(bench.runtime.ClassCount() == 0);
    CHECK(!bench.types.Acquire(XoType));
    CHECK(!bench.types.Acquire(YoType));

    bench.runtime.RemoveAddedModules(linked.View());
    CHECK(bench.runtime.ModuleCount() == 0);
    bench.runtime.InjectProbe(0, ScriptRuntime::ProbeInjection::None);
    REQUIRE(bench.Add(linked));
    if (!bench.runtime.RegisterClasses(linked.View(), bench.reason)) {
        FailWith("register", bench.reason.View());
    }

    CHECK(bench.runtime.ClassCount() == 2);
    CHECK(bench.runtime.InjectedProbeCount() == 2);
    CHECK(bench.types.Acquire(XoType));
    CHECK(bench.types.Acquire(YoType));
}

// 탐침 객체를 회수하지 못하면(Hold) 그 타입은 되돌릴 수 없으므로 등록을 그대로 두고 남은 탐침
// 대조를 건너뛴다(Warning에 원인).
TEST(ScriptModuleGroup_HeldProbeSkipsRemainingChecks) {
    ManualScriptLogs logs;
    LogInstallScope installed(logs.logs);
    Bench bench;
    REQUIRE(bench.prepared);
    Array<const sparks::VmLinkedModule*> linked(bench.allocator);
    REQUIRE(bench.Add(linked));
    bench.runtime.InjectProbe(1, ScriptRuntime::ProbeInjection::Hold);
    if (!bench.runtime.RegisterClasses(linked.View(), bench.reason)) {
        FailWith("register", bench.reason.View());
    }

    CHECK(bench.runtime.ClassCount() == 2);
    CHECK(bench.runtime.InjectedProbeCount() == 1);
    logs.Pump();
    CHECK(CapturedScriptLogs.Contains("Sparks class Xo: the defaults probe object could not be "
                                      "collected (Busy)"));
    CHECK(CapturedScriptLogs.Contains("remaining class defaults checks of this registration are "
                                      "skipped"));
    CHECK(bench.registry.Collect(bench.access));
}

// 같은 클래스 ID를 가진 두 모듈의 묶음은 둘째 클래스의 TypeRegistry 등록이 거부하고 묶음 전체를
// 되돌린다(순서 계산은 처음 선언만 본다 — 거부는 등록이 한다).
TEST(ScriptModuleGroup_DuplicateClassIdIsRefused) {
    Bench bench;
    REQUIRE(bench.prepared);
    auto* main = const_cast<sparks::BytecodeModule*>(bench.modules[1]);
    REQUIRE(main->classes.Size() == 1);
    main->classes[0].id = bench.modules[0]->classes[0].id;
    Array<const sparks::VmLinkedModule*> linked(bench.allocator);
    REQUIRE(bench.Add(linked));
    CHECK(!bench.runtime.RegisterClasses(linked.View(), bench.reason));
    CHECK(bench.runtime.ClassCount() == 0);
    CHECK(!bench.types.Acquire(XoType));
    bench.runtime.RemoveAddedModules(linked.View());
    CHECK(bench.runtime.ModuleCount() == 0);
}

} // namespace script_module_group_probe_tests_file

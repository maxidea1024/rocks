#include <ReflectionTestFixtures/MathFixture.generated.h>
#include <ReflectionTestFixtures/ReflectionTestFixtures.module.generated.h>
#include <Core/Error.h>
#include <Core/Memory/SystemAllocator.h>
#include <Object/ModuleRegistration.h>
#include <Object/ObjectRegistry.h>
#include <ScriptRuntime/ScriptRuntime.h>
#include <TestSupport/Test.h>
#include "ScriptRuntimeTestSupport.h"

// 클래스 코드의 해시(ScriptRuntime::ClassCodeHash) 시험이다(Docs/Design/Terrain 18.7절): 자기
// 모듈과 import하는 모듈의 본문이 바뀌면 달라지고, 주석과 상관없는 모듈로는 달라지지 않는다.
using namespace rocks;
using namespace rocks::test::script_runtime;
using reflection_fixture::MathTarget;
namespace script_code_hash_tests_file {

namespace {

constexpr usize SchemaBytes = 1024;
constexpr TypeId CounterType{0, 0x701};

constexpr StringView SchemaText =
    R"({ "format": 1, "package": "Rocks", "module": "Fixture", "types": [
{ "name": "Actor", "id": @{MathTarget}, "kind": "object", "scriptExtensible": true } ] })";

constexpr StringView Manifest = R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Main.Counter", "id": "00000000000000000000000000000701", "aliases": [], "retired": false }
] })json";

constexpr StringView LibOne = R"(fn Step(): int {
    return 1;
}
)";

constexpr StringView LibTwo = R"(fn Step(): int {
    return 2;
}
)";

// LibOne에 주석과 빈 줄을 더했다.
constexpr StringView LibNoted = R"(// 한 걸음이다.

fn Step(): int {
    return 1; // 한 칸
}
)";

constexpr StringView MainImports = R"(import Lib;

class Counter : Actor {
    fn Next(): int {
        return Step() + 1;
    }
}
)";

constexpr StringView MainAlone = R"(class Counter : Actor {
    fn Next(): int {
        return 1;
    }
}
)";

constexpr StringView MainAloneTwo = R"(class Counter : Actor {
    fn Next(): int {
        return 2;
    }
}
)";

// Lib와 Main을 링크한 runtime 하나다.
struct CodeScene {
    CodeScene(StringView lib, StringView main) noexcept
        : types(allocator), registration(types, allocator), schema(allocator), compiled(allocator),
          registry(allocator, types, {0x434f4445, 1}), access(registry.OwnerAccess()),
          runtime(allocator, registry, access, nullptr), reason(allocator) {
        ready = Prepare(lib, main);
    }

    ~CodeScene() {
        static_cast<void>(registry.Shutdown(access));
        static_cast<void>(runtime.UnregisterClasses());
    }

    bool Prepare(StringView lib, StringView main) noexcept {
        if (!generated::ReflectionTestFixtures::RegisterModuleTypes(registration) ||
            !ExpandSchema(types, Span<const NamedTypeId>(), SchemaText, schema)) {
            return FailWith("schema", schema.View());
        }

        if (!compiled.BuildPair(schema.View(), "Lib.spark", lib, "Main.spark", main, Manifest)) {
            return FailWith("compile", compiled.FirstDiagnostic());
        }

        for (uint32 index = 0; index < 2; ++index) {
            auto linked = runtime.AddModule(*compiled.Module(index), reason);
            if (!linked || !runtime.RegisterClasses(*linked.Value(), reason)) {
                return FailWith("link", reason.View());
            }
        }

        return true;
    }

    ContentHash CodeOf(TypeId type) const noexcept {
        auto hash = runtime.ClassCodeHash(type);
        CHECK(hash);
        return hash ? hash.Value() : ContentHash{};
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration registration;
    StringBuilder<SchemaBytes> schema;
    Compiled compiled;
    ObjectRegistry registry;
    ObjectAccessContext access;
    ScriptRuntime runtime;
    StringBuilder<256> reason;
    bool ready = false;
};

ContentHash CodeHashOf(StringView lib, StringView main) noexcept {
    CodeScene scene(lib, main);
    CHECK(scene.ready);
    return scene.ready ? scene.CodeOf(CounterType) : ContentHash{};
}

} // namespace

// import하는 모듈의 본문은 들고, 주석과 줄의 자리는 들지 않는다.
TEST(ScriptCodeHash_FollowsImportedBodies) {
    const ContentHash first = CodeHashOf(LibOne, MainImports);
    CHECK((first != ContentHash{}));
    CHECK(CodeHashOf(LibOne, MainImports) == first);
    CHECK(CodeHashOf(LibNoted, MainImports) == first);
    CHECK(CodeHashOf(LibTwo, MainImports) != first);
}

// import하지 않는 모듈은 들지 않고, 자기 모듈의 본문은 든다.
TEST(ScriptCodeHash_SkipsUnrelatedModules) {
    const ContentHash first = CodeHashOf(LibOne, MainAlone);
    CHECK((first != ContentHash{}));
    CHECK(CodeHashOf(LibTwo, MainAlone) == first);
    CHECK(CodeHashOf(LibOne, MainAloneTwo) != first);
}

// 다시 불러오면 새 코드의 값이다.
TEST(ScriptCodeHash_ChangesWithReload) {
    SystemAllocator allocator;
    // runtime이 다시 읽은 bytecode를 빌리므로 장면보다 오래 산다.
    Compiled next(allocator);
    CodeScene scene(LibOne, MainImports);
    REQUIRE(scene.ready);
    const ContentHash first = scene.CodeOf(CounterType);
    REQUIRE(next.BuildPair(scene.schema.View(), "Lib.spark", LibTwo, "Main.spark", MainImports,
                           Manifest));
    const sparks::BytecodeModule* const modules[] = {next.Module(0), next.Module(1)};
    const uint32 reloads = scene.runtime.ReloadCount();
    REQUIRE(scene.runtime.ReloadModules(modules, sparks::VmReloadExecutions::Cancel, scene.reason));
    CHECK(scene.runtime.ReloadCount() != reloads);
    CHECK(scene.CodeOf(CounterType) != first);
    CHECK(scene.CodeOf(CounterType) == CodeHashOf(LibTwo, MainImports));
}

// Sparks 클래스가 아니면 0이다.
TEST(ScriptCodeHash_NativeClassIsZero) {
    CodeScene scene(LibOne, MainImports);
    REQUIRE(scene.ready);
    CHECK((scene.CodeOf(TypeIdOf<MathTarget>()) == ContentHash{}));
    CHECK((scene.CodeOf(TypeId{0, 0x7ff}) == ContentHash{}));
}

} // namespace script_code_hash_tests_file

// 편집 World의 Sparks 프로그램에서 brush의 코드를 읽는 시험이다(Docs/Design/Terrain 18.7절 — 에디터
// 데이터 빌드).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include <Core/Error.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <Core/Text/StringBuilder.h>
#include <Object/ModuleRegistration.h>
#include <Object/TypeRegistry.h>
#include <ScriptRuntime/ScriptRuntime.h>
#include <ScriptWorld/ScriptSession.h>
#include <ScriptWorld/ScriptWorldModule.h>
#include <ScriptWorld/ScriptWorldSubsystem.h>
#include <TerrainEditor/TerrainBrushScripts.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/World.h>

#include "../../../Runtime/ScriptRuntime/Tests/NamedProgramTestSupport.h"
#include "../../../Runtime/ScriptWorld/Tests/ScriptWorldTestSupport.h"

namespace rocks::test::terrain_editor::brush_scripts_tests_file {

namespace {

using namespace script_runtime;

constexpr StringView ScriptsSchema =
    R"({ "format": 1, "package": "Rocks", "module": "Fixture", "types": [
{ "name": "Actor", "id": @{Actor}, "kind": "object", "scriptExtensible": true } ] })";

constexpr StringView ScriptsFirst = R"(class Shape : Actor {
    fn Height(): int { return 1; }
}
)";

constexpr StringView ScriptsNext = R"(class Shape : Actor {
    fn Height(): int { return 2; }
}
)";

constexpr StringView ScriptsNames[] = {"Shape"};
constexpr NamedProgram ScriptsFirstSource{.text = ScriptsFirst, .names = ScriptsNames};
constexpr NamedProgram ScriptsNextSource{.text = ScriptsNext, .names = ScriptsNames};

// session을 묶은 편집 World다. withScripts가 거짓이면 스크립트 없이 연다.
struct ScriptsFixture {
    explicit ScriptsFixture(bool withScripts) noexcept
        : types(allocator), modules(types, allocator), first(allocator), next(allocator),
          session(allocator), reason(allocator) {
        ready = Prepare(withScripts);
    }

    ~ScriptsFixture() {
        if (world) {
            CHECK(world->Shutdown().IsOk());
            if (session.BoundWorld() == world.Get()) {
                CHECK(session.EndWorld(*world, ScriptWorldEnd::Travel).IsOk());
            }

            world.Reset();
        }

        CHECK(session.Close().IsOk());
        CHECK(modules.Unregister().IsOk());
    }

    bool Prepare(bool withScripts) noexcept {
        if (!RegisterWorldTypes(modules) || !RegisterScriptWorldTypes(modules)) {
            return FailWith("register", "types");
        }

        const sparks::BytecodeModule* const module = CompileProgram(
            types, allocator, first, ScriptsFirstSource, ScriptsSchema, Span<const NamedTypeId>());
        if (module == nullptr || !session.AddModule(*module, reason)) {
            return FailWith("module", reason.View());
        }

        const WorldSubsystemType subsystems[] = {ScriptWorldSubsystem::Type()};
        WorldDesc desc;
        desc.name = "BrushScripts";
        desc.context = {0x42525343ull, 1};
        desc.kind = WorldKind::Editor;
        desc.timeStep = {1.0 / 60.0, 0.25, 8};
        if (withScripts) {
            desc.subsystems = subsystems;
            desc.outerSubsystems = {&script_world::FindSession, &session};
        }

        auto created = UniquePtr<World>::TryMake(allocator, allocator, types, desc);
        if (!created) {
            return FailWith("world", ErrorCodeName(created.Error()));
        }

        world = Move(created.Value());
        return world->Initialize().IsOk() || FailWith("world", "Initialize");
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    Compiled first;
    Compiled next;
    ScriptSession session;
    StringBuilder<256> reason;
    UniquePtr<World> world;
    bool ready = false;
};

} // namespace

// 프로그램이 묶인 뒤 처음과, 다시 불러온 뒤에만 바뀌었다고 한다. 코드가 바뀐 클래스는 해시가
// 다르다.
TEST(TerrainBrushScripts_FollowReload) {
    ScriptsFixture fixture(true);
    REQUIRE(fixture.ready);
    REQUIRE(fixture.session.BoundWorld() == fixture.world.Get());
    TerrainBrushScripts scripts(*fixture.world);
    CHECK(scripts.TakeReload());
    CHECK(!scripts.TakeReload());
    const TypeId shape = ScriptsFirstSource.ClassId("Shape");
    auto before = scripts.CodeHash(shape);
    REQUIRE(before);
    CHECK((before.Value() != ContentHash{}));
    auto known = scripts.CodeHash(shape);
    CHECK(known && known.Value() == before.Value());
    auto native = scripts.CodeHash(TypeIdOf<Actor>());
    CHECK((native && native.Value() == ContentHash{}));

    const sparks::BytecodeModule* const module =
        CompileProgram(fixture.types, fixture.allocator, fixture.next, ScriptsNextSource,
                       ScriptsSchema, Span<const NamedTypeId>());
    REQUIRE(module != nullptr);
    const sparks::BytecodeModule* const modules[] = {module};
    REQUIRE(fixture.session.Runtime()->ReloadModules(modules, sparks::VmReloadExecutions::Cancel,
                                                     fixture.reason));
    // 알리기 전에 물어도 새 코드의 값이다.
    auto after = scripts.CodeHash(shape);
    CHECK(after && after.Value() != before.Value());
    CHECK(scripts.TakeReload());
    CHECK(!scripts.TakeReload());
}

// 스크립트 없이 연 World에서는 0이고 바뀌지 않는다.
TEST(TerrainBrushScripts_WorldWithoutScripts) {
    ScriptsFixture fixture(false);
    REQUIRE(fixture.ready);
    TerrainBrushScripts scripts(*fixture.world);
    CHECK(!scripts.TakeReload());
    auto hash = scripts.CodeHash(ScriptsFirstSource.ClassId("Shape"));
    CHECK((hash && hash.Value() == ContentHash{}));
}

} // namespace rocks::test::terrain_editor::brush_scripts_tests_file

#endif // ROCKS_WITH_EDITOR_DATA

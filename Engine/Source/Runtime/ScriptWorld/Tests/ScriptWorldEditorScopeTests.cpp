#include <Base/Compiler.h>
#include <ReflectionTestFixtures/FunctionFixture.generated.h>
#include <ReflectionTestFixtures/ReflectionTestFixtures.module.generated.h>
#include <ReflectionTestFixtures/ScriptOverrideFixture.generated.h>
#include <Core/Error.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Object/EditorButtons.h>
#include <Object/EditorScriptScope.h>
#include <Object/EditorWriteObserver.h>
#include <Object/ModuleRegistration.h>
#include <Object/ObjectRegistry.h>
#include <Object/PropertyPath.h>
#include <ScriptRuntime/ScriptRuntime.h>
#include <ScriptRuntime/Tests/ScriptRuntimeTestSupport.h>
#include <ScriptWorld/ScriptSession.h>
#include <ScriptWorld/ScriptWorldModule.h>
#include <ScriptWorld/ScriptWorldSubsystem.h>
#include <ScriptWorld/Tests/ScriptWorldTestSupport.h>
#include <SparksVm/Vm.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/World.h>

// 편집 호출 구간의 끝에서 끝까지의 시험이다(Docs/Design/ScriptRuntime/55-EI13.ko.md 55.3절):
// ScriptSession이 묶은 실제 편집 World에서 C++이 재정의 함수를 부른다. 구간 안에서만 Sparks 구현이
// 돌고, 수명 hook은 구간이 열려 있어도 돌지 않으며, `Launch`는 fault다. 같은 session이 뒤에 Game
// World에 묶이면 구간 없이 돌고 시계도 다시 간다.
using namespace rocks;
using namespace rocks::test::script_runtime;
using namespace rocks::test::script_world;
using reflection_fixture::ScriptOverrideBase;
namespace script_world_editor_scope_tests_file {

namespace {

constexpr usize ScopeSchemaBytes = 2048;
constexpr double ScopeFrame = 1.0 / 60.0;
constexpr int32 LaunchStart = -1; // Brush.Score가 실행을 떼어 내는 인자

constexpr StringView ScopeSchemaText =
    R"({ "format": 1, "package": "Rocks", "module": "Fixture", "types": [
{ "name": "Actor", "id": @{Actor}, "kind": "object", "scriptExtensible": true, "functions": [
  { "name": "RequestDestroy", "id": @{Actor:RequestDestroy}, "deferred": true } ] },
{ "name": "Probe", "id": @{ScriptOverrideBase}, "kind": "object", "scriptExtensible": true, "functions": [
  { "name": "Score", "id": @{ScriptOverrideBase:Score}, "overridable": true, "parameters": [ { "name": "start", "type": "int32" } ], "returns": "int32" } ] }
] })";

constexpr StringView ScopeProgram = R"(class Brush : Probe {
    var Strokes: int32 = 0;

    override fn Score(start: int32): int32 {
        if (start < 0) {
            Launch(Later());
        }

        Strokes += 1;
        return start * 10 + Strokes;
    }

    async fn Later() {
        await NextTick();
        Strokes += 100;
    }
}

class Marker : Actor {
    var Ran: int32 = 0;

    on Awake() {
        Ran += 1;
    }

    on Start() {
        Ran += 10;
    }

    on Tick() {
        Ran += 100;
    }

    @editorButton fn Remove() {
        Ran = 5;
        RequestDestroy();
        Ran = 6;
    }
}
)";

constexpr TypeId BrushType{0, 0x1b01};
constexpr TypeId MarkerType{0, 0x1b02};
constexpr Guid RanId{0, 0x1b11};
constexpr Guid RemoveId{0, 0x1b13};

constexpr StringView ScopeManifest = R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Main.Brush", "id": "00000000000000000000000000001b01", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Main.Marker", "id": "00000000000000000000000000001b02", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Brush.Strokes", "id": "00000000000000000000000000001b12", "aliases": [], "retired": false },
{ "kind": "function", "name": "Game/Main.Marker.Remove", "id": "00000000000000000000000000001b13", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Marker.Ran", "id": "00000000000000000000000000001b11", "aliases": [], "retired": false }
] })json";

constexpr StringView ScopePackage = R"({ name: "Game", sparks: 1, profile: "full" })";

const WorldSubsystemType ScopeSubsystems[] = {ScriptWorldSubsystem::Type()};

// 타입·컴파일·session과 World 한 벌이다. 소멸은 World 끝내기 → session → 타입 순이다.
struct ScopeFixture {
    ScopeFixture() noexcept
        : types(allocator), modules(types, allocator), schema(allocator), compiled(allocator),
          session(allocator), reason(allocator) {
    }

    ~ScopeFixture() {
        End();
        CHECK(session.Close().IsOk());
        CHECK(modules.Unregister().IsOk());
    }

    bool Prepare() noexcept {
        if (!RegisterWorldTypes(modules) || !RegisterScriptWorldTypes(modules) ||
            !generated::ReflectionTestFixtures::RegisterModuleTypes(modules)) {
            return FailWith("register", "types");
        }

        if (!ExpandSchema(types, Span<const NamedTypeId>(), ScopeSchemaText, schema)) {
            return FailWith("schema", schema.View());
        }

        const sparks::BytecodeModule* const module =
            compiled.Build(schema.View(), ScopeProgram, "Main.spark", ScopeManifest, ScopePackage);
        if (module == nullptr) {
            return FailWith("compile", compiled.FirstDiagnostic());
        }

        return session.AddModule(*module, reason) ? true : FailWith("module", reason.View());
    }

    bool Open(WorldKind kind) noexcept {
        WorldDesc desc;
        desc.name = "EditorScope";
        desc.context = {0x53434f50ull, ++made};
        desc.kind = kind;
        desc.timeStep = {ScopeFrame, 0.25, 8};
        desc.subsystems = ScopeSubsystems;
        desc.outerSubsystems = {&FindSession, &session};
        auto created = UniquePtr<World>::TryMake(allocator, allocator, types, desc);
        if (!created) {
            return FailWith("world", ErrorCodeName(created.Error()));
        }

        world = Move(created.Value());
        if (auto initialized = world->Initialize(); !initialized) {
            return FailWith("initialize", ErrorCodeName(initialized.Error()));
        }

        // 편집 World는 스크립트를 묶지 못해도 열린다. 그러면 시험할 것이 없다.
        if (session.BoundWorld() != world.Get()) {
            return FailWith("bind", "the session is not bound to the World");
        }

        return kind == WorldKind::Editor || world->BeginPlay().IsOk() ||
               FailWith("world", "BeginPlay");
    }

    // 지금 World를 travel처럼 끝낸다.
    void End() noexcept {
        if (!world) {
            return;
        }

        CHECK(world->Shutdown().IsOk());
        if (session.BoundWorld() == world.Get()) {
            CHECK(session.EndWorld(*world, ScriptWorldEnd::Travel).IsOk());
        }

        world.Reset();
    }

    // World의 Registry에 Brush를 만들고 C++ 포인터를 돌려준다(root가 붙잡는다 — 실패하면 null).
    ScriptOverrideBase* MakeBrush(RootRef<ScriptOverrideBase>& root) noexcept {
        auto created = world->Objects().NewObject<ScriptOverrideBase>(world->Access(), BrushType);
        if (!created) {
            static_cast<void>(FailWith("brush", ErrorCodeName(created.Error())));
            return nullptr;
        }

        root = Move(created.Value());
        auto borrow =
            world->Objects().ResolveForWrite<ScriptOverrideBase>(world->Access(), root.Handle());
        if (!borrow) {
            return nullptr;
        }

        auto target = borrow.Value().Get();
        return target ? target.Value() : nullptr;
    }

    int64 Ran(ObjectHandle marker) noexcept {
        FieldValue value(allocator);
        const PathStep step{RanId};
        auto read = PathRead(world->Objects(), world->Access(), marker,
                             PropertyPath{Span<const PathStep>(&step, 1)}, value);
        return read ? value.signedInteger : -1;
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    StringBuilder<ScopeSchemaBytes> schema;
    Compiled compiled;
    ScriptSession session;
    StringBuilder<256> reason;
    UniquePtr<World> world;
    uint64 made = 0;
};

} // namespace

// 편집 World: 구간 밖은 C++ 구현, 안은 Sparks 구현이다. 구간이 열린 채 World를 Tick해도 수명 hook은
// 돌지 않는다.
TEST(ScriptWorldEditorScope_RunsOnlyTheCalledOverride) {
    Logs logs;
    ScopeFixture fixture;
    REQUIRE(fixture.Prepare());
    REQUIRE(fixture.Open(WorldKind::Editor));
    CHECK(fixture.session.Runtime()->Session().ClockStopped());
    {
        RootRef<ScriptOverrideBase> root;
        ScriptOverrideBase* const brush = fixture.MakeBrush(root);
        REQUIRE(brush != nullptr);
        auto marker = fixture.world->SpawnActor(MarkerType);
        REQUIRE(marker);
        CHECK(brush->Score(3) == 4);
        CHECK(brush->calls == 1);
        {
            EditorScriptScope scope(fixture.world->Objects());
            CHECK(brush->Score(3) == 31);
            CHECK(brush->Score(3) == 32);
            REQUIRE(fixture.world->Tick(ScopeFrame));
            REQUIRE(fixture.world->Tick(ScopeFrame));
            CHECK(fixture.Ran(marker.Value()) == 0);
        }

        CHECK(brush->Score(3) == 4);
        CHECK(brush->calls == 2);
    }

    CHECK(fixture.session.Runtime()->Session().Faults().IsEmpty());
    CHECK(logs.Warnings() == 0);
}

// 구간 안의 `Launch`는 그 자리의 fault이고 C++ 구현이 대신 돈다. 원인 로그가 남고, 객체는 격리되지
// 않아 다음 호출이 Sparks 구현이다.
TEST(ScriptWorldEditorScope_LaunchIsRefused) {
    Logs logs;
    ScopeFixture fixture;
    REQUIRE(fixture.Prepare());
    REQUIRE(fixture.Open(WorldKind::Editor));
    {
        RootRef<ScriptOverrideBase> root;
        ScriptOverrideBase* const brush = fixture.MakeBrush(root);
        REQUIRE(brush != nullptr);
        EditorScriptScope scope(fixture.world->Objects());
        for (int32 round = 0; round < 4; ++round) {
            CHECK(brush->Score(LaunchStart) == LaunchStart + 1);
        }

        CHECK(brush->Score(3) == 31);
    }

    const auto faults = fixture.session.Runtime()->Session().Faults();
    REQUIRE(faults.Size() == 1);
    CHECK(faults[0].kind == sparks::VmFaultKind::ClockStopped);
    CHECK(faults[0].count == 4);
    CHECK(logs.Contains("cannot wait or use Launch in an edited world"));
}

// 같은 session이 편집 World 뒤 Game World에 묶이면 구간 없이 Sparks 구현이고, 떼어 낸 실행이 다음
// 프레임에 끝난다.
TEST(ScriptWorldEditorScope_GameWorldRunsAgain) {
    Logs logs;
    ScopeFixture fixture;
    REQUIRE(fixture.Prepare());
    REQUIRE(fixture.Open(WorldKind::Editor));
    fixture.End();
    REQUIRE(fixture.Open(WorldKind::Game));
    CHECK(!fixture.session.Runtime()->Session().ClockStopped());
    {
        RootRef<ScriptOverrideBase> root;
        ScriptOverrideBase* const brush = fixture.MakeBrush(root);
        REQUIRE(brush != nullptr);
        CHECK(brush->Score(LaunchStart) == LaunchStart * 10 + 1);
        REQUIRE(fixture.world->Tick(ScopeFrame));
        REQUIRE(fixture.world->Tick(ScopeFrame));
        CHECK(brush->Score(0) == 102);
        CHECK(brush->calls == 0);
    }

    CHECK(fixture.session.Runtime()->Session().Faults().IsEmpty());
}

#if ROCKS_WITH_EDITOR_DATA
// 실행 취소로 기록하는 버튼이 자기 Actor를 지우려 하면 그 자리의 EditRefused fault이고 Actor는
// 남는다. 앞서 바꾼 필드는 바꾸기 전에 관찰자에게 알려졌다.
TEST(ScriptWorldEditorScope_ButtonCannotDestroyItsActor) {
    class Observer final : public EditorWriteObserver {
    public:
        Result<void> OnBeforeWrite(ObjectHandle object,
                                   EditorWriteCertainty certainty) noexcept override {
            if (certainty == EditorWriteCertainty::Writes) {
                last = object;
            }

            return Result<void>::Success();
        }

        ObjectHandle last{};
    };

    Logs logs;
    ScopeFixture fixture;
    REQUIRE(fixture.Prepare());
    REQUIRE(fixture.Open(WorldKind::Editor));
    World& world = *fixture.world;
    auto marker = world.SpawnActor(MarkerType);
    REQUIRE(marker);
    Observer observer;
    {
        EditorScriptScope scope(world.Objects(), observer);
        ObjectAccessScope access(world.Access());
        const EditorButtonOutcome pressed =
            CallEditorButton(world.Objects(), world.Access(), marker.Value(), RemoveId);
        CHECK(!pressed.finished && pressed.error == ErrorCode::Unsupported);
    }

    CHECK(observer.last == marker.Value());
    CHECK(world.HasActor(marker.Value()));
    CHECK(fixture.Ran(marker.Value()) == 5);
    const auto faults = fixture.session.Runtime()->Session().Faults();
    REQUIRE(faults.Size() == 1);
    CHECK(faults[0].kind == sparks::VmFaultKind::EditRefused);
    CHECK(logs.Contains("Destroying an actor was refused"));
}
#endif

} // namespace script_world_editor_scope_tests_file

#include <Core/Error.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Object/ModuleRegistration.h>
#include <Object/PropertyPath.h>
#include <ScriptRuntime/ScriptRuntime.h>
#include <ScriptRuntime/Tests/ScriptRuntimeTestSupport.h>
#include <ScriptWorld/ScriptSession.h>
#include <ScriptWorld/ScriptWorldModule.h>
#include <ScriptWorld/ScriptWorldSubsystem.h>
#include <ScriptWorld/Tests/ScriptWorldTestSupport.h>
#include <Tags/TagDictionary.h>
#include <Tags/TagDictionaryBuilder.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/World.h>

// 레벨 편집 World의 Sparks 시험이다(Docs/Design/ScriptRuntime/35-EI6f.ko.md 32.102절 f3-D3·32.104절
// f3-D10·f3-D11·32.105절): 바깥 session을 받은 Editor World는 서비스가 생겨 Sparks 클래스를
// 등록하고 객체를 만들지만 수명 hook은 돌지 않는다(편집 모드), 같은 session이 뒤에 Game World에
// 묶이면 hook이 돈다. 묶기가 실패해도 편집 World는 Error 한 줄과 함께 열리고(Game World는 실패),
// 다시 묶기 실패는 session을 닫아 등록된 형을 내린다(레벨 읽기가 그 Actor를 건너뛰게).
using namespace rocks;
using namespace rocks::test::script_runtime;
using namespace rocks::test::script_world;
namespace script_world_editor_tests_file {

namespace {

constexpr double Frame = 1.0 / 60.0;

constexpr StringView TagSource = R"({ tags: [ { name: "Item.Key" } ] })";

constexpr StringView SchemaText =
    R"({ "format": 1, "package": "Rocks", "module": "Fixture", "types": [
{ "name": "Actor", "id": @{Actor}, "kind": "object", "scriptExtensible": true }
] })";

// Awake가 Woke를 1로 둔다(편집 World에서는 돌지 않는다).
constexpr StringView Program = R"(class Marker : Actor {
    var Seeded: int = 7;
    var Woke: int = 0;

    on Awake() {
        Woke = 1;
    }
}
)";

constexpr StringView Manifest = R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Main.Marker", "id": "00000000000000000000000000000e01", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Marker.Seeded", "id": "00000000000000000000000000000e11", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Marker.Woke", "id": "00000000000000000000000000000e12", "aliases": [], "retired": false }
] })json";

constexpr TypeId MarkerType{0, 0xe01};
constexpr Guid SeededId{0, 0xe11};
constexpr Guid WokeId{0, 0xe12};

const WorldSubsystemType ScriptOnly[] = {ScriptWorldSubsystem::Type()};

// 늘 거부하는 확장 install이다(묶기 실패 장면).
Result<void> RefuseInstall(void*, ScriptSession&, ScriptRuntime&,
                           StringBuilderBase& reason) noexcept {
    reason.Append("the test extension refuses to install");
    return Result<void>::Failure(ErrorCode::Unsupported);
}

bool BuildEditorDictionary(Allocator& allocator, tags::TagDictionary& dictionary) noexcept {
    tags::TagDictionaryBuilder builder(allocator);
    StringBuilder<256> report(allocator);
    if (!builder.TryAddText(TagSource, "World.json5") || !builder.TryBuild(dictionary, report)) {
        return FailWith("tags", report.View());
    }

    return true;
}

// 타입·사전 둘·컴파일·session 한 벌이다. 소멸은 Shutdown → EndWorld → World 소멸 → session → 타입
// 순이다.
struct Fixture {
    Fixture() noexcept
        : types(allocator), modules(types, allocator), schema(allocator), compiled(allocator),
          dictionary(allocator), otherDictionary(allocator), session(allocator), reason(allocator) {
        prepared = Prepare();
    }

    ~Fixture() {
        End();
        CHECK(session.Close().IsOk());
        CHECK(modules.Unregister().IsOk());
    }

    bool Prepare() noexcept {
        if (!RegisterWorldTypes(modules) || !RegisterScriptWorldTypes(modules)) {
            return FailWith("register", "World types");
        }

        if (!BuildEditorDictionary(allocator, dictionary) ||
            !BuildEditorDictionary(allocator, otherDictionary)) {
            return false;
        }

        if (!ExpandSchema(types, Span<const NamedTypeId>(), SchemaText, schema)) {
            return FailWith("schema", schema.View());
        }

        module = compiled.Build(schema.View(), Program, "Main.spark", Manifest);
        if (module == nullptr) {
            return FailWith("compile", compiled.FirstDiagnostic());
        }

        return session.AddModule(*module, reason) ? true : FailWith("module", reason.View());
    }

    // World 하나를 만든다(kind 종류, tags는 그 World가 빌리는 사전).
    bool Make(WorldKind kind, const tags::TagDictionary* tags) noexcept {
        WorldDesc desc;
        desc.name = "Edited";
        desc.context = {0x45444954ull, ++made};
        desc.kind = kind;
        desc.timeStep = {Frame, 0.25, 8};
        desc.subsystems = ScriptOnly;
        desc.outerSubsystems = {&FindSession, &session};
        desc.tags = tags;
        auto created = UniquePtr<World>::TryMake(allocator, allocator, types, desc);
        if (!created) {
            return FailWith("world", "create");
        }

        world = Move(created.Value());
        return true;
    }

    // 지금 World를 travel처럼 끝낸다(묶였으면 푼다 — 레벨 편집 세션의 World 끝 hook과 같다).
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

    int64 Read(ObjectHandle object, Guid field) noexcept {
        FieldValue value(allocator);
        const PathStep step{field};
        auto read = PathRead(world->Objects(), world->Access(), object,
                             PropertyPath{Span<const PathStep>(&step, 1)}, value);
        return read ? value.signedInteger : -1;
    }

    bool MarkerRegistered() noexcept {
        return types.Acquire(MarkerType).IsOk();
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    StringBuilder<1024> schema;
    Compiled compiled;
    tags::TagDictionary dictionary;
    tags::TagDictionary otherDictionary;
    const sparks::BytecodeModule* module = nullptr;
    ScriptSession session;
    StringBuilder<256> reason;
    UniquePtr<World> world;
    uint64 made = 0;
    bool prepared = false;
};

} // namespace

// 편집 World(f3-D3·f3-D10): 서비스가 생겨 클래스를 등록하고 Actor를 만든다(필드 기본값), Awake
// hook은 돌지 않는다. travel 뒤 다른 편집 World가 다시 묶고, 같은 session이 Game World에 묶이면
// 편집 모드가 풀려 hook이 돈다.
TEST(ScriptWorld_EditorWorldRegistersWithoutRunning) {
    Logs logs;
    Fixture fixture;
    REQUIRE(fixture.prepared);
    REQUIRE(fixture.Make(WorldKind::Editor, &fixture.dictionary));
    REQUIRE(fixture.world->Initialize());
    ScriptWorldSubsystem* service = fixture.world->GetSubsystem<ScriptWorldSubsystem>();
    REQUIRE(service != nullptr);
    CHECK(service->Session() == &fixture.session);
    CHECK(fixture.session.BoundWorld() == fixture.world.Get());
    REQUIRE(fixture.session.Runtime() != nullptr);
    CHECK(fixture.session.Runtime()->EditMode());
    CHECK(fixture.MarkerRegistered());
    auto marker = fixture.world->SpawnActor(MarkerType);
    REQUIRE(marker);
    CHECK(fixture.Read(marker.Value(), SeededId) == 7);
    CHECK(fixture.Read(marker.Value(), WokeId) == 0);
    fixture.End();

    REQUIRE(fixture.Make(WorldKind::Editor, &fixture.dictionary));
    REQUIRE(fixture.world->Initialize());
    CHECK(fixture.session.BoundWorld() == fixture.world.Get());
    auto again = fixture.world->SpawnActor(MarkerType);
    REQUIRE(again);
    CHECK(fixture.Read(again.Value(), WokeId) == 0);
    fixture.End();

    REQUIRE(fixture.Make(WorldKind::Game, &fixture.dictionary));
    REQUIRE(fixture.world->Initialize());
    REQUIRE(fixture.world->BeginPlay());
    CHECK(!fixture.session.Runtime()->EditMode());
    auto played = fixture.world->SpawnActor(MarkerType);
    REQUIRE(played);
    CHECK(fixture.Read(played.Value(), WokeId) == 1);
    CHECK(logs.Warnings() == 0);
}

// 첫 묶기 실패(f3-D11): 편집 World는 Error 한 줄과 함께 묶이지 않은 채 열리고 Sparks 형이 없다
// (레벨 읽기가 그 Actor를 LP9로 건너뛴다). Game World는 초기화가 실패한다.
TEST(ScriptWorld_EditorWorldOpensWhenBindFails) {
    Logs logs;
    Fixture fixture;
    REQUIRE(fixture.prepared);
    REQUIRE(fixture.session.AddExtension({"Refusing", nullptr, &RefuseInstall}));
    REQUIRE(fixture.Make(WorldKind::Editor, &fixture.dictionary));
    REQUIRE(fixture.world->Initialize());
    ScriptWorldSubsystem* service = fixture.world->GetSubsystem<ScriptWorldSubsystem>();
    REQUIRE(service != nullptr);
    CHECK(service->Session() == nullptr);
    CHECK(fixture.session.BoundWorld() == nullptr);
    CHECK(!fixture.MarkerRegistered());
    CHECK(!fixture.world->SpawnActor(MarkerType));
    CHECK(logs.Contains("opens without Sparks scripts (Unsupported)"));
    CHECK(logs.Contains("the test extension refuses to install"));
    fixture.End();

    REQUIRE(fixture.Make(WorldKind::Game, &fixture.dictionary));
    CHECK(!fixture.world->Initialize());
    CHECK(fixture.session.BoundWorld() == nullptr);
    fixture.End();
}

// 다시 묶기 실패(32.105절 — 2차 리뷰 S2): travel 뒤 다른 태그 사전의 편집 World는 다시 묶지 못한다.
// 편집 World는 session을 닫아 등록된 형을 내리고(그 Actor를 만들 수 없게 — 레벨 읽기가 건너뛴다)
// 열린다. 모듈 목록은 남아 다음 편집 World가 새 runtime에 처음부터 등록한다.
TEST(ScriptWorld_EditorWorldRebindFailureDropsTypes) {
    Logs logs;
    Fixture fixture;
    REQUIRE(fixture.prepared);
    REQUIRE(fixture.Make(WorldKind::Editor, &fixture.dictionary));
    REQUIRE(fixture.world->Initialize());
    fixture.End();
    CHECK(fixture.session.Runtime() != nullptr);
    CHECK(fixture.MarkerRegistered());

    REQUIRE(fixture.Make(WorldKind::Editor, &fixture.otherDictionary));
    REQUIRE(fixture.world->Initialize());
    CHECK(fixture.session.BoundWorld() == nullptr);
    CHECK(fixture.session.Runtime() == nullptr);
    CHECK(!fixture.MarkerRegistered());
    CHECK(!fixture.world->SpawnActor(MarkerType));
    CHECK(logs.Contains("another tag dictionary than the kept script runtime"));
    CHECK(logs.Contains("opens without Sparks scripts"));
    fixture.End();

    REQUIRE(fixture.Make(WorldKind::Editor, &fixture.dictionary));
    REQUIRE(fixture.world->Initialize());
    CHECK(fixture.session.BoundWorld() == fixture.world.Get());
    CHECK(fixture.session.ModuleCount() == 1);
    auto marker = fixture.world->SpawnActor(MarkerType);
    REQUIRE(marker);
    CHECK(fixture.Read(marker.Value(), WokeId) == 0);
}

} // namespace script_world_editor_tests_file

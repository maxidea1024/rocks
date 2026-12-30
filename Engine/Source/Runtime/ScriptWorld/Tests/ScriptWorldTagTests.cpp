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

// World 태그 사전 연결 시험이다(Docs/Design/ScriptRuntime/18-EI5a.ko.md 22절 a-D6): BindWorld가
// World의 사전(WorldDesc::tags)을 runtime에 넘겨 Tag 리터럴·TagSet을 쓰는 모듈이 묶이고, 사전 없는
// World는 그 모듈을 묶지 못하며(원인 로그), travel은 같은 사전의 World로만 간다.
using namespace rocks;
using namespace rocks::test::script_runtime;
using namespace rocks::test::script_world;
namespace script_world_tag_tests_file {

namespace {

constexpr double Frame = 1.0 / 60.0;

constexpr StringView TagSource = R"({ tags: [ { name: "Item.Key" }, { name: "Item.Coin" } ] })";

constexpr StringView SchemaText =
    R"({ "format": 1, "package": "Rocks", "module": "Fixture", "types": [
{ "name": "Actor", "id": @{Actor}, "kind": "object", "scriptExtensible": true }
] })";

// Awake에서 TagSet을 만들어 부모 포함 Has를 본다(1이면 성공).
constexpr StringView Program = R"(class Tagger : Actor {
    var Trace: int = 0;

    on Awake() {
        var set = TagSet();
        set.Add(Tag("Item.Key"));
        if (set.Has(Tag("Item"))) {
            Trace = 1;
        }
    }
}
)";

constexpr StringView Manifest = R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Main.Tagger", "id": "00000000000000000000000000000b01", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Tagger.Trace", "id": "00000000000000000000000000000b11", "aliases": [], "retired": false }
] })json";

constexpr TypeId TaggerType{0, 0xb01};
constexpr Guid TaggerTraceId{0, 0xb11};

const WorldSubsystemType ScriptOnly[] = {ScriptWorldSubsystem::Type()};

bool BuildDictionary(Allocator& allocator, StringView source,
                     tags::TagDictionary& dictionary) noexcept {
    tags::TagDictionaryBuilder builder(allocator);
    StringBuilder<256> report(allocator);
    if (!builder.TryAddText(source, "World.json5") || !builder.TryBuild(dictionary, report)) {
        return FailWith("tags", report.View());
    }

    return true;
}

// 타입·사전·컴파일·session 한 벌이다. 소멸은 Shutdown → EndWorld → World 소멸 → session → 타입
// 순이다.
struct Fixture {
    Fixture() noexcept
        : types(allocator), modules(types, allocator), schema(allocator), compiled(allocator),
          dictionary(allocator), otherDictionary(allocator), session(allocator), reason(allocator) {
        prepared = Prepare();
    }

    ~Fixture() {
        if (world) {
            CHECK(world->Shutdown().IsOk());
            if (session.BoundWorld() == world.Get()) {
                CHECK(session.EndWorld(*world).IsOk());
            }

            world.Reset();
        }

        CHECK(session.Close().IsOk());
        CHECK(modules.Unregister().IsOk());
    }

    bool Prepare() noexcept {
        if (!RegisterWorldTypes(modules) || !RegisterScriptWorldTypes(modules)) {
            return FailWith("register", "World types");
        }

        if (!BuildDictionary(allocator, TagSource, dictionary) ||
            !BuildDictionary(allocator, TagSource, otherDictionary)) {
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

    // World 하나를 만든다(tags는 그 World가 빌리는 사전 — null이면 없음).
    UniquePtr<World> Make(uint64 context, const tags::TagDictionary* tags) noexcept {
        WorldDesc desc;
        desc.name = "Tagged";
        desc.context = {0x54414757ull, context};
        desc.timeStep = {Frame, 0.25, 8};
        desc.subsystems = ScriptOnly;
        desc.outerSubsystems = {&FindSession, &session};
        desc.tags = tags;
        auto created = UniquePtr<World>::TryMake(allocator, allocator, types, desc);
        return created ? Move(created.Value()) : UniquePtr<World>();
    }

    bool TraceIs(ObjectHandle object, int64 expected) noexcept {
        FieldValue value(allocator);
        const PathStep step{TaggerTraceId};
        if (auto read = PathRead(world->Objects(), world->Access(), object,
                                 PropertyPath{Span<const PathStep>(&step, 1)}, value);
            !read) {
            return FailWith("read", ErrorCodeName(read.Error()));
        }

        return value.signedInteger == expected ? true : FailWith("value", "Trace differs");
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
    bool prepared = false;
};

} // namespace

// World의 사전으로 Tag 모듈이 묶이고 hook에서 TagSet이 돈다. 사전 없는 World는 그 모듈을 묶지
// 못한다(원인 로그).
TEST(ScriptWorld_TagDictionaryFromWorld) {
    Logs logs;
    Fixture fixture;
    REQUIRE(fixture.prepared);
    {
        UniquePtr<World> bare = fixture.Make(1, nullptr);
        REQUIRE(bare);
        CHECK(!bare->Initialize());
        CHECK(fixture.session.BoundWorld() == nullptr);
        CHECK(bare->Shutdown().IsOk());
    }

    CHECK(logs.Contains("no tag dictionary is bound to the script runtime"));

    fixture.world = fixture.Make(2, &fixture.dictionary);
    REQUIRE(fixture.world);
    REQUIRE(fixture.world->Initialize());
    REQUIRE(fixture.world->BeginPlay());
    ScriptRuntime* runtime = fixture.session.Runtime();
    REQUIRE(runtime != nullptr);
    CHECK(runtime->Host().TagDictionary() == &fixture.dictionary);
    auto tagger = fixture.world->SpawnActor(TaggerType);
    REQUIRE(tagger);
    CHECK(fixture.TraceIs(tagger.Value(), 1));
}

// travel은 같은 사전의 World로만 다시 묶는다(링크된 Tag 번호가 그 사전의 것이다).
TEST(ScriptWorld_TravelKeepsTagDictionary) {
    Logs logs;
    Fixture fixture;
    REQUIRE(fixture.prepared);
    fixture.world = fixture.Make(1, &fixture.dictionary);
    REQUIRE(fixture.world);
    REQUIRE(fixture.world->Initialize());
    REQUIRE(fixture.world->Shutdown());
    REQUIRE(fixture.session.EndWorld(*fixture.world, ScriptWorldEnd::Travel));
    fixture.world.Reset();

    {
        UniquePtr<World> other = fixture.Make(2, &fixture.otherDictionary);
        REQUIRE(other);
        CHECK(other->Initialize().Error() == ErrorCode::WrongContext);
        CHECK(fixture.session.BoundWorld() == nullptr);
        CHECK(other->Shutdown().IsOk());
    }

    CHECK(logs.Contains("another tag dictionary than the kept script runtime"));

    fixture.world = fixture.Make(3, &fixture.dictionary);
    REQUIRE(fixture.world);
    REQUIRE(fixture.world->Initialize());
    REQUIRE(fixture.world->BeginPlay());
    auto tagger = fixture.world->SpawnActor(TaggerType);
    REQUIRE(tagger);
    CHECK(fixture.TraceIs(tagger.Value(), 1));
}

} // namespace script_world_tag_tests_file

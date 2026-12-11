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
#include <Tags/TagId.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/World.h>
#include <WorldTestFixtures/ScriptTagFixture.generated.h>
#include <WorldTestFixtures/WorldTestFixtures.module.generated.h>

#include <initializer_list>

// 엔진 태그 값 시험이다(Docs/Design/ScriptRuntime/18-EI5a.ko.md 22.5절 EI5a2a): 엔진 tags::Tag·
// TagSet 필드(`Tag?`·`TagSet`)의 읽기·쓰기, native 인자·결과, 모르는 id의 Warning, 서술자·사전
// 없는 링크 거부.
using namespace rocks;
using namespace rocks::test::script_runtime;
using namespace rocks::test::script_world;
using world_fixture::ScriptTagActor;
namespace script_world_tag_value_tests_file {

namespace {

constexpr double Frame = 1.0 / 60.0;

constexpr StringView TagSource = R"({ tags: [ { name: "Item.Key" }, { name: "Item.Coin" } ] })";

constexpr StringView SchemaText =
    R"({ "format": 1, "package": "Rocks", "module": "Fixture", "types": [
{ "name": "Actor", "id": @{Actor}, "kind": "object", "scriptExtensible": true },
{ "name": "ScriptTagActor", "id": @{ScriptTagActor}, "kind": "object", "base": "Actor", "scriptExtensible": true, "fields": [
  { "name": "Marker", "id": @{ScriptTagActor.marker}, "type": "%MARKER%", "access": "readWrite" },
  { "name": "Traits", "id": @{ScriptTagActor.traits}, "type": "TagSet", "access": "readWrite" },
  { "name": "Stray", "id": @{ScriptTagActor.stray}, "type": "Tag?" },
  { "name": "Mixed", "id": @{ScriptTagActor.mixed}, "type": "TagSet" } ], "functions": [
  { "name": "Fill", "id": @{ScriptTagActor:Fill} },
  { "name": "Echo", "id": @{ScriptTagActor:Echo}, "parameters": [ { "name": "tag", "type": "Tag?" } ], "returns": "Tag?" },
  { "name": "Take", "id": @{ScriptTagActor:Take}, "parameters": [ { "name": "set", "type": "TagSet" } ], "returns": "int32" },
  { "name": "Snapshot", "id": @{ScriptTagActor:Snapshot}, "returns": "TagSet" } ] }
] })";

// Awake가 엔진 태그 값을 오가며 성공한 확인을 bit로 남긴다(Trace — 모두 성공이면 255).
constexpr StringView Program = R"(class Holder : ScriptTagActor {
    var Trace: int = 0;
    var Taken: int32 = 0;

    on Awake() {
        var bits = 0;
        Marker = Tag("Item.Key");
        if (let marker = Marker) {
            if (marker == Tag("Item.Key")) {
                bits = bits + 1;
            }
        }

        var set = TagSet();
        set.Add(Tag("Item.Key"));
        set.Add(Tag("Item.Coin"));
        Traits = set;
        let traits = Traits;
        if (traits.Has(Tag("Item.Coin")) && traits.HasAll(set)) {
            bits = bits + 2;
        }

        Fill();
        if ((Stray ?? Tag("Item")) == Tag("Item")) {
            bits = bits + 4;
        }

        let mixed = Mixed;
        if (mixed.HasAll(set) && mixed.Has(Tag("Item"))) {
            bits = bits + 8;
        }

        if (let echo = Echo(Tag("Item.Coin"))) {
            if (echo == Tag("Item.Coin")) {
                bits = bits + 16;
            }
        }

        if ((Echo(null) ?? Tag("Item")) == Tag("Item")) {
            bits = bits + 32;
        }

        Taken = Take(set);
        if (Snapshot().HasAll(set)) {
            bits = bits + 64;
        }

        Marker = null;
        if ((Marker ?? Tag("Item")) == Tag("Item")) {
            bits = bits + 128;
        }

        Marker = Tag("Item.Coin");
        Trace = bits;
    }
}
)";

// 사전 없는 World의 링크 거부를 보는 모듈이다(Tag 리터럴 없이 필드만 쓴다).
constexpr StringView FieldOnlyProgram = R"(class Holder : ScriptTagActor {
    on Awake() {
        Traits = TagSet();
    }
}
)";

// 서술자 거부를 보는 모듈이다(schema가 Marker를 `Tag`로 적는다).
constexpr StringView PlainTagProgram = R"(class Holder : ScriptTagActor {
    on Awake() {
        Marker = Tag("Item.Key");
    }
}
)";

// 필드 없는 Holder의 manifest다.
constexpr StringView TypeOnlyManifest = R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Main.Holder", "id": "00000000000000000000000000000c01", "aliases": [], "retired": false }
] })json";

constexpr StringView Manifest = R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Main.Holder", "id": "00000000000000000000000000000c01", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Holder.Trace", "id": "00000000000000000000000000000c11", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Holder.Taken", "id": "00000000000000000000000000000c12", "aliases": [], "retired": false }
] })json";

constexpr TypeId HolderType{0, 0xc01};
constexpr Guid HolderTraceId{0, 0xc11};
constexpr Guid HolderTakenId{0, 0xc12};

const WorldSubsystemType ScriptOnly[] = {ScriptWorldSubsystem::Type()};

bool BuildDictionary(Allocator& allocator, tags::TagDictionary& dictionary) noexcept {
    tags::TagDictionaryBuilder builder(allocator);
    StringBuilder<256> report(allocator);
    if (!builder.TryAddText(TagSource, "World.json5") || !builder.TryBuild(dictionary, report)) {
        return FailWith("tags", report.View());
    }

    return true;
}

// marker는 Marker 필드의 schema 표기다(서술자 거부 시험은 `Tag`).
struct Fixture {
    explicit Fixture(StringView marker = "Tag?", StringView program = Program,
                     StringView manifest = Manifest) noexcept
        : types(allocator), modules(types, allocator), text(allocator), schema(allocator),
          compiled(allocator), dictionary(allocator), session(allocator), reason(allocator) {
        prepared = Prepare(marker, program, manifest);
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

    bool Prepare(StringView marker, StringView program, StringView manifest) noexcept {
        if (!RegisterWorldTypes(modules) || !RegisterScriptWorldTypes(modules) ||
            !generated::WorldTestFixtures::RegisterModuleTypes(modules)) {
            return FailWith("register", "World types");
        }

        if (!BuildDictionary(allocator, dictionary)) {
            return false;
        }

        const StringView source = SchemaText;
        const StringView hole = "%MARKER%";
        const usize at = source.Find(hole, StringComparison::CaseSensitive);
        const usize rest = at + hole.ByteCount();
        text.Append(source.SliceBytes(0, at))
            .Append(marker)
            .Append(source.SliceBytes(rest, source.ByteCount() - rest));
        if (!ExpandSchema(types, Span<const NamedTypeId>(), text.View(), schema)) {
            return FailWith("schema", schema.View());
        }

        module = compiled.Build(schema.View(), program, "Main.spark", manifest);
        if (module == nullptr) {
            return FailWith("compile", compiled.FirstDiagnostic());
        }

        return session.AddModule(*module, reason) ? true : FailWith("module", reason.View());
    }

    // World 하나를 만든다(tags는 그 World가 빌리는 사전 — null이면 없음).
    UniquePtr<World> Make(uint64 context, const tags::TagDictionary* tags) noexcept {
        WorldDesc desc;
        desc.name = "TagValues";
        desc.context = {0x54414756ull, context};
        desc.timeStep = {Frame, 0.25, 8};
        desc.subsystems = ScriptOnly;
        desc.outerSubsystems = {&FindSession, &session};
        desc.tags = tags;
        auto created = UniquePtr<World>::TryMake(allocator, allocator, types, desc);
        return created ? Move(created.Value()) : UniquePtr<World>();
    }

    bool FieldIs(ObjectHandle object, Guid field, int64 expected) noexcept {
        FieldValue value(allocator);
        const PathStep step{field};
        if (auto read = PathRead(world->Objects(), world->Access(), object,
                                 PropertyPath{Span<const PathStep>(&step, 1)}, value);
            !read) {
            return FailWith("read", ErrorCodeName(read.Error()));
        }

        return value.signedInteger == expected ? true : FailWith("value", "field differs");
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    StringBuilder<2048> text;
    StringBuilder<4096> schema;
    Compiled compiled;
    tags::TagDictionary dictionary;
    const sparks::BytecodeModule* module = nullptr;
    ScriptSession session;
    StringBuilder<256> reason;
    UniquePtr<World> world;
    bool prepared = false;
};

bool SameIds(const tags::TagSet& set, std::initializer_list<StringView> names) noexcept {
    if (set.tags.Size() != names.size()) {
        return false;
    }

    usize index = 0;
    for (const StringView name : names) {
        if (!(set.tags[index++].id == tags::DeriveTagGuid(name))) {
            return false;
        }
    }

    return true;
}

} // namespace

// 엔진 Tag·TagSet 필드와 native 인자·결과가 스크립트 값과 오간다: 쓰기·읽기 왕복, 없음, 모르는
// id(Warning — 없음·뺌), 중복 제거·사전 번호 순, Take 인자, Snapshot 결과.
TEST(ScriptWorld_EngineTagValues) {
    Logs logs;
    Fixture fixture;
    REQUIRE(fixture.prepared);
    fixture.world = fixture.Make(1, &fixture.dictionary);
    REQUIRE(fixture.world);
    REQUIRE(fixture.world->Initialize());
    REQUIRE(fixture.world->BeginPlay());
    auto holder = fixture.world->SpawnActor(HolderType);
    REQUIRE(holder);
    CHECK(fixture.FieldIs(holder.Value(), HolderTraceId, 255));
    CHECK(fixture.FieldIs(holder.Value(), HolderTakenId, 2));

    auto actor =
        fixture.world->Objects().Resolve<ScriptTagActor>(fixture.world->Access(), holder.Value());
    REQUIRE(actor);
    auto pointer = actor.Value().Get();
    REQUIRE(pointer);
    const ScriptTagActor& tagged = *pointer.Value();
    CHECK(tagged.marker.id == tags::DeriveTagGuid("Item.Coin"));
    // 스크립트 집합은 사전 번호 순이다(Item.Coin이 Item.Key 앞 — 이름 순 번호).
    CHECK(SameIds(tagged.traits, {"Item.Coin", "Item.Key"}));
    CHECK(SameIds(tagged.received, {"Item.Coin", "Item.Key"}));
    CHECK(logs.Contains("holds the unknown tag id"));
    CHECK(logs.Contains("holds 2 empty or unknown tag ids"));
}

// 엔진 Tag 필드는 `Tag?`다(`Tag`로 적은 schema는 서술자가 달라 링크가 실패한다).
TEST(ScriptWorld_EngineTagDescriptorRefused) {
    Logs logs;
    Fixture fixture("Tag", PlainTagProgram, TypeOnlyManifest);
    REQUIRE(fixture.prepared);
    fixture.world = fixture.Make(1, &fixture.dictionary);
    REQUIRE(fixture.world);
    CHECK(!fixture.world->Initialize());
    CHECK(logs.Contains("descriptor '>n' differs from the engine field '>?<n>'"));
}

// 태그 필드는 사전이 있어야 묶인다(Tag 리터럴 없는 모듈도 — 22.5절 a2-D4).
TEST(ScriptWorld_EngineTagFieldNeedsDictionary) {
    Logs logs;
    Fixture fixture("Tag?", FieldOnlyProgram, TypeOnlyManifest);
    REQUIRE(fixture.prepared);
    fixture.world = fixture.Make(1, nullptr);
    REQUIRE(fixture.world);
    CHECK(!fixture.world->Initialize());
    CHECK(logs.Contains("no tag dictionary is bound to the script runtime"));
}

} // namespace script_world_tag_value_tests_file

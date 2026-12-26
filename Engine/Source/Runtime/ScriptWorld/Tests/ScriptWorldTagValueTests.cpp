#include <Base/InitializerList.h>
#include <Core/Error.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Object/ModuleRegistration.h>
#include <Object/PropertyPath.h>
#include <ScriptRuntime/ScriptRuntime.h>
#include <ScriptRuntime/Tests/NamedProgramTestSupport.h>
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

// 엔진 태그 값 시험이다(Docs/Design/ScriptRuntime/18-EI5a.ko.md 22.5절 EI5a2a·EI5a2b): 엔진
// tags::Tag·TagSet 필드(`Tag?`·`TagSet`)의 읽기·쓰기, native 인자·결과, 엔진 struct 멤버, 컨테이너
// 원소(`Array<Tag>`·`Map<int32, Tag>`), 모르는 id의 Warning, 빈 원소의 계약 위반, 서술자·사전 없는
// 링크 거부.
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
{ "name": "TagBundle", "id": @{ScriptTagBundle}, "kind": "struct", "fields": [
  { "name": "Count", "id": @{ScriptTagBundle.count}, "type": "int32", "access": "readWrite" },
  { "name": "Marker", "id": @{ScriptTagBundle.marker}, "type": "%MEMBER%", "access": "readWrite" },
  { "name": "Traits", "id": @{ScriptTagBundle.traits}, "type": "TagSet", "access": "readWrite" } ] },
{ "name": "ScriptTagActor", "id": @{ScriptTagActor}, "kind": "object", "base": "Actor", "scriptExtensible": true, "fields": [
  { "name": "Marker", "id": @{ScriptTagActor.marker}, "type": "%MARKER%", "access": "readWrite" },
  { "name": "Traits", "id": @{ScriptTagActor.traits}, "type": "TagSet", "access": "readWrite" },
  { "name": "Stray", "id": @{ScriptTagActor.stray}, "type": "Tag?" },
  { "name": "Mixed", "id": @{ScriptTagActor.mixed}, "type": "TagSet" },
  { "name": "Bundle", "id": @{ScriptTagActor.bundle}, "type": "TagBundle", "access": "readWrite" },
  { "name": "StrayBundle", "id": @{ScriptTagActor.strayBundle}, "type": "TagBundle" },
  { "name": "Sequence", "id": @{ScriptTagActor.sequence}, "type": "Array<Tag>", "access": "readWrite" },
  { "name": "ByNumber", "id": @{ScriptTagActor.byNumber}, "type": "Map<int32, Tag>", "access": "readWrite" },
  { "name": "Broken", "id": @{ScriptTagActor.broken}, "type": "Array<Tag>" } ], "events": [
  { "name": "Tagged", "id": @{ScriptTagActor.tagged}, "parameters": [ { "name": "marker", "type": "Tag?" }, { "name": "traits", "type": "TagSet" } ] } ], "functions": [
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

// 엔진 struct 멤버·컨테이너 원소 태그를 오가며 성공한 확인을 bit로 남긴다(모두 성공이면 63).
constexpr StringView MemberProgram = R"(class Holder : ScriptTagActor {
    var Trace: int = 0;
    var Taken: int32 = 0;

    on Awake() {
        var bits = 0;
        var set = TagSet();
        set.Add(Tag("Item.Coin"));
        var b = TagBundle();
        b.Count = 3;
        b.Marker = Tag("Item.Key");
        b.Traits = set;
        Bundle = b;
        let back = Bundle;
        if (back.Count == 3 && (back.Marker ?? Tag("Item")) == Tag("Item.Key") &&
            back.Traits.Has(Tag("Item.Coin"))) {
            bits = bits + 1;
        }

        let fresh = TagBundle();
        if ((fresh.Marker ?? Tag("Item")) == Tag("Item") && !fresh.Traits.Has(Tag("Item.Coin"))) {
            bits = bits + 2;
        }

        Fill();
        let stray = StrayBundle;
        if ((stray.Marker ?? Tag("Item")) == Tag("Item") && stray.Traits.Has(Tag("Item.Key")) &&
            stray.Traits.Has(Tag("Item.Coin"))) {
            bits = bits + 4;
        }

        Sequence = [Tag("Item.Key"), Tag("Item.Coin"), Tag("Item.Key")];
        let list = Sequence;
        if (list.Count == 3) {
            if (let second = list[1]) {
                if (second == Tag("Item.Coin")) {
                    bits = bits + 8;
                }
            }
        }

        ByNumber = [1: Tag("Item.Coin"), 2: Tag("Item.Key")];
        if (let two = ByNumber[2]) {
            if (two == Tag("Item.Key")) {
                bits = bits + 16;
            }
        }

        b.Marker = null;
        Bundle = b;
        if ((Bundle.Marker ?? Tag("Item")) == Tag("Item")) {
            bits = bits + 32;
        }

        b.Count = 4;
        b.Marker = Tag("Item.Coin");
        set.Add(Tag("Item.Key"));
        b.Traits = set;
        Bundle = b;
        Trace = bits;
    }
}
)";

// 엔진 event의 태그 인자다. 받은 것마다 Trace에 16진수 한 자리를 더한다.
constexpr StringView EventProgram = R"(class Holder : Actor {
    var Source: ScriptTagActor? = null;
    var Trace: int = 0;
    var Taken: int32 = 0;

    on Source.Tagged(marker: Tag?, traits: TagSet) {
        Taken = Taken + 1;
        var bits = 0;
        if (let tag = marker) {
            if (tag == Tag("Item.Key")) {
                bits = bits + 1;
            }
        } else {
            bits = bits + 2;
        }

        if (traits.Has(Tag("Item.Coin"))) {
            bits = bits + 4;
        }

        if (traits.Has(Tag("Item.Key"))) {
            bits = bits + 8;
        }

        Trace = Trace * 16 + bits;
    }
}
)";

// 빈 저장 id 원소(Broken — Fill이 채운다)를 읽으면 계약 위반이다(원소 `Tag`에는 없음이 없다).
constexpr StringView BrokenProgram = R"(class Holder : ScriptTagActor {
    var Trace: int = 0;
    var Taken: int32 = 0;

    on Awake() {
        Fill();
        let broken = Broken;
        Trace = broken.Count;
    }
}
)";

// 멤버 서술자 거부를 보는 모듈이다(schema가 TagBundle.Marker를 `Tag`로 적는다).
constexpr StringView PlainMemberProgram = R"(class Holder : ScriptTagActor {
    on Awake() {
        Bundle = TagBundle(Marker: Tag("Item.Key"));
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

constexpr StringView EventManifest = R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Main.Holder", "id": "00000000000000000000000000000c01", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Holder.Trace", "id": "00000000000000000000000000000c11", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Holder.Taken", "id": "00000000000000000000000000000c12", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Holder.Source", "id": "00000000000000000000000000000c13", "aliases": [], "retired": false }
] })json";

constexpr TypeId HolderType{0, 0xc01};
constexpr Guid HolderTraceId{0, 0xc11};
constexpr Guid HolderTakenId{0, 0xc12};
constexpr Guid HolderSourceId{0, 0xc13};

const WorldSubsystemType ScriptOnly[] = {ScriptWorldSubsystem::Type()};

bool BuildDictionary(Allocator& allocator, tags::TagDictionary& dictionary) noexcept {
    tags::TagDictionaryBuilder builder(allocator);
    StringBuilder<256> report(allocator);
    if (!builder.TryAddText(TagSource, "World.json5") || !builder.TryBuild(dictionary, report)) {
        return FailWith("tags", report.View());
    }

    return true;
}

// source의 hole 하나를 with로 바꿔 out에 쓴다.
void Substitute(StringView source, StringView hole, StringView with,
                StringBuilderBase& out) noexcept {
    const usize at = source.Find(hole, StringComparison::CaseSensitive);
    const usize rest = at + hole.ByteCount();
    out.Append(source.SliceBytes(0, at))
        .Append(with)
        .Append(source.SliceBytes(rest, source.ByteCount() - rest));
}

// marker·member는 Marker 필드·TagBundle.Marker 멤버의 schema 표기다(서술자 거부 시험은 `Tag`).
struct Fixture {
    explicit Fixture(StringView marker = "Tag?", StringView program = Program,
                     StringView manifest = Manifest, StringView member = "Tag?") noexcept
        : types(allocator), modules(types, allocator), text(allocator), schema(allocator),
          compiled(allocator), dictionary(allocator), session(allocator), reason(allocator) {
        prepared = Prepare(marker, member, program, manifest);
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

    bool Prepare(StringView marker, StringView member, StringView program,
                 StringView manifest) noexcept {
        if (!RegisterWorldTypes(modules) || !RegisterScriptWorldTypes(modules) ||
            !generated::WorldTestFixtures::RegisterModuleTypes(modules)) {
            return FailWith("register", "World types");
        }

        if (!BuildDictionary(allocator, dictionary)) {
            return false;
        }

        StringBuilder<2048> half(allocator);
        Substitute(SchemaText, "%MARKER%", marker, half);
        Substitute(half.View(), "%MEMBER%", member, text);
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
    StringBuilder<4096> text;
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

// 엔진 struct 멤버 `Tag?`·`TagSet`과 컨테이너 원소 `Tag`가 스크립트 값과 오간다: 멤버 왕복·기본값,
// 모르는 id 멤버(Warning — 없음·뺌), `Array<Tag>`·`Map<int32, Tag>` 왕복, 멤버 없음 쓰기.
TEST(ScriptWorld_EngineTagMembers) {
    Logs logs;
    Fixture fixture("Tag?", MemberProgram);
    REQUIRE(fixture.prepared);
    fixture.world = fixture.Make(1, &fixture.dictionary);
    REQUIRE(fixture.world);
    REQUIRE(fixture.world->Initialize());
    REQUIRE(fixture.world->BeginPlay());
    auto holder = fixture.world->SpawnActor(HolderType);
    REQUIRE(holder);
    CHECK(fixture.FieldIs(holder.Value(), HolderTraceId, 63));

    auto actor =
        fixture.world->Objects().Resolve<ScriptTagActor>(fixture.world->Access(), holder.Value());
    REQUIRE(actor);
    auto pointer = actor.Value().Get();
    REQUIRE(pointer);
    const ScriptTagActor& tagged = *pointer.Value();
    CHECK(tagged.bundle.count == 4);
    CHECK(tagged.bundle.marker.id == tags::DeriveTagGuid("Item.Coin"));
    CHECK(SameIds(tagged.bundle.traits, {"Item.Coin", "Item.Key"}));
    REQUIRE(tagged.sequence.Size() == 3);
    CHECK(tagged.sequence[0].id == tags::DeriveTagGuid("Item.Key"));
    CHECK(tagged.sequence[1].id == tags::DeriveTagGuid("Item.Coin"));
    CHECK(tagged.sequence[2].id == tags::DeriveTagGuid("Item.Key"));
    REQUIRE(tagged.byNumber.Count() == 2);
    const tags::Tag* one = tagged.byNumber.Find(1);
    const tags::Tag* two = tagged.byNumber.Find(2);
    REQUIRE(one != nullptr);
    REQUIRE(two != nullptr);
    CHECK(one->id == tags::DeriveTagGuid("Item.Coin"));
    CHECK(two->id == tags::DeriveTagGuid("Item.Key"));
    // 멤버 로그 이름은 FieldId다(멤버 이름이 host 배치에 없다).
    CHECK(logs.Contains("Engine member 'struct member "));
    CHECK(logs.Contains("holds the unknown tag id"));
    CHECK(logs.Contains("holds 2 empty or unknown tag ids"));
}

// 엔진 event의 태그 인자는 필드를 읽는 것과 같은 값이 된다: 있음, 비었음, 모르는 id(Warning).
TEST(ScriptWorld_EngineTagEventArguments) {
    Logs logs;
    Fixture fixture("Tag?", EventProgram, EventManifest);
    REQUIRE(fixture.prepared);
    fixture.world = fixture.Make(1, &fixture.dictionary);
    REQUIRE(fixture.world);
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    REQUIRE(world.BeginPlay());
    auto source = world.SpawnActor(TypeIdOf<ScriptTagActor>());
    auto holder = world.SpawnActorDeferred(HolderType);
    REQUIRE(source && holder);
    FieldValue reference(fixture.allocator);
    reference.kind = ValueKind::WeakObjectReference;
    reference.reference = source.Value();
    REQUIRE(
        SetFieldValue(world.Objects(), world.Access(), holder.Value(), HolderSourceId, reference));
    REQUIRE(world.FinishSpawning(holder.Value()));
    REQUIRE(world.Tick(Frame));

    const auto send = [&](Guid marker, std::initializer_list<Guid> traits) noexcept {
        tags::Tag tag;
        tag.id = marker;
        tags::TagSet set(fixture.allocator);
        for (const Guid& id : traits) {
            tags::Tag item;
            item.id = id;
            if (!set.tags.TryPushBack(item)) {
                return false;
            }
        }

        const auto sent =
            world.With<ScriptTagActor>(source.Value(), [&](ScriptTagActor& actor) noexcept {
                actor.tagged.Broadcast(
                    EventContext{world.Objects(), world.Access(), source.Value()}, tag, set);
            });
        return sent.IsOk();
    };
    const Guid key = tags::DeriveTagGuid("Item.Key");
    const Guid coin = tags::DeriveTagGuid("Item.Coin");
    constexpr Guid Unknown{0x5354524159000000ull, 2};
    REQUIRE(send(key, {coin}));
    REQUIRE(send(Guid{}, {}));
    CHECK(logs.Warnings() == 0);
    REQUIRE(send(Unknown, {key, Unknown, Guid{}}));
    REQUIRE(world.Tick(Frame));
    CHECK(fixture.FieldIs(holder.Value(), HolderTakenId, 3));
    CHECK(fixture.FieldIs(holder.Value(), HolderTraceId, 0x52A));
    CHECK(logs.Contains("Engine member 'marker' holds the unknown tag id"));
    CHECK(logs.Contains("Engine member 'traits' holds 2 empty or unknown tag ids"));
}

// 엔진 원소 `Tag`의 빈 저장 id는 스크립트가 담을 수 없다(계약 위반 — 원인 로그).
TEST(ScriptWorld_EngineTagElementBroken) {
    Logs logs;
    Fixture fixture("Tag?", BrokenProgram);
    REQUIRE(fixture.prepared);
    fixture.world = fixture.Make(1, &fixture.dictionary);
    REQUIRE(fixture.world);
    REQUIRE(fixture.world->Initialize());
    REQUIRE(fixture.world->BeginPlay());
    auto holder = fixture.world->SpawnActor(HolderType);
    if (holder) {
        CHECK(fixture.FieldIs(holder.Value(), HolderTraceId, 0));
    }

    CHECK(logs.Contains("holds the empty or unknown tag id"));
}

// 엔진 struct 멤버 Tag도 `Tag?`다(`Tag`로 적은 schema는 멤버 서술자가 달라 링크가 실패한다).
TEST(ScriptWorld_EngineTagMemberDescriptorRefused) {
    Logs logs;
    Fixture fixture("Tag?", PlainMemberProgram, TypeOnlyManifest, "Tag");
    REQUIRE(fixture.prepared);
    fixture.world = fixture.Make(1, &fixture.dictionary);
    REQUIRE(fixture.world);
    CHECK(!fixture.world->Initialize());
    CHECK(logs.Contains("descriptor '>n' differs from the engine struct member '>?<n>'"));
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

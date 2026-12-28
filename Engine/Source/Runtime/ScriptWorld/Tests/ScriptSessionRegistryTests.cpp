#include <ReflectionTestFixtures/FunctionFixture.generated.h>
#include <ReflectionTestFixtures/ReflectionTestFixtures.module.generated.h>

#include <Config/CVar.h>
#include <Config/Tests/ConfigTestSupport.h>
#include <Core/Error.h>
#include <Core/Memory/SystemAllocator.h>
#include <Object/ModuleRegistration.h>
#include <Object/ObjectRegistry.h>
#include <Object/PropertyPath.h>
#include <ScriptRuntime/ScriptRuntime.h>
#include <ScriptRuntime/ScriptTypeShare.h>
#include <ScriptRuntime/Tests/ScriptRuntimeTestSupport.h>
#include <ScriptWorld/ScriptSession.h>
#include <ScriptWorld/ScriptWorldModule.h>
#include <ScriptWorld/Tests/ScriptWorldTestSupport.h>
#include <Tags/TagDictionary.h>
#include <Tags/TagDictionaryBuilder.h>
#include <TestSupport/Test.h>
#include <World/World.h>

// World 없는 임시 Registry 묶기 시험이다(Docs/Design/ScriptRuntime/38-EI6f3b.ko.md 32.129절 b2-D1):
// session을 임시 Registry에 묶으면 편집 모드 runtime이 클래스를 등록해 그 Registry에 Sparks 객체를
// 만들 수 있고(생성 hook 실행 없음), 풀면 클래스가 해제된다. 같은 공유 객체의 둘째 session은
// 다시 등록하지 않고 합류한다. 링크가 보는 설정 문맥은 context가 준다.
namespace script_session_registry_test {

using namespace rocks;

constinit CVar<int32> RegistryCount =
    cvar::Var("game.registry.count", 4).Help("Script registry count");

} // namespace script_session_registry_test

using namespace rocks;
using namespace rocks::test::script_runtime;
using namespace rocks::test::script_world;
using reflection_fixture::CallTarget;

namespace script_session_registry_tests_file {

namespace {

using namespace script_session_registry_test;

constexpr StringView SchemaText =
    R"({ "format": 1, "package": "Rocks", "module": "Fixture", "types": [
{ "name": "CallTarget", "id": @{CallTarget}, "kind": "object", "scriptExtensible": true }
] })";

// Score 초기값은 instancing이 채운다(편집 모드 — 생성자 밖 코드는 돌지 않는다).
constexpr StringView Program = R"(class Probe : CallTarget {
    @save var Score: int = 2;
}
)";

constexpr StringView Manifest = R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Main.Probe", "id": "00000000000000000000000000001a01", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Probe.Score", "id": "00000000000000000000000000001a11", "aliases": [], "retired": false }
] })json";

// CVar 리터럴은 링크 때 설정 문맥의 칸을 확인한다(25절 d-D2).
constexpr StringView LinkProgram = R"(class Reader : CallTarget {
    fn Read(): int {
        let count: CVarRef<int> = CVar("game.registry.count");
        return count.Value;
    }
}
)";

constexpr StringView LinkManifest = R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Link.Reader", "id": "00000000000000000000000000001a02", "aliases": [], "retired": false }
] })json";

// 태그 리터럴은 링크 때 context의 태그 사전에서 번호를 찾는다.
constexpr StringView TagProgram = R"(class Marker : CallTarget {
    fn Read(): int {
        var set = TagSet();
        set.Add(Tag("Item.Key"));
        return 1;
    }
}
)";

constexpr StringView TagManifest = R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Tags.Marker", "id": "00000000000000000000000000001a03", "aliases": [], "retired": false }
] })json";

constexpr StringView TagSource = R"({ tags: [ { name: "Item.Key" } ] })";

constexpr TypeId ProbeType{0, 0x1a01};
constexpr Guid ScoreId{0, 0x1a11};
constexpr TypeId ReaderType{0, 0x1a02};
constexpr TypeId MarkerType{0, 0x1a03};
// 임시 Registry 문맥의 상위 값이다.
constexpr uint64 RegistryContextHigh = 0x52454753ull;

// 타입·설정 문맥·컴파일 한 벌이다. 설정 문맥이 첫 멤버라 가장 늦게 없어진다.
struct Fixture {
    Fixture() noexcept
        : types(allocator), modules(types, allocator), schema(allocator), compiled(allocator),
          linkCompiled(allocator), reason(allocator) {
        prepared = Prepare();
    }

    ~Fixture() {
        CHECK(modules.Unregister().IsOk());
    }

    bool Prepare() noexcept {
        if (!config.Context().Register(RegistryCount) || !config.Context().Sync()) {
            return FailWith("settings", "register");
        }

        if (!RegisterWorldTypes(modules) || !RegisterScriptWorldTypes(modules) ||
            !generated::ReflectionTestFixtures::RegisterModuleTypes(modules)) {
            return FailWith("register", "types");
        }

        if (!ExpandSchema(types, Span<const NamedTypeId>(), SchemaText, schema)) {
            return FailWith("schema", schema.View());
        }

        module = compiled.Build(schema.View(), Program, "Main.spark", Manifest);
        linkModule = linkCompiled.Build(schema.View(), LinkProgram, "Link.spark", LinkManifest);
        if (module == nullptr || linkModule == nullptr) {
            return FailWith("compile", module == nullptr ? compiled.FirstDiagnostic()
                                                         : linkCompiled.FirstDiagnostic());
        }

        return true;
    }

    bool ScoreIs(ObjectRegistry& registry, ObjectHandle object, int64 expected) noexcept {
        FieldValue value(allocator);
        const PathStep step{ScoreId};
        if (auto read = PathRead(registry, registry.OwnerAccess(), object,
                                 PropertyPath{Span<const PathStep>(&step, 1)}, value);
            !read) {
            return FailWith("read", ErrorCodeName(read.Error()));
        }

        return value.signedInteger == expected || FailWith("value", "Score");
    }

    rocks::test::config::ConfigFixture config;
    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    StringBuilder<1024> schema;
    Compiled compiled;
    Compiled linkCompiled;
    const sparks::BytecodeModule* module = nullptr;
    const sparks::BytecodeModule* linkModule = nullptr;
    StringBuilder<256> reason;
    bool prepared = false;
};

} // namespace

// 묶으면 클래스가 등록되고 그 Registry에 Sparks 객체를 만들 수 있다(runtime은 편집 모드다).
// Shutdown 뒤 풀면 클래스가 해제되고 session을 다시 묶을 수 있다.
TEST(ScriptSession_BindRegistryCreatesObjects) {
    Logs logs;
    Fixture fixture;
    REQUIRE(fixture.prepared);
    ScriptSession session(fixture.allocator);
    REQUIRE(session.AddModule(*fixture.module, fixture.reason));
    const uint32 before = fixture.types.Stats().registeredTypes;
    {
        ObjectRegistry registry(fixture.allocator, fixture.types, {RegistryContextHigh, 1});
        REQUIRE(session.BindRegistry(registry, registry.OwnerAccess(), ScriptRegistryContext{},
                                     fixture.reason));
        CHECK(session.BoundRegistry() == &registry);
        CHECK(session.BoundWorld() == nullptr);
        REQUIRE(session.Runtime() != nullptr);
        CHECK(session.Runtime()->CurrentEditMode() == ScriptEditMode::Detached);
        CHECK(session.TypeShare() == &session.Runtime()->TypeShare());
        CHECK(fixture.types.Stats().registeredTypes == before + 1);

        {
            auto made = registry.NewObject<CallTarget>(registry.OwnerAccess(), ProbeType);
            REQUIRE(made);
            CHECK(fixture.ScoreIs(registry, made.Value().Handle(), 2));
            CHECK(session.Runtime()->AttachedInstanceCount() == 1);
        }

        REQUIRE(registry.Shutdown(registry.OwnerAccess()));
        REQUIRE(session.ReleaseRegistry(registry));
        CHECK(session.BoundRegistry() == nullptr);
        CHECK(session.Runtime() == nullptr);
        CHECK(fixture.types.Stats().registeredTypes == before);
    }

    // 풀린 session은 다른 Registry에 다시 묶인다.
    ObjectRegistry next(fixture.allocator, fixture.types, {RegistryContextHigh, 2});
    REQUIRE(
        session.BindRegistry(next, next.OwnerAccess(), ScriptRegistryContext{}, fixture.reason));
    REQUIRE(next.Shutdown(next.OwnerAccess()));
    REQUIRE(session.ReleaseRegistry(next));
    CHECK(session.Close().IsOk());
    CHECK(logs.Warnings() == 0);
}

// 같은 공유 객체에서 먼저 묶인 session이 클래스를 등록했으면 둘째 session은 합류만 한다(등록 수
// 그대로). 둘째를 풀어도 첫 session의 클래스는 남는다.
TEST(ScriptSession_BindRegistryJoinsShare) {
    Logs logs;
    Fixture fixture;
    REQUIRE(fixture.prepared);
    ScriptTypeShare share(fixture.allocator, fixture.types);
    ScriptSession anchorSession(fixture.allocator, &share);
    ScriptSession joined(fixture.allocator, &share);
    REQUIRE(anchorSession.AddModule(*fixture.module, fixture.reason));
    REQUIRE(joined.AddModule(*fixture.module, fixture.reason));
    CHECK(joined.TypeShare() == &share);

    ObjectRegistry anchor(fixture.allocator, fixture.types, {RegistryContextHigh, 3});
    REQUIRE(anchorSession.BindRegistry(anchor, anchor.OwnerAccess(), ScriptRegistryContext{},
                                       fixture.reason));
    const uint32 registered = fixture.types.Stats().registeredTypes;
    {
        ObjectRegistry registry(fixture.allocator, fixture.types, {RegistryContextHigh, 4});
        REQUIRE(joined.BindRegistry(registry, registry.OwnerAccess(), ScriptRegistryContext{},
                                    fixture.reason));
        CHECK(fixture.types.Stats().registeredTypes == registered);
        CHECK(share.RuntimeCount() == 2);
        CHECK(share.RuntimeFor(&registry) == joined.Runtime());
        {
            auto made = registry.NewObject<CallTarget>(registry.OwnerAccess(), ProbeType);
            REQUIRE(made);
            CHECK(fixture.ScoreIs(registry, made.Value().Handle(), 2));
        }

        REQUIRE(registry.Shutdown(registry.OwnerAccess()));
        REQUIRE(joined.ReleaseRegistry(registry));
    }

    CHECK(share.RuntimeCount() == 1);
    CHECK(fixture.types.Stats().registeredTypes == registered);
    {
        auto made = anchor.NewObject<CallTarget>(anchor.OwnerAccess(), ProbeType);
        REQUIRE(made);
        CHECK(fixture.ScoreIs(anchor, made.Value().Handle(), 2));
    }

    REQUIRE(anchor.Shutdown(anchor.OwnerAccess()));
    REQUIRE(anchorSession.ReleaseRegistry(anchor));
    CHECK(share.RuntimeCount() == 0);
    CHECK(share.ClassCount() == 0);
    CHECK(logs.Warnings() == 0);
}

// 거부: 묶인 Registry가 있는데 또 묶기, 같은 공유 객체의 다른 session이 묶인 Registry, 다른
// TypeRegistry, world와 tags·settings를 함께 줌, 묶인 채 Close, 묶이지 않은 Registry 풀기. 거부는
// runtime을 남기지 않는다.
TEST(ScriptSession_BindRegistryRefusals) {
    Logs logs;
    Fixture fixture;
    REQUIRE(fixture.prepared);
    ScriptTypeShare share(fixture.allocator, fixture.types);
    ScriptSession session(fixture.allocator, &share);
    REQUIRE(session.AddModule(*fixture.module, fixture.reason));
    ObjectRegistry registry(fixture.allocator, fixture.types, {RegistryContextHigh, 5});
    ObjectRegistry other(fixture.allocator, fixture.types, {RegistryContextHigh, 6});

    // world와 자기 tags·settings를 함께 주면 어느 쪽인지 모호하다.
    {
        World* fakeWorld = reinterpret_cast<World*>(&registry);
        ScriptRegistryContext both{fakeWorld, nullptr, &fixture.config.Context()};
        CHECK(
            session.BindRegistry(registry, registry.OwnerAccess(), both, fixture.reason).Error() ==
            ErrorCode::InvalidArgument);
        CHECK(session.Runtime() == nullptr);
        CHECK(session.BoundRegistry() == nullptr);
    }

    // 다른 TypeRegistry의 Registry는 공유 객체가 거부한다.
    {
        TypeRegistry foreignTypes(fixture.allocator);
        ObjectRegistry foreign(fixture.allocator, foreignTypes, {RegistryContextHigh, 7});
        CHECK(session
                  .BindRegistry(foreign, foreign.OwnerAccess(), ScriptRegistryContext{},
                                fixture.reason)
                  .Error() == ErrorCode::InvalidArgument);
        CHECK(session.Runtime() == nullptr);
        CHECK(session.BoundRegistry() == nullptr);
        REQUIRE(foreign.Shutdown(foreign.OwnerAccess()));
    }

    CHECK(logs.Contains("the registry uses another type registry than the shared one"));

    REQUIRE(session.BindRegistry(registry, registry.OwnerAccess(), ScriptRegistryContext{},
                                 fixture.reason));
    // 묶인 동안 다른 Registry 묶기·Close는 거부한다.
    CHECK(session.BindRegistry(other, other.OwnerAccess(), ScriptRegistryContext{}, fixture.reason)
              .Error() == ErrorCode::InvalidArgument);
    CHECK(session.Close().Error() == ErrorCode::InvalidArgument);
    CHECK(session.ReleaseRegistry(other).Error() == ErrorCode::InvalidArgument);

    // 같은 Registry에 같은 공유 객체의 다른 session은 묶지 않는다.
    {
        ScriptSession second(fixture.allocator, &share);
        CHECK(second
                  .BindRegistry(registry, registry.OwnerAccess(), ScriptRegistryContext{},
                                fixture.reason)
                  .Error() == ErrorCode::InvalidArgument);
        CHECK(second.Runtime() == nullptr);
    }

    CHECK(logs.Contains("another script session is bound to the registry"));

    REQUIRE(registry.Shutdown(registry.OwnerAccess()));
    REQUIRE(session.ReleaseRegistry(registry));
    REQUIRE(other.Shutdown(other.OwnerAccess()));
    CHECK(session.Close().IsOk());
}

// CVar 리터럴의 링크는 context의 설정 문맥을 본다: 있으면 묶이고, 없으면 원인과 함께 거부된다.
TEST(ScriptSession_BindRegistryLinkContext) {
    Logs logs;
    Fixture fixture;
    REQUIRE(fixture.prepared);
    ScriptSession session(fixture.allocator);
    REQUIRE(session.AddModule(*fixture.linkModule, fixture.reason));

    {
        ObjectRegistry registry(fixture.allocator, fixture.types, {RegistryContextHigh, 8});
        CHECK(session
                  .BindRegistry(registry, registry.OwnerAccess(), ScriptRegistryContext{},
                                fixture.reason)
                  .Error() != ErrorCode::None);
        CHECK(session.Runtime() == nullptr);
        CHECK(session.BoundRegistry() == nullptr);
        CHECK(fixture.reason.View().Contains("settings context"));
        REQUIRE(registry.Shutdown(registry.OwnerAccess()));
    }

    fixture.reason.Clear();
    ObjectRegistry registry(fixture.allocator, fixture.types, {RegistryContextHigh, 9});
    ScriptRegistryContext context;
    context.settings = &fixture.config.Context();
    REQUIRE(session.BindRegistry(registry, registry.OwnerAccess(), context, fixture.reason));
    CHECK(session.LinkSettings() == &fixture.config.Context());
    {
        auto made = registry.NewObject<CallTarget>(registry.OwnerAccess(), ReaderType);
        CHECK(made.IsOk());
    }

    REQUIRE(registry.Shutdown(registry.OwnerAccess()));
    REQUIRE(session.ReleaseRegistry(registry));
    CHECK(session.LinkSettings() == nullptr);
    CHECK(session.Close().IsOk());
}

// 태그 리터럴의 링크는 context의 태그 사전을 본다: 없으면 원인과 함께 거부되고, 있으면 묶인다.
TEST(ScriptSession_BindRegistryLinkTags) {
    Logs logs;
    Fixture fixture;
    REQUIRE(fixture.prepared);
    tags::TagDictionary dictionary(fixture.allocator);
    {
        tags::TagDictionaryBuilder builder(fixture.allocator);
        StringBuilder<256> report(fixture.allocator);
        REQUIRE(builder.TryAddText(TagSource, "Registry.json5"));
        REQUIRE(builder.TryBuild(dictionary, report));
    }

    Compiled tagCompiled(fixture.allocator);
    const sparks::BytecodeModule* tagModule =
        tagCompiled.Build(fixture.schema.View(), TagProgram, "Tags.spark", TagManifest);
    REQUIRE(tagModule != nullptr);
    ScriptSession session(fixture.allocator);
    REQUIRE(session.AddModule(*tagModule, fixture.reason));

    {
        ObjectRegistry registry(fixture.allocator, fixture.types, {RegistryContextHigh, 10});
        CHECK(session
                  .BindRegistry(registry, registry.OwnerAccess(), ScriptRegistryContext{},
                                fixture.reason)
                  .Error() != ErrorCode::None);
        CHECK(session.Runtime() == nullptr);
        CHECK(session.BoundRegistry() == nullptr);
        CHECK(fixture.reason.View().Contains("no tag dictionary is bound to the script runtime"));
        REQUIRE(registry.Shutdown(registry.OwnerAccess()));
    }

    fixture.reason.Clear();
    ObjectRegistry registry(fixture.allocator, fixture.types, {RegistryContextHigh, 11});
    ScriptRegistryContext context;
    context.tags = &dictionary;
    REQUIRE(session.BindRegistry(registry, registry.OwnerAccess(), context, fixture.reason));
    {
        auto made = registry.NewObject<CallTarget>(registry.OwnerAccess(), MarkerType);
        CHECK(made.IsOk());
    }

    REQUIRE(registry.Shutdown(registry.OwnerAccess()));
    REQUIRE(session.ReleaseRegistry(registry));
    CHECK(session.Close().IsOk());
}

} // namespace script_session_registry_tests_file

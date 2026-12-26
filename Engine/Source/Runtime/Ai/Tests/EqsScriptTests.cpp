#include <Ai/Tests/BtScriptTestSupport.h>
#include <Ai/Tests/EqsTestSupport.h>

#include <Ai/Eqs/Generators/EnvQueryGeneratorScript.generated.h>
#include <Ai/Eqs/Generators/EnvQueryGeneratorScript.h>
#include <Ai/Eqs/Items/EnvQueryItemTypeActor.h>
#include <Ai/Eqs/Script/EnvQueryScriptContext.generated.h>
#include <Ai/Eqs/Script/EnvQueryScriptGenerator.generated.h>
#include <Ai/Eqs/Script/EnvQueryScriptGenerator.h>
#include <Ai/Eqs/Script/EnvQueryScriptObject.generated.h>
#include <Navigation/NavLinkCustomComponent.generated.h>
#include <Navigation/NavLinkCustomComponent.h>
#include <Navigation/NavLinkProxy.generated.h>
#include <Navigation/NavLinkProxy.h>
#include <TestSupport/Test.h>

// EQS 스크립트 context와 생성기, smart link 재정의 시험이다(Docs/Design/AiRuntime 14.15절).
namespace rocks::test::ai_bt_script::eqs_script_tests_file {

using eqs_test::EqsScene;
using eqs_test::Near;

constexpr StringView EqsScriptSchema =
    R"({ "name": "EnvQueryScriptObject", "id": @{EnvQueryScriptObject}, "kind": "object", "functions": [
  { "name": "Querier", "id": @{EnvQueryScriptObject:Querier}, "returns": "Object?" },
  { "name": "QuerierActor", "id": @{EnvQueryScriptObject:QuerierActor}, "returns": "Actor?" } ] },
{ "name": "EnvQueryScriptContext", "id": @{EnvQueryScriptContext}, "kind": "object", "base": "EnvQueryScriptObject", "scriptExtensible": true, "functions": [
  { "name": "ProvideSingleActor", "id": @{EnvQueryScriptContext:ProvideSingleActor}, "overridable": true, "parameters": [ { "name": "querier", "type": "Actor?" } ], "returns": "Actor?" },
  { "name": "ProvideSingleLocation", "id": @{EnvQueryScriptContext:ProvideSingleLocation}, "overridable": true, "parameters": [ { "name": "querier", "type": "Actor?" } ], "returns": "Result<vec3>" },
  { "name": "ProvideActorsSet", "id": @{EnvQueryScriptContext:ProvideActorsSet}, "overridable": true, "parameters": [ { "name": "querier", "type": "Actor?" } ] },
  { "name": "ProvideLocationsSet", "id": @{EnvQueryScriptContext:ProvideLocationsSet}, "overridable": true, "parameters": [ { "name": "querier", "type": "Actor?" } ] },
  { "name": "AddActor", "id": @{EnvQueryScriptContext:AddActor}, "parameters": [ { "name": "actor", "type": "Actor?" } ] },
  { "name": "AddLocation", "id": @{EnvQueryScriptContext:AddLocation}, "parameters": [ { "name": "location", "type": "vec3" } ] } ] },
{ "name": "EnvQueryScriptGenerator", "id": @{EnvQueryScriptGenerator}, "kind": "object", "base": "EnvQueryScriptObject", "scriptExtensible": true, "functions": [
  { "name": "DoItemGeneration", "id": @{EnvQueryScriptGenerator:DoItemGeneration}, "overridable": true },
  { "name": "ContextLocations", "id": @{EnvQueryScriptGenerator:ContextLocations}, "returns": "Array<vec3>" },
  { "name": "ContextActors", "id": @{EnvQueryScriptGenerator:ContextActors}, "returns": "Array<Actor>" },
  { "name": "AddGeneratedVector", "id": @{EnvQueryScriptGenerator:AddGeneratedVector}, "parameters": [ { "name": "location", "type": "vec3" } ] },
  { "name": "AddGeneratedActor", "id": @{EnvQueryScriptGenerator:AddGeneratedActor}, "parameters": [ { "name": "actor", "type": "Actor?" } ] } ] },
{ "name": "NavLinkProxy", "id": @{NavLinkProxy}, "kind": "object", "base": "Actor", "scriptExtensible": true, "functions": [
  { "name": "IsSmartLinkEnabled", "id": @{NavLinkProxy:IsSmartLinkEnabled}, "returns": "bool" },
  { "name": "HasMovingAgents", "id": @{NavLinkProxy:HasMovingAgents}, "returns": "bool" },
  { "name": "ResumePathFollowing", "id": @{NavLinkProxy:ScriptResumePathFollowing}, "parameters": [ { "name": "agent", "type": "Actor?" } ] },
  { "name": "ReceiveSmartLinkReached", "id": @{NavLinkProxy:ReceiveSmartLinkReached}, "overridable": true, "parameters": [ { "name": "agent", "type": "Actor?" }, { "name": "destination", "type": "vec3" } ] } ] }
] })";

constexpr StringView EqsScriptSchemas[] = {ScriptTypeSchema, EqsScriptSchema};

constexpr StringView EqsScriptText = R"(
class OneActor : EnvQueryScriptContext {
    override fn ProvideSingleActor(querier: Actor?): Actor? {
        return querier;
    }
}

// 질의 주인을 함수로 읽는다: 객체와 Actor가 같고 부르는 동안에만 있다.
class SelfRead : EnvQueryScriptContext {
    override fn ProvideSingleActor(querier: Actor?): Actor? {
        if (Querier() == querier && QuerierActor() == querier) {
            return QuerierActor();
        }

        return null;
    }
}

class NoActor : EnvQueryScriptContext {
    override fn ProvideSingleActor(_: Actor?): Actor? {
        return null;
    }
}

// 부를 때마다 다르다: 위치, 없음, 실패 둘, 위치, 실패.
class OnePlace : EnvQueryScriptContext {
    var Calls: int = 0;

    override fn ProvideSingleLocation(_: Actor?): Result<vec3> {
        Calls = Calls + 1;
        if (Calls == 2) {
            return Error.NotFound;
        }

        if (Calls == 3 || Calls == 4 || Calls == 6) {
            return Error.Busy;
        }

        return vec3(10.0, 20.0, 30.0);
    }
}

// 빈 Actor는 버리고, 위치 더하기는 이 함수의 것이 아니다.
class ManyActors : EnvQueryScriptContext {
    override fn ProvideActorsSet(querier: Actor?) {
        AddActor(querier);
        AddActor(null);
        AddLocation(vec3(1.0, 2.0, 3.0));
        AddActor(querier);
        AddLocation(vec3(1.0, 2.0, 3.0));
    }
}

// 넷을 모두 재정의하면 위치 목록이 이긴다.
class Everything : EnvQueryScriptContext {
    override fn ProvideSingleActor(querier: Actor?): Actor? {
        return querier;
    }

    override fn ProvideSingleLocation(_: Actor?): Result<vec3> {
        return vec3(9.0, 9.0, 9.0);
    }

    override fn ProvideActorsSet(querier: Actor?) {
        AddActor(querier);
    }

    override fn ProvideLocationsSet(_: Actor?) {
        AddLocation(vec3(1.0, 0.0, 0.0));
        AddLocation(vec3(2.0, 0.0, 0.0));
        AddLocation(vec3(3.0, 0.0, 0.0));
    }
}

class Unwritten : EnvQueryScriptContext {
}

// context 위치마다 하나다. x에 몇 번째 실행인지 더한다(필드가 질의 사이에 이어진다).
class Above : EnvQueryScriptGenerator {
    @edit var Height: float = 100.0;
    var Runs: int = 0;

    override fn DoItemGeneration() {
        Runs = Runs + 1;
        for (at in ContextLocations()) {
            AddGeneratedVector(at + vec3(float(Runs), 0.0, Height));
        }
    }
}

class Around : EnvQueryScriptGenerator {
    override fn DoItemGeneration() {
        for (who in ContextActors()) {
            AddGeneratedActor(who);
        }
    }
}

class Mixed : EnvQueryScriptGenerator {
    override fn DoItemGeneration() {
        AddGeneratedVector(vec3(7.0, 0.0, 0.0));
        AddGeneratedVector(vec3(8.0, 0.0, 0.0));
        AddGeneratedActor(QuerierActor());
    }
}

class Idle : EnvQueryScriptGenerator {
}

class Leaper : NavLinkProxy {
    var Count: int = 0;
    var Passed: int = 0;

    override fn ReceiveSmartLinkReached(agent: Actor?, destination: vec3) {
        Count = Count + 1;
        if (agent != null) {
            Passed = Passed + 1;
        }

        if (Math.NearlyEqual(destination, vec3(400.0, 0.0, 0.0), 0.001)) {
            Passed = Passed + 2;
        }

        if (IsSmartLinkEnabled() && HasMovingAgents()) {
            Passed = Passed + 4;
        }

        ResumePathFollowing(agent);
    }
}
)";

constexpr StringView EqsScriptNames[] = {
    "OneActor",   "SelfRead",  "NoActor", "OnePlace",     "OnePlace.Calls", "ManyActors",
    "Everything", "Unwritten", "Above",   "Above.Height", "Above.Runs",     "Around",
    "Mixed",      "Idle",      "Leaper",  "Leaper.Count", "Leaper.Passed",
};

constexpr ScriptProgram EqsScripts{EqsScriptText, EqsScriptNames, EqsScriptSchemas};

constexpr Vec3d ActorPlace(10.0, 20.0, 30.0);
constexpr double GivenHeight = 50.0;
constexpr double DefaultHeight = 100.0;
constexpr int64 LeaperPassed = 7;

bool NearPoint(const Vec3d& value, const Vec3d& expected) noexcept {
    return Near(value.x, expected.x) && Near(value.y, expected.y) && Near(value.z, expected.z);
}

// 스크립트 World에 EQS subsystem을 더한 장면이다. 질의 에셋은 Sparks 클래스를 모르는 다른
// Registry에 있다.
struct EqsScriptScene {
    EqsScriptScene() noexcept : world(EqsScripts) {
        const WorldSubsystemType extras[] = {AiSystem::Type(), EnvQueryManager::Type()};
        ready = assets.registered && world.prepared && world.Start(true, extras);
        if (ready) {
            // 만들기 시간 Warning이 기계 속도에 매이지 않게 멈춘 시계를 쓴다.
            eqs_test::ResetClock(0.0);
            Manager().SetTimeSource(&eqs_test::ClockSeconds);
            owner = PlaceActor(ActorPlace);
            ready = !owner.IsNull();
        }
    }

    World& Current() noexcept {
        return *world.world;
    }

    EnvQueryManager& Manager() noexcept {
        return *Current().GetSubsystem<EnvQueryManager>();
    }

    ObjectHandle PlaceActor(const Vec3d& at) noexcept {
        auto actor = Current().SpawnActor<Actor>();
        if (!actor) {
            return {};
        }

        auto root = Current().AddComponent<SceneComponent>(actor.Value());
        if (!root) {
            return {};
        }

        const bool placed = Current()
                                .With<SceneComponent>(root.Value(),
                                                      [&](SceneComponent& scene) noexcept {
                                                          (void)scene.SetRelativeLocation(at);
                                                      })
                                .IsOk() &&
                            Current()
                                .With<Actor>(actor.Value(),
                                             [&](Actor& value) noexcept {
                                                 CHECK(value.SetRootComponent(root.Value()));
                                             })
                                .IsOk();
        return placed ? actor.Value() : ObjectHandle{};
    }

    // 스크립트 생성기 하나인 질의 에셋이다. edit(node)가 나머지를 고친다.
    template <class Edit>
    ObjectHandle Query(uint64 id, StringView scriptClass, EnvQueryScriptItemType itemType,
                       Edit&& edit) noexcept {
        const ObjectHandle query = assets.Query(id);
        const ObjectHandle node = assets.Node<EnvQueryGeneratorScript>(query);
        auto* data = assets.Get<EnvQueryGeneratorScript>(node);
        if (data == nullptr) {
            return {};
        }

        if (!scriptClass.IsEmpty()) {
            data->scriptClass = ClassRef<EnvQueryScriptGenerator>(EqsScripts.ClassId(scriptClass));
        }

        data->generatedItemType = itemType;
        edit(*data);
        return assets.AddOption(query, node).IsNull() ? ObjectHandle{} : query;
    }

    ObjectHandle Query(uint64 id, StringView scriptClass,
                       EnvQueryScriptItemType itemType) noexcept {
        return Query(id, scriptClass, itemType, [](EnvQueryGeneratorScript&) noexcept {});
    }

    SharedPtr<EnvQueryResult> Run(const SharedPtr<const EnvQueryTemplate>& query) noexcept {
        EnvQueryRequest request(world.allocator, query, owner);
        return Manager().RunInstantQuery(request, EnvQueryRunMode::AllMatching);
    }

    // context 값을 준비하는 새 질의다(질의마다 값을 다시 낸다).
    SharedPtr<EnvQueryInstance> Fresh(const SharedPtr<const EnvQueryTemplate>& query) noexcept {
        EnvQueryRequest request(world.allocator, query, owner);
        return Manager().PrepareQueryInstance(request, EnvQueryRunMode::AllMatching);
    }

    Logs logs;
    EqsScene assets;
    ScriptBtWorld world;
    ObjectHandle owner;
    bool ready = false;
};

// 재정의 넷의 값, 버리는 값, 우선순위와 진단이다.
TEST(EqsScript_ContextValues) {
    EqsScriptScene scene;
    REQUIRE(scene.ready);
    auto query = scene.assets.BuildQuery(scene.Query(1, "Above", EnvQueryScriptItemType::Point));
    REQUIRE(query);
    const auto locations = [&](StringView context, Array<Vec3d>& out) noexcept {
        out.Clear();
        const SharedPtr<EnvQueryInstance> instance = scene.Fresh(query.Value());
        return instance && instance->PrepareContext(EqsScripts.IdOf(context), out);
    };
    const auto actors = [&](StringView context, Array<ObjectHandle>& out) noexcept {
        out.Clear();
        const SharedPtr<EnvQueryInstance> instance = scene.Fresh(query.Value());
        return instance && instance->PrepareContext(EqsScripts.IdOf(context), out);
    };

    Array<Vec3d> places(scene.world.allocator);
    Array<ObjectHandle> found(scene.world.allocator);
    REQUIRE(actors("OneActor", found));
    REQUIRE(found.Size() == 1);
    CHECK(found[0] == scene.owner);
    REQUIRE(locations("OneActor", places));
    REQUIRE(places.Size() == 1);
    CHECK(NearPoint(places[0], ActorPlace));
    REQUIRE(actors("SelfRead", found));
    CHECK(found[0] == scene.owner);
    CHECK(!locations("NoActor", places));

    // 객체를 나누므로 호출 수가 질의 사이에 이어진다.
    REQUIRE(locations("OnePlace", places));
    CHECK(NearPoint(places[0], Vec3d(10.0, 20.0, 30.0)));
    CHECK(!locations("OnePlace", places));
    CHECK(scene.logs.Warnings() == 0);
    CHECK(!locations("OnePlace", places));
    CHECK(!locations("OnePlace", places));
    CHECK(scene.logs.Errors() == 1);
    CHECK(scene.logs.Contains("EQS script OnePlace ProvideSingleLocation failed (Busy)"));
    CHECK(locations("OnePlace", places));
    CHECK(!locations("OnePlace", places));
    CHECK(scene.logs.Errors() == 2);
    CHECK(scene.logs.Warnings() == 2);

    REQUIRE(actors("ManyActors", found));
    REQUIRE(found.Size() == 2);
    CHECK(found[1] == scene.owner);
    CHECK(scene.logs.Warnings() == 3);
    CHECK(scene.logs.Contains("EQS script ManyActors called AddLocation outside"));

    REQUIRE(locations("Everything", places));
    REQUIRE(places.Size() == 3);
    CHECK(NearPoint(places[2], Vec3d(3.0, 0.0, 0.0)));
    CHECK(scene.logs.Warnings() == 3);

    CHECK(!locations("Unwritten", places));
    CHECK(!locations("Unwritten", places));
    CHECK(scene.logs.Warnings() == 4);
    CHECK(scene.logs.Contains("EQS script Unwritten overrides none of the Provide functions"));
}

// 끝내 등록되지 않은 id는 질의가, 다른 Sparks 클래스도 질의가 거부한다.
TEST(EqsScript_ContextClassChecks) {
    EqsScriptScene scene;
    REQUIRE(scene.ready);
    const auto run = [&](uint64 id, const Guid& context) noexcept {
        auto query = scene.assets.BuildQuery(
            scene.Query(id, "Above", EnvQueryScriptItemType::Point,
                        [&](EnvQueryGeneratorScript& node) noexcept { node.context = context; }));
        return query ? scene.Run(query.Value()) : SharedPtr<EnvQueryResult>();
    };

    auto missing = run(1, MissingScriptClass);
    REQUIRE(missing);
    CHECK(missing->items.IsEmpty());
    CHECK(scene.logs.Contains("can't use context unknown: NotFound"));
    auto other = run(2, EqsScripts.IdOf("Around"));
    REQUIRE(other);
    CHECK(other->items.IsEmpty());
    CHECK(scene.logs.Contains("can't use context Around: NotFound"));
    CHECK(scene.logs.Errors() == 2);

    // 등록된 struct·클래스가 어긋나면 template이 거부한다.
    CHECK(!run(3, GeneratedType<Actor>::Id()));
    CHECK(!run(4, GeneratedType<EnvQueryScriptContext>::Id()));
}

// context를 스크립트로 준 생성기: 노드별 값, 질의 사이의 필드, template 교체와 캐시 비우기.
TEST(EqsScript_GeneratorVectors) {
    EqsScriptScene scene;
    REQUIRE(scene.ready);
    const ObjectHandle asset = scene.Query(
        1, "Above", EnvQueryScriptItemType::Point, [&](EnvQueryGeneratorScript& node) noexcept {
            node.context = EqsScripts.IdOf("Everything");
            CHECK(AddMember(scene.assets, node.scriptValues, "Height",
                            PropertyBagPropertyType::Float64));
            CHECK(node.scriptValues.SetFloat64("Height", GivenHeight));
        });
    auto query = scene.assets.BuildQuery(asset);
    REQUIRE(query);
    // 점수가 같으면 나중에 만든 item이 앞이라 처음 만든 것은 마지막이다.
    const auto firstOf = [&](const SharedPtr<const EnvQueryTemplate>& used) noexcept {
        const SharedPtr<EnvQueryResult> result = scene.Run(used);
        return result && result->items.Size() == 3 ? result->ItemAsLocation(scene.Current(), 2)
                                                   : Vec3d();
    };

    CHECK(NearPoint(firstOf(query.Value()), Vec3d(2.0, 0.0, GivenHeight)));
    CHECK(NearPoint(firstOf(query.Value()), Vec3d(3.0, 0.0, GivenHeight)));

    // 다른 template은 다른 객체이고, 앞의 것은 그대로 이어진다.
    auto second = scene.assets.BuildQuery(asset);
    REQUIRE(second);
    CHECK(NearPoint(firstOf(second.Value()), Vec3d(2.0, 0.0, GivenHeight)));
    CHECK(NearPoint(firstOf(query.Value()), Vec3d(4.0, 0.0, GivenHeight)));

    // 캐시를 비우면 새 객체다.
    scene.Manager().ClearTemplateCache();
    CHECK(NearPoint(firstOf(query.Value()), Vec3d(2.0, 0.0, GivenHeight)));

    // 기본 context는 질의 주인이고 값을 주지 않으면 필드 초기값이다.
    auto plain = scene.assets.BuildQuery(scene.Query(2, "Above", EnvQueryScriptItemType::Point));
    REQUIRE(plain);
    const SharedPtr<EnvQueryResult> around = scene.Run(plain.Value());
    REQUIRE(around);
    REQUIRE(around->items.Size() == 1);
    CHECK(NearPoint(around->ItemAsLocation(scene.Current(), 0),
                    ActorPlace + Vec3d(1.0, 0.0, DefaultHeight)));
    CHECK(scene.logs.Warnings() == 0);
}

// Actor item, 형식이 어긋난 더하기, 재정의 없음이다.
TEST(EqsScript_GeneratorItemTypes) {
    EqsScriptScene scene;
    REQUIRE(scene.ready);
    auto actors = scene.assets.BuildQuery(scene.Query(
        1, "Around", EnvQueryScriptItemType::Actor, [&](EnvQueryGeneratorScript& node) noexcept {
            node.context = EqsScripts.IdOf("OneActor");
        }));
    REQUIRE(actors);
    SharedPtr<EnvQueryResult> result = scene.Run(actors.Value());
    REQUIRE(result);
    REQUIRE(result->items.Size() == 1);
    CHECK(result->ItemAsActor(0) == scene.owner);
    CHECK(scene.logs.Warnings() == 0);

    // Actor 형식: 위치 둘은 Error 한 번 뒤 버리고 Actor만 남는다.
    auto wantsActors =
        scene.assets.BuildQuery(scene.Query(2, "Mixed", EnvQueryScriptItemType::Actor));
    REQUIRE(wantsActors);
    result = scene.Run(wantsActors.Value());
    REQUIRE(result);
    CHECK(result->items.Size() == 1);
    CHECK(scene.logs.Errors() == 1);
    CHECK(scene.logs.Contains("added a location, but its generator makes Actor"));

    // Point 형식: Actor는 Error 뒤 그 위치다.
    auto wantsPoints =
        scene.assets.BuildQuery(scene.Query(3, "Mixed", EnvQueryScriptItemType::Point));
    REQUIRE(wantsPoints);
    result = scene.Run(wantsPoints.Value());
    REQUIRE(result);
    REQUIRE(result->items.Size() == 3);
    CHECK(NearPoint(result->ItemAsLocation(scene.Current(), 0), ActorPlace));
    CHECK(scene.logs.Errors() == 2);
    CHECK(scene.logs.Contains("added an Actor, but its generator makes Point"));

    auto idle = scene.assets.BuildQuery(scene.Query(4, "Idle", EnvQueryScriptItemType::Point));
    REQUIRE(idle);
    CHECK(scene.Run(idle.Value())->items.IsEmpty());
    CHECK(scene.Run(idle.Value())->items.IsEmpty());
    CHECK(scene.logs.Warnings() == 3);
    CHECK(scene.logs.Contains("does not override DoItemGeneration"));
}

// 노드 설정의 거부와 만들기 실패다. 질의 밖에서 부른 함수는 무시한다.
TEST(EqsScript_GeneratorFailures) {
    EqsScriptScene scene;
    REQUIRE(scene.ready);
    CHECK(scene.assets.BuildQuery(scene.Query(1, "", EnvQueryScriptItemType::Point)).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(scene.logs.Contains("has no script class"));
    CHECK(scene.assets
              .BuildQuery(scene.Query(2, "", EnvQueryScriptItemType::Point,
                                      [](EnvQueryGeneratorScript& node) noexcept {
                                          node.scriptClass = ClassRef<EnvQueryScriptGenerator>(
                                              TypeIdOf<EnvQueryScriptGenerator>());
                                      }))
              .Error() == ErrorCode::InvalidArgument);
    CHECK(scene.logs.Contains("must use a Sparks class derived from EnvQueryScriptGenerator"));

    auto missing = scene.assets.BuildQuery(scene.Query(
        3, "", EnvQueryScriptItemType::Point, [](EnvQueryGeneratorScript& node) noexcept {
            node.scriptClass = ClassRef<EnvQueryScriptGenerator>(MissingScriptClass);
        }));
    REQUIRE(missing);
    const SharedPtr<EnvQueryResult> result = scene.Run(missing.Value());
    REQUIRE(result);
    CHECK(result->items.IsEmpty());
    CHECK(scene.logs.Contains("could not create script generator ["));

    const uint32 warnings = scene.logs.Warnings();
    auto loose = scene.Current().CreateScriptObject(EqsScripts.ClassId("Above"), ObjectHandle{},
                                                    ScriptObjectPrepare{});
    REQUIRE(loose);
    CHECK(scene.world.OnScript<EnvQueryScriptGenerator>(
        loose.Value().Handle(), [](EnvQueryScriptGenerator& script) noexcept {
            CHECK(script.ContextLocations().IsEmpty());
            CHECK(script.ContextActors().IsEmpty());
            script.AddGeneratedVector(Vec3d());
            script.AddGeneratedVector(Vec3d());
            script.AddGeneratedActor(WeakObjectRef<Actor>());
            CHECK(script.Querier().Handle().IsNull());
        }));
    CHECK(scene.logs.Warnings() == warnings + 4);
    scene.Current().DestroyScriptObject(loose.Value().Handle());
}

// 스크립트 재정의가 이벤트보다 먼저 불린다.
TEST(EqsScript_SmartLinkOverride) {
    EqsScriptScene scene;
    REQUIRE(scene.ready);
    World& world = scene.Current();
    const ObjectHandle brain = scene.world.ControllerBrain();
    const ObjectHandle controller = scene.world.OwnerOf(brain);
    auto mover = world.With<AiController>(
        controller, [](AiController& value) noexcept { return value.PawnHandle(); });
    auto following = world.With<AiController>(
        controller, [](AiController& value) noexcept { return value.PathFollowingHandle(); });
    REQUIRE(mover && following);
    auto proxy = world.SpawnActor(EqsScripts.ClassId("Leaper"));
    REQUIRE(proxy);

    struct Seen {
        int32 events = 0;
        bool scriptFirst = false;
        ObjectHandle agent;
    } seen;
    ObjectHandle link;
    REQUIRE(world.With<NavLinkProxy>(proxy.Value(), [&](NavLinkProxy& value) noexcept {
        link = value.SmartLinkComponentHandle();
        CHECK(value.onSmartLinkReached.TryAddLambda(
            [&seen, &scene, self = proxy.Value()](WeakObjectRef<Actor> agent, Vec3d) noexcept {
                ++seen.events;
                seen.agent = agent.Handle();
                seen.scriptFirst = scene.world.IntIs(self, "Leaper.Count", 1);
            }));
    }));
    CHECK(world.With<NavLinkCustomComponent>(link, [&](NavLinkCustomComponent& value) noexcept {
        CHECK(value.OnLinkMoveStarted(following.Value(), Vec3d(400.0, 0.0, 0.0)));
    }));
    CHECK(seen.events == 1);
    CHECK(seen.scriptFirst);
    CHECK(seen.agent == mover.Value());
    CHECK(scene.world.IntIs(proxy.Value(), "Leaper.Passed", LeaperPassed));
    CHECK(scene.logs.Errors() == 0);
}

} // namespace rocks::test::ai_bt_script::eqs_script_tests_file

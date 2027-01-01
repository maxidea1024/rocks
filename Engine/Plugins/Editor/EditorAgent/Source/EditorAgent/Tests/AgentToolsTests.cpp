#include <Base/Compiler.h>

// 에이전트 도구의 시험이다(Docs/Design/EditorAgent): 상태 요약, 값 읽기, 묶음 편집과 undo, 다른
// 쪽이 바꾼 것 알리기, 레벨이 바뀐 때.
#if ROCKS_WITH_EDITOR_DATA

#include <EditorBackend/Tests/EditorLevelSessionTestSupport.h>

#include "../Private/AgentTools.h"

#include <Core/Math/MathUtility.h>
#include <Core/Math/Quaternion.h>
#include <Core/Math/Rotator.h>
#include <EditorBackend/Commands/EditCommands.h>
#include <EditorBackend/Documents/EditDocument.h>
#include <EditorBackend/WorldEditing/WorldDocument.h>
#include <TestSupport/Test.h>
#include <World/Actor.h>
#include <World/Component.generated.h>
#include <World/Component.h>
#include <World/SceneComponent.h>
#include <WorldTestFixtures/CommandContainerFixture.generated.h>
#include <WorldTestFixtures/CommandContainerFixture.h>
#include <WorldTestFixtures/CommandShapeFixture.generated.h>
#include <WorldTestFixtures/CommandShapeFixture.h>

using namespace rocks;

namespace agent_tools_tests_file {

using asset_test::AssetEnv;
using asset_test::FixedId;
using editor::AgentCallStatus;
using editor::AgentTools;
using editor_level_session_test::LevelScene;
using editor_level_session_test::MainLevelId;
using editor_level_session_test::MainLevelPath;
using editor_level_session_test::OtherLevelId;
using world_fixture::CommandContainerProbeComponent;
using world_fixture::CommandShapeLevel;
using world_fixture::CommandShapeProbeComponent;
using world_fixture::SaveActor;

namespace {

constexpr uint64 Agent = 1;
constexpr uint64 OtherAgent = 2;
constexpr StringView NotesHeader = "-- changed since your last call";
// 도구 목록이 세션마다 쓰는 글의 상한이다. 토큰을 아끼려는 것이므로 넘으면 글을 줄인다.
constexpr usize MaxToolTextBytes = 4096;
constexpr double RotationTolerance = 1.0e-9;

struct Scene {
    explicit Scene(AssetEnv& env) noexcept
        : allocator(env.allocator), level(env), tools(env.allocator), out(env.allocator) {
    }

    bool Start(AssetEnv& env) noexcept {
        if (!level.Start(env) || !level.levels->Open(FixedId(MainLevelId))) {
            return false;
        }

        tools.SetEditor(
            {.levels = level.levels.Get(), .assets = &level.base.session, .types = &env.types});
        return true;
    }

    AgentCallStatus Call(StringView name, StringView arguments = "{}",
                         uint64 agent = Agent) noexcept {
        out.Clear();
        JsonDocument json(allocator);
        CHECK(json.Parse(arguments).Succeeded());
        return tools.Call(
            {.connection = agent, .ticket = ++ticket, .name = name, .arguments = json.Root()}, out);
    }

    bool Did(StringView name, StringView arguments = "{}", uint64 agent = Agent) noexcept {
        return Call(name, arguments, agent) == AgentCallStatus::Done;
    }

    bool Says(StringView text) const noexcept {
        return out.View().Contains(text, StringComparison::CaseSensitive);
    }

    // name인 Actor다. 없으면 빈 handle이다.
    ObjectHandle ActorNamed(StringView name) noexcept {
        World& world = *level.levels->GetWorld();
        ObjectHandle found;
        world.ForEachActor([&](ObjectHandle actor) noexcept {
            const auto label = world.With<Actor>(
                actor, [&](Actor& value) noexcept { return value.Label() == name; });
            if (label && label.Value()) {
                found = actor;
            }
        });
        return found;
    }

    // 앞 edit이 마지막에 만든 객체의 번호다("created #12 …"). 없으면 0이다.
    uint32 LastCreated() const noexcept {
        StringView rest = out.View();
        StringView before;
        StringView after;
        uint32 id = 0;
        while (rest.Split("created #", before, after)) {
            id = 0;
            for (usize index = 0; index < after.ByteCount() && after.Data()[index] >= '0' &&
                                  after.Data()[index] <= '9';
                 ++index) {
                id = id * 10 + static_cast<uint32>(after.Data()[index] - '0');
            }

            rest = after;
        }

        return id;
    }

    // name인 Actor의 컴포넌트 가운데 이름이 label인 것이다. 없으면 빈 handle이다.
    ObjectHandle ComponentNamed(StringView name, StringView label) noexcept {
        World& world = *level.levels->GetWorld();
        ObjectHandle found;
        static_cast<void>(world.With<Actor>(ActorNamed(name), [&](Actor& actor) noexcept {
            for (const ObjectHandle component : actor.Components()) {
                const auto same = world.With<Component>(
                    component, [&](Component& value) noexcept { return value.Label() == label; });
                found = same && same.Value() ? component : found;
            }
        }));
        return found;
    }

    // component의 월드 자리다. 자리가 없으면 원점이다.
    Vec3d LocationOf(ObjectHandle component) noexcept {
        const auto location = level.levels->GetWorld()->With<SceneComponent>(
            component, [](SceneComponent& value) noexcept { return value.WorldLocation(); });
        return location ? location.Value() : Vec3d();
    }

    double LifeSpanOf(StringView name) noexcept {
        const auto seconds = level.levels->GetWorld()->With<Actor>(
            ActorNamed(name), [](Actor& actor) noexcept { return actor.InitialLifeSpan(); });
        return seconds ? seconds.Value() : -1.0;
    }

    Allocator& allocator;
    LevelScene level;
    AgentTools tools;
    StringBuilder<4096> out;
    uint64 ticket = 0;
};

} // namespace

TEST(AgentTools_ToolTextIsShortAndSchemasParse) {
    SystemAllocator allocator;
    const AgentTools tools(allocator);
    usize bytes = 0;
    for (const editor::AgentTool& tool : tools.Tools()) {
        JsonDocument schema(allocator);
        CHECK(schema.Parse(tool.schema).Succeeded());
        CHECK(schema.Root().Find("type").GetString() == "object");
        bytes += tool.name.ByteCount() + tool.description.ByteCount() + tool.schema.ByteCount();
    }

    CHECK(tools.Tools().Size() == 9);
    CHECK(bytes < MaxToolTextBytes);
}

TEST(AgentTools_WithoutLevelSaysSo) {
    SystemAllocator allocator;
    AgentTools tools(allocator);
    StringBuilder<512> out(allocator);
    CHECK(tools.Call({.connection = Agent, .name = "state"}, out) == AgentCallStatus::Done);
    CHECK(out.View().Contains("no level is open"));
    out.Clear();
    CHECK(tools.Call({.connection = Agent, .name = "edit"}, out) == AgentCallStatus::Failed);
    CHECK(tools.Call({.connection = Agent, .name = "nothing"}, out) ==
          AgentCallStatus::UnknownTool);
}

TEST(AgentTools_ConnectingGivesState) {
    AssetEnv env;
    REQUIRE(env.Ready());
    Scene scene(env);
    REQUIRE(scene.Start(env));
    REQUIRE(scene.Did("edit", R"({"ops":[{"op":"spawn","type":"SaveActor","label":"Lamp"}]})"));

    scene.out.Clear();
    scene.tools.WriteInstructions(OtherAgent, scene.out);
    CHECK(scene.Says(MainLevelPath));
    CHECK(scene.Says("(unsaved changes)"));
    CHECK(scene.Says("Lamp:SaveActor"));
    // 이미 다 봤으므로 다음 결과에는 바뀐 것이 없다.
    REQUIRE(scene.Did("find", R"({"name":"lam"})", OtherAgent));
    CHECK(scene.Says("Lamp:SaveActor"));
    CHECK(!scene.Says(NotesHeader));
}

TEST(AgentTools_EditIsOneUndoStep) {
    AssetEnv env;
    REQUIRE(env.Ready());
    Scene scene(env);
    REQUIRE(scene.Start(env));
    REQUIRE(scene.Did("edit", R"({"title":"Place lamps","ops":[)"
                              R"({"op":"spawn","type":"SaveActor","label":"Lamp","as":"a",)"
                              R"("values":{"initialLifeSpan":3,"runtimeGrid":"Near"}},)"
                              R"({"op":"spawn","type":"Actor","label":"Base","at":[100,0,50]},)"
                              R"({"id":"a","values":{"initialLifeSpan":5}}]})"));
    CHECK(scene.Says("created #"));
    CHECK(scene.Says("Base:Actor @100,0,50"));
    CHECK(scene.LifeSpanOf("Lamp") == 5.0);
    // 자기가 한 일은 다시 알리지 않는다.
    CHECK(!scene.Says(NotesHeader));

    REQUIRE(scene.Did("undo"));
    CHECK(scene.Says("undid \"Place lamps\""));
    CHECK(scene.ActorNamed("Lamp").IsNull());
    CHECK(scene.ActorNamed("Base").IsNull());
    REQUIRE(scene.Did("undo", R"({"redo":true})"));
    CHECK(scene.LifeSpanOf("Lamp") == 5.0);
    // 에이전트의 명령이 끝나면 문서는 다시 바깥 명령을 받지 않는다.
    CHECK(!scene.level.levels->Document()->AcceptsRemote());
}

TEST(AgentTools_FailedEditChangesNothing) {
    AssetEnv env;
    REQUIRE(env.Ready());
    Scene scene(env);
    REQUIRE(scene.Start(env));
    CHECK(scene.Call("edit", R"({"ops":[{"op":"spawn","type":"SaveActor","label":"Lamp","as":"a"},)"
                             R"({"id":"a","values":{"nothing":1}}]})") == AgentCallStatus::Failed);
    CHECK(scene.Says("ops[1] failed"));
    // 없는 필드면 있는 이름을 알려 준다.
    CHECK(scene.Says("nothing: no such field. SaveActor has "));
    CHECK(scene.Says("label, folderId, runtimeGrid"));
    CHECK(!scene.Says("score"));
    CHECK(scene.ActorNamed("Lamp").IsNull());
    CHECK(!scene.level.levels->Document()->History().CanUndo().allowed);

    CHECK(scene.Call("edit", R"({"ops":[{"op":"spawn","type":"SaveAct"}]})") ==
          AgentCallStatus::Failed);
    CHECK(scene.Says("Similar: SaveActor"));

    // 비슷한 이름이 있으면 그것만 알려 준다.
    CHECK(scene.Call("edit", R"({"ops":[{"op":"spawn","type":"SaveActor","label":"Lamp",)"
                             R"("values":{"grid":1}}]})") == AgentCallStatus::Failed);
    CHECK(scene.Says("grid: no such field. Similar: runtimeGrid (SaveActor)"));
    CHECK(!scene.Says("folderId"));

    // 인스펙터에서 고칠 수 없는 필드(Edit 지정자가 없는 필드)는 에이전트도 고치지 못한다.
    CHECK(scene.Call("edit", R"({"ops":[{"op":"spawn","type":"SaveActor","label":"Lamp",)"
                             R"("values":{"score":3}}]})") == AgentCallStatus::Failed);
    CHECK(scene.Says("score: Rejected NotEditable"));
    CHECK(scene.ActorNamed("Lamp").IsNull());
}

// 모르는 인자를 넘겨 버리면 에이전트는 시킨 대로 됐다고 여긴다.
TEST(AgentTools_RefusesArgumentsItDoesNotKnow) {
    AssetEnv env;
    Scene scene(env);
    REQUIRE(scene.Start(env));
    const auto refuses = [&](StringView name, StringView arguments, StringView reason) noexcept {
        return scene.Call(name, arguments) == AgentCallStatus::Failed && scene.Says(reason);
    };
    CHECK(refuses("view", R"({"from":[0,0,0],"size":256})",
                  "no argument \"from\"; use focus, at, rot, size"));
    CHECK(refuses("view", R"({"size":[900,900]})", "size must be an integer"));
    CHECK(refuses("view", R"({"focus":["Ball"]})", "focus must be an object ID"));
    CHECK(refuses("log", R"({"level":"fatal"})", "level must be one of info, warning, error"));
    CHECK(refuses("get", R"({"ids":[1,true]})", "ids[1] must be an object ID"));
    const uint64 before = scene.level.levels->Document()->Revision();
    CHECK(refuses("edit",
                  R"({"ops":[{"op":"spawn","type":"SaveActor","label":"Lamp"},)"
                  R"({"op":"spawn","type":"SaveActor","position":[0,0,9]}]})",
                  "ops[1]: no argument \"position\"; use op, "));
    CHECK(refuses("edit", R"({"ops":[{"op":"move","id":1}]})", "ops[0].op must be one of set, "));
    CHECK(scene.level.levels->Document()->Revision() == before);

    // null은 주지 않은 것과 같고, 인자가 없는 도구는 무엇이 와도 답한다.
    CHECK(scene.Did("find", R"({"name":null,"limit":100000})"));
    CHECK(scene.Did("state", R"({"detail":"all"})"));
}

TEST(AgentTools_GetShowsOnlyChangedValues) {
    AssetEnv env;
    REQUIRE(env.Ready());
    Scene scene(env);
    REQUIRE(scene.Start(env));
    REQUIRE(scene.Did("edit", R"({"ops":[{"op":"spawn","type":"SaveActor","label":"Lamp",)"
                              R"("values":{"runtimeGrid":"Near"}}]})"));
    StringBuilder<64> ask(scene.allocator);
    const StringView created = scene.out.View();
    const usize start = created.Find("#") + 1;
    const usize end = created.Find(" Lamp");
    REQUIRE(end > start && end < created.ByteCount());
    // 다음 호출이 out을 지우므로 번호를 복사한다.
    StringBuilder<16> id(scene.allocator);
    id.Append(created.SliceBytes(start, end - start));
    ask.AppendFormat("{{\"ids\":[{}]}}", id.View());
    REQUIRE(scene.Did("get", ask.View()));
    CHECK(scene.Says(" runtimeGrid \"Near\""));
    CHECK(!scene.Says(" score "));

    ask.Clear();
    ask.AppendFormat("{{\"ids\":[{}],\"paths\":[\"score\",\"nothing\"]}}", id.View());
    REQUIRE(scene.Did("get", ask.View()));
    CHECK(scene.Says(" score 0"));
    CHECK(scene.Says(" nothing (no such field)"));
    CHECK(!scene.Says(" runtimeGrid "));

    CHECK(scene.Call("get", R"({"ids":[9999]})") == AgentCallStatus::Failed);
    CHECK(scene.Says("#9999 does not exist"));
}

// 배열은 축 이름이 없으므로 쓰기와 읽기가 모두 x, y, z(회전은 pitch, yaw, roll) 순서여야 한다.
TEST(AgentTools_VectorsKeepAxisOrder) {
    AssetEnv env;
    REQUIRE(env.Ready());
    Scene scene(env);
    REQUIRE(scene.Start(env));
    REQUIRE(scene.Did("edit", R"({"ops":[{"op":"spawn","type":"Actor","label":"Base",)"
                              R"("at":[100,20,50],"rot":[10,20,30],"scale":[1,2,3]}]})"));
    World& world = *scene.level.levels->GetWorld();
    const auto root = world.With<Actor>(
        scene.ActorNamed("Base"), [](Actor& actor) noexcept { return actor.RootComponent(); });
    REQUIRE(root);
    const auto placed = world.With<SceneComponent>(
        root.Value(), [](SceneComponent& part) noexcept { return part.RelativeTransform(); });
    REQUIRE(placed);
    CHECK(placed.Value().translation == Vec3d(100.0, 20.0, 50.0));
    CHECK(placed.Value().scale == Vec3d(1.0, 2.0, 3.0));
    const Quatd turned = Rotator<double>(10.0, 20.0, 30.0).ToQuaternion();
    CHECK(math::Abs(placed.Value().rotation.x - turned.x) < RotationTolerance);
    CHECK(math::Abs(placed.Value().rotation.y - turned.y) < RotationTolerance);
    CHECK(math::Abs(placed.Value().rotation.z - turned.z) < RotationTolerance);
    CHECK(math::Abs(placed.Value().rotation.w - turned.w) < RotationTolerance);

    REQUIRE(scene.Did("find", R"({"name":"Base"})"));
    CHECK(scene.Says("Base:Actor @100,20,50"));
    const StringView found = scene.out.View();
    StringBuilder<256> ask(scene.allocator);
    ask.AppendFormat("{{\"ids\":[\"{}\"],\"paths\":[\"relativeTransform.translation\","
                     "\"relativeTransform.rotation\",\"relativeTransform.scale\"]}}",
                     found.SliceBytes(0, found.Find(" ")));
    REQUIRE(scene.Did("get", ask.View()));
    CHECK(scene.Says(" relativeTransform.translation [100.0,20.0,50.0]"));
    CHECK(scene.Says(" relativeTransform.rotation [10,20,30]"));
    CHECK(scene.Says(" relativeTransform.scale [1.0,2.0,3.0]"));
}

// 더한 컴포넌트는 인스펙터의 Add처럼 Actor의 루트나 적은 부모에 붙고 겹치지 않는 이름을 가진다.
TEST(AgentTools_AddAttachesTheComponent) {
    AssetEnv env;
    REQUIRE(env.Ready());
    Scene scene(env);
    REQUIRE(scene.Start(env));
    REQUIRE(scene.Did("edit",
                      R"({"ops":[)"
                      R"({"op":"spawn","type":"Actor","label":"Base","at":[100,20,50],"as":"a"},)"
                      R"({"op":"add","id":"a","type":"SaveComponent","at":[1,2,3],"as":"first"},)"
                      R"({"op":"add","id":"a","type":"SaveComponent"},)"
                      R"({"op":"add","id":"a","type":"SaveComponent","label":"Tip",)"
                      R"("parent":"first","at":[10,0,0]},)"
                      R"({"op":"add","id":"a","type":"SaveComponent","label":"Loose",)"
                      R"("parent":null,"at":[7,0,0]},)"
                      R"({"op":"add","id":"a","type":"SaveComponent","label":"Self",)"
                      R"("parent":"a","at":[0,5,0]},)"
                      R"({"op":"add","id":"a","type":"CommandContainerProbeComponent"}]})"));
    CHECK(scene.LocationOf(scene.ComponentNamed("Base", "Save")) == Vec3d(101.0, 22.0, 53.0));
    CHECK(scene.LocationOf(scene.ComponentNamed("Base", "Save1")) == Vec3d(100.0, 20.0, 50.0));
    CHECK(scene.LocationOf(scene.ComponentNamed("Base", "Tip")) == Vec3d(111.0, 22.0, 53.0));
    CHECK(scene.LocationOf(scene.ComponentNamed("Base", "Loose")) == Vec3d(107.0, 20.0, 50.0));
    CHECK(scene.LocationOf(scene.ComponentNamed("Base", "Self")) == Vec3d(100.0, 25.0, 50.0));
    // 자리가 없는 컴포넌트는 붙이지 않고 더한다.
    CHECK(!scene.ComponentNamed("Base", "CommandContainerProbe").IsNull());

    REQUIRE(scene.Did("undo"));
    CHECK(scene.ActorNamed("Base").IsNull());
}

// 다른 Actor의 컴포넌트나 자리가 없는 것은 부모가 될 수 없다.
TEST(AgentTools_AddRefusesWrongParents) {
    AssetEnv env;
    REQUIRE(env.Ready());
    Scene scene(env);
    REQUIRE(scene.Start(env));
    REQUIRE(scene.Did("edit", R"({"ops":[{"op":"spawn","type":"Actor","label":"Base"},)"
                              R"({"op":"spawn","type":"Actor","label":"Other"}]})"));
    const auto refuses = [&](StringView add, StringView reason) noexcept {
        StringBuilder<512> text(env.allocator);
        text.AppendFormat(R"({{"ops":[{{"op":"spawn","type":"Actor","label":"Third","as":"c"}},)"
                          R"({{"op":"spawn","type":"Actor","label":"Fourth","as":"d"}},)"
                          R"({{"op":"add","id":"d","type":"SaveComponent","as":"far"}},)"
                          R"({{"op":"add","id":"c","type":"CommandContainerProbeComponent",)"
                          R"("as":"flat"}},{{"op":"add","id":"c",{}}}]}})",
                          add);
        return scene.Call("edit", text.View()) == AgentCallStatus::Failed && scene.Says(reason) &&
               scene.ActorNamed("Third").IsNull();
    };
    CHECK(refuses(R"("type":"SaveComponent","parent":"far")", "the same actor"));
    CHECK(refuses(R"("type":"SaveComponent","parent":"flat")", "the same actor"));
    CHECK(refuses(R"("type":"SaveComponent","parent":"nothing")", "does not exist"));
    CHECK(refuses(R"("type":"SaveComponent","label":"")", "the label is empty"));
}

// Optional은 담긴 값의 모양으로 쓰고 null이면 꺼진다. 적지 않은 멤버는 그대로다.
TEST(AgentTools_WritesOptionals) {
    AssetEnv env;
    REQUIRE(env.Ready());
    Scene scene(env);
    REQUIRE(scene.Start(env));
    REQUIRE(scene.Did("edit",
                      R"({"ops":[{"op":"spawn","type":"Actor","label":"Base","as":"a"},)"
                      R"({"op":"add","id":"a","type":"CommandShapeProbeComponent",)"
                      R"("label":"Probe","as":"c","values":{"maybeCount":5,"maybeLevel":"High",)"
                      R"("maybeSettings":{"width":9}}}]})"));
    const ObjectHandle probe = scene.ComponentNamed("Base", "Probe");
    const uint32 id = scene.LastCreated();
    REQUIRE(id != 0);
    const auto read = [&](auto&& check) noexcept {
        const auto seen =
            scene.level.levels->GetWorld()->With<CommandShapeProbeComponent>(probe, check);
        return seen && seen.Value();
    };
    CHECK(read([](CommandShapeProbeComponent& value) noexcept {
        return value.maybeCount && *value.maybeCount == 5 && value.maybeLevel &&
               *value.maybeLevel == CommandShapeLevel::High && value.maybeSettings &&
               value.maybeSettings->width == 9;
    }));

    // 켜진 struct에 빈 객체를 쓰면 바뀌는 것이 없다(기본값으로 돌아가지 않는다).
    const auto set = [&](StringView values) noexcept {
        StringBuilder<256> text(env.allocator);
        text.AppendFormat(R"({{"ops":[{{"id":{},"values":{}}}]}})", id, values);
        return scene.Did("edit", text.View());
    };
    CHECK(set(R"({"maybeSettings":{}})"));
    CHECK(read([](CommandShapeProbeComponent& value) noexcept {
        return value.maybeSettings && value.maybeSettings->width == 9;
    }));

    // null은 끈다.
    CHECK(set(R"({"maybeCount":null,"maybeSettings":null})"));
    CHECK(read([](CommandShapeProbeComponent& value) noexcept {
        return !value.maybeCount && !value.maybeSettings && value.maybeLevel;
    }));

    // 꺼진 struct에 빈 객체를 쓰면 기본값으로 켜진다.
    CHECK(set(R"({"maybeSettings":{}})"));
    CHECK(read([](CommandShapeProbeComponent& value) noexcept {
        return value.maybeSettings && value.maybeSettings->width == 7;
    }));

    // 고칠 수 없는 것은 거부한다.
    CHECK(!set(R"({"shownOnly":3})"));
}

// 구조체 목록도 숫자 목록처럼 통째로 바뀌고, 원소 하나는 구조체로 바뀐다.
TEST(AgentTools_WritesListsOfStructs) {
    AssetEnv env;
    REQUIRE(env.Ready());
    Scene scene(env);
    REQUIRE(scene.Start(env));
    REQUIRE(scene.Did("edit", R"({"ops":[{"op":"spawn","type":"Actor","label":"Base","as":"a"},)"
                              R"({"op":"add","id":"a","type":"CommandContainerProbeComponent",)"
                              R"("label":"Probe","as":"c","values":{"numbers":[4,5],)"
                              R"("entries":[{"weight":3},{},{"weight":8}]}},)"
                              R"({"id":"c","values":{"entries[1]":{"weight":6}}}]})"));
    World& world = *scene.level.levels->GetWorld();
    const ObjectHandle probe = scene.ComponentNamed("Base", "Probe");
    const auto read = [&](auto&& check) noexcept {
        const auto seen = world.With<CommandContainerProbeComponent>(probe, check);
        return seen && seen.Value();
    };
    CHECK(read([](CommandContainerProbeComponent& value) noexcept {
        return value.numbers.Size() == 2 && value.numbers[1] == 5 && value.entries.Size() == 3 &&
               value.entries[0].weight == 3 && value.entries[1].weight == 6 &&
               value.entries[2].weight == 8;
    }));

    // 짧은 목록으로 바꾸면 남은 원소가 없다.
    REQUIRE(scene.Did("edit", R"({"ops":[{"op":"spawn","type":"Actor","label":"Other","as":"b"},)"
                              R"({"op":"add","id":"b","type":"CommandContainerProbeComponent",)"
                              R"("label":"Probe","as":"d","values":{"entries":[{"weight":3},{}]}},)"
                              R"({"id":"d","values":{"entries":[{"weight":9}]}}]})"));
    const auto shrunk = world.With<CommandContainerProbeComponent>(
        scene.ComponentNamed("Other", "Probe"), [](CommandContainerProbeComponent& value) noexcept {
            return value.entries.Size() == 1 && value.entries[0].weight == 9;
        });
    CHECK(shrunk && shrunk.Value());

    // 원소의 모르는 멤버는 아무것도 바꾸지 않고 까닭을 말한다.
    CHECK(scene.Call("edit",
                     R"({"ops":[{"op":"spawn","type":"Actor","label":"Third","as":"e"},)"
                     R"({"op":"add","id":"e","type":"CommandContainerProbeComponent",)"
                     R"("values":{"entries":[{"nothing":1}]}}]})") == AgentCallStatus::Failed);
    CHECK(scene.Says("nothing"));
    CHECK(scene.ActorNamed("Third").IsNull());
}

TEST(AgentTools_TellsWhatOthersChanged) {
    AssetEnv env;
    REQUIRE(env.Ready());
    Scene scene(env);
    REQUIRE(scene.Start(env));
    REQUIRE(scene.Did("state"));

    // 사용자가 하나를 놓고 고른다.
    const ObjectHandle placed = scene.level.Spawn();
    REQUIRE(!placed.IsNull());
    REQUIRE(scene.level.levels->Commands()
                .Select(scene.level.Header(), {.mode = editor::SelectionMode::Replace,
                                               .handles = Span<const ObjectHandle>(&placed, 1)})
                .IsSuccess());
    REQUIRE(scene.Did("find", R"({"types":"SaveActor"})"));
    CHECK(scene.Says(NotesHeader));
    CHECK(scene.Says("+#"));
    CHECK(scene.Says("selected #"));
    // 한 번 알린 것은 다시 알리지 않는다.
    REQUIRE(scene.Did("find", R"({"types":"SaveActor"})"));
    CHECK(!scene.Says(NotesHeader));

    // 다른 에이전트의 편집도 알린다.
    REQUIRE(scene.Did("edit", R"({"ops":[{"op":"spawn","type":"SaveActor","label":"Theirs"}]})",
                      OtherAgent));
    REQUIRE(scene.Did("find", R"({"types":"SaveActor"})"));
    CHECK(scene.Says("Theirs:SaveActor"));
}

TEST(AgentTools_SelectShowsObjectsToUser) {
    AssetEnv env;
    REQUIRE(env.Ready());
    Scene scene(env);
    REQUIRE(scene.Start(env));
    const ObjectHandle placed = scene.level.Spawn();
    REQUIRE(!placed.IsNull());
    REQUIRE(scene.Did("find", R"({"type":"SaveActor"})"));
    const StringView found = scene.out.View();
    StringBuilder<64> ask(scene.allocator);
    ask.AppendFormat("{{\"ids\":[\"{}\"]}}", found.SliceBytes(0, found.Find(" ")));
    REQUIRE(scene.Did("select", ask.View()));
    CHECK(!scene.Says(NotesHeader));
    CHECK(scene.level.levels->Document()->Selection().Elements().Size() == 1);
    REQUIRE(scene.Did("select", R"({"ids":[]})"));
    CHECK(scene.level.levels->Document()->Selection().Elements().IsEmpty());
}

TEST(AgentTools_AnotherLevelForgetsNumbers) {
    AssetEnv env;
    REQUIRE(env.Ready());
    Scene scene(env);
    REQUIRE(scene.Start(env));
    REQUIRE(scene.Did("state"));
    REQUIRE(scene.level.levels->Open(FixedId(OtherLevelId)));
    REQUIRE(scene.Did("find", R"({"types":"SaveActor"})"));
    CHECK(scene.Says("another level is open"));
    REQUIRE(scene.Did("state"));
    CHECK(scene.Says(editor_level_session_test::OtherLevelPath));

    // 세션을 거두면 레벨이 없는 것과 같다.
    scene.tools.SetEditor({});
    CHECK(scene.Call("find") == AgentCallStatus::Failed);
}

TEST(AgentTools_ActorKeepsNumberWhenLevelReopens) {
    AssetEnv env;
    REQUIRE(env.Ready());
    Scene scene(env);
    REQUIRE(scene.Start(env));
    const ObjectHandle placed = scene.level.Spawn();
    REQUIRE(!placed.IsNull() && scene.level.SaveSettled());
    REQUIRE(scene.Did("find", R"({"type":"SaveActor"})"));
    StringBuilder<64> ask(scene.allocator);
    ask.AppendFormat("{{\"ids\":[\"{}\"]}}",
                     scene.out.View().SliceBytes(0, scene.out.View().Find(" ")));
    REQUIRE(scene.Did("get", ask.View()));

    REQUIRE(scene.level.levels->Open(FixedId(OtherLevelId)));
    CHECK(!scene.Did("get", ask.View()));
    CHECK(scene.Says("does not exist"));

    // 다시 찾지 않고 옛 번호로 바로 부른다.
    REQUIRE(scene.level.levels->Open(FixedId(MainLevelId)));
    CHECK(scene.Did("get", ask.View()));
    CHECK(scene.Says("SaveActor"));
}

TEST(AgentTools_SearchesAssets) {
    AssetEnv env;
    REQUIRE(env.Ready());
    Scene scene(env);
    REQUIRE(scene.Start(env));
    REQUIRE(scene.Did("assets", R"({"query":"maps/main"})"));
    CHECK(scene.Says("/Game/Maps/Main LevelAsset"));
    CHECK(!scene.Says("/Game/Maps/Other"));
    REQUIRE(scene.Did("assets", R"({"folder":"/Game/Maps","limit":1})"));
    CHECK(scene.Says("+1 more"));
}

TEST(AgentTools_ReadsNewLogLines) {
    SystemAllocator allocator;
    auto log = RingLogSink::Create(allocator, 16);
    REQUIRE(static_cast<bool>(log));
    LogSystem logs(allocator, editor_level_session_test::ManualLogConfig());
    REQUIRE(logs.AddSink(*log.Value()));
    AgentTools tools(allocator);
    tools.SetEditor({.log = log.Value().Get()});
    StringBuilder<1024> out(allocator);
    CHECK(tools.Call({.connection = Agent, .name = "log"}, out) == AgentCallStatus::Done);
    CHECK(out.View().Contains("no log lines"));
    CHECK(static_cast<bool>(logs.RemoveSink(*log.Value())));
}

} // namespace agent_tools_tests_file

#endif

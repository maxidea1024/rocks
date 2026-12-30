#include "RenderSceneTestSupport.h"

#include <Config/Tests/ConfigTestSupport.h>

#include <Config/ConfigContext.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Move.h>
#include <Core/Text/String.h>
#include <Core/Text/StringBuilder.h>
#include <Platform/Fatal.h>
#include <RenderData/RenderIdleMovableReport.h>
#include <TestSupport/Test.h>
#include <World/ObjectName.h>
#include <WorldIntegration/WorldIntegrationSettings.h>

// render.shadow.list_idle_movables의 시험이다(Docs/Design/Renderer 43.5h절). 렌더러가 센 결과를
// packet의 자리에 직접 적고, 명령이 쓴 글을 본다. 출시 빌드에는 명령이 없으므로 시험도 없다.
#if !ROCKS_BUILD_RELEASE

namespace rocks::test {

namespace idle_movable_command_tests_file {

namespace {

using namespace rocks::test::render_scene_test_support;
using render::RenderIdleMovableList;

constexpr StringView List = "render.shadow.list_idle_movables";
constexpr StringView NoScene = "no world is drawing a scene\n";
constexpr StringView NotCounted = "idle Movable meshes have not been counted yet";
// 인스턴스가 packet에 실릴 때까지 넉넉한 프레임 수다.
constexpr int32 SettleFrames = 4;

struct ListText final : rocks::config::ConsoleSink {
    explicit ListText(Allocator& allocator) noexcept : text(allocator) {
    }

    Result<void> Write(StringView value) noexcept override {
        return text.TryAppend(value);
    }

    String text;
};

// 이 모듈의 명령이 있는 콘솔이다. World보다 오래 살아야 한다.
struct ListConsole {
    ListConsole() noexcept : context(settings.Context()) {
        auto made = SharedPtr<ListText>::TryMake(allocator, allocator);
        if (!made || !RegisterWorldIntegrationSettings(context) || !context.Sync() ||
            !context.CompleteStartup()) {
            platform::Fatal("Test console could not be made");
        }

        output = Move(made.Value());
    }

    // 명령이 쓴 글이다. 다음 부름까지 유효하다.
    StringView Run() noexcept {
        output->text.Clear();
        if (!context.ExecuteConsoleLine(List, output) || !context.Sync()) {
            platform::Fatal("Test console line could not be run");
        }

        return output->text.View();
    }

    SystemAllocator allocator;
    config::ConfigFixture settings{config::DevelopmentRules()};
    rocks::config::ConfigContext& context;
    SharedPtr<ListText> output;
};

// 메시 셋의 장면이다. instances는 packet에 추가된 순서대로다.
struct ListRig : SceneRig {
    explicit ListRig(ListConsole& console) noexcept : SceneRig(&console.context) {
    }

    bool Place() noexcept {
        // 머티리얼을 읽는 동안에는 인스턴스가 packet에 실리지 않는다.
        resources.Ensure(MaterialAsset).state = MaterialRenderState::Ready;
        for (usize index = 0; index < 3; ++index) {
            meshes[index] = AddMesh(actors[index]);
            if (meshes[index].IsNull()) {
                return false;
            }
        }

        return true;
    }

    // 놓은 메시를 렌더러가 받아들인 것으로 한다.
    bool Accept() noexcept {
        for (int32 index = 0; index < SettleFrames; ++index) {
            RenderSceneFrame frame;
            if (!Frame(frame) || frame.packets.IsEmpty()) {
                return false;
            }

            for (const render::RenderInstanceAdd& add : frame.packets[0].changes.adds) {
                if (added < 3) {
                    instances[added++] = add.id;
                }
            }

            connection->Commit(true);
        }

        return added == 3;
    }

    bool Show() noexcept {
        return Place() && Accept();
    }

    // world 번째 packet의 자리에 렌더러처럼 적는다.
    bool Answer(const RenderIdleMovableList& list, usize worldIndex = 0) noexcept {
        RenderSceneFrame frame;
        if (!Frame(frame) || frame.packets.Size() <= worldIndex ||
            frame.packets[worldIndex].idleMovableReport == nullptr) {
            return false;
        }

        const render::RendererFramePacket& packet = frame.packets[worldIndex];
        packet.idleMovableReport->Write(packet.scene.index, list);
        connection->Commit(true);
        return true;
    }

    // component의 줄이 시작하는 글이다.
    bool NamesOf(usize index, StringBuilderBase& out) noexcept {
        AppendObjectName(*world, actors[index], out);
        out.Append(" ");
        AppendObjectName(*world, meshes[index], out);
        return out.Status().IsOk();
    }

    ObjectHandle ComponentOf(render::RenderInstanceId instance) const noexcept {
        const Optional<ObjectHandle> found = scene->FindComponent(instance);
        return found.HasValue() ? found.Value() : ObjectHandle{};
    }

    ObjectHandle actors[3];
    ObjectHandle meshes[3];
    render::RenderInstanceId instances[3];
    usize added = 0;
};

RenderIdleMovableList Counted(Span<const render::RenderInstanceId> instances,
                              uint32 firstViews) noexcept {
    RenderIdleMovableList list;
    list.isCounted = true;
    for (const render::RenderInstanceId instance : instances) {
        const uint32 views = firstViews - list.listedCount;
        list.casters[list.listedCount++] = {instance, views};
        list.drawCount += views;
    }

    list.casterCount = list.listedCount;
    return list;
}

} // namespace

// 세기 전, 센 것이 없을 때, 센 뒤의 글이다. 물체는 결과의 순서대로 나온다.
TEST(IdleMovableCommand_ListsWhatTheRendererCounted) {
    ListConsole console;
    CHECK(console.Run() == NoScene);
    {
        ListRig rig(console);
        REQUIRE(rig.Begin() && rig.Show());
        CHECK(console.Run().StartsWith(NotCounted));
        RenderIdleMovableList none;
        none.isCounted = true;
        REQUIRE(rig.Answer(none));
        CHECK(console.Run() ==
              "0 idle Movable meshes, 0 caster and shadow view pairs redrawn every frame\n");

        // 추가된 순서와 다르게 적는다.
        const render::RenderInstanceId order[] = {rig.instances[2], rig.instances[0]};
        REQUIRE(rig.Answer(Counted(order, 6)));
        StringBuilder<> expected(rig.allocator);
        for (const render::RenderInstanceId instance : order) {
            const ObjectHandle component = rig.ComponentOf(instance);
            usize index = 0;
            while (index < 3 && rig.meshes[index] != component) {
                ++index;
            }

            REQUIRE(index < 3 && rig.NamesOf(index, expected));
            expected.Append(instance == order[0] ? ": 6 shadow views, not attached\n"
                                                 : ": 5 shadow views, not attached\n");
        }

        expected.Append(
            "2 idle Movable meshes, 11 caster and shadow view pairs redrawn every frame\n");
        REQUIRE(expected.Status());
        CHECK(console.Run() == expected.View());

        // 연결을 떼면 그릴 장면이 없다.
        REQUIRE(rig.scene->AttachConnection(nullptr));
        CHECK(console.Run() == NoScene);
    }

    CHECK(console.Run() == NoScene);
}

// 부모의 Mobility를 함께 적는다. 부모가 Movable이면 Static으로 바꿀 수 없다.
TEST(IdleMovableCommand_TellsTheMobilityOfTheParent) {
    ListConsole console;
    ListRig rig(console);
    REQUIRE(rig.Begin() && rig.Place());
    REQUIRE(rig.world->With<SceneComponent>(rig.meshes[0], [](SceneComponent& value) noexcept {
        value.SetMobility(ComponentMobility::Stationary);
    }));
    REQUIRE(
        IsTrue(rig.world->With<SceneComponent>(rig.meshes[1], [&](SceneComponent& value) noexcept {
            value.SetMobility(ComponentMobility::Movable);
            return value.AttachTo(rig.meshes[0], AttachmentRules::KeepRelativeTransform()).IsOk();
        })));
    REQUIRE(rig.Accept());
    for (const render::RenderInstanceId instance : rig.instances) {
        if (rig.ComponentOf(instance) == rig.meshes[1]) {
            REQUIRE(rig.Answer(Counted(Span<const render::RenderInstanceId>(&instance, 1), 2)));
        }
    }

    CHECK(console.Run().Contains(": 2 shadow views, attached to a Stationary component\n"));
}

// 센 뒤에 없어진 물체는 이름 없이 수만 적는다. 목록에 들지 못한 물체도 수로 알린다.
TEST(IdleMovableCommand_SkipsRemovedMeshesAndTellsTheRest) {
    ListConsole console;
    ListRig rig(console);
    REQUIRE(rig.Begin() && rig.Show());
    RenderIdleMovableList list = Counted(rig.instances, 3);
    list.casterCount = 70;
    list.drawCount = 200;
    REQUIRE(rig.world->DestroyActor(rig.actors[1]) && rig.Answer(list));
    const StringView text = console.Run();
    CHECK(text.EndsWith("and 67 more\n1 have been removed since they were counted\n70 idle "
                        "Movable meshes, 200 caster and shadow view pairs redrawn every "
                        "frame\n"));
    StringBuilder<> first(rig.allocator);
    REQUIRE(rig.NamesOf(0, first));
    CHECK(text.Contains(first.View()));
}

// 마지막에 시작한 World가 받는다. 그 World가 끝나면 앞의 World가 다시 받고, 미리보기 World는 받지
// 않는다.
TEST(IdleMovableCommand_LastStartedWorldAnswers) {
    ListConsole console;
    RenderIdleMovableList list;
    list.isCounted = true;
    list.casterCount = 5;
    list.drawCount = 9;
    {
        ListRig rig(console);
        REQUIRE(rig.Begin() && rig.AttachSecondWorld() && rig.Answer(list, 0));
        CHECK(console.Run().StartsWith(NotCounted));
        REQUIRE(rig.Answer(list, 1));
        CHECK(console.Run().Contains("5 idle Movable meshes, 9 caster"));
        list.casterCount = 7;
        REQUIRE(rig.Answer(list, 0));
        CHECK(console.Run().Contains("5 idle Movable meshes, 9 caster"));
        rig.secondWorld.Reset();
        CHECK(console.Run().Contains("7 idle Movable meshes, 9 caster"));
    }

    ListRig rig(console);
    REQUIRE(rig.Begin() && rig.AttachSecondWorld(WorldKind::Preview) && rig.Answer(list, 0));
    CHECK(console.Run().Contains("7 idle Movable meshes, 9 caster"));
}

// 떠난 World의 자리를 다음 World가 이어 써도 앞 장면의 결과를 읽지 않는다.
TEST(IdleMovableCommand_ReusedPlaceDoesNotShowTheOldScene) {
    ListConsole console;
    ListRig rig(console);
    REQUIRE(rig.Begin());
    RenderIdleMovableList list;
    list.isCounted = true;
    REQUIRE(rig.Answer(list));
    CHECK(rig.connection->IdleMovablesOf(*rig.scene).isCounted);
    REQUIRE(rig.scene->AttachConnection(nullptr));
    CHECK(!rig.connection->IdleMovablesOf(*rig.scene).isCounted);
    REQUIRE(rig.scene->AttachConnection(rig.connection.Get()));
    CHECK(!rig.connection->IdleMovablesOf(*rig.scene).isCounted);
    CHECK(console.Run().StartsWith(NotCounted));
}

} // namespace idle_movable_command_tests_file

} // namespace rocks::test

#endif

#include "ControlRigModuleEditScene.h"

#include <Base/InitializerList.h>

// 이미 잘못이 있는 목록을 고치는 명령의 시험이다(Docs/Design/ControlRig 18.10절).
namespace control_rig_module_old_problem_tests {

using namespace rocks;
using namespace rocks::rig_tools_test;

using ChangeKind = ControlRigModuleChange::Kind;
using Scene = ModuleEditScene;

inline constexpr uint64 PlainPackageId = 0x9250;

void AddConnection(Scene& scene, StringView module, StringView connector,
                   std::initializer_list<RigElementKey> targets) noexcept {
    ControlRigModuleConnection connection(scene.env.allocator);
    connection.connector = scene.env.N(connector);
    for (const RigElementKey& key : targets) {
        ControlRigTarget target;
        target.kind = key.kind;
        target.name = key.name;
        CHECK(connection.targets.TryPushBack(target));
    }

    CHECK(scene.Module(module).connections.TryPushBack(Move(connection)));
}

// 두 번 적은 커넥터를 끊으면 다음 항목이 대신 이어지지 않는다.
TEST(ControlRigModuleOldProblems_DisconnectTakesEveryEntry) {
    Scene scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.Add(scene.leg, "leg", scene.Bone("calf_l")) == ErrorCode::None);
    const RigElementKey root = scene.Bone("root");
    const RigElementKey foot = scene.Bone("foot_r");
    AddConnection(scene, "leg", "pole", {});
    AddConnection(scene, "leg", "pole", {root});
    AddConnection(scene, "leg", "pole", {foot});
    REQUIRE(scene.Disconnect("leg", "pole") == ErrorCode::None);
    CHECK(scene.ChangesAre({scene.Change(ChangeKind::Disconnected, "leg", "pole", root),
                            scene.Change(ChangeKind::Disconnected, "leg", "pole", foot)}));
    CHECK(scene.Module("leg").connections.Size() == 2);

    // 다시 이으면 하나만 남는다.
    AddConnection(scene, "leg", "pole", {});
    AddConnection(scene, "leg", "pole", {root});
    REQUIRE(scene.Connect("leg", "pole", {foot}) == ErrorCode::None);
    CHECK(scene.Module("leg").connections.Size() == 3 && scene.IsConnected("leg", "pole", {foot}));
}

// 대상이 없는 항목은 잇지 않은 것이다.
TEST(ControlRigModuleOldProblems_EmptyEntriesAreNotConnected) {
    Scene scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.Add(scene.leg, "leg", scene.Bone("calf_l")) == ErrorCode::None);
    scene.Module("leg").connections[1].targets.Clear();
    REQUIRE(AutoConnectControlRigModule(scene.Context(), scene.rig.object, scene.env.N("leg"),
                                        scene.result));
    CHECK(scene.ChangesAre(
        {scene.Change(ChangeKind::Connected, "leg", "end", scene.Bone("foot_l"))}));
    CHECK(scene.Module("leg").connections.Size() == 2 &&
          scene.IsConnected("leg", "end", {scene.Bone("foot_l")}));

    scene.Module("leg").connections[0].targets.Clear();
    REQUIRE(AutoConnectControlRigModule(scene.Context(), scene.rig.object, scene.env.N("leg"),
                                        scene.result));
    CHECK(scene.result.changes.IsEmpty());
    REQUIRE(scene.Disconnect("leg", "base") == ErrorCode::None);
    CHECK(scene.result.changes.IsEmpty() &&
          scene.IsConnected("leg", "end", {scene.Bone("foot_l")}));
}

// 앞의 rig도 쓸 수 없었다고 쓸 수 없는 rig로 바꾸어 주지 않는다.
TEST(ControlRigModuleOldProblems_ReplaceChecksTheNewRig) {
    Scene scene;
    TestPackage plain;
    REQUIRE(scene.ready && scene.Create<ControlRig>(PlainPackageId, plain));
    REQUIRE(scene.Add(scene.leg, "leg", scene.Bone("calf_l")) == ErrorCode::None);
    scene.RigOf(scene.leg).connectors.Clear();
    CHECK(scene.Replace("leg", plain.object) == ErrorCode::InvalidArgument);
    CHECK(scene.Replace("leg", scene.rig.object) == ErrorCode::InvalidArgument);
    CHECK(scene.Replace("leg", ObjectHandle{}) == ErrorCode::NotFound);
    CHECK(scene.Module("leg").rig.Handle() == scene.leg.object);
    // 다른 명령은 그대로 된다.
    CHECK(scene.Rename("leg", "limb") == ErrorCode::None);
    CHECK(scene.Replace("limb", scene.toe.object) == ErrorCode::None);
    CHECK(scene.Module("limb").rig.Handle() == scene.toe.object);
}

// 바꾼 rig에 생긴 커넥터와 변수가 옛 항목을 쓸 수 있게 하면서 잘못이 드러난다.
TEST(ControlRigModuleOldProblems_ReplaceDropsWhatItReveals) {
    Scene scene;
    TestPackage plain;
    REQUIRE(scene.ready && scene.Create<ControlRig>(PlainPackageId, plain));
    scene.AddConnector(plain, "base").isPrimary = true;
    CompileScene content(scene.env);
    scene.PutInto(plain, content);
    REQUIRE(scene.Compile(plain));
    REQUIRE(scene.Add(scene.leg, "a", scene.Bone("calf_l")) == ErrorCode::None);
    REQUIRE(scene.Add(plain, "b", scene.Bone("calf_r")) == ErrorCode::None);
    scene.Bind("a", "speed", "b", "speed");
    scene.Bind("b", "speed", "a", "speed");
    const RigElementKey nameless{RigElementKind::Bone, Name()};
    AddConnection(scene, "b", "end", {nameless});
    REQUIRE(scene.Rename("b", "c") == ErrorCode::None && scene.result.changes.IsEmpty());

    // 돌고 도는 변수 잇기는 하나만 끊는다.
    REQUIRE(scene.Replace("c", scene.leg.object) == ErrorCode::None);
    CHECK(scene.ChangesAre({scene.Change(ChangeKind::Disconnected, "c", "end", nameless),
                            scene.Change(ChangeKind::BindingRemoved, "c", "speed")}));
    CHECK(scene.Module("a").bindings.Size() == 1 && scene.Module("c").bindings.IsEmpty());
    CHECK(scene.IsConnected("c", "base", {scene.Bone("calf_r")}));
    CHECK(scene.Compile(scene.rig));
}

// 겹친 이름과 서로를 부모로 삼은 것은 차례와 이름을 바꾸면 다른 모듈에서 알린다.
TEST(ControlRigModuleOldProblems_OtherModulesCanStillChange) {
    Scene scene;
    REQUIRE(scene.ready);
    for (const StringView name : {"a", "b", "c", "d"}) {
        REQUIRE(scene.Add(scene.toe, name) == ErrorCode::None);
    }

    scene.Rig().modules[1].name = scene.env.N("a");
    REQUIRE(scene.ModulesAre({"a", "a", "c", "d"}));
    CHECK(scene.MoveTo("a", "") == ErrorCode::None);
    CHECK(scene.ModulesAre({"a", "c", "d", "a"}) && scene.result.changes.IsEmpty());
    // 겹친 것을 늘리지는 못한다.
    CHECK(scene.Rename("c", "a") == ErrorCode::AlreadyExists);
    REQUIRE(scene.Rename("a", "b") == ErrorCode::None);
    CHECK(scene.ModulesAre({"b", "c", "d", "a"}));
    CHECK(scene.Rename("b", "a") == ErrorCode::AlreadyExists);

    scene.Module("c").parent = scene.env.N("d");
    scene.Module("d").parent = scene.env.N("c");
    CHECK(scene.Rename("c", "e") == ErrorCode::None && scene.HasParent("d", "e"));
    CHECK(scene.Rename("d", "f") == ErrorCode::None && scene.HasParent("e", "f"));
    CHECK(scene.Remove("b") == ErrorCode::None && scene.ModulesAre({"e", "f", "a"}));
    CHECK(scene.MoveTo("f", "a") == ErrorCode::None && scene.HasParent("e", "f"));
    CHECK(scene.Compile(scene.rig));
}

} // namespace control_rig_module_old_problem_tests

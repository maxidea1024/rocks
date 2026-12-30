#include "ControlRigModuleEditScene.h"

#include <Base/InitializerList.h>

// 지금의 차례나 메시에서는 만들어지지 않는 요소에 이은 연결의 시험이다(Docs/Design/ControlRig
// 18.8절).
namespace control_rig_module_late_target_tests {

using namespace rocks;
using namespace rocks::rig_tools_test;

using ChangeKind = ControlRigModuleChange::Kind;

inline constexpr uint64 ImporterPackageId = 0x9242;

// 뒤의 모듈이 들인 본에 이으면 이어지는 자리로 옮긴다.
TEST(ControlRigModuleLateTargets_MovesBehindTheImporter) {
    ModuleEditScene scene;
    TestPackage importer;
    REQUIRE(scene.ready && scene.Create<ControlRig>(ImporterPackageId, importer) &&
            scene.MakeImporter(importer));
    REQUIRE(scene.Add(scene.leg, "leg", scene.Bone("calf_l")) == ErrorCode::None);
    REQUIRE(scene.Add(scene.toe, "toe", scene.Socket("leg/ankle")) == ErrorCode::None);
    REQUIRE(scene.Add(scene.leg, "other", scene.Bone("calf_r")) == ErrorCode::None);
    REQUIRE(scene.Connect("other", "pole", {scene.Socket("leg/knee")}) == ErrorCode::None);
    REQUIRE(scene.Add(importer, "import", scene.Socket("hip_l")) == ErrorCode::None);

    REQUIRE(scene.Connect("leg", "base", {scene.Bone("tail")}) == ErrorCode::None);
    CHECK(scene.ModulesAre({"toe", "other", "import", "leg"}));
    CHECK(scene.HasParent("leg", "") && scene.HasParent("toe", "leg"));
    CHECK(scene.IsConnected("leg", "base", {scene.Bone("tail")}));
    CHECK(scene.IsConnected("leg", "end", {scene.Bone("tip")}));
    CHECK(scene.IsConnected("toe", "base", {scene.Socket("leg/ankle")}));
    CHECK(scene.ChangesAre(
        {scene.Change(ChangeKind::ModuleMoved, "leg"),
         scene.Change(ChangeKind::Disconnected, "other", "pole", scene.Socket("leg/knee")),
         scene.Change(ChangeKind::Disconnected, "leg", "end", scene.Bone("foot_l")),
         scene.Change(ChangeKind::Connected, "leg", "end", scene.Bone("tip"))}));
    CHECK(scene.Compile(scene.rig) && scene.diagnostics.items.IsEmpty());

    // 이미 뒤에 있으면 옮기지 않는다. 앞에 있는 본이어도 그렇다.
    REQUIRE(scene.Connect("leg", "base", {scene.Bone("tail")}) == ErrorCode::None);
    CHECK(scene.result.changes.IsEmpty());
    REQUIRE(scene.Connect("other", "base", {scene.Bone("thigh_r")}) == ErrorCode::None);
    CHECK(scene.ModulesAre({"toe", "other", "import", "leg"}));

    // 나머지 커넥터는 지금 자리에서만 잇는다.
    CHECK(scene.Connect("other", "pole", {scene.Bone("tail")}) == ErrorCode::InvalidArgument);
}

// 메시가 없어서 본이 없을 뿐인 연결은 끊지 않는다.
TEST(ControlRigModuleLateTargets_KeepsBonesOfAMissingMesh) {
    ModuleEditScene scene;
    TestPackage importer;
    REQUIRE(scene.ready && scene.Create<ControlRig>(ImporterPackageId, importer) &&
            scene.MakeImporter(importer));
    REQUIRE(scene.Add(importer, "import", scene.Socket("hip_l")) == ErrorCode::None);
    REQUIRE(scene.Add(scene.leg, "leg", scene.Bone("tail")) == ErrorCode::None);
    REQUIRE(scene.Connect("leg", "pole", {scene.Bone("tip")}) == ErrorCode::None);
    const SharedPtr<const ControlRigBones> mesh = Move(scene.bones);
    scene.bones = SharedPtr<const ControlRigBones>();
    const auto isKept = [&]() noexcept {
        return scene.result.changes.IsEmpty() &&
               scene.IsConnected("leg", "base", {scene.Bone("tail")}) &&
               scene.IsConnected("leg", "end", {scene.Bone("tip")}) &&
               scene.IsConnected("leg", "pole", {scene.Bone("tip")});
    };
    CHECK(AutoConnectControlRigModule(scene.Context(), scene.rig.object, scene.env.N("leg"),
                                      scene.result));
    CHECK(isKept());
    REQUIRE(scene.Replace("leg", scene.leg.object) == ErrorCode::None);
    CHECK(isKept());

    // 메시가 있으면 새 rig의 규칙을 본다. toe의 base는 소켓에만 잇는다.
    scene.bones = mesh;
    REQUIRE(scene.Replace("leg", scene.toe.object) == ErrorCode::None);
    CHECK(scene.Module("leg").connections.IsEmpty());
}

// 앞의 모듈이 돌지 않아 소켓이 없을 뿐인 연결도 그대로다.
TEST(ControlRigModuleLateTargets_KeepsElementsOfAnIdleModule) {
    ModuleEditScene scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.Add(scene.leg, "a", scene.Bone("calf_l")) == ErrorCode::None);
    REQUIRE(scene.Add(scene.leg, "b", scene.Bone("calf_r")) == ErrorCode::None);
    REQUIRE(scene.Connect("b", "pole", {scene.Socket("a/knee")}) == ErrorCode::None);
    REQUIRE(scene.Add(scene.toe, "c", scene.Socket("a/ankle")) == ErrorCode::None);
    REQUIRE(scene.Disconnect("a", "end") == ErrorCode::None);
    REQUIRE(scene.Replace("b", scene.leg.object) == ErrorCode::None);
    CHECK(scene.result.changes.IsEmpty());
    CHECK(scene.IsConnected("b", "pole", {scene.Socket("a/knee")}));
    REQUIRE(scene.Replace("c", scene.toe.object) == ErrorCode::None);
    CHECK(scene.IsConnected("c", "base", {scene.Socket("a/ankle")}) && scene.HasParent("c", "a"));

    // 기본 커넥터가 이은 것이 없으면 그 자손인지도 알 수 없으므로 나머지를 둔다.
    REQUIRE(scene.Connect("a", "end", {scene.Bone("foot_l")}) == ErrorCode::None);
    REQUIRE(scene.Connect("b", "base", {scene.Socket("a/knee")}) == ErrorCode::None);
    REQUIRE(scene.IsConnected("b", "end", {scene.Bone("foot_l")}));
    REQUIRE(scene.Disconnect("a", "end") == ErrorCode::None);
    REQUIRE(scene.Replace("b", scene.leg.object) == ErrorCode::None);
    CHECK(scene.result.changes.IsEmpty() && scene.IsConnected("b", "end", {scene.Bone("foot_l")}));
}

} // namespace control_rig_module_late_target_tests

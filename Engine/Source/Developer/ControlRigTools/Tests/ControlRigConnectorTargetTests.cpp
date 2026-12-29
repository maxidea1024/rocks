#include "ControlRigModuleEditScene.h"

#include <Base/InitializerList.h>
#include <ControlRigTools/ControlRigNodeKeys.h>

// 커넥터를 이을 수 있는 요소를 찾는 시험이다(Docs/Design/ControlRig 18.8절).
namespace control_rig_connector_target_tests {

using namespace rocks;
using namespace rocks::rig_tools_test;

using Kind = RigElementKind;
using RuleKind = ControlRigConnectorRuleKind;

struct TargetScene final : ModuleEditScene {
    TargetScene() noexcept : targets(env.allocator) {
    }

    ErrorCode Find(StringView module, StringView connector) noexcept {
        return FindControlRigConnectorTargets(Context(), rig.object, env.N(module),
                                              env.N(connector), targets)
            .Error();
    }

    // 남은 후보가 차례까지 keys와 같은지다.
    bool Remain(std::initializer_list<RigElementKey> keys) noexcept {
        usize count = 0;
        bool isSame = true;
        for (const ControlRigConnectorTargets::Candidate& candidate : targets.candidates) {
            if (candidate.isDiscarded) {
                continue;
            }

            isSame = isSame && count < keys.size() && keys.begin()[count] == candidate.key;
            ++count;
        }

        return isSame && count == keys.size();
    }

    // end의 규칙을 새로 쓰게 비운다.
    void ClearEndRules() noexcept {
        ControlRigConnector end = Move(RigOf(leg).connectors[1]);
        end.rules.Clear();
        (void)RigOf(leg).connectors.TryRemoveAt(1);
        CHECK(RigOf(leg).connectors.TryPushBack(Move(end)));
    }

    ControlRigConnectorTargets targets;
};

TEST(ControlRigConnectorTargets_LeavesOutWhatCannotBeFollowed) {
    TargetScene scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.Add(scene.leg, "a", scene.Bone("calf_l")) == ErrorCode::None);
    REQUIRE(scene.Add(scene.toe, "b") == ErrorCode::None);
    REQUIRE(scene.Add(scene.leg, "c") == ErrorCode::None);

    // 뒤의 것은 아직 없고, 커브와 자기 것은 빠진다.
    REQUIRE(scene.Find("a", "pole") == ErrorCode::None);
    CHECK(scene.Remain({scene.Bone("root"), scene.Bone("thigh_l"), scene.Bone("calf_l"),
                        scene.Bone("foot_l"), scene.Bone("thigh_r"), scene.Bone("calf_r"),
                        scene.Bone("foot_r"), scene.Socket("hip_l"), scene.Socket("hip_r")}));
    CHECK(scene.targets.defaults.IsEmpty());
    CHECK(scene.targets.Allows(scene.Bone("root")));
    CHECK(!scene.targets.Allows(scene.Socket("a/knee")) &&
          !scene.targets.Allows(scene.Key(Kind::Curve, "smile")));

    // 기본 커넥터면 뒤에 도는 것도 된다. 지금 목록은 바뀌지 않는다.
    REQUIRE(scene.Find("b", "base") == ErrorCode::None);
    CHECK(scene.targets.Allows(scene.Socket("a/ankle")) &&
          scene.targets.Allows(scene.Socket("hip_l")));
    CHECK(!scene.targets.Allows(scene.Bone("root")));
    CHECK(scene.ModulesAre({"a", "b", "c"}));
    REQUIRE(scene.Find("a", "base") == ErrorCode::None);
    CHECK(!scene.targets.Allows(scene.Socket("a/ankle")));
    // c의 요소는 붙을 곳이 없어도 만들어지지 않는다: 꼭 이어야 하는 커넥터를 잇지 않았다.
    CHECK(!scene.targets.Allows(scene.Socket("c/knee")));
}

TEST(ControlRigConnectorTargets_FollowsTheBase) {
    TargetScene scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.Add(scene.leg, "leg") == ErrorCode::None);
    // 기본 커넥터를 잇지 않았으면 자손도 없다.
    REQUIRE(scene.Find("leg", "end") == ErrorCode::None);
    CHECK(scene.targets.candidates.IsEmpty());
    REQUIRE(scene.Connect("leg", "base", {scene.Bone("thigh_l")}) == ErrorCode::None);
    REQUIRE(scene.Find("leg", "end") == ErrorCode::None);
    CHECK(scene.Remain({scene.Bone("calf_l"), scene.Bone("foot_l")}));

    // 소켓이면 그 부모의 자손이다. 부모 자신은 아니다.
    REQUIRE(scene.Connect("leg", "base", {scene.Socket("hip_l")}) == ErrorCode::None);
    REQUIRE(scene.Find("leg", "end") == ErrorCode::None);
    CHECK(scene.Remain({scene.Bone("thigh_l"), scene.Bone("calf_l"), scene.Bone("foot_l"),
                        scene.Bone("thigh_r"), scene.Bone("calf_r"), scene.Bone("foot_r")}));
    REQUIRE(scene.Connect("leg", "base", {scene.Bone("foot_l")}) == ErrorCode::None);
    REQUIRE(scene.Find("leg", "end") == ErrorCode::None);
    CHECK(scene.targets.candidates.IsEmpty());
}

TEST(ControlRigConnectorTargets_CombinesRules) {
    TargetScene scene;
    REQUIRE(scene.ready);
    scene.ClearEndRules();
    // 소켓이거나, 태그가 있는 본이다.
    scene.AddRule(scene.leg, RuleKind::Any);
    scene.AddRule(scene.leg, RuleKind::Kind, 0).elementKind = Kind::Socket;
    scene.AddRule(scene.leg, RuleKind::All, 0);
    scene.AddRule(scene.leg, RuleKind::Kind, 2).elementKind = Kind::Bone;
    scene.AddRule(scene.leg, RuleKind::Tag, 2).tag = scene.env.N("end");
    for (const uint32 element : {3u, 6u}) {
        CHECK(scene.Rig().elements[element].tags.TryPushBack(scene.env.N("end")));
    }

    REQUIRE(scene.Compile(scene.leg));
    REQUIRE(scene.Add(scene.leg, "leg") == ErrorCode::None);
    REQUIRE(scene.Find("leg", "end") == ErrorCode::None);
    CHECK(scene.Remain({scene.Bone("foot_l"), scene.Bone("foot_r"), scene.Socket("hip_l"),
                        scene.Socket("hip_r")}));

    // 앞의 모듈이 자기 요소에 단 태그도 본다.
    CHECK(scene.RigOf(scene.leg).elements[0].tags.TryPushBack(scene.env.N("mark")));
    scene.ClearEndRules();
    REQUIRE(scene.RigOf(scene.leg).connectors.Size() == 3);
    scene.LastConnector(scene.leg).name = scene.env.N("pole");
    scene.LastConnector(scene.leg).rules.Clear();
    scene.AddRule(scene.leg, RuleKind::Tag).tag = scene.env.N("mark");
    REQUIRE(scene.Compile(scene.leg));
    scene.RigOf(scene.leg).connectors[1].isOptional = true;
    REQUIRE(scene.Remove("leg") == ErrorCode::None);
    REQUIRE(scene.Add(scene.leg, "first", scene.Bone("root")) == ErrorCode::None);
    REQUIRE(scene.Add(scene.leg, "second", scene.Bone("root")) == ErrorCode::None);
    REQUIRE(scene.Find("second", "pole") == ErrorCode::None);
    CHECK(scene.Remain({scene.Socket("first/knee")}));
}

// 모듈 rig의 Connect 이벤트가 후보를 빼고 기본 대상을 고른다.
TEST(ControlRigConnectorTargets_AsksTheGraph) {
    TargetScene scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.UseEngineNode("Rig.DiscardCandidates") &&
            scene.UseEngineNode("Rig.SetDefaultTargets"));
    CompileScene content(scene.env);
    content.From(content.Add(ControlRigConnectNodeKey), "Then");
    const Guid discard = content.Step("Rig.DiscardCandidates");
    const double bone = static_cast<double>(Kind::Bone);
    const double bones[] = {bone, bone};
    const StringView discarded[] = {"root", "thigh_l"};
    content.SetPin(discard, "Items", bones, discarded);
    const StringView message = "too high";
    content.SetPin(discard, "Message", {}, Span<const StringView>(&message, 1));
    const Guid choose = content.Step("Rig.SetDefaultTargets");
    const StringView chosen[] = {"foot_r", "calf_l"};
    content.SetPin(choose, "Items", bones, chosen);
    scene.PutInto(scene.leg, content);
    REQUIRE(scene.Compile(scene.leg));

    // 기본 대상이 있으면 선택 커넥터도 저절로 잇는다. 하나만 잇는 커넥터는 첫 대상이다.
    REQUIRE(scene.Add(scene.leg, "leg", scene.Bone("thigh_r")) == ErrorCode::None);
    CHECK(scene.IsConnected("leg", "pole", {scene.Bone("foot_r")}));
    REQUIRE(scene.Find("leg", "pole") == ErrorCode::None);
    REQUIRE(scene.targets.candidates.Size() == 9 && scene.targets.defaults.Size() == 2);
    CHECK(scene.targets.defaults[0] == scene.Bone("foot_r") &&
          scene.targets.defaults[1] == scene.Bone("calf_l"));
    const ControlRigConnectorTargets::Candidate& root = scene.targets.candidates[0];
    CHECK(root.key == scene.Bone("root") && root.isDiscarded && !root.isDefault);
    CHECK(root.message == scene.env.N("too high"));
    CHECK(scene.targets.candidates[2].isDefault && !scene.targets.Allows(scene.Bone("thigh_l")));
    CHECK(scene.Connect("leg", "pole", {scene.Bone("root")}) == ErrorCode::InvalidArgument);
}

// 여럿을 잇는 커넥터는 그래프가 고른 기본 대상을 모두 잇는다.
TEST(ControlRigConnectorTargets_DefaultsFillAnArray) {
    TargetScene scene;
    scene.AddConnector(scene.leg, "extras").isArray = true;
    REQUIRE(scene.ready && scene.UseEngineNode("Rig.SetDefaultTargets"));
    CompileScene content(scene.env);
    content.From(content.Add(ControlRigConnectNodeKey), "Then");
    const double bone = static_cast<double>(Kind::Bone);
    const double bones[] = {bone, bone};
    const StringView chosen[] = {"foot_r", "calf_r"};
    content.SetPin(content.Step("Rig.SetDefaultTargets"), "Items", bones, chosen);
    scene.PutInto(scene.leg, content);
    REQUIRE(scene.Compile(scene.leg));
    REQUIRE(scene.Add(scene.leg, "leg", scene.Bone("thigh_r")) == ErrorCode::None);
    CHECK(scene.IsConnected("leg", "extras", {scene.Bone("foot_r"), scene.Bone("calf_r")}));
    CHECK(scene.IsConnected("leg", "end", {scene.Bone("foot_r")}));
}

// 만들기 뒤에 잇는 커넥터는 뒤에 도는 모듈의 것에도 잇는다. 자기 것은 아니다.
TEST(ControlRigConnectorTargets_LateConnectorsSeeEveryModule) {
    TargetScene scene;
    REQUIRE(scene.ready);
    scene.AddConnector(scene.leg, "late").isAfterConstruction = true;
    scene.LastConnector(scene.leg).isOptional = true;
    REQUIRE(scene.Compile(scene.leg));
    REQUIRE(scene.Add(scene.leg, "a", scene.Bone("calf_l")) == ErrorCode::None);
    REQUIRE(scene.Add(scene.leg, "b", scene.Bone("calf_r")) == ErrorCode::None);
    REQUIRE(scene.Find("a", "late") == ErrorCode::None);
    CHECK(scene.targets.Allows(scene.Socket("b/knee")) &&
          !scene.targets.Allows(scene.Socket("a/knee")));
    REQUIRE(scene.Find("a", "pole") == ErrorCode::None);
    CHECK(!scene.targets.Allows(scene.Socket("b/knee")));
    REQUIRE(scene.Connect("a", "late", {scene.Socket("b/knee")}) == ErrorCode::None);
    REQUIRE(scene.MoveTo("a", "") == ErrorCode::None && scene.MoveTo("b", "") == ErrorCode::None);
    CHECK(scene.result.changes.IsEmpty());
    CHECK(scene.IsConnected("a", "late", {scene.Socket("b/knee")}));
    CHECK(scene.Compile(scene.rig) && scene.diagnostics.items.IsEmpty());
}

TEST(ControlRigConnectorTargets_ReportsWhatIsMissing) {
    TargetScene scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.Add(scene.leg, "leg", scene.Bone("calf_l")) == ErrorCode::None);
    CHECK(scene.Find("arm", "base") == ErrorCode::NotFound);
    CHECK(scene.Find("leg", "hand") == ErrorCode::NotFound);
    CHECK(FindControlRigConnectorTargets(scene.Context(), scene.rig.object, scene.env.N("leg"),
                                         Name(), scene.targets)
              .Error() == ErrorCode::NotFound);
    CHECK(FindControlRigConnectorTargets(scene.Context(), ObjectHandle{}, scene.env.N("leg"),
                                         scene.env.N("base"), scene.targets)
              .IsOk() == false);
    REQUIRE(scene.Find("leg", "pole") == ErrorCode::None && !scene.targets.candidates.IsEmpty());
    scene.RigOf(scene.leg).program.Clear();
    CHECK(scene.Find("leg", "pole") == ErrorCode::NotReady);
    CHECK(scene.targets.candidates.IsEmpty() && scene.targets.defaults.IsEmpty());
}

// Count는 후보를 거르지 않고, 컴파일할 때 이은 수를 본다.
TEST(ControlRigConnectorTargets_CountsAreChecked) {
    TargetScene scene;
    REQUIRE(scene.ready);
    scene.AddConnector(scene.leg, "extras").isArray = true;
    scene.LastConnector(scene.leg).isOptional = true;
    ControlRigConnectorRule& rule = scene.AddRule(scene.leg, RuleKind::Count);
    rule.minimum = 2;
    rule.maximum = 3;
    REQUIRE(scene.Compile(scene.leg));
    REQUIRE(scene.Add(scene.leg, "leg", scene.Bone("calf_l")) == ErrorCode::None);
    REQUIRE(scene.Find("leg", "extras") == ErrorCode::None && scene.targets.candidates.Size() == 9);
    const RigElementKey keys[] = {scene.Bone("root"), scene.Bone("thigh_l"), scene.Bone("thigh_r"),
                                  scene.Socket("hip_l")};
    // 잇지 않은 선택 커넥터는 알리지 않는다.
    for (const usize count : {0u, 1u, 2u, 3u, 4u}) {
        if (count != 0) {
            REQUIRE(ConnectControlRigModule(scene.Context(), scene.rig.object, scene.env.N("leg"),
                                            scene.env.N("extras"),
                                            Span<const RigElementKey>(keys, count), scene.result));
        }

        REQUIRE(scene.Compile(scene.rig));
        const auto& items = scene.diagnostics.items;
        if (count != 1 && count != 4) {
            CHECK(items.IsEmpty());
            continue;
        }

        REQUIRE(items.Size() == 1);
        CHECK(items[0].code == static_cast<uint32>(Code::InvalidModule) &&
              items[0].severity == nodegraph::GraphDiagnosticSeverity::Warning &&
              items[0].pin == scene.env.N("leg"));
    }
}

} // namespace control_rig_connector_target_tests

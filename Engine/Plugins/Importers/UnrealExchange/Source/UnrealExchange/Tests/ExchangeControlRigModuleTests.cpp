#include "ExchangeControlRigTestSupport.h"

#include <ControlRig/ControlRigHierarchy.h>
#include <stdio.h>

// 교환 모듈 rig와 조립 rig의 요소와 커넥터를 옮기는 시험이다(Docs/Design/UnrealExchange 28.4절,
// 28.12절).
using namespace rocks;
using namespace rocks::exchange_test;
namespace exchange_control_rig_module_tests_file {

namespace {

using Row = ExchangeControlRigRow;

constexpr StringView Elements = R"([
  {"type": "Bone", "name": "skeleton", "imported": true},
  {"type": "Bone", "name": "preview", "imported": false},
  {"type": "Null", "name": "space", "parents": [{"type": "Connector", "name": "Root"}]},
  {"type": "Connector", "name": "Root", "rules": [],
    "settings": {"Type": "Primary", "bOptional": true, "bIsArray": true, "bPostConstruction": true,
      "Description": "Where it goes"}},
  {"type": "Connector", "name": "Aim/At",
    "settings": {"Type": "Secondary", "bOptional": true, "bIsArray": true,
      "bPostConstruction": true, "Description": ""},
    "rules": [
      {"type": "/Script/ControlRig.RigOrConnectionRule", "children": [
        {"type": "/Script/ControlRig.RigTypeConnectionRule",
          "properties": {"ElementType": "Null"}},
        {"type": "/Script/ControlRig.RigAndConnectionRule", "children": [
          {"type": "/Script/ControlRig.RigTagConnectionRule", "properties": {"Tag": "hand"}},
          {"type": "/Script/ControlRig.RigChildOfPrimaryConnectionRule", "properties": {}}]}]},
      {"type": "/Script/ControlRig.RigArraySizeConnectionRule", "properties":
        {"MinNumConnections": 2, "MaxNumConnections": 5, "bMinEnabled": true,
          "bMaxEnabled": true}}]}])";

ControlRigText Module() noexcept {
    return {.elements = Elements, .rigType = "RigModule"};
}

bool IsRule(const ControlRigConnectorRule& rule, ControlRigConnectorRuleKind kind,
            int32 parent) noexcept {
    return rule.kind == kind && rule.parent == parent;
}

} // namespace

TEST(UnrealExchangeControlRig_ConvertsModuleRigs) {
    using Kind = ControlRigConnectorRuleKind;
    ControlRigImportScene scene;
    REQUIRE(scene.ready);
    ControlRigAttempt attempt(scene, Module());
    REQUIRE(attempt.Clean() && attempt.rig.Type() == ExchangeControlRigType::RigModule);
    // UE는 끼울 때 커넥터만 넣는다. 적힌 요소는 미리 보기다.
    REQUIRE(attempt.rig.Elements().Size() == 1 && attempt.rig.Connectors().Size() == 2);
    CHECK(attempt.rig.Elements()[0].name == scene.Text("skeleton"));

    // 기본 커넥터에는 UE가 보지 않는 칸이 있다.
    const ControlRigConnector& root = attempt.rig.Connectors()[0];
    CHECK(root.name == scene.Text("Root") && root.isPrimary && !root.isOptional && !root.isArray &&
          !root.isAfterConstruction && root.rules.IsEmpty() &&
          root.description.SourcePattern() == "Where it goes");
    const ControlRigConnector& aim = attempt.rig.Connectors()[1];
    CHECK(aim.name == scene.Text("Aim_At") && !aim.isPrimary && aim.isOptional && aim.isArray &&
          aim.isAfterConstruction && aim.description.IsEmpty());
    REQUIRE(aim.rules.Size() == 6);
    CHECK(IsRule(aim.rules[0], Kind::Any, ControlRigConnectorRule::NoParent) &&
          IsRule(aim.rules[1], Kind::Kind, 0) &&
          aim.rules[1].elementKind == RigElementKind::Pivot && IsRule(aim.rules[2], Kind::All, 0) &&
          IsRule(aim.rules[3], Kind::Tag, 2) && aim.rules[3].tag == scene.Text("hand") &&
          IsRule(aim.rules[4], Kind::ChildOfPrimary, 2));
    CHECK(IsRule(aim.rules[5], Kind::Count, ControlRigConnectorRule::NoParent) &&
          aim.rules[5].minimum == 2 && aim.rules[5].maximum == 5);

    // 쓴 에셋의 계층에는 잘못이 없다.
    REQUIRE(attempt.rig.Write(scene.Registry(), scene.Access(), scene.rig));
    RigHierarchy hierarchy(scene.allocator);
    Array<ControlRigProblem> problems(scene.allocator);
    CHECK(BuildRigHierarchy(scene.Rig(), hierarchy, &problems) && problems.IsEmpty());
}

TEST(UnrealExchangeControlRig_WarnsAboutConnectors) {
    ControlRigImportScene scene;
    REQUIRE(scene.ready);
    constexpr StringView Rules = "data.elements.4.rules";
    const struct {
        JsonEdit edit;
        // 둘째 커넥터에 남는 규칙의 수다.
        usize count;
    } cases[] = {
        {{Rules, R"([{"type": "/Script/Game.MyRule", "properties": {}}])"}, 0},
        {{Rules, R"([{"type": "/Script/ControlRig.RigTypeConnectionRule",
                      "properties": {"ElementType": "Physics"}}])"},
         0},
        {{Rules, R"([{"type": "/Script/ControlRig.RigTypeConnectionRule",
                      "properties": {"ElementType": "Connector"}}])"},
         0},
        {{Rules, R"([{"type": "/Script/ControlRig.RigTagConnectionRule",
                      "properties": {"Tag": "None"}}])"},
         0},
        // 읽지 못한 규칙에는 경로만 있다.
        {{Rules, R"([{"type": "/Script/ControlRig.RigTypeConnectionRule"}])"}, 0},
        {{Rules, R"([{"type": "/Script/ControlRig.RigArraySizeConnectionRule", "properties":
                      {"MinNumConnections": 5, "MaxNumConnections": 2, "bMinEnabled": true,
                       "bMaxEnabled": true}}])"},
         0},
        // 이은 수의 규칙은 다른 규칙과 묶지 못한다. 안이 빈 묶음도 남지 않는다.
        {{Rules, R"([{"type": "/Script/ControlRig.RigAndConnectionRule", "children": [
                      {"type": "/Script/ControlRig.RigArraySizeConnectionRule", "properties":
                        {"MinNumConnections": 1, "bMinEnabled": true}}]}])"},
         0},
        {{Rules, R"([{"type": "/Script/ControlRig.RigOrConnectionRule", "children": [
                      {"type": "/Script/Game.MyRule"},
                      {"type": "/Script/ControlRig.RigChildOfPrimaryConnectionRule",
                       "properties": {}}]}])"},
         2},
        {{Rules, R"([{"type": "/Script/ControlRig.RigTagConnectionRule"}])"}, 0},
        {{Rules, R"([{"type": "/Script/ControlRig.RigArraySizeConnectionRule"}])"}, 0},
        {{Rules, R"([{"type": "/Script/ControlRig.RigChildOfPrimaryConnectionRule"}])"}, 0},
        {{Rules, R"([{"type": "/Script/ControlRig.RigAndConnectionRule"}])"}, 0},
        {{Rules, R"([{"type": "/Script/ControlRig.RigOrConnectionRule"}])"}, 0},
        // 하나도 잇지 못하게 하는 규칙이다. Rocks의 최대 0은 제한이 없다는 뜻이다.
        {{Rules, R"([{"type": "/Script/ControlRig.RigArraySizeConnectionRule", "properties":
                      {"MaxNumConnections": 0, "bMaxEnabled": true}}])"},
         0},
    };
    for (const auto& item : cases) {
        ControlRigAttempt attempt(scene, Module(), Span<const JsonEdit>(&item.edit, 1));
        const bool isWarned = attempt.Warned("Aim/At", Row::Connectors) &&
                              attempt.rig.Connectors().Size() == 2 &&
                              attempt.rig.Connectors()[1].rules.Size() == item.count;
        CHECK(isWarned);
        if (!isWarned) {
            printf("    %.*s\n", static_cast<int>(item.edit.json.ByteCount()),
                   item.edit.json.Data());
        }
    }

    // 끄지 않은 끝만 쓴다.
    const JsonEdit open{Rules, R"([{"type": "/Script/ControlRig.RigArraySizeConnectionRule",
      "properties": {"MinNumConnections": 5, "MaxNumConnections": 2, "bMinEnabled": true,
                     "bMaxEnabled": false}}])"};
    ControlRigAttempt attempt(scene, Module(), Span<const JsonEdit>(&open, 1));
    REQUIRE(attempt.Clean() && attempt.rig.Connectors()[1].rules.Size() == 1);
    CHECK(attempt.rig.Connectors()[1].rules[0].minimum == 5 &&
          attempt.rig.Connectors()[1].rules[0].maximum == 0);

    const JsonEdit second{"data.elements.4.settings.Type", R"("Primary")"};
    ControlRigAttempt twice(scene, Module(), Span<const JsonEdit>(&second, 1));
    CHECK(twice.Warned("Aim/At", Row::Connectors) && !twice.rig.Connectors()[1].isPrimary);
    const JsonEdit none{"data.elements.3.settings.Type", R"("Secondary")"};
    ControlRigAttempt rootless(scene, Module(), Span<const JsonEdit>(&none, 1));
    CHECK(rootless.Warned("RigModule", Row::Connectors) && rootless.rig.Connectors().IsEmpty());
}

TEST(UnrealExchangeControlRig_RejectsConnectors) {
    ControlRigImportScene scene;
    REQUIRE(scene.ready);
    const JsonEdit broken[] = {
        {"data.elements.3.settings", ""},
        {"data.elements.3.settings.Type", R"("Third")"},
        {"data.elements.3.settings.Description", "1"},
        {"data.elements.4.rules", "{}"},
        {"data.elements.4.rules.0.type", ""},
        {"data.elements.4.rules.0.children", "{}"},
    };
    for (const JsonEdit& edit : broken) {
        ControlRigAttempt attempt(scene, Module(), Span<const JsonEdit>(&edit, 1));
        CHECK(attempt.Rejected(Row::Connectors));
        if (!attempt.Rejected(Row::Connectors)) {
            printf("    %.*s\n", static_cast<int>(edit.path.ByteCount()), edit.path.Data());
        }
    }
}

// 조립 rig에 적힌 모듈의 요소는 모듈이 다시 만든다. 그것을 가리키는 이름은 그대로다.
TEST(UnrealExchangeControlRig_ConvertsModularRigs) {
    ControlRigImportScene scene;
    REQUIRE(scene.ready);
    ControlRigAttempt attempt(scene, {.elements = R"([
      {"type": "Bone", "name": "root", "imported": true, "metadata": [
        {"name": "to", "type": "RigElementKey", "value": {"Type": "Control", "Name": "Arm/hand"}}]},
      {"type": "Control", "name": "Arm/hand", "parents": [{"type": "Bone", "name": "root"}],
        "settings": {"ControlType": "Float"}},
      {"type": "Null", "name": "mine", "local": {}}])",
                                      .rigType = "ModularRig"});
    REQUIRE(attempt.Clean() && attempt.rig.Type() == ExchangeControlRigType::ModularRig);
    REQUIRE(attempt.rig.Elements().Size() == 2 && attempt.rig.Controls().IsEmpty());
    CHECK(attempt.rig.Elements()[0].metadata[0].value.names[0] == scene.Text("Arm/hand") &&
          attempt.rig.Elements()[1].name == scene.Text("mine"));

    // 모듈의 커넥터도 모듈이 만든다. 모듈의 요소를 따르던 것은 그 자리를 지킨 채 그 위를 따르고,
    // 모듈이 움직여도 따라가지 않으므로 알린다. 컨트롤의 자리는 오프셋과 처음 값의 곱이다.
    ControlRigAttempt under(scene, {.elements = R"([
      {"type": "Bone", "name": "root", "imported": true},
      {"type": "Connector", "name": "Arm/Root", "settings": {"Type": "Primary"}, "rules": []},
      {"type": "Control", "name": "Arm/hand", "parents": [{"type": "Bone", "name": "root"}],
        "offset": {"Translation": {"X": 1, "Y": 0, "Z": 0}},
        "transform": {"Translation": {"X": 0, "Y": 2, "Z": 0}},
        "settings": {"ControlType": "Position"}},
      {"type": "Null", "name": "mine", "parents": [{"type": "Control", "name": "Arm/hand"}],
        "local": {"Translation": {"X": 0, "Y": 0, "Z": 3}}}])",
                                    .rigType = "ModularRig"});
    REQUIRE(under.Warned("mine", Row::Elements) && under.rig.Elements().Size() == 2);
    const ControlRigElement& mine = under.rig.Elements()[1];
    CHECK(mine.parents.Size() == 1 && mine.parents[0].name == scene.Text("root") &&
          mine.transform.translation == Vec3d(1.0, 2.0, 3.0));
}

} // namespace exchange_control_rig_module_tests_file

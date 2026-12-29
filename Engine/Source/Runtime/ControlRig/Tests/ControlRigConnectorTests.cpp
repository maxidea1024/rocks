#include "ControlRigTestAsset.h"

#include <Base/Compiler.h>
#include <Base/InitializerList.h>

// 커넥터가 있는 rig를 혼자 돌릴 때의 계층과 커넥터의 검사다(Docs/Design/ControlRig 18.4절).
using namespace rocks;
using namespace rocks::rig_test;

namespace control_rig_connector_tests_file {
using Kind = ControlRigProblem::Kind;

namespace {

constexpr RigElementKind Bone = RigElementKind::Bone;
constexpr RigElementKind Pivot = RigElementKind::Pivot;
constexpr RigElementKind Connector = RigElementKind::Connector;

// 가져온 본 root, hand와 기본 커넥터 base(root에 이음)가 있다.
void FillModule(RigAssetScene& scene) noexcept {
    const uint32 root = scene.AddElement(Bone, "root", At(1.0, 0.0, 0.0));
    const uint32 hand = scene.AddElement(Bone, "hand", At(10.0, 0.0, 0.0));
    scene.AddParent(hand, Bone, "root");
    scene.rig.elements[root].isFromSkeleton = true;
    scene.rig.elements[hand].isFromSkeleton = true;
    CHECK(scene.AddConnector("base", true, "root") == 0);
}

// 그 커넥터의 잘못 하나뿐이다.
bool HasConnectorProblem(RigAssetScene& scene, Kind kind, uint32 connector,
                         uint32 item = ControlRigProblem::None) noexcept {
    return scene.HasOnly({.kind = kind, .item = item, .connector = connector});
}

} // namespace

TEST(ControlRigConnector_ElementsFollowThePreviewTarget) {
    RigAssetScene scene;
    FillModule(scene);
    (void)scene.AddConnector("grip", false, "hand");
    (void)scene.AddConnector("spare");
    (void)scene.AddConnector("lost", false, "tail");
    const uint32 pivot = scene.AddElement(Pivot, "offset", At(0.0, 2.0, 0.0));
    scene.AddParent(pivot, Connector, "grip");
    const uint32 added = scene.AddElement(Bone, "twist", At(0.0, 0.0, 3.0));
    scene.AddParent(added, Pivot, "offset");
    // 이은 것이 없는 커넥터와 메시에 없는 본을 이은 커넥터다.
    const uint32 loose = scene.AddElement(Bone, "loose", At(5.0, 0.0, 0.0));
    scene.AddParent(loose, Connector, "spare");
    const uint32 lost = scene.AddElement(Pivot, "lost", At(6.0, 0.0, 0.0));
    scene.AddParent(lost, Connector, "lost");
    REQUIRE(scene.Build() == ErrorCode::None);
    const RigHierarchy& built = scene.built;
    REQUIRE(built.ElementCount() == scene.rig.elements.Size());
    CHECK(built.ParentCount(pivot) == 1 && built.Parent(pivot, 0) == 1);
    CHECK(NearTransform(built.Transform(pivot, RigSpace::Global), At(11.0, 2.0, 0.0)));
    CHECK(NearTransform(built.Transform(added, RigSpace::Global), At(11.0, 2.0, 3.0)));
    CHECK(built.ParentCount(loose) == 0 && built.ParentCount(lost) == 0);
    CHECK(NearTransform(built.Transform(loose, RigSpace::Global), At(5.0, 0.0, 0.0)));
}

// 두 커넥터가 같은 요소에 이어지면 하나로 합치고 가중은 큰 쪽이다.
TEST(ControlRigConnector_MergesParentsThatMeet) {
    RigAssetScene scene;
    FillModule(scene);
    (void)scene.AddConnector("grip", false, "root");
    const uint32 pivot = scene.AddElement(Pivot, "offset");
    scene.AddParent(pivot, Connector, "base", Vec3d(0.25, 1.0, 0.5));
    scene.AddParent(pivot, Connector, "grip", Vec3d(0.75, 0.5, 0.5));
    REQUIRE(scene.Build() == ErrorCode::None);
    REQUIRE(scene.built.ParentCount(pivot) == 1);
    for (const RigPoseKind pose : {RigPoseKind::Initial, RigPoseKind::Current}) {
        CHECK(scene.built.ParentWeight(pivot, 0, pose) == RigParentWeight(0.75, 1.0, 0.5));
    }

    // 같은 커넥터를 두 번 적은 것은 잘못이다.
    scene.AddParent(pivot, Connector, "base");
    CHECK(scene.HasOnly({.kind = Kind::RepeatedParent, .element = pivot, .item = 2}));
}

TEST(ControlRigConnector_ReportsParentsAModuleCannotFollow) {
    RigAssetScene scene;
    FillModule(scene);
    scene.rig.connectors[scene.AddConnector("many")].isArray = true;
    scene.rig.connectors[scene.AddConnector("late")].isAfterConstruction = true;
    const uint32 pivot = scene.AddElement(Pivot, "offset");
    scene.AddParent(pivot, Connector, "many");
    CHECK(scene.HasOnly({.kind = Kind::InvalidParent, .element = pivot, .item = 0}));
    scene.rig.elements[pivot].parents[0].name = scene.Text("late");
    CHECK(scene.HasOnly({.kind = Kind::InvalidParent, .element = pivot, .item = 0}));
    scene.rig.elements[pivot].parents[0].name = scene.Text("nowhere");
    CHECK(scene.HasOnly({.kind = Kind::UnknownParent, .element = pivot, .item = 0}));

    // 모듈은 여러 번 쓰므로 가져온 본에 바로 붙지 못한다.
    scene.rig.elements[pivot].parents[0].name = scene.Text("hand");
    scene.rig.elements[pivot].parents[0].kind = Bone;
    CHECK(scene.HasOnly({.kind = Kind::SkeletonParent, .element = pivot, .item = 0}));
    // 커넥터가 없는 보통 rig에서는 된다.
    scene.rig.connectors.Clear();
    CHECK(scene.Build() == ErrorCode::None);
}

TEST(ControlRigConnector_ReportsEachMistake) {
    RigAssetScene scene;
    FillModule(scene);
    REQUIRE(scene.Build() == ErrorCode::None);
    ControlRigConnector& base = scene.rig.connectors[0];
    base.isPrimary = false;
    CHECK(HasConnectorProblem(scene, Kind::MissingPrimary, 0));
    base.isPrimary = true;
    bool* const flags[] = {&base.isOptional, &base.isArray, &base.isAfterConstruction};
    for (bool* const flag : flags) {
        *flag = true;
        CHECK(HasConnectorProblem(scene, Kind::InvalidPrimary, 0));
        *flag = false;
    }

    const uint32 other = scene.AddConnector("grip", true);
    CHECK(HasConnectorProblem(scene, Kind::RepeatedPrimary, other));
    scene.rig.connectors[other].isPrimary = false;
    scene.rig.connectors[other].name = scene.Text("base");
    CHECK(HasConnectorProblem(scene, Kind::RepeatedName, other));
    scene.rig.connectors[other].name = Name();
    CHECK(HasConnectorProblem(scene, Kind::EmptyName, other));
    scene.rig.connectors[other].name = scene.Text("grip");
    CHECK(scene.Build() == ErrorCode::None);
}

TEST(ControlRigConnector_ReportsPreviewTargets) {
    RigAssetScene scene;
    FillModule(scene);
    const uint32 grip = scene.AddConnector("grip", false, "hand");
    Array<ControlRigTarget>& targets = scene.rig.connectors[grip].previewTargets;
    CHECK(targets.TryPushBack(targets[0]));
    CHECK(HasConnectorProblem(scene, Kind::InvalidTarget, grip, 1));
    scene.rig.connectors[grip].isArray = true;
    CHECK(scene.Build() == ErrorCode::None);
    targets[1].kind = Connector;
    CHECK(HasConnectorProblem(scene, Kind::InvalidTarget, grip, 1));
    targets[1].kind = Bone;
    targets[1].name = Name();
    CHECK(HasConnectorProblem(scene, Kind::InvalidTarget, grip, 1));
}

#if ROCKS_WITH_EDITOR_DATA
TEST(ControlRigConnector_ReportsRules) {
    using RuleKind = ControlRigConnectorRuleKind;
    RigAssetScene scene;
    FillModule(scene);
    Array<ControlRigConnectorRule>& rules = scene.rig.connectors[0].rules;
    const auto add = [&](RuleKind kind, int32 parent) noexcept -> ControlRigConnectorRule& {
        ControlRigConnectorRule rule;
        rule.kind = kind;
        rule.parent = parent;
        CHECK(rules.TryPushBack(rule));
        return rules[rules.Size() - 1];
    };
    constexpr int32 NoParent = ControlRigConnectorRule::NoParent;
    (void)add(RuleKind::Any, NoParent);
    (void)add(RuleKind::Kind, 0);
    add(RuleKind::Tag, 0).tag = scene.Text("hand");
    (void)add(RuleKind::ChildOfPrimary, NoParent);
    add(RuleKind::Count, NoParent).minimum = 2;
    CHECK(scene.Build() == ErrorCode::None);

    const auto fails = [&](uint32 item, auto&& change) noexcept {
        const ControlRigConnectorRule kept = rules[item];
        change(rules[item]);
        const bool isReported = HasConnectorProblem(scene, Kind::InvalidRule, 0, item);
        rules[item] = kept;
        return isReported;
    };
    using Rule = ControlRigConnectorRule;
    CHECK(fails(1, [](Rule& rule) noexcept { rule.kind = static_cast<RuleKind>(9); }));
    CHECK(fails(1, [](Rule& rule) noexcept { rule.elementKind = Connector; }));
    CHECK(fails(2, [](Rule& rule) noexcept { rule.tag = Name(); }));
    // 부모는 앞에 있는 All이나 Any다.
    CHECK(fails(2, [](Rule& rule) noexcept { rule.parent = 1; }));
    CHECK(fails(3, [](Rule& rule) noexcept { rule.parent = 3; }));
    CHECK(fails(3, [](Rule& rule) noexcept { rule.parent = 100; }));
    CHECK(fails(3, [](Rule& rule) noexcept { rule.parent = -2; }));
    // 이은 수는 후보마다 묻는 규칙이 아니다.
    CHECK(fails(4, [](Rule& rule) noexcept { rule.parent = 0; }));
    CHECK(fails(4, [](Rule& rule) noexcept { rule.maximum = 1; }));
    CHECK(scene.Build() == ErrorCode::None);
}
#endif

} // namespace control_rig_connector_tests_file

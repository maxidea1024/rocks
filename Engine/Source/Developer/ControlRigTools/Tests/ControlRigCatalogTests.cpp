#include "ControlRigToolsTestEnv.h"

#include <Base/InitializerList.h>
#include <ControlRig/RigComponentPath.h>
#include <ControlRigTools/ControlRigPinPath.h>
#include <TestSupport/NFailAllocator.h>

// 문서의 노드 종류와 핀의 시험이다(Docs/Design/ControlRig 8.4절, 8.5절).
namespace control_rig_catalog_tests {

using namespace rocks;
using namespace rocks::rig_tools_test;

// 노드의 문서 핀이 정확히 expected인지다. 출력에는 앞에 '>'를 붙인다.
bool PinsAre(ToolsEnv& env, GraphScene& scene, Guid node,
             std::initializer_list<StringView> expected) noexcept {
    const nodegraph::GraphReadView view(scene.document, env.documentNodes.Registry());
    nodegraph::PinList pins(env.allocator);
    if (!view.CollectPins(scene.Main(), scene.Node(node), pins) || pins.Size() != expected.size()) {
        return false;
    }

    usize index = 0;
    for (const StringView text : expected) {
        const nodegraph::PinDescriptor& pin = pins.View()[index++];
        const bool isOutput = text.StartsWith(">");
        const StringView key(text.Data() + (isOutput ? 1 : 0),
                             text.ByteCount() - (isOutput ? 1 : 0));
        if (pin.key != env.N(key) ||
            (pin.direction == nodegraph::PinDirection::Output) != isOutput) {
            return false;
        }
    }

    return true;
}

nodegraph::PinDescriptor PinOf(ToolsEnv& env, GraphScene& scene, Guid node,
                               StringView key) noexcept {
    const nodegraph::GraphReadView view(scene.document, env.documentNodes.Registry());
    nodegraph::PinList pins(env.allocator);
    CHECK(view.CollectPins(scene.Main(), scene.Node(node), pins));
    const nodegraph::PinDescriptor* const found = pins.Find(env.N(key));
    CHECK(found != nullptr);
    return found != nullptr ? *found : nodegraph::PinDescriptor{};
}

// 화면에 보이는 이름은 핀 목록이 갖고 있어 목록이 있는 동안 견준다.
bool ShownIs(ToolsEnv& env, GraphScene& scene, Guid node, StringView key,
             StringView expected) noexcept {
    const nodegraph::GraphReadView view(scene.document, env.documentNodes.Registry());
    nodegraph::PinList pins(env.allocator);
    CHECK(view.CollectPins(scene.Main(), scene.Node(node), pins));
    const nodegraph::PinDescriptor* const found = pins.Find(env.N(key));
    return found != nullptr && found->displayName == expected;
}

TEST(ControlRigCatalog_ListsFlowAndRuntimeNodes) {
    ToolsEnv env;
    REQUIRE(env.ready);
    const ControlRigCatalog& catalog = env.Catalog();
    CHECK(catalog.IsCurrent());
    for (const ControlRigFlowNodeType& flow : ControlRigFlowNodes()) {
        const ControlRigCatalogNode* const found = catalog.Find(catalog.FindName(flow.key));
        REQUIRE(found != nullptr);
        CHECK(found->flow == &flow && &FindControlRigFlowNode(flow.kind) == &flow);
        CHECK(!flow.displayName.IsEmpty() && !flow.category.IsEmpty() && !flow.tooltip.IsEmpty());
    }

    const ControlRigCatalogNode* const add = catalog.Find(env.N("Test.Add"));
    REQUIRE(add != nullptr);
    CHECK(add->flow == nullptr && add->Key() == StringView("Test.Add") && add->Version() == 1);
    CHECK(catalog.Find(env.N("Test.Missing")) == nullptr);
    CHECK(catalog.FindName("Test.Missing").IsNone());
}

TEST(ControlRigCatalog_DescribesFlowPins) {
    ToolsEnv env;
    REQUIRE(env.ready);
    GraphScene scene(env);
    const auto are = [&](StringView type, std::initializer_list<StringView> expected) noexcept {
        return PinsAre(env, scene, scene.Add(type), expected);
    };
    CHECK(are(ControlRigConstructionNodeKey, {">Then"}));
    CHECK(are(ControlRigForwardNodeKey, {">Then"}));
    CHECK(are(ControlRigBackwardNodeKey, {">Then"}));
    CHECK(are(ControlRigInteractionNodeKey, {">Then"}));
    CHECK(are(ControlRigPostConstructionNodeKey, {">Then"}));
    CHECK(are(ControlRigPreForwardNodeKey, {">Then"}));
    CHECK(are(ControlRigPostForwardNodeKey, {">Then"}));
    CHECK(are(ControlRigConnectNodeKey, {">Then"}));
    CHECK(are(ControlRigNamedEventNodeKey, {">Then"}));
    CHECK(are(ControlRigCallEventNodeKey, {"Execute", ">Then"}));
    CHECK(are(ControlRigSequenceNodeKey, {"Execute", ">Then0", ">Then1"}));
    CHECK(are(ControlRigBranchNodeKey, {"Execute", "Condition", ">True", ">False", ">Completed"}));
    CHECK(are(ControlRigSwitchNodeKey,
              {"Execute", "Value", ">Case0", ">Case1", ">Default", ">Completed"}));
    CHECK(are(ControlRigForLoopNodeKey,
              {"Execute", "Count", ">Body", ">Index", ">Ratio", ">Completed"}));
    CHECK(are(ControlRigForEachNodeKey,
              {"Execute", "Array", ">Body", ">Element", ">Index", ">Ratio", ">Completed"}));
    CHECK(are(ControlRigBreakNodeKey, {"Execute"}));
    CHECK(are(ControlRigContinueNodeKey, {"Execute"}));
    CHECK(are(ControlRigIfNodeKey, {"Condition", "True", "False", ">Result"}));
    CHECK(are(ControlRigSelectNodeKey, {"Index", ">Result", "Value0", "Value1"}));
    CHECK(are(ControlRigGetVariableNodeKey, {">Value"}));
    CHECK(are(ControlRigSetVariableNodeKey, {"Execute", ">Then", "Value"}));
}

TEST(ControlRigCatalog_PinsFollowTheProperties) {
    ToolsEnv env;
    REQUIRE(env.ready);
    GraphScene scene(env);
    CHECK(PinsAre(env, scene, scene.Add(ControlRigSequenceNodeKey, env.PinCount(3)),
                  {"Execute", ">Then0", ">Then1", ">Then2"}));
    CHECK(PinsAre(env, scene, scene.Add(ControlRigSelectNodeKey, env.PinCount(1)),
                  {"Index", ">Result", "Value0"}));
    const Guid order = scene.Add(ControlRigSwitchNodeKey, env.SwitchEnum(OrderEnumName));
    CHECK(PinsAre(env, scene, order,
                  {"Execute", "Value", ">CaseXYZ", ">CaseXZY", ">CaseYXZ", ">CaseYZX", ">CaseZXY",
                   ">CaseZYX", ">Default", ">Completed"}));
    const ControlRigPinTypeTable& types = env.Catalog().PinTypes();
    CHECK(PinOf(env, scene, order, "Value").type == types.FindEnum(OrderEnumName, false));
    CHECK(ShownIs(env, scene, order, "CaseXZY", "XZY"));

    // 모르는 열거형이어도 핀은 남는다.
    const Guid unknown = scene.Add(ControlRigSwitchNodeKey, env.SwitchEnum("rocks::Missing"));
    CHECK(PinsAre(env, scene, unknown, {"Execute", "Value", ">Default", ">Completed"}));
    CHECK(IsRigUnknownEnumPinType(PinOf(env, scene, unknown, "Value").type));

    const Guid position =
        scene.Add(ControlRigGetVariableNodeKey, env.Variable("position", RigValueType::Vec3));
    CHECK(PinsAre(env, scene, position, {">Value", ">Value.X", ">Value.Y", ">Value.Z"}));
    const Guid modes = scene.Add(ControlRigSetVariableNodeKey,
                                 env.Variable("modes", RigValueType::Enum, true, OrderEnumName));
    CHECK(PinOf(env, scene, modes, "Value").type == types.FindEnum(OrderEnumName, true));

    // 상한 밖의 수는 핀을 알 수 없다.
    const nodegraph::GraphReadView view(scene.document, env.documentNodes.Registry());
    nodegraph::PinList pins(env.allocator);
    for (const int64 count : {int64(0), int64(-1), int64(65)}) {
        const Guid node = scene.Add(ControlRigSequenceNodeKey, env.PinCount(count));
        CHECK(view.CollectPins(scene.Main(), scene.Node(node), pins).Error() ==
              ErrorCode::InvalidArgument);
    }

    const Guid most = scene.Add(ControlRigSequenceNodeKey, env.PinCount(64));
    CHECK(view.CollectPins(scene.Main(), scene.Node(most), pins) && pins.Size() == 65);
}

TEST(ControlRigCatalog_ComponentPinsFollowTheirPin) {
    ToolsEnv env;
    REQUIRE(env.ready);
    GraphScene scene(env);
    const Guid variable =
        scene.Add(ControlRigGetVariableNodeKey, env.Variable("place", RigValueType::Transform));
    CHECK(PinsAre(env, scene, variable,
                  {">Value", ">Value.Translation", ">Value.Translation.X", ">Value.Translation.Y",
                   ">Value.Translation.Z", ">Value.Rotation", ">Value.Scale", ">Value.Scale.X",
                   ">Value.Scale.Y", ">Value.Scale.Z"}));
    const Guid target = scene.Add("Test.Target");
    const auto type = [&](StringView key) noexcept { return PinOf(env, scene, target, key).type; };
    CHECK(type("Transform.Rotation") == RigPinTypeOf(RigValueType::Quaternion, false));
    CHECK(type("Transform.Scale") == RigPinTypeOf(RigValueType::Vec3, false));
    CHECK(type("Color.A") == RigPinTypeOf(RigValueType::Float, false));
    CHECK(type("Rotator.Yaw") == RigPinTypeOf(RigValueType::Float, false));
    const nodegraph::PinDescriptor component = PinOf(env, scene, target, "Vec3.Y");
    CHECK(component.valuePolicy == nodegraph::PinValuePolicy::Hidden && component.advanced);
    CHECK(ShownIs(env, scene, target, "Vec3.Y", "Y"));
    CHECK(PinOf(env, scene, target, "Vec3").valuePolicy == nodegraph::PinValuePolicy::Editable);
}

// InOut 핀은 입력과 출력이 되고 출력의 이름에는 .Out이 붙는다.
TEST(ControlRigCatalog_InOutPinsHaveTwoSides) {
    ToolsEnv env;
    REQUIRE(env.ready);
    GraphScene scene(env);
    CHECK(PinsAre(env, scene, scene.Add("Test.Append"),
                  {"Execute", "Values", ">Values.Out", "Value", ">Then"}));
    const ControlRigPinTypeTable& types = env.Catalog().PinTypes();
    ControlRigNodePinList pins(env.allocator, types);
    CHECK(pins.Add(RigInOutPin("Place", RigValueType::Transform)));
    CHECK(pins.Add(RigInputPin("Outside", RigValueType::Vec2)));
    ControlRigPinPath path;
    const auto finds = [&](StringView key, uint32 pin, bool isOutput,
                           RigValueComponent component) noexcept {
        return FindControlRigPin(pins.View(), key, path) && path.pin == pin &&
               path.isOutput == isOutput && path.component == component;
    };
    CHECK(finds("Place", 0, false, RigValueComponent::Whole));
    CHECK(finds("place.out", 0, true, RigValueComponent::Whole));
    CHECK(finds("Place.Out.Scale.X", 0, true, RigValueComponent::ScaleX));
    CHECK(finds("Place.Translation", 0, false, RigValueComponent::Translation));
    CHECK(finds("Outside.Y", 1, false, RigValueComponent::Y));
    for (const StringView wrong :
         {StringView("Plac"), StringView("Places"), StringView("Place."), StringView("Place.Outer"),
          StringView("Place.W"), StringView("Outside.Out"), StringView("Outside.Z"), StringView(""),
          StringView("Place.Out.")}) {
        CHECK(!FindControlRigPin(pins.View(), wrong, path));
    }

    // 만든 이름은 모두 다시 찾을 수 있고 같은 핀을 가리킨다.
    nodegraph::PinList document(env.allocator);
    for (const ControlRigNodePin& pin : pins.View()) {
        CHECK(AddControlRigDocumentPins(pin, env.names, true, document));
    }

    CHECK(document.Size() == 20 + 3);
    for (const nodegraph::PinDescriptor& pin : document.View()) {
        auto key = env.names.Acquire(pin.key);
        REQUIRE(key && FindControlRigPin(pins.View(), key.Value().View(), path));
        CHECK(path.isOutput == (pin.direction == nodegraph::PinDirection::Output));
        RigComponentLayout layout;
        REQUIRE(FindRigValueComponent(pins.View()[path.pin].pin.type, path.component, layout));
        CHECK(pin.type == RigPinTypeOf(layout.type, false));
    }
}

TEST(ControlRigCatalog_FollowsTheRuntimeRegistry) {
    ToolsEnv env;
    REQUIRE(env.ready);
    const ControlRigCatalog& catalog = env.Catalog();
    const nodegraph::PinTypeId order = catalog.PinTypes().FindEnum(OrderEnumName, false);
    REQUIRE(IsRigEnumPinType(order));
    const uint32 typeCount = catalog.PinTypes().Table().Count();
    REQUIRE(env.nodes.Unregister(env.nodes.Find("Test.Target")->id));
    CHECK(!catalog.IsCurrent());
    REQUIRE(env.documentNodes.Update());
    CHECK(catalog.IsCurrent() && catalog.Find(env.N("Test.Target")) == nullptr);
    CHECK(catalog.Find(env.N("Test.Add")) != nullptr);
    CHECK(catalog.Find(env.N(ControlRigBranchNodeKey)) != nullptr);

    // 새 열거형은 뒤에 붙고 앞의 번호는 그대로다.
    constexpr RigNodePin KindPins[] = {
        RigEnumPin("Type", RigValueType::Int),
        RigOutputPin("Result", RigValueType::Float),
    };
    REQUIRE(env.nodes.Register(rig_test::PureNode("Test.Kind", KindPins, &EvaluateNothing),
                               ModuleLease()));
    REQUIRE(env.documentNodes.Update());
    CHECK(catalog.PinTypes().FindEnum(OrderEnumName, false) == order);
    CHECK(catalog.PinTypes().Table().Count() == typeCount + 2);
    const nodegraph::PinTypeId added = catalog.PinTypes().FindEnum("rocks::RigValueType", false);
    CHECK(added == typeCount &&
          catalog.PinTypes().Enum(added)->entries.Size() == RigValueTypeCount);
    String stored(env.allocator);
    REQUIRE(catalog.Schema().PinTypeStoredName(added + 1, stored));
    CHECK(stored.View() == StringView("Enum:rocks::RigValueType[]"));
    CHECK(catalog.Schema().FindPinTypeByStoredName(stored.View()) == added + 1);
}

TEST(ControlRigCatalog_FailsCleanlyWithoutMemory) {
    SystemAllocator allocator;
    NamePool names(allocator);
    REQUIRE(names.Initialize());
    RigNodeRegistry nodes(allocator);
    rig_test::RegisterTestNodes(nodes);
    test::NFailAllocator failing(allocator);
    for (uint64 attempt = 1;; ++attempt) {
        ControlRigDocumentNodeRegistry documentNodes(failing, names, nodes);
        failing.FailOnAttempt(attempt);
        const auto updated = documentNodes.Update();
        const uint64 attempts = failing.Attempts();
        failing.DisableFailure();
        if (updated && attempts < attempt) {
            // 등록에 드는 할당을 하나씩 모두 실패시켰다.
            CHECK(attempts > 100);
            break;
        }

        // 배열은 넉넉히 늘리지 못하면 필요한 만큼만 다시 잡으므로 성공할 수 있다.
        if (updated) {
            continue;
        }

        CHECK(updated.Error() == ErrorCode::OutOfMemory);
        CHECK(documentNodes.Update().IsOk() || !documentNodes.Catalog().IsRegistered());
    }
}

} // namespace control_rig_catalog_tests

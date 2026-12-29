#include "ControlRigEditScene.h"

#include <Base/InitializerList.h>
#include <ControlRig/RigAttributeType.h>
#include <ControlRig/RigMetadataType.h>
#include <ControlRig/RigNodeRegistry.h>
#include <ControlRig/RigValueType.h>
#include <ControlRigTools/ControlRigPinType.h>
#include <NodeGraph/GraphCommand.h>
#include <NodeGraph/GraphIdMapping.h>
#include <NodeGraph/GraphIdSource.h>
#include <NodeGraph/GraphMutator.h>
#include <NodeGraph/GraphNodeTitle.h>
#include <NodeGraph/GraphPinValue.h>
#include <NodeGraph/NodePropertyReader.h>
#include <Platform/PlatformMath.h>

// 화면에서 노드를 만들고 붙이고 핀 값을 고치는 규칙의 시험이다(Docs/Design/ControlRig 8.4절).
namespace control_rig_edit_tests {

using namespace rocks;
using namespace rocks::rig_tools_test;
using nodegraph::GraphPinValue;
using nodegraph::GraphPinValueInfo;
using nodegraph::GraphPinValueKind;
using nodegraph::GraphPinValueReject;

const nodegraph::NodeTypeDescriptor& Descriptor(ToolsEnv& env, StringView type) noexcept {
    const nodegraph::RegisteredNodeType* registered =
        env.documentNodes.Registry().FindNodeType(env.N(ControlRigDomainName), env.N(type));
    if (registered == nullptr) {
        platform::Fatal("Control rig test node type is not registered");
    }

    return registered->descriptor;
}

// 메뉴로 만드는 새 노드의 속성이다. placed가 거짓이면 문서에 넣지 않는 시험 노드다.
Array<uint8> NewProperties(GraphScene& scene, StringView type, bool placed) noexcept {
    ToolsEnv& env = scene.env;
    Array<uint8> bytes(env.allocator);
    nodegraph::SeededGraphIdSource ids(TestIdSeed, TestAssetId);
    const nodegraph::GraphReadView view(scene.document, env.documentNodes.Registry());
    CHECK(env.Catalog().Schema().WriteNewNodeProperties(
        view, Descriptor(env, type), placed ? &ids : nullptr, env.allocator, bytes));
    return bytes;
}

bool TitleIs(GraphScene& scene, Guid node, StringView expected) noexcept {
    ToolsEnv& env = scene.env;
    nodegraph::GraphNodeTitle title(env.allocator);
    const nodegraph::GraphReadView view(scene.document, env.documentNodes.Registry());
    return env.Catalog()
               .Schema()
               .DescribeNodeTitle(view, scene.Node(node), env.allocator, title)
               .IsOk() &&
           title.name.View() == expected;
}

TEST(ControlRigEdit_NewDocumentHasAForwardSolve) {
    ToolsEnv env;
    REQUIRE(env.ready);
    GraphScene scene(env);
    EditScene edit(scene);
    REQUIRE(edit.ready);
    const ControlRigGraphSchema& schema = env.Catalog().Schema();
    nodegraph::GraphCommandList collapsed(env.allocator);
    REQUIRE(schema.CreateDefaultNodes(nodegraph::GraphRole::Collapsed, 0, MainGraphId, edit.ids,
                                      collapsed));
    CHECK(collapsed.Size() == 0);
    nodegraph::GraphCommandList list(env.allocator);
    REQUIRE(schema.CreateDefaultNodes(nodegraph::GraphRole::Main, 0, MainGraphId, edit.ids, list));
    REQUIRE(edit.Execute(list));
    REQUIRE(scene.Main().nodes.Size() == 1);
    CHECK(scene.Main().nodes[0].type == env.N(ControlRigForwardNodeKey));
    CHECK(scene.Main().nodes[0].typeSchemaVersion == 1);
}

TEST(ControlRigEdit_NewEventsAreNamed) {
    ToolsEnv env;
    REQUIRE(env.ready);
    GraphScene scene(env);
    // 부를 이벤트가 없으면 이름도 없다.
    const Guid lost = scene.Add(ControlRigCallEventNodeKey,
                                NewProperties(scene, ControlRigCallEventNodeKey, true));
    CHECK(TitleIs(scene, lost, ""));
    const Guid first = scene.Add(ControlRigNamedEventNodeKey,
                                 NewProperties(scene, ControlRigNamedEventNodeKey, true));
    CHECK(TitleIs(scene, first, "Event"));
    const Guid second = scene.Add(ControlRigNamedEventNodeKey,
                                  NewProperties(scene, ControlRigNamedEventNodeKey, true));
    CHECK(!TitleIs(scene, second, "Event") && !TitleIs(scene, second, ""));
    const Guid tried = scene.Add(ControlRigNamedEventNodeKey,
                                 NewProperties(scene, ControlRigNamedEventNodeKey, false));
    CHECK(TitleIs(scene, tried, ""));
    scene.Add(ControlRigNamedEventNodeKey, env.EventName("Aim"));
    // 이름순으로 첫째를 부른다.
    const Guid call = scene.Add(ControlRigCallEventNodeKey,
                                NewProperties(scene, ControlRigCallEventNodeKey, true));
    CHECK(TitleIs(scene, call, "Call Aim"));
    CHECK(TitleIs(
        scene, scene.Add(ControlRigGetVariableNodeKey, env.Variable("speed", RigValueType::Float)),
        "Get speed"));
    CHECK(TitleIs(
        scene, scene.Add(ControlRigSetVariableNodeKey, env.Variable("speed", RigValueType::Float)),
        "Set speed"));
    CHECK(TitleIs(scene, scene.Add(ControlRigBranchNodeKey), ""));
    CHECK(TitleIs(scene, scene.Add("Test.Add"), ""));
    CHECK(NewProperties(scene, "Test.Add", true).IsEmpty());
    const ControlRigGraphSchema& schema = env.Catalog().Schema();
    CHECK(schema.NodeIdentityFields(Descriptor(env, ControlRigNamedEventNodeKey)).Size() == 1);
    CHECK(schema.NodeIdentityFields(Descriptor(env, ControlRigCallEventNodeKey)).IsEmpty());
}

// from에서 끌어 만든 type 노드다.
Guid AddFitted(GraphScene& scene, StringView type, nodegraph::PinTypeId from,
               bool isFromOutput = true) noexcept {
    ToolsEnv& env = scene.env;
    Array<uint8> bytes = NewProperties(scene, type, true);
    const nodegraph::PinDescriptor pin = isFromOutput
                                             ? nodegraph::OutputPin(env.N("From"), from, "From")
                                             : nodegraph::InputPin(env.N("From"), from, "From");
    CHECK(env.Catalog().Schema().FitNewNodeToPin(Descriptor(env, type), pin, env.allocator, bytes));
    return scene.Add(type, bytes);
}

nodegraph::PinTypeId TypeOfPin(GraphScene& scene, Guid node, StringView key) noexcept {
    ToolsEnv& env = scene.env;
    const nodegraph::GraphReadView view(scene.document, env.documentNodes.Registry());
    nodegraph::PinList pins(env.allocator);
    CHECK(view.CollectPins(scene.Main(), scene.Node(node), pins));
    const nodegraph::PinDescriptor* const found = pins.Find(env.N(key));
    return found != nullptr ? found->type : nodegraph::UnresolvedPinType;
}

TEST(ControlRigEdit_NewNodesFitThePin) {
    ToolsEnv env;
    REQUIRE(env.ready);
    GraphScene scene(env);
    const nodegraph::PinTypeId order = env.Catalog().PinTypes().FindEnum(OrderEnumName, false);
    for (const nodegraph::PinTypeId type :
         {RigPinTypeOf(RigValueType::Name, false), RigPinTypeOf(RigValueType::Transform, true),
          nodegraph::PinTypeId(order), nodegraph::PinTypeId(order + 1)}) {
        for (const StringView key : {ControlRigGetVariableNodeKey, ControlRigSetVariableNodeKey,
                                     ControlRigConstantNodeKey}) {
            CHECK(TypeOfPin(scene, AddFitted(scene, key, type), "Value") == type);
        }
    }

    CHECK(TypeOfPin(scene, AddFitted(scene, ControlRigSwitchNodeKey, order), "Value") == order);
    // 열거형이 아니면 정수의 Switch로 남는다.
    const nodegraph::PinTypeId integer = RigPinTypeOf(RigValueType::Int, false);
    for (const nodegraph::PinTypeId type :
         {integer, nodegraph::PinTypeId(order + 1), nodegraph::PinTypeId(RigExecutionPinType)}) {
        CHECK(TypeOfPin(scene, AddFitted(scene, ControlRigSwitchNodeKey, type), "Value") ==
              integer);
    }

    const nodegraph::PinTypeId usual =
        TypeOfPin(scene, scene.Add(ControlRigGetVariableNodeKey), "Value");
    for (const nodegraph::PinTypeId type :
         {RigExecutionPinType, RigAnyPinType, nodegraph::UnresolvedPinType}) {
        CHECK(TypeOfPin(scene, AddFitted(scene, ControlRigGetVariableNodeKey, type), "Value") ==
              usual);
    }
}

// 값의 타입을 속성으로 고르는 엔진 노드도 핀을 따른다.
TEST(ControlRigEdit_NewEngineNodesFitThePin) {
    ToolsEnv env;
    REQUIRE(env.ready && RegisterBuiltInRigNodes(env.nodes) && env.documentNodes.Update());
    GraphScene scene(env);
    const auto pinOf = [](RigValueType type, bool isArray = false) noexcept {
        return RigPinTypeOf(type, isArray);
    };
    const nodegraph::PinTypeId usual = pinOf(RigValueType::Float);
    for (const RigValueType type :
         {RigValueType::Bool, RigValueType::Int, RigValueType::Vec2, RigValueType::Vec3,
          RigValueType::Rotator, RigValueType::Transform}) {
        const nodegraph::PinTypeId pin = pinOf(type);
        CHECK(TypeOfPin(scene, AddFitted(scene, "Rig.SetControlValue", pin), "Value") == pin);
        CHECK(TypeOfPin(scene, AddFitted(scene, "Rig.GetControlValue", pin, false), "Value") ==
              pin);
        // 읽는 노드로 끌어온 출력은 Initial 같은 다른 핀에 잇는 것이다.
        CHECK(TypeOfPin(scene, AddFitted(scene, "Rig.GetControlValue", pin), "Value") == usual);
        CHECK(TypeOfPin(scene, AddFitted(scene, "Rig.SetControlValue", pin, false), "Value") ==
              usual);
    }

    const nodegraph::PinTypeId turn = pinOf(RigValueType::Quaternion);
    CHECK(TypeOfPin(scene, AddFitted(scene, "Rig.SetControlValue", turn), "Value") ==
          pinOf(RigValueType::Rotator));
    for (const nodegraph::PinTypeId other :
         {pinOf(RigValueType::Name), pinOf(RigValueType::Vec3, true), RigExecutionPinType}) {
        CHECK(TypeOfPin(scene, AddFitted(scene, "Rig.SetControlValue", other), "Value") == usual);
        CHECK(TypeOfPin(scene, AddFitted(scene, "Rig.ToWorldSpace", other), "Value") ==
              pinOf(RigValueType::Vec3));
    }

    for (const bool isFromOutput : {true, false}) {
        for (const RigValueType type :
             {RigValueType::Vec3, RigValueType::Quaternion, RigValueType::Transform}) {
            const Guid node = AddFitted(scene, "Rig.ToRigSpace", pinOf(type), isFromOutput);
            CHECK(TypeOfPin(scene, node, "Value") == pinOf(type) &&
                  TypeOfPin(scene, node, "Result") == pinOf(type));
        }
    }

    for (const RigValueType type : {RigValueType::Vec3, RigValueType::Rotator}) {
        CHECK(TypeOfPin(scene, AddFitted(scene, "Rig.GetControlLimits", pinOf(type), false),
                        "Minimum") == pinOf(type));
    }

    // 각도는 회전으로 받는다.
    for (const StringView key : {"Rig.ToWorldSpace", "Rig.ToRigSpace"}) {
        CHECK(TypeOfPin(scene, AddFitted(scene, key, pinOf(RigValueType::Rotator)), "Value") ==
              pinOf(RigValueType::Quaternion));
    }

    // 속성이 없는 노드는 그대로다.
    CHECK(TypeOfPin(scene, AddFitted(scene, "Rig.GetTransform", turn), "Transform") ==
          pinOf(RigValueType::Transform));
}

// 메타데이터의 노드는 값의 핀에만 맞춘다. 값 하나와 배열은 노드가 따로다.
TEST(ControlRigEdit_NewMetadataNodesFitThePin) {
    ToolsEnv env;
    REQUIRE(env.ready && RegisterBuiltInRigNodes(env.nodes) && env.documentNodes.Update());
    GraphScene scene(env);
    const auto valuePin = [&scene](StringView key, RigValueType type, bool isArray,
                                   bool isFromOutput) noexcept {
        const Guid node = AddFitted(scene, key, RigPinTypeOf(type, isArray), isFromOutput);
        return TypeOfPin(scene, node, key.EndsWith("Array") ? "Values" : "Value");
    };
    for (uint32 number = 0; number < RigMetadataTypeCount; ++number) {
        const RigValueType type = RigPinValueTypeOf(static_cast<RigMetadataType>(number));
        const bool isKey = type == RigValueType::Element || type == RigValueType::Name;
        const nodegraph::PinTypeId one = RigPinTypeOf(type, false);
        const nodegraph::PinTypeId many = RigPinTypeOf(type, true);
        const nodegraph::PinTypeId usual = RigPinTypeOf(RigValueType::Float, false);
        const nodegraph::PinTypeId usualMany = RigPinTypeOf(RigValueType::Float, true);
        // 요소와 이름의 출력은 Item과 Name에 이으려는 것일 수 있다.
        CHECK(valuePin("Rig.GetMetadata", type, false, true) == (isKey ? usual : one));
        CHECK(valuePin("Rig.SetMetadata", type, false, true) == (isKey ? usual : one));
        CHECK(valuePin("Rig.GetMetadata", type, false, false) == one);
        CHECK(valuePin("Rig.SetMetadata", type, false, false) == usual);
        CHECK(valuePin("Rig.GetMetadata", type, true, true) == usual);
        CHECK(valuePin("Rig.GetMetadataArray", type, true, true) == many);
        CHECK(valuePin("Rig.GetMetadataArray", type, true, false) == many);
        CHECK(valuePin("Rig.SetMetadataArray", type, true, true) == many);
        CHECK(valuePin("Rig.SetMetadataArray", type, true, false) == usualMany);
        CHECK(valuePin("Rig.SetMetadataArray", type, false, true) == usualMany);
        // 모듈의 것에는 Item이 없으므로 요소의 출력은 값이다.
        const bool isName = type == RigValueType::Name;
        CHECK(valuePin("Rig.GetModuleMetadata", type, false, true) == (isName ? usual : one));
        CHECK(valuePin("Rig.SetModuleMetadata", type, false, true) == (isName ? usual : one));
        CHECK(valuePin("Rig.GetModuleMetadata", type, false, false) == one);
        CHECK(valuePin("Rig.GetModuleMetadataArray", type, true, true) == many);
        CHECK(valuePin("Rig.SetModuleMetadataArray", type, true, true) == many);
        CHECK(valuePin("Rig.SetModuleMetadata", type, true, true) == usual);
    }
}

// 애니메이션 속성의 노드도 값의 핀에만 맞춘다.
TEST(ControlRigEdit_NewAttributeNodesFitThePin) {
    ToolsEnv env;
    REQUIRE(env.ready && RegisterBuiltInRigNodes(env.nodes) && env.documentNodes.Update());
    GraphScene scene(env);
    const auto valuePin = [&scene](StringView key, nodegraph::PinTypeId from,
                                   bool isFromOutput) noexcept {
        return TypeOfPin(scene, AddFitted(scene, key, from, isFromOutput), "Value");
    };
    const nodegraph::PinTypeId usual = RigPinTypeOf(RigValueType::Float, false);
    for (uint32 number = 0; number < RigAttributeTypeCount; ++number) {
        const RigValueType type = RigPinValueTypeOf(static_cast<RigAttributeType>(number));
        const nodegraph::PinTypeId one = RigPinTypeOf(type, false);
        // 이름의 출력은 Name과 Bone에 이으려는 것일 수 있다.
        const nodegraph::PinTypeId fromOutput = type == RigValueType::Name ? usual : one;
        CHECK(valuePin("Rig.GetAnimationAttribute", one, true) == fromOutput);
        CHECK(valuePin("Rig.SetAnimationAttribute", one, true) == fromOutput);
        CHECK(valuePin("Rig.GetAnimationAttribute", one, false) == one);
        CHECK(valuePin("Rig.SetAnimationAttribute", one, false) == usual);
        CHECK(valuePin("Rig.SetAnimationAttribute", RigPinTypeOf(type, true), true) == usual);
    }

    // 각도로 적은 회전은 저절로 바뀌므로 회전의 속성이다.
    const nodegraph::PinTypeId turn = RigPinTypeOf(RigValueType::Quaternion, false);
    const nodegraph::PinTypeId angles = RigPinTypeOf(RigValueType::Rotator, false);
    CHECK(valuePin("Rig.SetAnimationAttribute", angles, true) == turn &&
          valuePin("Rig.GetAnimationAttribute", angles, false) == turn);
    // 속성에 없는 타입은 그대로 둔다.
    CHECK(valuePin("Rig.SetAnimationAttribute", RigPinTypeOf(RigValueType::Color, false), true) ==
          usual);
}

TEST(ControlRigEdit_PastedEventsGetNewNames) {
    ToolsEnv env;
    REQUIRE(env.ready);
    GraphScene scene(env);
    scene.Add(ControlRigNamedEventNodeKey, env.EventName("Aim"));
    GraphScene fragment(env);
    const Guid first = fragment.Add(ControlRigNamedEventNodeKey, env.EventName("aim"));
    const Guid second = fragment.Add(ControlRigNamedEventNodeKey, env.EventName("Aim"));
    const Guid kept = fragment.Add(ControlRigNamedEventNodeKey, env.EventName("Reach"));
    const Guid call = fragment.Add(ControlRigCallEventNodeKey, env.EventName("Aim"));
    const nodegraph::GraphReadView view(scene.document, env.documentNodes.Registry());
    nodegraph::SeededGraphIdSource ids(TestIdSeed, TestAssetId);
    REQUIRE(env.Catalog().Schema().AdjustPastedNodes(view, {}, ids, env.allocator,
                                                     fragment.Main().nodes.View()));
    String firstTitle(env.allocator);
    nodegraph::GraphNodeTitle title(env.allocator);
    REQUIRE(
        env.Catalog().Schema().DescribeNodeTitle(view, fragment.Node(first), env.allocator, title));
    REQUIRE(firstTitle.TryAssign(title.name.View()));
    CHECK(!firstTitle.View().IsEmpty() && !TitleIs(fragment, first, "aim"));
    CHECK(!TitleIs(fragment, second, "Aim") && !TitleIs(fragment, second, firstTitle.View()));
    CHECK(TitleIs(fragment, kept, "Reach"));
    CHECK(TitleIs(fragment, call, "Call Aim"));
}

// 핀 값 하나를 고치는 화면의 동작이다.
struct PinEditor {
    PinEditor(EditScene& editor, Guid node, StringView pin) noexcept
        : edit(editor), pins(editor.scene.env.allocator), view(editor.mutator.View()) {
        ToolsEnv& env = edit.scene.env;
        query.view = &view;
        query.graph = MainGraphId;
        query.node = &edit.scene.Node(node);
        query.pin = env.N(pin);
        query.allocator = &env.allocator;
        const bool collected = view.CollectPins(edit.scene.Main(), *query.node, pins).IsOk();
        query.descriptor = collected ? pins.Find(query.pin) : nullptr;
        found = query.descriptor != nullptr;
        query.type = found ? query.descriptor->type : nodegraph::UnresolvedPinType;
        found = found && Schema().DescribePinValue(query, info).IsOk();
    }

    const ControlRigGraphSchema& Schema() const noexcept {
        return edit.scene.env.Catalog().Schema();
    }

    // 만든 명령의 수다. 거부하거나 실패하면 오류다.
    Result<usize> Set(const GraphPinValue& value) noexcept {
        nodegraph::GraphCommandList list(edit.scene.env.allocator);
        reject = GraphPinValueReject{};
        if (auto built =
                nodegraph::BuildPinValueCommands(Schema(), query, info, value, list, reject);
            !built) {
            return Result<usize>::Failure(built.Error());
        }

        if (list.Size() != 0 && !edit.Execute(list)) {
            return Result<usize>::Failure(ErrorCode::InvalidArgument);
        }

        return Result<usize>::Success(list.Size());
    }

    bool Changes(const GraphPinValue& value) noexcept {
        auto set = Set(value);
        return set && set.Value() == 1;
    }

    bool Rejects(const GraphPinValue& value) noexcept {
        return Set(value).Error() == ErrorCode::InvalidArgument &&
               !Schema().PinValueRejectMessage(reject.reasonCode).IsEmpty();
    }

    // 문서에 저장한 값이다. 없으면 기본값이다. 글자는 다음 편집까지 유효하다.
    GraphPinValue Stored() noexcept {
        const nodegraph::PinValueEntry* entry = nodegraph::FindInputDefault(*query.node, query.pin);
        GraphPinValue value = info.defaultValue;
        if (entry != nullptr) {
            CHECK(Schema().DecodePinValue(query, entry->value.bytes.View(), value));
        }

        return value;
    }

    EditScene& edit;
    nodegraph::PinList pins;
    nodegraph::GraphReadView view;
    nodegraph::GraphPinValueQuery query;
    GraphPinValueInfo info;
    GraphPinValueReject reject;
    bool found = false;
};

GraphPinValue PinValue(GraphPinValueKind kind) noexcept {
    GraphPinValue value;
    value.kind = kind;
    return value;
}

GraphPinValue Components(GraphPinValueKind kind, double x, double y = 0.0, double z = 0.0,
                         double w = 0.0) noexcept {
    GraphPinValue value = PinValue(kind);
    value.components[0] = x;
    value.components[1] = y;
    value.components[2] = z;
    value.components[3] = w;
    return value;
}

TEST(ControlRigEdit_PinValuesStartAtTheirDefaults) {
    ToolsEnv env;
    REQUIRE(env.ready);
    GraphScene scene(env);
    const Guid target = scene.Add("Test.Target");
    EditScene edit(scene);
    REQUIRE(edit.ready);
    const auto open = [&](StringView pin, GraphPinValueKind kind) noexcept {
        PinEditor editor(edit, target, pin);
        CHECK(editor.found && editor.info.kind == kind && editor.info.defaultValue.kind == kind);
        return editor.info.defaultValue;
    };
    CHECK(open("Bool", GraphPinValueKind::Bool).boolean);
    CHECK(open("Int", GraphPinValueKind::Integer).integer == 7);
    CHECK(open("Float", GraphPinValueKind::Float).components[0] == 1.5);
    CHECK(open("Name", GraphPinValueKind::Text).text == StringView("hand"));
    CHECK(open("Vec2", GraphPinValueKind::Vector2).components[1] == 2.0);
    CHECK(open("Vec3", GraphPinValueKind::Vector3).components[2] == 3.0);
    CHECK(open("Rotator", GraphPinValueKind::Vector3).components[1] == 20.0);
    (void)open("Color", GraphPinValueKind::Color);
    CHECK(open("Enum", GraphPinValueKind::Enum).enumValue ==
          static_cast<int64>(RigRotationOrder::YZX));
    // 핀에서 고치지 않는 타입이다.
    for (const StringView pin : {StringView("Quaternion"), StringView("Transform"),
                                 StringView("Element"), StringView("Floats")}) {
        (void)open(pin, GraphPinValueKind::None);
    }

    PinEditor rotator(edit, target, "Rotator");
    REQUIRE(rotator.info.componentNames.Size() == 3);
    CHECK(rotator.info.componentNames[0] == StringView("Pitch"));
    CHECK(PinEditor(edit, target, "Enum").info.enumEntries.Size() == 6);
}

TEST(ControlRigEdit_PinValuesRoundTrip) {
    ToolsEnv env;
    REQUIRE(env.ready);
    GraphScene scene(env);
    const Guid target = scene.Add("Test.Target");
    EditScene edit(scene);
    REQUIRE(edit.ready);
    const auto store = [&](StringView pin, const GraphPinValue& value) noexcept {
        CHECK(PinEditor(edit, target, pin).Changes(value));
        // 같은 값을 다시 적으면 바뀌는 것이 없다.
        auto again = PinEditor(edit, target, pin).Set(value);
        CHECK(again && again.Value() == 0);
        return PinEditor(edit, target, pin).Stored();
    };
    CHECK(!store("Bool", PinValue(GraphPinValueKind::Bool)).boolean);
    GraphPinValue integer = PinValue(GraphPinValueKind::Integer);
    integer.integer = -2147483648ll;
    CHECK(store("Int", integer).integer == integer.integer);
    CHECK(store("Float", Components(GraphPinValueKind::Float, 1.0e200)).components[0] == 1.0e200);
    const GraphPinValue vector =
        store("Vec3", Components(GraphPinValueKind::Vector3, -1.0, 0.1, 9.0));
    CHECK(vector.components[0] == -1.0 && vector.components[1] == 0.1 &&
          vector.components[2] == 9.0);
    CHECK(store("Rotator", Components(GraphPinValueKind::Vector3, 0.0, 90.0)).components[1] ==
          90.0);
    CHECK(store("Vec2", Components(GraphPinValueKind::Vector2, 4.0, 5.0)).components[0] == 4.0);
    CHECK(store("Color", Components(GraphPinValueKind::Color, 1.0, 0.5, 0.25, 0.5)).components[2] ==
          0.25);
    GraphPinValue text = PinValue(GraphPinValueKind::Text);
    text.text = "foot_l";
    CHECK(store("Name", text).text == StringView("foot_l"));
    text.text = StringView();
    CHECK(store("Name", text).text.IsEmpty());
    GraphPinValue order = PinValue(GraphPinValueKind::Enum);
    order.enumValue = static_cast<int64>(RigRotationOrder::ZYX);
    CHECK(store("Enum", order).enumValue == order.enumValue);
}

TEST(ControlRigEdit_PinValuesOutsideTheTypeAreRefused) {
    ToolsEnv env;
    REQUIRE(env.ready);
    GraphScene scene(env);
    const Guid target = scene.Add("Test.Target");
    EditScene edit(scene);
    REQUIRE(edit.ready);
    GraphPinValue integer = PinValue(GraphPinValueKind::Integer);
    for (const int64 value : {int64(2147483648ll), int64(-2147483649ll)}) {
        integer.integer = value;
        const auto set = PinEditor(edit, target, "Int").Set(integer);
        // 화면이 범위에 맞추거나 거절한다. 범위를 넘은 값은 저장되지 않는다.
        const int64 stored = PinEditor(edit, target, "Int").Stored().integer;
        CHECK((!set || set.Value() <= 1) && stored >= -2147483648ll && stored <= 2147483647ll);
    }

    CHECK(PinEditor(edit, target, "Color")
              .Rejects(Components(GraphPinValueKind::Color, 1.0e39, 0.0, 0.0, 1.0)));
    GraphPinValue order = PinValue(GraphPinValueKind::Enum);
    order.enumValue = 6;
    PinEditor enumEditor(edit, target, "Enum");
    CHECK(!enumEditor.Set(order));
    // 다른 종류의 값이다.
    CHECK(!PinEditor(edit, target, "Float").Set(PinValue(GraphPinValueKind::Bool)));
    CHECK(!PinEditor(edit, target, "Transform").Set(Components(GraphPinValueKind::Float, 1.0)));

    // 다른 타입으로 적힌 record다.
    const auto fails = [&](StringView pin, Span<const double> numbers,
                           Span<const StringView> names) noexcept {
        auto record = WriteControlRigValueRecord(numbers, names, env.allocator);
        PinEditor editor(edit, target, pin);
        GraphPinValue value;
        return record &&
               editor.Schema().DecodePinValue(editor.query, record.Value().View(), value).Error() ==
                   ErrorCode::CorruptData;
    };
    const double three[] = {1.0, 2.0, 3.0};
    const double half[] = {0.5};
    const double endless[] = {platform::PlatformMath::Infinity<double>()};
    const StringView word[] = {"word"};
    CHECK(fails("Float", three, {}) && fails("Float", {}, word) && fails("Float", endless, {}));
    CHECK(fails("Int", half, {}) && fails("Bool", half, {}) && fails("Enum", half, {}));
    CHECK(fails("Name", half, {}) && fails("Name", half, word));
    const uint8 garbage[] = {1, 2, 3, 4, 5, 6, 7};
    PinEditor editor(edit, target, "Float");
    GraphPinValue value;
    CHECK(editor.Schema().DecodePinValue(editor.query, garbage, value).Error() ==
          ErrorCode::CorruptData);
}

// 적지 않은 핀은 컴파일러가 쓸 값을 보인다. 곱의 B는 1이다.
TEST(ControlRigEdit_UnwrittenFactorsShowOne) {
    ToolsEnv env;
    REQUIRE(env.ready && RegisterBuiltInRigNodes(env.nodes) && env.documentNodes.Update());
    GraphScene scene(env);
    const Guid source = scene.Add("Test.Source");
    const auto shown = [&](Guid node, StringView pin) noexcept {
        EditScene edit(scene);
        PinEditor editor(edit, node, pin);
        CHECK(edit.ready && editor.found);
        return editor.info.defaultValue;
    };
    const Guid whole = scene.Add("Rig.Math.Multiply");
    scene.Connect(source, "Int", whole, "A");
    CHECK(shown(whole, "B").integer == 1);
    const Guid vector = scene.Add("Rig.Math.Multiply");
    scene.Connect(source, "Vec3", vector, "A");
    const GraphPinValue ones = shown(vector, "B");
    CHECK(ones.components[0] == 1.0 && ones.components[1] == 1.0 && ones.components[2] == 1.0);
}

// Any 핀의 값은 이어진 타입으로 고친다. 바꾸지 않는 연결이 가장 많은 타입이다.
TEST(ControlRigEdit_AnyPinValuesFollowTheConnections) {
    ToolsEnv env;
    REQUIRE(env.ready);
    GraphScene scene(env);
    const Guid source = scene.Add("Test.Source");
    const Guid target = scene.Add("Test.Target");
    const auto kindIs = [&](Guid node, StringView pin, GraphPinValueKind kind) noexcept {
        EditScene edit(scene);
        PinEditor editor(edit, node, pin);
        return edit.ready && editor.found && editor.info.kind == kind;
    };
    const Guid select = scene.Add(ControlRigSelectNodeKey, env.PinCount(4));
    CHECK(kindIs(select, "Value3", GraphPinValueKind::None));
    CHECK(kindIs(select, "Index", GraphPinValueKind::Integer));
    scene.Connect(source, "Bool", select, "Value0");
    CHECK(kindIs(select, "Value3", GraphPinValueKind::Bool));
    scene.Connect(source, "Int", select, "Value1");
    CHECK(kindIs(select, "Value3", GraphPinValueKind::Integer));
    scene.Connect(select, "Result", target, "Int");
    CHECK(kindIs(select, "Value3", GraphPinValueKind::Integer));

    const Guid number = scene.Add(ControlRigSelectNodeKey, env.PinCount(4));
    scene.Connect(source, "Int", number, "Value0");
    scene.Connect(source, "Float", number, "Value1");
    CHECK(kindIs(number, "Value3", GraphPinValueKind::Float));

    // Float가 하나라도 있으면 Int가 더 많아도 Float다.
    const Guid mixed = scene.Add(ControlRigSelectNodeKey, env.PinCount(4));
    scene.Connect(source, "Int", mixed, "Value0");
    CHECK(kindIs(mixed, "Value3", GraphPinValueKind::Integer));
    scene.Connect(mixed, "Result", target, "Vec3.X");
    CHECK(kindIs(mixed, "Value3", GraphPinValueKind::Float));
    scene.Connect(source, "Int", mixed, "Value1");
    scene.Connect(source, "Int", mixed, "Value2");
    CHECK(kindIs(mixed, "Value3", GraphPinValueKind::Float));

    // 회전은 서로 바뀐다. 하나씩이면 번호가 작은 것이고 많은 쪽을 따른다.
    const Guid rotation = scene.Add(ControlRigSelectNodeKey, env.PinCount(4));
    scene.Connect(source, "Quaternion", rotation, "Value0");
    CHECK(kindIs(rotation, "Value3", GraphPinValueKind::None));
    scene.Connect(source, "Rotator", rotation, "Value1");
    scene.Connect(source, "Rotator", rotation, "Value2");
    CHECK(kindIs(rotation, "Value3", GraphPinValueKind::Vector3));

    const Guid order = scene.Add(ControlRigIfNodeKey);
    scene.Connect(source, "Enum", order, "True");
    CHECK(kindIs(order, "False", GraphPinValueKind::Enum));
    const Guid arrays = scene.Add(ControlRigIfNodeKey);
    scene.Connect(source, "Floats", arrays, "True");
    CHECK(kindIs(arrays, "False", GraphPinValueKind::None));
    CHECK(kindIs(arrays, "Condition", GraphPinValueKind::Bool));

    // 문서가 이미 어긋나 있으면 고칠 수 없다.
    const Guid broken = scene.Add(ControlRigSelectNodeKey, env.PinCount(3));
    scene.Connect(source, "Name", broken, "Value0");
    scene.Connect(source, "Float", broken, "Value1");
    CHECK(kindIs(broken, "Value2", GraphPinValueKind::None));
}

TEST(ControlRigEdit_ValueRecordsKeepNumbersAndNames) {
    ToolsEnv env;
    REQUIRE(env.ready);
    const double numbers[] = {1.0, -0.0, 1.0e-300, 4096.0};
    const StringView texts[] = {"Bone", "", "Hand_L"};
    auto record = WriteControlRigValueRecord(numbers, texts, env.allocator);
    REQUIRE(record);
    ControlRigValue value(env.allocator);
    REQUIRE(ReadControlRigValueRecord(record.Value().View(), env.names, env.allocator, value));
    REQUIRE(value.numbers.Size() == 4 && value.names.Size() == 3);
    for (usize index = 0; index < 4; ++index) {
        CHECK(value.numbers[index] == numbers[index]);
    }

    CHECK(value.names[0] == env.N("Bone") && value.names[1].IsNone() &&
          value.names[2] == env.N("Hand_L"));
    auto empty = WriteControlRigValueRecord({}, {}, env.allocator);
    REQUIRE(empty);
    REQUIRE(ReadControlRigValueRecord(empty.Value().View(), env.names, env.allocator, value));
    CHECK(value.numbers.IsEmpty() && value.names.IsEmpty());
    // 바이트가 없으면 모두 기본값이다.
    REQUIRE(ReadControlRigValueRecord(record.Value().View(), env.names, env.allocator, value));
    REQUIRE(ReadControlRigValueRecord({}, env.names, env.allocator, value));
    CHECK(value.numbers.IsEmpty() && value.names.IsEmpty());
    const uint8 garbage[] = {9, 8, 7};
    CHECK(ReadControlRigValueRecord(garbage, env.names, env.allocator, value).Error() ==
          ErrorCode::CorruptData);
}

} // namespace control_rig_edit_tests

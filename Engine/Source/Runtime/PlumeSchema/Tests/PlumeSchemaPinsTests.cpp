#include "PlumeSchemaTestEnv.h"

#include <Base/InitializerList.h>

#include <Plume/PlumeScriptRole.h>
#include <Plume/PlumeTypeRegistry.h>
#include <PlumeSchema/PlumeAssignmentNodeProperties.generated.h>
#include <PlumeSchema/PlumeCallNodeProperties.generated.h>
#include <PlumeSchema/PlumeCallPinKey.h>
#include <PlumeSchema/PlumeConvertNodeProperties.generated.h>
#include <PlumeSchema/PlumeCustomCodeNodeProperties.generated.h>
#include <PlumeSchema/PlumeEmitterRefNodeProperties.generated.h>
#include <PlumeSchema/PlumeEventNodeProperties.generated.h>
#include <PlumeSchema/PlumeInputNodeProperties.generated.h>
#include <PlumeSchema/PlumeInputUsage.h>
#include <PlumeSchema/PlumeOpNodeProperties.generated.h>
#include <PlumeSchema/PlumeOpTable.h>
#include <PlumeSchema/PlumeOutputNodeProperties.generated.h>
#include <PlumeSchema/PlumeOutputTagNodeProperties.generated.h>
#include <PlumeSchema/PlumePinListProperties.generated.h>
#include <PlumeSchema/PlumePinType.h>
#include <PlumeSchema/PlumeSelectNodeProperties.generated.h>
#include <PlumeSchema/PlumeStaticSwitchNodeProperties.generated.h>

// PU3b 동적 핀 시험이다(Docs/Design/Plume/06-ScriptGraphAndCompile.ko.md 6.11.3·6.11.6절): 종류마다
// 핀 이름·순서·방향·타입, 잘못된 속성은 InvalidArgument.
namespace plume_schema_pins_tests_file {

using namespace rocks;
using namespace plume_schema_test_env;

namespace {

// 기대 핀 하나다(타입 0이면 보지 않는다).
struct ExpectedPin {
    StringView key;
    nodegraph::PinDirection direction;
    nodegraph::PinTypeId type;
};

constexpr auto In = nodegraph::PinDirection::Input;
constexpr auto Out = nodegraph::PinDirection::Output;

nodegraph::PinTypeId PinOf(PlumeTypeId type, bool isStatic = false) noexcept {
    return PlumePinType(type, isStatic);
}

const nodegraph::PinTypeId MapPin = PinOf(PlumeTypes::ParameterMap);

// 노드 핀이 기대와 순서까지 같은지 본다.
void CheckPins(PlumeSchemaDocument& doc, Guid node,
               std::initializer_list<ExpectedPin> expected) noexcept {
    nodegraph::PinList pins(doc.env.allocator);
    REQUIRE(doc.Pins(node, pins));
    REQUIRE(pins.Size() == expected.size());
    usize index = 0;
    for (const ExpectedPin& pin : expected) {
        const nodegraph::PinDescriptor& actual = pins.View()[index];
        CHECK(actual.key == doc.env.Intern(pin.key));
        CHECK(actual.direction == pin.direction);
        if (pin.type != 0) {
            CHECK(actual.type == pin.type);
        }

        ++index;
    }
}

// 핀 수집이 InvalidArgument인지 본다.
void CheckRejected(PlumeSchemaDocument& doc, Guid node) noexcept {
    nodegraph::PinList pins(doc.env.allocator);
    auto collected = doc.Pins(node, pins);
    REQUIRE(!collected);
    CHECK(collected.Error() == ErrorCode::InvalidArgument);
}

PlumeTypeId PinsTestEnum() noexcept {
    // Legacy는 숨긴 값이다(UE UMETA(Hidden)) — 분기 경우가 아니다.
    const PlumeEnumValue values[] = {{"Low", 0}, {"Mid", 1}, {"High", 2}, {"Legacy", 3, true}};
    auto registered = PlumeTypeRegistry::RegisterEnum("PlumeSchemaPinsQuality", values);
    if (!registered) {
        platform::Fatal("Plume schema pins test enum was not registered");
    }

    return registered.Value();
}

} // namespace

TEST(PlumeSchema_PinsInputOutputMap) {
    PlumeSchemaEnv env;
    REQUIRE(env.ready);
    PlumeSchemaDocument doc(env);
    Allocator& objects = env.objects.ObjectAllocator();

    PlumeInputNodeProperties input(objects);
    input.name = env.Intern("Module.Scale");
    input.type = env.Intern("vec3");
    const Guid inputNode = doc.Add(PlumeNodeKind::Input, input);
    PlumeInputNodeProperties staticInput(objects);
    staticInput.name = env.Intern("Module.Mode");
    staticInput.type = env.Intern("int");
    staticInput.isStatic = true;
    const Guid staticNode = doc.Add(PlumeNodeKind::Input, staticInput);
    const Guid blankInput = doc.Add(PlumeNodeKind::Input);
    PlumeInputNodeProperties badStatic(objects);
    badStatic.name = env.Intern("Module.Bad");
    badStatic.type = env.Intern("float");
    badStatic.isStatic = true;
    const Guid badStaticNode = doc.Add(PlumeNodeKind::Input, badStatic);
    PlumeInputNodeProperties unnamed(objects);
    unnamed.type = env.Intern("float");
    const Guid unnamedNode = doc.Add(PlumeNodeKind::Input, unnamed);
    PlumeInputNodeProperties unknownType(objects);
    unknownType.name = env.Intern("Module.Unknown");
    unknownType.type = env.Intern("NoSuchType");
    const Guid unknownNode = doc.Add(PlumeNodeKind::Input, unknownType);

    PlumeOutputNodeProperties function(objects);
    function.role = PlumeScriptRole::Function;
    REQUIRE(function.outputs.TryPushBack(env.Pin("Result", "float")));
    REQUIRE(function.outputs.TryPushBack(env.Pin("Valid", "bool")));
    const Guid functionOutput = doc.Add(PlumeNodeKind::Output, function);
    PlumeOutputNodeProperties spawn(objects);
    spawn.role = PlumeScriptRole::ParticleSpawn;
    REQUIRE(spawn.outputs.TryPushBack(env.Pin("Ignored", "float")));
    const Guid spawnOutput = doc.Add(PlumeNodeKind::Output, spawn);

    PlumePinListProperties get(objects);
    REQUIRE(get.outputs.TryPushBack(env.Pin("Particles.Age", "float")));
    REQUIRE(get.outputs.TryPushBack(env.Pin("Particles.Color", "color")));
    const Guid getNode = doc.Add(PlumeNodeKind::MapGet, get);
    PlumePinListProperties set(objects);
    REQUIRE(set.inputs.TryPushBack(env.Pin("Particles.Age", "float")));
    const Guid setNode = doc.Add(PlumeNodeKind::MapSet, set);
    const Guid forNode = doc.Add(PlumeNodeKind::MapFor, set);
    PlumePinListProperties duplicate(objects);
    REQUIRE(duplicate.inputs.TryPushBack(env.Pin("Particles.Age", "float")));
    REQUIRE(duplicate.inputs.TryPushBack(env.Pin("Particles.Age", "int")));
    const Guid duplicateNode = doc.Add(PlumeNodeKind::MapSet, duplicate);
    REQUIRE(doc.ready);

    CheckPins(doc, inputNode, {{"Output", Out, PinOf(PlumeTypes::Vec3)}});
    CheckPins(doc, staticNode, {{"Output", Out, PinOf(PlumeTypes::Int, true)}});
    CheckPins(doc, blankInput, {});
    CheckRejected(doc, badStaticNode);
    CheckRejected(doc, unnamedNode);
    CheckRejected(doc, unknownNode);
    // 입력 노드 출력 핀의 표시 이름은 매개변수 이름이다.
    nodegraph::PinList inputPins(env.allocator);
    REQUIRE(doc.Pins(inputNode, inputPins));
    CHECK(inputPins.View()[0].displayName == "Module.Scale");

    CheckPins(doc, functionOutput,
              {{"Result", In, PinOf(PlumeTypes::Float)}, {"Valid", In, PinOf(PlumeTypes::Bool)}});
    CheckPins(doc, spawnOutput, {{"Source", In, MapPin}});

    CheckPins(doc, getNode,
              {{"Source", In, MapPin},
               {"Particles.Age", Out, PinOf(PlumeTypes::Float)},
               {"Particles.Color", Out, PinOf(PlumeTypes::Color)},
               {"Particles.Age Default", In, PinOf(PlumeTypes::Float)},
               {"Particles.Color Default", In, PinOf(PlumeTypes::Color)}});
    nodegraph::PinList getPins(env.allocator);
    REQUIRE(doc.Pins(getNode, getPins));
    CHECK(getPins.View()[3].valuePolicy == nodegraph::PinValuePolicy::ReadOnly);
    CHECK(getPins.View()[3].displayName.IsEmpty());
    CHECK(getPins.View()[0].valuePolicy == nodegraph::PinValuePolicy::Hidden);

    CheckPins(doc, setNode,
              {{"Source", In, MapPin},
               {"Dest", Out, MapPin},
               {"Particles.Age", In, PinOf(PlumeTypes::Float)}});
    CheckPins(doc, forNode,
              {{"Source", In, MapPin},
               {"Iteration Count", In, PinOf(PlumeTypes::Int)},
               {"Dest", Out, MapPin},
               {"Particles.Age", In, PinOf(PlumeTypes::Float)}});
    CheckRejected(doc, duplicateNode);
}

TEST(PlumeSchema_PinsListKinds) {
    PlumeSchemaEnv env;
    REQUIRE(env.ready);
    PlumeSchemaDocument doc(env);
    Allocator& objects = env.objects.ObjectAllocator();

    PlumeCallNodeProperties call(objects);
    REQUIRE(call.inputs.TryPushBack(env.Pin("Source", "parameterMap")));
    REQUIRE(call.inputs.TryPushBack(env.Pin("Scale", "float")));
    REQUIRE(call.outputs.TryPushBack(env.Pin("Dest", "parameterMap")));
    const Guid callNode = doc.Add(PlumeNodeKind::Call, call);
    PlumeAssignmentNodeProperties assignment(objects);
    REQUIRE(assignment.targets.TryPushBack(env.Pin("Particles.Velocity", "vec3")));
    const Guid assignmentNode = doc.Add(PlumeNodeKind::Assignment, assignment);
    PlumeOutputTagNodeProperties tag(objects);
    REQUIRE(tag.inputs.TryPushBack(env.Pin("Count", "int")));
    const Guid tagNode = doc.Add(PlumeNodeKind::OutputTag, tag);
    PlumeEventNodeProperties event(objects);
    event.eventType = env.Intern("Collision");
    REQUIRE(event.variables.TryPushBack(env.Pin("Position", "position")));
    const Guid readNode = doc.Add(PlumeNodeKind::ReadEvent, event);
    const Guid writeNode = doc.Add(PlumeNodeKind::WriteEvent, event);
    PlumeEmitterRefNodeProperties emitter;
    const Guid emitterNode = doc.Add(PlumeNodeKind::EmitterRef, emitter);
    const Guid autoConvert = doc.Add(PlumeNodeKind::AutoConvert);
    REQUIRE(doc.ready);

    CheckPins(
        doc, callNode,
        {{"Source", In, MapPin}, {"Scale", In, PinOf(PlumeTypes::Float)}, {"Dest", Out, MapPin}});
    CheckPins(doc, assignmentNode,
              {{"Source", In, MapPin},
               {"Dest", Out, MapPin},
               {"Particles.Velocity", In, PinOf(PlumeTypes::Vec3)}});
    CheckPins(
        doc, tagNode,
        {{"Source", In, MapPin}, {"Dest", Out, MapPin}, {"Count", In, PinOf(PlumeTypes::Int)}});
    CheckPins(doc, readNode,
              {{"Source", In, MapPin},
               {"Dest", Out, MapPin},
               {"Position", Out, PinOf(PlumeTypes::Position)}});
    CheckPins(doc, writeNode,
              {{"Source", In, MapPin},
               {"Condition", In, PinOf(PlumeTypes::Bool)},
               {"Dest", Out, MapPin},
               {"Position", In, PinOf(PlumeTypes::Position)}});
    CheckPins(doc, emitterNode, {{"InputMap", In, MapPin}, {"OutputMap", Out, MapPin}});
    CheckPins(
        doc, autoConvert,
        {{"In", In, nodegraph::UnresolvedPinType}, {"Out", Out, nodegraph::UnresolvedPinType}});
}

TEST(PlumeSchema_PinsOp) {
    PlumeSchemaEnv env;
    REQUIRE(env.ready);
    PlumeSchemaDocument doc(env);
    Allocator& objects = env.objects.ObjectAllocator();

    PlumeOpNodeProperties add(objects);
    add.op = env.Intern("Numeric::Add");
    REQUIRE(add.addedInputs.TryPushBack(env.Pin("C", "genericNumeric")));
    const Guid addNode = doc.Add(PlumeNodeKind::Op, add);
    PlumeOpNodeProperties div(objects);
    div.op = env.Intern("Numeric::Div");
    const Guid divNode = doc.Add(PlumeNodeKind::Op, div);
    REQUIRE(div.addedInputs.TryPushBack(env.Pin("C", "genericNumeric")));
    const Guid divAddedNode = doc.Add(PlumeNodeKind::Op, div);
    PlumeOpNodeProperties unknown(objects);
    unknown.op = env.Intern("Numeric::Nope");
    const Guid unknownNode = doc.Add(PlumeNodeKind::Op, unknown);
    PlumeOpNodeProperties clash(objects);
    clash.op = env.Intern("Numeric::Add");
    REQUIRE(clash.addedInputs.TryPushBack(env.Pin("A", "genericNumeric")));
    const Guid clashNode = doc.Add(PlumeNodeKind::Op, clash);
    const Guid blankNode = doc.Add(PlumeNodeKind::Op);
    REQUIRE(doc.ready);

    const nodegraph::PinTypeId numeric = PinOf(PlumeTypes::GenericNumeric);
    CheckPins(
        doc, addNode,
        {{"A", In, numeric}, {"B", In, numeric}, {"C", In, numeric}, {"Result", Out, numeric}});
    CheckPins(doc, divNode, {{"A", In, numeric}, {"B", In, numeric}, {"Result", Out, numeric}});
    CheckRejected(doc, divAddedNode);
    CheckRejected(doc, unknownNode);
    CheckRejected(doc, clashNode);
    CheckPins(doc, blankNode, {});

    // 연산 표의 모든 연산이 핀을 만들고 수가 표와 같다.
    for (const PlumeOp& op : PlumeOps()) {
        PlumeOpNodeProperties properties(objects);
        properties.op = env.Intern(op.name);
        const Guid node = doc.Add(PlumeNodeKind::Op, properties);
        REQUIRE(doc.ready);
        nodegraph::PinList pins(env.allocator);
        REQUIRE(doc.Pins(node, pins));
        CHECK(pins.Size() == op.inputs.Size() + op.outputs.Size());
    }
}

TEST(PlumeSchema_PinsOpTypes) {
    // pinTypes는 표의 genericNumeric 핀 하나를 구체 수치 타입으로 고정한다(6.11.3절, UE 핀 타입
    // 저장). 이름·타입·static·중복이 틀리면 InvalidArgument다.
    PlumeSchemaEnv env;
    REQUIRE(env.ready);
    PlumeSchemaDocument doc(env);
    Allocator& objects = env.objects.ObjectAllocator();

    // op 노드에 pinTypes 하나(또는 둘)를 두고 더한다.
    const auto addOp = [&](StringView op, std::initializer_list<PlumeGraphPin> types,
                           bool addInput) noexcept {
        PlumeOpNodeProperties properties(objects);
        properties.op = env.Intern(op);
        if (addInput) {
            CHECK(properties.addedInputs.TryPushBack(env.Pin("C", "genericNumeric")));
        }

        for (const PlumeGraphPin& pin : types) {
            CHECK(properties.pinTypes.TryPushBack(pin));
        }

        return doc.Add(PlumeNodeKind::Op, properties);
    };

    const Guid intB = addOp("Numeric::Add", {env.Pin("B", "int")}, false);
    const Guid floatResult = addOp("Numeric::Add", {env.Pin("Result", "float")}, false);
    const Guid vecBoth = addOp("Numeric::Add", {env.Pin("A", "vec3"), env.Pin("B", "float")}, true);
    const Guid notGeneric = addOp("Matrix::TransformVector", {env.Pin("M", "matrix")}, false);
    const Guid unknownName = addOp("Numeric::Add", {env.Pin("Q", "int")}, false);
    const Guid addedName = addOp("Numeric::Add", {env.Pin("C", "int")}, true);
    const Guid duplicate =
        addOp("Numeric::Add", {env.Pin("B", "int"), env.Pin("B", "float")}, false);
    const Guid staticPin = addOp("Numeric::Add", {env.Pin("B", "int", true)}, false);
    const Guid boolType = addOp("Numeric::Add", {env.Pin("B", "bool")}, false);
    const Guid genericType = addOp("Numeric::Add", {env.Pin("B", "genericNumeric")}, false);
    const Guid matrixType = addOp("Numeric::Add", {env.Pin("B", "matrix")}, false);
    const Guid unknownType = addOp("Numeric::Add", {env.Pin("B", "NoSuchType")}, false);
    // enum은 int 기반이라 일반 수치 핀이 풀릴 수 있다(UE IsValidNumericInput — 06.12.20 PUD119).
    const PlumeTypeId quality = PinsTestEnum();
    const Guid enumBoth = addOp(
        "Numeric::CmpNEQ",
        {env.Pin("A", "PlumeSchemaPinsQuality"), env.Pin("B", "PlumeSchemaPinsQuality")}, false);
    const Guid staticEnum =
        addOp("Numeric::CmpNEQ", {env.Pin("B", "PlumeSchemaPinsQuality", true)}, false);
    REQUIRE(doc.ready);

    const nodegraph::PinTypeId numeric = PinOf(PlumeTypes::GenericNumeric);
    CheckPins(doc, intB,
              {{"A", In, numeric}, {"B", In, PinOf(PlumeTypes::Int)}, {"Result", Out, numeric}});
    CheckPins(doc, floatResult,
              {{"A", In, numeric}, {"B", In, numeric}, {"Result", Out, PinOf(PlumeTypes::Float)}});
    CheckPins(doc, vecBoth,
              {{"A", In, PinOf(PlumeTypes::Vec3)},
               {"B", In, PinOf(PlumeTypes::Float)},
               {"C", In, numeric},
               {"Result", Out, numeric}});
    CheckPins(doc, enumBoth,
              {{"A", In, PinOf(quality)},
               {"B", In, PinOf(quality)},
               {"Result", Out, PinOf(PlumeTypes::Bool)}});
    CheckRejected(doc, staticEnum);
    CheckRejected(doc, notGeneric);
    CheckRejected(doc, unknownName);
    CheckRejected(doc, addedName);
    CheckRejected(doc, duplicate);
    CheckRejected(doc, staticPin);
    CheckRejected(doc, boolType);
    CheckRejected(doc, genericType);
    CheckRejected(doc, matrixType);
    CheckRejected(doc, unknownType);
}

TEST(PlumeSchema_PinsSwitches) {
    PlumeSchemaEnv env;
    REQUIRE(env.ready);
    const PlumeTypeId quality = PinsTestEnum();
    PlumeSchemaDocument doc(env);
    Allocator& objects = env.objects.ObjectAllocator();
    const nodegraph::PinTypeId floatPin = PinOf(PlumeTypes::Float);

    PlumeStaticSwitchNodeProperties boolSwitch(objects);
    REQUIRE(boolSwitch.outputs.TryPushBack(env.Pin("Value", "float")));
    const Guid boolNode = doc.Add(PlumeNodeKind::StaticSwitch, boolSwitch);
    PlumeStaticSwitchNodeProperties intSwitch(objects);
    intSwitch.switchType = PlumeStaticSwitchType::Integer;
    intSwitch.caseCount = 3;
    intSwitch.exposeAsPin = true;
    REQUIRE(intSwitch.outputs.TryPushBack(env.Pin("Value", "float")));
    const Guid intNode = doc.Add(PlumeNodeKind::StaticSwitch, intSwitch);
    PlumeStaticSwitchNodeProperties enumSwitch(objects);
    enumSwitch.switchType = PlumeStaticSwitchType::Enum;
    enumSwitch.enumType = env.Intern("PlumeSchemaPinsQuality");
    enumSwitch.exposeAsPin = true;
    REQUIRE(enumSwitch.outputs.TryPushBack(env.Pin("Value", "float")));
    const Guid enumNode = doc.Add(PlumeNodeKind::StaticSwitch, enumSwitch);
    // 컴파일러가 정하는 switch는 exposeAsPin이어도 Selector 핀이 없다(UE IsSetByPin).
    PlumeStaticSwitchNodeProperties constantSwitch(objects);
    constantSwitch.switchType = PlumeStaticSwitchType::Integer;
    constantSwitch.caseCount = 2;
    constantSwitch.exposeAsPin = true;
    constantSwitch.switchConstant = env.Intern("Script.Usage");
    REQUIRE(constantSwitch.outputs.TryPushBack(env.Pin("Value", "float")));
    const Guid constantNode = doc.Add(PlumeNodeKind::StaticSwitch, constantSwitch);
    PlumeStaticSwitchNodeProperties oneCase(objects);
    oneCase.switchType = PlumeStaticSwitchType::Integer;
    oneCase.caseCount = 1;
    const Guid oneCaseNode = doc.Add(PlumeNodeKind::StaticSwitch, oneCase);
    PlumeStaticSwitchNodeProperties notEnum(objects);
    notEnum.switchType = PlumeStaticSwitchType::Enum;
    notEnum.enumType = env.Intern("float");
    const Guid notEnumNode = doc.Add(PlumeNodeKind::StaticSwitch, notEnum);

    PlumeSelectNodeProperties select(objects);
    REQUIRE(select.outputs.TryPushBack(env.Pin("Value", "float")));
    const Guid selectNode = doc.Add(PlumeNodeKind::Select, select);
    PlumeSelectNodeProperties boolSelect(objects);
    boolSelect.selectorType = env.Intern("bool");
    REQUIRE(boolSelect.outputs.TryPushBack(env.Pin("Value", "float")));
    const Guid boolSelectNode = doc.Add(PlumeNodeKind::Select, boolSelect);
    PlumeSelectNodeProperties enumSelect(objects);
    enumSelect.selectorType = env.Intern("PlumeSchemaPinsQuality");
    const Guid enumSelectNode = doc.Add(PlumeNodeKind::Select, enumSelect);

    PlumePinListProperties cases(objects);
    REQUIRE(cases.outputs.TryPushBack(env.Pin("Value", "float")));
    const Guid ifNode = doc.Add(PlumeNodeKind::If, cases);
    const Guid usageNode = doc.Add(PlumeNodeKind::UsageSelect, cases);
    const Guid targetNode = doc.Add(PlumeNodeKind::TargetSelect, cases);
    REQUIRE(doc.ready);

    CheckPins(doc, boolNode,
              {{"Value if true", In, floatPin},
               {"Value if false", In, floatPin},
               {"Value", Out, floatPin}});
    CheckPins(doc, intNode,
              {{"Value if 0", In, floatPin},
               {"Value if 1", In, floatPin},
               {"Value if 2", In, floatPin},
               {"Selector", In, PinOf(PlumeTypes::Int, true)},
               {"Value", Out, floatPin}});
    CheckPins(doc, enumNode,
              {{"Value if Low", In, floatPin},
               {"Value if Mid", In, floatPin},
               {"Value if High", In, floatPin},
               {"Selector", In, PinOf(quality, true)},
               {"Value", Out, floatPin}});
    CheckPins(
        doc, constantNode,
        {{"Value if 0", In, floatPin}, {"Value if 1", In, floatPin}, {"Value", Out, floatPin}});
    CheckRejected(doc, oneCaseNode);
    CheckRejected(doc, notEnumNode);
    // 경우 핀은 표시 이름이 비어 화면이 키를 보인다.
    nodegraph::PinList switchPins(env.allocator);
    REQUIRE(doc.Pins(boolNode, switchPins));
    CHECK(switchPins.View()[0].displayName.IsEmpty());
    CHECK(switchPins.View()[2].displayName == "Value");

    CheckPins(doc, selectNode,
              {{"Value if 0", In, floatPin},
               {"Value if 1", In, floatPin},
               {"Selector", In, PinOf(PlumeTypes::Int)},
               {"Value", Out, floatPin}});
    CheckPins(doc, boolSelectNode,
              {{"Value if True", In, floatPin},
               {"Value if False", In, floatPin},
               {"Selector", In, PinOf(PlumeTypes::Bool)},
               {"Value", Out, floatPin}});
    CheckPins(doc, enumSelectNode, {{"Selector", In, PinOf(quality)}});

    CheckPins(doc, ifNode,
              {{"Condition", In, PinOf(PlumeTypes::Bool)},
               {"Value if True", In, floatPin},
               {"Value if False", In, floatPin},
               {"Value", Out, floatPin}});
    CheckPins(doc, usageNode,
              {{"Value if Particle", In, floatPin},
               {"Value if Emitter", In, floatPin},
               {"Value if System", In, floatPin},
               {"Value", Out, floatPin}});
    CheckPins(doc, targetNode,
              {{"Value if CPU VM", In, floatPin},
               {"Value if GPU Shader", In, floatPin},
               {"Value", Out, floatPin}});
}

TEST(PlumeSchema_PinsInputDefault) {
    PlumeSchemaEnv env;
    REQUIRE(env.ready);
    Allocator& objects = env.objects.ObjectAllocator();
    const auto optional = [&env, &objects](StringView type, bool required) noexcept {
        PlumeInputNodeProperties properties(objects);
        properties.name = env.Intern("Module.Strength");
        properties.type = env.Intern(type);
        properties.required = required;
        return properties;
    };

    // 모듈 그래프(빈 속성 출력 = 모듈)의 선택 매개변수는 Default 입력 핀이 출력 핀 앞에 있다.
    PlumeSchemaDocument module(env);
    module.Add(PlumeNodeKind::Output);
    const Guid optionalNode = module.Add(PlumeNodeKind::Input, optional("float", false));
    const Guid requiredNode = module.Add(PlumeNodeKind::Input, optional("float", true));
    const Guid textureNode = module.Add(PlumeNodeKind::Input, optional("texture", false));
    PlumeInputNodeProperties attribute = optional("float", false);
    attribute.usage = PlumeInputUsage::Attribute;
    const Guid attributeNode = module.Add(PlumeNodeKind::Input, attribute);
    PlumeInputNodeProperties hidden = optional("float", false);
    hidden.exposed = false;
    const Guid hiddenNode = module.Add(PlumeNodeKind::Input, hidden);
    REQUIRE(module.ready);
    CheckPins(
        module, optionalNode,
        {{"Default", In, PinOf(PlumeTypes::Float)}, {"Output", Out, PinOf(PlumeTypes::Float)}});
    CheckPins(module, requiredNode, {{"Output", Out, PinOf(PlumeTypes::Float)}});
    CheckPins(module, textureNode, {{"Output", Out, PinOf(PlumeTypes::Texture)}});
    CheckPins(module, attributeNode, {{"Output", Out, PinOf(PlumeTypes::Float)}});
    CheckPins(module, hiddenNode, {{"Output", Out, PinOf(PlumeTypes::Float)}});

    // 단계 그래프와 출력 노드 없는 그래프에는 없다(UE IsStandaloneScript).
    PlumeSchemaDocument stage(env);
    PlumeOutputNodeProperties spawn(objects);
    spawn.role = PlumeScriptRole::ParticleSpawn;
    stage.Add(PlumeNodeKind::Output, spawn);
    const Guid stageInput = stage.Add(PlumeNodeKind::Input, optional("float", false));
    PlumeSchemaDocument bare(env);
    const Guid bareInput = bare.Add(PlumeNodeKind::Input, optional("float", false));
    REQUIRE(stage.ready);
    REQUIRE(bare.ready);
    CheckPins(stage, stageInput, {{"Output", Out, PinOf(PlumeTypes::Float)}});
    CheckPins(bare, bareInput, {{"Output", Out, PinOf(PlumeTypes::Float)}});

    // 함수 그래프도 단독 스크립트다.
    PlumeSchemaDocument function(env);
    PlumeOutputNodeProperties functionOutput(objects);
    functionOutput.role = PlumeScriptRole::Function;
    function.Add(PlumeNodeKind::Output, functionOutput);
    const Guid functionInput = function.Add(PlumeNodeKind::Input, optional("vec3", false));
    REQUIRE(function.ready);
    CheckPins(function, functionInput,
              {{"Default", In, PinOf(PlumeTypes::Vec3)}, {"Output", Out, PinOf(PlumeTypes::Vec3)}});
}

TEST(PlumeSchema_PinsListRules) {
    PlumeSchemaEnv env;
    REQUIRE(env.ready);
    PlumeSchemaDocument doc(env);
    Allocator& objects = env.objects.ObjectAllocator();

    // 목록에서 온 매개변수 맵 핀도 값 편집이 없다.
    PlumeCallNodeProperties call(objects);
    REQUIRE(call.inputs.TryPushBack(env.Pin("Source", "parameterMap")));
    REQUIRE(call.inputs.TryPushBack(env.Pin("Scale", "float")));
    REQUIRE(call.outputs.TryPushBack(env.Pin("Dest", "parameterMap")));
    const Guid callNode = doc.Add(PlumeNodeKind::Call, call);
    // 목록 핀은 wildcard 타입을 쓸 수 없다.
    PlumeCustomCodeNodeProperties wildcard(objects);
    REQUIRE(wildcard.inputs.TryPushBack(env.Pin("In", "wildcard")));
    const Guid wildcardNode = doc.Add(PlumeNodeKind::CustomCode, wildcard);
    // MapGet 출력 "A"와 "A Default"는 기본값 핀 키가 겹쳐 거부된다.
    PlumePinListProperties clash(objects);
    REQUIRE(clash.outputs.TryPushBack(env.Pin("A", "float")));
    REQUIRE(clash.outputs.TryPushBack(env.Pin("A Default", "float")));
    const Guid clashNode = doc.Add(PlumeNodeKind::MapGet, clash);
    // 사용자 코드·변환은 입력 목록 다음 출력 목록이다.
    PlumeCustomCodeNodeProperties code(objects);
    REQUIRE(code.inputs.TryPushBack(env.Pin("X", "float")));
    REQUIRE(code.inputs.TryPushBack(env.Pin("Mode", "int", true)));
    REQUIRE(code.outputs.TryPushBack(env.Pin("Y", "vec2")));
    const Guid codeNode = doc.Add(PlumeNodeKind::CustomCode, code);
    PlumeConvertNodeProperties convert(objects);
    REQUIRE(convert.inputs.TryPushBack(env.Pin("Vec", "vec3")));
    REQUIRE(convert.outputs.TryPushBack(env.Pin("X", "float")));
    REQUIRE(convert.outputs.TryPushBack(env.Pin("Y", "float")));
    const Guid convertNode = doc.Add(PlumeNodeKind::Convert, convert);
    REQUIRE(doc.ready);

    nodegraph::PinList callPins(env.allocator);
    REQUIRE(doc.Pins(callNode, callPins));
    REQUIRE(callPins.Size() == 3);
    CHECK(callPins.View()[0].valuePolicy == nodegraph::PinValuePolicy::Hidden);
    CHECK(callPins.View()[1].valuePolicy == nodegraph::PinValuePolicy::Editable);
    CHECK(callPins.View()[2].valuePolicy == nodegraph::PinValuePolicy::Hidden);
    CheckRejected(doc, wildcardNode);
    CheckRejected(doc, clashNode);
    CheckPins(doc, codeNode,
              {{"X", In, PinOf(PlumeTypes::Float)},
               {"Mode", In, PinOf(PlumeTypes::Int, true)},
               {"Y", Out, PinOf(PlumeTypes::Vec2)}});
    CheckPins(doc, convertNode,
              {{"Vec", In, PinOf(PlumeTypes::Vec3)},
               {"X", Out, PinOf(PlumeTypes::Float)},
               {"Y", Out, PinOf(PlumeTypes::Float)}});
}

// 호출 입력과 같은 이름의 출력은 키가 "<이름>#Out"이고 표시 이름은 목록 이름이다(UE 함수
// TransformPosition 2.0 — 6.11.3절 핀 세부, PUD100). 다른 노드 종류의 같은 이름은 거부다.
TEST(PlumeSchema_PinsCallSharedName) {
    PlumeSchemaEnv env;
    REQUIRE(env.ready);
    PlumeSchemaDocument doc(env);
    Allocator& objects = env.objects.ObjectAllocator();

    PlumeCallNodeProperties shared(objects);
    REQUIRE(shared.inputs.TryPushBack(env.Pin("Position", "position")));
    REQUIRE(shared.inputs.TryPushBack(env.Pin("Scale", "float")));
    REQUIRE(shared.outputs.TryPushBack(env.Pin("Position", "position")));
    REQUIRE(shared.outputs.TryPushBack(env.Pin("Length", "float")));
    const Guid sharedNode = doc.Add(PlumeNodeKind::Call, shared);
    // 접미 붙인 키가 다시 입력 이름과 겹치면 거부한다.
    PlumeCallNodeProperties suffixClash(objects);
    REQUIRE(suffixClash.inputs.TryPushBack(env.Pin("A", "float")));
    REQUIRE(suffixClash.inputs.TryPushBack(env.Pin("A#Out", "float")));
    REQUIRE(suffixClash.outputs.TryPushBack(env.Pin("A", "float")));
    const Guid suffixClashNode = doc.Add(PlumeNodeKind::Call, suffixClash);
    // 출력끼리 같은 이름은 여전히 거부한다.
    PlumeCallNodeProperties outputClash(objects);
    REQUIRE(outputClash.outputs.TryPushBack(env.Pin("A", "float")));
    REQUIRE(outputClash.outputs.TryPushBack(env.Pin("A", "float")));
    const Guid outputClashNode = doc.Add(PlumeNodeKind::Call, outputClash);
    // 사용자 코드는 입력·출력 같은 이름을 받지 않는다(호출만의 예외).
    PlumeCustomCodeNodeProperties code(objects);
    REQUIRE(code.inputs.TryPushBack(env.Pin("X", "float")));
    REQUIRE(code.outputs.TryPushBack(env.Pin("X", "float")));
    const Guid codeNode = doc.Add(PlumeNodeKind::CustomCode, code);
    REQUIRE(doc.ready);

    CheckPins(doc, sharedNode,
              {{"Position", In, PinOf(PlumeTypes::Position)},
               {"Scale", In, PinOf(PlumeTypes::Float)},
               {"Position#Out", Out, PinOf(PlumeTypes::Position)},
               {"Length", Out, PinOf(PlumeTypes::Float)}});
    nodegraph::PinList pins(env.allocator);
    REQUIRE(doc.Pins(sharedNode, pins));
    REQUIRE(pins.Size() == 4);
    CHECK(pins.View()[0].displayName == "Position");
    CHECK(pins.View()[2].displayName == "Position");
    CHECK(pins.View()[3].displayName == "Length");
    // 공개 helper가 핀 수집과 같은 키를 낸다(도구·시험이 간선 키를 짐작하지 않는다).
    for (usize index = 0; index < shared.outputs.Size(); ++index) {
        auto key =
            PlumeCallOutputPinKey(env.names, shared.inputs.View(), shared.outputs[index].name);
        REQUIRE(key);
        CHECK(key.Value() == pins.View()[2 + index].key);
    }

    auto none = PlumeCallOutputPinKey(env.names, shared.inputs.View(), Name());
    REQUIRE(!none);
    CHECK(none.Error() == ErrorCode::InvalidArgument);
    CheckRejected(doc, suffixClashNode);
    CheckRejected(doc, outputClashNode);
    CheckRejected(doc, codeNode);
}

// 변환 노드도 입력과 같은 이름의 출력은 키가 "<이름>#Out"이다(UE Convert의 `Vector3f` →
// `Vector3f` 성분 재배치 — PUD115). 접미 키가 입력과 겹치거나 출력끼리 같은 이름이면 거부다.
TEST(PlumeSchema_PinsConvertSharedName) {
    PlumeSchemaEnv env;
    REQUIRE(env.ready);
    PlumeSchemaDocument doc(env);
    Allocator& objects = env.objects.ObjectAllocator();

    PlumeConvertNodeProperties shared(objects);
    REQUIRE(shared.inputs.TryPushBack(env.Pin("Vector3f", "vec3")));
    REQUIRE(shared.outputs.TryPushBack(env.Pin("Vector3f", "vec3")));
    REQUIRE(shared.outputs.TryPushBack(env.Pin("X", "float")));
    const Guid sharedNode = doc.Add(PlumeNodeKind::Convert, shared);
    PlumeConvertNodeProperties suffixClash(objects);
    REQUIRE(suffixClash.inputs.TryPushBack(env.Pin("A", "float")));
    REQUIRE(suffixClash.inputs.TryPushBack(env.Pin("A#Out", "float")));
    REQUIRE(suffixClash.outputs.TryPushBack(env.Pin("A", "float")));
    const Guid suffixClashNode = doc.Add(PlumeNodeKind::Convert, suffixClash);
    PlumeConvertNodeProperties outputClash(objects);
    REQUIRE(outputClash.inputs.TryPushBack(env.Pin("V", "vec3")));
    REQUIRE(outputClash.outputs.TryPushBack(env.Pin("A", "float")));
    REQUIRE(outputClash.outputs.TryPushBack(env.Pin("A", "float")));
    const Guid outputClashNode = doc.Add(PlumeNodeKind::Convert, outputClash);
    REQUIRE(doc.ready);

    CheckPins(doc, sharedNode,
              {{"Vector3f", In, PinOf(PlumeTypes::Vec3)},
               {"Vector3f#Out", Out, PinOf(PlumeTypes::Vec3)},
               {"X", Out, PinOf(PlumeTypes::Float)}});
    nodegraph::PinList pins(env.allocator);
    REQUIRE(doc.Pins(sharedNode, pins));
    REQUIRE(pins.Size() == 3);
    CHECK(pins.View()[0].displayName == "Vector3f");
    CHECK(pins.View()[1].displayName == "Vector3f");
    CHECK(pins.View()[2].displayName == "X");
    CheckRejected(doc, suffixClashNode);
    CheckRejected(doc, outputClashNode);
}

} // namespace plume_schema_pins_tests_file

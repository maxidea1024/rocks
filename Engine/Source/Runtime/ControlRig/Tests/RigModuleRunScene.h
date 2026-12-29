#pragma once

#include "RigInstanceTestScene.h"

#include <Base/InitializerList.h>
#include <ControlRig/ControlRigModuleData.h>
#include <ControlRig/ControlRigModuleRig.h>
#include <ControlRig/RigConnections.h>

namespace rocks::rig_test {

// 손으로 만든 조립 rig와 그 인스턴스다. 에셋과 컴파일러를 거치지 않는다.
//
// 모듈 rig는 둘이다. limb는 이벤트마다 action을 부르고, quiet는 limb와 같고 이벤트만 없다. 둘 다
// 이런 것이 있다.
//   커넥터: base(기본), aim(선택), late(선택, 만든 뒤)
//   요소: 피벗 hip(base를 따른다), 컨트롤 foot(hip을 따르고 처음 값이 2), 피벗 eye(aim을 따른다)
//   변수: log(Float[]), speed(Float, 1), target(Element, 빈 값)
// 조립 rig에는 본 root와 변수 pace(Float, 5)가 있다.
struct RigModuleRunScene : RigScene {
    using Action = void (*)(RigModuleRunScene& scene, RigExecutionContext& context, int32 step);

    static constexpr uint32 NoModule = RigHierarchy::NoModule;

    enum : uint32 {
        Log,
        Speed,
        Target,
        VariablesPerModule
    };

    static constexpr RigNodePin ActionPins[] = {
        RigExecuteInputPin(),
        RigInputPin("Step", RigValueType::Int),
        RigExecuteOutputPin(),
    };

    static void Act(RigExecutionContext& context, const void*, Span<const RigValueView> inputs,
                    Span<const RigValueSlot>) noexcept {
        current->action(*current, context, inputs[0].Get<int32>());
    }

    RigModuleRunScene() noexcept
        : counting(allocator), nodes(allocator), own(allocator), limb(allocator), quiet(allocator),
          modules(allocator), rig(counting) {
        current = this;
        RegisterTestNodes(nodes);
        CHECK(nodes.Register(ExecutionNode("Test.Action", ActionPins, &Act), ModuleLease()));
        (void)own.Variable(Text("pace"), own.Number(5.0), true);
        for (RigTestTables* const tables : {&limb, &quiet}) {
            (void)tables->Variable(Text("log"), tables->NumberArray(), true);
            (void)tables->Variable(Text("speed"), tables->Number(1.0), true);
            (void)tables->Variable(Text("target"), tables->Element(RigElementKind::Bone, Name()),
                                   true);
        }

        (void)Bone("root", NoElement, At(10.0, 0.0, 0.0));
    }

    ~RigModuleRunScene() noexcept {
        current = nullptr;
    }

    // limb의 이벤트 하나가 step의 일을 한다.
    void On(RigEvent event, int32 step, Name name = Name()) noexcept {
        limb.Event(event, name);
        (void)limb.Call("Test.Action", limb.Constant(RigValueType::Int, step));
        (void)limb.Emit(RigOpcode::End);
    }

    // 모듈을 더하고 base를 target에 잇는다. 도는 차례로 더한다.
    uint32 AddModule(StringView name, StringView target, RigElementKind kind = RigElementKind::Bone,
                     bool isQuiet = false) noexcept {
        ControlRigModuleData module(allocator);
        module.name = Text(name);
        CHECK(modules.TryPushBack(Move(module)));
        const uint32 index = static_cast<uint32>(modules.Size()) - 1;
        CHECK(isQuiet_.TryPushBack(bool(isQuiet)));
        if (!target.IsEmpty()) {
            Connect(index, "base", target, kind);
        }

        return index;
    }

    void Connect(uint32 module, StringView connector, StringView target,
                 RigElementKind kind = RigElementKind::Bone,
                 bool isAfterConstruction = false) noexcept {
        const RigElementKey key{kind, Text(target)};
        CHECK(modules[module].connections.Add(Text(connector), Span<const RigElementKey>(&key, 1),
                                              isAfterConstruction));
    }

    void Give(uint32 module, double speed) noexcept {
        ControlRigModuleData::Value value(allocator);
        value.variable = Speed;
        CHECK(value.value.Resize(1));
        value.value.Values<double>()[0] = speed;
        CHECK(modules[module].values.TryPushBack(Move(value)));
    }

    // sourceModule이 NoModule이면 조립 rig의 변수다.
    void Receive(uint32 module, uint32 variable, uint32 sourceModule,
                 uint32 sourceVariable = 0) noexcept {
        CHECK(modules[module].bindings.TryPushBack(
            ControlRigModuleData::Binding{variable, sourceModule, sourceVariable}));
    }

    SharedPtr<const RigProgram> Link(RigTestTables& tables) noexcept {
        auto program = SharedPtr<RigProgram>::TryMake(allocator, allocator);
        CHECK(program && program.Value()->Link(tables.View(), nodes, names));
        return SharedPtr<const RigProgram>(Move(program.Value()));
    }

    // 모듈 rig의 자료다. 이름은 짧은 이름이다.
    SharedPtr<const ControlRigModuleRig> MakeRig(RigTestTables& tables) noexcept {
        auto made = SharedPtr<ControlRigModuleRig>::TryMake(allocator, allocator);
        CHECK(made);
        ControlRigModuleRig& out = *made.Value();
        out.program = Link(tables);
        for (const RigProgram::Variable& variable : out.program->Variables()) {
            CHECK(out.variables.TryPushBack(ControlRigModuleRig::Variable{
                variable.name, variable.type, variable.isArray, true, Name()}));
        }

        CHECK(out.connectors.TryPushBack({Text("base"), false, false, false}));
        CHECK(out.connectors.TryPushBack({Text("aim"), true, false, false}));
        CHECK(out.connectors.TryPushBack({Text("late"), !needsLate, false, true}));
        AddElement(out, RigElementKind::Pivot, "hip", RigElementKind::Connector, "base",
                   At(1.0, 2.0, 0.0));
        AddElement(out, RigElementKind::Control, "foot", RigElementKind::Pivot, "hip",
                   At(0.0, 0.0, 3.0));
        AddElement(out, RigElementKind::Pivot, "eye", RigElementKind::Connector, "aim",
                   At(0.0, 7.0, 0.0));
        CHECK(out.dependents.TryPushBack({1, 2}));
        CHECK(out.elements[0].tags.TryPushBack(Text("leg")));
        if (!metadataTarget.IsNone()) {
            ControlRigMetadata goal(allocator);
            goal.name = Text("goal");
            goal.type = RigValueType::Element;
            CHECK(goal.value.numbers.TryPushBack(static_cast<double>(RigElementKind::Control)));
            CHECK(goal.value.names.TryPushBack(Name(metadataTarget)));
            CHECK(out.elements[0].metadata.TryPushBack(Move(goal)));
        }

        ControlRigControl foot(allocator);
        foot.name = Text("foot");
        foot.type = RigControlType::Float;
        CHECK(foot.value.TryPushBack(2.0));
        CHECK(out.controls.TryPushBack(Move(foot)));
        return SharedPtr<const ControlRigModuleRig>(Move(made.Value()));
    }

    void AddElement(ControlRigModuleRig& out, RigElementKind kind, StringView name,
                    RigElementKind parentKind, StringView parentName,
                    const Transform3d& local) noexcept {
        ControlRigElement element(allocator);
        element.kind = kind;
        element.name = Text(name);
        element.transform = local;
        ControlRigParent parent;
        parent.kind = parentKind;
        parent.name = Text(parentName);
        CHECK(element.parents.TryPushBack(parent));
        CHECK(out.elements.TryPushBack(Move(element)));
    }

    Name Full(Name module, Name name) noexcept {
        const auto left = names.Acquire(module);
        const auto right = names.Acquire(name);
        StringBuilder<> text(allocator);
        CHECK(left && right &&
              text.TryAppendFormat("{}/{}", left.Value().View(), right.Value().View()));
        return Text(text.View());
    }

    // 적은 것으로 자료를 만든다. 뒤에 고치면 다시 부른다.
    void Load() noexcept {
        auto made = SharedPtr<ControlRigData>::TryMake(allocator, allocator);
        REQUIRE(made);
        ControlRigData& out = *made.Value();
        REQUIRE(out.hierarchy.CopyFrom(hierarchy));
        out.program = Link(own);
        const SharedPtr<const ControlRigModuleRig> rigs[] = {MakeRig(limb), MakeRig(quiet)};
        RigHierarchyBuilder adder(out.hierarchy);
        uint32 firstVariable = static_cast<uint32>(out.program->Variables().Size());
        for (uint32 index = 0; index < modules.Size(); ++index) {
            const ControlRigModuleData& source = modules[index];
            ControlRigModuleData module(allocator);
            module.name = source.name;
            module.entry = index;
            module.rig = rigs[isQuiet_[index] ? 1 : 0];
            for (const ControlRigElement& element : module.rig->elements) {
                CHECK(module.elementNames.TryPushBack(Full(module.name, element.name)));
            }

            for (const ControlRigModuleRig::Variable& variable : module.rig->variables) {
                CHECK(module.variableNames.TryPushBack(Full(module.name, variable.name)));
            }

            module.firstVariable = firstVariable;
            firstVariable += VariablesPerModule;
            CHECK(module.connections.CopyFrom(source.connections));
            for (const ControlRigModuleData::Value& value : source.values) {
                ControlRigModuleData::Value copy(allocator);
                copy.variable = value.variable;
                CHECK(copy.value.CopyFrom(value.value));
                CHECK(module.values.TryPushBack(Move(copy)));
            }

            CHECK(module.bindings.TryAppend(source.bindings.View()));
            CHECK(adder.AddModule(module.name, NoModule));
            CHECK(out.modules.TryPushBack(Move(module)));
        }

        data = Move(made.Value());
    }

    void Start() noexcept {
        Load();
        CHECK(rig.Bind(data, bones));
    }

    static RigExecuteInput Input() noexcept {
        RigExecuteInput input;
        input.deltaSeconds = 0.25;
        input.maxInstructions = 10000;
        return input;
    }

    RigExecuteResult Run(RigEvent event = RigEvent::Forward) noexcept {
        return rig.Execute(event, Input());
    }

    uint32 Find(RigElementKind kind, StringView name) noexcept {
        return rig.Hierarchy().Find(RigElementKey{kind, Text(name)});
    }

    RigValueSlot VariableOf(uint32 module, uint32 variable) noexcept {
        return rig.Variable(module == NoModule ? variable
                                               : data->modules[module].firstVariable + variable);
    }

    double SpeedOf(uint32 module) noexcept {
        return VariableOf(module, Speed).Get<double>();
    }

    double& Pace() noexcept {
        return VariableOf(NoModule, 0).Get<double>();
    }

    // action이 부른 차례를 적는다. 모듈 하나에 한 자리다.
    void Note(int32 value) noexcept {
        calls = calls * 10 + value;
    }

    int64 TakeCalls() noexcept {
        const int64 taken = calls;
        calls = 0;
        return taken;
    }

    static inline RigModuleRunScene* current = nullptr;

    // 인스턴스만 쓰는 할당기다.
    test::NFailAllocator counting;
    RigNodeRegistry nodes;
    RigTestTables own;
    RigTestTables limb;
    RigTestTables quiet;
    // 이름, 이음, 값, 받는 변수만 적는다. 나머지는 Load가 채운다.
    Array<ControlRigModuleData> modules;
    SharedPtr<const ControlRigData> data;
    SharedPtr<const ControlRigBones> bones;
    ControlRigInstance rig;
    Action action = [](RigModuleRunScene&, RigExecutionContext&, int32) noexcept {};
    // 비어 있지 않으면 hip의 메타데이터 goal이 이 컨트롤을 가리킨다. Load보다 먼저 정한다.
    Name metadataTarget;
    // 참이면 late를 꼭 이어야 한다. Load보다 먼저 정한다.
    bool needsLate = false;
    int64 calls = 0;
    int32 mode = 0;

private:
    Array<bool> isQuiet_{allocator};
};

} // namespace rocks::rig_test

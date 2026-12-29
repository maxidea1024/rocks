// Sparks가 ControlRigComponent를 쓰는 시험이다(Docs/Design/ControlRig 12.6절). 확인은 Sparks가
// 하고, 여기서는 모두 했고 모두 맞았는지와 C++에서 본 결과를 확인한다.
#include "ControlRigComponentScene.h"

#include <ControlRig/RigElementKind.generated.h>
#include <ControlRigAnimation/ControlRigLinkDirection.generated.h>
#include <ControlRigAnimation/ControlRigLinkSpace.generated.h>
#include <ControlRigAnimation/ControlRigLinkState.generated.h>
#include <ControlRigAnimation/ControlRigScriptLink.generated.h>
#include <ControlRigAnimation/ControlRigScriptMeshLink.generated.h>
#include <ControlRigAnimation/ControlRigSpace.generated.h>
#include <ScriptRuntime/Tests/NamedProgramTestSupport.h>
#include <ScriptWorld/ScriptSession.h>
#include <ScriptWorld/ScriptWorldModule.h>
#include <ScriptWorld/ScriptWorldSubsystem.h>
#include <ScriptWorld/Tests/ScriptWorldTestSupport.h>

#include <Base/InitializerList.h>

namespace rocks::test {
namespace control_rig_component_script_tests_file {

using namespace control_rig_component_fixture;
using script_runtime::FailWith;
using script_runtime::NamedProgram;
using script_runtime::NamedTypeId;

// 이 컴포넌트를 쓰는 Sparks에 보이는 것이다. 생성한 schema와 같고 쓰지 않는 멤버만 뺐다.
constexpr StringView Schema =
    R"({ "format": 1, "package": "Rocks", "module": "Fixture", "types": [
{ "name": "Error", "id": "53524553000000000000000000000001", "kind": "enum", "cases": [ "NotFound", "InvalidArgument", "LoadFailed", "SpawnFailed", "NotAuthority", "AlreadyTraveling", "ModuleUnloading", "Unsupported", "Busy", "Failed" ] },
{ "name": "Actor", "id": @{Actor}, "kind": "object", "scriptExtensible": true },
{ "name": "Component", "id": @{Component}, "kind": "object" },
{ "name": "SceneComponent", "id": @{SceneComponent}, "kind": "object", "base": "Component" },
{ "name": "RigElementKind", "id": @{RigElementKind}, "kind": "enum", "cases": ["Bone", "Pivot", "Control", "Curve"] },
{ "name": "ControlRigSpace", "id": @{ControlRigSpace}, "kind": "enum", "cases": ["World", "Actor", "Component", "Parent"] },
{ "name": "ControlRigLinkDirection", "id": @{ControlRigLinkDirection}, "kind": "enum", "cases": ["Input", "Output"] },
{ "name": "ControlRigLinkSpace", "id": @{ControlRigLinkSpace}, "kind": "enum", "cases": ["World", "Component"] },
{ "name": "ControlRigLinkState", "id": @{ControlRigLinkState}, "kind": "enum", "cases": ["Linked", "NotReady", "WaitingForActor", "MissingComponent", "MissingInstance", "MissingElement", "WrongElementKind", "Replaced", "OwnComponent", "CarriesTheRig", "NotMovable", "NotSkeletalMesh", "WaitingForMesh", "MissingBone", "NothingInCommon", "PosedByAnother", "FollowsAnotherMesh", "ReadsOwnPose", "AttachedToBone", "Simulating", "MovedByServer", "UnusableTransform"] },
{ "name": "ControlRigScriptLink", "id": @{ControlRigScriptLink}, "kind": "struct", "fields": [
  { "name": "OtherActor", "id": @{ControlRigScriptLink.actor}, "type": "Actor?", "access": "readWrite" },
  { "name": "ComponentName", "id": @{ControlRigScriptLink.componentName}, "type": "string", "access": "readWrite" },
  { "name": "Bone", "id": @{ControlRigScriptLink.bone}, "type": "string", "access": "readWrite" },
  { "name": "Instance", "id": @{ControlRigScriptLink.instance}, "type": "int32", "access": "readWrite" },
  { "name": "ElementKind", "id": @{ControlRigScriptLink.elementKind}, "type": "RigElementKind", "access": "readWrite" },
  { "name": "Element", "id": @{ControlRigScriptLink.element}, "type": "string", "access": "readWrite" },
  { "name": "Direction", "id": @{ControlRigScriptLink.direction}, "type": "ControlRigLinkDirection", "access": "readWrite" },
  { "name": "Space", "id": @{ControlRigScriptLink.space}, "type": "ControlRigLinkSpace", "access": "readWrite" },
  { "name": "Offset", "id": @{ControlRigScriptLink.offset}, "type": "Transform", "access": "readWrite" },
  { "name": "Weight", "id": @{ControlRigScriptLink.weight}, "type": "float32", "access": "readWrite" } ] },
{ "name": "ControlRigScriptMeshLink", "id": @{ControlRigScriptMeshLink}, "kind": "struct", "fields": [
  { "name": "OtherActor", "id": @{ControlRigScriptMeshLink.actor}, "type": "Actor?", "access": "readWrite" },
  { "name": "ComponentName", "id": @{ControlRigScriptMeshLink.componentName}, "type": "string", "access": "readWrite" },
  { "name": "Direction", "id": @{ControlRigScriptMeshLink.direction}, "type": "ControlRigLinkDirection", "access": "readWrite" },
  { "name": "Space", "id": @{ControlRigScriptMeshLink.space}, "type": "ControlRigLinkSpace", "access": "readWrite" },
  { "name": "LinksCurves", "id": @{ControlRigScriptMeshLink.linksCurves}, "type": "bool", "access": "readWrite" } ] },
{ "name": "ControlRigComponent", "id": @{ControlRigComponent}, "kind": "object", "base": "SceneComponent", "events": [
  { "name": "SolveFinished", "id": @{ControlRigComponent.solveFinished}, "parameters": [ { "name": "component", "type": "ControlRigComponent?" } ] } ], "functions": [
  { "name": "SetControlBool", "id": @{ControlRigComponent:ScriptSetControlBool}, "parameters": [{"name": "name", "type": "string"}, {"name": "value", "type": "bool"}], "returns": "Result<void>" },
  { "name": "ControlBool", "id": @{ControlRigComponent:ScriptControlBool}, "parameters": [{"name": "name", "type": "string"}], "returns": "bool?", "pure": true },
  { "name": "SetControlInt", "id": @{ControlRigComponent:ScriptSetControlInt}, "parameters": [{"name": "name", "type": "string"}, {"name": "value", "type": "int32"}], "returns": "Result<void>" },
  { "name": "ControlInt", "id": @{ControlRigComponent:ScriptControlInt}, "parameters": [{"name": "name", "type": "string"}], "returns": "int32?", "pure": true },
  { "name": "SetControlFloat", "id": @{ControlRigComponent:ScriptSetControlFloat}, "parameters": [{"name": "name", "type": "string"}, {"name": "value", "type": "float64"}], "returns": "Result<void>" },
  { "name": "ControlFloat", "id": @{ControlRigComponent:ScriptControlFloat}, "parameters": [{"name": "name", "type": "string"}], "returns": "float64?", "pure": true },
  { "name": "SetControlVec2", "id": @{ControlRigComponent:ScriptSetControlVec2}, "parameters": [{"name": "name", "type": "string"}, {"name": "value", "type": "vec2"}], "returns": "Result<void>" },
  { "name": "ControlVec2", "id": @{ControlRigComponent:ScriptControlVec2}, "parameters": [{"name": "name", "type": "string"}], "returns": "vec2?", "pure": true },
  { "name": "SetControlPosition", "id": @{ControlRigComponent:ScriptSetControlPosition}, "parameters": [{"name": "name", "type": "string"}, {"name": "value", "type": "vec3"}], "returns": "Result<void>" },
  { "name": "ControlPosition", "id": @{ControlRigComponent:ScriptControlPosition}, "parameters": [{"name": "name", "type": "string"}], "returns": "vec3?", "pure": true },
  { "name": "SetControlScale", "id": @{ControlRigComponent:ScriptSetControlScale}, "parameters": [{"name": "name", "type": "string"}, {"name": "value", "type": "vec3"}], "returns": "Result<void>" },
  { "name": "ControlScale", "id": @{ControlRigComponent:ScriptControlScale}, "parameters": [{"name": "name", "type": "string"}], "returns": "vec3?", "pure": true },
  { "name": "SetControlRotator", "id": @{ControlRigComponent:ScriptSetControlRotator}, "parameters": [{"name": "name", "type": "string"}, {"name": "value", "type": "Rotator"}], "returns": "Result<void>" },
  { "name": "ControlRotator", "id": @{ControlRigComponent:ScriptControlRotator}, "parameters": [{"name": "name", "type": "string"}], "returns": "Rotator?", "pure": true },
  { "name": "SetControlTransform", "id": @{ControlRigComponent:ScriptSetControlTransform}, "parameters": [{"name": "name", "type": "string"}, {"name": "value", "type": "Transform"}], "returns": "Result<void>" },
  { "name": "ControlTransform", "id": @{ControlRigComponent:ScriptControlTransform}, "parameters": [{"name": "name", "type": "string"}], "returns": "Transform?", "pure": true },
  { "name": "SetVariableBool", "id": @{ControlRigComponent:ScriptSetVariableBool}, "parameters": [{"name": "name", "type": "string"}, {"name": "value", "type": "bool"}], "returns": "Result<void>" },
  { "name": "VariableBool", "id": @{ControlRigComponent:ScriptVariableBool}, "parameters": [{"name": "name", "type": "string"}], "returns": "bool?", "pure": true },
  { "name": "SetVariableInt", "id": @{ControlRigComponent:ScriptSetVariableInt}, "parameters": [{"name": "name", "type": "string"}, {"name": "value", "type": "int32"}], "returns": "Result<void>" },
  { "name": "VariableInt", "id": @{ControlRigComponent:ScriptVariableInt}, "parameters": [{"name": "name", "type": "string"}], "returns": "int32?", "pure": true },
  { "name": "SetVariableFloat", "id": @{ControlRigComponent:ScriptSetVariableFloat}, "parameters": [{"name": "name", "type": "string"}, {"name": "value", "type": "float64"}], "returns": "Result<void>" },
  { "name": "VariableFloat", "id": @{ControlRigComponent:ScriptVariableFloat}, "parameters": [{"name": "name", "type": "string"}], "returns": "float64?", "pure": true },
  { "name": "SetVariableName", "id": @{ControlRigComponent:ScriptSetVariableName}, "parameters": [{"name": "name", "type": "string"}, {"name": "value", "type": "string"}], "returns": "Result<void>" },
  { "name": "VariableName", "id": @{ControlRigComponent:ScriptVariableName}, "parameters": [{"name": "name", "type": "string"}], "returns": "string?", "pure": true },
  { "name": "SetVariableVec2", "id": @{ControlRigComponent:ScriptSetVariableVec2}, "parameters": [{"name": "name", "type": "string"}, {"name": "value", "type": "vec2"}], "returns": "Result<void>" },
  { "name": "VariableVec2", "id": @{ControlRigComponent:ScriptVariableVec2}, "parameters": [{"name": "name", "type": "string"}], "returns": "vec2?", "pure": true },
  { "name": "SetVariableVec3", "id": @{ControlRigComponent:ScriptSetVariableVec3}, "parameters": [{"name": "name", "type": "string"}, {"name": "value", "type": "vec3"}], "returns": "Result<void>" },
  { "name": "VariableVec3", "id": @{ControlRigComponent:ScriptVariableVec3}, "parameters": [{"name": "name", "type": "string"}], "returns": "vec3?", "pure": true },
  { "name": "SetVariableRotator", "id": @{ControlRigComponent:ScriptSetVariableRotator}, "parameters": [{"name": "name", "type": "string"}, {"name": "value", "type": "Rotator"}], "returns": "Result<void>" },
  { "name": "VariableRotator", "id": @{ControlRigComponent:ScriptVariableRotator}, "parameters": [{"name": "name", "type": "string"}], "returns": "Rotator?", "pure": true },
  { "name": "SetVariableTransform", "id": @{ControlRigComponent:ScriptSetVariableTransform}, "parameters": [{"name": "name", "type": "string"}, {"name": "value", "type": "Transform"}], "returns": "Result<void>" },
  { "name": "VariableTransform", "id": @{ControlRigComponent:ScriptVariableTransform}, "parameters": [{"name": "name", "type": "string"}], "returns": "Transform?", "pure": true },
  { "name": "ElementTransform", "id": @{ControlRigComponent:ScriptElementTransform}, "parameters": [{"name": "kind", "type": "RigElementKind"}, {"name": "name", "type": "string"}, {"name": "space", "type": "ControlRigSpace"}], "returns": "Transform?", "pure": true },
  { "name": "SetElementTransform", "id": @{ControlRigComponent:ScriptSetElementTransform}, "parameters": [{"name": "kind", "type": "RigElementKind"}, {"name": "name", "type": "string"}, {"name": "transform", "type": "Transform"}, {"name": "space", "type": "ControlRigSpace"}, {"name": "weight", "type": "float32"}], "returns": "Result<void>" },
  { "name": "ExecuteRigEvent", "id": @{ControlRigComponent:ScriptExecute}, "parameters": [{"name": "name", "type": "string"}, {"name": "seconds", "type": "float64"}], "returns": "Result<void>" },
  { "name": "UpdateRig", "id": @{ControlRigComponent:Update}, "parameters": [{"name": "seconds", "type": "float64"}], "returns": "Result<void>" },
  { "name": "AddLink", "id": @{ControlRigComponent:ScriptAddLink}, "parameters": [{"name": "link", "type": "ControlRigScriptLink"}], "returns": "Result<uint32>" },
  { "name": "AddMeshLink", "id": @{ControlRigComponent:ScriptAddMeshLink}, "parameters": [{"name": "link", "type": "ControlRigScriptMeshLink"}], "returns": "Result<uint32>" },
  { "name": "RemoveLink", "id": @{ControlRigComponent:RemoveLink}, "parameters": [{"name": "index", "type": "uint32"}], "returns": "Result<void>" },
  { "name": "SetLinkWeight", "id": @{ControlRigComponent:SetLinkWeight}, "parameters": [{"name": "index", "type": "uint32"}, {"name": "weight", "type": "float32"}], "returns": "Result<void>" },
  { "name": "LinkState", "id": @{ControlRigComponent:LinkState}, "parameters": [{"name": "index", "type": "uint32"}], "returns": "ControlRigLinkState", "pure": true },
  { "name": "MeshLinkState", "id": @{ControlRigComponent:MeshLinkState}, "parameters": [{"name": "index", "type": "uint32"}], "returns": "ControlRigLinkState", "pure": true } ] }
] })";

constexpr StringView Program =
    R"spark(class Operator : Actor {
    var Source: ControlRigComponent? = null;
    var Checks: int32 = 0;
    // 처음 틀린 확인의 번호다. 0이면 모두 맞았다.
    var Failed: int32 = 0;
    var Solves: int32 = 0;

    fn Expect(ok: bool) {
        Checks = Checks + 1;
        if (!ok && Failed == 0) {
            Failed = Checks;
        }
    }

    // 실수는 ==로 견줄 수 없다.
    fn Is(value: float64, expected: float64): bool {
        return value >= expected && value <= expected;
    }

    fn Height(place: Transform?): float64 {
        let known = place ?? return -1.0;
        return known.Location.Z;
    }

    on Start() {
        let rig = Source ?? return;
        // 이름은 대소문자를 가리지 않는다.
        Expect(rig.SetControlFloat("DIAL", 4.0).Error == null);
        Expect(Is(rig.ControlFloat("dial") ?? 0.0, 4.0));
        Expect(rig.SetControlBool("dial", true).Error != null && rig.ControlBool("dial") == null);
        Expect(rig.SetControlFloat("NeverHeard", 1.0).Error == Error.NotFound);
        let hook = Transform(Location: vec3(1.0, 2.0, 3.0));
        Expect(rig.SetControlTransform("hook", hook).Error == null);
        Expect(Is(Height(rig.ControlTransform("hook")), 3.0));

        Expect(rig.SetVariableFloat("speed", 6.0).Error == null);
        Expect(Is(rig.VariableFloat("speed") ?? 0.0, 6.0));
        Expect(rig.SetVariableName("label", "Left").Error == null);
        Expect((rig.VariableName("label") ?? "") == "Left");
        Expect(rig.VariableInt("speed") == null && rig.VariableFloat("hidden") == null);

        Expect(rig.ExecuteRigEvent("Lift", 0.0).Error == null);
        Expect(rig.ExecuteRigEvent("Nothing", 0.0).Error == Error.NotFound);
        Expect(Is(Height(rig.ElementTransform(RigElementKind.Bone, "arm",
                                              ControlRigSpace.Component)), 10.0));
        let raised = Transform(Location: vec3(0.0, 0.0, 30.0));
        Expect(rig.SetElementTransform(RigElementKind.Bone, "arm", raised,
                                       ControlRigSpace.Component, 0.5).Error == null);
        Expect(Is(Height(rig.ElementTransform(RigElementKind.Bone, "arm",
                                              ControlRigSpace.Component)), 20.0));

        let link = ControlRigScriptLink(ComponentName: "Part", ElementKind: RigElementKind.Control,
                                        Element: "hook");
        let added = rig.AddLink(link);
        Expect((added.Value ?? 9) == 0);
        // 재생하는 동안 더한 것은 바로 찾는다.
        Expect(rig.LinkState(0) == ControlRigLinkState.Linked);
        let mesh = ControlRigScriptMeshLink(ComponentName: "Part");
        Expect((rig.AddMeshLink(mesh).Value ?? 9) == 0);
        Expect((rig.AddLink(ControlRigScriptLink(Element: "gone")).Value ?? 9) == 1);
        Expect(rig.SetLinkWeight(1, 0.5).Error == null && rig.SetLinkWeight(2, 0.5).Error != null);
        Expect(rig.RemoveLink(1).Error == null && rig.RemoveLink(1).Error != null);
    }

    on Source.SolveFinished(component: ControlRigComponent?) {
        Solves = Solves + 1;
        let rig = component ?? return;
        if (Solves == 2) {
            Expect(rig.LinkState(0) == ControlRigLinkState.Linked);
            Expect(rig.MeshLinkState(0) == ControlRigLinkState.NotSkeletalMesh);
        }
    }
}
)spark";

constexpr StringView Names[] = {"Operator", "Operator.Source", "Operator.Checks", "Operator.Failed",
                                "Operator.Solves"};

constexpr int32 Lift = 1;

// 컨트롤 dial과 hook, 변수 speed·label·hidden, 이벤트 Lift가 있는 rig와 프로그램을 붙인 World다.
struct ScriptedScene : ComponentScene {
    ScriptedScene() noexcept : session(allocator) {
        const uint32 arm = Bone("arm", NoElement, At(0.0, 0.0, 0.0));
        (void)Control("dial", NoElement, RigControlType::Float);
        (void)Control("hook", NoElement, RigControlType::Transform);
        (void)tables.Variable(Text("speed"), tables.Number(1.0), true);
        (void)tables.Variable(Text("hidden"), tables.Number(1.0), false);
        (void)tables.Variable(Text("label"), tables.NameConstant(Text("Right")), true);
        On(RigEvent::Named, Lift, Text("Lift"));
        CHECK(arm == 0);
        action = [](ComponentScene&, RigExecutionContext& context, int32) noexcept {
            CHECK(context.Hierarchy().SetTransform(0, At(0.0, 0.0, 10.0), RigSpace::Global));
        };
        ready = Prepare();
    }

    ~ScriptedScene() {
        if (world) {
            CHECK(world->Shutdown());
            if (session.BoundWorld() == world.Get()) {
                CHECK(session.EndWorld(*world));
            }

            world.Reset();
        }
    }

    // className의 Actor를 만들고 Source에 rig를 준다.
    ObjectHandle Spawn(StringView className, StringView source) noexcept {
        const auto made = world->SpawnActorDeferred(program.ClassId(className));
        FieldValue value(allocator);
        value.kind = ValueKind::WeakObjectReference;
        value.reference = component;
        const bool isStarted =
            made &&
            script_runtime::SetFieldValue(world->Objects(), world->Access(), made.Value(),
                                          program.IdOf(source), value) &&
            world->FinishSpawning(made.Value());
        CHECK(isStarted);
        return isStarted ? made.Value() : ObjectHandle{};
    }

    bool FieldIs(ObjectHandle object, StringView name, int64 expected) noexcept {
        return script_runtime::IntFieldIs(world->Objects(), world->Access(), allocator, object,
                                          program.IdOf(name), expected);
    }

    NamedProgram program{Program, Names};
    script_runtime::Compiled compiled{allocator};
    ScriptSession session;
    bool ready = false;

private:
    bool Prepare() noexcept {
        if (!RegisterScriptWorldTypes(modules)) {
            return FailWith("register", "types");
        }

        const NamedTypeId named[] = {
            {"RigElementKind", TypeIdOf<RigElementKind>()},
            {"ControlRigSpace", TypeIdOf<ControlRigSpace>()},
            {"ControlRigLinkDirection", TypeIdOf<ControlRigLinkDirection>()},
            {"ControlRigLinkSpace", TypeIdOf<ControlRigLinkSpace>()},
            {"ControlRigLinkState", TypeIdOf<ControlRigLinkState>()},
            {"ControlRigScriptLink", TypeIdOf<ControlRigScriptLink>()},
            {"ControlRigScriptMeshLink", TypeIdOf<ControlRigScriptMeshLink>()}};
        const sparks::BytecodeModule* const module =
            script_runtime::CompileProgram(types, allocator, compiled, program, Schema, named);
        StringBuilder<256> reason(allocator);
        if (module == nullptr || !session.AddModule(*module, reason)) {
            return FailWith("module", reason.View());
        }

        const WorldSubsystemType subsystems[] = {ControlRigDriverSubsystem::Type(),
                                                 ScriptWorldSubsystem::Type()};
        return Start(WorldKind::Game, [&](WorldDesc& desc) noexcept {
            desc.subsystems = Span<const WorldSubsystemType>(subsystems);
            desc.outerSubsystems = {&script_world::FindSession, &session};
        });
    }
};

TEST(ControlRigComponentScript_ValuesElementsAndLinks) {
    ScriptedScene scene;
    REQUIRE(scene.ready);
    const ObjectHandle part = scene.AddPart(scene.actor, "Part");
    scene.Step();
    const ObjectHandle user = scene.Spawn("Operator", "Operator.Source");
    scene.Step(4);
    CHECK(scene.FieldIs(user, "Operator.Failed", 0));
    CHECK(scene.FieldIs(user, "Operator.Checks", 24));
    // 스크립트가 준 값과 이은 것은 C++에서 준 것과 같다.
    CHECK(scene.Place(part).translation == Vec3d(1.0, 2.0, 3.0));
    scene.With([&](ControlRigComponent& rig) noexcept {
        REQUIRE((rig.Links().Size() == 1 && rig.MeshLinks().Size() == 1));
        const ControlRigLink& link = rig.Links()[0];
        CHECK((!link.usesOtherActor && link.bone.IsNone() && link.instance == -1));
        CHECK((link.componentName == scene.Text("Part") && link.weight == 1.0f));
        CHECK(rig.MeshLinks()[0].linksCurves);
    });
    // 틀린 이름은 pool에 넣지 않는다.
    CHECK(!scene.names.TryFind("NeverHeard"));
}

// 스크립트가 부르는 함수를 모두 부른다. 준 값을 그대로 읽는다.
TEST(ControlRigComponentScript_EveryValueType) {
    constexpr RigControlType Types[] = {RigControlType::Bool,     RigControlType::Int,
                                        RigControlType::Float,    RigControlType::Vec2,
                                        RigControlType::Position, RigControlType::Scale,
                                        RigControlType::Rotator,  RigControlType::Transform};
    constexpr StringView Controls[] = {"bool",     "int",   "float",   "vec2",
                                       "position", "scale", "rotator", "transform"};
    ComponentScene scene;
    for (usize index = 0; index < 8; ++index) {
        (void)scene.Control(Controls[index], NoElement, Types[index]);
    }

    const auto variable = [&](StringView name, RigOperand initial) noexcept {
        (void)scene.tables.Variable(scene.Text(name), initial, true);
    };
    variable("bool", scene.tables.Constant(RigValueType::Bool, 0));
    variable("int", scene.tables.Constant(RigValueType::Int, 0));
    variable("float", scene.tables.Number(0.0));
    variable("name", scene.tables.NameConstant(Name()));
    variable("vec2", scene.tables.Constant(RigValueType::Vec2, 0.0, 0.0));
    variable("vec3", scene.tables.Constant(RigValueType::Vec3, 0.0, 0.0, 0.0));
    variable("rotator", scene.tables.Constant(RigValueType::Rotator, 0.0, 0.0, 0.0));
    variable("transform", scene.tables.Constant(RigValueType::Transform, 0.0, 0.0, 0.0, 1.0, 0.0,
                                                0.0, 0.0, 1.0, 1.0, 1.0));
    variable("color", scene.tables.Constant(RigValueType::Color, 0.0, 0.0, 0.0, 0.0));
    REQUIRE(scene.Start());
    const Vec2d flat(1.0, 2.0);
    const Vec3d place(1.0, 2.0, 3.0);
    const Rotator<double> turn(10.0, 20.0, 30.0);
    const Transform whole(turn.ToQuaternion(), place, Vec3d(1.0, 1.0, 2.0));
    const LinearColor color(0.25f, 0.5f, 0.75f, 1.0f);
    // 만들기 전에는 읽을 컨트롤이 없다.
    scene.With([](const ControlRigComponent& rig) noexcept {
        CHECK((!rig.ScriptControlBool("bool") && !rig.ScriptControlTransform("transform")));
        CHECK(!rig.ScriptElementTransform(RigElementKind::Control, "transform",
                                          ControlRigSpace::Component));
    });
    scene.Step();
    scene.With([&](ControlRigComponent& rig) noexcept {
        CHECK((rig.ScriptSetControlBool("bool", true) && rig.ScriptSetControlInt("int", -3)));
        CHECK((rig.ScriptSetControlFloat("float", 0.5) && rig.ScriptSetControlVec2("vec2", flat)));
        CHECK((rig.ScriptSetControlPosition("position", place) &&
               rig.ScriptSetControlScale("scale", place)));
        CHECK((rig.ScriptSetControlRotator("rotator", turn) &&
               rig.ScriptSetControlTransform("transform", whole)));
        CHECK((*rig.ScriptControlBool("bool") && *rig.ScriptControlInt("int") == -3));
        CHECK((*rig.ScriptControlFloat("float") == 0.5 && *rig.ScriptControlVec2("vec2") == flat));
        CHECK((*rig.ScriptControlPosition("position") == place &&
               *rig.ScriptControlScale("scale") == place));
        const auto rotator = rig.ScriptControlRotator("rotator");
        CHECK((rotator && rotator->pitch == 10.0 && rotator->yaw == 20.0 && rotator->roll == 30.0));
        const auto transform = rig.ScriptControlTransform("transform");
        CHECK((transform && NearTransform(transform->ToTransform3d(), whole.ToTransform3d())));
        // 종류가 다르거나 없는 것이다.
        CHECK((!rig.ScriptControlFloat("bool") && !rig.ScriptControlInt("nowhere")));
        CHECK(rig.ScriptSetControlInt("", 1).Error() == ErrorCode::NotFound);
        Transform broken = whole;
        broken.rotation = Quatd(0.0, 0.0, 0.0, 0.0);
        CHECK(!rig.ScriptSetControlTransform("transform", broken));

        CHECK((rig.ScriptSetVariableBool("bool", true) && rig.ScriptSetVariableInt("int", -3)));
        CHECK((rig.ScriptSetVariableFloat("float", 0.5) &&
               rig.ScriptSetVariableName("name", "Left")));
        CHECK(
            (rig.ScriptSetVariableVec2("vec2", flat) && rig.ScriptSetVariableVec3("vec3", place)));
        CHECK((rig.ScriptSetVariableRotator("rotator", turn) &&
               rig.ScriptSetVariableTransform("transform", whole) &&
               rig.ScriptSetVariableColor("color", color)));
        CHECK((*rig.ScriptVariableBool("bool") && *rig.ScriptVariableInt("int") == -3));
        CHECK((*rig.ScriptVariableFloat("float") == 0.5 &&
               rig.ScriptVariableName("name")->View() == "Left"));
        CHECK(
            (*rig.ScriptVariableVec2("vec2") == flat && *rig.ScriptVariableVec3("vec3") == place));
        const auto turned = rig.ScriptVariableRotator("rotator");
        CHECK((turned && turned->pitch == 10.0 && turned->yaw == 20.0 && turned->roll == 30.0));
        const auto moved = rig.ScriptVariableTransform("transform");
        CHECK((moved && NearTransform(moved->ToTransform3d(), whole.ToTransform3d())));
        CHECK(*rig.ScriptVariableColor("color") == color);
        CHECK(rig.ScriptSetVariableName("name", ""));
        CHECK(rig.ScriptVariableName("name")->View().IsEmpty());
        CHECK((!rig.ScriptVariableInt("float") && !rig.ScriptVariableInt("nowhere")));
        CHECK(!rig.ScriptSetVariableInt("float", 1));
    });
}

} // namespace control_rig_component_script_tests_file
} // namespace rocks::test

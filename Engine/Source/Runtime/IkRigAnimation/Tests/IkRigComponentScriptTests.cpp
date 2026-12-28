// Sparks가 IkRigComponent에 목표를 주는 시험이다(Docs/Design/IkRig 5.3·5.5절). 확인은 Sparks가
// 하고, 여기서는 모두 했고 모두 맞았는지와 C++에서 본 목표를 확인한다.
#include "IkRigComponentTestScene.h"

#include <IkRig/IkGoalSpace.generated.h>
#include <IkRigAnimation/IkGoalScriptValue.generated.h>
#include <Object/PropertyPath.h>
#include <ScriptRuntime/Tests/NamedProgramTestSupport.h>
#include <ScriptWorld/ScriptSession.h>
#include <ScriptWorld/ScriptWorldModule.h>
#include <ScriptWorld/ScriptWorldSubsystem.h>
#include <ScriptWorld/Tests/ScriptWorldTestSupport.h>

namespace ik_rig_component_script_tests {
namespace {

using namespace rocks;
using rocks::test::script_runtime::FailWith;
using rocks::test::script_runtime::NamedProgram;
using rocks::test::script_runtime::NamedTypeId;

constexpr double FrameSeconds = 1.0 / 60.0;
// 스크립트의 on Start가 돌고 끝나는 frame 수다.
constexpr int StartFrames = 2;

// 목표를 주는 Sparks에 보이는 것이다. 생성한 schema와 같고 쓰지 않는 멤버만 뺐다.
constexpr StringView Schema =
    R"({ "format": 1, "package": "Rocks", "module": "Fixture", "types": [
{ "name": "Error", "id": "53524553000000000000000000000001", "kind": "enum", "cases": [ "NotFound", "InvalidArgument", "LoadFailed", "SpawnFailed", "NotAuthority", "AlreadyTraveling", "ModuleUnloading", "Unsupported", "Busy", "Failed" ] },
{ "name": "Actor", "id": @{Actor}, "kind": "object", "scriptExtensible": true },
{ "name": "Component", "id": @{Component}, "kind": "object" },
{ "name": "SkeletalMeshComponent", "id": @{SkeletalMeshComponent}, "kind": "object", "base": "Component" },
{ "name": "IkGoalSpace", "id": @{IkGoalSpace}, "kind": "enum", "cases": ["Component", "Additive", "World"] },
{ "name": "IkGoal", "id": @{IkGoal}, "kind": "struct", "fields": [
  { "name": "Name", "id": @{IkGoal.name}, "type": "string", "access": "readWrite" },
  { "name": "Position", "id": @{IkGoal.position}, "type": "vec3", "access": "readWrite" },
  { "name": "Rotation", "id": @{IkGoal.rotation}, "type": "quat", "access": "readWrite" },
  { "name": "PositionSpace", "id": @{IkGoal.positionSpace}, "type": "IkGoalSpace", "access": "readWrite" },
  { "name": "RotationSpace", "id": @{IkGoal.rotationSpace}, "type": "IkGoalSpace", "access": "readWrite" },
  { "name": "PositionAlpha", "id": @{IkGoal.positionAlpha}, "type": "float32", "access": "readWrite" },
  { "name": "RotationAlpha", "id": @{IkGoal.rotationAlpha}, "type": "float32", "access": "readWrite" },
  { "name": "SourceBone", "id": @{IkGoal.sourceBone}, "type": "string", "access": "readWrite" },
  { "name": "IsEnabled", "id": @{IkGoal.isEnabled}, "type": "bool", "access": "readWrite" } ] },
{ "name": "IkRigComponent", "id": @{IkRigComponent}, "kind": "object", "base": "Component", "functions": [
  { "name": "ClearGoals", "id": @{IkRigComponent:ClearGoals} },
  { "name": "SetTargetMesh", "id": @{IkRigComponent:SetTargetMesh}, "parameters": [{"name": "mesh", "type": "SkeletalMeshComponent?"}] },
  { "name": "SetDrawsGoals", "id": @{IkRigComponent:SetDrawsGoals}, "parameters": [{"name": "draws", "type": "bool"}] },
  { "name": "SetGoal", "id": @{IkRigComponent:ScriptSetGoal}, "parameters": [{"name": "goal", "type": "IkGoal"}], "returns": "Result<void>" },
  { "name": "ClearGoal", "id": @{IkRigComponent:ScriptClearGoal}, "parameters": [{"name": "name", "type": "string"}], "returns": "bool" } ] }
] })";

constexpr StringView Text =
    R"spark(class Reacher : Actor {
    var Target: IkRigComponent? = null;
    var Mesh: SkeletalMeshComponent? = null;
    var Checks: int32 = 0;
    // 처음 틀린 확인의 번호다. 0이면 모두 맞았다.
    var Failed: int32 = 0;

    fn Expect(ok: bool) {
        Checks = Checks + 1;
        if (!ok && Failed == 0) {
            Failed = Checks;
        }
    }

    on Start() {
        let rig = Target ?? return;
        var hand = IkGoal(Name: "LeftHand");
        hand.PositionSpace = IkGoalSpace.World;
        hand.Position = vec3(1.0, 2.0, 3.0);
        hand.RotationAlpha = 0.0;
        Expect(rig.SetGoal(hand).Error == null);

        var foot = IkGoal(Name: "Foot", SourceBone: "ball", PositionAlpha: 0.5);
        foot.RotationSpace = IkGoalSpace.Additive;
        foot.IsEnabled = false;
        Expect(rig.SetGoal(foot).Error == null);
        Expect(rig.SetGoal(IkGoal(Name: "Gone")).Error == null);
        Expect(rig.SetGoal(IkGoal()).Error == Error.InvalidArgument);

        Expect(rig.ClearGoal("gone") && !rig.ClearGoal("gone"));
        Expect(!rig.ClearGoal("NeverHeard") && !rig.ClearGoal(""));
        rig.SetTargetMesh(Mesh);
        rig.SetDrawsGoals(true);
    }
}

class Releaser : Actor {
    var Target: IkRigComponent? = null;

    on Start() {
        let rig = Target ?? return;
        rig.ClearGoals();
        rig.SetTargetMesh(null);
    }
}
)spark";

constexpr StringView Names[] = {"Reacher",        "Reacher.Target", "Reacher.Mesh",
                                "Reacher.Checks", "Reacher.Failed", "Releaser",
                                "Releaser.Target"};

constexpr NamedProgram RigProgram{Text, Names};

// 프로그램을 붙인 World와 메시, IkRigComponent가 있는 Actor다. World에 이름 pool이 있다.
struct ScriptedRig {
    ScriptedRig() noexcept
        : types(allocator), modules(types, allocator), names(allocator), session(allocator) {
        ready = Prepare();
    }

    ~ScriptedRig() {
        if (world) {
            CHECK(world->Shutdown());
            if (session.BoundWorld() == world.Get()) {
                CHECK(session.EndWorld(*world));
            }

            world.Reset();
        }

        CHECK(modules.Unregister());
    }

    ScriptedRig(const ScriptedRig&) = delete;
    ScriptedRig& operator=(const ScriptedRig&) = delete;

    // className의 Actor를 필드를 채워 시작하고, 그 on Start가 끝날 때까지 돈다.
    ObjectHandle Start(StringView className) noexcept {
        const auto made = world->SpawnActorDeferred(program.ClassId(className));
        const bool isStarted =
            made && SetReference(made.Value(), className, ".Target", rig) &&
            (className != "Reacher" || SetReference(made.Value(), className, ".Mesh", mesh)) &&
            world->FinishSpawning(made.Value());
        CHECK(isStarted);
        for (int frame = 0; frame < StartFrames; ++frame) {
            CHECK(world->Tick(FrameSeconds));
        }

        return isStarted ? made.Value() : ObjectHandle{};
    }

    bool FieldIs(ObjectHandle actor, StringView name, int64 expected) noexcept {
        return test::script_runtime::IntFieldIs(world->Objects(), world->Access(), allocator, actor,
                                                program.IdOf(name), expected);
    }

    // World·session·타입보다 먼저 만들고 나중에 없앤다.
    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    NamePool names;
    NamedProgram program = RigProgram;
    test::script_runtime::Compiled compiled{allocator};
    ScriptSession session;
    UniquePtr<World> world;
    ObjectHandle mesh;
    ObjectHandle rig;
    bool ready = false;

private:
    bool Prepare() noexcept {
        if (!names.Initialize() || !RegisterScriptWorldTypes(modules) ||
            !RegisterWorldIntegrationTypes(modules) || !RegisterIkRigAnimationTypes(modules)) {
            return FailWith("register", "types");
        }

        const NamedTypeId named[] = {{"IkGoalSpace", TypeIdOf<IkGoalSpace>()},
                                     {"IkGoal", TypeIdOf<IkGoalScriptValue>()}};
        const sparks::BytecodeModule* const module = test::script_runtime::CompileProgram(
            types, allocator, compiled, program, Schema, named);
        StringBuilder<256> reason(allocator);
        if (module == nullptr || !session.AddModule(*module, reason)) {
            return FailWith("module", reason.View());
        }

        const WorldSubsystemType subsystems[] = {ScriptWorldSubsystem::Type()};
        WorldDesc desc;
        desc.name = "IkRigScript";
        desc.context = {0x494b5343ull, 1};
        desc.timeStep = {FrameSeconds, 0.25, 8};
        desc.objects.names = &names;
        desc.subsystems = Span<const WorldSubsystemType>(subsystems);
        desc.outerSubsystems = {&test::script_world::FindSession, &session};
        auto made = UniquePtr<World>::TryMake(allocator, allocator, types, desc);
        if (!made || !made.Value()->Initialize()) {
            return FailWith("world", "start");
        }

        world = Move(made.Value());
        if (!world->BeginPlay()) {
            return FailWith("world", "play");
        }

        const auto actor = world->SpawnActor<Actor>();
        const auto addedMesh = actor ? world->AddComponent<SkeletalMeshComponent>(actor.Value())
                                     : Result<ObjectHandle>::Failure(actor.Error());
        const auto addedRig = actor ? world->AddComponent<IkRigComponent>(actor.Value())
                                    : Result<ObjectHandle>::Failure(actor.Error());
        if (!addedMesh || !addedRig) {
            return FailWith("spawn", "components");
        }

        mesh = addedMesh.Value();
        rig = addedRig.Value();
        return true;
    }

    bool SetReference(ObjectHandle actor, StringView className, StringView field,
                      ObjectHandle target) noexcept {
        StringBuilder<64> name(allocator);
        if (!name.TryAppend(className) || !name.TryAppend(field)) {
            return false;
        }

        FieldValue value(allocator);
        value.kind = ValueKind::WeakObjectReference;
        value.reference = target;
        return test::script_runtime::SetFieldValue(world->Objects(), world->Access(), actor,
                                                   program.IdOf(name.View()), value);
    }
};

} // namespace

TEST(IkRigScript_SetsAndClearsGoals) {
    ScriptedRig scene;
    REQUIRE(scene.ready);
    const ObjectHandle reacher = scene.Start("Reacher");
    CHECK(scene.FieldIs(reacher, "Reacher.Failed", 0));
    CHECK(scene.FieldIs(reacher, "Reacher.Checks", 6));
    const auto nameOf = [&](StringView text) noexcept {
        const auto found = scene.names.TryFind(text);
        return found ? found.Value() : Name{};
    };
    CHECK(scene.world->With<IkRigComponent>(scene.rig, [&](IkRigComponent& rig) noexcept {
        REQUIRE(rig.Goals().Size() == 2);
        const IkGoal& hand = rig.Goals()[0];
        CHECK(hand.name == nameOf("LeftHand") && hand.sourceBone == Name{});
        CHECK((hand.position - Vec3d(1.0, 2.0, 3.0)).Length() == 0.0);
        CHECK(hand.positionSpace == IkGoalSpace::World);
        CHECK(hand.rotationSpace == IkGoalSpace::Component);
        CHECK(hand.positionAlpha == 1.0f && hand.rotationAlpha == 0.0f && hand.isEnabled);
        const IkGoal& foot = rig.Goals()[1];
        CHECK(foot.name == nameOf("Foot") && foot.sourceBone == nameOf("ball"));
        CHECK(foot.rotationSpace == IkGoalSpace::Additive && !foot.isEnabled);
        CHECK(foot.positionAlpha == 0.5f && foot.rotationAlpha == 1.0f);
        CHECK(rig.targetMesh.Handle() == scene.mesh && rig.drawsGoals);
    }));
    // 지우려고 찾은 이름은 pool에 넣지 않는다.
    CHECK(!scene.names.TryFind("NeverHeard"));

    (void)scene.Start("Releaser");
    CHECK(scene.world->With<IkRigComponent>(scene.rig, [&](IkRigComponent& rig) noexcept {
        CHECK(rig.Goals().IsEmpty() && rig.targetMesh.Handle().IsNull());
    }));
}

} // namespace ik_rig_component_script_tests

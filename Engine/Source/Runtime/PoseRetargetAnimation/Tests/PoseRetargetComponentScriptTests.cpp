// Sparks가 PoseRetargetComponent에 값을 주는 시험이다(Docs/Design/PoseRetarget 5.3절). 확인은
// Sparks가 하고, 여기서는 모두 했고 모두 맞았는지와 C++에서 본 값을 확인한다.
#include "RetargetWorldTestScene.h"

#include <ScriptRuntime/Tests/NamedProgramTestSupport.h>
#include <ScriptWorld/ScriptSession.h>
#include <ScriptWorld/ScriptWorldModule.h>
#include <ScriptWorld/ScriptWorldSubsystem.h>
#include <ScriptWorld/Tests/ScriptWorldTestSupport.h>

namespace pose_retarget_component_script_tests {
namespace {

using namespace rocks;
using rocks::test::script_runtime::FailWith;
using rocks::test::script_runtime::NamedProgram;

constexpr double FrameSeconds = 1.0 / 60.0;
// 스크립트의 on Start가 돌고 끝나는 frame 수다.
constexpr int StartFrames = 2;

// 값을 주는 Sparks에 보이는 것이다. 생성한 schema와 같고 쓰지 않는 멤버만 뺐다.
constexpr StringView Schema =
    R"({ "format": 1, "package": "Rocks", "module": "Fixture", "types": [
{ "name": "Error", "id": "53524553000000000000000000000001", "kind": "enum", "cases": [ "NotFound", "InvalidArgument", "LoadFailed", "SpawnFailed", "NotAuthority", "AlreadyTraveling", "ModuleUnloading", "Unsupported", "Busy", "Failed" ] },
{ "name": "Actor", "id": @{Actor}, "kind": "object", "scriptExtensible": true },
{ "name": "Component", "id": @{Component}, "kind": "object" },
{ "name": "SceneComponent", "id": @{SceneComponent}, "kind": "object", "base": "Component" },
{ "name": "SkeletalMeshComponent", "id": @{SkeletalMeshComponent}, "kind": "object", "base": "SceneComponent" },
{ "name": "PoseRetarget", "id": @{PoseRetarget}, "kind": "asset" },
{ "name": "PoseRetargetComponent", "id": @{PoseRetargetComponent}, "kind": "object", "base": "Component", "functions": [
  { "name": "SetRetarget", "id": @{PoseRetargetComponent:SetRetarget}, "parameters": [{"name": "retarget", "type": "Soft<PoseRetarget>?"}], "returns": "Result<void>" },
  { "name": "SetSourceMesh", "id": @{PoseRetargetComponent:SetSourceMesh}, "parameters": [{"name": "mesh", "type": "SkeletalMeshComponent?"}] },
  { "name": "SetTargetMesh", "id": @{PoseRetargetComponent:SetTargetMesh}, "parameters": [{"name": "mesh", "type": "SkeletalMeshComponent?"}] },
  { "name": "SetGround", "id": @{PoseRetargetComponent:SetGround}, "parameters": [{"name": "ground", "type": "SceneComponent?"}] },
  { "name": "SetDrawsRetarget", "id": @{PoseRetargetComponent:SetDrawsRetarget}, "parameters": [{"name": "draws", "type": "bool"}] },
  { "name": "IsRetargetLoadPending", "id": @{PoseRetargetComponent:IsRetargetLoadPending}, "returns": "bool" },
  { "name": "ResetProfiles", "id": @{PoseRetargetComponent:ResetProfiles}, "returns": "Result<void>" },
  { "name": "ClearGameValues", "id": @{PoseRetargetComponent:ClearGameValues} },
  { "name": "SetProfiles", "id": @{PoseRetargetComponent:ScriptSetProfiles}, "parameters": [{"name": "profiles", "type": "Array<string>"}], "returns": "Result<void>" },
  { "name": "SetGameNumber", "id": @{PoseRetargetComponent:ScriptSetGameNumber}, "parameters": [{"name": "name", "type": "string"}, {"name": "value", "type": "float64"}], "returns": "Result<void>" },
  { "name": "SetGameBool", "id": @{PoseRetargetComponent:ScriptSetGameBool}, "parameters": [{"name": "name", "type": "string"}, {"name": "value", "type": "bool"}], "returns": "Result<void>" },
  { "name": "SetGameVector", "id": @{PoseRetargetComponent:ScriptSetGameVector}, "parameters": [{"name": "name", "type": "string"}, {"name": "value", "type": "vec3"}], "returns": "Result<void>" },
  { "name": "SetGameRotation", "id": @{PoseRetargetComponent:ScriptSetGameRotation}, "parameters": [{"name": "name", "type": "string"}, {"name": "value", "type": "quat"}], "returns": "Result<void>" },
  { "name": "ClearGameValue", "id": @{PoseRetargetComponent:ScriptClearGameValue}, "parameters": [{"name": "name", "type": "string"}], "returns": "bool" } ] }
] })";

constexpr StringView Text =
    R"spark(class Giver : Actor {
    var Target: PoseRetargetComponent? = null;
    var Mesh: SkeletalMeshComponent? = null;
    var Given: Soft<PoseRetarget>? = null;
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
        let retarget = Target ?? return;
        Expect(retarget.SetGameNumber("Speed", 2.5).Error == null);
        Expect(retarget.SetGameBool("Crouched", true).Error == null);
        Expect(retarget.SetGameVector("Aim", vec3(1.0, 2.0, 3.0)).Error == null);
        Expect(retarget.SetGameRotation("Lean", quat(0.0, 0.0, 1.0, 0.0)).Error == null);
        Expect(retarget.SetGameNumber("Gone", 1.0).Error == null);
        Expect(retarget.SetGameNumber("", 1.0).Error == Error.InvalidArgument);
        Expect(retarget.ClearGameValue("gone") && !retarget.ClearGameValue("gone"));
        Expect(!retarget.ClearGameValue("NeverHeard") && !retarget.ClearGameValue(""));

        // 준 에셋이 없다.
        Expect(retarget.SetProfiles(["Armed"]).Error != null);
        Expect(retarget.ResetProfiles().Error != null);
        Expect(!retarget.IsRetargetLoadPending());
        Expect(retarget.SetRetarget(Given).Error == null);
        retarget.SetSourceMesh(Mesh);
        retarget.SetTargetMesh(Mesh);
        retarget.SetGround(Mesh);
        retarget.SetDrawsRetarget(true);
    }
}

class Releaser : Actor {
    var Target: PoseRetargetComponent? = null;

    on Start() {
        let retarget = Target ?? return;
        retarget.ClearGameValues();
        if (retarget.SetRetarget(null).Error != null) {
            return;
        }

        retarget.SetSourceMesh(null);
        retarget.SetTargetMesh(null);
        retarget.SetGround(null);
        retarget.SetDrawsRetarget(false);
    }
}
)spark";

constexpr StringView Names[] = {"Giver",        "Giver.Target", "Giver.Mesh", "Giver.Given",
                                "Giver.Checks", "Giver.Failed", "Releaser",   "Releaser.Target"};

// 스크립트가 줄 에셋이다. World가 에셋을 읽지 않으므로 없는 것이어도 된다.
constexpr AssetId GivenAsset{Guid{0x5052474956454eull, 1}};

constexpr NamedProgram RetargetProgram{Text, Names};

// 프로그램을 붙인 World와 메시, PoseRetargetComponent가 있는 Actor다. World에 이름 pool이 있다.
struct ScriptedRetarget {
    ScriptedRetarget() noexcept
        : types(allocator), modules(types, allocator), names(allocator), session(allocator) {
        ready = Prepare();
    }

    ~ScriptedRetarget() {
        if (world) {
            CHECK(world->Shutdown());
            if (session.BoundWorld() == world.Get()) {
                CHECK(session.EndWorld(*world));
            }

            world.Reset();
        }

        CHECK(modules.Unregister());
    }

    ScriptedRetarget(const ScriptedRetarget&) = delete;
    ScriptedRetarget& operator=(const ScriptedRetarget&) = delete;

    // className의 Actor를 필드를 채워 시작하고, 그 on Start가 끝날 때까지 돈다.
    ObjectHandle Start(StringView className) noexcept {
        const auto made = world->SpawnActorDeferred(program.ClassId(className));
        const bool isStarted =
            made && SetReference(made.Value(), className, ".Target", retarget) &&
            (className != "Giver" ||
             (SetReference(made.Value(), className, ".Mesh", mesh) && SetAsset(made.Value()))) &&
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
    NamedProgram program = RetargetProgram;
    test::script_runtime::Compiled compiled{allocator};
    ScriptSession session;
    UniquePtr<World> world;
    ObjectHandle mesh;
    ObjectHandle retarget;
    bool ready = false;

private:
    bool Prepare() noexcept {
        if (!names.Initialize() || !RegisterScriptWorldTypes(modules) ||
            !RegisterWorldIntegrationTypes(modules) ||
            !RegisterPoseRetargetAnimationTypes(modules)) {
            return FailWith("register", "types");
        }

        const sparks::BytecodeModule* const module =
            test::script_runtime::CompileProgram(types, allocator, compiled, program, Schema, {});
        StringBuilder<256> reason(allocator);
        if (module == nullptr || !session.AddModule(*module, reason)) {
            return FailWith("module", reason.View());
        }

        const WorldSubsystemType subsystems[] = {ScriptWorldSubsystem::Type()};
        WorldDesc desc;
        desc.name = "PoseRetargetScript";
        desc.context = {0x50525343ull, 1};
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
        const auto added = actor ? world->AddComponent<PoseRetargetComponent>(actor.Value())
                                 : Result<ObjectHandle>::Failure(actor.Error());
        if (!addedMesh || !added) {
            return FailWith("spawn", "components");
        }

        mesh = addedMesh.Value();
        retarget = added.Value();
        return true;
    }

    bool SetAsset(ObjectHandle giver) noexcept {
        FieldValue value(allocator);
        value.kind = ValueKind::SoftObjectReference;
        value.guid = GivenAsset.value;
        return test::script_runtime::SetFieldValue(world->Objects(), world->Access(), giver,
                                                   program.IdOf("Giver.Given"), value);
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

TEST(PoseRetargetScript_GivesAndClearsValues) {
    ScriptedRetarget scene;
    REQUIRE(scene.ready);
    const ObjectHandle giver = scene.Start("Giver");
    CHECK(scene.FieldIs(giver, "Giver.Failed", 0));
    CHECK(scene.FieldIs(giver, "Giver.Checks", 12));
    const auto nameOf = [&](StringView text) noexcept {
        const auto found = scene.names.TryFind(text);
        return found ? found.Value() : Name{};
    };
    CHECK(scene.world->With<PoseRetargetComponent>(
        scene.retarget, [&](PoseRetargetComponent& c) noexcept {
            REQUIRE(c.GameValues().Size() == 4);
            const auto is = [&](usize index, const RetargetGameValue& expected) noexcept {
                const RetargetGameValue& given = c.GameValues()[index];
                bool isSame = given.name == expected.name && given.kind == expected.kind;
                for (usize part = 0; part < 4; ++part) {
                    isSame = isSame && given.components[part] == expected.components[part];
                }

                return isSame;
            };
            CHECK(is(0, RetargetGameValue::Number(nameOf("Speed"), 2.5)));
            CHECK(is(1, RetargetGameValue::Bool(nameOf("Crouched"), true)));
            CHECK(is(2, RetargetGameValue::Vector(nameOf("Aim"), Vec3d(1.0, 2.0, 3.0))));
            CHECK(is(3, RetargetGameValue::Rotation(nameOf("Lean"), Quatd(0.0, 0.0, 1.0, 0.0))));
            CHECK(c.sourceMesh.Handle() == scene.mesh && c.targetMesh.Handle() == scene.mesh);
            CHECK(c.drawsRetarget && c.GetRetarget().asset == GivenAsset);
        }));
    // 지우려고 찾은 이름은 pool에 넣지 않는다.
    CHECK(!scene.names.TryFind("NeverHeard"));

    (void)scene.Start("Releaser");
    CHECK(scene.world->With<PoseRetargetComponent>(
        scene.retarget, [&](PoseRetargetComponent& c) noexcept {
            CHECK(c.GameValues().IsEmpty() && c.sourceMesh.Handle().IsNull());
            CHECK(c.targetMesh.Handle().IsNull() && !c.drawsRetarget);
            CHECK(c.GetRetarget().asset.IsNull());
        }));
}

} // namespace pose_retarget_component_script_tests

// Sparks가 애니메이션 예산을 켜고, 중요도를 정하고, 알림을 받는
// 시험이다(Docs/Design/AnimationBudget 3.4절). 확인은 Sparks가 하고, 여기서는 모두 했고 모두
// 맞았는지와 C++에서 본 값을 확인한다.
#include "AnimationBudgetScene.h"

#include <AnimationBudget/AnimationBudgetSystem.h>
#include <Core/Text/StringBuilder.h>
#include <ScriptRuntime/Tests/NamedProgramTestSupport.h>
#include <ScriptWorld/ScriptSession.h>
#include <ScriptWorld/ScriptWorldModule.h>
#include <ScriptWorld/ScriptWorldSubsystem.h>
#include <ScriptWorld/Tests/ScriptWorldTestSupport.h>

namespace rocks::test {
namespace animation_budget_script_tests_file {

using namespace animation_budget_fixture;
using script_runtime::FailWith;
using script_runtime::NamedProgram;

// 예산을 쓰는 Sparks에 보이는 것이다. 생성한 schema와 같고 쓰지 않는 멤버만 뺐다.
constexpr StringView Schema =
    R"({ "format": 1, "package": "Rocks", "module": "Fixture", "types": [
{ "name": "Error", "id": "53524553000000000000000000000001", "kind": "enum", "cases": [ "NotFound", "InvalidArgument", "LoadFailed", "SpawnFailed", "NotAuthority", "AlreadyTraveling", "ModuleUnloading", "Unsupported", "Busy", "Failed" ] },
{ "name": "Actor", "id": @{Actor}, "kind": "object", "scriptExtensible": true },
{ "name": "Component", "id": @{Component}, "kind": "object" },
{ "name": "ScriptWorldSystem", "id": @{ScriptWorldSystem}, "kind": "object" },
{ "name": "World", "id": @{World}, "kind": "object", "functions": [
  { "name": "System", "id": @{World:System}, "typeParameters": [ { "name": "T", "constraint": "ScriptWorldSystem" } ], "returns": "T", "pure": true } ] },
{ "name": "AnimationBudgetParameters", "id": @{AnimationBudgetParameters}, "kind": "struct", "constructible": true, "fields": [
  { "name": "BudgetMs", "id": @{AnimationBudgetParameters.budgetMs}, "type": "float32", "access": "readWrite" },
  { "name": "InitialWorkUnitMs", "id": @{AnimationBudgetParameters.initialWorkUnitMs}, "type": "float32", "access": "readWrite" },
  { "name": "MaxInterpolatedComponents", "id": @{AnimationBudgetParameters.maxInterpolatedComponents}, "type": "int32", "access": "readWrite" } ] },
{ "name": "AnimationBudgetPriority", "id": @{AnimationBudgetPriority}, "kind": "struct", "constructible": true, "fields": [
  { "name": "Significance", "id": @{AnimationBudgetPriority.significance}, "type": "float32", "access": "readWrite" },
  { "name": "AllowReducedWork", "id": @{AnimationBudgetPriority.allowReducedWork}, "type": "bool", "access": "readWrite" } ] },
{ "name": "AnimationBudgetStats", "id": @{AnimationBudgetStats}, "kind": "struct", "constructible": false, "fields": [
  { "name": "Planned", "id": @{AnimationBudgetStats.planned}, "type": "uint32" },
  { "name": "WorkUnitBudget", "id": @{AnimationBudgetStats.workUnitBudget}, "type": "float32" } ] },
{ "name": "BudgetedSkeletalMeshComponent", "id": @{BudgetedSkeletalMeshComponent}, "kind": "object", "base": "Component", "fields": [
  { "name": "AutoCalculateSignificance", "id": @{BudgetedSkeletalMeshComponent.autoCalculateSignificance}, "type": "bool", "access": "readWrite" },
  { "name": "UseOwnerVisibility", "id": @{BudgetedSkeletalMeshComponent.useOwnerVisibility}, "type": "bool", "access": "readWrite" } ], "events": [
  { "name": "WorkReductionChanged", "id": @{BudgetedSkeletalMeshComponent.workReductionChanged}, "parameters": [ { "name": "reduced", "type": "bool" } ] } ], "functions": [
  { "name": "SetBudgetPriority", "id": @{BudgetedSkeletalMeshComponent:SetBudgetPriority}, "parameters": [ { "name": "priority", "type": "AnimationBudgetPriority" } ], "returns": "Result<void>" },
  { "name": "RequestPoseNow", "id": @{BudgetedSkeletalMeshComponent:RequestPoseNow} },
  { "name": "IsWorkReduced", "id": @{BudgetedSkeletalMeshComponent:IsWorkReduced}, "returns": "bool", "pure": true } ] },
{ "name": "AnimationBudgetSystem", "id": @{AnimationBudgetSystem}, "kind": "object", "base": "ScriptWorldSystem", "functions": [
  { "name": "SetEnabled", "id": @{AnimationBudgetSystem:SetEnabled}, "parameters": [ { "name": "enabled", "type": "bool" } ] },
  { "name": "IsEnabled", "id": @{AnimationBudgetSystem:IsEnabled}, "returns": "bool", "pure": true },
  { "name": "SetParameters", "id": @{AnimationBudgetSystem:SetParameters}, "parameters": [ { "name": "parameters", "type": "AnimationBudgetParameters" } ] },
  { "name": "ResetParameters", "id": @{AnimationBudgetSystem:ResetParameters} },
  { "name": "AddExternalTime", "id": @{AnimationBudgetSystem:AddExternalTime}, "parameters": [ { "name": "milliseconds", "type": "float32" } ], "returns": "Result<void>" },
  { "name": "Stats", "id": @{AnimationBudgetSystem:Stats}, "returns": "AnimationBudgetStats", "pure": true } ] }
] })";

constexpr StringView Text =
    R"spark(class Plaza : Actor {
    var Citizen: BudgetedSkeletalMeshComponent? = null;
    var Checks: int32 = 0;
    // 처음 틀린 확인의 번호다. 0이면 모두 맞았다.
    var Failed: int32 = 0;
    var Reductions: int32 = 0;
    var Restores: int32 = 0;

    fn Expect(ok: bool) {
        Checks = Checks + 1;
        if (!ok && Failed == 0) {
            Failed = Checks;
        }
    }

    on Start() {
        let budget = World.System<AnimationBudgetSystem>();
        Expect(!budget.IsEnabled());
        budget.SetEnabled(true);
        Expect(budget.IsEnabled());
        budget.SetParameters(
            AnimationBudgetParameters(BudgetMs: 1.0, InitialWorkUnitMs: 1.0, MaxInterpolatedComponents: 0));
        Expect(budget.AddExternalTime(0.25).Error == null);
        Expect(budget.AddExternalTime(-1.0).Error == Error.InvalidArgument);

        let mesh = Citizen ?? return;
        Expect(mesh.SetBudgetPriority(AnimationBudgetPriority(Significance: 2.0)).Error == null);
        mesh.UseOwnerVisibility = true;
        mesh.RequestPoseNow();
        Expect(!mesh.IsWorkReduced() && !mesh.AutoCalculateSignificance);
    }

    on Citizen.WorkReductionChanged(reduced: bool) {
        if (reduced) {
            Reductions = Reductions + 1;
            let budget = World.System<AnimationBudgetSystem>();
            Expect(budget.Stats().Planned == 6);
            budget.SetEnabled(false);
        } else {
            Restores = Restores + 1;
        }
    }
}
)spark";

constexpr StringView Names[] = {"Plaza",        "Plaza.Citizen",    "Plaza.Checks",
                                "Plaza.Failed", "Plaza.Reductions", "Plaza.Restores"};

constexpr NamedProgram PlazaProgram{Text, Names};

// 프로그램을 붙인 World다.
struct ScriptedScene : BudgetScene {
    explicit ScriptedScene(bool isDedicatedServer = false) noexcept : session(fixture.allocator) {
        ready = ready && Prepare(isDedicatedServer);
    }

    ~ScriptedScene() {
        if (fixture.world) {
            CHECK(fixture.world->Shutdown());
            if (session.BoundWorld() == fixture.world.Get()) {
                CHECK(session.EndWorld(*fixture.world));
            }

            fixture.world.Reset();
        }
    }

    ObjectHandle Start(ObjectHandle citizen) noexcept {
        World& world = Current();
        const auto made = world.SpawnActorDeferred(program.ClassId("Plaza"));
        FieldValue value(fixture.allocator);
        value.kind = ValueKind::WeakObjectReference;
        value.reference = citizen;
        const bool isStarted =
            made &&
            script_runtime::SetFieldValue(world.Objects(), world.Access(), made.Value(),
                                          program.IdOf("Plaza.Citizen"), value) &&
            world.FinishSpawning(made.Value());
        CHECK(isStarted);
        return isStarted ? made.Value() : ObjectHandle{};
    }

    bool FieldIs(ObjectHandle actor, StringView name, int64 expected) noexcept {
        return script_runtime::IntFieldIs(Current().Objects(), Current().Access(),
                                          fixture.allocator, actor, program.IdOf(name), expected);
    }

    NamedProgram program = PlazaProgram;
    script_runtime::Compiled compiled{fixture.allocator};
    ScriptSession session;

private:
    bool Prepare(bool isDedicatedServer) noexcept {
        if (!RegisterScriptWorldTypes(fixture.modules)) {
            return FailWith("register", "types");
        }

        const sparks::BytecodeModule* const module = script_runtime::CompileProgram(
            fixture.types, fixture.allocator, compiled, program, Schema, {});
        StringBuilder<256> reason(fixture.allocator);
        if (module == nullptr || !session.AddModule(*module, reason)) {
            return FailWith("module", reason.View());
        }

        const WorldSubsystemType subsystems[] = {GameplayWorldSubsystem::Type(),
                                                 AnimationBudgetSubsystem::Type(),
                                                 ScriptWorldSubsystem::Type()};
        return StartWorld([&](WorldDesc& desc) noexcept {
                   desc.subsystems = Span<const WorldSubsystemType>(subsystems);
                   desc.outerSubsystems = {&script_world::FindSession, &session};
                   desc.isDedicatedServer = isDedicatedServer;
               }) ||
               FailWith("world", "start");
    }
};

TEST(AnimationBudgetScript_TurnsOnAndHearsReductions) {
    ScriptedScene scene;
    REQUIRE(scene.ready);
    const ObjectHandle citizen = scene.Add();
    for (int index = 0; index < 5; ++index) {
        REQUIRE(!scene.Add().IsNull());
    }

    const ObjectHandle plaza = scene.Start(citizen);
    scene.Run(2);
    CHECK(scene.FieldIs(plaza, "Plaza.Failed", 0));
    REQUIRE(scene.Mesh(citizen, [](BudgetedSkeletalMeshComponent& c) noexcept {
        CHECK(c.BudgetPriority().significance == 2.0f && c.BudgetPriority().allowReducedWork &&
              c.useOwnerVisibility);
    }));

    // 처음 줄이라고 하면 스크립트가 예산을 끄고, 그러면 되돌리라고 한다.
    scene.Run(80);
    CHECK(scene.FieldIs(plaza, "Plaza.Reductions", 1) && scene.FieldIs(plaza, "Plaza.Restores", 1));
    CHECK(scene.FieldIs(plaza, "Plaza.Failed", 0) && scene.FieldIs(plaza, "Plaza.Checks", 7));
    CHECK(!scene.Budget().IsEnabled());
}

// 배분기가 없는 World에서는 아무 일도 하지 않는다.
TEST(AnimationBudgetScript_DoesNothingOnDedicatedServers) {
    ScriptedScene scene(true);
    REQUIRE(scene.ready);
    AnimationBudgetSystem system(scene.fixture.allocator);
    system.SetEnabled(true);
    system.SetParameters({});
    system.ResetParameters();
    CHECK(!system.IsEnabled() && system.AddExternalTime(1.0f) && system.Stats().planned == 0);
    // 잘못 쓴 값은 여기서도 알린다.
    CHECK(mesh_fixture::ErrorOf(system.AddExternalTime(-1.0f)) == ErrorCode::InvalidArgument);

    const ObjectHandle plaza = scene.Start(scene.Add());
    scene.Run(3);
    // 켜지지 않은 것을 본 둘째 확인에서 처음 틀린다.
    CHECK(scene.FieldIs(plaza, "Plaza.Failed", 2));
}

} // namespace animation_budget_script_tests_file
} // namespace rocks::test

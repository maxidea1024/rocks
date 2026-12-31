// Sparks가 MotionWarpingComponent를 쓰는 시험이다(Docs/Design/MotionWarping 4.3, 4.7절). 확인은
// Sparks가 하고, 여기서는 모두 했고 모두 맞았는지와 C++에서 본 목표를 확인한다.
#include "MotionWarpingScene.h"

#include <MotionWarping/MotionWarpComparison.generated.h>
#include <MotionWarping/MotionWarpMeasure.generated.h>
#include <MotionWarping/MotionWarpRuleEffect.generated.h>
#include <MotionWarping/MotionWarpTargetMode.generated.h>
#include <MotionWarping/MotionWarpWindowPhase.generated.h>
#include <MotionWarpingWorld/MotionWarpCondition.generated.h>
#include <MotionWarpingWorld/MotionWarpOffsetSpace.generated.h>
#include <MotionWarpingWorld/MotionWarpTargetScriptValue.generated.h>
#include <ScriptRuntime/Tests/NamedProgramTestSupport.h>
#include <ScriptWorld/ScriptSession.h>
#include <ScriptWorld/ScriptWorldModule.h>
#include <ScriptWorld/ScriptWorldSubsystem.h>
#include <ScriptWorld/Tests/ScriptWorldTestSupport.h>

namespace rocks::test {
namespace motion_warping_script_tests_file {

using namespace motion_warping_fixture;
using script_runtime::FailWith;
using script_runtime::NamedProgram;
using script_runtime::NamedTypeId;

constexpr Vec3 Forward(Speed* CompositionLength, 0.0f, 0.0f);

// 이 컴포넌트를 쓰는 Sparks에 보이는 것이다. 생성한 schema와 같고 쓰지 않는 멤버만 뺐다.
constexpr StringView Schema =
    R"({ "format": 1, "package": "Rocks", "module": "Fixture", "types": [
{ "name": "Error", "id": "53524553000000000000000000000001", "kind": "enum", "cases": [ "NotFound", "InvalidArgument", "LoadFailed", "SpawnFailed", "NotAuthority", "AlreadyTraveling", "ModuleUnloading", "Unsupported", "Busy", "Failed" ] },
{ "name": "Actor", "id": @{Actor}, "kind": "object", "scriptExtensible": true },
{ "name": "Component", "id": @{Component}, "kind": "object" },
{ "name": "SceneComponent", "id": @{SceneComponent}, "kind": "object", "base": "Component" },
{ "name": "MotionWarpTargetMode", "id": @{MotionWarpTargetMode}, "kind": "enum", "cases": ["Warp", "KeepAnimation", "Hold"] },
{ "name": "MotionWarpOffsetSpace", "id": @{MotionWarpOffsetSpace}, "kind": "enum", "cases": ["Target", "TowardOwner", "World"] },
{ "name": "MotionWarpWindowEnd", "id": @{MotionWarpWindowEnd}, "kind": "enum", "cases": ["Reached", "Left", "Interrupted", "Disabled"] },
{ "name": "MotionWarpWindowPhase", "id": @{MotionWarpWindowPhase}, "kind": "enum", "cases": ["Waiting", "Active", "NoTarget", "Paused", "Disabled"] },
{ "name": "MotionWarpMeasure", "id": @{MotionWarpMeasure}, "kind": "enum", "cases": ["Distance", "HorizontalDistance", "Height", "Angle", "HorizontalAngle"] },
{ "name": "MotionWarpComparison", "id": @{MotionWarpComparison}, "kind": "enum", "cases": ["Less", "Greater"] },
{ "name": "MotionWarpRuleEffect", "id": @{MotionWarpRuleEffect}, "kind": "enum", "cases": ["StopFollowing", "DisableWindow", "KeepAnimation", "Hold"] },
{ "name": "MotionWarpCondition", "id": @{MotionWarpCondition}, "kind": "struct", "constructible": true, "fields": [
  { "name": "Measure", "id": @{MotionWarpCondition.measure}, "type": "MotionWarpMeasure", "access": "readWrite" },
  { "name": "Comparison", "id": @{MotionWarpCondition.comparison}, "type": "MotionWarpComparison", "access": "readWrite" },
  { "name": "Value", "id": @{MotionWarpCondition.value}, "type": "float64", "access": "readWrite" },
  { "name": "Margin", "id": @{MotionWarpCondition.margin}, "type": "float64", "access": "readWrite" },
  { "name": "MeasuresComponent", "id": @{MotionWarpCondition.measuresComponent}, "type": "bool", "access": "readWrite" },
  { "name": "TargetComponent", "id": @{MotionWarpCondition.component}, "type": "SceneComponent?", "access": "readWrite" } ] },
{ "name": "MotionWarpTarget", "id": @{MotionWarpTarget}, "kind": "struct", "fields": [
  { "name": "Name", "id": @{MotionWarpTarget.name}, "type": "string", "access": "readWrite" },
  { "name": "Location", "id": @{MotionWarpTarget.location}, "type": "vec3", "access": "readWrite" },
  { "name": "Rotation", "id": @{MotionWarpTarget.rotation}, "type": "Rotator", "access": "readWrite" },
  { "name": "Mode", "id": @{MotionWarpTarget.mode}, "type": "MotionWarpTargetMode", "access": "readWrite" },
  { "name": "TargetComponent", "id": @{MotionWarpTarget.component}, "type": "SceneComponent?", "access": "readWrite" },
  { "name": "Bone", "id": @{MotionWarpTarget.bone}, "type": "string", "access": "readWrite" },
  { "name": "Follows", "id": @{MotionWarpTarget.follows}, "type": "bool", "access": "readWrite" },
  { "name": "OffsetSpace", "id": @{MotionWarpTarget.offsetSpace}, "type": "MotionWarpOffsetSpace", "access": "readWrite" },
  { "name": "LocationOffset", "id": @{MotionWarpTarget.locationOffset}, "type": "vec3", "access": "readWrite" },
  { "name": "RotationOffset", "id": @{MotionWarpTarget.rotationOffset}, "type": "Rotator", "access": "readWrite" } ] },
{ "name": "MotionWarpWindow", "id": @{MotionWarpWindow}, "kind": "struct", "fields": [
  { "name": "Start", "id": @{MotionWarpWindow.start}, "type": "float32", "access": "read" },
  { "name": "End", "id": @{MotionWarpWindow.end}, "type": "float32", "access": "read" },
  { "name": "Phase", "id": @{MotionWarpWindow.phase}, "type": "MotionWarpWindowPhase", "access": "read" } ] },
{ "name": "MotionWarpingComponent", "id": @{MotionWarpingComponent}, "kind": "object", "base": "Component", "events": [
  { "name": "WindowBegan", "id": @{MotionWarpingComponent.scriptWindowBegan}, "parameters": [ { "name": "window", "type": "MotionWarpWindow" }, { "name": "target", "type": "string" } ] },
  { "name": "WindowEnded", "id": @{MotionWarpingComponent.scriptWindowEnded}, "parameters": [ { "name": "window", "type": "MotionWarpWindow" }, { "name": "target", "type": "string" }, { "name": "reason", "type": "MotionWarpWindowEnd" } ] } ], "functions": [
  { "name": "RemoveAllTargets", "id": @{MotionWarpingComponent:RemoveAllTargets} },
  { "name": "DisableActiveWindows", "id": @{MotionWarpingComponent:DisableActiveWindows} },
  { "name": "SetTarget", "id": @{MotionWarpingComponent:ScriptSetTarget}, "parameters": [{"name": "target", "type": "MotionWarpTarget"}], "returns": "Result<void>" },
  { "name": "RemoveTarget", "id": @{MotionWarpingComponent:ScriptRemoveTarget}, "parameters": [{"name": "name", "type": "string"}], "returns": "Result<void>" },
  { "name": "AddTargetRule", "id": @{MotionWarpingComponent:ScriptAddTargetRule}, "parameters": [{"name": "target", "type": "string"}, {"name": "effect", "type": "MotionWarpRuleEffect"}, {"name": "conditions", "type": "Array<MotionWarpCondition>"}], "returns": "Result<void>" },
  { "name": "RemoveTargetRules", "id": @{MotionWarpingComponent:ScriptRemoveTargetRules}, "parameters": [{"name": "target", "type": "string"}] },
  { "name": "HasTarget", "id": @{MotionWarpingComponent:ScriptHasTarget}, "parameters": [{"name": "name", "type": "string"}], "returns": "bool", "pure": true },
  { "name": "IsInWindow", "id": @{MotionWarpingComponent:ScriptIsInWindow}, "parameters": [{"name": "name", "type": "string"}], "returns": "bool", "pure": true } ] }
] })";

constexpr StringView Text =
    R"spark(class Vaulter : Actor {
    var Source: MotionWarpingComponent? = null;
    var Marker: SceneComponent? = null;
    var Checks: int32 = 0;
    // 처음 틀린 확인의 번호다. 0이면 모두 맞았다.
    var Failed: int32 = 0;
    var Begins: int32 = 0;
    var Ends: int32 = 0;

    fn IsTime(value: float32, expected: float32): bool {
        return value > expected - 0.001 && value < expected + 0.001;
    }

    fn Expect(ok: bool) {
        Checks = Checks + 1;
        if (!ok && Failed == 0) {
            Failed = Checks;
        }
    }

    on Start() {
        let warping = Source ?? return;
        var ledge = MotionWarpTarget(Name: "Ledge");
        ledge.Location = vec3(120.0, 40.0, 30.0);
        Expect(warping.SetTarget(ledge).Error == null);

        var hand = MotionWarpTarget(Name: "Hand", TargetComponent: Marker, Follows: true);
        hand.OffsetSpace = MotionWarpOffsetSpace.World;
        hand.LocationOffset = vec3(1.0, 0.0, 0.0);
        hand.Mode = MotionWarpTargetMode.Hold;
        Expect(warping.SetTarget(hand).Error == null);
        Expect(warping.SetTarget(MotionWarpTarget(Name: "Gone")).Error == null);
        Expect(warping.SetTarget(MotionWarpTarget()).Error == Error.InvalidArgument);

        // 이름은 대소문자를 가리지 않는다.
        Expect(warping.HasTarget("gone") && !warping.HasTarget("NeverHeard"));
        Expect(warping.RemoveTarget("gone").Error == null);
        Expect(warping.RemoveTarget("gone").Error == Error.NotFound);
        Expect(warping.RemoveTarget("").Error == Error.NotFound);
        Expect(!warping.HasTarget("Gone") && !warping.IsInWindow("Ledge"));

        // 하나는 맞지 않으므로 이 규칙은 끝까지 맞지 않는다.
        let near = MotionWarpCondition(Comparison: MotionWarpComparison.Less, Value: 5000.0,
                                       MeasuresComponent: true, TargetComponent: Marker);
        let high = MotionWarpCondition(Measure: MotionWarpMeasure.Height, Value: 5000.0);
        Expect(warping.AddTargetRule("Ledge", MotionWarpRuleEffect.DisableWindow, [near, high])
                   .Error == null);
        Expect(warping.AddTargetRule("Ledge", MotionWarpRuleEffect.Hold,
                                     [MotionWarpCondition(Value: -1.0)]).Error ==
               Error.InvalidArgument);
        Expect(warping.AddTargetRule("", MotionWarpRuleEffect.Hold, [near]).Error ==
               Error.InvalidArgument);
        warping.RemoveTargetRules("NeverHeard");
    }

    on Source.WindowBegan(window: MotionWarpWindow, target: string) {
        Begins = Begins + 1;
        let warping = Source ?? return;
        Expect(target == "Ledge" && IsTime(window.Start, 0.25) &&
               IsTime(window.End, 0.75));
        Expect(window.Phase == MotionWarpWindowPhase.Active && warping.IsInWindow("ledge"));
    }

    on Source.WindowEnded(window: MotionWarpWindow, target: string, reason: MotionWarpWindowEnd) {
        Ends = Ends + 1;
        Expect(target == "Ledge" && reason == MotionWarpWindowEnd.Reached &&
               IsTime(window.End, 0.75));
    }
}

class Stopper : Actor {
    var Source: MotionWarpingComponent? = null;

    on Start() {
        let warping = Source ?? return;
        warping.RemoveTargetRules("Ledge");
        _ = warping.AddTargetRule("Ledge", MotionWarpRuleEffect.DisableWindow,
                                  [MotionWarpCondition(Value: 1.0)]);
    }
}

class Quitter : Actor {
    var Source: MotionWarpingComponent? = null;

    on Start() {
        let warping = Source ?? return;
        warping.DisableActiveWindows();
        warping.RemoveAllTargets();
    }
}
)spark";

constexpr StringView Names[] = {"Vaulter",        "Vaulter.Source", "Vaulter.Marker",
                                "Vaulter.Checks", "Vaulter.Failed", "Vaulter.Begins",
                                "Vaulter.Ends",   "Quitter",        "Quitter.Source",
                                "Stopper",        "Stopper.Source"};

constexpr NamedProgram WarpProgram{Text, Names};

// 프로그램을 붙인 World다.
struct ScriptedScene : WarpScene {
    ScriptedScene() noexcept : session(fixture.allocator) {
        ready = ready && Prepare();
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

    ObjectHandle Start(StringView className) noexcept {
        World& world = Current();
        const auto made = world.SpawnActorDeferred(program.ClassId(className));
        const bool isStarted =
            made && SetReference(made.Value(), className, ".Source", runner.warping) &&
            (className != "Vaulter" || SetReference(made.Value(), className, ".Marker", marker)) &&
            world.FinishSpawning(made.Value());
        CHECK(isStarted);
        // 스크립트의 on Start가 돌고 끝난다.
        Run(2);
        return isStarted ? made.Value() : ObjectHandle{};
    }

    bool FieldIs(ObjectHandle actor, StringView name, int64 expected) noexcept {
        return script_runtime::IntFieldIs(Current().Objects(), Current().Access(),
                                          fixture.allocator, actor, program.IdOf(name), expected);
    }

    NamedProgram program = WarpProgram;
    script_runtime::Compiled compiled{fixture.allocator};
    ScriptSession session;
    ObjectHandle marker;

private:
    bool Prepare() noexcept {
        if (!RegisterScriptWorldTypes(fixture.modules)) {
            return FailWith("register", "types");
        }

        const NamedTypeId named[] = {{"MotionWarpTargetMode", TypeIdOf<MotionWarpTargetMode>()},
                                     {"MotionWarpOffsetSpace", TypeIdOf<MotionWarpOffsetSpace>()},
                                     {"MotionWarpWindowEnd", TypeIdOf<MotionWarpWindowEnd>()},
                                     {"MotionWarpWindowPhase", TypeIdOf<MotionWarpWindowPhase>()},
                                     {"MotionWarpMeasure", TypeIdOf<MotionWarpMeasure>()},
                                     {"MotionWarpComparison", TypeIdOf<MotionWarpComparison>()},
                                     {"MotionWarpRuleEffect", TypeIdOf<MotionWarpRuleEffect>()},
                                     {"MotionWarpCondition", TypeIdOf<MotionWarpCondition>()},
                                     {"MotionWarpTarget", TypeIdOf<MotionWarpTargetScriptValue>()},
                                     {"MotionWarpWindow", TypeIdOf<MotionWarpWindowInfo>()}};
        const sparks::BytecodeModule* const module = script_runtime::CompileProgram(
            fixture.types, fixture.allocator, compiled, program, Schema, named);
        StringBuilder<256> reason(fixture.allocator);
        if (module == nullptr || !session.AddModule(*module, reason)) {
            return FailWith("module", reason.View());
        }

        const WorldSubsystemType subsystems[] = {ScriptWorldSubsystem::Type()};
        if (!StartWorld([&](WorldDesc& desc) noexcept {
                desc.subsystems = Span<const WorldSubsystemType>(subsystems);
                desc.outerSubsystems = {&script_world::FindSession, &session};
            })) {
            return FailWith("world", "start");
        }

        marker = AddMarker(Vec3d(7.0, 0.0, 0.0));
        return !marker.IsNull();
    }

    bool SetReference(ObjectHandle actor, StringView className, StringView field,
                      ObjectHandle target) noexcept {
        StringBuilder<64> name(fixture.allocator);
        if (!name.TryAppend(className) || !name.TryAppend(field)) {
            return false;
        }

        FieldValue value(fixture.allocator);
        value.kind = ValueKind::WeakObjectReference;
        value.reference = target;
        return script_runtime::SetFieldValue(Current().Objects(), Current().Access(), actor,
                                             program.IdOf(name.View()), value);
    }
};

TEST(MotionWarpingScript_TargetsAndNotices) {
    ScriptedScene scene;
    REQUIRE(scene.ready && scene.Apply(Attack, scene.Travel(Forward, {{"Ledge"}})));
    const ObjectHandle vaulter = scene.Start("Vaulter");
    CHECK(scene.FieldIs(vaulter, "Vaulter.Failed", 0));
    CHECK(scene.FieldIs(vaulter, "Vaulter.Checks", 12));
    CHECK(scene.Warping([&](MotionWarpingComponent& c) noexcept {
        REQUIRE(c.Targets().Size() == 2 && c.FindTarget(scene.N("Hand")) != nullptr);
        const MotionWarpTarget& hand = *c.FindTarget(scene.N("Hand"));
        CHECK(hand.component.Handle() == scene.marker && hand.follows && hand.bone.IsNone() &&
              hand.mode == MotionWarpTargetMode::Hold &&
              hand.offsetSpace == MotionWarpOffsetSpace::World);
        CHECK(IsNear(hand.location, Vec3d(8.0, 0.0, 0.0), 1.0e-9));
    }));
    // 찾기만 한 이름은 pool에 넣지 않는다.
    CHECK(!scene.assets.names.TryFind("NeverHeard"));

    scene.Select(scene.runner);
    REQUIRE(!scene.Play(Attack).IsNull());
    scene.Run(StepsToEnd);
    CHECK(IsNear(scene.Location(), Vec3d(120.0, 40.0, 30.0)));
    scene.Run(2);
    CHECK(scene.FieldIs(vaulter, "Vaulter.Begins", 1) && scene.FieldIs(vaulter, "Vaulter.Ends", 1));
    CHECK(scene.FieldIs(vaulter, "Vaulter.Failed", 0));
    CHECK(scene.FieldIs(vaulter, "Vaulter.Checks", 15));

    // 규칙이 구간을 끈다. 목표는 남는다.
    REQUIRE(!scene.Play(Attack).IsNull());
    scene.Run(3);
    (void)scene.Start("Stopper");
    CHECK(scene.notices.EndsWith(MotionWarpWindowEnd::Disabled));
    CHECK(scene.Warping([&](MotionWarpingComponent& c) noexcept {
        CHECK(c.FindTarget(scene.N("Ledge")) != nullptr);
        c.RemoveTargetRules(scene.N("Ledge"));
    }));

    REQUIRE(!scene.Play(Attack).IsNull());
    scene.Run(3);
    (void)scene.Start("Quitter");
    CHECK(scene.Warping([&](MotionWarpingComponent& c) noexcept { CHECK(c.Targets().IsEmpty()); }));
    CHECK(scene.notices.EndsWith(MotionWarpWindowEnd::Disabled));
}

} // namespace motion_warping_script_tests_file
} // namespace rocks::test

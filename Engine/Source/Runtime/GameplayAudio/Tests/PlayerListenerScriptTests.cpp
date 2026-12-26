#include "PlayerListenerTestSupport.h"

#include <Core/Text/StringBuilder.h>
#include <GameplayAudio/Script/PlayerListenerSystem.generated.h>
#include <Object/PropertyPath.h>
#include <ScriptRuntime/Tests/NamedProgramTestSupport.h>

// Sparks가 쓰는 PlayerListenerSystem의 시험이다(Docs/Design/AudioSystem 3.64.6절).
namespace rocks::test::player_listener_script_tests_file {

using namespace gameplay_audio_test;
using interaction_test::InteractionScriptSession;

namespace {

// 이 객체를 쓰는 Sparks에 보이는 것이다. 생성한 schema와 같고 쓰지 않는 멤버만 뺐다.
constexpr StringView ListenerScriptSchema =
    R"({ "format": 1, "package": "Rocks", "module": "Fixture", "types": [
{ "name": "Component", "id": @{Component}, "kind": "object" },
{ "name": "SceneComponent", "id": @{SceneComponent}, "kind": "object", "base": "Component" },
{ "name": "Actor", "id": @{Actor}, "kind": "object", "scriptExtensible": true },
{ "name": "ScriptWorldSystem", "id": @{ScriptWorldSystem}, "kind": "object" },
{ "name": "World", "id": @{ScriptWorldContext}, "kind": "object", "functions": [
  { "name": "System", "id": @{ScriptWorldContext:System}, "typeParameters": [ { "name": "T", "constraint": "ScriptWorldSystem" } ], "returns": "T", "pure": true } ] },
{ "name": "PlayerListenerSystem", "id": @{PlayerListenerSystem}, "kind": "object", "base": "ScriptWorldSystem", "functions": [
  { "name": "SetListenerOverride", "id": @{PlayerListenerSystem:SetListenerOverride}, "parameters": [ { "name": "attachTo", "type": "SceneComponent?" }, { "name": "location", "type": "vec3" }, { "name": "rotation", "type": "Rotator" } ], "returns": "bool" },
  { "name": "ClearListenerOverride", "id": @{PlayerListenerSystem:ClearListenerOverride} },
  { "name": "SetAttenuationOverride", "id": @{PlayerListenerSystem:SetAttenuationOverride}, "parameters": [ { "name": "attachTo", "type": "SceneComponent?" }, { "name": "location", "type": "vec3" } ], "returns": "bool" },
  { "name": "ClearAttenuationOverride", "id": @{PlayerListenerSystem:ClearAttenuationOverride} } ] }
] })";

// Passed는 참으로 끝난 확인의 bit다.
constexpr StringView ScriptText =
    R"spark(class Follows : Actor {
    var Target: SceneComponent? = null;
    var Passed: int32 = 0;

    on Start() {
        let listener = World.System<PlayerListenerSystem>();
        if (listener.SetListenerOverride(Target, vec3(50.0, 0.0, 0.0), Rotator(Yaw: 90.0))) {
            Passed = Passed + 1;
        }
        if (listener.SetAttenuationOverride(Target, vec3(0.0, 0.0, 10.0))) {
            Passed = Passed + 2;
        }
    }
}

class Fixes : Actor {
    var Passed: int32 = 0;

    on Start() {
        let listener = World.System<PlayerListenerSystem>();
        if (listener.SetListenerOverride(null, vec3(1.0, 2.0, 3.0), Rotator(Yaw: 0.0))) {
            Passed = Passed + 1;
        }
        listener.ClearAttenuationOverride();
    }
}

class Clears : Actor {
    on Start() {
        let listener = World.System<PlayerListenerSystem>();
        listener.ClearListenerOverride();
        listener.ClearAttenuationOverride();
    }
}
)spark";

constexpr StringView ScriptNames[] = {"Follows", "Follows.Target", "Follows.Passed",
                                      "Fixes",   "Fixes.Passed",   "Clears"};

constexpr script_runtime::NamedProgram Program{ScriptText, ScriptNames};

// 프로그램을 붙인 게임이다. 컴파일한 모듈은 게임보다 오래 산다.
struct ScriptGame {
    explicit ScriptGame(bool withAudio = true) noexcept
        : compiled(allocator), game(withAudio, true) {
    }

    bool Begin() noexcept {
        if (!game.Begin(Vec3d(1000.0, 200.0, 50.0))) {
            return false;
        }

        const sparks::BytecodeModule* const module = script_runtime::CompileProgram(
            game.Current().Objects().Types(), allocator, compiled, Program, ListenerScriptSchema,
            Span<const script_runtime::NamedTypeId>());
        auto* const scripts = game.engine->GetSubsystem<InteractionScriptSession>();
        if (module == nullptr || scripts == nullptr) {
            return false;
        }

        StringBuilder<256> reason(allocator);
        return scripts->Session().AddModule(*module, reason) ||
               script_runtime::FailWith("module", reason.View());
    }

    // className을 만들고 한 프레임을 돌린다. target이 있으면 Target에 넣는다.
    ObjectHandle Run(StringView className, ObjectHandle target = {}) noexcept {
        World& world = game.Current();
        const auto made = world.SpawnActorDeferred(Program.ClassId(className));
        if (!made) {
            return {};
        }

        if (!target.IsNull()) {
            FieldValue value(allocator);
            value.kind = ValueKind::WeakObjectReference;
            value.reference = target;
            if (!script_runtime::SetFieldValue(world.Objects(), world.Access(), made.Value(),
                                               Program.IdOf("Follows.Target"), value)) {
                return {};
            }
        }

        return world.FinishSpawning(made.Value()) && game.Frames(1) ? made.Value() : ObjectHandle{};
    }

    bool Passed(ObjectHandle actor, StringView field, int64 bits) noexcept {
        World& world = game.Current();
        return !actor.IsNull() &&
               script_runtime::IntFieldIs(world.Objects(), world.Access(), allocator, actor,
                                          Program.IdOf(field), bits);
    }

    SystemAllocator allocator;
    script_runtime::Compiled compiled;
    ListenerGame game;
};

} // namespace

// 정하고 지우는 함수가 C++와 같은 자리를 넣는다.
TEST(GameplayAudio_ScriptsSetTheListener) {
    ListenerLogs logs;
    ScriptGame script;
    REQUIRE(script.Begin());
    ListenerGame& game = script.game;
    const ObjectHandle root = game.RootOf(game.Spawn(Vec3d(100.0, 0.0, 0.0)));
    REQUIRE(!root.IsNull());
    CHECK(script.Passed(script.Run("Follows", root), "Follows.Passed", 3));
    REQUIRE(game.Frames(1));
    const AudioListenerPlace followed = game.Audio().Listener();
    // 차이는 합친 회전(yaw 90°)으로 돌린다.
    CHECK(SamePlace(followed.position, Vec3d(100.0, 50.0, 0.0)));
    CHECK(SamePlace(followed.rotation.RotateVector(Vec3d(1.0, 0.0, 0.0)), Vec3d(0.0, 1.0, 0.0)));
    REQUIRE(followed.attenuationPosition.HasValue());
    CHECK(SamePlace(*followed.attenuationPosition, Vec3d(100.0, 0.0, 10.0)));

    CHECK(script.Passed(script.Run("Fixes"), "Fixes.Passed", 1));
    REQUIRE(game.Frames(1));
    CHECK(game.Audio().Listener().position == Vec3d(1.0, 2.0, 3.0));
    CHECK(!game.Audio().Listener().attenuationPosition);

    REQUIRE(!script.Run("Clears").IsNull() && game.Frames(1));
    CHECK(!game.Listener().HasListenerOverride() && !game.Listener().HasAttenuationOverride());
    CHECK(game.HearsFromCamera());
    CHECK(logs.Has(0));
}

// 거절한 값은 거짓이고 Warning이 하나씩 남으며, 전에 정한 것이 그대로다. Sparks는 비유한 값을 만들
// 때 fault라 스크립트로는 넘길 수 없으므로 같은 객체를 C++에서 부른다.
TEST(GameplayAudio_ScriptSystemReportsRefusedValues) {
    ListenerLogs logs;
    ScriptGame script;
    REQUIRE(script.Begin());
    CHECK(script.Passed(script.Run("Fixes"), "Fixes.Passed", 1));
    World& world = script.game.Current();
    auto* const scripts = world.GetSubsystem<ScriptWorldSubsystem>();
    REQUIRE(scripts != nullptr);
    const ObjectHandle system = scripts->FindOrCreateSystem(TypeIdOf<PlayerListenerSystem>());
    const double bad = platform::PlatformMath::Infinity<double>();
    const auto refused =
        world.With<PlayerListenerSystem>(system, [&](const PlayerListenerSystem& value) noexcept {
            return !value.SetListenerOverride({}, Vec3d(bad, 0.0, 0.0), Rotator<double>()) &&
                   !value.SetAttenuationOverride({}, Vec3d(0.0, bad, 0.0));
        });
    CHECK(refused && refused.Value());
    REQUIRE(script.game.Frames(1));
    CHECK(script.game.Audio().Listener().position == Vec3d(1.0, 2.0, 3.0));
    CHECK(logs.Has(2));
}

} // namespace rocks::test::player_listener_script_tests_file

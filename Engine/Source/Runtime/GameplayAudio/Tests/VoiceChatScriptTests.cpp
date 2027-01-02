#include "PlayerListenerTestSupport.h"

#include <Core/Text/StringBuilder.h>
#include <EngineAudio/Tests/VoiceChatTestSupport.h>
#include <GameplayAudio/Script/VoiceChatSystem.generated.h>
#include <GameplayAudio/Script/VoiceChatSystem.h>
#include <ScriptRuntime/Tests/NamedProgramTestSupport.h>

// Sparks가 쓰는 VoiceChatSystem의 시험이다(Docs/Design/AudioSystem 3.70.5절).
namespace rocks::test::voice_chat_script_tests_file {

using namespace gameplay_audio_test;
using interaction_test::InteractionScriptSession;

namespace {

constexpr StringView VoiceScriptSchema =
    R"({ "format": 1, "package": "Rocks", "module": "Fixture", "types": [
{ "name": "Component", "id": @{Component}, "kind": "object" },
{ "name": "Actor", "id": @{Actor}, "kind": "object", "scriptExtensible": true },
{ "name": "ScriptWorldSystem", "id": @{ScriptWorldSystem}, "kind": "object" },
{ "name": "World", "id": @{World}, "kind": "object", "functions": [
  { "name": "System", "id": @{World:System}, "typeParameters": [ { "name": "T", "constraint": "ScriptWorldSystem" } ], "returns": "T", "pure": true } ] },
{ "name": "VoiceChatSystem", "id": @{VoiceChatSystem}, "kind": "object", "base": "ScriptWorldSystem", "functions": [
  { "name": "StartVoice", "id": @{VoiceChatSystem:StartVoice}, "returns": "bool" },
  { "name": "StopVoice", "id": @{VoiceChatSystem:StopVoice} },
  { "name": "SetTalking", "id": @{VoiceChatSystem:SetTalking}, "parameters": [ { "name": "talking", "type": "bool" } ] },
  { "name": "SetMuted", "id": @{VoiceChatSystem:SetMuted}, "parameters": [ { "name": "muted", "type": "bool" } ] },
  { "name": "IsMuted", "id": @{VoiceChatSystem:IsMuted}, "returns": "bool", "pure": true },
  { "name": "IsTalking", "id": @{VoiceChatSystem:IsTalking}, "returns": "bool", "pure": true },
  { "name": "LocalLevel", "id": @{VoiceChatSystem:LocalLevel}, "returns": "float32", "pure": true } ] }
] })";

// Passed는 참으로 끝난 확인의 bit다.
constexpr StringView ScriptText =
    R"spark(class Opens : Actor {
    var Passed: int32 = 0;

    on Start() {
        let voice = World.System<VoiceChatSystem>();
        if (voice.StartVoice()) {
            Passed = Passed + 1;
        }
        voice.SetMuted(true);
        if (voice.IsMuted()) {
            Passed = Passed + 2;
        }
        voice.SetMuted(false);
        if (voice.IsMuted()) {
            Passed = Passed + 4;
        }
        if (voice.IsTalking()) {
            Passed = Passed + 8;
        }
        if (voice.LocalLevel() > 0.0) {
            Passed = Passed + 16;
        }
        voice.SetTalking(true);
    }
}

class Closes : Actor {
    on Start() {
        World.System<VoiceChatSystem>().StopVoice();
    }
}
)spark";

constexpr StringView ScriptNames[] = {"Opens", "Opens.Passed", "Closes"};

constexpr script_runtime::NamedProgram Program{ScriptText, ScriptNames};

// 가짜 마이크와 codec이 있는 게임이다. withVoice가 거짓이면 음성 채팅이 없는 엔진이다.
struct VoiceGame {
    explicit VoiceGame(bool withVoice) noexcept
        : compiled(allocator),
          registered(test::ProcessModules().Services().Register(codecs).IsOk()),
          game(true, true, withVoice ? &Capture() : nullptr) {
    }

    ~VoiceGame() {
        if (registered) {
            (void)test::ProcessModules().Services().Unregister(codecs);
        }
    }

    const audio::AudioCaptureBackendRegistry& Capture() noexcept {
        permission.SetState(audio::AudioCapturePermission::Granted);
        host.Register(capture);
        return capture;
    }

    // className을 만들고 한 프레임을 돌린다.
    ObjectHandle Run(StringView className) noexcept {
        World& world = game.Current();
        const auto made = world.SpawnActorDeferred(Program.ClassId(className));
        return made && world.FinishSpawning(made.Value()) && game.Frames(1) ? made.Value()
                                                                            : ObjectHandle{};
    }

    bool Begin() noexcept {
        if (!registered || !game.Begin(Vec3d())) {
            return false;
        }

        codecs.Set(&voice_chat_test::MakeTestEncoder, &voice_chat_test::MakeTestDecoder);
        const sparks::BytecodeModule* const module = script_runtime::CompileProgram(
            game.Current().Objects().Types(), allocator, compiled, Program, VoiceScriptSchema,
            Span<const script_runtime::NamedTypeId>());
        auto* const scripts = game.engine->GetSubsystem<InteractionScriptSession>();
        if (module == nullptr || scripts == nullptr) {
            return false;
        }

        StringBuilder<256> reason(allocator);
        return scripts->Session().AddModule(*module, reason) ||
               script_runtime::FailWith("module", reason.View());
    }

    bool Passed(int64 bits) noexcept {
        World& world = game.Current();
        const ObjectHandle actor = Run("Opens");
        return !actor.IsNull() &&
               script_runtime::IntFieldIs(world.Objects(), world.Access(), allocator, actor,
                                          Program.IdOf("Opens.Passed"), bits);
    }

    SystemAllocator allocator;
    audio::NullAudioCapturePermission permission;
    audio::NullAudioCaptureHost host{permission};
    audio::AudioCaptureBackendRegistry capture;
    voicechat::VoiceCodecRegistry codecs;
    script_runtime::Compiled compiled;
    // 엔진은 시작할 때 codec 등록부를 찾으므로 game보다 먼저 등록한다.
    bool registered = false;
    ListenerGame game;
};

} // namespace

TEST(GameplayAudio_ScriptsControlTheMicrophone) {
    ListenerLogs logs;
    VoiceGame script(true);
    REQUIRE(script.Begin());
    auto* const voice = script.game.engine->GetSubsystem<VoiceChatSubsystem>();
    REQUIRE(voice != nullptr);
    CHECK(script.Passed(3));
    CHECK(voice->InputState() == VoiceInputState::Open);
    CHECK(!script.Run("Closes").IsNull());
    CHECK(voice->InputState() == VoiceInputState::Stopped);
    CHECK(logs.Has(0));

    // 열지 못하면 거짓이고 까닭이 로그에 남는다.
    script.permission.SetState(audio::AudioCapturePermission::Denied);
    CHECK(script.Passed(2));
    CHECK(voice->InputState() == VoiceInputState::Denied);
    CHECK(logs.Has(1));
}

// 음성 채팅이 없는 엔진(전용 서버)에서는 아무 일도 하지 않는다.
TEST(GameplayAudio_ScriptsRunWithoutVoiceChat) {
    ListenerLogs logs;
    VoiceGame script(false);
    REQUIRE(script.Begin());
    CHECK(script.Passed(0));
    CHECK(!script.Run("Closes").IsNull());
    CHECK(logs.Has(0));
}

} // namespace rocks::test::voice_chat_script_tests_file

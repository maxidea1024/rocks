#pragma once

#include <Core/Diagnostics/LogSystem.h>
#include <Core/Diagnostics/RuntimeLogSink.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Engine/Engine.h>
#include <EngineAudio/AudioEngineSubsystem.h>
#include <EngineAudio/AudioWorldSubsystem.h>
#include <EngineAudio/Tests/AudioEngineTestSupport.h>
#include <EngineAudio/VoiceChatSubsystem.h>
#include <Gameplay/Camera/CameraDirector.generated.h>
#include <Gameplay/Camera/CameraDirector.h>
#include <Gameplay/GameInstance.generated.h>
#include <Gameplay/GameInstanceClient.h>
#include <Gameplay/LocalPlayer.generated.h>
#include <Gameplay/LocalPlayer.h>
#include <Gameplay/Pawn.generated.h>
#include <Gameplay/Pawn.h>
#include <Gameplay/PlayerController.generated.h>
#include <Gameplay/PlayerController.h>
#include <GameplayAudio/PlayerListenerSubsystem.h>
#include <GameplayInteractions/Tests/InteractionScriptSession.h>
#include <ScriptWorld/ScriptWorldSubsystem.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/SceneComponent.h>
#include <World/World.h>

// 소리를 듣는 로컬 플레이어가 있는 게임이다(Docs/Design/AudioSystem 3.64.7절).
namespace rocks::gameplay_audio_test {

inline constexpr double FrameSeconds = 1.0 / 60.0;

// 루트가 있는 Pawn이다.
class ListenerTestPawn final : public Pawn {
    ROCKS_NATIVE_TYPE(ListenerTestPawn, Pawn, 0x41d7e08c5b3a4f96ull, 0x9c2be5710d84a63full)

public:
    explicit ListenerTestPawn(Allocator& allocator) noexcept : Pawn(allocator) {
        autoPossessAi = AutoPossessAi::Disabled;
    }

    Result<void> OnAwake() noexcept override {
        auto root = GetWorld().AddComponent<SceneComponent>(Handle());
        return root ? SetRootComponent(root.Value()) : Result<void>::Failure(root.Error());
    }
};

inline Result<void> RegisterListenerTestTypes(TypeRegistry& types) noexcept {
    const auto pawn = RegisterNativeClass<ListenerTestPawn>(types);
    return pawn ? Result<void>::Success() : Result<void>::Failure(pawn.Error());
}

// GameplayAudio가 남긴 Warning과 Error를 센다. 로그를 손으로 내보낸다. 엔진보다 먼저 만든다.
class ListenerLogs final : public RuntimeLogSink {
public:
    ListenerLogs() noexcept
        : system_(allocator_, MakeConfig()),
          started_(system_.Start().IsOk() && system_.AddSink(*this).IsOk()), installed_(system_) {
    }

    Result<void> Write(const LogEvent& event) noexcept override {
        const bool counts = event.category == "GameplayAudio" &&
                            (event.level == LogLevel::Warning || event.level == LogLevel::Error);
        count_ += counts ? 1u : 0u;
        return Result<void>::Success();
    }

    // 지금까지 남은 수가 expected인지다.
    bool Has(uint32 expected) noexcept {
        (void)system_.Pump();
        return started_ && count_ == expected;
    }

private:
    static LogSystemConfig MakeConfig() noexcept {
        LogSystemConfig config;
        config.mode = LogMode::Manual;
        config.globalMinimum = LogLevel::Info;
        return config;
    }

    SystemAllocator allocator_;
    uint32 count_ = 0;
    LogSystem system_;
    bool started_ = false;
    LogInstallScope installed_;
};

// 소수 오차까지 같은지다.
inline bool SamePlace(const Vec3d& left, const Vec3d& right) noexcept {
    return (left - right).Length() < 1.0e-6;
}

struct ListenerGame {
    // withAudio가 거짓이면 엔진 오디오가 없는 실행이다(전용 서버). withScripts면 Sparks를 돌린다.
    // capture가 있으면 그 마이크로 음성 채팅을 켠다(game보다 오래 산다).
    explicit ListenerGame(bool withAudio = true, bool withScripts = false,
                          const audio::AudioCaptureBackendRegistry* capture = nullptr) noexcept
        : options(OptionsWith(capture)) {
        uint32 engineTypeCount = 0;
        if (withAudio) {
            engineTypes[engineTypeCount++] = AudioEngineSubsystemType();
        }

        if (capture != nullptr) {
            engineTypes[engineTypeCount++] = VoiceChatSubsystemType();
        }

        if (withScripts) {
            engineTypes[engineTypeCount++] =
                MakeSubsystemType<EngineSubsystem, interaction_test::InteractionScriptSession>(
                    "ListenerScripts");
        }

        game.defaultMap.name = "Arena";
        game.worldSubsystems = Span<const WorldSubsystemType>(worldTypes, withScripts ? 3u : 2u);
        config.modules = &test::ProcessModules();
        config.subsystems = Span<const EngineSubsystemType>(engineTypes, engineTypeCount);
        config.fixedFrameDeltaSeconds = FrameSeconds;
        config.registerTypes = &RegisterListenerTestTypes;
        auto madeClient = UniquePtr<GameInstanceClient>::TryMake(allocator, allocator, game);
        auto madeEngine = UniquePtr<Engine>::TryMake(allocator, allocator);
        if (!madeClient || !madeEngine) {
            return;
        }

        client = Move(madeClient.Value());
        engine = Move(madeEngine.Value());
        config.client = client.Get();
        started = options.Registered() && engine->Initialize(config).IsOk();
    }

    static AudioEngineHostOptions
    OptionsWith(const audio::AudioCaptureBackendRegistry* capture) noexcept {
        AudioEngineHostOptions made = engine_audio_test::DeterministicOptions(true);
        made.captureRegistry = capture;
        return made;
    }

    ~ListenerGame() {
        if (engine) {
            CHECK(engine->Shutdown());
        }

        engine.Reset();
        client.Reset();
    }

    // location에 선 Pawn을 플레이어가 조종한다. 카메라는 그 눈높이에 선다.
    bool Begin(const Vec3d& location) noexcept {
        if (!started) {
            return false;
        }

        pawn = Spawn(location);
        const auto possessed =
            Current().With<PlayerController>(Controller(), [&](PlayerController& player) noexcept {
                return player.Possess(pawn).IsOk();
            });
        return !pawn.IsNull() && possessed && possessed.Value() && Frames(2);
    }

    World& Current() noexcept {
        const auto world = client->WithInstance([](GameInstance& instance) noexcept {
            return reinterpret_cast<uptr>(instance.CurrentWorld());
        });
        return *reinterpret_cast<World*>(world.Value());
    }

    AudioWorldSubsystem& Audio() noexcept {
        return *Current().GetSubsystem<AudioWorldSubsystem>();
    }

    PlayerListenerSubsystem& Listener() noexcept {
        return *Current().GetSubsystem<PlayerListenerSubsystem>();
    }

    ObjectHandle Controller() noexcept {
        ObjectHandle controller;
        (void)client->WithInstance([&](GameInstance& instance) noexcept {
            const auto found = instance.WithLocalPlayer(
                instance.LocalPlayerAt(0),
                [](LocalPlayer& local) noexcept { return local.PlayerControllerHandle(); });
            controller = found ? found.Value() : ObjectHandle();
            return true;
        });
        return controller;
    }

    ObjectHandle Spawn(const Vec3d& location) noexcept {
        const auto made = Current().SpawnActor<ListenerTestPawn>();
        return made && MoveTo(RootOf(made.Value()), location) ? made.Value() : ObjectHandle{};
    }

    ObjectHandle RootOf(ObjectHandle actor) noexcept {
        const auto root = Current().With<Actor>(
            actor, [](Actor& value) noexcept { return value.RootComponent(); });
        return root ? root.Value() : ObjectHandle{};
    }

    bool MoveTo(ObjectHandle component, const Vec3d& location,
                const Quatd& rotation = Quatd::Identity()) noexcept {
        const auto moved =
            Current().With<SceneComponent>(component, [&](SceneComponent& scene) noexcept {
                return scene.SetRelativeLocation(location).IsOk() &&
                       scene.SetRelativeRotation(rotation).IsOk();
            });
        return moved && moved.Value();
    }

    // 플레이어의 CameraDirector로 run을 부른다.
    template <class Run>
    bool Camera(Run&& run) noexcept {
        const auto director =
            Current().With<PlayerController>(Controller(), [](PlayerController& player) noexcept {
                return player.CameraDirectorHandle();
            });
        return director &&
               Current().With<CameraDirector>(director.Value(), Forward<Run>(run)).IsOk();
    }

    CameraView OutputView() noexcept {
        CameraView view;
        CHECK(Camera([&](const CameraDirector& camera) noexcept { view = camera.OutputView(); }));
        return view;
    }

    bool Frames(uint32 count) noexcept {
        for (uint32 frame = 0; frame < count; ++frame) {
            if (!engine->RunFrame()) {
                return false;
            }
        }

        return true;
    }

    // 듣는 자리가 화면에 그리는 시점인지다.
    bool HearsFromCamera() noexcept {
        const CameraView view = OutputView();
        const AudioListenerPlace place = Audio().Listener();
        return place.position == view.location &&
               SamePlace(place.rotation.RotateVector(Vec3d(1.0, 0.0, 0.0)),
                         view.rotation.ToQuaternion().RotateVector(Vec3d(1.0, 0.0, 0.0)));
    }

    SystemAllocator allocator;
    engine_audio_test::HostOptionsScope options;
    EngineSubsystemType engineTypes[3];
    const WorldSubsystemType worldTypes[3] = {
        AudioWorldSubsystem::Type(), PlayerListenerSubsystem::Type(), ScriptWorldSubsystem::Type()};
    GameInstanceConfig game;
    EngineConfig config;
    UniquePtr<GameInstanceClient> client;
    UniquePtr<Engine> engine;
    ObjectHandle pawn;
    bool started = false;
};

} // namespace rocks::gameplay_audio_test

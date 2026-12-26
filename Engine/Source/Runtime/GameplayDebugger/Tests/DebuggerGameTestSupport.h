#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Text/StringBuilder.h>
#include <Core/Text/StringView.h>
#include <Core/Time/GameClock.h>
#include <Engine/Engine.h>
#include <Gameplay/GameInstance.generated.h>
#include <Gameplay/GameInstanceClient.h>
#include <Gameplay/LocalPlayer.generated.h>
#include <Gameplay/LocalPlayer.h>
#include <Gameplay/Pawn.generated.h>
#include <Gameplay/Pawn.h>
#include <Gameplay/PlayerController.generated.h>
#include <Gameplay/PlayerController.h>
#include <GameplayDebugger/GameplayDebuggerCatalog.h>
#include <GameplayDebugger/GameplayDebuggerReport.h>
#include <GameplayDebugger/GameplayDebuggerSubsystem.h>
#include <Input/InputEvent.h>
#include <Input/InputState.h>
#include <Platform/Fatal.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/ActorRegeneration.h>
#include <World/Debug/DebugDrawView.h>
#include <World/Debug/DebugTextBatch.h>
#include <World/Debug/DebugTextSubsystem.h>
#include <World/Debug/LineBatchSubsystem.h>
#include <World/SceneComponent.generated.h>
#include <World/SceneComponent.h>
#include <World/World.h>

#include <cstdio>

// 디버거가 있는 게임을 돌리는 시험의 공용 부분이다(Docs/Design/GameplayDebugger 3.8절).
namespace rocks::test {

ModuleLoader& ProcessModules() noexcept;

namespace gameplay_debugger_test {

inline constexpr double FrameSeconds = 1.0 / 60.0;

// 루트가 있는 Pawn이다. AI가 조종하지 않는다.
class DebuggerTestPawn final : public Pawn {
    ROCKS_NATIVE_TYPE(DebuggerTestPawn, Pawn, 0x7be1d2064f9a4c35ull, 0x8d3f60a1c9e7b254ull)

public:
    explicit DebuggerTestPawn(Allocator& allocator) noexcept : Pawn(allocator) {
        autoPossessAi = AutoPossessAi::Disabled;
    }

    Result<void> OnAwake() noexcept override {
        auto root = GetWorld().AddComponent<SceneComponent>(Handle());
        return root ? SetRootComponent(root.Value()) : Result<void>::Failure(root.Error());
    }
};

inline Result<void> RegisterDebuggerTestTypes(TypeRegistry& types) noexcept {
    const auto pawn = RegisterNativeClass<DebuggerTestPawn>(types);
    return pawn ? Result<void>::Success() : Result<void>::Failure(pawn.Error());
}

// 로컬 플레이어가 Pawn을 조종하는 게임이다. 디버거는 catalog의 항목을 보인다. 항목은 Start 전에
// 올린다.
struct DebuggerGame {
    DebuggerGame() noexcept : catalog(allocator) {
        game.timeStep = {FrameSeconds, 0.25, 8};
        game.defaultMap.name = "Arena";
        game.worldSubsystems = Span<const WorldSubsystemType>(subsystems);
        config.modules = &ProcessModules();
        config.fixedFrameDeltaSeconds = FrameSeconds;
        config.registerTypes = &RegisterDebuggerTestTypes;
    }

    ~DebuggerGame() {
        Stop();
    }

    void Add(Span<const GameplayDebuggerCategoryType> types) noexcept {
        if (!catalog.Add("Tests", types)) {
            platform::Fatal("Test categories could not be offered");
        }

        offered = types;
    }

    // 게임을 시작하고 카메라가 자리를 잡을 때까지 돌린다. connects가 거짓이면 디버거를 잇지 않는다.
    void Start(bool connects = true) noexcept {
        auto madeClient = UniquePtr<GameInstanceClient>::TryMake(allocator, allocator, game);
        auto madeEngine = UniquePtr<Engine>::TryMake(allocator, allocator);
        if (!madeClient || !madeEngine) {
            platform::Fatal("Test game could not be made");
        }

        client = Move(madeClient.Value());
        engine = Move(madeEngine.Value());
        config.client = client.Get();
        const bool isStarted =
            engine->Initialize(config).IsOk() && Instance([&](GameInstance& instance) noexcept {
                return (!connects || Debugger().Connect(instance, catalog).IsOk()) &&
                       instance.SetLocalPlayerInput(instance.LocalPlayerAt(0), &keyboard).IsOk();
            });
        if (!isStarted) {
            platform::Fatal("Test game could not be started");
        }

        own = Spawn(Vec3d());
        if (!Controller(
                [&](PlayerController& value) noexcept { return value.Possess(own).IsOk(); })) {
            platform::Fatal("Test pawn could not be possessed");
        }

        Frames(2);
        if (!Controller([&](PlayerController& value) noexcept {
                Rotator<double> rotation;
                return value.PlayerViewPoint(viewLocation, rotation);
            })) {
            platform::Fatal("Test player has no view");
        }
    }

    void Stop() noexcept {
        if (engine) {
            CHECK(Instance([](GameInstance& instance) noexcept {
                return instance.LocalPlayerCount() == 0 ||
                       instance.SetLocalPlayerInput(instance.LocalPlayerAt(0), nullptr).IsOk();
            }));
            CHECK(engine->Shutdown());
        }

        engine.Reset();
        client.Reset();
        catalog.Remove(offered);
    }

    // GameInstance로 run을 부른 참거짓이다.
    template <class Run>
    bool Instance(Run run) noexcept {
        const auto result = client->WithInstance(run);
        return result && result.Value();
    }

    rocks::World& World() noexcept {
        const auto world = client->WithInstance([](GameInstance& instance) noexcept {
            return reinterpret_cast<uptr>(instance.CurrentWorld());
        });
        return *reinterpret_cast<rocks::World*>(world.Value());
    }

    GameplayDebuggerSubsystem& Debugger() noexcept {
        auto* const debugger = World().GetSubsystem<GameplayDebuggerSubsystem>();
        if (debugger == nullptr) {
            platform::Fatal("Test world has no gameplay debugger");
        }

        return *debugger;
    }

    ObjectHandle ControllerHandle() noexcept {
        ObjectHandle controller;
        (void)Instance([&](GameInstance& instance) noexcept {
            const auto found = instance.WithLocalPlayer(
                instance.LocalPlayerAt(0),
                [](LocalPlayer& local) noexcept { return local.PlayerControllerHandle(); });
            controller = found ? found.Value() : ObjectHandle();
            return true;
        });
        return controller;
    }

    // 플레이어의 PlayerController로 run을 부른 참거짓이다.
    template <class Run>
    bool Controller(Run run) noexcept {
        const auto result = World().With<PlayerController>(ControllerHandle(), run);
        return result && result.Value();
    }

    ObjectHandle Spawn(const Vec3d& location) noexcept {
        const auto pawn = World().SpawnActor<DebuggerTestPawn>();
        if (!pawn) {
            platform::Fatal("Test pawn could not be spawned");
        }

        ObjectHandle root;
        (void)World().With<Pawn>(pawn.Value(),
                                 [&](Pawn& value) noexcept { root = value.RootComponent(); });
        const auto moved = World().With<SceneComponent>(root, [&](SceneComponent& value) noexcept {
            return value.SetRelativeLocation(location).IsOk();
        });
        if (!moved || !moved.Value()) {
            platform::Fatal("Test pawn could not be moved");
        }

        return pawn.Value();
    }

    // 시점에서 앞으로 forward, 오른쪽으로 right만큼 떨어진 Pawn이다.
    ObjectHandle SpawnInView(double forward, double right = 0.0) noexcept {
        return Spawn(viewLocation + Vec3d(forward, right, 0.0));
    }

    // 입력 없이 count 프레임을 돌린다.
    void Frames(uint32 count) noexcept {
        for (uint32 index = 0; index < count; ++index) {
            Send({});
        }
    }

    // events를 받은 프레임 하나를 돌린다.
    void Send(Span<const input::InputEvent> events) noexcept {
        keyboard.BeginFrame(events);
        if (!engine->RunFrame()) {
            platform::Fatal("Test frame could not be run");
        }
    }

    void Press(input::Key key) noexcept {
        const input::InputEvent down = input::InputEvent::KeyDown(key);
        Send(Span<const input::InputEvent>(&down, 1));
    }

    void Release(input::Key key) noexcept {
        const input::InputEvent up = input::InputEvent::KeyUp(key);
        Send(Span<const input::InputEvent>(&up, 1));
    }

    void Tap(input::Key key) noexcept {
        Press(key);
        Release(key);
    }

    // 디버거가 플레이어의 화면에 쓴 글이다. 줄마다 끝에 줄바꿈이 있다. 다음 부름까지 유효하다.
    StringView Screen(uint32 player = 0) noexcept {
        DebugDrawView view;
        view.location = viewLocation;
        view.player = player;
        auto* const texts = World().GetSubsystem<DebugTextSubsystem>();
        texts->DrawSources(&view);
        screen.Clear();
        const DebugTextBatch& batch = texts->SourceBatch();
        for (const DebugTextLine& line : batch.Lines()) {
            for (const DebugTextRun& run : batch.RunsOf(line)) {
                screen.Append(batch.TextOf(run));
            }

            screen.Append("\n");
        }

        return screen.View();
    }

    // 화면에 part가 있는지다. 없으면 화면을 출력한다.
    bool Shows(StringView part) noexcept {
        const bool found = Screen().Contains(part, StringComparison::CaseSensitive);
        if (!found) {
            printf("  the screen is\n%s", screen.CString());
        }

        return found;
    }

    SystemAllocator allocator;
    GameplayDebuggerCatalog catalog;
    Span<const GameplayDebuggerCategoryType> offered;
    const WorldSubsystemType subsystems[3] = {
        LineBatchSubsystem::Type(), DebugTextSubsystem::Type(), GameplayDebuggerSubsystem::Type()};
    GameInstanceConfig game;
    EngineConfig config;
    input::InputState keyboard;
    UniquePtr<GameInstanceClient> client;
    UniquePtr<Engine> engine;
    // 플레이어가 조종하는 Pawn이다.
    ObjectHandle own;
    // 플레이어의 시점이다. +X를 본다.
    Vec3d viewLocation;
    StringBuilder<4096> screen{allocator};
};

struct HandlePair {
    ObjectHandle from;
    ObjectHandle to;
};

inline ObjectHandle RemapPair(void* user, ObjectHandle old) noexcept {
    const HandlePair& pair = *static_cast<const HandlePair*>(user);
    return pair.from == old ? pair.to : old;
}

// 에디터가 클래스를 다시 만들 때처럼 actor를 새 객체로 바꾼다. 실패하면 null이다.
inline ObjectHandle Regenerate(DebuggerGame& scene, ObjectHandle actor) noexcept {
    rocks::World& world = scene.World();
    ActorRegenerationRecord record(scene.allocator);
    if (!world.CaptureActorRegeneration(actor, record) ||
        !world.EndActorsForRegeneration(Span<const ObjectHandle>(&actor, 1))) {
        return {};
    }

    const auto fresh = world.SpawnActorForRegeneration(record.type, record);
    if (!fresh) {
        return {};
    }

    HandlePair pair{actor, fresh.Value()};
    const bool isDone =
        world.RestoreActorRegeneration(fresh.Value(), record, &RemapPair, &pair).IsOk() &&
        world.RemapRegeneratedHandles(&RemapPair, &pair).IsOk() &&
        world.FinishSpawning(fresh.Value()).IsOk();
    return isDone ? fresh.Value() : ObjectHandle();
}

} // namespace gameplay_debugger_test
} // namespace rocks::test

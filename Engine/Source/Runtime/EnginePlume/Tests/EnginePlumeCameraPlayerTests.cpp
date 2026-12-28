#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <Core/Diagnostics/LogSystem.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <Engine/Engine.h>
#include <EnginePlume/PlumeEditorView.h>
#include <EnginePlume/PlumeWorldSubsystem.h>
#include <Gameplay/Ai/AiController.generated.h>
#include <Gameplay/Ai/AiController.h>
#include <Gameplay/Camera/CameraDirector.generated.h>
#include <Gameplay/Camera/CameraDirector.h>
#include <Gameplay/GameDirector.generated.h>
#include <Gameplay/GameDirector.h>
#include <Gameplay/GameInstance.generated.h>
#include <Gameplay/GameInstanceClient.h>
#include <Gameplay/LocalPlayer.generated.h>
#include <Gameplay/PlayerController.generated.h>
#include <Gameplay/PlayerController.h>
#include <Gameplay/PlayerSceneView.h>
#include <Plume/PlumeLimits.h>
#include <Plume/PlumeSystemInstance.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/Camera/CameraComponent.h>
#include <World/Camera/NearClipPlane.h>
#include <World/SceneComponent.generated.h>
#include <World/SceneComponent.h>

#include "EnginePlumeCameraHarness.h"
#include "EnginePlumeTestSupport.h"

// 시험 실행기(Programs/FoundationTests/Private/Main.cpp)가 정의한다.
namespace rocks::test {
ModuleLoader& ProcessModules() noexcept;
} // namespace rocks::test

// PU8g1 CameraPort local player 시험이다(Docs/Design/Plume/09-DataPorts/09.18-Pu8g1CameraPort.ko.md
// 9.18.4·9.18.6·9.18.10절 "World 시험"): 게임
// World(GameInstance·PlayerController·CameraDirector)에서 playerControllerIndex 0·1이 각자의
// 카메라를 읽고(LWC tile 기준 위치·회전·FOV·viewport·near), AI·local player 없는 PlayerController는
// 번호를 받지 않으며, 범위 밖·음수 번호와 CameraDirector 없는 player는 경고 한 줄 뒤 0이다. player
// 카메라가 편집기 시점을 이긴다. LateUpdate tick은 같은 프레임 CameraUpdate 뒤의 View()를,
// PrePhysics tick은 앞 프레임 값을 읽는다.
namespace engine_plume_camera_player_tests_file {

using namespace rocks;
using namespace rocks::engine_plume_test;
using namespace rocks::engine_plume_camera_test;

constexpr double Step = 1.0 / 60.0;
constexpr double FirstFov = 70.0;
constexpr double SecondFov = 100.0;
constexpr Vec2 FirstViewport = Vec2(1280.0f, 720.0f);
constexpr Vec3d FirstSpot = Vec3d(500.0, 0.0, 100.0);
constexpr Vec3d SecondSpot = Vec3d(-300.0, 800.0, 50.0);
constexpr int32 FirstPlayer = 0;
constexpr int32 SecondPlayer = 1;
constexpr int32 MissingPlayer = 2;
constexpr int32 NegativePlayer = -1;
constexpr int32 SecondControllerId = 1;
// 효과 자리(tile (3, −1, 0) — 9.18.4절 위치는 tile 기준).
constexpr double FarX = 3.4;
constexpr double FarY = -1.2;
constexpr Vec3 FarTile = Vec3(3.0f, -1.0f, 0.0f);
// 이번 프레임 시험의 프레임 수와 프레임마다 옮기는 거리다.
constexpr uint32 MovingFrames = 4;
constexpr double MoveStep = 250.0;

constexpr const char* NoCameraWarning =
    "Plume port CameraPort of system {System} found no camera; camera values are zero";
constexpr const char* NoDirectorWarning =
    "Plume port CameraPort of system {System} found no CameraDirector for local player {Index}";

// view target 자리 Actor다(뿌리 SceneComponent).
class CameraSpot final : public Actor {
    ROCKS_NATIVE_TYPE(CameraSpot, Actor, 0x43870f55dcd67cd2ull, 0x2c1a4cf3040bad0cull)

public:
    explicit CameraSpot(Allocator& allocator) noexcept : Actor(allocator) {
    }

    Result<void> OnAwake() noexcept override {
        auto root = GetWorld().AddComponent<SceneComponent>(Handle());
        if (!root) {
            return Result<void>::Failure(root.Error());
        }

        return SetRootComponent(root.Value());
    }
};

// 이번 프레임 시험의 기록이다(프레임 번호마다).
struct FrameRecord {
    CameraHarness* early = nullptr;
    CameraHarness* late = nullptr;
    ObjectHandle director;
    ObjectHandle spot;
    uint32 frames = 0;
    Vec3 earlyLocation[MovingFrames];
    Vec3 lateLocation[MovingFrames];
    Vec3d viewLocation[MovingFrames];
};

FrameRecord frameRecord;

// PrePhysics에서 앞 tick 하나(requireCurrentFrameData 거짓)를 돌리고 자리를 옮기며, LateUpdate에서
// 다른 앞 tick(참)을 돌리고 그 프레임 View()를 적는다.
class FrameCameraReader final : public Actor {
    ROCKS_NATIVE_TYPE(FrameCameraReader, Actor, 0x27e9aaacc4d34c3aull, 0x774923a42b08ecf9ull)

public:
    explicit FrameCameraReader(Allocator& allocator) noexcept : Actor(allocator) {
        PrimaryTick().tick = true;
        PrimaryTick().lateTick = true;
    }

    void OnTick(const TickContext&) noexcept override {
        FrameRecord& record = frameRecord;
        if (record.early == nullptr || record.frames >= MovingFrames) {
            return;
        }

        CHECK(!record.early->Tick());
        record.earlyLocation[record.frames] = record.early->State().cameraLocation;
        const Vec3d next = FirstSpot + Vec3d(MoveStep * (record.frames + 1), 0.0, 0.0);
        CHECK(GetWorld().With<Actor>(
            record.spot, [&](Actor& spot) noexcept { return spot.SetActorLocation(next); }));
    }

    void OnLateTick(const TickContext&) noexcept override {
        FrameRecord& record = frameRecord;
        if (record.late == nullptr || record.frames >= MovingFrames) {
            return;
        }

        CHECK(!record.late->Tick());
        record.lateLocation[record.frames] = record.late->State().cameraLocation;
        auto view =
            GetWorld().With<CameraDirector>(record.director, [](CameraDirector& camera) noexcept {
                return camera.View().location;
            });
        CHECK(view);
        record.viewLocation[record.frames] = view ? view.Value() : Vec3d();
        ++record.frames;
    }
};

Result<void> RegisterCameraTestTypes(TypeRegistry& types) noexcept {
    auto spot = RegisterNativeClass<CameraSpot>(types);
    if (!spot) {
        return Result<void>::Failure(spot.Error());
    }

    auto reader = RegisterNativeClass<FrameCameraReader>(types);
    if (!reader) {
        return Result<void>::Failure(reader.Error());
    }

    return Result<void>::Success();
}

// CameraDirectorTests.cpp의 Fixture와 같은 수명 순서다(Engine + GameInstanceClient). 시험
// 프로세스는 EnginePlume 모듈 시작의 catalog offer를 거치지 않으니 게임 World의 subsystem 목록에
// PlumeWorldSubsystem을 직접 넣는다(AiPerceptionTests.cpp의 PerceptionFixture와 같다).
struct Fixture {
    Fixture() noexcept {
        game.defaultDirectorType = ObjectTypeIdOf<GameDirector>();
        game.timeStep = {Step, 0.25, 8};
        game.defaultMap.name = "PlumeCamera";
        subsystems[0] = PlumeWorldSubsystem::Type();
        game.worldSubsystems = Span<const WorldSubsystemType>(subsystems, 1);
        config.modules = &test::ProcessModules();
        config.fixedFrameDeltaSeconds = Step;
        config.registerTypes = &RegisterCameraTestTypes;
        frameRecord = FrameRecord{};
    }

    ~Fixture() {
        frameRecord = FrameRecord{};
        data = SharedPtr<const PlumeSystemRuntimeData>();
        if (engine) {
            CHECK(engine->Shutdown().IsOk());
        }

        engine.Reset();
        client.Reset();
    }

    Result<void> Start() noexcept {
        auto madeClient = UniquePtr<GameInstanceClient>::TryMake(allocator, allocator, game);
        if (!madeClient) {
            return Result<void>::Failure(madeClient.Error());
        }

        client = Move(madeClient.Value());
        config.client = client.Get();
        auto madeEngine = UniquePtr<Engine>::TryMake(allocator, allocator);
        if (!madeEngine) {
            return Result<void>::Failure(madeEngine.Error());
        }

        engine = Move(madeEngine.Value());
        if (auto started = engine->Initialize(config); !started) {
            return started;
        }

        data = source.Make();
        return Result<void>::Success();
    }

    World& Current() noexcept {
        auto world = client->WithInstance([](GameInstance& instance) noexcept {
            return reinterpret_cast<uptr>(instance.CurrentWorld());
        });
        return *reinterpret_cast<World*>(world.Value());
    }

    PlumeWorldSubsystem* Plume() noexcept {
        return Current().GetSubsystem<PlumeWorldSubsystem>();
    }

    ObjectHandle PlayerAt(uint32 index) noexcept {
        auto player = client->WithInstance(
            [index](GameInstance& instance) noexcept { return instance.LocalPlayerAt(index); });
        return player ? player.Value() : ObjectHandle{};
    }

    ObjectHandle ControllerOf(ObjectHandle player) noexcept {
        auto controller = client->WithInstance([&](GameInstance& instance) noexcept {
            return instance.WithLocalPlayer(
                player, [](LocalPlayer& local) noexcept { return local.PlayerControllerHandle(); });
        });
        return controller ? controller.Value() : ObjectHandle{};
    }

    ObjectHandle DirectorOf(ObjectHandle controller) noexcept {
        auto director = Current().With<PlayerController>(
            controller, [](PlayerController& pc) noexcept { return pc.CameraDirectorHandle(); });
        return director ? director.Value() : ObjectHandle{};
    }

    ObjectHandle SpawnSpot(const Vec3d& location, const Rotator<double>& rotation) noexcept {
        auto spawned = Current().SpawnActor<CameraSpot>(
            SpawnParams::At(Transform(Quatd::Identity(), location, Vec3d::One())));
        Need(static_cast<bool>(spawned), "camera spot was not spawned");
        CHECK(Current().With<Actor>(spawned.Value(), [&](Actor& spot) noexcept {
            return spot.SetActorRotation(rotation);
        }));
        return spawned.Value();
    }

    // director가 spot을 보고 기본 fov가 fov다.
    void Aim(ObjectHandle director, ObjectHandle spot, double fov) noexcept {
        CHECK(Current().With<CameraDirector>(director, [&](CameraDirector& camera) noexcept {
            camera.SetViewTarget(spot);
            return camera.SetDefaultFov(fov);
        }));
    }

    CameraView ViewOf(ObjectHandle director) noexcept {
        auto view = Current().With<CameraDirector>(
            director, [](CameraDirector& camera) noexcept { return camera.View(); });
        Need(static_cast<bool>(view), "camera view was not read");
        return view.Value();
    }

    PlumeSystemInstance* AddEffect(const Vec3d& location) noexcept {
        PlumeInstanceSimSettings settings;
        settings.transform.translation = location;
        auto added = Plume()->AddEffect(data, PlumeLateUpdatePhase, {}, settings);
        Need(static_cast<bool>(added), "camera effect was not added");
        return Plume()->FindInstance(added.Value());
    }

    SystemAllocator allocator;
    WorldSubsystemType subsystems[1];
    GameInstanceConfig game;
    EngineConfig config;
    UniquePtr<GameInstanceClient> client;
    UniquePtr<Engine> engine;
    RuntimeSource source;
    SharedPtr<const PlumeSystemRuntimeData> data;
};

// UE ConvertWorldToSimulationPosition: FVector3f(World − tile × 크기).
Vec3 Simulation(const Vec3d& world, const Vec3& tile) noexcept {
    const Vec3d relative = world - Vec3d(tile) * static_cast<double>(PlumeLwcTileSize);
    return Vec3(static_cast<float>(relative.x), static_cast<float>(relative.y),
                static_cast<float>(relative.z));
}

// player 카메라 값이 view와 같은가(위치는 tile 기준).
bool ReadsView(CameraHarness& harness, const CameraView& view, const Vec3& tile,
               const Vec2& viewport) noexcept {
    const CameraPortInstanceData& state = harness.State();
    return state.cameraLocation == Simulation(view.location, tile) &&
           state.cameraRotation == view.rotation &&
           state.cameraFov == static_cast<float>(view.fov) && state.viewportSize == viewport &&
           state.nearClipPlane == static_cast<float>(GlobalPerspectiveNearClipPlane()) &&
           state.splitScreen == PlumeSplitScreenType::None;
}

bool ReadsZero(CameraHarness& harness) noexcept {
    const CameraPortInstanceData& state = harness.State();
    return state.cameraLocation == Vec3::Zero() && state.cameraRotation == Rotator<double>() &&
           state.cameraFov == 0.0f;
}

// local player 0·1이 각자의 카메라를 읽는다. AI·local player 없는 PlayerController는 번호를 받지
// 않고, 범위 밖·음수 번호는 경고 한 줄 뒤 0이다. player 카메라가 편집기 시점을 이기고, 카메라가
// 없으면 편집기 시점을 쓴다. CameraDirector가 없는 player는 경고 한 줄 뒤 0이다.
TEST(EnginePlumeCameraPort_LocalPlayers) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    World& world = fixture.Current();
    REQUIRE(fixture.Plume() != nullptr);
    BatchLogs logs;
    LogInstallScope installed(logs.logs);

    const ObjectHandle firstPlayer = fixture.PlayerAt(0);
    REQUIRE(!firstPlayer.IsNull());
    const ObjectHandle firstDirector = fixture.DirectorOf(fixture.ControllerOf(firstPlayer));
    REQUIRE(!firstDirector.IsNull());
    fixture.Aim(firstDirector, fixture.SpawnSpot(FirstSpot, Rotator<double>(-20.0, 30.0, 0.0)),
                FirstFov);

    // 번호를 받지 않는 Controller 둘을 둘째 player보다 앞에 둔다.
    REQUIRE(world.SpawnActor<AiController>());
    REQUIRE(world.SpawnActor<PlayerController>());
    auto created = fixture.client->WithInstance([](GameInstance& instance) noexcept {
        return instance.CreateLocalPlayer(SecondControllerId);
    });
    REQUIRE(created);
    const ObjectHandle secondDirector = fixture.DirectorOf(fixture.ControllerOf(created.Value()));
    REQUIRE(!secondDirector.IsNull());
    fixture.Aim(secondDirector, fixture.SpawnSpot(SecondSpot, Rotator<double>(10.0, -60.0, 5.0)),
                SecondFov);

    PlayerSceneView scene;
    scene.rectSize = FirstViewport;
    REQUIRE(fixture.client->WithInstance([&](GameInstance& instance) noexcept {
        return instance.SetLocalPlayerView(firstPlayer, scene);
    }));
    PlumeSystemInstance* instance =
        fixture.AddEffect(Vec3d(FarX * PlumeLwcTileSize, FarY * PlumeLwcTileSize, 0.0));
    REQUIRE(instance != nullptr);
    REQUIRE(fixture.engine->RunFrame());
    REQUIRE(fixture.engine->RunFrame());
    REQUIRE(instance->LwcTile() == FarTile);

    SystemAllocator allocator;
    const CameraPortRuntime firstRuntime(allocator, FirstPlayer, true);
    const CameraPortRuntime secondRuntime(allocator, SecondPlayer, true);
    const CameraPortRuntime missingRuntime(allocator, MissingPlayer, true);
    const CameraPortRuntime negativeRuntime(allocator, NegativePlayer, true);
    CameraHarness first(firstRuntime, instance);
    CameraHarness second(secondRuntime, instance);
    CameraHarness missing(missingRuntime, instance);
    CameraHarness negative(negativeRuntime, instance);
    REQUIRE(
        (first.initialized && second.initialized && missing.initialized && negative.initialized));
    for (CameraHarness* harness : {&first, &second, &missing, &negative}) {
        CHECK(!harness->Tick());
    }

    const CameraView firstView = fixture.ViewOf(firstDirector);
    const CameraView secondView = fixture.ViewOf(secondDirector);
    CHECK(firstView.location != secondView.location);
    CHECK(firstView.fov == FirstFov);
    CHECK(secondView.fov == SecondFov);
    CHECK(ReadsView(first, firstView, FarTile, FirstViewport));
    CHECK(ReadsView(second, secondView, FarTile, Vec2()));
    CHECK(first.FieldOfView() == static_cast<float>(FirstFov));
    CHECK(ReadsZero(missing));
    CHECK(ReadsZero(negative));
    CHECK(logs.Count(NoCameraWarning) == 2);
    CHECK(!missing.Tick());
    CHECK(!negative.Tick());
    CHECK(logs.Count(NoCameraWarning) == 2);

#if ROCKS_WITH_EDITOR_DATA
    // player 카메라가 편집기 시점을 이긴다. 번호에 맞는 player가 없으면 편집기 시점이다.
    PlumeEditorView editor;
    editor.location = Vec3d(FarX * PlumeLwcTileSize + 10.0, FarY * PlumeLwcTileSize, 20.0);
    editor.rotation = Rotator<double>(5.0, 15.0, 0.0);
    editor.fov = SecondFov;
    editor.viewportSize = FirstViewport;
    REQUIRE(fixture.Plume()->SetEditorView(editor));
    CHECK(!first.Tick());
    CHECK(!missing.Tick());
    CHECK(ReadsView(first, firstView, FarTile, FirstViewport));
    CHECK(missing.State().cameraLocation == Simulation(editor.location, FarTile));
    CHECK(missing.State().cameraRotation == editor.rotation);
    CHECK(missing.State().cameraFov == static_cast<float>(SecondFov));
    CHECK(missing.State().viewportSize == FirstViewport);
    fixture.Plume()->ClearEditorView();
#endif

    // CameraDirector 없는 local player: 경고 한 줄 뒤 0이다(파괴는 안전 지점까지 미뤄지니 Settle로
    // 정리한다 — World::DestroyActor).
    REQUIRE(world.DestroyActor(secondDirector));
    REQUIRE(world.Settle());
    CHECK(!second.Tick());
    CHECK(!second.Tick());
    CHECK(ReadsZero(second));
    CHECK(logs.Count(NoDirectorWarning) == 1);
    CHECK(logs.Count(NoCameraWarning) == 2);
}

// requireCurrentFrameData 참(LateUpdate phase 이상)의 tick은 같은 프레임 CameraUpdate 뒤의 View()를
// 읽고, PrePhysics tick은 앞 프레임 값을 읽는다(프레임마다 view target을 옮겨 단언).
TEST(EnginePlumeCameraPort_CurrentFrame) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    World& world = fixture.Current();
    REQUIRE(fixture.Plume() != nullptr);
    const ObjectHandle director = fixture.DirectorOf(fixture.ControllerOf(fixture.PlayerAt(0)));
    REQUIRE(!director.IsNull());
    const ObjectHandle spot = fixture.SpawnSpot(FirstSpot, Rotator<double>());
    fixture.Aim(director, spot, FirstFov);
    PlumeSystemInstance* instance = fixture.AddEffect(Vec3d::Zero());
    REQUIRE(instance != nullptr);
    SystemAllocator allocator;
    const CameraPortRuntime earlyRuntime(allocator, FirstPlayer, false);
    const CameraPortRuntime lateRuntime(allocator, FirstPlayer, true);
    CHECK(earlyRuntime.TickGroups(nullptr).first == PlumePrePhysicsPhase);
    CHECK(lateRuntime.TickGroups(nullptr).first == PlumeLateUpdatePhase);
    CHECK(PlumePhaseTickPhase(PlumeLateUpdatePhase) == TickPhase::LateUpdate);
    CameraHarness early(earlyRuntime, instance);
    CameraHarness late(lateRuntime, instance);
    REQUIRE((early.initialized && late.initialized));
    REQUIRE(fixture.engine->RunFrame());
    frameRecord.early = &early;
    frameRecord.late = &late;
    frameRecord.director = director;
    frameRecord.spot = spot;
    REQUIRE(world.SpawnActor<FrameCameraReader>());
    for (uint32 frame = 0; frame < MovingFrames + 2 && frameRecord.frames < MovingFrames; ++frame) {
        REQUIRE(fixture.engine->RunFrame());
    }

    REQUIRE(frameRecord.frames == MovingFrames);
    for (uint32 frame = 0; frame < MovingFrames; ++frame) {
        const Vec3d moved = FirstSpot + Vec3d(MoveStep * (frame + 1), 0.0, 0.0);
        CHECK(frameRecord.viewLocation[frame] == moved);
        CHECK(frameRecord.lateLocation[frame] == Simulation(moved, Vec3::Zero()));
        if (frame > 0) {
            CHECK(frameRecord.earlyLocation[frame] ==
                  Simulation(frameRecord.viewLocation[frame - 1], Vec3::Zero()));
        }
    }

    frameRecord = FrameRecord{};
}

} // namespace engine_plume_camera_player_tests_file

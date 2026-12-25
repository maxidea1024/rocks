#include "DebuggerGameTestSupport.h"

#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Math/MathUtility.h>
#include <Gameplay/Camera/CameraDirector.generated.h>
#include <Gameplay/Camera/CameraDirector.h>
#include <Physics/PhysicsWorldSubsystem.h>
#include <World/Component.generated.h>
#include <World/Debug/LineBatcher.h>
#include <World/Primitives/BoxComponent.generated.h>
#include <World/Primitives/BoxComponent.h>
#include <World/Primitives/PrimitiveComponent.generated.h>
#include <World/Primitives/ShapeComponent.generated.h>
#include <World/Streaming/StreamingSource.h>

// 디버거의 자유 카메라와 게임 UI 숨기기 시험이다(Docs/Design/GameplayDebugger 5.8절). 출시 빌드에는
// 디버거가 없다.
#if ROCKS_DEBUG_DRAWING
namespace rocks::test::debugger_camera_tests_file {

namespace {

using gameplay_debugger_test::DebuggerGame;
using gameplay_debugger_test::Regenerate;
using input::InputEvent;
using input::Key;

constexpr usize FrustumLines = 12;

// 항목이 마지막으로 받은 시점이다.
Vec3d seenLocation;

class ViewCategory final : public GameplayDebuggerCategory {
public:
    void Collect(const GameplayDebuggerContext& context,
                 GameplayDebuggerReport&) noexcept override {
        seenLocation = context.viewLocation;
    }
};

bool Near(double value, double expected, double tolerance = 1.0e-6) noexcept {
    return math::Abs(value - expected) <= tolerance;
}

struct CameraGame : DebuggerGame {
    CameraGame() noexcept {
        seenLocation = {};
        types[0] = MakeGameplayDebuggerCategoryType<ViewCategory>("View");
        types[0].needsTarget = false;
        Add(Span<const GameplayDebuggerCategoryType>(types));
    }

    // 디버거와 카메라를 켠다.
    void Fly() noexcept {
        if (!Debugger().SetActive(0, true) || !Debugger().SetCameraEnabled(0, true)) {
            platform::Fatal("The test camera could not be started");
        }
    }

    // 플레이어의 CameraDirector로 run을 부른 값이다.
    template <class Run>
    auto Director(Run run) noexcept {
        ObjectHandle director;
        (void)Controller([&](PlayerController& value) noexcept {
            director = value.CameraDirectorHandle();
            return true;
        });
        auto result = World().With<CameraDirector>(director, run);
        if (!result) {
            platform::Fatal("Test player has no camera director");
        }

        return result.Value();
    }

    CameraView Output() noexcept {
        return Director([](CameraDirector& value) noexcept { return value.OutputView(); });
    }

    CameraView GameView() noexcept {
        return Director([](CameraDirector& value) noexcept { return value.View(); });
    }

    bool IsScreenTaken() noexcept {
        return Director([](CameraDirector& value) noexcept { return value.HasOutputOverride(); });
    }

    // 게임이 보는 키 상태로 run을 부른 참거짓이다.
    template <class Run>
    bool GameInput(Run run) noexcept {
        return Controller(
            [&](PlayerController& value) noexcept { return run(value.PlayerInput()); });
    }

    bool IsUiHidden() noexcept {
        return Controller([](PlayerController& value) noexcept { return value.IsGameUiHidden(); });
    }

    void Events(std::initializer_list<InputEvent> events) noexcept {
        Send(Span<const InputEvent>(events.begin(), events.size()));
    }

    usize SourceCount() noexcept {
        Array<StreamingSource> sources(allocator);
        CHECK(World().CollectStreamingSources(sources));
        return sources.Size();
    }

    usize LineCount() noexcept {
        auto* const lines = World().GetSubsystem<LineBatchSubsystem>();
        DebugDrawView view;
        lines->DrawSources(&view);
        return lines->SourceBatcher().Lines().Size();
    }

    void PlaceBox(ObjectHandle box, const Vec3d& location) noexcept {
        CHECK(World().With<BoxComponent>(box, [&](BoxComponent& value) noexcept {
            CHECK(value.SetWorldLocationAndRotation(location, Quatd::Identity()));
        }));
    }

    GameplayDebuggerCategoryType types[1];
};

// 켠 뒤 60프레임 동안 앞으로 간 거리다.
double FlyForward(CameraGame& scene) noexcept {
    scene.Fly();
    scene.Press(Key::W);
    scene.Frames(59);
    return scene.Output().location.x - scene.viewLocation.x;
}

} // namespace

// 화면만 떠나고 게임 카메라와 Pawn은 그대로다. 항목은 자유 카메라의 시점을 받는다.
TEST(DebuggerCamera_TakesTheScreen) {
    CameraGame scene;
    scene.Start();
    REQUIRE(scene.Debugger().SetActive(0, true));
    scene.Frames(1);
    CHECK(scene.LineCount() == 0 && !scene.IsScreenTaken());
    scene.Press(Key::Tab);
    CHECK(scene.Debugger().IsCameraEnabled(0));
    CHECK(scene.IsScreenTaken() && scene.Output().cameraCut);
    CHECK(scene.Output().location == scene.viewLocation);
    CHECK(scene.Shows("\nTab: Camera   Ctrl+`: Game UI\n"));
    CHECK(scene.LineCount() == FrustumLines);
    scene.Release(Key::Tab);

    scene.Press(Key::W);
    scene.Frames(59);
    CHECK(scene.Output().location.x > scene.viewLocation.x + 500.0);
    CHECK(!scene.Output().cameraCut);
    CHECK(seenLocation == scene.Output().location);
    CHECK(scene.GameView().location == scene.viewLocation);
    CHECK(scene.LineCount() == FrustumLines);

    scene.Tap(Key::Tab);
    CHECK(!scene.Debugger().IsCameraEnabled(0) && !scene.IsScreenTaken());
    CHECK(scene.Output().location == scene.viewLocation);
    CHECK(seenLocation == scene.viewLocation && scene.LineCount() == 0);
}

// 켠 첫 프레임에 게임은 누르던 키의 뗌을 보고 그 뒤로는 아무것도 보지 못한다. 끄면 그때 누르고
// 있던 키만 뗄 때까지 숨는다.
TEST(DebuggerCamera_TakesTheInput) {
    CameraGame scene;
    scene.Start();
    scene.Press(Key::W);
    CHECK(scene.GameInput(
        [](const input::InputState& keys) noexcept { return keys.IsDown(Key::W); }));
    scene.Fly();
    scene.Press(Key::D);
    CHECK(scene.GameInput([](const input::InputState& keys) noexcept {
        return !keys.IsDown(Key::W) && keys.WasReleased(Key::W) && !keys.WasPressed(Key::D);
    }));
    scene.Events(
        {InputEvent::KeyDown(Key::J), InputEvent::MouseMoveRelative(5.0f, 6.0f, 1.0f, 1.0f)});
    CHECK(scene.GameInput([](const input::InputState& keys) noexcept {
        return !keys.WasReleased(Key::W) && !keys.IsDown(Key::D) && !keys.IsDown(Key::J) &&
               keys.MouseDeltaX() == 0.0f && keys.MouseX() == 5.0f;
    }));

    REQUIRE(scene.Debugger().SetCameraEnabled(0, false));
    scene.Press(Key::K);
    CHECK(scene.GameInput([](const input::InputState& keys) noexcept {
        return !keys.IsDown(Key::W) && !keys.IsDown(Key::D) && !keys.IsDown(Key::J) &&
               keys.IsDown(Key::K);
    }));
    scene.Release(Key::W);
    CHECK(scene.GameInput([](const input::InputState& keys) noexcept {
        return !keys.WasReleased(Key::W) && keys.IsDown(Key::K);
    }));
    scene.Press(Key::W);
    CHECK(scene.GameInput([](const input::InputState& keys) noexcept {
        return keys.WasPressed(Key::W) && !keys.IsDown(Key::D);
    }));
}

// 멈추거나 느려진 World에서도 실제 시간으로 난다.
TEST(DebuggerCamera_FliesInRealTime) {
    CameraGame normal;
    normal.Start();
    const double distance = FlyForward(normal);
    CHECK(distance > 500.0);

    CameraGame paused;
    paused.Start();
    paused.World().SetPaused(true);
    CHECK(Near(FlyForward(paused), distance));

    CameraGame slow;
    slow.Start();
    REQUIRE(slow.World().SetTimeDilation(0.1));
    CHECK(Near(FlyForward(slow), distance));
}

// 디버거가 켜져 있어야 한다. 끄면 카메라와 게임 UI가 되돌아온다.
TEST(DebuggerCamera_EndsWithTheDebugger) {
    CameraGame scene;
    scene.Start();
    CHECK(scene.Debugger().SetCameraEnabled(0, true).Error() == ErrorCode::NotReady);
    CHECK(scene.Debugger().SetGameUiHidden(0, true).Error() == ErrorCode::NotReady);
    CHECK(scene.Debugger().SetCameraEnabled(3, true).Error() == ErrorCode::NotFound);
    scene.Tap(Key::Tab);
    CHECK(!scene.Debugger().IsCameraEnabled(0));

    const usize sources = scene.SourceCount();
    scene.Fly();
    REQUIRE(scene.Debugger().SetCameraEnabled(0, true));
    REQUIRE(scene.Debugger().SetGameUiHidden(0, true));
    CHECK(scene.SourceCount() == sources + 1);
    CHECK(scene.Debugger().IsGameUiHidden(0) && scene.IsUiHidden());
    REQUIRE(scene.Debugger().SetActive(0, false));
    CHECK(!scene.IsScreenTaken() && !scene.IsUiHidden());
    CHECK(scene.SourceCount() == sources);

    scene.Fly();
    REQUIRE(scene.Debugger().SetGameUiHidden(0, true));
    scene.Debugger().Disconnect();
    CHECK(!scene.IsScreenTaken() && !scene.IsUiHidden());
    CHECK(scene.SourceCount() == sources);
}

// 켠 채로 게임을 끝내도 된다. 나간 플레이어의 카메라는 스트리밍 소스를 남기지 않는다.
TEST(DebuggerCamera_EndsWithThePlayerAndTheGame) {
    CameraGame scene;
    scene.Start();
    const usize sources = scene.SourceCount();
    ObjectHandle second;
    REQUIRE(scene.Instance([&](GameInstance& instance) noexcept {
        const auto made = instance.CreateLocalPlayer(1);
        second = made ? made.Value() : ObjectHandle();
        return made.IsOk();
    }));
    scene.Frames(2);
    REQUIRE(scene.Debugger().SetActive(1, true));
    REQUIRE(scene.Debugger().SetCameraEnabled(1, true));
    scene.Frames(1);
    CHECK(!scene.Debugger().IsCameraEnabled(0) && !scene.IsScreenTaken());
    REQUIRE(scene.Instance([&](GameInstance& instance) noexcept {
        return instance.RemoveLocalPlayer(second).IsOk();
    }));
    scene.Frames(1);
    CHECK(scene.SourceCount() == sources);

    scene.Fly();
    scene.Frames(1);
    scene.Stop();
}

// PlayerController가 새 객체로 바뀌면 카메라와 숨긴 UI가 옮겨 간다.
TEST(DebuggerCamera_FollowsARegeneratedController) {
    CameraGame scene;
    scene.Start();
    scene.Fly();
    REQUIRE(scene.Debugger().SetGameUiHidden(0, true));
    scene.Press(Key::W);
    scene.Frames(10);
    const Vec3d before = scene.Output().location;
    const ObjectHandle fresh = Regenerate(scene, scene.ControllerHandle());
    REQUIRE(!fresh.IsNull() && scene.ControllerHandle() == fresh);
    scene.Frames(2);
    CHECK(scene.Debugger().IsCameraEnabled(0) && scene.IsScreenTaken() && scene.IsUiHidden());
    CHECK(scene.Output().location.x >= before.x);
    REQUIRE(scene.Debugger().SetActive(0, false));
    CHECK(!scene.IsScreenTaken() && !scene.IsUiHidden());
}

// 자유 카메라가 보는 Pawn을 고르고, 카메라 자리에 스트리밍 소스를 낸다.
TEST(DebuggerCamera_IsTheViewOfTheDebugger) {
    CameraGame scene;
    scene.Start();
    const ObjectHandle behind = scene.SpawnInView(-500.0);
    REQUIRE(scene.Debugger().SetActive(0, true));
    CHECK(scene.Debugger().Target(0) == scene.own);
    scene.Fly();
    const float turn = static_cast<float>(180.0 / 0.175);
    scene.Events({InputEvent::MouseMoveRelative(0.0f, 0.0f, turn, 0.0f)});
    CHECK(Near(math::Abs(scene.Output().rotation.yaw), 180.0, 1.0e-3));
    const auto picked = scene.Debugger().SelectViewedPawn(0);
    CHECK(picked && picked.Value() == behind);

    scene.Press(Key::W);
    scene.Frames(20);
    Array<StreamingSource> sources(scene.allocator);
    REQUIRE(scene.World().CollectStreamingSources(sources));
    REQUIRE(!sources.IsEmpty());
    CHECK(sources.Last().location == scene.Output().location);
    CHECK(sources.Last().location.x < scene.viewLocation.x);
}

// O는 대상의 보이는 부분 가운데를 돈다. 대상이 움직이면 따라가고, 사라지면 마지막 자리를 돈다.
TEST(DebuggerCamera_OrbitsTheTarget) {
    CameraGame scene;
    scene.Start();
    const ObjectHandle pawn = scene.SpawnInView(500.0);
    const auto box = scene.World().AddComponent<BoxComponent>(pawn);
    REQUIRE(box);
    REQUIRE(scene.World().With<BoxComponent>(box.Value(), [&](BoxComponent& value) noexcept {
        value.SetHiddenInGame(false);
        CHECK(value.SetWorldLocationAndRotation(scene.viewLocation + Vec3d(500.0, 0.0, 100.0),
                                                Quatd::Identity()));
    }));
    scene.Fly();
    REQUIRE(scene.Debugger().SetTarget(0, pawn));
    scene.Tap(Key::O);
    const auto center = [&]() noexcept {
        const auto found = scene.World().With<BoxComponent>(
            box.Value(), [](BoxComponent& value) noexcept { return value.WorldLocation(); });
        return found.Value();
    };
    const auto circles = [&](const Vec3d& around, double radius) noexcept {
        const CameraView view = scene.Output();
        const Vec3d offset = around - view.location;
        return Near(offset.Length(), radius, 1.0e-3) &&
               Near(Dot(offset, view.rotation.Vector()), radius, 1.0e-3);
    };
    const double radius = (center() - scene.viewLocation).Length();
    CHECK(circles(center(), radius));
    scene.Press(Key::D);
    scene.Frames(20);
    CHECK(circles(center(), radius));
    CHECK(scene.Output().location.y > scene.viewLocation.y + 10.0);
    scene.Release(Key::D);
    scene.Frames(10);

    scene.PlaceBox(box.Value(), scene.viewLocation + Vec3d(800.0, 200.0, 0.0));
    scene.Frames(1);
    CHECK(circles(center(), radius));

    const Vec3d last = center();
    REQUIRE(scene.World().DestroyActor(pawn));
    scene.Press(Key::A);
    scene.Frames(5);
    CHECK(circles(last, radius));

    // 다시 누르면 그 자리에서 자유롭게 난다.
    scene.Release(Key::A);
    scene.Frames(10);
    scene.Tap(Key::O);
    scene.Press(Key::W);
    scene.Frames(10);
    CHECK(!circles(last, radius));
}

// Ctrl+O는 화면 가운데에 보이는 자리를 돈다. 맞은 것이 없으면 돌지 않는다.
TEST(DebuggerCamera_OrbitsTheViewedPoint) {
    CameraGame scene;
    const WorldSubsystemType subsystems[] = {LineBatchSubsystem::Type(), DebugTextSubsystem::Type(),
                                             PhysicsWorldSubsystem::Type(),
                                             GameplayDebuggerSubsystem::Type()};
    scene.game.worldSubsystems = Span<const WorldSubsystemType>(subsystems);
    scene.Start();
    scene.Fly();
    const auto tapControlO = [&]() noexcept {
        scene.Press(Key::LeftControl);
        scene.Tap(Key::O);
        scene.Release(Key::LeftControl);
    };
    tapControlO();
    scene.Press(Key::D);
    scene.Frames(20);
    CHECK(Near(scene.Output().rotation.yaw, 0.0));
    scene.Release(Key::D);
    REQUIRE(scene.Debugger().SetCameraEnabled(0, false));

    const ObjectHandle wall = scene.SpawnInView(400.0);
    const auto box = scene.World().AddComponent<BoxComponent>(wall);
    REQUIRE(box);
    REQUIRE(scene.World().With<BoxComponent>(box.Value(), [&](BoxComponent& value) noexcept {
        CHECK(value.SetBoxExtent(Vec3d(10.0, 300.0, 300.0)));
        CHECK(value.SetWorldLocationAndRotation(scene.viewLocation + Vec3d(400.0, 0.0, 0.0),
                                                Quatd::Identity()));
        CHECK(value.SetCollisionResponseToChannel(CollisionChannel::Visibility,
                                                  CollisionResponse::Block));
    }));
    scene.Frames(2);
    REQUIRE(scene.Debugger().SetCameraEnabled(0, true));
    tapControlO();
    scene.Press(Key::D);
    scene.Frames(20);
    const Vec3d hit = scene.viewLocation + Vec3d(390.0, 0.0, 0.0);
    CHECK(scene.Output().rotation.yaw < -10.0);
    CHECK(Near((hit - scene.Output().location).Length(), 390.0, 0.1));
}

// Ctrl+`는 게임 UI를 숨기고 보인다. 게임이 숨겨 둔 것은 디버거가 끝나도 숨어 있다.
TEST(DebuggerCamera_HidesTheGameUi) {
    CameraGame scene;
    scene.Start();
    REQUIRE(scene.Debugger().SetActive(0, true));
    const auto toggle = [&]() noexcept {
        scene.Press(Key::RightControl);
        scene.Tap(Key::Grave);
        scene.Release(Key::RightControl);
    };
    scene.Tap(Key::Grave);
    CHECK(!scene.IsUiHidden());
    toggle();
    CHECK(scene.IsUiHidden());
    toggle();
    CHECK(!scene.IsUiHidden());

    CHECK(scene.Controller([](PlayerController& value) noexcept {
        value.SetGameUiHidden(true);
        return true;
    }));
    scene.Frames(1);
    CHECK(scene.Debugger().IsGameUiHidden(0));
    toggle();
    CHECK(!scene.IsUiHidden());
    REQUIRE(scene.Debugger().SetActive(0, false));
    CHECK(scene.IsUiHidden());
}

} // namespace rocks::test::debugger_camera_tests_file
#endif // ROCKS_DEBUG_DRAWING

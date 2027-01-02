#include <Core/Math/IntVector.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/MatrixFactory.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Optional.h>
#include <Core/Text/NamePool.h>
#include <Gameplay/Controller.generated.h>
#include <Gameplay/GameInstance.generated.h>
#include <Gameplay/GameInstanceClient.h>
#include <Gameplay/GameplayWorldSubsystem.h>
#include <Gameplay/LocalPlayer.generated.h>
#include <Gameplay/LocalPlayer.h>
#include <Gameplay/PlayerController.generated.h>
#include <Gameplay/PlayerController.h>
#include <Gameplay/PlayerSceneView.h>
#include <Gameplay/ScreenHitTarget.h>
#include <Input/InputState.h>
#include <Physics/PhysicsWorldSubsystem.h>
#include <Platform/PlatformMath.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/Pointer/PointerHit.generated.h>
#include <World/Primitives/BoxComponent.generated.h>
#include <World/Primitives/BoxComponent.h>
#include <World/Primitives/PrimitiveComponent.generated.h>
#include <World/Primitives/ShapeComponent.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/SceneComponent.h>

// 시험 실행기(Programs/FoundationTests/Private/Main.cpp)가 정의한다.
namespace rocks::test {
ModuleLoader& ProcessModules() noexcept;
} // namespace rocks::test

// 화면 시점과 화면에서 World 가리키기 시험이다(Docs/Design/TouchInput.ko.md 5.5절). 실제 물리
// 장면을 +X로 보는 직교 시점으로 본다: 화면 가운데 (50, 50)이 카메라 자리이고, 1픽셀이 2cm이며,
// 오른쪽이 +Y, 위가 +Z다. 기본 Pawn과 겹치지 않게 장면을 멀리 둔다.
namespace rocks::gameplay_player_pointer_tests_file {

namespace {

constexpr double FrameSeconds = 1.0 / 60.0;
constexpr double Tolerance = 1.0e-3;
constexpr Vec3d Eye(50000.0, 0.0, 5000.0);
constexpr double HalfViewSize = 100.0;
constexpr float ScreenSize = 100.0f;
// 카메라에서 상자까지 x 거리(cm)다.
constexpr double BoxDistance = 500.0;
constexpr double BoxHalfSize = 15.0;
// 왼쪽 상자, 오른쪽 상자, 아무것도 없는 자리의 pixel이다.
constexpr Vec2 LeftPixel(25.0f, 50.0f);
constexpr Vec2 RightPixel(75.0f, 50.0f);
constexpr Vec2 EmptyPixel(50.0f, 5.0f);
constexpr usize LogCapacity = 512;

// 온 순서대로 "<이름><h: hook, a: Actor 이벤트, c·d: 컴포넌트 이벤트><p·r·e·l> "을 적는다.
struct PointerLog {
    void Add(char name, char kind, char edge, const PointerHit& pointer) noexcept {
        const char entry[] = {name, kind, edge, ' '};
        for (char letter : entry) {
            if (size + 1 < LogCapacity) {
                text[size++] = letter;
            }
        }

        text[size] = '\0';
        last = pointer;
        lastCancelled = lastCancelled || pointer.cancelled;
    }

    // 지금까지 적힌 것이 expected인지 보고 비운다.
    bool Take(const char* expected) noexcept {
        const bool same = StringView(text) == StringView(expected);
        size = 0;
        text[0] = '\0';
        return same;
    }

    char text[LogCapacity] = {};
    usize size = 0;
    PointerHit last;
    bool lastCancelled = false;
};

PointerLog pointerLog;

// 받은 것을 적는 Actor다.
class PointerProbeActor final : public Actor {
    ROCKS_NATIVE_TYPE(PointerProbeActor, Actor, 0x7a1c93e05bd2486full, 0xa4e0d75129bc3f86ull)

public:
    explicit PointerProbeActor(Allocator& allocator) noexcept : Actor(allocator) {
    }

    void OnPointerPressed(const PointerHit& pointer) noexcept override {
        pointerLog.Add(name, 'h', 'p', pointer);
        if (destroyWhenPressed) {
            (void)GetWorld().DestroyActor(Handle());
        }

        if (destroyControllerWhenPressed) {
            (void)GetWorld().DestroyActor(pointer.controller);
        }
    }

    void OnPointerReleased(const PointerHit& pointer) noexcept override {
        pointerLog.Add(name, 'h', 'r', pointer);
    }

    void OnPointerEntered(const PointerHit& pointer) noexcept override {
        pointerLog.Add(name, 'h', 'e', pointer);
    }

    void OnPointerLeft(const PointerHit& pointer) noexcept override {
        pointerLog.Add(name, 'h', 'l', pointer);
    }

    char name = '?';
    bool destroyWhenPressed = false;
    bool destroyControllerWhenPressed = false;
};

Result<void> RegisterPointerTestTypes(TypeRegistry& types) noexcept {
    auto registered = RegisterNativeClass<PointerProbeActor>(types);
    return registered ? Result<void>::Success() : Result<void>::Failure(registered.Error());
}

// +X를 보는 카메라의 월드 → 화면 변환이다(행 벡터: 화면 x = 월드 y, 화면 y = 월드 z, 깊이 = 월드
// x).
Mat4d LookAlongX(const Vec3d& eye, const Mat4d& projection) noexcept {
    Mat4d view = Mat4d::Identity();
    for (double& value : view.m) {
        value = 0.0;
    }

    view.At(0, 2) = 1.0;
    view.At(1, 0) = 1.0;
    view.At(2, 1) = 1.0;
    view.At(3, 0) = -eye.y;
    view.At(3, 1) = -eye.z;
    view.At(3, 2) = -eye.x;
    view.At(3, 3) = 1.0;
    return view * projection;
}

PlayerSceneView FlatView() noexcept {
    PlayerSceneView view;
    auto projection = TryMakeOrthographic(HalfViewSize, HalfViewSize, 1.0, 10000.0);
    if (projection) {
        view.viewProjection = LookAlongX(Eye, projection.Value());
    }

    view.origin = Eye;
    view.rectSize = Vec2(ScreenSize, ScreenSize);
    view.cursorOverWorld = true;
    return view;
}

bool NearPoint(const Vec3d& value, const Vec3d& expected) noexcept {
    return math::Abs(value.x - expected.x) <= Tolerance &&
           math::Abs(value.y - expected.y) <= Tolerance &&
           math::Abs(value.z - expected.z) <= Tolerance;
}

struct PointerFixture {
    PointerFixture() noexcept {
        pointerLog = PointerLog{};
        game.timeStep = {FrameSeconds, 0.25, 8};
        game.defaultMap.name = "PointerField";
        subsystems[0] = PhysicsWorldSubsystem::Type();
        game.worldSubsystems = Span<const WorldSubsystemType>(subsystems, 1);
        config.modules = &test::ProcessModules();
        config.fixedFrameDeltaSeconds = FrameSeconds;
        config.registerTypes = &RegisterPointerTestTypes;
    }

    // 엔진을 켜고 왼쪽 상자 A와 오른쪽 상자 B를 둔 뒤 시점과 입력을 넣는다.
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
        auto started = engine->Initialize(config);
        if (!started) {
            return started;
        }

        left = Box('A', -50.0);
        right = Box('B', 50.0);
        auto wired = client->WithInstance([&](GameInstance& instance) noexcept {
            player = instance.LocalPlayerAt(0);
            return instance.SetLocalPlayerInput(player, &state);
        });
        if (!wired || left.IsNull() || right.IsNull()) {
            return Result<void>::Failure(ErrorCode::DependencyFailed);
        }

        auto found = client->WithInstance([&](GameInstance& instance) noexcept {
            return instance.WithLocalPlayer(
                player, [](LocalPlayer& local) noexcept { return local.PlayerControllerHandle(); });
        });
        controller = found ? found.Value() : ObjectHandle();
        auto shown = SetView(FlatView());
        // 물리 등록과 시점 전달을 마친다.
        Step();
        Step();
        return shown;
    }

    ~PointerFixture() {
        if (engine) {
            CHECK(engine->Shutdown().IsOk());
        }

        engine.Reset();
        client.Reset();
    }

    World& Current() noexcept {
        auto world = client->WithInstance([](GameInstance& instance) noexcept {
            return reinterpret_cast<uptr>(instance.CurrentWorld());
        });
        return *reinterpret_cast<World*>(world.Value());
    }

    Result<void> SetView(const PlayerSceneView& view) noexcept {
        return client->WithInstance([&](GameInstance& instance) noexcept {
            return instance.SetLocalPlayerView(player, view);
        });
    }

    // 이벤트를 넣고 한 프레임 돈다.
    void Step(Span<const input::InputEvent> events) noexcept {
        state.BeginFrame(events);
        CHECK(engine->RunFrame());
    }

    void Step() noexcept {
        Step(Span<const input::InputEvent>());
    }

    void Step(const input::InputEvent& event) noexcept {
        Step(Span<const input::InputEvent>(&event, 1));
    }

    template <class Function>
    void Configure(Function&& change) noexcept {
        CHECK(Current().With<PlayerController>(
            controller, [&](PlayerController& value) noexcept { change(value); }));
    }

    // 컴포넌트의 네 이벤트를 kind로 적는다.
    void Listen(ObjectHandle component, char name, char kind) noexcept {
        CHECK(Current().With<BoxComponent>(component, [&](BoxComponent& box) noexcept {
            CHECK(box.componentPointerPressed.TryAddLambda(
                [name, kind](WeakObjectRef<PrimitiveComponent>, const PointerHit& hit) noexcept {
                    pointerLog.Add(name, kind, 'p', hit);
                }));
            CHECK(box.componentPointerReleased.TryAddLambda(
                [name, kind](WeakObjectRef<PrimitiveComponent>, const PointerHit& hit) noexcept {
                    pointerLog.Add(name, kind, 'r', hit);
                }));
            CHECK(box.componentPointerEntered.TryAddLambda(
                [name, kind](WeakObjectRef<PrimitiveComponent>, const PointerHit& hit) noexcept {
                    pointerLog.Add(name, kind, 'e', hit);
                }));
            CHECK(box.componentPointerLeft.TryAddLambda(
                [name, kind](WeakObjectRef<PrimitiveComponent>, const PointerHit& hit) noexcept {
                    pointerLog.Add(name, kind, 'l', hit);
                }));
        }));
    }

    void ListenActor(ObjectHandle actor, char name) noexcept {
        CHECK(Current().With<Actor>(actor, [&](Actor& value) noexcept {
            CHECK(value.actorPointerPressed.TryAddLambda(
                [name](WeakObjectRef<Actor>, const PointerHit& hit) noexcept {
                    pointerLog.Add(name, 'a', 'p', hit);
                }));
            CHECK(value.actorPointerReleased.TryAddLambda(
                [name](WeakObjectRef<Actor>, const PointerHit& hit) noexcept {
                    pointerLog.Add(name, 'a', 'r', hit);
                }));
            CHECK(value.actorPointerEntered.TryAddLambda(
                [name](WeakObjectRef<Actor>, const PointerHit& hit) noexcept {
                    pointerLog.Add(name, 'a', 'e', hit);
                }));
            CHECK(value.actorPointerLeft.TryAddLambda(
                [name](WeakObjectRef<Actor>, const PointerHit& hit) noexcept {
                    pointerLog.Add(name, 'a', 'l', hit);
                }));
        }));
    }

    static void PlaceBox(BoxComponent& box, const Vec3d& at) noexcept {
        box.SetMobility(ComponentMobility::Movable);
        CHECK(box.SetBoxExtent(Vec3d(BoxHalfSize, BoxHalfSize, BoxHalfSize)).IsOk());
        CHECK(box.SetRelativeLocation(at).IsOk());
        CHECK(box.SetCollisionResponseToChannel(CollisionChannel::Visibility,
                                                CollisionResponse::Block)
                  .IsOk());
    }

    // 화면 가운데 높이의 y에 상자 하나짜리 PointerProbeActor를 둔다.
    ObjectHandle Box(char name, double y) noexcept {
        World& world = Current();
        auto actor = world.SpawnActorDeferred<PointerProbeActor>();
        if (!actor) {
            return {};
        }

        auto box = world.AddComponent<BoxComponent>(actor.Value());
        if (!box) {
            return {};
        }

        CHECK(world.With<BoxComponent>(box.Value(), [&](BoxComponent& value) noexcept {
            PlaceBox(value, Eye + Vec3d(BoxDistance, y, 0.0));
        }));
        auto rooted = world.With<Actor>(actor.Value(), [&](Actor& value) noexcept {
            return value.SetRootComponent(box.Value());
        });
        CHECK(world.With<PointerProbeActor>(
            actor.Value(), [&](PointerProbeActor& value) noexcept { value.name = name; }));
        if (!rooted || !world.FinishSpawning(actor.Value())) {
            return {};
        }

        Listen(box.Value(), name, 'c');
        ListenActor(actor.Value(), name);
        return actor.Value();
    }

    ObjectHandle RootOf(ObjectHandle actor) noexcept {
        auto root = Current().With<Actor>(
            actor, [](Actor& value) noexcept { return value.RootComponent(); });
        return root ? root.Value() : ObjectHandle();
    }

    SystemAllocator allocator;
    input::InputState state;
    GameInstanceConfig game;
    EngineConfig config;
    WorldSubsystemType subsystems[1];
    UniquePtr<GameInstanceClient> client;
    UniquePtr<Engine> engine;
    ObjectHandle player;
    ObjectHandle controller;
    ObjectHandle left;
    ObjectHandle right;
};

input::InputEvent TouchAt(Vec2 at, uint8 finger = 0) noexcept {
    return input::InputEvent::TouchBegan(finger, at.x, at.y);
}

input::InputEvent TouchTo(Vec2 at, uint8 finger = 0) noexcept {
    return input::InputEvent::TouchMoved(finger, at.x, at.y);
}

input::InputEvent TouchOff(Vec2 at, bool cancelled = false, uint8 finger = 0) noexcept {
    return input::InputEvent::TouchEnded(finger, at.x, at.y, cancelled);
}

input::InputEvent MouseTo(Vec2 at) noexcept {
    return input::InputEvent::MouseMove(at.x, at.y);
}

// 화면의 왼쪽 절반을 가져가는 눌림 영역이다. 받은 것을 pointerLog에 이름 'S', 종류 'm'(마우스)이나
// 't'(손가락)로 적는다. 가리킴은 바뀔 때만 적는다: 가져가면 'e', 아니면 'l'.
class HalfScreenTarget final : public ScreenHitTarget {
public:
    explicit HalfScreenTarget(PointerFixture& fixture) noexcept : fixture_(fixture) {
        CHECK(Gameplay().SetScreenHitTarget(this));
    }

    ~HalfScreenTarget() {
        if (Gameplay().GetScreenHitTarget() == this) {
            CHECK(Gameplay().SetScreenHitTarget(nullptr));
        }
    }

    bool PressScreen(PlayerController&, const ScreenPointer& pointer,
                     input::InputKey key) noexcept override {
        CHECK(pointer.isOver && key.IsValid() == (pointer.source == PointerHitSource::Mouse));
        Add('p', pointer);
        const bool taken = Takes(pointer);
        if (detachesOnPress) {
            CHECK(Gameplay().SetScreenHitTarget(nullptr));
        }

        return taken;
    }

    bool ReleaseScreen(PlayerController&, const ScreenPointer& pointer, input::InputKey,
                       bool cancelled) noexcept override {
        Add(cancelled ? 'x' : 'r', pointer);
        return Takes(pointer);
    }

    bool MoveOverScreen(PlayerController&, const ScreenPointer& pointer) noexcept override {
        bool& over = pointer.source == PointerHitSource::Mouse ? overMouse_ : overFinger_;
        if (Takes(pointer) != over) {
            over = !over;
            Add(over ? 'e' : 'l', pointer);
        }

        return over;
    }

    void CancelScreen(PlayerController&, const ScreenPointer& pointer) noexcept override {
        cancels += pointer.source == PointerHitSource::Mouse ? 1 : 0;
        CHECK(!Takes(pointer) || !pointer.isOver || pointer.source == PointerHitSource::Touch);
    }

    GameplayWorldSubsystem& Gameplay() const noexcept {
        return *fixture_.Current().GetSubsystem<GameplayWorldSubsystem>();
    }

    // 마우스를 끝내라고 불린 수다.
    uint32 cancels = 0;
    // 누름을 받으면 자신을 뗀다.
    bool detachesOnPress = false;

private:
    static bool Takes(const ScreenPointer& pointer) noexcept {
        return pointer.isOver && pointer.position.x < ScreenSize * 0.5f;
    }

    static void Add(char edge, const ScreenPointer& pointer) noexcept {
        pointerLog.Add('S', pointer.source == PointerHitSource::Mouse ? 'm' : 't', edge, {});
    }

    PointerFixture& fixture_;
    bool overMouse_ = false;
    bool overFinger_ = false;
};

} // namespace

// 화면 ↔ World 왕복이다: 직교·원근, 화면의 일부만 쓰는 자리, 카메라 뒤, 자리의 변.
TEST(PlayerSceneView_ProjectsAndDeprojects) {
    PlayerSceneView flat = FlatView();
    REQUIRE(flat.IsValid());
    Vec2 pixel;
    REQUIRE(flat.Project(Eye + Vec3d(BoxDistance, 50.0, 20.0), pixel));
    CHECK(math::Abs(pixel.x - 75.0f) < 0.01f);
    CHECK(math::Abs(pixel.y - 40.0f) < 0.01f);
    Vec3d start;
    Vec3d direction;
    REQUIRE(flat.RayThrough(pixel, start, direction));
    CHECK(NearPoint(direction, Vec3d(1.0, 0.0, 0.0)));
    CHECK(math::Abs(start.y - 50.0) < 0.05);
    CHECK(math::Abs(start.z - (Eye.z + 20.0)) < 0.05);

    PlayerSceneView deep = flat;
    auto projection = TryMakePerspective(math::Pi<double> / 4.0, 200.0, 100.0, 10.0);
    REQUIRE(projection);
    deep.viewProjection = LookAlongX(Eye, projection.Value());
    deep.rectMin = Vec2(300.0f, 40.0f);
    deep.rectSize = Vec2(200.0f, 100.0f);
    // 가운데는 자리의 가운데이고, 90도 화각이라 거리만큼 옆이 오른쪽 변이다.
    REQUIRE(deep.Project(Eye + Vec3d(100.0, 0.0, 0.0), pixel));
    CHECK(math::Abs(pixel.x - 400.0f) < 0.01f);
    CHECK(math::Abs(pixel.y - 90.0f) < 0.01f);
    REQUIRE(deep.Project(Eye + Vec3d(100.0, 100.0, 0.0), pixel));
    CHECK(math::Abs(pixel.x - 500.0f) < 0.01f);
    const Vec3d target = Eye + Vec3d(800.0, 300.0, -120.0);
    REQUIRE(deep.Project(target, pixel));
    REQUIRE(deep.RayThrough(pixel, start, direction));
    const double along = Dot(target - start, direction);
    CHECK((start + direction * along - target).Length() < 0.1);

    // 카메라 뒤이면 거짓이고 값은 그대로다.
    const Vec2 before = pixel;
    CHECK(!deep.Project(Eye - Vec3d(100.0, 0.0, 0.0), pixel));
    CHECK(pixel == before);

    CHECK(deep.Contains(Vec2(300.0f, 40.0f)));
    CHECK(!deep.Contains(Vec2(500.0f, 90.0f)));
    CHECK(!deep.Contains(Vec2(400.0f, 140.0f)));
    CHECK(!deep.Contains(Vec2(299.0f, 90.0f)));

    // 원점에서 먼 World 자리도 화면을 거쳐 제자리로 돌아온다.
    constexpr double FarAway = 1.0e8;
    const Vec3d farEye(FarAway, -FarAway, FarAway);
    PlayerSceneView distant = deep;
    distant.viewProjection = LookAlongX(farEye, projection.Value());
    distant.origin = farEye;
    const Vec3d farTarget = farEye + Vec3d(800.0, 300.0, -120.0);
    REQUIRE(distant.Project(farTarget, pixel));
    REQUIRE(distant.RayThrough(pixel, start, direction));
    const double farAlong = Dot(farTarget - start, direction);
    CHECK((start + direction * farAlong - farTarget).Length() < 0.1);

    PlayerSceneView broken = deep;
    broken.rectSize = Vec2(0.0f, 100.0f);
    CHECK(!broken.IsValid());
    CHECK(!broken.Project(target, pixel));
    CHECK(!broken.RayThrough(pixel, start, direction));
}

// 시점 넣기: 없는 플레이어, 잘못된 값(앞 값도 비움), 비우기.
TEST(PlayerPointer_LocalPlayerKeepsTheView) {
    PointerFixture fixture;
    REQUIRE(fixture.Start());
    const auto hasView = [&]() noexcept {
        bool found = false;
        fixture.Configure(
            [&](PlayerController& value) noexcept { found = value.SceneView() != nullptr; });
        return found;
    };
    CHECK(hasView());
    CHECK(fixture.client
              ->WithInstance([](GameInstance& instance) noexcept {
                  return instance.SetLocalPlayerView(ObjectHandle(), FlatView());
              })
              .Error() == ErrorCode::NotFound);
    CHECK(fixture.client
              ->WithInstance([](GameInstance& instance) noexcept {
                  return instance.ClearLocalPlayerView(ObjectHandle());
              })
              .Error() == ErrorCode::NotFound);
    PlayerSceneView broken = FlatView();
    broken.rectSize = Vec2();
    CHECK(fixture.SetView(broken).Error() == ErrorCode::InvalidArgument);
    fixture.Step();
    CHECK(!hasView());
    REQUIRE(fixture.SetView(FlatView()));
    fixture.Step();
    CHECK(hasView());
    REQUIRE(fixture.client->WithInstance([&](GameInstance& instance) noexcept {
        return instance.ClearLocalPlayerView(fixture.player);
    }));
    fixture.Step();
    CHECK(!hasView());
}

// 화면의 자리로 World를 찾는다: 맞음, 빈 자리, 자리 밖, 거리, 커서·손가락, 시점 없음.
TEST(PlayerPointer_FindsWhatIsOnTheScreen) {
    PointerFixture fixture;
    REQUIRE(fixture.Start());
    const QueryFilter filter = QueryFilter::ByChannel(CollisionChannel::Visibility);
    fixture.Configure([&](PlayerController& value) noexcept {
        HitResult hit;
        REQUIRE(value.HitResultAtScreenPosition(LeftPixel, filter, true, hit));
        CHECK(hit.actor == fixture.left);
        CHECK(hit.component == fixture.RootOf(fixture.left));
        CHECK(math::Abs(hit.impactPoint.x - (Eye.x + BoxDistance - BoxHalfSize)) < 0.1);
        CHECK(!value.HitResultAtScreenPosition(EmptyPixel, filter, true, hit));
        CHECK(!value.HitResultAtScreenPosition(Vec2(-1.0f, 50.0f), filter, true, hit));
        CHECK(!value.HitResultAtScreenPosition(Vec2(100.0f, 50.0f), filter, true, hit));
        CHECK(!value.HitResultUnderCursor(filter, true, hit));
        CHECK(!value.HitResultUnderFinger(0, filter, true, hit));
        value.hitResultTraceDistance = 100.0;
        CHECK(!value.HitResultAtScreenPosition(LeftPixel, filter, true, hit));
        value.hitResultTraceDistance = 100000.0;

        Vec2 pixel;
        REQUIRE(value.ProjectWorldLocation(Eye + Vec3d(BoxDistance, 50.0, 0.0), pixel));
        CHECK(math::Abs(pixel.x - RightPixel.x) < 0.01f);
        Vec3d start;
        Vec3d direction;
        CHECK(value.DeprojectScreenPosition(pixel, start, direction));
    });

    const input::InputEvent pointers[] = {MouseTo(RightPixel), TouchAt(LeftPixel, 1)};
    fixture.Step(Span<const input::InputEvent>(pointers, 2));
    fixture.Configure([&](PlayerController& value) noexcept {
        HitResult hit;
        CHECK(value.HitResultUnderCursor(filter, true, hit) && hit.actor == fixture.right);
        CHECK(value.HitResultUnderFinger(1, filter, true, hit) && hit.actor == fixture.left);
        CHECK(!value.HitResultUnderFinger(0, filter, true, hit));
        value.SetSceneView(nullptr);
        CHECK(!value.HitResultUnderCursor(filter, true, hit));
        Vec2 pixel;
        CHECK(!value.ProjectWorldLocation(Eye, pixel));
        Vec3d start;
        Vec3d direction;
        CHECK(!value.DeprojectScreenPosition(LeftPixel, start, direction));
    });
}

// 기본 설정: 손가락의 누름과 놓음만 온다. 놓음은 놓은 자리의 것에 간다.
TEST(PlayerPointer_FingerPressesAndReleases) {
    PointerFixture fixture;
    REQUIRE(fixture.Start());
    fixture.Step(TouchAt(LeftPixel, 2));
    CHECK(pointerLog.Take("Ahp Aap Acp "));
    CHECK(pointerLog.last.source == PointerHitSource::Touch);
    CHECK(pointerLog.last.finger == 2);
    CHECK(pointerLog.last.key.IsNone());
    CHECK(pointerLog.last.controller == fixture.controller);
    CHECK(pointerLog.last.hit.actor == fixture.left);
    fixture.Step();
    fixture.Step(TouchTo(RightPixel, 2));
    CHECK(pointerLog.Take(""));
    fixture.Step(TouchOff(RightPixel, false, 2));
    CHECK(pointerLog.Take("Bhr Bar Bcr "));
    CHECK(!pointerLog.lastCancelled);

    fixture.Step(TouchAt(EmptyPixel));
    fixture.Step(TouchOff(EmptyPixel));
    CHECK(pointerLog.Take(""));

    // OS가 끊은 터치도 놓음이고 cancelled로 안다.
    fixture.Step(TouchAt(LeftPixel));
    CHECK(pointerLog.Take("Ahp Aap Acp "));
    fixture.Step(TouchOff(LeftPixel, true));
    CHECK(pointerLog.Take("Ahr Aar Acr "));
    CHECK(pointerLog.lastCancelled);

    fixture.Configure([](PlayerController& value) noexcept { value.enableTouchEvents = false; });
    fixture.Step(TouchAt(LeftPixel));
    fixture.Step(TouchOff(LeftPixel));
    CHECK(pointerLog.Take(""));
}

// 한 프레임 안의 탭은 누름 → 놓음이고, 한 프레임에 뗐다 다시 닿으면 놓음 → 누름이다.
TEST(PlayerPointer_FingerTapsWithinOneFrame) {
    PointerFixture fixture;
    REQUIRE(fixture.Start());
    fixture.Configure([](PlayerController& value) noexcept { value.enableTouchOverEvents = true; });
    const input::InputEvent tap[] = {TouchAt(LeftPixel), TouchOff(LeftPixel)};
    fixture.Step(Span<const input::InputEvent>(tap, 2));
    CHECK(pointerLog.Take("Ahp Aap Acp Ahe Aae Ace Ahr Aar Acr Acl Ahl Aal "));
    fixture.Step(TouchAt(LeftPixel));
    CHECK(pointerLog.Take("Ahp Aap Acp Ahe Aae Ace "));
    const input::InputEvent again[] = {TouchOff(LeftPixel), TouchAt(LeftPixel)};
    fixture.Step(Span<const input::InputEvent>(again, 2));
    CHECK(pointerLog.Take("Ahr Aar Acr Acl Ahl Aal Ahp Aap Acp Ahe Aae Ace "));
}

// 손가락의 들어옴·나감이다: 옮김, 빈 자리, 다른 것 위에서 놓기, 같은 Actor의 다른 컴포넌트.
TEST(PlayerPointer_FingerMovesOverActors) {
    PointerFixture fixture;
    REQUIRE(fixture.Start());
    fixture.Configure([](PlayerController& value) noexcept { value.enableTouchOverEvents = true; });
    fixture.Step(TouchAt(LeftPixel));
    CHECK(pointerLog.Take("Ahp Aap Acp Ahe Aae Ace "));
    fixture.Step();
    CHECK(pointerLog.Take(""));
    fixture.Step(TouchTo(RightPixel));
    CHECK(pointerLog.Take("Acl Ahl Aal Bhe Bae Bce "));
    fixture.Step(TouchTo(EmptyPixel));
    CHECK(pointerLog.Take("Bcl Bhl Bal "));
    CHECK(pointerLog.last.hit.actor.IsNull());
    fixture.Step(TouchTo(LeftPixel));
    CHECK(pointerLog.Take("Ahe Aae Ace "));
    fixture.Step(TouchOff(RightPixel));
    CHECK(pointerLog.Take("Acl Ahl Aal Bhe Bae Bce Bhr Bar Bcr Bcl Bhl Bal "));

    // 왼쪽 Actor에 상자를 하나 더 붙인다(같은 Actor 안의 이동은 Actor에 알리지 않는다).
    World& world = fixture.Current();
    auto second = world.AddComponent<BoxComponent>(fixture.left);
    REQUIRE(second);
    REQUIRE(world.With<BoxComponent>(second.Value(), [&](BoxComponent& box) noexcept {
        PointerFixture::PlaceBox(box, Eye + Vec3d(BoxDistance, -50.0, 60.0));
    }));
    fixture.Listen(second.Value(), 'A', 'd');
    fixture.Step();
    fixture.Step(TouchAt(LeftPixel));
    CHECK(pointerLog.Take("Ahp Aap Acp Ahe Aae Ace "));
    const Vec2 above(LeftPixel.x, LeftPixel.y - 30.0f);
    fixture.Step(TouchTo(above));
    CHECK(pointerLog.Take("Acl Ade "));
    fixture.Step(TouchOff(above));
    CHECK(pointerLog.Take("Ahr Aar Adr Adl Ahl Aal "));
}

// 마우스: 설정마다 켜지고, 커서가 World 위가 아니면 들어옴·나감을 멈추며, 누름은 상관없다.
TEST(PlayerPointer_MouseClicksAndHovers) {
    PointerFixture fixture;
    REQUIRE(fixture.Start());
    fixture.Step(MouseTo(LeftPixel));
    fixture.Step(input::InputEvent::MouseDown(input::MouseButton::Left));
    fixture.Step(input::InputEvent::MouseUp(input::MouseButton::Left));
    CHECK(pointerLog.Take(""));

    fixture.Configure([](PlayerController& value) noexcept { value.enableMouseOverEvents = true; });
    fixture.Step();
    CHECK(pointerLog.Take("Ahe Aae Ace "));
    CHECK(pointerLog.last.source == PointerHitSource::Mouse);
    fixture.Step(MouseTo(RightPixel));
    CHECK(pointerLog.Take("Acl Ahl Aal Bhe Bae Bce "));

    fixture.Configure([](PlayerController& value) noexcept { value.enableClickEvents = true; });
    fixture.Step(input::InputEvent::MouseDown(input::MouseButton::Left));
    CHECK(pointerLog.Take("Bhp Bap Bcp "));
    auto name = fixture.Current().Objects().Names()->TryIntern("LeftMouseButton");
    REQUIRE(name);
    CHECK(pointerLog.last.key == name.Value());
    fixture.Step(input::InputEvent::MouseDown(input::MouseButton::Right));
    CHECK(pointerLog.Take(""));

    PlayerSceneView covered = FlatView();
    covered.cursorOverWorld = false;
    REQUIRE(fixture.SetView(covered));
    fixture.Step(input::InputEvent::MouseUp(input::MouseButton::Left));
    CHECK(pointerLog.Take("Bhr Bar Bcr Bcl Bhl Bal "));
    REQUIRE(fixture.SetView(FlatView()));
    fixture.Step();
    CHECK(pointerLog.Take("Bhe Bae Bce "));

    // 한 프레임 안의 클릭이다.
    const input::InputEvent click[] = {input::InputEvent::MouseDown(input::MouseButton::Left),
                                       input::InputEvent::MouseUp(input::MouseButton::Left)};
    fixture.Step(Span<const input::InputEvent>(click, 2));
    CHECK(pointerLog.Take("Bhp Bap Bcp Bhr Bar Bcr "));
}

// clickKeys: 정한 키만 누르고, 모르는 이름은 건너뛴다.
TEST(PlayerPointer_MouseUsesTheClickKeys) {
    PointerFixture fixture;
    REQUIRE(fixture.Start());
    fixture.Configure([](PlayerController& value) noexcept {
        value.enableClickEvents = true;
        const char* const keys[] = {"NoSuchKey", "RightMouseButton", "E"};
        for (const char* key : keys) {
            String text(value.clickKeys.GetAllocator());
            CHECK(text.TryAssign(key));
            CHECK(value.clickKeys.TryPushBack(Move(text)));
        }
    });
    fixture.Step(MouseTo(LeftPixel));
    fixture.Step(input::InputEvent::MouseDown(input::MouseButton::Left));
    CHECK(pointerLog.Take(""));
    fixture.Step(input::InputEvent::MouseDown(input::MouseButton::Right));
    CHECK(pointerLog.Take("Ahp Aap Acp "));
    fixture.Step(input::InputEvent::KeyDown(input::Key::E));
    CHECK(pointerLog.Take("Ahp Aap Acp "));
    fixture.Step(input::InputEvent::KeyUp(input::Key::E));
    CHECK(pointerLog.Take("Ahr Aar Acr "));
}

// 판정할 수 없게 되면 나감으로 끝난다: 설정 끔, 시점 없음, 입력 끊김, PlayerController 파괴.
TEST(PlayerPointer_LeavesWhenItCannotPoint) {
    PointerFixture fixture;
    REQUIRE(fixture.Start());
    const auto hover = [&](bool enabled) noexcept {
        fixture.Configure([enabled](PlayerController& value) noexcept {
            value.enableMouseOverEvents = enabled;
            value.enableTouchOverEvents = enabled;
        });
    };
    hover(true);
    const input::InputEvent both[] = {MouseTo(LeftPixel), TouchAt(RightPixel)};
    fixture.Step(Span<const input::InputEvent>(both, 2));
    CHECK(pointerLog.Take("Bhp Bap Bcp Bhe Bae Bce Ahe Aae Ace "));
    hover(false);
    fixture.Step();
    CHECK(pointerLog.Take("Bcl Bhl Bal Acl Ahl Aal "));
    fixture.Step();
    CHECK(pointerLog.Take(""));

    hover(true);
    fixture.Step();
    CHECK(pointerLog.Take("Bhe Bae Bce Ahe Aae Ace "));
    REQUIRE(fixture.client->WithInstance([&](GameInstance& instance) noexcept {
        return instance.ClearLocalPlayerView(fixture.player);
    }));
    fixture.Step();
    CHECK(pointerLog.Take("Bcl Bhl Bal Acl Ahl Aal "));

    REQUIRE(fixture.SetView(FlatView()));
    fixture.Step();
    CHECK(pointerLog.Take("Bhe Bae Bce Ahe Aae Ace "));
    const auto connect = [&](const input::InputState* source) noexcept {
        CHECK(fixture.client->WithInstance([&](GameInstance& instance) noexcept {
            return instance.SetLocalPlayerInput(fixture.player, source);
        }));
    };
    connect(nullptr);
    fixture.Step();
    CHECK(pointerLog.Take("Bcl Bhl Bal Acl Ahl Aal "));

    connect(&fixture.state);
    fixture.Step();
    CHECK(pointerLog.Take("Bhe Bae Bce Ahe Aae Ace "));
    REQUIRE(fixture.Current().DestroyActor(fixture.controller));
    fixture.Step();
    CHECK(pointerLog.Take("Bcl Bhl Bal Acl Ahl Aal "));
}

// 처리기가 Actor를 지우면 그 뒤의 이벤트는 없다. 컴포넌트만 사라지면 Actor가 나감을 받는다.
TEST(PlayerPointer_SurvivesDestroyedTargets) {
    PointerFixture fixture;
    REQUIRE(fixture.Start());
    World& world = fixture.Current();
    fixture.Configure([](PlayerController& value) noexcept { value.enableTouchOverEvents = true; });
    REQUIRE(world.With<PointerProbeActor>(
        fixture.left, [](PointerProbeActor& value) noexcept { value.destroyWhenPressed = true; }));
    fixture.Step(TouchAt(LeftPixel));
    CHECK(pointerLog.Take("Ahp "));
    fixture.Step();
    fixture.Step(TouchOff(LeftPixel));
    CHECK(pointerLog.Take(""));

    // 들어온 컴포넌트가 사라지고 다른 컴포넌트가 root다.
    auto second = world.AddComponent<BoxComponent>(fixture.right);
    REQUIRE(second);
    REQUIRE(world.With<BoxComponent>(second.Value(), [&](BoxComponent& box) noexcept {
        PointerFixture::PlaceBox(box, Eye + Vec3d(BoxDistance, 50.0, 60.0));
    }));
    fixture.Listen(second.Value(), 'B', 'd');
    fixture.Step();
    const Vec2 above(RightPixel.x, RightPixel.y - 30.0f);
    fixture.Step(TouchAt(above));
    CHECK(pointerLog.Take("Bhp Bap Bdp Bhe Bae Bde "));
    REQUIRE(world.DestroyComponent(second.Value()));
    fixture.Step();
    CHECK(pointerLog.Take("Bhl Bal "));
}

// 파괴 요청한 것은 프레임이 끝나기 전에도 지나치고 그 뒤의 것을 맞힌다.
TEST(PlayerPointer_SeesThroughPendingDestroy) {
    PointerFixture fixture;
    REQUIRE(fixture.Start());
    World& world = fixture.Current();
    const ObjectHandle behind = fixture.Box('C', -50.0);
    REQUIRE(!behind.IsNull());
    REQUIRE(world.With<BoxComponent>(fixture.RootOf(behind), [](BoxComponent& box) noexcept {
        return box.SetRelativeLocation(Eye + Vec3d(BoxDistance * 2.0, -50.0, 0.0));
    }));
    fixture.Step();
    fixture.Step();
    REQUIRE(world.DestroyActor(fixture.left));
    fixture.Step(TouchAt(LeftPixel));
    CHECK(pointerLog.Take("Chp Cap Ccp "));
    REQUIRE(world.DestroyComponent(fixture.RootOf(behind)));
    fixture.Step(TouchOff(LeftPixel));
    CHECK(pointerLog.Take(""));
}

// 끝을 받지 못하고 사라진 손가락도 나감으로 끝난다: 입력 소스를 바로 바꿈, Tick이 꺼진 동안 뗌.
TEST(PlayerPointer_LeavesWhenAFingerVanishes) {
    PointerFixture fixture;
    REQUIRE(fixture.Start());
    fixture.Configure([](PlayerController& value) noexcept {
        value.enableTouchEvents = false;
        value.enableTouchOverEvents = true;
    });
    fixture.Step(TouchAt(LeftPixel));
    CHECK(pointerLog.Take("Ahe Aae Ace "));
    const input::InputState empty;
    const auto connect = [&](const input::InputState* source) noexcept {
        CHECK(fixture.client->WithInstance([&](GameInstance& instance) noexcept {
            return instance.SetLocalPlayerInput(fixture.player, source);
        }));
    };
    connect(&empty);
    fixture.Step();
    CHECK(pointerLog.Take("Acl Ahl Aal "));
    connect(&fixture.state);
    fixture.Step();
    CHECK(pointerLog.Take("Ahe Aae Ace "));
}

// 한 프레임 안에 닿고 옮기면 닿은 자리의 것을 누르고, 옮긴 자리의 것에 들어온다.
TEST(PlayerPointer_PressesWhereTheFingerLanded) {
    PointerFixture fixture;
    REQUIRE(fixture.Start());
    fixture.Configure([](PlayerController& value) noexcept { value.enableTouchOverEvents = true; });
    const input::InputEvent drag[] = {TouchAt(LeftPixel), TouchTo(RightPixel)};
    fixture.Step(Span<const input::InputEvent>(drag, 2));
    CHECK(pointerLog.Take("Ahp Aap Acp Bhe Bae Bce "));
    fixture.Step(TouchOff(RightPixel));
    CHECK(pointerLog.Take("Bhr Bar Bcr Bcl Bhl Bal "));
}

// 손가락마다 따로 가리킨다. 한 Actor를 둘이 가리키면 둘 다 들어오고 따로 나간다.
TEST(PlayerPointer_FingersPointSeparately) {
    PointerFixture fixture;
    REQUIRE(fixture.Start());
    fixture.Configure([](PlayerController& value) noexcept {
        value.enableTouchEvents = false;
        value.enableTouchOverEvents = true;
    });
    const input::InputEvent both[] = {TouchAt(LeftPixel, 0), TouchAt(LeftPixel, 1)};
    fixture.Step(Span<const input::InputEvent>(both, 2));
    CHECK(pointerLog.Take("Ahe Aae Ace Ahe Aae Ace "));
    fixture.Step(TouchTo(RightPixel, 1));
    CHECK(pointerLog.Take("Acl Ahl Aal Bhe Bae Bce "));
    CHECK(pointerLog.last.finger == 1);
    fixture.Step(TouchOff(LeftPixel, false, 0));
    CHECK(pointerLog.Take("Acl Ahl Aal "));
    CHECK(pointerLog.last.finger == 0);
}

// 끊긴 마우스 놓음은 cancelled이고, 커서가 창을 나가면 가리키는 것이 없다.
TEST(PlayerPointer_MouseCancelsAndLeavesTheWindow) {
    PointerFixture fixture;
    REQUIRE(fixture.Start());
    fixture.Configure([](PlayerController& value) noexcept {
        value.enableClickEvents = true;
        value.enableMouseOverEvents = true;
    });
    const input::InputEvent press[] = {MouseTo(LeftPixel),
                                       input::InputEvent::MouseDown(input::MouseButton::Left)};
    fixture.Step(Span<const input::InputEvent>(press, 2));
    CHECK(pointerLog.Take("Ahp Aap Acp Ahe Aae Ace "));
    fixture.Step(input::InputEvent::MouseUp(input::MouseButton::Left));
    CHECK(pointerLog.Take("Ahr Aar Acr "));
    CHECK(!pointerLog.lastCancelled);
    fixture.Step(input::InputEvent::MouseDown(input::MouseButton::Left));
    CHECK(pointerLog.Take("Ahp Aap Acp "));
    fixture.Step(input::InputEvent::FocusLost());
    CHECK(pointerLog.Take("Ahr Aar Acr "));
    CHECK(pointerLog.lastCancelled);

    input::InputEvent leave;
    leave.type = input::InputEventType::MouseLeave;
    fixture.Step(leave);
    CHECK(pointerLog.Take("Acl Ahl Aal "));
    fixture.Configure([](PlayerController& value) noexcept {
        HitResult hit;
        CHECK(!value.HitResultUnderCursor(QueryFilter::ByChannel(CollisionChannel::Visibility),
                                          true, hit));
    });
    fixture.Step(MouseTo(LeftPixel));
    CHECK(pointerLog.Take("Ahe Aae Ace "));
}

// 마우스로 터치를 흉내 내면 손가락 0의 이벤트가 오고 마우스 누름은 오지 않는다.
TEST(PlayerPointer_MouseEmulatesAFinger) {
    PointerFixture fixture;
    REQUIRE(fixture.Start());
    fixture.Configure([](PlayerController& value) noexcept { value.enableClickEvents = true; });
    fixture.state.SetMouseTouchEmulation(true);
    fixture.Step(MouseTo(LeftPixel));
    fixture.Step(input::InputEvent::MouseDown(input::MouseButton::Left));
    CHECK(pointerLog.Take("Ahp Aap Acp "));
    CHECK(pointerLog.last.source == PointerHitSource::Touch);
    fixture.Step(input::InputEvent::MouseUp(input::MouseButton::Left));
    CHECK(pointerLog.Take("Ahr Aar Acr "));
    CHECK(!pointerLog.lastCancelled);
}

// clickTraceChannel을 막는 것만 가리킨다.
TEST(PlayerPointer_UsesTheClickTraceChannel) {
    PointerFixture fixture;
    REQUIRE(fixture.Start());
    fixture.Configure([](PlayerController& value) noexcept {
        value.clickTraceChannel = CollisionChannel::Camera;
    });
    const ObjectHandle actors[] = {fixture.left, fixture.right};
    for (const ObjectHandle actor : actors) {
        const CollisionResponse response =
            actor == fixture.left ? CollisionResponse::Ignore : CollisionResponse::Block;
        REQUIRE(fixture.Current().With<BoxComponent>(
            fixture.RootOf(actor), [response](BoxComponent& box) noexcept {
                return box.SetCollisionResponseToChannel(CollisionChannel::Camera, response);
            }));
    }

    fixture.Step();
    fixture.Step(TouchAt(LeftPixel, 0));
    CHECK(pointerLog.Take(""));
    fixture.Step(TouchAt(RightPixel, 1));
    CHECK(pointerLog.Take("Bhp Bap Bcp "));
}

// 이 플레이어의 자리 밖은 남의 화면이라 아무것도 누르지 않는다. 자리 안은 옮긴 만큼 어긋나지
// 않는다.
TEST(PlayerPointer_KeepsToItsPartOfTheScreen) {
    PointerFixture fixture;
    REQUIRE(fixture.Start());
    PlayerSceneView second = FlatView();
    second.rectMin = Vec2(ScreenSize, 0.0f);
    REQUIRE(fixture.SetView(second));
    fixture.Step(TouchAt(LeftPixel, 0));
    CHECK(pointerLog.Take(""));
    fixture.Step(TouchAt(Vec2(LeftPixel.x + ScreenSize, LeftPixel.y), 1));
    CHECK(pointerLog.Take("Ahp Aap Acp "));
}

// 처리기가 PlayerController를 지워도 그 프레임을 마치고, 들어온 것은 나간다.
TEST(PlayerPointer_SurvivesItsOwnDestruction) {
    PointerFixture fixture;
    REQUIRE(fixture.Start());
    fixture.Configure([](PlayerController& value) noexcept { value.enableTouchOverEvents = true; });
    REQUIRE(fixture.Current().With<PointerProbeActor>(
        fixture.left,
        [](PointerProbeActor& value) noexcept { value.destroyControllerWhenPressed = true; }));
    fixture.Step(TouchAt(LeftPixel));
    CHECK(pointerLog.Take("Ahp Aap Acp Ahe Aae Ace Acl Ahl Aal "));
    fixture.Step(TouchOff(LeftPixel));
    CHECK(pointerLog.Take(""));
}

// 화면의 눌림 영역이 가져간 마우스는 World에 가지 않는다. enableClickEvents가 꺼져 있어도 묻는다.
TEST(PlayerPointer_ScreenTakesTheMouse) {
    PointerFixture fixture;
    REQUIRE(fixture.Start());
    HalfScreenTarget screen(fixture);
    fixture.Step(MouseTo(LeftPixel));
    CHECK(pointerLog.Take("Sme "));
    fixture.Step(input::InputEvent::MouseDown(input::MouseButton::Left));
    fixture.Step(input::InputEvent::MouseUp(input::MouseButton::Left));
    CHECK(pointerLog.Take("Smp Smr "));

    fixture.Configure([](PlayerController& value) noexcept {
        value.enableClickEvents = true;
        value.enableMouseOverEvents = true;
    });
    fixture.Step(input::InputEvent::MouseDown(input::MouseButton::Left));
    CHECK(pointerLog.Take("Smp "));
    fixture.Step(MouseTo(RightPixel));
    CHECK(pointerLog.Take("Sml Bhe Bae Bce "));
    fixture.Step(input::InputEvent::MouseUp(input::MouseButton::Left));
    // 영역이 가져간 누름의 놓음은 어디에서 놓든 Actor에 가지 않는다.
    CHECK(pointerLog.Take("Smr "));
    fixture.Step(MouseTo(LeftPixel));
    CHECK(pointerLog.Take("Sme Bcl Bhl Bal "));

    // clickKeys에서 빠진 키도 놓으면 끝난다.
    fixture.Step(input::InputEvent::MouseDown(input::MouseButton::Left));
    CHECK(pointerLog.Take("Smp "));
    fixture.Configure([&](PlayerController& value) noexcept {
        String right(fixture.allocator);
        CHECK(right.TryAssign("RightMouseButton"));
        CHECK(value.clickKeys.TryPushBack(Move(right)));
    });
    fixture.Step(input::InputEvent::MouseUp(input::MouseButton::Left));
    CHECK(pointerLog.Take("Smr "));

    // 커서가 숨거나 UI가 가리면 누르지 못하지만, 놓음은 온다.
    fixture.Step(input::InputEvent::MouseDown(input::MouseButton::Right));
    CHECK(pointerLog.Take("Smp "));
    PlayerSceneView covered = FlatView();
    covered.cursorOverWorld = false;
    REQUIRE(fixture.SetView(covered));
    fixture.Step(input::InputEvent::MouseUp(input::MouseButton::Right));
    CHECK(pointerLog.Take("Smr Sml "));
    fixture.Step(input::InputEvent::MouseDown(input::MouseButton::Right));
    CHECK(pointerLog.Take("Ahp Aap Acp "));
}

// 손가락도 영역이 먼저다. 가져가지 않은 손가락은 World가 받는다.
TEST(PlayerPointer_ScreenTakesFingers) {
    PointerFixture fixture;
    REQUIRE(fixture.Start());
    HalfScreenTarget screen(fixture);
    fixture.Step(TouchAt(LeftPixel));
    CHECK(pointerLog.Take("Stp Ste "));
    fixture.Step(TouchTo(RightPixel));
    CHECK(pointerLog.Take("Stl "));
    fixture.Step(TouchOff(RightPixel));
    CHECK(pointerLog.Take("Str "));
    fixture.Step(TouchAt(RightPixel));
    CHECK(pointerLog.Take("Stp Bhp Bap Bcp "));
    fixture.Step(TouchOff(LeftPixel, true));
    CHECK(pointerLog.Take("Ste Stx Stl "));

    // World에 보내지 않게 해도 영역에는 묻는다.
    fixture.Configure([](PlayerController& value) noexcept { value.enableTouchEvents = false; });
    const input::InputEvent tap[] = {TouchAt(LeftPixel), TouchOff(LeftPixel)};
    fixture.Step(Span<const input::InputEvent>(tap, 2));
    CHECK(pointerLog.Take("Stp Ste Str Stl "));
}

// UI를 숨기거나, 시점이 없거나, 플레이어가 떠나면 영역을 묻지 않고 누르던 것을 끝낸다.
TEST(PlayerPointer_ScreenHitsEndWithTheScreen) {
    PointerFixture fixture;
    REQUIRE(fixture.Start());
    HalfScreenTarget screen(fixture);
    fixture.Step(MouseTo(LeftPixel));
    CHECK(pointerLog.Take("Sme ") && screen.cancels == 0);
    fixture.Configure([](PlayerController& value) noexcept { value.SetGameUiHidden(true); });
    fixture.Step(input::InputEvent::MouseDown(input::MouseButton::Left));
    CHECK(pointerLog.Take("") && screen.cancels == 1);
    fixture.Configure([](PlayerController& value) noexcept { value.SetGameUiHidden(false); });
    REQUIRE(fixture.client->WithInstance([&](GameInstance& instance) noexcept {
        return instance.ClearLocalPlayerView(fixture.player);
    }));
    fixture.Step();
    CHECK(screen.cancels == 2);
    REQUIRE(fixture.SetView(FlatView()));
    fixture.Step();
    CHECK(screen.cancels == 2);
    REQUIRE(fixture.Current().DestroyActor(fixture.controller));
    fixture.Step();
    CHECK(screen.cancels == 3);
}

// 영역이 가져간 누름의 놓음은 그사이 UI를 숨겨도 World에 가지 않는다.
TEST(PlayerPointer_HidingTheScreenKeepsTheReleaseFromTheWorld) {
    PointerFixture fixture;
    REQUIRE(fixture.Start());
    HalfScreenTarget screen(fixture);
    const auto hide = [&](bool hidden) noexcept {
        fixture.Configure([hidden](PlayerController& value) noexcept {
            value.enableClickEvents = true;
            value.SetGameUiHidden(hidden);
        });
    };
    hide(false);
    const input::InputEvent down[] = {MouseTo(LeftPixel),
                                      input::InputEvent::MouseDown(input::MouseButton::Left)};
    fixture.Step(Span<const input::InputEvent>(down, 2));
    CHECK(pointerLog.Take("Smp Sme "));
    hide(true);
    fixture.Step();
    fixture.Step(input::InputEvent::MouseUp(input::MouseButton::Left));
    CHECK(pointerLog.Take(""));
    // 다음 누름은 World의 것이다.
    fixture.Step(input::InputEvent::MouseDown(input::MouseButton::Left));
    CHECK(pointerLog.Take("Ahp Aap Acp "));
    fixture.Step(input::InputEvent::MouseUp(input::MouseButton::Left));
    CHECK(pointerLog.Take("Ahr Aar Acr "));

    hide(false);
    fixture.Step(TouchAt(LeftPixel));
    hide(true);
    fixture.Step();
    (void)pointerLog.Take("");
    fixture.Step(TouchOff(LeftPixel));
    CHECK(pointerLog.Take(""));
}

// 사건을 받은 코드가 대상을 떼면 그 뒤로는 부르지 않는다. 가져간 누름의 놓음은 World에 가지 않는다.
TEST(PlayerPointer_TheScreenMayDetachInsideAnEvent) {
    PointerFixture fixture;
    REQUIRE(fixture.Start());
    HalfScreenTarget screen(fixture);
    screen.detachesOnPress = true;
    const input::InputEvent downs[] = {TouchAt(LeftPixel, 0), TouchAt(LeftPixel, 1)};
    fixture.Step(Span<const input::InputEvent>(downs, 2));
    CHECK(screen.Gameplay().GetScreenHitTarget() == nullptr);
    CHECK(pointerLog.Take("Stp Ahp Aap Acp "));
    const input::InputEvent ups[] = {TouchOff(LeftPixel, false, 0), TouchOff(LeftPixel, false, 1)};
    fixture.Step(Span<const input::InputEvent>(ups, 2));
    CHECK(pointerLog.Take("Ahr Aar Acr "));

    REQUIRE(screen.Gameplay().SetScreenHitTarget(&screen));
    const input::InputEvent both[] = {TouchAt(LeftPixel, 2), MouseTo(LeftPixel),
                                      input::InputEvent::MouseDown(input::MouseButton::Left)};
    fixture.Step(Span<const input::InputEvent>(both, 3));
    CHECK(screen.Gameplay().GetScreenHitTarget() == nullptr);
    CHECK(pointerLog.Take("Stp "));
}

// 재생성이 대상의 handle을 바꾸면 새 객체가 가리키던 것이 되어 나감을 받는다.
TEST(PlayerPointer_FollowsRegeneratedTargets) {
    PointerFixture fixture;
    REQUIRE(fixture.Start());
    fixture.Configure([](PlayerController& value) noexcept {
        value.enableTouchEvents = false;
        value.enableTouchOverEvents = true;
        value.enableMouseOverEvents = true;
    });
    const input::InputEvent both[] = {TouchAt(LeftPixel), MouseTo(LeftPixel)};
    fixture.Step(Span<const input::InputEvent>(both, 2));
    CHECK(pointerLog.Take("Ahe Aae Ace Ahe Aae Ace "));
    struct Moved {
        ObjectHandle from[2];
        ObjectHandle to[2];
    };
    Moved moved{{fixture.left, fixture.RootOf(fixture.left)},
                {fixture.right, fixture.RootOf(fixture.right)}};
    const auto remap = [](void* user, ObjectHandle old) noexcept {
        const Moved& table = *static_cast<const Moved*>(user);
        for (uint32 index = 0; index < 2; ++index) {
            if (table.from[index] == old) {
                return table.to[index];
            }
        }

        return old;
    };
    REQUIRE(fixture.Current().RemapRegeneratedHandles(remap, &moved));
    fixture.Step();
    CHECK(pointerLog.Take("Bcl Bhl Bal Ahe Aae Ace Bcl Bhl Bal Ahe Aae Ace "));
}

// World가 pause여도 보낸다(UE도 PlayerController의 입력 처리는 pause 중에 돈다).
TEST(PlayerPointer_WorksWhilePaused) {
    PointerFixture fixture;
    REQUIRE(fixture.Start());
    fixture.Current().SetPaused(true);
    fixture.Step(TouchAt(LeftPixel));
    CHECK(pointerLog.Take("Ahp Aap Acp "));
    fixture.Current().SetPaused(false);
    fixture.Step(TouchOff(LeftPixel));
    CHECK(pointerLog.Take("Ahr Aar Acr "));
}

// 커서 따라가기: 이동과 자리 있는 단추·휠이 옮기고, 나감이 비우고, 나머지는 그대로 둔다.
TEST(GameScreenState_TracksTheMouse) {
    using input::InputEvent;
    using input::MouseButton;
    GameScreenState screen;
    const auto isAt = [&screen](Vec2 at) noexcept {
        return screen.mousePosition.HasValue() && screen.mousePosition.Value() == at;
    };
    CHECK(!screen.mousePosition.HasValue());

    const InputEvent moves[] = {MouseTo(LeftPixel), MouseTo(RightPixel)};
    screen.TrackMouse(moves);
    CHECK(isAt(RightPixel));
    screen.TrackMouse(InputEvent::MouseDown(MouseButton::Left, 3.0f, 4.0f));
    CHECK(isAt(Vec2(3.0f, 4.0f)));
    screen.TrackMouse(InputEvent::MouseUp(MouseButton::Left, 5.0f, 6.0f));
    CHECK(isAt(Vec2(5.0f, 6.0f)));
    screen.TrackMouse(InputEvent::MouseWheel(1.0f, 7.0f, 8.0f));
    CHECK(isAt(Vec2(7.0f, 8.0f)));
    // 잠근 커서의 이동은 잠근 자리다.
    screen.TrackMouse(InputEvent::MouseMoveRelative(9.0f, 10.0f, 50.0f, 50.0f));
    CHECK(isAt(Vec2(9.0f, 10.0f)));

    // 자리를 말하지 않거나 마우스가 아니거나 유한하지 않다.
    const float infinite = platform::PlatformMath::Infinity<float>();
    const InputEvent others[] = {InputEvent::MouseUp(MouseButton::Left), TouchAt(LeftPixel),
                                 InputEvent::FocusLost(), InputEvent::CaptureLost(),
                                 InputEvent::MouseMove(infinite, 1.0f)};
    screen.TrackMouse(others);
    CHECK(isAt(Vec2(9.0f, 10.0f)));

    InputEvent leave;
    leave.type = input::InputEventType::MouseLeave;
    screen.TrackMouse(leave);
    CHECK(!screen.mousePosition.HasValue());
    screen.TrackMouse(MouseTo(LeftPixel));
    CHECK(isAt(LeftPixel));
}

// 호스트가 넣은 화면 크기와 커서: 시점과 입력 원천이 없어도 알고, 뒤에 생긴 플레이어와 다시 연
// World도 받으며, 연결이 끊기면 비운다.
TEST(PlayerPointer_KnowsTheGameScreen) {
    // GetMousePosition이 거짓이면 그대로 남는 값이다.
    constexpr Vec2 Unknown(-7.0f, -9.0f);
    struct Seen {
        IntVec2 size{-1, -1};
        Vec2 mouse;
        bool found = false;
    };
    PointerFixture fixture;
    fixture.game.gameScreenSize = IntVec2(1280, 720);
    REQUIRE(fixture.Start());
    const auto show = [&](IntVec2 size, const Optional<Vec2>& mouse) noexcept {
        GameScreenState screen;
        screen.size = size;
        screen.mousePosition = mouse;
        return fixture.client->WithInstance(
            [&screen](GameInstance& instance) noexcept { return instance.SetGameScreen(screen); });
    };
    const auto controllerOf = [&](uint32 index) noexcept {
        auto found = fixture.client->WithInstance([index](GameInstance& instance) noexcept {
            return instance.WithLocalPlayer(
                instance.LocalPlayerAt(index),
                [](LocalPlayer& local) noexcept { return local.PlayerControllerHandle(); });
        });
        return found ? found.Value() : ObjectHandle();
    };
    const auto sees = [&](ObjectHandle controller) noexcept {
        Seen seen;
        seen.mouse = Unknown;
        CHECK(fixture.Current().With<PlayerController>(
            controller, [&seen](PlayerController& value) noexcept {
                value.GetViewportSize(seen.size.x, seen.size.y);
                seen.found = value.GetMousePosition(seen.mouse.x, seen.mouse.y);
            }));
        return seen;
    };
    const auto matches = [&](ObjectHandle controller, IntVec2 size,
                             const Optional<Vec2>& mouse) noexcept {
        const Seen seen = sees(controller);
        return seen.size == size && seen.found == mouse.HasValue() &&
               seen.mouse == (mouse ? mouse.Value() : Unknown);
    };

    // 호스트가 아직 넣지 않았다. 크기는 설정의 것이고 시점(100x100)의 것이 아니다.
    CHECK(matches(fixture.controller, IntVec2(1280, 720), {}));
    REQUIRE(show(IntVec2(1920, 1080), LeftPixel));
    CHECK(matches(fixture.controller, IntVec2(1920, 1080), LeftPixel));

    // 게임이 받은 이동과 상관없다.
    fixture.Step(MouseTo(EmptyPixel));
    CHECK(matches(fixture.controller, IntVec2(1920, 1080), LeftPixel));

    // 틀린 값은 앞 값을 남긴다.
    const float infinite = platform::PlatformMath::Infinity<float>();
    CHECK(show(IntVec2(-1, 1080), {}).Error() == ErrorCode::InvalidArgument);
    CHECK(show(IntVec2(1920, -1), {}).Error() == ErrorCode::InvalidArgument);
    CHECK(show(IntVec2(10, 10), Vec2(infinite, 0.0f)).Error() == ErrorCode::InvalidArgument);
    CHECK(show(IntVec2(10, 10), Vec2(0.0f, infinite)).Error() == ErrorCode::InvalidArgument);
    CHECK(matches(fixture.controller, IntVec2(1920, 1080), LeftPixel));

    // 장면을 그리지 않고 입력 원천이 없어도 안다.
    REQUIRE(fixture.client->WithInstance([&](GameInstance& instance) noexcept {
        return instance.ClearLocalPlayerView(fixture.player);
    }));
    REQUIRE(fixture.client->WithInstance([&](GameInstance& instance) noexcept {
        return instance.SetLocalPlayerInput(fixture.player, nullptr);
    }));
    fixture.Step();
    CHECK(matches(fixture.controller, IntVec2(1920, 1080), LeftPixel));

    // 뒤에 더한 플레이어도 화면 전체를 받고, 바뀌면 모두 바뀐다.
    REQUIRE(fixture.client->WithInstance(
        [](GameInstance& instance) noexcept { return instance.CreateLocalPlayer(1); }));
    const ObjectHandle second = controllerOf(1);
    REQUIRE(!second.IsNull());
    CHECK(matches(second, IntVec2(1920, 1080), LeftPixel));
    REQUIRE(show(IntVec2(800, 600), {}));
    CHECK(matches(fixture.controller, IntVec2(800, 600), {}));
    CHECK(matches(second, IntVec2(800, 600), {}));

    // 다시 연 World의 새 PlayerController도 받는다.
    REQUIRE(show(IntVec2(800, 600), RightPixel));
    MapDesc next;
    next.name = "AnotherField";
    REQUIRE(fixture.client->WithInstance(
        [&next](GameInstance& instance) noexcept { return instance.OpenWorld(next); }));
    fixture.Step();
    const ObjectHandle reopened = controllerOf(0);
    REQUIRE(!reopened.IsNull());
    CHECK(matches(reopened, IntVec2(800, 600), RightPixel));

    // 연결이 끊기면 모른다.
    CHECK(fixture.Current().With<PlayerController>(
        reopened, [](PlayerController& value) noexcept { value.ClearPlayer(); }));
    CHECK(matches(reopened, IntVec2(0, 0), {}));
}

// 시작 크기가 음수면 엔진이 켜지지 않는다.
TEST(PlayerPointer_RejectsANegativeStartingScreen) {
    PointerFixture fixture;
    fixture.game.gameScreenSize = IntVec2(-1, 720);
    CHECK(!fixture.Start());
    fixture.engine.Reset();
}

} // namespace rocks::gameplay_player_pointer_tests_file

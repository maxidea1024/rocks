#include <Base/InitializerList.h>
#include <Core/Memory/SystemAllocator.h>
#include <Gameplay/Camera/CameraDirector.generated.h>
#include <Gameplay/Camera/CameraDirector.h>
#include <Gameplay/Camera/CameraShakeSourceComponent.generated.h>
#include <Gameplay/Camera/CameraShakeSourceComponent.h>
#include <Gameplay/Camera/Shakes/CameraShakeModifier.h>
#include <Gameplay/Controller.generated.h>
#include <Gameplay/GameDirector.generated.h>
#include <Gameplay/GameDirector.h>
#include <Gameplay/GameInstance.generated.h>
#include <Gameplay/GameInstanceClient.h>
#include <Gameplay/LocalPlayer.generated.h>
#include <Gameplay/Pawn.generated.h>
#include <Gameplay/Pawn.h>
#include <Gameplay/PlayerController.generated.h>
#include <Gameplay/PlayerController.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/Camera/CameraComponent.generated.h>
#include <World/Camera/CameraComponent.h>
#include <World/SceneComponent.generated.h>
#include <World/SceneComponent.h>
#include <stdio.h>
#include <string.h>

// 시험 실행기(Programs/FoundationTests/Private/Main.cpp)가 정의한다.
namespace rocks::test {
ModuleLoader& ProcessModules() noexcept;
} // namespace rocks::test

// CameraDirector 시험이다(Docs/Design/EngineRuntime 37장 CR29a): view blend·비율 함수, view target
// 전환과 hook 짝, camera modifier, 시점 입력·제한, fade, camera cut·직전 프레임 view.
using namespace rocks;
namespace gameplay_camera_director_tests_file {

namespace {

constexpr double Step = 1.0 / 60.0;
constexpr double Tolerance = 1.0e-9;

bool Near(double a, double b, double tolerance = Tolerance) noexcept {
    return math::Abs(a - b) <= tolerance;
}

// --- view target hook 기록 ---

struct HookRecord {
    bool become;
    ObjectHandle actor;
};

constexpr uint32 MaxHooks = 32;
HookRecord hooks[MaxHooks];
uint32 hookCount = 0;

void ResetHooks() noexcept {
    hookCount = 0;
}

void RecordHook(bool become, ObjectHandle actor) noexcept {
    if (hookCount < MaxHooks) {
        hooks[hookCount++] = HookRecord{become, actor};
    }
}

// 기록이 expected(Become이면 참)와 같은지다.
bool HooksAre(std::initializer_list<HookRecord> expected) noexcept {
    bool same = hookCount == expected.size();
    uint32 index = 0;
    for (const HookRecord& item : expected) {
        if (!same) {
            break;
        }

        same = hooks[index].become == item.become && hooks[index].actor == item.actor;
        ++index;
    }

    if (!same) {
        printf("  hooks:");
        for (uint32 i = 0; i < hookCount; ++i) {
            printf(" %s#%u", hooks[i].become ? "B" : "E", hooks[i].actor.slot);
        }

        printf("\n");
    }

    return same;
}

HookRecord Become(ObjectHandle actor) noexcept {
    return HookRecord{true, actor};
}

HookRecord End(ObjectHandle actor) noexcept {
    return HookRecord{false, actor};
}

// 위치가 있는 대상 Actor다(root SceneComponent). hook을 기록하고, retarget이 있으면 처음 Become에서
// 그 director의 대상을 retarget으로 바꾼다(hook 안 재호출 시험).
class Marker final : public Actor {
    ROCKS_NATIVE_TYPE(Marker, Actor, 0x3c81f05a9d2e4b67ull, 0x8a17d6e2b4c90f35ull)

public:
    explicit Marker(Allocator& allocator) noexcept : Actor(allocator) {
    }

    Result<void> OnAwake() noexcept override {
        auto root = GetWorld().AddComponent<SceneComponent>(Handle());
        if (!root) {
            return Result<void>::Failure(root.Error());
        }

        return SetRootComponent(root.Value());
    }

    void OnBecomeViewTarget(ObjectHandle) noexcept override {
        RecordHook(true, Handle());
        if (!retarget.IsNull()) {
            const ObjectHandle next = retarget;
            retarget = {};
            (void)GetWorld().With<CameraDirector>(
                director, [next](CameraDirector& camera) noexcept { camera.SetViewTarget(next); });
        }
    }

    void OnEndViewTarget(ObjectHandle) noexcept override {
        RecordHook(false, Handle());
    }

    ObjectHandle director;
    ObjectHandle retarget;
};

class CameraPawn final : public Pawn {
    ROCKS_NATIVE_TYPE(CameraPawn, Pawn, 0x6d2e9b14c07a5f83ull, 0x1f94a3c6e8b27d50ull)

public:
    explicit CameraPawn(Allocator& allocator) noexcept : Pawn(allocator) {
    }

    Result<void> OnAwake() noexcept override {
        auto root = GetWorld().AddComponent<SceneComponent>(Handle());
        if (!root) {
            return Result<void>::Failure(root.Error());
        }

        return SetRootComponent(root.Value());
    }

    void OnBecomeViewTarget(ObjectHandle) noexcept override {
        RecordHook(true, Handle());
        if (!retarget.IsNull()) {
            const ObjectHandle next = retarget;
            retarget = {};
            (void)GetWorld().With<CameraDirector>(
                director, [next](CameraDirector& camera) noexcept { camera.SetViewTarget(next); });
        }
    }

    void OnEndViewTarget(ObjectHandle) noexcept override {
        RecordHook(false, Handle());
    }

    ObjectHandle director;
    ObjectHandle retarget;
};

// OnUpdateView가 fov에 FovBoost를 더하는 director다.
class BoostDirector final : public CameraDirector {
    ROCKS_NATIVE_TYPE(BoostDirector, CameraDirector, 0x9b4f2c7e1a06d358ull, 0x5e83b0d9f2c4a716ull)

public:
    static constexpr double FovBoost = 10.0;

    explicit BoostDirector(Allocator& allocator) noexcept : CameraDirector(allocator) {
    }

protected:
    void OnUpdateView(CameraView& view) noexcept override {
        view.fov += FovBoost;
    }
};

class CameraGameDirector final : public GameDirector {
    ROCKS_NATIVE_TYPE(CameraGameDirector, GameDirector, 0x47c0e9a3b5d21f68ull,
                      0xd3a6f18e0b7c4925ull)

public:
    explicit CameraGameDirector(Allocator& allocator) noexcept : GameDirector(allocator) {
        defaultPawnType = ObjectTypeIdOf<CameraPawn>();
    }
};

template <class T>
Result<void> RegisterOne(TypeRegistry& types) noexcept {
    auto registered = RegisterNativeClass<T>(types);
    return registered ? Result<void>::Success() : Result<void>::Failure(registered.Error());
}

Result<void> RegisterTestTypes(TypeRegistry& types) noexcept {
    Result<void> registered = RegisterOne<Marker>(types);
    if (registered) {
        registered = RegisterOne<CameraPawn>(types);
    }

    if (registered) {
        registered = RegisterOne<BoostDirector>(types);
    }

    if (registered) {
        registered = RegisterOne<CameraGameDirector>(types);
    }

    return registered;
}

// --- modifier ---

constexpr uint32 MaxModifyLog = 32;
char modifyLog[MaxModifyLog + 1] = {};
uint32 modifyLength = 0;
// 파괴된 TestModifier 수다(순회 중 제거의 파괴 시점).
int destroyedModifiers = 0;

void ResetModifyLog() noexcept {
    modifyLength = 0;
    modifyLog[0] = '\0';
    destroyedModifiers = 0;
}

bool ModifyLogIs(const char* expected) noexcept {
    const bool same = strcmp(modifyLog, expected) == 0;
    if (!same) {
        printf("  modify log: %s (expected %s)\n", modifyLog, expected);
    }

    return same;
}

class TestModifier final : public CameraModifier {
public:
    explicit TestModifier(char name, uint8 priority = DefaultPriority, bool exclusive = false,
                          bool stop = false) noexcept
        : name_(name), stop_(stop) {
        SetPriority(priority);
        SetExclusive(exclusive);
    }

    ~TestModifier() noexcept override {
        ++destroyedModifiers;
    }

    // 소유 Director를 빌려 function을 부른다(빌리면 참).
    template <class F>
    bool WithDirector(F&& function) noexcept {
        return GetWorld() != nullptr &&
               GetWorld()->With<CameraDirector>(Director(), Forward<F>(function)).IsOk();
    }

    // 다음 OnModifyCamera에서 Director에서 뺄 modifier·더할 modifier다.
    CameraModifier* removeOnModify = nullptr;
    bool addOnModify = false;
    bool stopRotation = false;
    // 다음 ProcessViewRotation에서 뺄 modifier다.
    CameraModifier* removeOnRotate = nullptr;
    // switchOnCall번째 OnModifyCamera에서 그 대상으로 바로 바꾼다(0이면 없음).
    ObjectHandle switchTarget;
    int switchOnCall = 0;
    // 참이면 OnModifyCamera에서 UpdateCamera·ProcessViewRotation을 다시 부른다(무시돼야 한다).
    bool reenter = false;
    int added = 0;
    int calls = 0;

protected:
    bool OnModifyCamera(double, CameraView& view) noexcept override {
        if (modifyLength < MaxModifyLog) {
            modifyLog[modifyLength++] = name_;
            modifyLog[modifyLength] = '\0';
        }

        view.fov += 1.0;
        ++calls;
        if (switchOnCall != 0 && calls == switchOnCall) {
            CHECK(WithDirector(
                [&](CameraDirector& director) noexcept { director.SetViewTarget(switchTarget); }));
        }

        if (reenter) {
            reenter = false;
            CHECK(WithDirector([](CameraDirector& director) noexcept {
                director.UpdateCamera(Step);
                Rotator<double> rotation;
                Rotator<double> delta;
                director.ProcessViewRotation(Step, rotation, delta);
            }));
        }

        if (removeOnModify != nullptr) {
            CHECK(WithDirector([&](CameraDirector& director) noexcept {
                CHECK(director.RemoveCameraModifier(removeOnModify));
            }));
            removeOnModify = nullptr;
        }

        if (addOnModify) {
            addOnModify = false;
            CHECK(WithDirector([](CameraDirector& director) noexcept {
                CHECK(director.AddNewCameraModifier<TestModifier>('n', uint8{0}).IsOk());
            }));
        }

        return stop_;
    }

    bool ProcessViewRotation(ObjectHandle, double, Rotator<double>&,
                             Rotator<double>& delta) noexcept override {
        if (modifyLength < MaxModifyLog) {
            modifyLog[modifyLength++] = name_;
            modifyLog[modifyLength] = '\0';
        }

        delta.yaw += 1.0;
        if (removeOnRotate != nullptr) {
            CHECK(WithDirector([&](CameraDirector& director) noexcept {
                CHECK(director.RemoveCameraModifier(removeOnRotate));
            }));
            removeOnRotate = nullptr;
        }

        return stopRotation;
    }

    void OnAdded() noexcept override {
        ++added;
    }

private:
    char name_;
    bool stop_;
};

// --- camera shake(CR29b) ---

// 사용자 shake 패턴의 기록·동작이다(시험이 소유한다 — 패턴은 끝나면 파괴된다).
struct ScriptShake {
    Vec3d offset;
    uint8 flags = 0;
    PostProcessSettings post;
    float postWeight = 0.0f;
    int updates = 0;
    bool finished = false;
    // 갱신 중 할 일: 이 handle을 즉시 정지하고, 참이면 새 사용자 shake를 시작한다.
    CameraDirector* director = nullptr;
    CameraShakeHandle stopOnUpdate;
    ScriptShake* startOnUpdate = nullptr;
    CameraShakeHandle started;
    Allocator* allocator = nullptr;
    // 재진입 시험의 hook이다(director가 있을 때만): Start·Stop·Teardown·Update 안에서 Director를
    // 다시 부른다.
    bool stopAllInStart = false;
    bool removeModifierInStop = false;
    bool stopAllInTeardown = false;
    bool removeModifierInUpdate = false;
    // Start 안에서 shake modifier를 지운 뒤 UpdateCamera를 부른다(정리가 실행 중인 modifier를
    // 파괴하지 않아야 한다).
    bool removeAndUpdateInStart = false;
    const CameraShakeDefinition* restartOnUpdate = nullptr;
    int stops = 0;
    int teardowns = 0;
    int* destroyed = nullptr;
};

class ScriptPattern final : public CameraShakePattern {
public:
    explicit ScriptPattern(ScriptShake& script) noexcept : script_(&script) {
    }

    ~ScriptPattern() noexcept override {
        if (script_->destroyed != nullptr) {
            ++*script_->destroyed;
        }
    }

    CameraShakeInfo Info() const noexcept override {
        CameraShakeInfo info;
        info.durationType = CameraShakeDurationType::Infinite;
        return info;
    }

    void Start(const CameraShakePatternStartParams&) noexcept override {
        script_->finished = false;
        if (script_->director != nullptr && script_->stopAllInStart) {
            script_->stopAllInStart = false;
            script_->director->StopAllCameraShakes(true);
        }

        if (script_->director != nullptr && script_->removeAndUpdateInStart) {
            script_->removeAndUpdateInStart = false;
            CHECK(script_->director->RemoveCameraModifier(script_->director->ShakeModifier()));
            script_->director->UpdateCamera(0.0);
        }
    }

    void Update(const CameraShakePatternUpdateParams&,
                CameraShakePatternUpdateResult& result) noexcept override;

    bool IsFinished() const noexcept override {
        return script_->finished;
    }

    void Stop(bool) noexcept override {
        script_->finished = true;
        ++script_->stops;
        if (script_->director != nullptr && script_->removeModifierInStop) {
            script_->removeModifierInStop = false;
            CHECK(script_->director->RemoveCameraModifier(script_->director->ShakeModifier()));
        }
    }

    void Teardown() noexcept override {
        ++script_->teardowns;
        if (script_->director != nullptr && script_->stopAllInTeardown) {
            script_->stopAllInTeardown = false;
            script_->director->StopAllCameraShakes(true);
        }
    }

private:
    ScriptShake* script_;
};

Result<CameraShakeHandle> StartScript(CameraDirector& director, ScriptShake& script,
                                      Allocator& allocator,
                                      const CameraShakeStartParams& params = {}) noexcept {
    auto pattern = UniquePtr<ScriptPattern>::TryMake(allocator, script);
    if (!pattern) {
        return Result<CameraShakeHandle>::Failure(pattern.Error());
    }

    return director.StartCameraShakePattern(UniquePtr<CameraShakePattern>(Move(pattern.Value())),
                                            params);
}

void ScriptPattern::Update(const CameraShakePatternUpdateParams&,
                           CameraShakePatternUpdateResult& result) noexcept {
    ++script_->updates;
    result.location = script_->offset;
    result.flags = script_->flags;
    result.postProcessSettings = script_->post;
    result.postProcessBlendWeight = script_->postWeight;
    if (script_->director == nullptr) {
        return;
    }

    if (script_->removeModifierInUpdate) {
        script_->removeModifierInUpdate = false;
        CHECK(script_->director->RemoveCameraModifier(script_->director->ShakeModifier()));
        return;
    }

    if (script_->restartOnUpdate != nullptr) {
        // 같은 갱신 안에서 즉시 정지한 single instance를 정리 전에 재시작하면 되살아난다.
        script_->director->StopAllInstancesOfCameraShake(*script_->restartOnUpdate, true);
        auto restarted = script_->director->StartCameraShake(*script_->restartOnUpdate);
        CHECK(restarted.IsOk());
        script_->started = restarted ? restarted.Value() : CameraShakeHandle{};
        script_->restartOnUpdate = nullptr;
    }

    if (!script_->stopOnUpdate.IsNull()) {
        script_->director->StopCameraShake(script_->stopOnUpdate, true);
        script_->stopOnUpdate = {};
    }

    if (script_->startOnUpdate != nullptr) {
        auto started =
            StartScript(*script_->director, *script_->startOnUpdate, *script_->allocator);
        CHECK(started.IsOk());
        script_->started = started ? started.Value() : CameraShakeHandle{};
        script_->startOnUpdate = nullptr;
    }
}

// x만 흔드는 Wave 하나짜리 정의다(위상 0, blend 없음 — duration 0이면 끝없음).
void MakeWaveShake(CameraShakeDefinition& definition, double amplitude, double duration,
                   double blendOut = 0.0) noexcept {
    CameraShakePatternSettings settings;
    settings.kind = CameraShakePatternKind::WaveOscillator;
    settings.duration = duration;
    settings.blendInTime = 0.0;
    settings.blendOutTime = blendOut;
    settings.x = CameraShakeOscillator{amplitude, 1.0, WaveOscillatorOffset::Zero};
    settings.y.amplitude = 0.0;
    settings.z.amplitude = 0.0;
    definition.patterns.Clear();
    CHECK(definition.patterns.TryPushBack(settings));
}

// --- fixture ---

struct Fixture {
    Fixture() noexcept {
        game.defaultDirectorType = ObjectTypeIdOf<CameraGameDirector>();
        game.timeStep = {Step, 0.25, 8};
        game.defaultMap.name = "Arena";
        config.modules = &test::ProcessModules();
        config.fixedFrameDeltaSeconds = Step;
        config.registerTypes = &RegisterTestTypes;
        ResetHooks();
        ResetModifyLog();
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
        return engine->Initialize(config);
    }

    ~Fixture() {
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

    ObjectHandle Controller() noexcept {
        auto player = client->WithInstance(
            [](GameInstance& instance) noexcept { return instance.LocalPlayerAt(0); });
        auto controller = client->WithInstance([&](GameInstance& instance) noexcept {
            return instance.WithLocalPlayer(player.Value(), [](LocalPlayer& local) noexcept {
                return local.PlayerControllerHandle();
            });
        });
        return controller ? controller.Value() : ObjectHandle{};
    }

    ObjectHandle Pawn() noexcept {
        auto pawn = Current().With<rocks::Controller>(
            Controller(), [](rocks::Controller& value) noexcept { return value.PawnHandle(); });
        return pawn ? pawn.Value() : ObjectHandle{};
    }

    // Owner = PlayerController인 따로 선 director다(엔진 단계는 PlayerController의 것만 돈다 —
    // 시험이 UpdateCamera를 직접 부른다).
    template <class T = CameraDirector>
    ObjectHandle SpawnDirector() noexcept {
        SpawnParams params;
        params.owner = Controller();
        auto spawned = Current().SpawnActor<T>(params);
        return spawned ? spawned.Value() : ObjectHandle{};
    }

    ObjectHandle SpawnMarker(double x, ObjectHandle director = {}) noexcept {
        auto spawned = Current().SpawnActor<Marker>(
            SpawnParams::At(Transform(Quatd::Identity(), Vec3d(x, 0.0, 0.0), Vec3d::One())));
        if (!spawned) {
            return {};
        }

        (void)Current().With<Marker>(
            spawned.Value(), [director](Marker& marker) noexcept { marker.director = director; });
        return spawned.Value();
    }

    void MoveMarker(ObjectHandle marker, double x) noexcept {
        auto root = Current().With<Actor>(
            marker, [](Actor& actor) noexcept { return actor.RootComponent(); });
        CHECK(Current().With<SceneComponent>(root.Value(), [x](SceneComponent& scene) noexcept {
            return scene.SetRelativeLocation(Vec3d(x, 0.0, 0.0));
        }));
    }

    template <class F>
    auto Camera(ObjectHandle director, F&& function) noexcept {
        return Current().With<CameraDirector>(director, Forward<F>(function));
    }

    CameraView Update(ObjectHandle director, double deltaSeconds) noexcept {
        return Camera(director,
                      [deltaSeconds](CameraDirector& camera) noexcept {
                          camera.UpdateCamera(deltaSeconds);
                          return camera.View();
                      })
            .Value();
    }

    void Target(ObjectHandle director, ObjectHandle target,
                const ViewTargetBlend& blend = {}) noexcept {
        CHECK(Camera(director, [&](CameraDirector& camera) noexcept {
            camera.SetViewTarget(target, blend);
        }));
    }

    ObjectHandle ViewTargetOf(ObjectHandle director) noexcept {
        return Camera(director, [](CameraDirector& camera) noexcept { return camera.ViewTarget(); })
            .Value();
    }

    SystemAllocator allocator;
    GameInstanceConfig game;
    EngineConfig config;
    UniquePtr<GameInstanceClient> client;
    UniquePtr<Engine> engine;
};

ViewTargetBlend LinearBlend(double seconds, bool lockOutgoing = false) noexcept {
    ViewTargetBlend blend;
    blend.blendTime = seconds;
    blend.blendFunction = ViewTargetBlendFunction::Linear;
    blend.lockOutgoing = lockOutgoing;
    return blend;
}

} // namespace

// 37.2절: CameraView::Blend는 UE BlendViewInfo — 위치·fov 선형, 회전 짧은 쪽(감지 않음),
// constrain OR, projection 유지. 37.3절 비율 함수.
TEST(CameraDirector_BlendViewAndFunctions) {
    CameraView a;
    a.location = Vec3d(0.0, 0.0, 0.0);
    a.rotation = Rotator<double>(0.0, 170.0, 0.0);
    a.fov = 90.0;
    a.projection = CameraProjection::Perspective;
    CameraView b;
    b.location = Vec3d(100.0, -50.0, 20.0);
    b.rotation = Rotator<double>(10.0, -170.0, 0.0);
    b.fov = 60.0;
    b.projection = CameraProjection::Orthographic;
    b.constrainAspectRatio = true;
    b.offCenterProjectionOffset = Vec2d(0.2, -0.4);
    b.perspectiveNearClipPlane = 9.0;
    b.postProcessSettings.overrideDepthOfFieldFocalDistance = true;
    b.postProcessSettings.depthOfFieldFocalDistance = 300.0f;
    CHECK(a.perspectiveNearClipPlane == -1.0 && !a.postProcessSettings.overrideDepthOfFieldFstop);
    a.Blend(b, 0.5);
    CHECK(a.location == Vec3d(50.0, -25.0, 10.0));
    CHECK(a.rotation.yaw == 180.0);
    CHECK(a.rotation.pitch == 5.0);
    CHECK(a.fov == 75.0);
    CHECK(a.constrainAspectRatio);
    CHECK(a.projection == CameraProjection::Perspective);
    // 37.11.6절: off-center 오프셋·near clip은 선형, 후처리는 나가는 쪽(37.4.1절).
    CHECK(a.offCenterProjectionOffset == Vec2d(0.1, -0.2));
    CHECK(a.perspectiveNearClipPlane == 4.0);
    CHECK(!a.postProcessSettings.overrideDepthOfFieldFocalDistance);

    ViewTargetBlend blend;
    blend.blendFunction = ViewTargetBlendFunction::Linear;
    CHECK(blend.Alpha(0.25) == 0.25);
    blend.blendFunction = ViewTargetBlendFunction::Cubic;
    CHECK(Near(blend.Alpha(0.25), 0.15625));
    CHECK(Near(blend.Alpha(0.5), 0.5));
    blend.blendFunction = ViewTargetBlendFunction::EaseIn;
    CHECK(Near(blend.Alpha(0.25), 0.0625));
    blend.blendFunction = ViewTargetBlendFunction::EaseOut;
    CHECK(Near(blend.Alpha(0.25), 0.5));
    CHECK(Near(blend.Alpha(0.5), 0.70710678118654757));
    blend.blendFunction = ViewTargetBlendFunction::EaseInOut;
    CHECK(Near(blend.Alpha(0.25), 0.125));
    CHECK(Near(blend.Alpha(0.5), 0.5));
    blend.blendFunction = ViewTargetBlendFunction::PreBlended;
    CHECK(blend.Alpha(0.25) == 1.0);
}

// 37.3절: 두 대상 사이 1초 Linear 전환 — 가운데·도착·blendCompleted 한 번, 전환 중 ViewTarget은
// 도착 대상, 도착 대상 재지정 무시, 기본값(종횡비 1.33333). blendTime 0은 바로.
TEST(CameraDirector_ViewTargetBlend) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle director = fixture.SpawnDirector();
    const ObjectHandle a = fixture.SpawnMarker(0.0);
    const ObjectHandle b = fixture.SpawnMarker(100.0);
    REQUIRE(!director.IsNull() && !a.IsNull() && !b.IsNull());
    int completed = 0;
    REQUIRE(fixture
                .Camera(director,
                        [&](CameraDirector& camera) noexcept {
                            return camera.blendCompleted
                                .TryAddLambda([&completed]() noexcept { ++completed; })
                                .IsOk();
                        })
                .Value());

    fixture.Target(director, a);
    CameraView view = fixture.Update(director, Step);
    CHECK(view.location.x == 0.0);
    CHECK(view.aspectRatio == CameraDirector::DefaultAspectRatio);
    CHECK(view.fov == CameraView::DefaultFov);

    fixture.Target(director, b, LinearBlend(1.0));
    CHECK(fixture.ViewTargetOf(director) == b);
    view = fixture.Update(director, 0.5);
    CHECK(Near(view.location.x, 50.0));
    // 같은 도착 대상 재지정은 무시된다(남은 시간 그대로).
    fixture.Target(director, b, LinearBlend(10.0));
    view = fixture.Update(director, 0.25);
    CHECK(Near(view.location.x, 75.0));
    CHECK(completed == 0);
    view = fixture.Update(director, 0.25);
    CHECK(view.location.x == 100.0);
    CHECK(completed == 1);
    CHECK(
        !fixture
             .Camera(director, [](CameraDirector& camera) noexcept { return camera.IsBlending(); })
             .Value());
    view = fixture.Update(director, 0.25);
    CHECK(completed == 1);

    // 바로 전환.
    fixture.Target(director, a);
    view = fixture.Update(director, Step);
    CHECK(view.location.x == 0.0);
}

// 37.3절: 지금 대상으로 되돌리면 전환 취소, lockOutgoing이면 나가는 대상을 움직여도 결과가 그대로,
// 파괴된 대상은 조종 Pawn으로(Pawn 없으면 PlayerController), OnUpdateView는 전환 시작에 두 번
// 적용되지 않는다.
TEST(CameraDirector_ViewTargetEdgeCases) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    World& world = fixture.Current();
    const ObjectHandle director = fixture.SpawnDirector<BoostDirector>();
    const ObjectHandle a = fixture.SpawnMarker(0.0);
    const ObjectHandle b = fixture.SpawnMarker(100.0);
    REQUIRE(!director.IsNull());

    fixture.Target(director, a);
    CameraView view = fixture.Update(director, Step);
    CHECK(view.fov == CameraView::DefaultFov + BoostDirector::FovBoost);
    // 거리 배율은 지금 화각 ÷ 기본 화각이다(Docs/Design/Renderer 53.4절 FU4).
    CHECK(
        Near(fixture
                 .Camera(director,
                         [](CameraDirector& camera) noexcept { return camera.LodDistanceFactor(); })
                 .Value(),
             view.fov / CameraView::DefaultFov));
    // 전환 시작: 나가는 view는 hook 전 값이다(fov가 20 더해지지 않는다).
    fixture.Target(director, b, LinearBlend(1.0));
    view = fixture.Update(director, 1.0e-6);
    CHECK(Near(view.fov, CameraView::DefaultFov + BoostDirector::FovBoost));
    // 취소.
    fixture.Target(director, a);
    CHECK(fixture.ViewTargetOf(director) == a);
    view = fixture.Update(director, 0.5);
    CHECK(view.location.x == 0.0);

    // lockOutgoing: a를 옮겨도 나가는 view는 전환 시작 때 값이다.
    fixture.Target(director, b, LinearBlend(1.0, true));
    fixture.MoveMarker(a, -1000.0);
    view = fixture.Update(director, 0.5);
    CHECK(Near(view.location.x, 50.0));
    // lockOutgoing이 아니면 다음 갱신에서 나가는 대상의 view를 다시 계산한다.
    fixture.Target(director, a);
    fixture.Update(director, Step);
    fixture.Target(director, b, LinearBlend(1.0));
    view = fixture.Update(director, 0.5);
    CHECK(Near(view.location.x, -450.0));

    // 전환 중 도착 대상 파괴 → 조종 Pawn.
    REQUIRE(world.DestroyActor(b));
    fixture.Update(director, Step);
    CHECK(fixture.ViewTargetOf(director) == fixture.Pawn());
    // Pawn도 없으면 PlayerController.
    fixture.Target(director, a);
    fixture.Update(director, Step);
    REQUIRE(world.DestroyActor(fixture.Pawn()));
    REQUIRE(world.DestroyActor(a));
    fixture.Update(director, Step);
    CHECK(fixture.ViewTargetOf(director) == fixture.Controller());
    // null은 소유 PlayerController다.
    fixture.Target(director, ObjectHandle{});
    CHECK(fixture.ViewTargetOf(director) == fixture.Controller());
}

// 37.3절 view target hook: 늘 짝, 상태를 다 정한 뒤, 전환 끝에 나가던 대상 End, hook 안 재호출이
// 이긴다, Director Destroyed EndPlay에 End.
TEST(CameraDirector_ViewTargetHooksPair) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    World& world = fixture.Current();
    const ObjectHandle director = fixture.SpawnDirector();
    const ObjectHandle a = fixture.SpawnMarker(0.0, director);
    const ObjectHandle b = fixture.SpawnMarker(100.0, director);
    const ObjectHandle c = fixture.SpawnMarker(200.0, director);
    REQUIRE(!director.IsNull());

    // 시작 때 PlayerController의 director가 Pawn에 낸 Become은 뺀다.
    ResetHooks();
    fixture.Target(director, a);
    CHECK(HooksAre({Become(a)}));
    ResetHooks();
    fixture.Target(director, b);
    CHECK(HooksAre({End(a), Become(b)}));

    // 전환 시작: 나가는 대상은 아직 집합 안 — Become(도착)만. 끝나면 나가던 대상 End.
    ResetHooks();
    fixture.Target(director, a, LinearBlend(0.5));
    CHECK(HooksAre({Become(a)}));
    fixture.Update(director, 0.25);
    fixture.Update(director, 0.25);
    CHECK(HooksAre({Become(a), End(b)}));

    // 취소: 도착 대상 End.
    ResetHooks();
    fixture.Target(director, b, LinearBlend(1.0));
    fixture.Target(director, a);
    CHECK(HooksAre({Become(b), End(b)}));

    // 전환 중 재지정: 옛 도착 End·새 Become(나가는 대상 hook 없음). 전환 중 즉시 전환: 둘 다 End.
    ResetHooks();
    fixture.Target(director, b, LinearBlend(1.0));
    fixture.Target(director, c, LinearBlend(1.0));
    CHECK(HooksAre({Become(b), End(b), Become(c)}));
    ResetHooks();
    fixture.Target(director, b);
    CHECK(HooksAre({End(a), End(c), Become(b)}));

    // 파괴된 대상은 hook 없이 빠지고 대체 대상(조종 Pawn)이 Become을 받는다.
    ResetHooks();
    REQUIRE(world.DestroyActor(b));
    fixture.Update(director, Step);
    CHECK(HooksAre({Become(fixture.Pawn())}));
    CHECK(fixture.ViewTargetOf(director) == fixture.Pawn());

    // hook 안 재호출: a의 Become이 대상을 c로 바꾼다 → (Pawn End) a Become·End, c Become(마지막
    // 호출이 이긴다).
    REQUIRE(world.With<Marker>(a, [c](Marker& marker) noexcept { marker.retarget = c; }));
    ResetHooks();
    fixture.Target(director, a);
    CHECK(HooksAre({End(fixture.Pawn()), Become(a), End(a), Become(c)}));
    CHECK(fixture.ViewTargetOf(director) == c);

    // PlayerController가 아닌 이유로 파괴(Destroyed)되면 남은 대상에 End.
    ResetHooks();
    REQUIRE(world.DestroyActor(director));
    REQUIRE(fixture.engine->RunFrame());
    CHECK(HooksAre({End(c)}));
}

// 37.4절: priority 순서(같은 priority는 나중 것이 앞), exclusive 거부와 비대칭, null 거부, 참
// 반환이 뒤를 막는다, 꺼진 modifier 건너뜀, OnAdded, 제거.
TEST(CameraDirector_ModifierOrder) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle director = fixture.SpawnDirector();
    const ObjectHandle a = fixture.SpawnMarker(0.0);
    fixture.Target(director, a);
    TestModifier* first = nullptr;
    TestModifier* late = nullptr;
    TestModifier* stopper = nullptr;
    REQUIRE(fixture.Camera(director, [&](CameraDirector& camera) noexcept {
        first = camera.AddNewCameraModifier<TestModifier>('a', uint8{10}).Value();
        CHECK(camera.AddNewCameraModifier<TestModifier>('b', uint8{20}).IsOk());
        late = camera.AddNewCameraModifier<TestModifier>('c', uint8{10}).Value();
        // exclusive 신참은 같은 priority가 있으면 거부, 이미 있는 exclusive는 신참을 막지 않는다.
        auto refused = camera.AddNewCameraModifier<TestModifier>('x', uint8{20}, true);
        CHECK(!refused && refused.Error() == ErrorCode::AlreadyExists);
        CHECK(camera.AddNewCameraModifier<TestModifier>('e', uint8{30}, true).IsOk());
        CHECK(camera.AddNewCameraModifier<TestModifier>('f', uint8{30}).IsOk());
        auto empty = camera.AddCameraModifier(UniquePtr<CameraModifier>());
        CHECK(!empty && empty.Error() == ErrorCode::InvalidArgument);
        CHECK(first->added == 1 && first->Director() == camera.Handle() &&
              first->GetWorld() == &camera.GetWorld());
        CHECK(first->ViewTarget() == camera.ViewTarget());
    }));
    CameraView view = fixture.Update(director, Step);
    CHECK(ModifyLogIs("cabfe"));
    CHECK(view.fov == CameraView::DefaultFov + 5.0);

    // 참 반환이 뒤를 막는다.
    ResetModifyLog();
    REQUIRE(fixture.Camera(director, [&](CameraDirector& camera) noexcept {
        stopper = camera.AddNewCameraModifier<TestModifier>('s', uint8{15}, false, true).Value();
    }));
    fixture.Update(director, Step);
    CHECK(ModifyLogIs("cas"));

    // 꺼진 modifier는 건너뛰고, 제거하면 빠진다.
    ResetModifyLog();
    late->DisableModifier(true);
    REQUIRE(fixture.Camera(director, [&](CameraDirector& camera) noexcept {
        CHECK(camera.RemoveCameraModifier(stopper));
        CHECK(!camera.RemoveCameraModifier(stopper));
        CHECK(camera.CameraModifierCount() == 6);
    }));
    fixture.Update(director, Step);
    CHECK(ModifyLogIs("abfe"));
}

// 37.4절: alpha in/out(새 modifier는 0에서), 꺼짐 대기가 alpha 0에서 꺼진다, immediate 뒤 켜면
// alpha 그대로, 전환 중에는 한 프레임에 두 번 간다.
TEST(CameraDirector_ModifierAlpha) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle director = fixture.SpawnDirector();
    const ObjectHandle a = fixture.SpawnMarker(0.0);
    const ObjectHandle b = fixture.SpawnMarker(100.0);
    fixture.Target(director, a);
    TestModifier* modifier = nullptr;
    REQUIRE(fixture.Camera(director, [&](CameraDirector& camera) noexcept {
        modifier = camera.AddNewCameraModifier<TestModifier>('a').Value();
    }));
    modifier->SetAlphaInTime(1.0);
    modifier->SetAlphaOutTime(0.5);
    CHECK(modifier->Alpha() == 0.0);
    fixture.Update(director, 0.5);
    CHECK(Near(modifier->Alpha(), 0.5));
    fixture.Update(director, 1.0);
    CHECK(modifier->Alpha() == 1.0);

    modifier->DisableModifier();
    CHECK(modifier->IsPendingDisable() && !modifier->IsDisabled());
    fixture.Update(director, 0.25);
    CHECK(Near(modifier->Alpha(), 0.5) && !modifier->IsDisabled());
    fixture.Update(director, 0.25);
    CHECK(modifier->Alpha() == 0.0 && modifier->IsDisabled() && !modifier->IsPendingDisable());

    modifier->EnableModifier();
    fixture.Update(director, 0.5);
    modifier->DisableModifier(true);
    CHECK(modifier->IsDisabled());
    fixture.Update(director, 0.5);
    CHECK(Near(modifier->Alpha(), 0.5));
    modifier->ToggleModifier();
    CHECK(!modifier->IsDisabled());
    CHECK(Near(modifier->Alpha(), 0.5));

    // 전환 중에는 두 대상 모두에 적용된다(alpha가 한 프레임에 두 번 간다).
    fixture.Target(director, b, LinearBlend(1.0));
    fixture.Update(director, 0.1);
    CHECK(Near(modifier->Alpha(), 0.7));
}

// 37.4절: 순회 중 제거는 사본 뒤쪽이면 이번 순회에서 불리고 파괴는 순회 뒤, 순회 중 추가는 다음
// 순회부터. 시점 처리도 같은 사본 규칙이다.
TEST(CameraDirector_ModifierIterationChanges) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle director = fixture.SpawnDirector();
    const ObjectHandle a = fixture.SpawnMarker(0.0);
    fixture.Target(director, a);
    TestModifier* first = nullptr;
    TestModifier* second = nullptr;
    REQUIRE(fixture.Camera(director, [&](CameraDirector& camera) noexcept {
        first = camera.AddNewCameraModifier<TestModifier>('a', uint8{1}).Value();
        second = camera.AddNewCameraModifier<TestModifier>('b', uint8{2}).Value();
    }));
    first->removeOnModify = second;
    first->addOnModify = true;
    fixture.Update(director, Step);
    CHECK(ModifyLogIs("ab"));
    // b는 순회가 끝난 뒤 파괴됐다.
    CHECK(destroyedModifiers == 1);
    ResetModifyLog();
    fixture.Update(director, Step);
    CHECK(ModifyLogIs("na"));

    // 시점 처리: 사본을 돈다 — n이 뒤쪽 a를 빼도 a가 불리고(참 반환으로 멈춤) 파괴는 뒤다.
    ResetModifyLog();
    first->stopRotation = true;
    REQUIRE(fixture.Camera(director, [&](CameraDirector& camera) noexcept {
        static_cast<TestModifier&>(camera.CameraModifierAt(0)).removeOnRotate = first;
        Rotator<double> rotation(0.0, 10.0, 0.0);
        Rotator<double> delta(0.0, 5.0, 0.0);
        camera.ProcessViewRotation(Step, rotation, delta);
        CHECK(Near(rotation.yaw, 17.0));
        CHECK(delta == Rotator<double>());
        CHECK(camera.CameraModifierCount() == 2);
    }));
    CHECK(ModifyLogIs("na"));
    CHECK(destroyedModifiers == 1);
}

// 37.3·37.4절 회귀: 전환 중 도착 대상 계산에서 modifier가 바로 전환해도 상태가 깨지지 않고 hook은
// 갱신 끝에 맞춘다, +inf blendTime은 바로 전환, blendExp 0은 기본 지수, modifier 안 재진입은
// 무시된다(37.7절 11항).
TEST(CameraDirector_ModifierRetargetAndInvalidBlend) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle director = fixture.SpawnDirector();
    const ObjectHandle a = fixture.SpawnMarker(0.0, director);
    const ObjectHandle b = fixture.SpawnMarker(100.0, director);
    const ObjectHandle x = fixture.SpawnMarker(500.0, director);
    fixture.Target(director, a);
    fixture.Update(director, Step);
    int completed = 0;
    TestModifier* modifier = nullptr;
    REQUIRE(fixture.Camera(director, [&](CameraDirector& camera) noexcept {
        CHECK(camera.blendCompleted.TryAddLambda([&completed]() noexcept { ++completed; }).IsOk());
        modifier = camera.AddNewCameraModifier<TestModifier>('m').Value();
    }));
    modifier->switchTarget = x;
    modifier->calls = 0;
    modifier->switchOnCall = 2;
    ResetHooks();
    fixture.Target(director, b, LinearBlend(1.0));
    CameraView view = fixture.Update(director, 0.5);
    CHECK(view.location.x == 0.0);
    CHECK(completed == 0);
    CHECK(HooksAre({Become(b), End(a), End(b), Become(x)}));
    CHECK(fixture.ViewTargetOf(director) == x);
    view = fixture.Update(director, Step);
    CHECK(view.location.x == 500.0);
    CHECK(completed == 0);
    modifier->switchOnCall = 0;

    // +inf 시간은 바로 전환(비율 NaN 없음).
    ViewTargetBlend infinite = LinearBlend(platform::PlatformMath::Infinity<double>());
    fixture.Target(director, a, infinite);
    CHECK(
        !fixture
             .Camera(director, [](CameraDirector& camera) noexcept { return camera.IsBlending(); })
             .Value());
    view = fixture.Update(director, Step);
    CHECK(view.location.x == 0.0);

    // blendExp 0은 기본 지수 2로(EaseIn 0.5초 → 0.25).
    ViewTargetBlend easeIn = LinearBlend(1.0);
    easeIn.blendFunction = ViewTargetBlendFunction::EaseIn;
    easeIn.blendExp = 0.0;
    fixture.Target(director, b, easeIn);
    view = fixture.Update(director, 0.5);
    CHECK(Near(view.location.x, 25.0));

    // 재진입은 무시된다(한 순회에 OnModifyCamera는 대상마다 한 번).
    fixture.Update(director, 1.0);
    modifier->calls = 0;
    modifier->reenter = true;
    fixture.Update(director, Step);
    CHECK(modifier->calls == 1);
}

// 37.3절: UpdateCamera 시작 확인이 파괴된 대상을 Pawn으로 바꾸고, 그 Become 안의 재호출이 이긴다.
TEST(CameraDirector_UpdateStartReentry) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    World& world = fixture.Current();
    const ObjectHandle director = fixture.SpawnDirector();
    const ObjectHandle a = fixture.SpawnMarker(0.0, director);
    const ObjectHandle c = fixture.SpawnMarker(200.0, director);
    const ObjectHandle pawn = fixture.Pawn();
    fixture.Target(director, a);
    fixture.Update(director, Step);
    REQUIRE(world.With<CameraPawn>(pawn, [&](CameraPawn& value) noexcept {
        value.director = director;
        value.retarget = c;
    }));
    REQUIRE(world.DestroyActor(a));
    ResetHooks();
    CameraView view = fixture.Update(director, Step);
    CHECK(HooksAre({Become(pawn), End(pawn), Become(c)}));
    CHECK(fixture.ViewTargetOf(director) == c);
    CHECK(view.location.x == 200.0);
}

// 37.5절: 시점 제한(pitch 100 → 89.9, −100 → 270.1, yaw 감김), PlayerController 시점 입력 → control
// rotation, 무시 수(쌓인 입력도 버림), pause 중 갱신 없고 입력도 버려진다,
// autoManageActiveCameraTarget 거짓이면 UnPossess가 view target을 바꾸지 않는다.
TEST(CameraDirector_ViewRotation) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    World& world = fixture.Current();
    const ObjectHandle director = fixture.SpawnDirector();
    REQUIRE(fixture.Camera(director, [](CameraDirector& camera) noexcept {
        Rotator<double> rotation(0.0, 350.0, 0.0);
        Rotator<double> delta(100.0, 30.0, 0.0);
        camera.ProcessViewRotation(Step, rotation, delta);
        CHECK(rotation.pitch == 89.9);
        CHECK(Near(rotation.yaw, 20.0));
        rotation = Rotator<double>();
        delta = Rotator<double>(-100.0, 0.0, 200.0);
        camera.ProcessViewRotation(Step, rotation, delta);
        CHECK(Near(rotation.pitch, 270.1, 1.0e-12));
        CHECK(Near(rotation.roll, 270.1, 1.0e-12));
        CHECK(camera.SetViewPitchLimits(-10.0, 10.0).IsOk());
        CHECK(!camera.SetViewPitchLimits(platform::PlatformMath::Infinity<double>(), 10.0));
        rotation = Rotator<double>();
        delta = Rotator<double>(30.0, 0.0, 0.0);
        camera.ProcessViewRotation(Step, rotation, delta);
        CHECK(rotation.pitch == 10.0);
    }));

    const ObjectHandle controller = fixture.Controller();
    auto rotationOf = [&]() noexcept {
        return world
            .With<Controller>(controller,
                              [](Controller& value) noexcept { return value.ControlRotation(); })
            .Value();
    };
    auto withPc = [&](auto&& function) noexcept {
        CHECK(world.With<PlayerController>(controller, function));
    };
    withPc([](PlayerController& pc) noexcept { pc.AddYawInput(30.0); });
    REQUIRE(fixture.engine->RunFrame());
    CHECK(Near(rotationOf().yaw, 30.0));
    withPc([](PlayerController& pc) noexcept { CHECK(pc.RotationInput() == Rotator<double>()); });

    // 무시 수: 더하지 않고, 켜지기 전에 쌓인 입력도 버린다.
    withPc([](PlayerController& pc) noexcept {
        pc.AddYawInput(10.0);
        pc.SetIgnoreLookInput(true);
        pc.AddYawInput(10.0);
        CHECK(pc.RotationInput().yaw == 10.0);
    });
    REQUIRE(fixture.engine->RunFrame());
    CHECK(Near(rotationOf().yaw, 30.0));
    withPc([](PlayerController& pc) noexcept { pc.SetIgnoreLookInput(false); });

    // pause: 갱신 없고 입력도 버려진다.
    world.SetPaused(true);
    withPc([](PlayerController& pc) noexcept { pc.AddYawInput(10.0); });
    REQUIRE(fixture.engine->RunFrame());
    CHECK(Near(rotationOf().yaw, 30.0));
    world.SetPaused(false);
    REQUIRE(fixture.engine->RunFrame());
    CHECK(Near(rotationOf().yaw, 30.0));

    // autoManageActiveCameraTarget 거짓: UnPossess·Possess가 view target을 바꾸지 않는다.
    const ObjectHandle pawn = fixture.Pawn();
    auto pcDirector = world.With<PlayerController>(
        controller, [](PlayerController& pc) noexcept { return pc.CameraDirectorHandle(); });
    ResetHooks();
    withPc([](PlayerController& pc) noexcept { pc.SetAutoManageActiveCameraTarget(false); });
    withPc([](PlayerController& pc) noexcept { pc.UnPossess(); });
    CHECK(fixture.ViewTargetOf(pcDirector.Value()) == pawn);
    withPc([](PlayerController& pc) noexcept { pc.SetViewTargetWithBlend(pc.Handle()); });
    CHECK(fixture.ViewTargetOf(pcDirector.Value()) == controller);
    CHECK(HooksAre({End(pawn)}));
    // Pawn 없이도 control rotation은 갱신된다.
    withPc([](PlayerController& pc) noexcept { pc.AddYawInput(15.0); });
    REQUIRE(fixture.engine->RunFrame());
    CHECK(Near(rotationOf().yaw, 45.0));
    withPc([pawn](PlayerController& pc) noexcept { CHECK(pc.Possess(pawn)); });
    CHECK(fixture.ViewTargetOf(pcDirector.Value()) == controller);
    CHECK(HooksAre({End(pawn)}));

    // 참이면 UnPossess는 자신으로, Possess는 Pawn으로(즉시 전환 — hook이 난다).
    withPc([](PlayerController& pc) noexcept { pc.SetAutoManageActiveCameraTarget(true); });
    withPc([](PlayerController& pc) noexcept { pc.UnPossess(); });
    withPc([pawn](PlayerController& pc) noexcept { CHECK(pc.Possess(pawn)); });
    CHECK(fixture.ViewTargetOf(pcDirector.Value()) == pawn);
    withPc([](PlayerController& pc) noexcept { pc.UnPossess(); });
    CHECK(fixture.ViewTargetOf(pcDirector.Value()) == controller);
    CHECK(HooksAre({End(pawn), Become(pawn), End(pawn)}));
}

// 37.5절 fade: 진행·끝나면 꺼짐·hold·manual·stop·audio 이벤트.
TEST(CameraDirector_Fade) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle director = fixture.SpawnDirector();
    int audioEvents = 0;
    bool lastFadeOut = false;
    REQUIRE(fixture.Camera(director, [&](CameraDirector& camera) noexcept {
        CHECK(camera.audioFadeChanged
                  .TryAddLambda([&](bool fadeOut, double duration) noexcept {
                      ++audioEvents;
                      lastFadeOut = fadeOut;
                      CHECK(duration == 1.0);
                  })
                  .IsOk());
        const LinearColor black(0.0f, 0.0f, 0.0f);
        camera.StartCameraFade(0.0, 1.0, 1.0, black, true);
        CHECK(camera.FadeEnabled() && camera.FadeAudio());
        camera.UpdateCamera(0.5);
        CHECK(Near(camera.FadeAmount(), 0.5));
        camera.UpdateCamera(0.5);
        CHECK(camera.FadeAmount() == 1.0 && !camera.FadeEnabled());

        camera.StartCameraFade(1.0, 0.0, 1.0, black, true, true);
        camera.UpdateCamera(2.0);
        CHECK(camera.FadeAmount() == 0.0 && camera.FadeEnabled());
        camera.StopCameraFade();
        CHECK(!camera.FadeEnabled());

        camera.SetManualCameraFade(0.3, LinearColor(1.0f, 0.0f, 0.0f));
        camera.UpdateCamera(1.0);
        CHECK(camera.FadeAmount() == 0.3 && camera.FadeEnabled());
        CHECK(camera.FadeColor() == LinearColor(1.0f, 0.0f, 0.0f));

        camera.StartCameraFade(0.0, 0.8, 1.0, black);
        camera.UpdateCamera(0.25);
        camera.StopCameraFade();
        CHECK(camera.FadeAmount() == 0.8);
    }));
    CHECK(audioEvents == 2);
    CHECK(!lastFadeOut);
}

// 37.6절: camera cut 표지는 다음 view에만, 직전 프레임 view는 같은 프레임 두 번 갱신에도 앞 프레임
// 값을 지킨다.
TEST(CameraDirector_CameraCutAndLastFrame) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle director = fixture.SpawnDirector();
    const ObjectHandle a = fixture.SpawnMarker(10.0);
    fixture.Target(director, a);
    REQUIRE(fixture.Camera(
        director, [](CameraDirector& camera) noexcept { camera.SetCameraCutThisFrame(); }));
    CHECK(fixture.Update(director, Step).cameraCut);
    CHECK(!fixture.Update(director, Step).cameraCut);

    REQUIRE(fixture.engine->RunFrame());
    fixture.MoveMarker(a, 20.0);
    fixture.Update(director, Step);
    fixture.MoveMarker(a, 30.0);
    fixture.Update(director, Step);
    auto last = fixture.Camera(director, [](CameraDirector& camera) noexcept {
        return camera.LastFrameView().location.x;
    });
    CHECK(last.Value() == 10.0);
    REQUIRE(fixture.engine->RunFrame());
    fixture.Update(director, Step);
    last = fixture.Camera(director, [](CameraDirector& camera) noexcept {
        return camera.LastFrameView().location.x;
    });
    CHECK(last.Value() == 30.0);
}

// 화면용 시점은 화면에만 쓰인다. 켜고 끈 프레임과 그다음 프레임은 cameraCut이다. 멈춘 World도 같다.
TEST(CameraDirector_OutputOverride) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle director = fixture.SpawnDirector();
    fixture.Target(director, fixture.SpawnMarker(10.0));
    fixture.Update(director, Step);
    REQUIRE(fixture.engine->RunFrame());
    REQUIRE(fixture.engine->RunFrame());
    fixture.Update(director, Step);
    const auto output = [&]() noexcept {
        return fixture
            .Camera(director, [](CameraDirector& camera) noexcept { return camera.OutputView(); })
            .Value();
    };
    CHECK(output().location.x == 10.0 && !output().cameraCut);

    CameraView screen;
    screen.location = Vec3d(500.0, 0.0, 0.0);
    screen.fov = 45.0;
    const auto show = [&]() noexcept {
        CHECK(fixture.Camera(director, [&](CameraDirector& camera) noexcept {
            camera.SetOutputOverride(screen);
            CHECK(camera.HasOutputOverride());
            // 게임 카메라는 그대로다.
            CHECK(camera.View().location.x == 10.0 && !camera.View().cameraCut);
            CHECK(camera.LodDistanceFactor() == 0.5);
        }));
    };
    show();
    CHECK(output().location.x == 500.0 && output().cameraCut);
    REQUIRE(fixture.engine->RunFrame());
    show();
    CHECK(output().cameraCut);
    REQUIRE(fixture.engine->RunFrame());
    screen.location.x = 600.0;
    show();
    CHECK(output().location.x == 600.0 && !output().cameraCut);

    fixture.Current().Clock().SetPaused(true);
    REQUIRE(fixture.engine->RunFrame());
    CHECK(fixture.Camera(director, [](CameraDirector& camera) noexcept {
        camera.ClearOutputOverride();
        CHECK(!camera.HasOutputOverride() && camera.LodDistanceFactor() == 1.0);
    }));
    CHECK(output().location.x == 10.0 && output().cameraCut);
    REQUIRE(fixture.engine->RunFrame());
    REQUIRE(fixture.engine->RunFrame());
    CHECK(!output().cameraCut);
    // 켜져 있지 않으면 끄기는 아무 일도 없다.
    CHECK(fixture.Camera(director,
                         [](CameraDirector& camera) noexcept { camera.ClearOutputOverride(); }));
    CHECK(!output().cameraCut);

    // 게임 카메라의 끊김은 갱신한 프레임에만 보인다. 멈춘 World의 다음 프레임은 갱신이 없다.
    CHECK(fixture.Camera(director,
                         [](CameraDirector& camera) noexcept { camera.SetCameraCutThisFrame(); }));
    CHECK(fixture.Update(director, Step).cameraCut);
    CHECK(output().cameraCut);
    REQUIRE(fixture.engine->RunFrame());
    CHECK(!output().cameraCut);
}

// 화면용 시점이 있으면 게임 카메라의 층은 쓰지 않는다.
TEST(CameraDirector_OutputOverrideHidesGamePostProcess) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle director = fixture.SpawnDirector();
    fixture.Target(director, fixture.SpawnMarker(10.0));
    fixture.Update(director, Step);
    CHECK(fixture.Camera(director, [&](CameraDirector& camera) noexcept {
        PostProcessSettings settings;
        settings.overrideVignetteIntensity = true;
        settings.vignetteIntensity = 1.0f;
        CHECK(camera.AddPostProcessLayer(settings, 1.0f, PostProcessLayerOrder::Override));
        Array<PostProcessLayer> layers(fixture.allocator);
        REQUIRE(camera.CollectPostProcessLayers(layers));
        CHECK(layers.Size() == 2);

        CameraView screen;
        screen.postProcessBlendWeight = 0.5f;
        camera.SetOutputOverride(screen);
        layers.Clear();
        REQUIRE(camera.CollectPostProcessLayers(layers));
        REQUIRE(layers.Size() == 1);
        CHECK(layers[0].weight == 0.5f && !layers[0].settings->overrideVignetteIntensity);

        camera.ClearOutputOverride();
        layers.Clear();
        REQUIRE(camera.CollectPostProcessLayers(layers));
        CHECK(layers.Size() == 2);
    }));
}

// 37.8.4절: Director는 shake modifier를 스스로 가진다(priority 127 — 뒤에 더한 사용자 modifier
// 127이 앞). 정의 shake는 결과를 view에 더하고 끝나면 지워진다. single instance는 같은 handle로
// 재시작하고 길이 덮어쓰기를 버린다. 정의별 정지는 같은 값의 다른 정의를 멈추지 않는다.
TEST(CameraDirector_ShakeStartAndFinish) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle director = fixture.SpawnDirector();
    const ObjectHandle origin = fixture.SpawnMarker(0.0);
    fixture.Target(director, origin);
    (void)fixture.Update(director, Step);
    CameraShakeDefinition shake(fixture.allocator);
    MakeWaveShake(shake, 10.0, 0.5);
    CHECK(fixture.Camera(director, [&](CameraDirector& camera) noexcept {
        REQUIRE(camera.ShakeModifier() != nullptr);
        CHECK(camera.CameraModifierCount() == 1);
        CHECK(camera.ShakeModifier()->Priority() == CameraModifier::DefaultPriority);
        CHECK(camera.AddNewCameraModifier<TestModifier>('u').IsOk());
        CHECK(&camera.CameraModifierAt(1) == camera.ShakeModifier());
        auto started = camera.StartCameraShake(shake);
        REQUIRE(started);
        CHECK(camera.IsCameraShakeActive(started.Value()));
        camera.UpdateCamera(0.125);
        // 위상 π/4: 10·sin(π/4).
        CHECK(Near(camera.View().location.x,
                   10.0 * platform::PlatformMath::Sin(0.25 * 3.141592653589793), 1.0e-6));
        camera.UpdateCamera(0.5);
        CHECK(!camera.IsCameraShakeActive(started.Value()));
        CHECK(camera.ShakeModifier()->ActiveCount() == 0);
    }));

    CameraShakeDefinition single(fixture.allocator);
    MakeWaveShake(single, 1.0, 0.0);
    single.singleInstance = true;
    CameraShakeDefinition copy(fixture.allocator);
    MakeWaveShake(copy, 1.0, 0.0);
    copy.singleInstance = true;
    CHECK(fixture.Camera(director, [&](CameraDirector& camera) noexcept {
        auto first = camera.StartCameraShake(single);
        CameraShakeStartParams shorter;
        shorter.overrideDuration = true;
        shorter.duration = 0.1;
        auto again = camera.StartCameraShake(single, shorter);
        REQUIRE(first && again);
        CHECK(first.Value() == again.Value());
        CHECK(camera.ShakeModifier()->ActiveCount() == 1);
        camera.UpdateCamera(0.5);
        CHECK(camera.IsCameraShakeActive(first.Value()));
        camera.StopAllInstancesOfCameraShake(copy);
        CHECK(camera.IsCameraShakeActive(first.Value()));
        camera.StopAllInstancesOfCameraShake(single);
        CHECK(!camera.IsCameraShakeActive(first.Value()));
    }));
}

// 37.8.5절: 정지(blend out 중은 재생 중)·낡은 handle·배율 바꾸기·잘못된 값·modifier 제거·끄기.
TEST(CameraDirector_ShakeStopScaleAndErrors) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle director = fixture.SpawnDirector();
    fixture.Target(director, fixture.SpawnMarker(0.0));
    (void)fixture.Update(director, Step);
    CameraShakeDefinition fading(fixture.allocator);
    MakeWaveShake(fading, 1.0, 0.0, 0.2);
    CHECK(fixture.Camera(director, [&](CameraDirector& camera) noexcept {
        auto handle = camera.StartCameraShake(fading);
        REQUIRE(handle);
        camera.StopCameraShake(handle.Value(), false);
        CHECK(camera.IsCameraShakeActive(handle.Value()));
        camera.UpdateCamera(0.3);
        CHECK(!camera.IsCameraShakeActive(handle.Value()));
        // 낡은 handle은 무시하고 배율 바꾸기는 StaleHandle이다.
        camera.StopCameraShake(handle.Value());
        auto stale = camera.SetCameraShakeScale(handle.Value(), 2.0);
        CHECK(!stale && stale.Error() == ErrorCode::StaleHandle);

        ScriptShake script;
        script.offset = Vec3d(10.0, 0.0, 0.0);
        auto scripted = StartScript(camera, script, fixture.allocator);
        REQUIRE(scripted);
        camera.UpdateCamera(Step);
        CHECK(Near(camera.View().location.x, 10.0, 1.0e-6));
        CHECK(camera.SetCameraShakeScale(scripted.Value(), 2.0));
        const float nan = platform::PlatformMath::QuietNaN<float>();
        CHECK(!camera.SetCameraShakeScale(scripted.Value(), nan));
        camera.UpdateCamera(Step);
        CHECK(Near(camera.View().location.x, 20.0, 1.0e-6));

        // modifier를 끄면(alpha 그대로·적용 안 함) shake가 멈춘다.
        const int updates = script.updates;
        camera.ShakeModifier()->DisableModifier(true);
        camera.UpdateCamera(Step);
        CHECK(script.updates == updates);
        camera.ShakeModifier()->EnableModifier();
        camera.UpdateCamera(Step);
        CHECK(script.updates == updates + 1);
        camera.StopAllCameraShakes();
        CHECK(!camera.IsCameraShakeActive(scripted.Value()));

        // 잘못된 값.
        CameraShakeDefinition empty(fixture.allocator);
        auto rejected = camera.StartCameraShake(empty);
        CHECK(!rejected && rejected.Error() == ErrorCode::InvalidArgument);
        CHECK(!camera.StartCameraShakePattern(UniquePtr<CameraShakePattern>()));
        CameraShakeStartParams bad;
        bad.scale = nan;
        CHECK(!camera.StartCameraShake(fading, bad));

        // shake modifier를 지우면 WrongContext다.
        CHECK(camera.RemoveCameraModifier(camera.ShakeModifier()));
        CHECK(camera.ShakeModifier() == nullptr);
        auto orphan = camera.StartCameraShake(fading);
        CHECK(!orphan && orphan.Error() == ErrorCode::WrongContext);
    }));
}

// 37.8.4절: 갱신 중 사용자 패턴이 다른 shake를 즉시 정지하고 새 shake를 시작해도 안전하다 — 새
// shake는 다음 프레임부터, 정지한 것은 바로 재생 중이 아니다. view target 전환 중에는 shake
// 시간이 두 번 간다(lockOutgoing이면 한 번).
TEST(CameraDirector_ShakeReentryAndBlend) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle director = fixture.SpawnDirector();
    const ObjectHandle a = fixture.SpawnMarker(0.0);
    const ObjectHandle b = fixture.SpawnMarker(100.0);
    fixture.Target(director, a);
    (void)fixture.Update(director, Step);
    CHECK(fixture.Camera(director, [&](CameraDirector& camera) noexcept {
        ScriptShake victim;
        ScriptShake spawned;
        ScriptShake driver;
        auto victimHandle = StartScript(camera, victim, fixture.allocator);
        REQUIRE(victimHandle);
        driver.director = &camera;
        driver.allocator = &fixture.allocator;
        driver.stopOnUpdate = victimHandle.Value();
        driver.startOnUpdate = &spawned;
        REQUIRE(StartScript(camera, driver, fixture.allocator));
        // driver가 victim보다 뒤라 victim은 이번 프레임에 한 번 갱신된 뒤 정지된다.
        camera.UpdateCamera(Step);
        CHECK(!camera.IsCameraShakeActive(victimHandle.Value()));
        CHECK(camera.IsCameraShakeActive(driver.started));
        CHECK(spawned.updates == 0);
        camera.UpdateCamera(Step);
        CHECK(spawned.updates == 1);
        CHECK(victim.updates == 1);
        camera.StopAllCameraShakes();
    }));

    CameraShakeDefinition half(fixture.allocator);
    MakeWaveShake(half, 0.0, 0.5);
    for (const bool lockOutgoing : {false, true}) {
        CameraShakeHandle handle;
        CHECK(fixture.Camera(director, [&](CameraDirector& camera) noexcept {
            auto started = camera.StartCameraShake(half);
            REQUIRE(started);
            handle = started.Value();
        }));
        fixture.Target(director, b, LinearBlend(1.0, lockOutgoing));
        (void)fixture.Update(director, 0.3);
        CHECK(fixture
                  .Camera(director,
                          [&](CameraDirector& camera) noexcept {
                              return camera.IsCameraShakeActive(handle);
                          })
                  .Value() == lockOutgoing);
        fixture.Target(director, a);
        (void)fixture.Update(director, 1.0);
    }
}

// 37.7절 20: 사용자 패턴 Start·Stop·Teardown·Update 안에서 Director를 다시 불러도 안전하다 — 즉시
// 정지는 가장 바깥 호출이 끝날 때 정리되고, shake modifier 제거는 실행 중인 호출 뒤에 파괴된다.
// 정리 전 single instance 재시작은 같은 인스턴스를 되살린다. 활성 shake를 가진 Director 파괴는
// 패턴을 파괴한다.
TEST(CameraDirector_ShakeReentrantHooks) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle director = fixture.SpawnDirector();
    fixture.Target(director, fixture.SpawnMarker(0.0));
    (void)fixture.Update(director, Step);
    CameraShakeDefinition single(fixture.allocator);
    MakeWaveShake(single, 1.0, 0.0);
    single.singleInstance = true;
    CHECK(fixture.Camera(director, [&](CameraDirector& camera) noexcept {
        // Start 안 전체 즉시 정지: 자기 자신도 멈추고 시작 호출이 끝날 때 정리된다.
        ScriptShake self;
        self.director = &camera;
        self.stopAllInStart = true;
        auto selfHandle = StartScript(camera, self, fixture.allocator);
        REQUIRE(selfHandle);
        CHECK(!camera.IsCameraShakeActive(selfHandle.Value()));
        CHECK(self.teardowns == 1);
        CHECK(camera.ShakeModifier()->ActiveCount() == 0);

        // Teardown 안 전체 즉시 정지: 다른 shake도 같은 정리 반복에서 거둔다.
        ScriptShake first;
        ScriptShake second;
        first.director = &camera;
        first.stopAllInTeardown = true;
        auto firstHandle = StartScript(camera, first, fixture.allocator);
        auto secondHandle = StartScript(camera, second, fixture.allocator);
        REQUIRE(firstHandle && secondHandle);
        camera.StopCameraShake(firstHandle.Value(), true);
        CHECK(first.teardowns == 1 && second.teardowns == 1 && second.stops == 1);
        CHECK(camera.ShakeModifier()->ActiveCount() == 0);

        // 갱신 중 즉시 정지한 single instance를 정리 전에 재시작하면 같은 handle로 산다.
        auto singleHandle = camera.StartCameraShake(single);
        REQUIRE(singleHandle);
        ScriptShake restarter;
        restarter.director = &camera;
        restarter.restartOnUpdate = &single;
        REQUIRE(StartScript(camera, restarter, fixture.allocator));
        camera.UpdateCamera(Step);
        CHECK(restarter.started == singleHandle.Value());
        CHECK(camera.IsCameraShakeActive(singleHandle.Value()));
        camera.StopAllCameraShakes();
        CHECK(camera.ShakeModifier()->ActiveCount() == 0);

        // Stop 안 shake modifier 제거: 호출이 끝난 뒤 파괴되고 패턴도 파괴된다.
        int destroyed = 0;
        ScriptShake remover;
        remover.director = &camera;
        remover.removeModifierInStop = true;
        remover.destroyed = &destroyed;
        auto removerHandle = StartScript(camera, remover, fixture.allocator);
        REQUIRE(removerHandle);
        camera.StopCameraShake(removerHandle.Value(), true);
        CHECK(camera.ShakeModifier() == nullptr);
        CHECK(camera.CameraModifierCount() == 0);
        CHECK(remover.teardowns == 1);
        CHECK(destroyed == 1);
    }));

    // shake modifier를 직접 부른 호출 중 제거(Director API를 거치지 않음)와, 사용자 Start 안 제거
    // 뒤 UpdateCamera: 실행 중인 modifier는 다음 정리까지 산다.
    const ObjectHandle direct = fixture.SpawnDirector();
    fixture.Target(direct, fixture.SpawnMarker(0.0));
    (void)fixture.Update(direct, Step);
    int directDestroyed = 0;
    CHECK(fixture.Camera(direct, [&](CameraDirector& camera) noexcept {
        ScriptShake remover;
        remover.director = &camera;
        remover.removeModifierInStop = true;
        remover.destroyed = &directDestroyed;
        auto handle = StartScript(camera, remover, fixture.allocator);
        REQUIRE(handle);
        camera.ShakeModifier()->Stop(handle.Value(), true);
        CHECK(camera.ShakeModifier() == nullptr);
        CHECK(remover.teardowns == 1 && directDestroyed == 1);
        CHECK(camera.CameraModifierCount() == 0);
        // 직접 호출에는 Director 정리가 따르지 않는다 — 다음 갱신 정리 때 파괴된다.
        camera.UpdateCamera(Step);
    }));

    const ObjectHandle updater = fixture.SpawnDirector();
    fixture.Target(updater, fixture.SpawnMarker(0.0));
    (void)fixture.Update(updater, Step);
    int updaterDestroyed = 0;
    CHECK(fixture.Camera(updater, [&](CameraDirector& camera) noexcept {
        ScriptShake starter;
        starter.director = &camera;
        starter.removeAndUpdateInStart = true;
        starter.destroyed = &updaterDestroyed;
        auto handle = StartScript(camera, starter, fixture.allocator);
        REQUIRE(handle);
        CHECK(camera.ShakeModifier() == nullptr);
        CHECK(camera.CameraModifierCount() == 0);
        CHECK(updaterDestroyed == 1);
    }));

    // 갱신 중 shake modifier 제거: 순회 뒤 파괴되고 다음 프레임부터 shake가 없다.
    const ObjectHandle other = fixture.SpawnDirector();
    fixture.Target(other, fixture.SpawnMarker(0.0));
    (void)fixture.Update(other, Step);
    int destroyed = 0;
    CHECK(fixture.Camera(other, [&](CameraDirector& camera) noexcept {
        ScriptShake remover;
        remover.director = &camera;
        remover.removeModifierInUpdate = true;
        remover.destroyed = &destroyed;
        REQUIRE(StartScript(camera, remover, fixture.allocator));
        camera.UpdateCamera(Step);
        CHECK(camera.ShakeModifier() == nullptr);
        CHECK(camera.CameraModifierCount() == 0);
        CHECK(destroyed == 1);
    }));

    // 활성 shake를 가진 Director 파괴는 패턴을 파괴한다.
    destroyed = 0;
    ScriptShake lingering;
    lingering.destroyed = &destroyed;
    CHECK(fixture.Camera(
        other, [&](CameraDirector& camera) noexcept { CHECK(camera.ShakeModifier() == nullptr); }));
    const ObjectHandle third = fixture.SpawnDirector();
    fixture.Target(third, fixture.SpawnMarker(0.0));
    (void)fixture.Update(third, Step);
    CHECK(fixture.Camera(third, [&](CameraDirector& camera) noexcept {
        REQUIRE(StartScript(camera, lingering, fixture.allocator));
    }));
    World& world = fixture.Current();
    REQUIRE(world.DestroyActor(third));
    REQUIRE(fixture.engine->RunFrame());
    CHECK(destroyed == 1);
}

// 37.8.5절: CalcRadialShakeScale(마지막 view 위치 기준)와 PlayWorldCameraShake(PlayerController의
// Director에 배율대로, orientTowardsEpicenter면 Pawn이 있을 때 UserDefined).
TEST(CameraDirector_WorldShake) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle director = fixture.SpawnDirector();
    fixture.Target(director, fixture.SpawnMarker(0.0));
    (void)fixture.Update(director, Step);
    CHECK(fixture.Camera(director, [](CameraDirector& camera) noexcept {
        const auto scale = [&](double x, double inner, double outer, double falloff) noexcept {
            return CameraDirector::CalcRadialShakeScale(camera, Vec3d(x, 0.0, 0.0), inner, outer,
                                                        falloff);
        };
        CHECK(Near(scale(50.0, 100.0, 300.0, 1.0), 1.0));
        CHECK(Near(scale(200.0, 100.0, 300.0, 1.0), 0.5));
        CHECK(Near(scale(400.0, 100.0, 300.0, 1.0), 0.0));
        CHECK(Near(scale(200.0, 100.0, 300.0, 2.0), 0.25));
        CHECK(scale(50.0, 100.0, 100.0, 1.0) == 1.0);
        CHECK(scale(100.0, 100.0, 50.0, 1.0) == 0.0);
    }));

    REQUIRE(!fixture.Pawn().IsNull());
    auto controllerDirector = fixture.Current().With<PlayerController>(
        fixture.Controller(),
        [](PlayerController& controller) noexcept { return controller.CameraDirectorHandle(); });
    REQUIRE(controllerDirector && !controllerDirector.Value().IsNull());
    CameraShakeDefinition shake(fixture.allocator);
    MakeWaveShake(shake, 1.0, 0.0);
    CameraDirector::PlayWorldCameraShake(fixture.Current(), shake, Vec3d(1.0e6, 0.0, 0.0), 100.0,
                                         300.0, 1.0, true);
    CHECK(fixture.Camera(controllerDirector.Value(), [](CameraDirector& camera) noexcept {
        REQUIRE(camera.ShakeModifier() != nullptr);
        REQUIRE(camera.ShakeModifier()->ActiveCount() == 1);
        const CameraShake& started = camera.ShakeModifier()->ActiveShakeAt(0);
        CHECK(started.Scale() == 0.0);
        CHECK(started.PlaySpace() == CameraShakePlaySpace::UserDefined);
    }));
}

// --- shake 원천(CM15a) ---

namespace {

// actor root에 붙인 shake 원천을 더한다.
ObjectHandle AddShakeSource(World& world, ObjectHandle actor) noexcept {
    auto added = world.AddComponent<CameraShakeSourceComponent>(actor);
    if (!added) {
        return {};
    }

    auto root =
        world.With<Actor>(actor, [](Actor& value) noexcept { return value.RootComponent(); });
    CHECK(world.With<SceneComponent>(added.Value(), [&](SceneComponent& scene) noexcept {
        return scene.AttachTo(root.Value());
    }));
    return added.Value();
}

void PlaceSource(World& world, ObjectHandle source, const Vec3d& location) noexcept {
    CHECK(world.With<SceneComponent>(source, [&](SceneComponent& scene) noexcept {
        return scene.SetWorldLocationAndRotation(location, Quatd::Identity());
    }));
}

template <class F>
auto WithSource(World& world, ObjectHandle source, F&& function) noexcept {
    return world.With<CameraShakeSourceComponent>(source, Forward<F>(function));
}

ObjectHandle ControllerDirector(Fixture& fixture) noexcept {
    auto director = fixture.Current().With<PlayerController>(
        fixture.Controller(),
        [](PlayerController& controller) noexcept { return controller.CameraDirectorHandle(); });
    return director ? director.Value() : ObjectHandle{};
}

usize ActiveShakes(Fixture& fixture, ObjectHandle director) noexcept {
    auto count = fixture.Camera(director, [](CameraDirector& camera) noexcept {
        return camera.ShakeModifier() != nullptr ? camera.ShakeModifier()->ActiveCount() : 0;
    });
    return count ? count.Value() : 0;
}

} // namespace

// 37.12.2절: 감쇠 비율 — inner·outer 사이 거듭제곱(Quadratic·Linear), inner ≥ outer면 outer 절벽,
// outer 0이면 1, 반지름 setter 검사.
TEST(CameraDirector_ShakeSourceAttenuation) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    World& world = fixture.Current();
    const ObjectHandle marker = fixture.SpawnMarker(0.0);
    const ObjectHandle source = AddShakeSource(world, marker);
    REQUIRE(!source.IsNull());
    PlaceSource(world, source, Vec3d());
    CHECK(WithSource(world, source, [](CameraShakeSourceComponent& shake) noexcept {
        CHECK(shake.Attenuation() == CameraShakeAttenuation::Quadratic);
        CHECK(shake.InnerAttenuationRadius() == 100.0 && shake.OuterAttenuationRadius() == 1000.0);
        CHECK(!shake.AutoStart() && shake.CameraShake().patterns.Size() == 0);
        CHECK(Near(shake.GetAttenuationFactor(Vec3d(50.0, 0.0, 0.0)), 1.0));
        CHECK(Near(shake.GetAttenuationFactor(Vec3d(0.0, 550.0, 0.0)), 0.25));
        CHECK(shake.GetAttenuationFactor(Vec3d(2000.0, 0.0, 0.0)) == 0.0);
        shake.SetAttenuation(CameraShakeAttenuation::Linear);
        CHECK(Near(shake.GetAttenuationFactor(Vec3d(0.0, 0.0, 550.0)), 0.5));
        CHECK(shake.SetInnerAttenuationRadius(1000.0));
        CHECK(shake.SetOuterAttenuationRadius(500.0));
        CHECK(shake.GetAttenuationFactor(Vec3d(400.0, 0.0, 0.0)) == 1.0);
        CHECK(shake.GetAttenuationFactor(Vec3d(500.0, 0.0, 0.0)) == 0.0);
        CHECK(shake.SetOuterAttenuationRadius(0.0));
        CHECK(shake.GetAttenuationFactor(Vec3d(1.0e6, 0.0, 0.0)) == 1.0);
        const double nan = platform::PlatformMath::QuietNaN<double>();
        CHECK(!shake.SetInnerAttenuationRadius(nan));
        CHECK(!shake.SetOuterAttenuationRadius(nan));
        CHECK(shake.InnerAttenuationRadius() == 1000.0 && shake.OuterAttenuationRadius() == 0.0);
    }));
}

// 37.12.2·37.12.3절: 원천 시작이 PlayerController의 Director에 원천이 붙은 shake를 만들고 갱신이
// 감쇠를 곱한다(원천을 옮기면 바뀐다). single instance 재시작은 원천을 옮긴다. 원천별 정지는 다른
// 원천·원천 없는 shake·같은 원천의 다른 정의를 남긴다.
TEST(CameraDirector_ShakeSourceStartAndStop) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    World& world = fixture.Current();
    const ObjectHandle director = ControllerDirector(fixture);
    REQUIRE(!director.IsNull());
    const Vec3d base = fixture.Update(director, Step).location;
    const ObjectHandle a = AddShakeSource(world, fixture.SpawnMarker(0.0));
    const ObjectHandle b = AddShakeSource(world, fixture.SpawnMarker(0.0));
    REQUIRE(!a.IsNull() && !b.IsNull());
    PlaceSource(world, a, base + Vec3d(0.0, 550.0, 0.0));
    PlaceSource(world, b, base + Vec3d(0.0, 0.0, 50.0));

    CameraShakeDefinition wave(fixture.allocator);
    MakeWaveShake(wave, 10.0, 0.0, 0.2);
    CameraShakeStartParams worldSpace;
    worldSpace.playSpace = CameraShakePlaySpace::World;
    CHECK(WithSource(world, a, [&](CameraShakeSourceComponent& shake) noexcept {
        shake.StartCameraShake(wave, worldSpace);
    }));
    CHECK(fixture.Camera(director, [&](CameraDirector& camera) noexcept {
        REQUIRE(camera.ShakeModifier()->ActiveCount() == 1);
        CHECK(camera.ShakeModifier()->ActiveShakeAt(0).Source() == a);
        // 위상 π/2에서 10 × 감쇠 0.25(Quadratic, 거리 550).
        camera.UpdateCamera(0.25);
        CHECK(Near(camera.View().location.x - base.x, 2.5, 1.0e-6));
    }));
    PlaceSource(world, a, base + Vec3d(0.0, 50.0, 0.0));
    CHECK(fixture.Camera(director, [&](CameraDirector& camera) noexcept {
        camera.UpdateCamera(1.0);
        CHECK(Near(camera.View().location.x - base.x, 10.0, 1.0e-6));
    }));

    // 원천별 정지.
    CameraShakeDefinition other(fixture.allocator);
    MakeWaveShake(other, 1.0, 0.0);
    CHECK(WithSource(world, b, [&](CameraShakeSourceComponent& shake) noexcept {
        shake.StartCameraShake(wave, worldSpace);
        shake.StartCameraShake(other, worldSpace);
    }));
    CHECK(fixture.Camera(director, [&](CameraDirector& camera) noexcept {
        CHECK(camera.StartCameraShake(wave, worldSpace).IsOk());
        CHECK(camera.ShakeModifier()->ActiveCount() == 4);
        camera.StopAllCameraShakesFromSource(ObjectHandle{});
        CHECK(camera.ShakeModifier()->ActiveCount() == 4);
    }));
    CHECK(WithSource(world, b, [&](CameraShakeSourceComponent& shake) noexcept {
        shake.StopAllCameraShakesOfType(other);
    }));
    CHECK(ActiveShakes(fixture, director) == 3);
    CHECK(WithSource(world, a, [&](CameraShakeSourceComponent& shake) noexcept {
        shake.StopAllCameraShakes(false);
    }));
    PlaceSource(world, a, base + Vec3d(0.0, 1.0e5, 0.0));
    CHECK(fixture.Camera(director, [&](CameraDirector& camera) noexcept {
        REQUIRE(camera.ShakeModifier()->ActiveCount() == 3);
        CHECK(camera.ShakeModifier()->ActiveShakeAt(0).Source() == a);
        CHECK(!camera.IsCameraShakeActive(CameraShakeHandle{}));
        camera.StopAllCameraShakesFromSource(b);
        CHECK(camera.ShakeModifier()->ActiveCount() == 2);
        // a는 blend out 중에도 원천 감쇠를 받는다(멀리 옮겨 0 — 원천 없는 shake만 남게 끈다).
        camera.ShakeModifier()->ActiveShakeAt(1).RootPattern().Stop(true);
        camera.UpdateCamera(0.05);
        CHECK(Near(camera.View().location.x, base.x, 1.0e-6));
        camera.StopAllCameraShakes(true);
    }));

    // single instance 재시작은 원천을 옮긴다 — 옛 원천 정지로 멈추지 않는다.
    CameraShakeDefinition single(fixture.allocator);
    MakeWaveShake(single, 1.0, 0.0);
    single.singleInstance = true;
    CHECK(WithSource(world, a, [&](CameraShakeSourceComponent& shake) noexcept {
        shake.StartCameraShake(single);
    }));
    CHECK(WithSource(world, b, [&](CameraShakeSourceComponent& shake) noexcept {
        shake.StartCameraShake(single);
    }));
    CHECK(fixture.Camera(director, [&](CameraDirector& camera) noexcept {
        REQUIRE(camera.ShakeModifier()->ActiveCount() == 1);
        CHECK(camera.ShakeModifier()->ActiveShakeAt(0).Source() == b);
        camera.StopAllCameraShakesFromSource(a);
        CHECK(camera.ShakeModifier()->ActiveCount() == 1);
        camera.StopAllCameraShakesFromSource(b);
        CHECK(camera.ShakeModifier()->ActiveCount() == 0);
    }));
}

// 37.12.2·37.12.3절: autoStart(패턴 없으면 시작 없음), 원천 Actor 파괴는 즉시 정지·정리, 원천을
// 잃은 shake는 다음 갱신에 Stop 없이 Teardown·제거.
TEST(CameraDirector_ShakeSourceLifetime) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    World& world = fixture.Current();
    const ObjectHandle director = ControllerDirector(fixture);
    REQUIRE(!director.IsNull());
    (void)fixture.Update(director, Step);

    const ObjectHandle autoActor = fixture.SpawnMarker(0.0);
    const ObjectHandle autoSource = AddShakeSource(world, autoActor);
    const ObjectHandle emptySource = AddShakeSource(world, fixture.SpawnMarker(0.0));
    REQUIRE(!autoSource.IsNull() && !emptySource.IsNull());
    CHECK(WithSource(world, autoSource, [&](CameraShakeSourceComponent& shake) noexcept {
        CameraShakeDefinition wave(world.Objects().ObjectAllocator());
        MakeWaveShake(wave, 1.0, 0.0);
        CHECK(shake.SetCameraShake(wave));
        CHECK(shake.SetOuterAttenuationRadius(0.0));
        shake.SetAutoStart(true);
    }));
    CHECK(WithSource(world, emptySource,
                     [](CameraShakeSourceComponent& shake) noexcept { shake.SetAutoStart(true); }));
    REQUIRE(fixture.engine->RunFrame());
    CHECK(fixture.Camera(director, [&](CameraDirector& camera) noexcept {
        REQUIRE(camera.ShakeModifier()->ActiveCount() == 1);
        CHECK(camera.ShakeModifier()->ActiveShakeAt(0).Source() == autoSource);
    }));

    REQUIRE(world.DestroyActor(autoActor));
    REQUIRE(fixture.engine->RunFrame());
    CHECK(ActiveShakes(fixture, director) == 0);

    // 파괴된 Component handle을 원천으로 시작한 사용자 패턴: Stop 없이 Teardown·제거.
    ScriptShake lost;
    CameraShakeStartParams params;
    params.source = autoSource;
    CHECK(fixture.Camera(director, [&](CameraDirector& camera) noexcept {
        auto started = StartScript(camera, lost, fixture.allocator, params);
        REQUIRE(started);
        camera.UpdateCamera(Step);
        CHECK(lost.updates == 0 && lost.stops == 0 && lost.teardowns == 1);
        CHECK(camera.ShakeModifier()->ActiveCount() == 0);
        CHECK(!camera.IsCameraShakeActive(started.Value()));
    }));
}

namespace {

// Base 층(bloom, 가중치 0.25)을 hook으로, Override 층(노출 보정)을 직접 내는 modifier다.
class PostModifier final : public CameraModifier {
protected:
    bool OnModifyCamera(double, CameraView&) noexcept override {
        PostProcessSettings settings;
        settings.overrideAutoExposureBias = true;
        settings.autoExposureBias = 3.0f;
        CHECK(GetWorld()->With<CameraDirector>(
            Director(), [&settings](CameraDirector& director) noexcept {
                CHECK(director.AddPostProcessLayer(settings, 4.0f, PostProcessLayerOrder::Override)
                          .IsOk());
                // 가중치 0·음수는 층이 아니다.
                CHECK(director.AddPostProcessLayer(settings, 0.0f).IsOk());
                CHECK(director.AddPostProcessLayer(settings, -1.0f).IsOk());
            }));
        return false;
    }

    void OnModifyPostProcess(double, float& weight,
                             PostProcessSettings& settings) noexcept override {
        settings.overrideBloomIntensity = true;
        settings.bloomIntensity = 5.0f;
        weight = 0.25f;
    }
};

// marker에 vignette 값을 가진 카메라를 단다.
ObjectHandle AddPostCamera(World& world, ObjectHandle marker, float vignette,
                           float weight) noexcept {
    auto camera = world.AddComponent<CameraComponent>(marker);
    if (!camera) {
        return {};
    }

    CHECK(world.With<CameraComponent>(camera.Value(), [&](CameraComponent& value) noexcept {
        PostProcessSettings settings;
        settings.overrideVignetteIntensity = true;
        settings.vignetteIntensity = vignette;
        CHECK(value.SetPostProcess(settings));
        CHECK(value.SetPostProcessBlendWeight(weight));
    }));
    return camera.Value();
}

} // namespace

// 37.4.1절: 층 순서는 Base → 카메라 → Override다. 전환 중 들어오는 카메라는 가중치 × 비율의
// Override 층이고, 층은 갱신마다 새로 모은다.
TEST(CameraDirector_PostProcessLayers) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    World& world = fixture.Current();
    const ObjectHandle director = fixture.SpawnDirector();
    const ObjectHandle a = fixture.SpawnMarker(0.0);
    const ObjectHandle b = fixture.SpawnMarker(100.0);
    const ObjectHandle cameraA = AddPostCamera(world, a, 0.2f, 1.0f);
    const ObjectHandle cameraB = AddPostCamera(world, b, 1.0f, 0.5f);
    REQUIRE(!cameraA.IsNull() && !cameraB.IsNull());
    CHECK(fixture.Camera(director, [](CameraDirector& camera) noexcept {
        CHECK(camera.AddNewCameraModifier<PostModifier>().IsOk());
    }));

    fixture.Target(director, a);
    for (int pass = 0; pass < 2; ++pass) {
        (void)fixture.Update(director, Step);
        CHECK(fixture.Camera(director, [&](CameraDirector& camera) noexcept {
            Array<PostProcessLayer> layers(fixture.allocator);
            REQUIRE(camera.CollectPostProcessLayers(layers));
            REQUIRE(layers.Size() == 3);
            CHECK(layers[0].source.IsNull() && layers[0].weight == 0.25f);
            CHECK(layers[0].settings->bloomIntensity == 5.0f);
            CHECK(layers[1].source == cameraA && layers[1].weight == 1.0f);
            CHECK(layers[1].settings->vignetteIntensity == 0.2f);
            // 1을 넘는 가중치는 1이다.
            CHECK(layers[2].source.IsNull() && layers[2].weight == 1.0f);
            CHECK(layers[2].settings->autoExposureBias == 3.0f);
        }));
    }

    fixture.Target(director, b, LinearBlend(1.0));
    (void)fixture.Update(director, 0.5);
    CHECK(fixture.Camera(director, [&](CameraDirector& camera) noexcept {
        // 나가는 카메라 설정은 그대로고 들어오는 쪽이 0.5(비율) × 0.5(가중치)로 맨 위다.
        CHECK(camera.View().postProcessSettings.vignetteIntensity == 0.2f);
        Array<PostProcessLayer> layers(fixture.allocator);
        REQUIRE(camera.CollectPostProcessLayers(layers));
        REQUIRE(layers.Size() == 4);
        CHECK(layers[1].source == cameraA && layers[1].weight == 1.0f);
        CHECK(layers[3].source == cameraB && layers[3].weight == 0.25f);
        CHECK(layers[3].settings->vignetteIntensity == 1.0f);
    }));

    // 전환이 끝나면 들어온 카메라가 카메라 층이다. 가중치 0이면 층이 없다.
    (void)fixture.Update(director, 0.6);
    CHECK(fixture.Camera(director, [&](CameraDirector& camera) noexcept {
        Array<PostProcessLayer> layers(fixture.allocator);
        REQUIRE(camera.CollectPostProcessLayers(layers));
        REQUIRE(layers.Size() == 3);
        CHECK(layers[1].source == cameraB && layers[1].weight == 0.5f);
    }));
    CHECK(world.With<CameraComponent>(cameraB, [](CameraComponent& value) noexcept {
        CHECK(value.SetPostProcessBlendWeight(0.0f));
    }));
    (void)fixture.Update(director, Step);
    CHECK(fixture.Camera(director, [&](CameraDirector& camera) noexcept {
        Array<PostProcessLayer> layers(fixture.allocator);
        REQUIRE(camera.CollectPostProcessLayers(layers));
        CHECK(layers.Size() == 2);
    }));
}

// 37.8.3절: shake 후처리는 배율을 곱한 Override 층이다.
TEST(CameraDirector_ShakePostProcess) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle director = fixture.SpawnDirector();
    const ObjectHandle a = fixture.SpawnMarker(0.0);
    fixture.Target(director, a);
    ScriptShake script;
    script.post.overrideVignetteIntensity = true;
    script.post.vignetteIntensity = 0.9f;
    script.postWeight = 0.5f;
    CHECK(fixture.Camera(director, [&](CameraDirector& camera) noexcept {
        CameraShakeStartParams params;
        params.scale = 0.5;
        REQUIRE(StartScript(camera, script, fixture.allocator, params));
        camera.UpdateCamera(Step);
        Array<PostProcessLayer> layers(fixture.allocator);
        REQUIRE(camera.CollectPostProcessLayers(layers));
        REQUIRE(layers.Size() == 2);
        CHECK(!layers[0].settings->overrideVignetteIntensity);
        CHECK(layers[1].weight == 0.25f);
        CHECK(layers[1].settings->vignetteIntensity == 0.9f);
        // view의 카메라 설정은 바뀌지 않는다.
        CHECK(!camera.View().postProcessSettings.overrideVignetteIntensity);
        camera.StopAllCameraShakes();
        camera.UpdateCamera(Step);
        layers.Clear();
        REQUIRE(camera.CollectPostProcessLayers(layers));
        CHECK(layers.Size() == 1);
    }));
}

} // namespace gameplay_camera_director_tests_file

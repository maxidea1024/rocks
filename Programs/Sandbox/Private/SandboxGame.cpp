#include "SandboxGame.h"
#include "SandboxSounds.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Math/Color.h>
#include <Core/Math/MathUtility.h>
#include <Engine/Engine.h>
#include <EngineAudio/AudioComponent.generated.h>
#include <EngineAudio/AudioEngineSubsystem.h>
#include <EngineAssets/ComponentAssetLoader.h>
#include <EngineAudio/AudioWorldSubsystem.h>
#include <Gameplay/Controller.generated.h>
#include <Gameplay/GameDirector.generated.h>
#include <Gameplay/GameDirector.h>
#include <Gameplay/Pawn.generated.h>
#include <Gameplay/Pawn.h>
#include <Gameplay/PlayerController.generated.h>
#include <Gameplay/PlayerController.h>
#include <Physics/PhysicsWorldSubsystem.h>
#include <Core/Memory/SystemAllocator.h>
#include <WorldIntegration/Actors/SkeletalMeshActor.generated.h>
#include <WorldIntegration/Actors/SkeletalMeshActor.h>
#include <WorldIntegration/Components/SkeletalMeshComponent.generated.h>
#include <WorldIntegration/Components/SkeletalMeshComponent.h>
#include <WorldIntegration/Actors/StaticMeshActor.generated.h>
#include <WorldIntegration/Actors/StaticMeshActor.h>
#include <WorldIntegration/Components/StaticMeshComponent.generated.h>
#include <WorldIntegration/Components/StaticMeshComponent.h>
#include <WorldIntegration/Physics/BodyMaterialResolverSubsystem.h>
#include <WorldIntegration/Rendering/RenderSceneSubsystem.h>
#include <Material/MaterialBase.generated.h>
#include <Material/MaterialBase.h>
#include <World/Actor.generated.h>
#include <World/Environment/BoxReflectionCapture.generated.h>
#include <World/Environment/BoxReflectionCapture.h>
#include <World/Environment/BoxReflectionCaptureComponent.generated.h>
#include <World/Environment/BoxReflectionCaptureComponent.h>
#include <World/Environment/HeightFog.generated.h>
#include <World/Environment/HeightFog.h>
#include <World/Environment/HeightFogComponent.generated.h>
#include <World/Environment/HeightFogComponent.h>
#include <World/Environment/SkyAtmosphere.generated.h>
#include <World/Environment/SkyAtmosphere.h>
#include <World/Environment/SkyAtmosphereComponent.generated.h>
#include <World/Lights/DirectionalLight.generated.h>
#include <World/Lights/DirectionalLight.h>
#include <World/Lights/DirectionalLightComponent.generated.h>
#include <World/Lights/DirectionalLightComponent.h>
#include <World/Lights/Light.generated.h>
#include <World/Lights/LightComponent.generated.h>
#include <World/Lights/LightComponentBase.generated.h>
#include <World/Lights/LocalLightComponent.generated.h>
#include <World/Lights/PointLight.generated.h>
#include <World/Lights/PointLight.h>
#include <World/Lights/PointLightComponent.generated.h>
#include <World/Lights/PointLightComponent.h>
#include <World/Lights/SkyLight.generated.h>
#include <World/Lights/SkyLight.h>
#include <World/Environment/ReflectionCapture.generated.h>
#include <World/Environment/SphereReflectionCapture.generated.h>
#include <World/Environment/SphereReflectionCapture.h>
#include <World/Lights/SkyLightComponent.generated.h>
#include <World/Lights/SkyLightComponent.h>
#include <World/Lights/SpotLight.generated.h>
#include <World/Lights/SpotLight.h>
#include <World/Lights/SpotLightComponent.generated.h>
#include <World/Lights/SpotLightComponent.h>
#include <World/SceneComponent.generated.h>
#include <World/SceneComponent.h>

namespace sandbox {

namespace {

using namespace rocks;

inline constexpr LogCategory LogSandboxGame{"Sandbox.Game"};

// 로그로 확인하는 키다. Enter·Backspace·Up은 iOS 시뮬레이터 자동 확인이 보낼 수 있는 키다.
constexpr input::Key WatchedKeys[] = {input::Key::W,     input::Key::A,         input::Key::S,
                                      input::Key::D,     input::Key::Space,     input::Key::Back,
                                      input::Key::Enter, input::Key::Backspace, input::Key::Up};
constexpr input::MouseButton WatchedButtons[] = {input::MouseButton::Left,
                                                 input::MouseButton::Right};
constexpr input::GamepadButton WatchedGamepadButtons[] = {input::GamepadButton::South,
                                                          input::GamepadButton::East};

// 로그로 확인하는 게임패드 번호다(첫 패드).
constexpr uint32 WatchedGamepad = 0;

// 카메라 조작 값이다(Docs/Design/RenderBase 18.5절 4항, UE ADefaultPawn·UFloatingPawnMovement·
// APlayerCameraManager 기본값).
// 최대 속도(cm/s, UE FloatingPawnMovement MaxSpeed)다.
constexpr double PawnMaxSpeed = 1200.0;
// 회전율(도/s, UE DefaultPawn BaseTurnRate·BaseLookUpRate)이다.
constexpr double PawnTurnRate = 45.0;
// 마우스 1 pixel당 회전(도, UE 기본 축 감도 0.07 × 컨트롤러 입력 배율 2.5)이다.
constexpr double PawnMouseDegreesPerPixel = 0.175;
// pitch 한계(도, UE ViewPitchMin·ViewPitchMax)다.
constexpr double PawnPitchLimit = 89.9;

// 오디오 확인(Docs/Design/AudioSystem 3.35.11절): 키 1 = UI음, 2 = 플레이어 주위를 도는 loop
// 켜기·끄기, 3 = 그 loop를 플레이어 오른쪽에 고정·해제. 원 반지름(cm)과 한 바퀴 시간(초)이다.
constexpr double AudioOrbitRadius = 600.0;
constexpr double AudioOrbitPeriodSeconds = 4.0;

// 키 둘의 축 값(+1·−1)이다.
double KeyAxis(const input::InputState& state, input::Key positive, input::Key negative) noexcept {
    return (state.IsDown(positive) ? 1.0 : 0.0) - (state.IsDown(negative) ? 1.0 : 0.0);
}

// UE DefaultPawn 바인딩으로 이번 프레임 이동 입력(앞·오른쪽·위)과 회전(yaw·pitch, 도)을 모은다.
struct PawnInput {
    double forward = 0.0;
    double right = 0.0;
    double up = 0.0;
    double yaw = 0.0;
    double pitch = 0.0;
};

PawnInput ReadPawnInput(const input::InputState& state, double deltaSeconds) noexcept {
    PawnInput out;
    out.forward = KeyAxis(state, input::Key::W, input::Key::S) +
                  KeyAxis(state, input::Key::Up, input::Key::Down) +
                  state.GamepadAxisValue(WatchedGamepad, input::GamepadAxis::LeftY);
    out.right = KeyAxis(state, input::Key::D, input::Key::A) +
                state.GamepadAxisValue(WatchedGamepad, input::GamepadAxis::LeftX);
    out.up = KeyAxis(state, input::Key::E, input::Key::Q) +
             KeyAxis(state, input::Key::Space, input::Key::C) -
             (state.IsDown(input::Key::LeftControl) ? 1.0 : 0.0) +
             (state.IsDown(WatchedGamepad, input::GamepadButton::South) ? 1.0 : 0.0) +
             (state.IsDown(WatchedGamepad, input::GamepadButton::LeftThumb) ? 1.0 : 0.0) -
             (state.IsDown(WatchedGamepad, input::GamepadButton::RightThumb) ? 1.0 : 0.0);
    const double turn = KeyAxis(state, input::Key::Right, input::Key::Left) +
                        state.GamepadAxisValue(WatchedGamepad, input::GamepadAxis::RightX);
    const double look = state.GamepadAxisValue(WatchedGamepad, input::GamepadAxis::RightY);
    out.yaw = turn * PawnTurnRate * deltaSeconds;
    out.pitch = look * PawnTurnRate * deltaSeconds;
    // 창이 마우스를 가두지 않으므로 오른쪽 버튼을 누른 동안만 돌린다(UE 편집 viewport 방식). 화면
    // y는 아래가 +라 위로 올리면 위를 본다.
    if (state.IsDown(input::MouseButton::Right)) {
        out.yaw += state.MouseDeltaX() * PawnMouseDegreesPerPixel;
        out.pitch -= state.MouseDeltaY() * PawnMouseDegreesPerPixel;
    }

    return out;
}

// Controller의 입력 스냅숏에서 이번 프레임 새로 눌린 것을 로그로 남기는 Pawn이다.
class SandboxPawn final : public Pawn {
    ROCKS_NATIVE_TYPE(SandboxPawn, Pawn, 0x6c1f8e3a5d2b4097ull, 0xa3d70e9b1c64f582ull)

public:
    explicit SandboxPawn(Allocator& allocator) noexcept : Pawn(allocator), allocator_(allocator) {
        autoPossessAi = AutoPossessAi::Disabled;
        PrimaryTick().tick = true;
    }

    // PlayerStart Transform이 붙을 root다(Spawn Transform은 root에 쓴다 — 17.3절).
    Result<void> OnAwake() noexcept override {
        auto root = GetWorld().AddComponent<SceneComponent>(Handle());
        if (!root) {
            return Result<void>::Failure(root.Error());
        }

        return SetRootComponent(root.Value());
    }

    void OnTick(const TickContext& context) noexcept override {
        if (ControllerHandle().IsNull()) {
            return;
        }

        // 입력 스냅숏과 제스처를 함께 읽는다(제스처 인식은 빙의 때 켰다).
        struct Frame {
            input::InputState input;
            input::TouchGestureValue gestures[input::TouchGestureCount];
        };
        auto snapshot = GetWorld().With<PlayerController>(
            ControllerHandle(), [](PlayerController& controller) noexcept {
                Frame frame;
                frame.input = controller.PlayerInput();
                for (uint32 gesture = 0; gesture < input::TouchGestureCount; ++gesture) {
                    frame.gestures[gesture] =
                        controller.Gesture(static_cast<input::TouchGesture>(gesture));
                }

                return frame;
            });
        if (!snapshot) {
            return;
        }

        const input::InputState& state = snapshot.Value().input;
        ApplyMovement(ReadPawnInput(state, context.deltaSeconds), context.deltaSeconds);
        UpdateAudio(state, context.deltaSeconds);
        LogGestures(snapshot.Value().gestures);
        for (input::Key key : WatchedKeys) {
            if (state.WasPressed(key)) {
                Log::Info(LogSandboxGame, "Pawn received key {Key}", input::KeyName(key));
            }
        }

        for (input::MouseButton button : WatchedButtons) {
            if (state.WasPressed(button)) {
                Log::Info(LogSandboxGame, "Pawn received mouse button {Button} at ({X}, {Y})",
                          button == input::MouseButton::Left ? "Left" : "Right", state.MouseX(),
                          state.MouseY());
            }
        }

        for (uint32 touch = 0; touch < input::MaxTouches; ++touch) {
            if (state.WasTouchBegan(touch)) {
                Log::Info(
                    LogSandboxGame,
                    "Pawn received touch {Index} at ({X}, {Y}) force {Force} reported {Reported}",
                    touch, state.TouchX(touch), state.TouchY(touch), state.TouchForce(touch),
                    state.TouchHasForce(touch));
            }

            if (state.WasTouchEnded(touch)) {
                Log::Info(LogSandboxGame, "Pawn touch {Index} ended at ({X}, {Y}){Cancelled}",
                          touch, state.TouchX(touch), state.TouchY(touch),
                          state.WasTouchCancelled(touch) ? " (cancelled)" : "");
            }
        }

        if (state.MouseWheel() != 0.0f) {
            Log::Info(LogSandboxGame, "Pawn received mouse wheel {Wheel}", state.MouseWheel());
        }

        for (input::GamepadButton button : WatchedGamepadButtons) {
            if (state.WasPressed(WatchedGamepad, button)) {
                Log::Info(LogSandboxGame, "Pawn received gamepad button {Button}",
                          button == input::GamepadButton::South ? "South" : "East");
            }
        }
    }

protected:
    void OnPossessed(ObjectHandle controller) noexcept override {
        Log::Info(LogSandboxGame, "Pawn possessed by the local player");
        // 터치 제스처를 로그로 확인하려고 인식을 켠다(기본은 꺼짐 —
        // Docs/Design/TouchInput.ko.md 5.1절).
        (void)GetWorld().With<PlayerController>(controller, [](PlayerController& player) noexcept {
            player.SetGestureRecognizerEnabled(true);
        });
    }

private:
    // 리스너를 Pawn 시점(위치·control 회전)으로 두고, 키 1–3을 처리하며, 도는 loop를 옮긴다.
    void UpdateAudio(const input::InputState& state, double deltaSeconds) noexcept {
        AudioWorldSubsystem* audio = GetWorld().GetSubsystem<AudioWorldSubsystem>();
        if (audio == nullptr || RootComponent().IsNull()) {
            return;
        }

        Vec3d location;
        (void)GetWorld().With<SceneComponent>(
            RootComponent(),
            [&location](SceneComponent& root) noexcept { location = root.WorldLocation(); });
        const Rotator<double> view = GetControlRotation();
        audio->SetListener(location, view.ToQuaternion());
        if (!sounds_.click.IsValid()) {
            auto made = MakeSandboxSounds(allocator_);
            if (!made) {
                return;
            }

            sounds_ = made.Value();
        }

        if (state.WasPressed(input::Key::Digit1)) {
            if (auto* engineAudio = GetEngineSubsystem<AudioEngineSubsystem>(GetWorld())) {
                (void)engineAudio->Play2D(sounds_.click);
                Log::Info(LogSandboxGame, "Audio: UI click (2D)");
            }
        }

        if (state.WasPressed(input::Key::Digit2)) {
            ToggleOrbit(location);
        }

        if (state.WasPressed(input::Key::Digit3)) {
            fixedRight_ = !fixedRight_;
            Log::Info(LogSandboxGame, "Audio: loop {Mode}",
                      fixedRight_ ? "fixed 600 cm to the right" : "orbiting");
        }

        if (orbitComponent_.IsNull()) {
            return;
        }

        orbitSeconds_ += deltaSeconds;
        Vec3d offset;
        if (fixedRight_) {
            // 시선의 수평 오른쪽(+Y가 오른쪽인 UE 좌표 — pitch는 뺀다).
            offset = Rotator<double>(0.0, view.yaw, 0.0).RotateVector(Vec3d(0.0, 1.0, 0.0)) *
                     AudioOrbitRadius;
        } else {
            const double angle = math::TwoPi<double> * orbitSeconds_ / AudioOrbitPeriodSeconds;
            offset = Vec3d(math::Cos(angle), math::Sin(angle), 0.0) * AudioOrbitRadius;
        }

        (void)GetWorld().With<SceneComponent>(
            orbitComponent_, [&](SceneComponent& emitter) noexcept {
                return emitter.SetRelativeLocation(location + offset);
            });
    }

    // 도는 loop Actor를 만들거나 없앤다(AudioComponent root — autoActivate로 시작, 파괴로 끝난다).
    void ToggleOrbit(const Vec3d& location) noexcept {
        World& world = GetWorld();
        if (!orbitActor_.IsNull()) {
            (void)world.DestroyActor(orbitActor_);
            orbitActor_ = ObjectHandle{};
            orbitComponent_ = ObjectHandle{};
            Log::Info(LogSandboxGame, "Audio: loop off");
            return;
        }

        auto actor = world.SpawnActorDeferred<Actor>();
        if (!actor) {
            return;
        }

        auto component = world.AddComponent<AudioComponent>(actor.Value());
        if (!component) {
            (void)world.DestroyActor(actor.Value());
            return;
        }

        (void)world.With<Actor>(actor.Value(), [&](Actor& owner) noexcept {
            return owner.SetRootComponent(component.Value());
        });
        (void)world.With<AudioComponent>(component.Value(), [&](AudioComponent& audio) noexcept {
            audio.SetSound(sounds_.loop);
            audio.SetMobility(ComponentMobility::Movable);
            return audio.SetRelativeLocation(location + Vec3d(AudioOrbitRadius, 0.0, 0.0));
        });
        if (!world.FinishSpawning(actor.Value())) {
            return;
        }

        orbitActor_ = actor.Value();
        orbitComponent_ = component.Value();
        orbitSeconds_ = 0.0;
        Log::Info(LogSandboxGame, "Audio: loop on (orbit {Radius} cm, {Period} s)",
                  AudioOrbitRadius, AudioOrbitPeriodSeconds);
    }

    // controlRotation을 돌리고(pitch 한계) 그 방향 기준으로 root를 옮긴다(UE DefaultPawn
    // MoveForward· MoveRight는 control 회전 축, MoveUp은 월드 Z). 입력 벡터는 길이 1로 자른다(UE
    // ConsumeInputVector·GetClampedToMaxSize). 가속·감속은 이동 컴포넌트 단계에서 넣는다.
    void ApplyMovement(const PawnInput& input, double deltaSeconds) noexcept {
        Rotator<double> rotation = GetControlRotation();
        if (input.yaw != 0.0 || input.pitch != 0.0) {
            rotation.yaw = Rotator<double>::NormalizeAxis(rotation.yaw + input.yaw);
            rotation.pitch = Rotator<double>::NormalizeAxis(rotation.pitch + input.pitch);
            rotation.pitch = rotation.pitch < -PawnPitchLimit  ? -PawnPitchLimit
                             : rotation.pitch > PawnPitchLimit ? PawnPitchLimit
                                                               : rotation.pitch;
            (void)GetWorld().With<PlayerController>(
                ControllerHandle(), [&rotation](PlayerController& controller) noexcept {
                    controller.SetControlRotation(rotation);
                });
        }

        Vec3d direction = rotation.RotateVector(Vec3d(1.0, 0.0, 0.0)) * input.forward +
                          rotation.RotateVector(Vec3d(0.0, 1.0, 0.0)) * input.right +
                          Vec3d(0.0, 0.0, 1.0) * input.up;
        const double length = direction.Length();
        if (length == 0.0 || RootComponent().IsNull()) {
            return;
        }

        if (length > 1.0) {
            direction = direction * (1.0 / length);
        }

        const Vec3d step = direction * (PawnMaxSpeed * deltaSeconds);
        (void)GetWorld().With<SceneComponent>(
            RootComponent(), [&step](SceneComponent& root) noexcept {
                return root.SetRelativeLocation(root.WorldLocation() + step);
            });
    }

    // 제스처 시작·끝을 로그로 남긴다(Pinch·Rotate는 끝날 때 마지막 값, Flick은 방향 각).
    static void
    LogGestures(const input::TouchGestureValue (&gestures)[input::TouchGestureCount]) noexcept {
        static constexpr const char* Names[input::TouchGestureCount] = {"Pinch", "Rotate", "Flick"};
        for (uint32 gesture = 0; gesture < input::TouchGestureCount; ++gesture) {
            if (gestures[gesture].started && !gestures[gesture].ended) {
                Log::Info(LogSandboxGame, "Pawn gesture {Gesture} started", Names[gesture]);
            }

            if (gestures[gesture].ended) {
                Log::Info(LogSandboxGame, "Pawn gesture {Gesture} ended with {Value}",
                          Names[gesture], gestures[gesture].value);
            }
        }
    }

    Allocator& allocator_;
    SandboxSounds sounds_;
    ObjectHandle orbitActor_;
    ObjectHandle orbitComponent_;
    double orbitSeconds_ = 0.0;
    bool fixedRight_ = false;
};

// 기본 Pawn을 SandboxPawn으로 두는 GameDirector다.
class SandboxDirector final : public GameDirector {
    ROCKS_NATIVE_TYPE(SandboxDirector, GameDirector, 0x19e4b7d2a06c3f85ull, 0x5f0a2c8e7b3d9164ull)

public:
    explicit SandboxDirector(Allocator& allocator) noexcept : GameDirector(allocator) {
        defaultPawnType = ObjectTypeIdOf<SandboxPawn>();
    }
};

// 기본 맵: 원점의 PlayerStart 하나.
// 시험 콘텐츠 정적 메시다(Programs/Sandbox/TestContent/Content/Meshes — rocks-43 교환 임포트).
// 쿠킹에 없으면(엔진 전용 쿠킹) 메시 로드가 Warning을 남기고 그리지 않는다.
constexpr AssetId SandboxCubeMesh{Guid{0x47af4bbbfb354535ull, 0x956f52a01b8ca40aull}};
constexpr AssetId SandboxPlaneMesh{Guid{0x74d9c9a9762f436aull, 0xaa3460b541a78ff7ull}};
// DefaultLit 상수 머티리얼이다(Programs/Sandbox/TestContent/Content/Materials/M_LitConstant —
// Renderer 24.5절 RS1d·RS1e).
constexpr AssetId SandboxLitMaterial{Guid{0x11402a51dd1d41ebull, 0x9a5307fe364c439dull}};

// 정적 메시 액터 하나를 둔다(카메라 앞 — Renderer 23.7절 RS0b4d 화면 연결). material이 있으면 슬롯
// 0을 그 머티리얼로 덮는다.
Result<void> SpawnMesh(World& world, AssetId mesh, const Transform& at,
                       AssetId material = AssetId{}) noexcept {
    // Static mobility라 메시는 스폰을 끝내기 전에 넣는다(지연 스폰 — 초기화 뒤에는 바꿀 수 없다).
    auto actor = world.SpawnActorDeferred<StaticMeshActor>(SpawnParams::At(at));
    if (!actor) {
        return Result<void>::Failure(actor.Error());
    }

    auto root = world.With<StaticMeshActor>(actor.Value(), [](StaticMeshActor& value) noexcept {
        return value.StaticMeshComponentHandle();
    });
    if (!root) {
        return Result<void>::Failure(root.Error());
    }

    SystemAllocator allocator;
    SoftObjectRef<StaticMesh> reference(allocator);
    reference.asset = mesh;
    SoftObjectRef<MaterialBase> materialReference(allocator);
    materialReference.asset = material;
    auto set =
        world.With<StaticMeshComponent>(root.Value(), [&](StaticMeshComponent& component) noexcept {
            if (auto meshSet = component.SetStaticMesh(reference); !meshSet) {
                return meshSet;
            }

            return material.IsNull() ? Result<void>::Success()
                                     : component.SetMaterial(0, materialReference);
        });
    if (!set) {
        (void)world.DestroyActor(actor.Value());
        return set;
    }

    return world.FinishSpawning(actor.Value());
}

constexpr float AtriumFillLux = 2.0f;
constexpr float AtriumKeyCandelas = 44.0f;

struct AtriumAccentPose {
    Vec3d position;
    Vec3d target;
};

struct AtriumAccent {
    AtriumAccentPose start;
    AtriumAccentPose end;
    float radius;
    float outerConeDegrees;
    float lowCandelas;
    float highCandelas;
    LinearColor lowColor;
    LinearColor highColor;
    double peakSeconds;
};

// 위치와 조준점은 Sponza 원본 glTF 좌표다. 양 끝 부조에서 회랑과 상부 아치까지 비춘다.
constexpr AtriumAccent AtriumAccents[] = {
    // 앰버: 입구 왼쪽 기둥에서 회랑 안쪽으로 이동한다.
    {{{-1155.0, 309.0, 39.0}, {-1200.0, 169.0, -133.0}},
     {{-804.0, 343.0, -17.0}, {-754.0, 224.0, -220.0}},
     322.0f,
     37.0f,
     42.0f,
     192.0f,
     {1.0f, 0.27f, 0.10f},
     {1.0f, 0.57f, 0.21f},
     28.0},
    // 청록: 반대편 천과 기둥을 따라 바닥에서 아치 쪽으로 올라간다.
    {{{-982.0, 238.0, 65.0}, {-923.0, 106.0, 247.0}},
     {{-574.0, 321.0, 30.0}, {-475.0, 251.0, 223.0}},
     330.0f,
     34.0f,
     54.0f,
     215.0f,
     {0.12f, 0.32f, 1.0f},
     {0.13f, 0.78f, 1.0f},
     13.0},
    // 보라에서 로즈로: 회랑 상부 대각선으로 돌아오며 돌벽을 비춘다.
    {{{-626.0, 269.0, 28.0}, {-618.0, 205.0, -221.0}},
     {{-291.0, 315.0, -20.0}, {-238.0, 340.0, -273.0}},
     360.0f,
     41.0f,
     62.0f,
     235.0f,
     {0.34f, 0.11f, 1.0f},
     {1.0f, 0.17f, 0.52f},
     22.0},
    // 중앙 회랑에서 위쪽 난간을 따라 로즈 색이 이동한다.
    {{{-290.0, 333.0, 11.0}, {-235.0, 326.0, 252.0}},
     {{425.0, 402.0, 35.0}, {495.0, 404.0, 248.0}},
     428.0f,
     37.0f,
     62.0f,
     230.0f,
     {0.47f, 0.31f, 1.0f},
     {1.0f, 0.34f, 0.58f},
     6.0},
    // 먼쪽 회랑의 맞은편 아치에서 바닥 쪽으로 청록 빛을 내린다.
    {{{375.0, 396.0, -37.0}, {470.0, 310.0, -295.0}},
     {{1050.0, 325.0, -12.0}, {1040.0, 88.0, -220.0}},
     418.0f,
     35.0f,
     74.0f,
     252.0f,
     {0.22f, 0.54f, 1.0f},
     {0.23f, 0.82f, 1.0f},
     22.0},
    // 입구 쪽 사자 부조: 광원은 움직여도 조준점은 갈기와 얼굴 사이에 둔다.
    {{{-1187.0, 290.0, -130.0}, {-1392.0, 180.0, -38.0}},
     {{-1182.0, 327.0, -111.0}, {-1392.0, 180.0, -38.0}},
     310.0f,
     31.0f,
     138.0f,
     248.0f,
     {1.0f, 0.69f, 0.41f},
     {1.0f, 0.80f, 0.56f},
     20.0},
    // 맞은편 사자 부조와 주변 석벽은 차가운 중성색으로 밝힌다.
    {{{1056.0, 298.0, 79.0}, {1264.0, 180.0, -37.0}},
     {{1043.0, 339.0, 62.0}, {1264.0, 180.0, -37.0}},
     320.0f,
     31.0f,
     148.0f,
     255.0f,
     {0.52f, 0.77f, 1.0f},
     {0.70f, 0.86f, 1.0f},
     26.0},
};
constexpr usize AtriumAccentCount = sizeof(AtriumAccents) / sizeof(AtriumAccents[0]);

Vec3d SponzaPoint(const Transform& scene, const Vec3d& gltfPosition) noexcept {
    constexpr double centimetersPerMeter = 100.0;
    return scene.TransformPoint(Vec3d(-gltfPosition.z, gltfPosition.x, gltfPosition.y) *
                                centimetersPerMeter);
}

Result<void> ApplyAtriumAccent(SpotLightComponent& light, const AtriumAccent& accent,
                               const Transform& scene, double seconds) noexcept {
    // 코사인 왕복으로 카메라 루프 경계에서도 위치, 조준점과 밝기가 연속이다.
    const double angle =
        math::TwoPi<double> * (seconds - accent.peakSeconds) / AtriumPreviewSeconds;
    const double travel = (1.0 + math::Cos(angle)) * 0.5;
    const float weight = static_cast<float>(travel);
    Transform pose = Transform::Identity();
    pose.translation = SponzaPoint(
        scene, accent.start.position + (accent.end.position - accent.start.position) * travel);
    const Vec3d target = SponzaPoint(scene, accent.start.target +
                                                (accent.end.target - accent.start.target) * travel);
    const Vec3d look = target - pose.translation;
    const double horizontal = math::Sqrt(look.x * look.x + look.y * look.y);
    const double pitch = math::RadiansToDegrees(math::Atan2(look.z, horizontal));
    const double yaw = math::RadiansToDegrees(math::Atan2(look.y, look.x));
    pose.rotation = Rotator<double>(pitch, yaw, 0.0).ToQuaternion();
    if (auto moved = light.SetRelativeTransform(pose); !moved) {
        return moved;
    }

    if (auto color =
            light.SetLightColor(LinearColor::Lerp(accent.lowColor, accent.highColor, weight));
        !color) {
        return color;
    }

    return light.SetIntensity(math::Lerp(accent.lowCandelas, accent.highCandelas, weight));
}

Result<ObjectHandle> SpawnAtriumAccent(World& world, const Transform& scene,
                                       const AtriumAccent& accent) noexcept {
    auto actor = world.SpawnActorDeferred<SpotLight>(SpawnParams::At(Transform::Identity()));
    if (!actor) {
        return actor;
    }

    auto root = world.With<SpotLight>(
        actor.Value(), [](SpotLight& light) noexcept { return light.LightComponentHandle(); });
    if (!root) {
        (void)world.DestroyActor(actor.Value());
        return root;
    }

    auto configured = world.With<SpotLightComponent>(
        root.Value(), [&accent, &scene](SpotLightComponent& light) noexcept {
            light.SetMobility(ComponentMobility::Movable);
            // 이동하는 보조광의 그림자로 주광의 접지 그림자나 아틀라스 예산을 바꾸지 않는다.
            if (auto shadows = light.SetCastShadows(false); !shadows) {
                return shadows;
            }

            if (auto units = light.SetIntensityUnits(LightUnits::Candelas); !units) {
                return units;
            }

            if (auto radius = light.SetAttenuationRadius(accent.radius); !radius) {
                return radius;
            }

            if (auto cone = light.SetOuterConeAngle(accent.outerConeDegrees); !cone) {
                return cone;
            }

            constexpr float innerConeFraction = 0.45f;
            if (auto cone = light.SetInnerConeAngle(accent.outerConeDegrees * innerConeFraction);
                !cone) {
                return cone;
            }

            return ApplyAtriumAccent(light, accent, scene, 0.0);
        });
    if (!configured) {
        (void)world.DestroyActor(actor.Value());
        return Result<ObjectHandle>::Failure(configured.Error());
    }

    auto finished = world.FinishSpawning(actor.Value());
    return finished ? Result<ObjectHandle>::Success(root.Value())
                    : Result<ObjectHandle>::Failure(finished.Error());
}

class SandboxPreviewActor final : public Actor {
    ROCKS_NATIVE_TYPE(SandboxPreviewActor, Actor, 0x6a963710d18e4ca3ull, 0xacbee5d38b39971full)

public:
    explicit SandboxPreviewActor(Allocator& allocator) noexcept : Actor(allocator) {
        PrimaryTick().tick = true;
    }

    void Configure(ObjectHandle mesh, AssetId idle, AssetId walk, ObjectHandle fill,
                   const Transform& at, const Transform& scene,
                   const ObjectHandle (&accents)[AtriumAccentCount]) noexcept {
        mesh_ = mesh;
        at_ = at;
        scene_ = scene;
        idle_ = idle;
        walk_ = walk;
        fill_ = fill;
        for (usize index = 0; index < AtriumAccentCount; ++index) {
            accents_[index] = accents[index];
        }
    }

    void OnTick(const TickContext& context) noexcept override {
        time_ = math::Fmod(time_ + context.deltaSeconds, AtriumPreviewSeconds);
        if (!fill_.IsNull()) {
            // 카메라가 캐릭터를 돌아볼 때 보조광을 올리고 출발 구도로 갈 때 낮춘다.
            const double emphasis =
                math::SmoothStep(4.5, 9.0, time_) - math::SmoothStep(24.5, 29.0, time_);
            (void)GetWorld().With<DirectionalLightComponent>(
                fill_, [emphasis](DirectionalLightComponent& light) noexcept {
                    constexpr float extraFillLux = 2.2f;
                    return light.SetIntensity(AtriumFillLux +
                                              extraFillLux * static_cast<float>(emphasis));
                });
        }

        for (usize index = 0; index < AtriumAccentCount && !accents_[index].IsNull(); ++index) {
            (void)GetWorld().With<SpotLightComponent>(
                accents_[index], [this, index](SpotLightComponent& light) noexcept {
                    return ApplyAtriumAccent(light, AtriumAccents[index], scene_, time_);
                });
        }

        if (walk_.IsNull()) {
            return;
        }

        // 회랑에서 앞쪽으로 두 걸음 이동하고 잠시 멈춘 뒤 같은 자리에 돌아온다.
        constexpr double legSeconds = 1.3;
        constexpr double firstStep = 8.1;
        constexpr double returnStep = 24.1;
        constexpr double turnSeconds = 1.35;
        constexpr double stepDistance = 85.0;
        constexpr double facingOffset = 27.0;
        constexpr float blendSeconds = 0.4f;
        const double outward = math::Clamp((time_ - firstStep) / legSeconds, 0.0, 1.0);
        const double inward = math::Clamp((time_ - returnStep) / legSeconds, 0.0, 1.0);
        const bool walking = (outward > 0 && outward < 1) || (inward > 0 && inward < 1);
        const double turnaround =
            math::SmoothStep(returnStep - turnSeconds, returnStep, time_) -
            math::SmoothStep(returnStep + legSeconds, returnStep + legSeconds + turnSeconds, time_);
        const double align = math::SmoothStep(firstStep - turnSeconds, firstStep, time_) -
                             math::SmoothStep(returnStep + legSeconds + turnSeconds,
                                              returnStep + legSeconds + 2 * turnSeconds, time_);
        Transform pose = at_;
        pose.translation.x -=
            (math::SmoothStep(0.0, 1.0, outward) - math::SmoothStep(0.0, 1.0, inward)) *
            stepDistance;
        pose.rotation =
            Rotator<double>(0.0, facingOffset * align + 180.0 * turnaround, 0.0).ToQuaternion() *
            at_.rotation;

        (void)GetWorld().With<SkeletalMeshComponent>(
            mesh_, [&](SkeletalMeshComponent& component) noexcept {
                if (walking != walking_) {
                    SystemAllocator allocator;
                    SoftObjectRef<AnimationAsset> clip(allocator);
                    clip.asset = walking ? walk_ : idle_;
                    if (auto started = component.PlayAnimation(clip, !walking, blendSeconds);
                        !started) {
                        return started;
                    }

                    walking_ = walking;
                }

                return component.SetRelativeTransform(pose);
            });
    }

private:
    ObjectHandle mesh_;
    ObjectHandle fill_;
    ObjectHandle accents_[AtriumAccentCount]{};
    AssetId idle_;
    AssetId walk_;
    Transform at_;
    Transform scene_;
    double time_ = 0;
    bool walking_ = false;
};

Result<ObjectHandle> SpawnPreviewFill(World& world, const Rotator<double>& direction,
                                      float illuminanceLux) noexcept {
    Transform at = Transform::Identity();
    at.rotation = direction.ToQuaternion();
    auto actor = world.SpawnActorDeferred<DirectionalLight>(SpawnParams::At(at));
    if (!actor) {
        return actor;
    }

    auto root = world.With<DirectionalLight>(actor.Value(), [](DirectionalLight& light) noexcept {
        return light.LightComponentHandle();
    });
    if (!root) {
        (void)world.DestroyActor(actor.Value());
        return root;
    }

    auto configured = world.With<DirectionalLightComponent>(
        root.Value(), [illuminanceLux](DirectionalLightComponent& light) noexcept {
            light.SetMobility(ComponentMobility::Movable);
            if (auto shadows = light.SetCastShadows(false); !shadows) {
                return shadows;
            }

            if (auto atmosphere = light.SetAtmosphereSunLight(false); !atmosphere) {
                return atmosphere;
            }

            return light.SetIntensity(illuminanceLux);
        });
    if (!configured) {
        (void)world.DestroyActor(actor.Value());
        return Result<ObjectHandle>::Failure(configured.Error());
    }

    auto finished = world.FinishSpawning(actor.Value());
    return finished ? Result<ObjectHandle>::Success(root.Value())
                    : Result<ObjectHandle>::Failure(finished.Error());
}

Result<void> SpawnAnimatedMesh(World& world, AssetId mesh, AssetId clip, AssetId walk,
                               const Transform& at, const Transform& scene, bool lightScene,
                               bool colorLighting, float animationStartSeconds,
                               ObjectHandle& spawned) noexcept {
    auto actor = world.SpawnActorDeferred<SkeletalMeshActor>(SpawnParams::At(at));
    if (!actor) {
        return Result<void>::Failure(actor.Error());
    }

    auto root = world.With<SkeletalMeshActor>(actor.Value(), [](SkeletalMeshActor& value) noexcept {
        return value.SkeletalMeshComponentHandle();
    });
    if (!root) {
        (void)world.DestroyActor(actor.Value());
        return Result<void>::Failure(root.Error());
    }

    auto configured = world.With<SkeletalMeshComponent>(
        root.Value(), [&](SkeletalMeshComponent& component) noexcept {
            SystemAllocator allocator;
            SoftObjectRef<SkinnedAsset> meshRef(allocator);
            meshRef.asset = mesh;
            SoftObjectRef<AnimationAsset> animationRef(allocator);
            animationRef.asset = clip;
            if (auto set = component.SetSkinnedAsset(meshRef); !set) {
                return set;
            }

            component.SetCastShadow(true);
            component.SetAnimationMode(AnimationMode::AnimationSingleNode);
            component.SetInitialLooping(true);
            component.SetInitialPlaying(true);
            if (auto positioned = component.SetInitialPosition(animationStartSeconds);
                !positioned) {
                return positioned;
            }

            return component.SetAnimationToPlay(animationRef);
        });
    if (!configured) {
        (void)world.DestroyActor(actor.Value());
        return configured;
    }

    auto finished = world.FinishSpawning(actor.Value());
    if (!finished) {
        return finished;
    }

    spawned = root.Value();
    if (walk.IsNull() && !lightScene) {
        return Result<void>::Success();
    }

    ObjectHandle fill;
    if (lightScene) {
        auto light = SpawnPreviewFill(world, Rotator<double>(-17.0, -9.0, 0.0), AtriumFillLux);
        if (!light) {
            return Result<void>::Failure(light.Error());
        }

        fill = light.Value();
    }

    ObjectHandle accents[AtriumAccentCount]{};
    if (lightScene && colorLighting) {
        // 카메라가 반대쪽을 볼 때도 벽과 아치의 질감이 보이도록 낮은 각도의 중성광을 둔다.
        constexpr float reverseFillLux = 5.8f;
        auto reverseFill =
            SpawnPreviewFill(world, Rotator<double>(-13.0, -148.0, 0.0), reverseFillLux);
        if (!reverseFill) {
            return Result<void>::Failure(reverseFill.Error());
        }

        for (usize index = 0; index < AtriumAccentCount; ++index) {
            auto light = SpawnAtriumAccent(world, scene, AtriumAccents[index]);
            if (!light) {
                return Result<void>::Failure(light.Error());
            }

            accents[index] = light.Value();
        }
    }

    auto motion = world.SpawnActor<SandboxPreviewActor>();
    if (!motion) {
        return Result<void>::Failure(motion.Error());
    }

    return world.With<SandboxPreviewActor>(
        motion.Value(), [&](SandboxPreviewActor& preview) noexcept {
            preview.Configure(root.Value(), clip, walk, fill, at, scene, accents);
        });
}

// 회랑의 시험용 점·스폿 광원 대신 캐릭터 발밑을 지나가는 그림자 방향을 잡는다.
Result<void> SpawnAtriumKey(World& world, const Vec3d& focus) noexcept {
    Transform at = Transform::Identity();
    at.translation = focus + Vec3d(131.0, 136.0, 241.0);
    auto actor = world.SpawnActorDeferred<SpotLight>(SpawnParams::At(at));
    if (!actor) {
        return Result<void>::Failure(actor.Error());
    }

    auto root = world.With<SpotLight>(
        actor.Value(), [](SpotLight& light) noexcept { return light.LightComponentHandle(); });
    if (!root) {
        (void)world.DestroyActor(actor.Value());
        return Result<void>::Failure(root.Error());
    }

    auto configured = world.With<SpotLightComponent>(
        root.Value(), [](SpotLightComponent& light) noexcept -> Result<void> {
            constexpr float radius = 465.0f;
            constexpr float innerCone = 28.0f;
            constexpr float outerCone = 43.0f;
            light.SetMobility(ComponentMobility::Movable);
            if (auto aimed =
                    light.SetRelativeRotation(Rotator<double>(-44.0, -142.0, 0.0).ToQuaternion());
                !aimed) {
                return aimed;
            }

            if (auto unit = light.SetIntensityUnits(LightUnits::Candelas); !unit) {
                return unit;
            }

            if (auto limited = light.SetAttenuationRadius(radius); !limited) {
                return limited;
            }

            if (auto feathered = light.SetOuterConeAngle(outerCone); !feathered) {
                return feathered;
            }

            if (auto core = light.SetInnerConeAngle(innerCone); !core) {
                return core;
            }

            // 캐릭터와 바닥 사이의 짧은 거리에서도 그림자가 떨어져 보이지 않게 한다.
            constexpr float shadowBias = 0.12f;
            if (auto bias = light.SetShadowBias(shadowBias); !bias) {
                return bias;
            }

            return light.SetIntensity(AtriumKeyCandelas);
        });
    if (!configured) {
        (void)world.DestroyActor(actor.Value());
        return configured;
    }

    return world.FinishSpawning(actor.Value());
}

// 광원 액터 하나를 둔다(Renderer 24.3절 RS1b — 광원 컴포넌트의 Render 상태가 장면에 넣는다).
template <class T>
Result<void> SpawnLight(World& world, const Vec3d& location,
                        const Rotator<double>& rotation) noexcept {
    Transform at = Transform::Identity();
    at.translation = location;
    at.rotation = rotation.ToQuaternion();
    auto spawned = world.SpawnActorDeferred<T>(SpawnParams::At(at));
    if (!spawned) {
        return Result<void>::Failure(spawned.Error());
    }

    // 광원 Actor 기본은 Stationary다(UE). 정적 조명 bake가 없는 시험 장면이라 Movable로 둔다 —
    // Stationary directional은 동적 CSM이 없다(Renderer 26.2절, UE Stationary는 bake 그림자).
    ObjectHandle root;
    if (auto found = world.With<Actor>(
            spawned.Value(), [&root](Actor& actor) noexcept { root = actor.RootComponent(); });
        !found) {
        return Result<void>::Failure(found.Error());
    }

    if (auto moved =
            world.With<SceneComponent>(root,
                                       [](SceneComponent& component) noexcept {
                                           component.SetMobility(ComponentMobility::Movable);
                                       });
        !moved) {
        return Result<void>::Failure(moved.Error());
    }

    return world.FinishSpawning(spawned.Value());
}

Result<void> SpawnSandboxFog(World& world, bool atrium, double floorHeight) noexcept {
    Transform at = Transform::Identity();
    if (atrium) {
        at.translation.z = floorHeight;
    }

    auto actor = world.SpawnActorDeferred<HeightFog>(SpawnParams::At(at));
    if (!actor) {
        return Result<void>::Failure(actor.Error());
    }

    if (atrium) {
        auto root = world.With<HeightFog>(
            actor.Value(), [](HeightFog& fog) noexcept { return fog.HeightFogComponentHandle(); });
        if (!root) {
            (void)world.DestroyActor(actor.Value());
            return Result<void>::Failure(root.Error());
        }

        auto configured =
            world.With<HeightFogComponent>(root.Value(), [](HeightFogComponent& fog) noexcept {
                HeightFogSettings settings = fog.Settings();
                settings.fogDensity = 0.82f;
                settings.fogHeightFalloff = 0.68f;
                settings.secondFogData.fogDensity = 0.22f;
                settings.secondFogData.fogHeightFalloff = 1.8f;
                settings.fogInscatteringLuminance = LinearColor(0.34f, 0.43f, 0.55f);
                settings.fogMaxOpacity = 0.24f;
                // 가까운 인물과 석재를 살리고, 긴 회랑에 걸쳐 농도가 차오르게 한다.
                settings.startDistance = 160.0f;
                return fog.SetSettings(settings);
            });
        if (!configured) {
            (void)world.DestroyActor(actor.Value());
            return configured;
        }
    }

    return world.FinishSpawning(actor.Value());
}

Result<void> SpawnSponzaReflections(World& world, const Transform& scene) noexcept {
    // 상자 투영은 낮은 시점의 바닥 반사가 회랑의 진행 방향과 맞도록 한다.
    constexpr double probePositions[] = {-910.0, 0.0, 900.0};
    constexpr double probeHeight = 145.0;
    constexpr double aisleCenter = -35.0;
    const Vec3d probeHalfSize(460.0, 230.0, 440.0);
    constexpr double aisleYawDegrees = 90.0;
    for (const double position : probePositions) {
        Transform at = Transform::Identity();
        at.translation = SponzaPoint(scene, {position, probeHeight, aisleCenter});
        at.rotation = scene.rotation * Rotator<double>(0.0, aisleYawDegrees, 0.0).ToQuaternion();
        auto actor = world.SpawnActorDeferred<BoxReflectionCapture>(SpawnParams::At(at));
        if (!actor) {
            return Result<void>::Failure(actor.Error());
        }

        auto root = world.With<BoxReflectionCapture>(actor.Value(),
                                                     [](BoxReflectionCapture& capture) noexcept {
                                                         return capture.CaptureComponentHandle();
                                                     });
        if (!root) {
            (void)world.DestroyActor(actor.Value());
            return Result<void>::Failure(root.Error());
        }

        auto configured = world.With<BoxReflectionCaptureComponent>(
            root.Value(), [&probeHalfSize](BoxReflectionCaptureComponent& capture) noexcept {
                if (auto sized = capture.SetRelativeScale(probeHalfSize); !sized) {
                    return sized;
                }

                constexpr float edgeBlendDistance = 65.0f;
                if (auto transition = capture.SetBoxTransitionDistance(edgeBlendDistance);
                    !transition) {
                    return transition;
                }

                constexpr float captureBrightness = 2.2f;
                return capture.SetBrightness(captureBrightness);
            });
        if (!configured) {
            (void)world.DestroyActor(actor.Value());
            return configured;
        }

        if (auto finished = world.FinishSpawning(actor.Value()); !finished) {
            return finished;
        }
    }

    return Result<void>::Success();
}

// 기본 맵: 원점의 PlayerStart 하나와 카메라(+X를 본다) 앞 정적 메시 둘(DefaultLit cube·DefaultLit
// 바닥 plane), 광원 셋(Movable — 동적 그림자)(RS1e 24.5절 — 위에서 비스듬히 내리쬐는
// directional(pitch −46°, yaw 25°), cube 왼쪽 앞 point, 오른쪽 위에서 cube를 비추는 spot). 기본
// 세기·색이다(UE 기본값 — directional 10 lux, point 5000 Unitless, spot 같은 값·바깥 44°). 원점에
// height fog와 sky atmosphere(Renderer 28.6절 RS5e — 컴포넌트 기본 값, directional이 대기 해)와
// real-time capture sky light(30.2절 RS7a2)를 둔다.
Result<void> PopulateMain(World& world, void* context) noexcept {
    auto& game = *static_cast<SandboxGame*>(context);
    const bool atrium =
        game.previewColorLighting && !game.previewScene.IsNull() && !game.previewAnimation.IsNull();
    auto start = world.SpawnActor<PlayerStart>(SpawnParams::At(Transform::Identity()));
    if (!start) {
        return Result<void>::Failure(start.Error());
    }

    if (auto fog = SpawnSandboxFog(world, atrium, game.previewPlacement.translation.z); !fog) {
        return fog;
    }

    if (auto sky = world.SpawnActor<SkyAtmosphere>(SpawnParams::At(Transform::Identity())); !sky) {
        return Result<void>::Failure(sky.Error());
    }

    // sky light(Renderer 30.2절 RS7a2 — UE 기본 구성: real-time capture, 컴포넌트 기본
    // Stationary)다.
    auto skyLight = world.SpawnActorDeferred<SkyLight>(SpawnParams::At(Transform::Identity()));
    if (!skyLight) {
        return Result<void>::Failure(skyLight.Error());
    }

    ObjectHandle skyRoot;
    if (auto found = world.With<Actor>(
            skyLight.Value(),
            [&skyRoot](Actor& actor) noexcept { skyRoot = actor.RootComponent(); });
        !found) {
        return Result<void>::Failure(found.Error());
    }

    Result<void> realTime = Result<void>::Success();
    if (auto set = world.With<SkyLightComponent>(
            skyRoot,
            [&realTime, atrium](SkyLightComponent& component) noexcept {
                realTime = component.SetRealTimeCapture(true);
                if (realTime && atrium) {
                    constexpr float atriumSkyIntensity = 1.4f;
                    realTime = component.SetIntensity(atriumSkyIntensity);
                }
            });
        !set || !realTime) {
        return Result<void>::Failure(!set ? set.Error() : realTime.Error());
    }

    if (auto finished = world.FinishSpawning(skyLight.Value()); !finished) {
        return finished;
    }

    constexpr double MeshDistance = 400.0;
    // 반사 capture 위치(카메라 앞 cm, 바닥 위 높이 cm — 30.3절 RS7b4)다.
    constexpr double SandboxReflectionCaptureDistance = 200.0;
    constexpr double SandboxReflectionCaptureHeight = 40.0;
    // 바닥은 cube 아래(cube −50 cm)에 두되 100 cm 격자 경계는 피한다(경계 위면 격자 parity가
    // 부동소수 오차로 뒤집혀 줄이 생긴다).
    constexpr double FloorHeight = -60.0;
    constexpr double FloorScale = 6.0;
    Transform cube = Transform::Identity();
    cube.translation = Vec3d(MeshDistance, 0.0, 0.0);
    Transform floor = Transform::Identity();
    floor.translation = Vec3d(MeshDistance, 0.0, FloorHeight);
    floor.scale = Vec3d(FloorScale, FloorScale, 1.0);
    const AssetId preview = game.previewMesh;
    game.previewCharacter = {};
    auto spawned =
        game.previewAnimation.IsNull()
            ? SpawnMesh(world, preview.IsNull() ? SandboxCubeMesh : preview,
                        preview.IsNull() ? cube : game.previewPlacement,
                        preview.IsNull() ? SandboxLitMaterial : AssetId{})
            : SpawnAnimatedMesh(world, preview, game.previewAnimation, game.previewWalk,
                                game.previewPlacement, game.previewScenePlacement,
                                !game.previewScene.IsNull(), atrium, 0.0f, game.previewCharacter);
    if (!spawned) {
        return spawned;
    }

    for (usize index = 0; index < game.previewCompanions.Size(); ++index) {
        const PreviewCompanion& companion = game.previewCompanions[index];
        ObjectHandle& skinned = game.previewCompanionMeshes[index];
        skinned = {};
        auto member = companion.animation.IsNull()
                          ? SpawnMesh(world, companion.mesh, companion.placement)
                          : SpawnAnimatedMesh(world, companion.mesh, companion.animation, {},
                                              companion.placement, {}, false, false,
                                              companion.animationStartSeconds, skinned);
        if (!member) {
            return member;
        }
    }

    // 바닥도 DefaultLit이라 광원과 그림자를 받는다(RS3 — 엔진 기본 머티리얼 바닥은 조명을 받지
    // 않는다).
    auto ground = game.previewScene.IsNull()
                      ? SpawnMesh(world, SandboxPlaneMesh, floor, SandboxLitMaterial)
                      : SpawnMesh(world, game.previewScene, game.previewScenePlacement);
    if (!ground) {
        return ground;
    }

    if (atrium) {
        if (auto reflections = SpawnSponzaReflections(world, game.previewScenePlacement);
            !reflections) {
            return reflections;
        }
    } else {
        // 기본 장면에서는 cube와 카메라 사이의 캡처가 장면 전체를 비춘다.
        Transform capture = Transform::Identity();
        capture.translation =
            Vec3d(SandboxReflectionCaptureDistance, 0.0, SandboxReflectionCaptureHeight);
        if (auto spawned = world.SpawnActor<SphereReflectionCapture>(SpawnParams::At(capture));
            !spawned) {
            return Result<void>::Failure(spawned.Error());
        }
    }

    // directional: 액터 기본 pitch −46°(UE ADirectionalLight)에 스폰 yaw 25°만 더한다(스폰
    // transform은 루트 상대 회전과 합쳐진다 — world = RootRelative × Spawn).
    if (auto spawned = SpawnLight<DirectionalLight>(world, Vec3d(0.0, 0.0, 300.0),
                                                    Rotator<double>(0.0, 25.0, 0.0));
        !spawned) {
        return spawned;
    }

    if (!game.previewScene.IsNull() && !game.previewAnimation.IsNull()) {
        return SpawnAtriumKey(world, game.previewPlacement.translation);
    }

    if (auto spawned = SpawnLight<PointLight>(world, Vec3d(300.0, -150.0, 80.0), Rotator<double>());
        !spawned) {
        return spawned;
    }

    // spot: cube를 향한다((150, −150, −150) 방향 — yaw −45°, pitch −35.26°).
    return SpawnLight<SpotLight>(world, Vec3d(250.0, 150.0, 150.0),
                                 Rotator<double>(-35.26, -45.0, 0.0));
}

} // namespace

SandboxGame::SandboxGame(AssetId mesh, const Transform& placement, AssetId animation, AssetId scene,
                         const Transform& scenePlacement, AssetId walk) noexcept
    : previewMesh(mesh), previewAnimation(animation), previewWalk(walk),
      previewPlacement(placement), previewScene(scene), previewScenePlacement(scenePlacement) {
    worldSubsystems[0] = rocks::PhysicsWorldSubsystem::Type();
    worldSubsystems[1] = rocks::AudioWorldSubsystem::Type();
    worldSubsystems[2] = rocks::ComponentAssetLoader::Type();
    worldSubsystems[3] = rocks::BodyMaterialResolverSubsystem::Type();
    // 게임 월드 렌더 장면(Docs/Design/Renderer 23.7절 RS0b4d — 호스트가 연결을 붙이면 정적 메시를
    // 그린다).
    worldSubsystems[4] = rocks::RenderSceneSubsystem::Type();
    config.worldSubsystems = rocks::Span<const rocks::WorldSubsystemType>(worldSubsystems);
    config.defaultDirectorType = ObjectTypeIdOf<SandboxDirector>();
    config.defaultMap.name = "Main";
    config.defaultMap.populate = &PopulateMain;
    config.defaultMap.populateContext = this;
}

void SandboxGame::UpdatePreviewAnimations(World& world, const Vec3d& focus) noexcept {
    constexpr double fullRateDistance = 175.0;
    const auto update = [&](ObjectHandle handle, const Vec3d& location) noexcept {
        if (handle.IsNull()) {
            return;
        }

        const bool nearby =
            (location - focus).LengthSquared() <= fullRateDistance * fullRateDistance;
        (void)world.With<SkeletalMeshComponent>(handle,
                                                [&](SkeletalMeshComponent& component) noexcept {
                                                    component.SetNoSkeletonUpdate(!nearby);
                                                });
    };

    update(previewCharacter, previewPlacement.translation);
    for (usize index = 0; index < previewCompanions.Size(); ++index) {
        update(previewCompanionMeshes[index], previewCompanions[index].placement.translation);
    }
}

Result<void> RegisterSandboxTypes(TypeRegistry& types) noexcept {
    // 등록 토큰은 버린다(Engine은 종료 때 Unregister하지 않는다 — EngineConfig::registerTypes).
    auto pawn = RegisterNativeClass<SandboxPawn>(types);
    if (!pawn) {
        return Result<void>::Failure(pawn.Error());
    }

    auto preview = RegisterNativeClass<SandboxPreviewActor>(types);
    if (!preview) {
        return Result<void>::Failure(preview.Error());
    }

    auto director = RegisterNativeClass<SandboxDirector>(types);
    return director ? Result<void>::Success() : Result<void>::Failure(director.Error());
}

} // namespace sandbox

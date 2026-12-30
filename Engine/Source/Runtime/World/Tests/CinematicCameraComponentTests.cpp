#include <Base/InitializerList.h>
#include <Config/Tests/ConfigTestSupport.h>
#include <Core/Diagnostics/LogSystem.h>
#include <Core/Diagnostics/RuntimeLogSink.h>
#include <Core/Math/InterpTo.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <Platform/PlatformMath.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/Camera/CameraComponent.generated.h>
#include <World/Camera/CinematicCameraComponent.generated.h>
#include <World/Camera/CinematicCameraComponent.h>
#include <World/Camera/Lens/CinematicCameraSettings.generated.h>
#include <World/Camera/Lens/CinematicCameraSettings.h>
#include <World/Camera/Lens/CinematicLens.h>
#include <World/Component.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>
#include <string.h>

// 시네마틱 카메라 Component 시험이다(Docs/Design/EngineRuntime 37.13.4절 — CM15b): 생성 값,
// setter 검사·되쓰기, SetFieldOfView 재정의, OnAwake 되쓰기, GetCameraView(시야·종횡비·오프셋·
// near clip·초점·추적·보간·camera cut·control rotation), 잘못된 저장값, 프리셋.
namespace rocks {

// 잘못된 저장값(리플렉션 로드·편집기 쓰기 대신)을 넣는다.
struct CinematicCameraComponentTestAccess {
    static void SetSensorHeight(CinematicCameraComponent& camera, double height) noexcept {
        camera.filmback_.sensorHeight = height;
    }

    static void SetFocalLength(CinematicCameraComponent& camera, double focalLength) noexcept {
        camera.currentFocalLength_ = focalLength;
    }
};

} // namespace rocks

using namespace rocks;
namespace world_cinematic_camera_component_tests_file {

using rocks::test::config::ConfigFixture;

namespace {

constexpr double Tolerance = 1.0e-9;
constexpr double Step = 1.0 / 60.0;

constexpr const char* PresetLayer = R"({ "CinematicCamera": {
  "filmbackPresets": [
    { "name": "Test Film", "filmbackSettings": { "sensorWidth": 36, "sensorHeight": 24 } },
    { "name": "Digital", "filmbackSettings": { "sensorWidth": 23.76, "sensorHeight": 13.365 } } ],
  "lensPresets": [
    { "name": "12mm Prime", "lensSettings": { "minFocalLength": 12, "maxFocalLength": 12,
      "minFStop": 2.8, "maxFStop": 22, "diaphragmBladeCount": 7 } } ],
  "cropPresets": [ { "name": "2.39", "cropSettings": { "aspectRatio": 2.39 } } ],
  "defaultFilmbackPreset": "Test Film",
  "defaultLensPresetName": "12mm Prime",
  "defaultCropPresetName": "Missing Crop",
  "defaultLensFocalLength": 50,
  "defaultLensFStop": 4 } })";

bool Near(double a, double b, double tolerance = Tolerance) noexcept {
    return math::Abs(a - b) <= tolerance;
}

double FovOf(double size, double focalLength) noexcept {
    return math::RadiansToDegrees(2.0 * math::Atan(size / (2.0 * focalLength)));
}

bool Contains(StringView text, const char* needle) noexcept {
    const usize needleBytes = strlen(needle);
    for (usize start = 0; start + needleBytes <= text.ByteCount(); ++start) {
        if (memcmp(text.Data() + start, needle, needleBytes) == 0) {
            return true;
        }
    }

    return false;
}

// 시네마틱 카메라 Error·Warning 수다.
class CinematicLogCounter final : public RuntimeLogSink {
public:
    Result<void> Write(const LogEvent& event) noexcept override {
        if (!Contains(event.message, "Cinematic camera")) {
            return Result<void>::Success();
        }

        if (event.level == LogLevel::Error) {
            ++errors;
        } else if (event.level == LogLevel::Warning) {
            ++warnings;
        }

        return Result<void>::Success();
    }

    uint32 errors = 0;
    uint32 warnings = 0;
};

class LensTestActor final : public Actor {
    ROCKS_NATIVE_TYPE(LensTestActor, Actor, 0x5c1e8a47d93b2f60ull, 0x8e4d27b1a6c90f53ull)

public:
    explicit LensTestActor(Allocator& allocator) noexcept : Actor(allocator) {
    }
};

struct Fixture {
    explicit Fixture(bool withSettings = false) noexcept
        : types(allocator), modules(types, allocator) {
        registered = RegisterWorldTypes(modules).IsOk() && RegisterActor();
        if (withSettings) {
            registered = registered && RegisterWorldTypes(settings.registration).IsOk() &&
                         settings.Context().RegisterSettings<CinematicCameraSettings>().IsOk() &&
                         settings.Context()
                             .AddLayerText(config::ConfigLayer::Engine, "Engine.json5", "Engine",
                                           "<engine>", StringView(PresetLayer))
                             .IsOk() &&
                         settings.Context().Sync().IsOk();
        }

        WorldDesc desc;
        desc.name = "Cinematic";
        desc.context = {0x43494e45ull, 1};
        desc.timeStep = {Step, 0.25, 8};
        desc.settings = withSettings ? &settings.Context() : nullptr;
        auto created = UniquePtr<World>::TryMake(allocator, allocator, types, desc);
        if (created) {
            world = Move(created.Value());
        }

        registered = registered && world && world->Initialize().IsOk();
    }

    ~Fixture() {
        if (world) {
            CHECK(world->Shutdown());
        }

        world.Reset();
        if (token) {
            CHECK(types.Unregister(*token).IsOk());
        }

        CHECK(modules.Unregister().IsOk());
    }

    bool RegisterActor() noexcept {
        auto registeredToken = RegisterNativeClass<LensTestActor>(types);
        if (!registeredToken) {
            return false;
        }

        token = registeredToken.Value();
        return true;
    }

    // root SceneComponent(위치 location, 회전 rotation)가 있는 Actor다.
    ObjectHandle SpawnRooted(const Vec3d& location, const Rotator<double>& rotation = {}) noexcept {
        auto actor = world->SpawnActor<LensTestActor>();
        if (!actor) {
            return {};
        }

        auto root = world->AddComponent<SceneComponent>(actor.Value());
        if (!root) {
            return {};
        }

        auto placed =
            world->With<SceneComponent>(root.Value(), [&](SceneComponent& scene) noexcept {
                Transform transform;
                transform.translation = location;
                transform.rotation = rotation.ToQuaternion();
                return scene.SetRelativeTransform(transform);
            });
        auto rooted = world->With<Actor>(actor.Value(), [&](Actor& value) noexcept {
            return value.SetRootComponent(root.Value());
        });
        return placed && rooted ? actor.Value() : ObjectHandle{};
    }

    // owner Actor에 붙인 시네마틱 카메라다(owner root에 붙인다).
    ObjectHandle AddCamera(ObjectHandle owner) noexcept {
        auto camera = world->AddComponent<CinematicCameraComponent>(owner);
        if (!camera) {
            return {};
        }

        auto root =
            world->With<Actor>(owner, [](Actor& value) noexcept { return value.RootComponent(); });
        if (root && !root.Value().IsNull()) {
            auto attached = world->With<CinematicCameraComponent>(
                camera.Value(), [&](CinematicCameraComponent& value) noexcept {
                    return value.AttachTo(root.Value());
                });
            if (!attached) {
                return {};
            }
        }

        return camera.Value();
    }

    template <class F>
    auto With(ObjectHandle camera, F&& function) noexcept {
        return world->With<CinematicCameraComponent>(camera, Forward<F>(function));
    }

    CameraViewInfo View(ObjectHandle camera, double deltaSeconds = Step,
                        const CameraViewInfo& input = {}) noexcept {
        auto view = With(camera, [&](CinematicCameraComponent& value) noexcept {
            CameraViewInfo info = input;
            value.GetCameraView(deltaSeconds, info);
            return info;
        });
        CHECK(view);
        return view ? view.Value() : CameraViewInfo{};
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    ConfigFixture settings;
    UniquePtr<World> world;
    Optional<TypeRegistrationToken> token;
    bool registered = false;
};

// 16:9 Digital Film·Universal Zoom·35 mm·f/2.8 (코드 기본값)의 시야각이다.
constexpr double DefaultWidth = CinematicCameraComponent::DefaultSensorWidth;
constexpr double DefaultHeight = CinematicCameraComponent::DefaultSensorHeight;

} // namespace

// 37.13.2절: 생성 값(코드 기본 프리셋·constrain 참·near clip 10·노출 Enabled).
TEST(CinematicCamera_Defaults) {
    Fixture fixture;
    REQUIRE(fixture.registered);
    const ObjectHandle owner = fixture.SpawnRooted(Vec3d());
    const ObjectHandle camera = fixture.AddCamera(owner);
    REQUIRE(!camera.IsNull());
    CHECK(fixture.With(camera, [](CinematicCameraComponent& value) noexcept {
        CHECK(value.Filmback().sensorWidth == DefaultWidth);
        CHECK(value.Filmback().sensorHeight == DefaultHeight);
        CHECK(value.LensSettings().minFocalLength == 4.0);
        CHECK(value.LensSettings().maxFocalLength == 1000.0);
        CHECK(value.LensSettings().minFStop == 1.2 && value.LensSettings().maxFStop == 22.0);
        CHECK(value.LensSettings().diaphragmBladeCount == 7);
        CHECK(value.LensSettings().minimumFocusDistance == 15.0);
        CHECK(value.LensSettings().squeezeFactor == 1.0);
        CHECK(value.CropSettings().aspectRatio == 0.0);
        CHECK(value.CurrentFocalLength() == 35.0 && value.CurrentAperture() == 2.8);
        CHECK(value.ExposureMethod() == CameraExposureMethod::Enabled);
        CHECK(!value.OverridesCustomNearClippingPlane());
        CHECK(value.CustomNearClippingPlane() == 10.0);
        CHECK(value.ConstrainsAspectRatio());
        CHECK(value.CurrentFocusDistance() == 0.0);
        CHECK(Near(value.HorizontalFieldOfView(), FovOf(DefaultWidth, 35.0)));
        CHECK(Near(value.VerticalFieldOfView(), FovOf(DefaultHeight, 35.0)));
        CHECK(Near(value.LensAspectRatio(), DefaultWidth / DefaultHeight));
        // 설정 문맥이 없으면 프리셋은 WrongContext·이름은 빈 뷰다.
        CHECK(value.SetLensPresetByName("12mm Prime").Error() == ErrorCode::WrongContext);
        CHECK(value.ApplyDefaultPresets().Error() == ErrorCode::WrongContext);
        CHECK(value.FilmbackPresetName().IsEmpty());
        CHECK(value.CurrentFocalLength() == 35.0);
    }));
}

// 37.13.3절: setter 검사(바꾸는 칸만)와 되쓰기, SetFieldOfView 재정의, near clip.
TEST(CinematicCamera_SettersValidateAndClamp) {
    Fixture fixture;
    REQUIRE(fixture.registered);
    const ObjectHandle camera = fixture.AddCamera(fixture.SpawnRooted(Vec3d()));
    REQUIRE(!camera.IsNull());
    CHECK(fixture.With(camera, [](CinematicCameraComponent& value) noexcept {
        const double nan = platform::PlatformMath::QuietNaN<double>();
        CameraFilmbackSettings badFilm;
        badFilm.sensorHeight = 0.0;
        CHECK(value.SetFilmback(badFilm).Error() == ErrorCode::InvalidArgument);
        CHECK(value.Filmback().sensorHeight == DefaultHeight);
        CameraLensSettings badLens = value.LensSettings();
        badLens.squeezeFactor = 3.0;
        CHECK(value.SetLensSettings(badLens).Error() == ErrorCode::InvalidArgument);
        CameraFocusSettings badFocus;
        badFocus.focusOffset = nan;
        CHECK(value.SetFocusSettings(badFocus).Error() == ErrorCode::InvalidArgument);
        PlateCropSettings badCrop;
        badCrop.aspectRatio = -1.0;
        CHECK(value.SetCropSettings(badCrop).Error() == ErrorCode::InvalidArgument);
        CHECK(value.SetCurrentFocalLength(nan).Error() == ErrorCode::InvalidArgument);
        CHECK(value.SetCurrentAperture(nan).Error() == ErrorCode::InvalidArgument);
        CHECK(value.SetCustomNearClippingPlane(0.0).Error() == ErrorCode::InvalidArgument);
        CHECK(value.CustomNearClippingPlane() == 10.0);
        CHECK(value.SetCustomNearClippingPlane(2.5));
        CHECK(value.CustomNearClippingPlane() == 2.5);

        // 되쓰기: 초점 거리·조리개를 렌즈 범위로 자른다.
        CHECK(value.SetCurrentFocalLength(5000.0));
        CHECK(value.CurrentFocalLength() == 1000.0);
        CHECK(value.SetCurrentAperture(0.5));
        CHECK(value.CurrentAperture() == 1.2);
        CHECK(value.SetCurrentFocalLength(35.0));

        // 렌즈를 12 mm 단렌즈로 좁히면 35 → 12, 최소 초점 거리가 커지면 수동 초점이 올라간다.
        CameraLensSettings prime = value.LensSettings();
        prime.minFocalLength = 12.0;
        prime.maxFocalLength = 12.0;
        prime.minimumFocusDistance = 50000.0;
        CHECK(value.SetLensSettings(prime));
        CHECK(value.CurrentFocalLength() == 12.0);
        CHECK(value.FocusSettings().manualFocusDistance == 100000.0);
        prime.minimumFocusDistance = 2000000.0;
        CHECK(value.SetLensSettings(prime));
        CHECK(value.FocusSettings().manualFocusDistance == 200000.0);

        // SetFieldOfView: 역함수 초점 거리 → 렌즈 범위(12 mm 고정)로 자른다, fieldOfView 그대로.
        CameraLensSettings zoom = prime;
        zoom.minFocalLength = 4.0;
        zoom.maxFocalLength = 1000.0;
        CHECK(value.SetLensSettings(zoom));
        CHECK(value.SetFieldOfView(FovOf(DefaultWidth, 50.0)));
        CHECK(Near(value.CurrentFocalLength(), 50.0, 1.0e-9));
        CHECK(value.FieldOfView() == CameraComponent::DefaultFieldOfView);
        CHECK(value.SetFieldOfView(1.0));
        CHECK(value.CurrentFocalLength() == 1000.0);
        CHECK(value.SetFieldOfView(0.0).Error() == ErrorCode::InvalidArgument);
        CHECK(value.SetFieldOfView(180.0).Error() == ErrorCode::InvalidArgument);
        CHECK(value.SetFieldOfView(nan).Error() == ErrorCode::InvalidArgument);
        CHECK(value.CurrentFocalLength() == 1000.0);
    }));
}

// 37.13.3절: 저장값이 이미 잘못됐으면 다른 setter는 받되 자르지 않고, 그 칸을 고치면 자른다.
TEST(CinematicCamera_SetterWithInvalidStoredValue) {
    Fixture fixture;
    REQUIRE(fixture.registered);
    const ObjectHandle camera = fixture.AddCamera(fixture.SpawnRooted(Vec3d()));
    REQUIRE(!camera.IsNull());
    CHECK(fixture.With(camera, [](CinematicCameraComponent& value) noexcept {
        CinematicCameraComponentTestAccess::SetSensorHeight(value, 0.0);
        CHECK(value.HorizontalFieldOfView() == 0.0);
        CHECK(value.SetCurrentFocalLength(5000.0));
        CHECK(value.CurrentFocalLength() == 5000.0);
        CameraFilmbackSettings film = value.Filmback();
        film.sensorHeight = DefaultHeight;
        CHECK(value.SetFilmback(film));
        CHECK(value.CurrentFocalLength() == 1000.0);
        CHECK(value.SetFieldOfView(30.0));
        CinematicCameraComponentTestAccess::SetSensorHeight(value, 0.0);
        CHECK(value.SetFieldOfView(30.0).Error() == ErrorCode::InvalidArgument);
    }));
}

// 37.13.3절: OnAwake 되쓰기(UE PostLoad) — 범위 밖 저장값이 Awake에 잘린다.
TEST(CinematicCamera_AwakeClamps) {
    Fixture fixture;
    REQUIRE(fixture.registered);
    World& world = *fixture.world;
    auto deferred = world.SpawnActorDeferred<LensTestActor>();
    REQUIRE(deferred);
    auto camera = world.AddComponent<CinematicCameraComponent>(deferred.Value());
    REQUIRE(camera);
    CHECK(fixture.With(camera.Value(), [](CinematicCameraComponent& value) noexcept {
        CinematicCameraComponentTestAccess::SetFocalLength(value, 5000.0);
    }));
    REQUIRE(world.FinishSpawning(deferred.Value()));
    CHECK(fixture
              .With(camera.Value(),
                    [](CinematicCameraComponent& value) noexcept {
                        return value.CurrentFocalLength();
                    })
              .Value() == 1000.0);
}

// 37.13.3절: GetCameraView — 시야·종횡비·오프셋·near clip·수동 초점·보간·camera cut.
TEST(CinematicCamera_View) {
    Fixture fixture;
    REQUIRE(fixture.registered);
    const ObjectHandle camera = fixture.AddCamera(fixture.SpawnRooted(Vec3d(100.0, 0.0, 0.0)));
    REQUIRE(!camera.IsNull());
    CameraViewInfo view = fixture.View(camera);
    CHECK(Near(view.location.x, 100.0));
    CHECK(Near(view.fieldOfView, FovOf(DefaultWidth, 35.0)));
    CHECK(Near(view.aspectRatio, DefaultWidth / DefaultHeight));
    CHECK(view.constrainAspectRatio);
    CHECK(view.perspectiveNearClipPlane == CameraViewInfo::DefaultPerspectiveNearClipPlane);
    CHECK(view.offCenterProjectionOffset.x == 0.0 && view.offCenterProjectionOffset.y == 0.0);
    CHECK(view.postProcessSettings.overrideDepthOfFieldFocalDistance &&
          view.postProcessSettings.depthOfFieldFocalDistance == 100000.0);
    CHECK(view.postProcessSettings.overrideDepthOfFieldFstop &&
          view.postProcessSettings.depthOfFieldFstop == 2.8f);
    CHECK(view.postProcessSettings.overrideDepthOfFieldSensorWidth &&
          view.postProcessSettings.depthOfFieldSensorWidth == static_cast<float>(DefaultWidth));

    CHECK(fixture.With(camera, [](CinematicCameraComponent& value) noexcept -> Result<void> {
        CHECK(value.CurrentFocusDistance() == 100000.0);
        value.SetOverrideCustomNearClippingPlane(true);
        CameraFilmbackSettings film = value.Filmback();
        film.sensorHorizontalOffset = 2.376;
        if (auto set = value.SetFilmback(film); !set) {
            return set;
        }

        CameraFocusSettings focus = value.FocusSettings();
        focus.manualFocusDistance = 1000.0;
        focus.smoothFocusChanges = true;
        return value.SetFocusSettings(focus);
    }));
    view = fixture.View(camera, 0.1);
    CHECK(view.perspectiveNearClipPlane == 10.0);
    CHECK(Near(view.offCenterProjectionOffset.x, 0.2));
    // 보간: 앞 view가 재설정을 내렸으니 FInterpTo다.
    const double interpolated = math::FInterpTo(100000.0, 1000.0, 0.1, 8.0);
    CHECK(view.postProcessSettings.depthOfFieldFocalDistance == static_cast<float>(interpolated));
    // camera cut 뒤에는 바로 맞춘다.
    CHECK(fixture.With(camera,
                       [](CinematicCameraComponent& value) noexcept { value.NotifyCameraCut(); }));
    view = fixture.View(camera, 0.1);
    CHECK(view.postProcessSettings.depthOfFieldFocalDistance == 1000.0);
}

// 37.13.3절: 추적 초점(다른 Actor·자기 Actor)과 control rotation 앞 방향.
TEST(CinematicCamera_TrackingFocus) {
    Fixture fixture;
    REQUIRE(fixture.registered);
    const ObjectHandle owner = fixture.SpawnRooted(Vec3d());
    const ObjectHandle camera = fixture.AddCamera(owner);
    // 대상 root는 (800, 300, 0), yaw 90 — 대상 안 오프셋 (100, 0, 0)은 월드 (800, 400, 0)이다.
    const ObjectHandle target =
        fixture.SpawnRooted(Vec3d(800.0, 300.0, 0.0), Rotator<double>(0.0, 90.0, 0.0));
    REQUIRE(!camera.IsNull() && !target.IsNull());
    auto track = [&](ObjectHandle actor, const Vec3d& offset) noexcept {
        CHECK(fixture.With(camera, [&](CinematicCameraComponent& value) noexcept {
            CameraFocusSettings focus = value.FocusSettings();
            focus.focusMethod = CameraFocusMethod::Tracking;
            focus.trackingFocusSettings.actorToTrack = WeakObjectRef<Actor>(actor);
            focus.trackingFocusSettings.relativeOffset = offset;
            return value.SetFocusSettings(focus);
        }));
    };
    track(target, Vec3d(100.0, 0.0, 0.0));
    CameraViewInfo view = fixture.View(camera);
    // 카메라 앞 방향 (1, 0, 0)이라 앞 성분만 — 800.
    CHECK(Near(view.postProcessSettings.depthOfFieldFocalDistance, 800.0, 1.0e-3));

    // control rotation 입력(yaw 90)이 있으면 앞 방향이 (0, 1, 0)이다 — Component는 돌지 않았다.
    CHECK(fixture.With(camera, [](CinematicCameraComponent& value) noexcept {
        value.SetUsePawnControlRotation(true);
    }));
    CameraViewInfo input;
    input.hasControlRotation = true;
    input.controlRotation = Rotator<double>(0.0, 90.0, 0.0).ToQuaternion();
    view = fixture.View(camera, Step, input);
    CHECK(Near(view.postProcessSettings.depthOfFieldFocalDistance, 400.0, 1.0e-3));
    CHECK(Near(view.rotation.RotateVector(Vec3d(1.0, 0.0, 0.0)).y, 1.0, 1.0e-12));

    // 자기 Actor 추적(자기 root 안 오프셋 (0, 250, 0) — 앞 (0, 1, 0)으로 250).
    track(owner, Vec3d(0.0, 250.0, 0.0));
    view = fixture.View(camera, Step, input);
    CHECK(Near(view.postProcessSettings.depthOfFieldFocalDistance, 250.0, 1.0e-3));

    // 파괴 대기 대상(정리 전 같은 프레임)은 없는 것으로 본다 — 오프셋 (0, 700, 0)이 월드 점.
    track(target, Vec3d(0.0, 700.0, 0.0));
    REQUIRE(fixture.world->DestroyActor(target));
    REQUIRE(fixture.world->GetActorState(target).Value() == ActorState::PendingDestroy);
    view = fixture.View(camera, Step, input);
    CHECK(Near(view.postProcessSettings.depthOfFieldFocalDistance, 700.0, 1.0e-3));

    // 대상이 없으면 오프셋이 월드 점이다.
    track(ObjectHandle{}, Vec3d(0.0, 600.0, 0.0));
    view = fixture.View(camera, Step, input);
    CHECK(Near(view.postProcessSettings.depthOfFieldFocalDistance, 600.0, 1.0e-3));
}

// 37.13.3절: 잘못된 저장값이면 Error 한 번·기본 view, 고치면 정상, 다시 잘못되면 Error 한 번 더.
TEST(CinematicCamera_InvalidStoredValueView) {
    CinematicLogCounter counter;
    SystemAllocator logAllocator;
    LogSystemConfig logConfig;
    logConfig.mode = LogMode::Manual;
    logConfig.globalMinimum = LogLevel::Debug;
    LogSystem logs(logAllocator, logConfig);
    REQUIRE(logs.Start() && logs.AddSink(counter));
    LogInstallScope installed(logs);
    Fixture fixture;
    REQUIRE(fixture.registered);
    const ObjectHandle camera = fixture.AddCamera(fixture.SpawnRooted(Vec3d()));
    REQUIRE(!camera.IsNull());
    auto breakFilm = [&]() noexcept {
        CHECK(fixture.With(camera, [](CinematicCameraComponent& value) noexcept {
            CinematicCameraComponentTestAccess::SetSensorHeight(value, 0.0);
        }));
    };
    breakFilm();
    CameraViewInfo view = fixture.View(camera);
    CHECK(view.fieldOfView == CameraComponent::DefaultFieldOfView);
    CHECK(!view.postProcessSettings.overrideDepthOfFieldFocalDistance);
    (void)fixture.View(camera);
    (void)logs.Pump();
    CHECK(counter.errors == 1u);

    CHECK(fixture.With(camera, [](CinematicCameraComponent& value) noexcept {
        CameraFilmbackSettings film = value.Filmback();
        film.sensorHeight = DefaultHeight;
        return value.SetFilmback(film);
    }));
    view = fixture.View(camera);
    CHECK(Near(view.fieldOfView, FovOf(DefaultWidth, 35.0)));
    breakFilm();
    (void)fixture.View(camera);
    (void)logs.Pump();
    CHECK(counter.errors == 2u);
}

// 37.13.3절: 프리셋 — 이름으로 걸기·되쓰기·이름 읽기·NotFound, ApplyDefaultPresets.
TEST(CinematicCamera_Presets) {
    CinematicLogCounter counter;
    SystemAllocator logAllocator;
    LogSystemConfig logConfig;
    logConfig.mode = LogMode::Manual;
    logConfig.globalMinimum = LogLevel::Debug;
    LogSystem logs(logAllocator, logConfig);
    REQUIRE(logs.Start() && logs.AddSink(counter));
    LogInstallScope installed(logs);
    Fixture fixture(true);
    REQUIRE(fixture.registered);
    const ObjectHandle camera = fixture.AddCamera(fixture.SpawnRooted(Vec3d()));
    REQUIRE(!camera.IsNull());
    CHECK(fixture.With(camera, [](CinematicCameraComponent& value) noexcept {
        CHECK(value.FilmbackPresetName() == "Digital");
        CHECK(value.LensPresetName().IsEmpty());
        CHECK(value.SetLensPresetByName("Missing").Error() == ErrorCode::NotFound);
        CHECK(value.SetLensPresetByName("12mm Prime"));
        CHECK(value.CurrentFocalLength() == 12.0 && value.CurrentAperture() == 2.8);
        CHECK(value.LensPresetName() == "12mm Prime");
        CHECK(value.SetCropPresetByName("2.39"));
        CHECK(value.CropPresetName() == "2.39");
        CHECK(Near(value.LensAspectRatio(), 2.39));
        CHECK(value.SetFilmbackPresetByName("Test Film"));
        CHECK(value.Filmback().sensorWidth == 36.0);
    }));

    // 기본 프리셋: 필름백·렌즈는 걸리고 없는 크롭은 Warning·그대로, 초점 거리 50은 마지막에 12로.
    const ObjectHandle second = fixture.AddCamera(fixture.SpawnRooted(Vec3d()));
    REQUIRE(!second.IsNull());
    CHECK(fixture.With(second, [](CinematicCameraComponent& value) noexcept {
        CHECK(value.ApplyDefaultPresets());
        CHECK(value.Filmback().sensorWidth == 36.0 && value.Filmback().sensorHeight == 24.0);
        CHECK(value.LensSettings().maxFocalLength == 12.0);
        CHECK(value.CropSettings().aspectRatio == 0.0);
        CHECK(value.CurrentFocalLength() == 12.0);
        CHECK(value.CurrentAperture() == 4.0);
    }));
    (void)logs.Pump();
    CHECK(counter.warnings == 1u);
}

} // namespace world_cinematic_camera_component_tests_file

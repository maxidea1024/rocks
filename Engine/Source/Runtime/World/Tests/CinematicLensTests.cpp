#include <Base/InitializerList.h>
#include <Config/Tests/ConfigTestSupport.h>
#include <Core/Containers/Array.h>
#include <Core/Math/InterpTo.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/Json.h>
#include <Core/Text/StringBuilder.h>
#include <Platform/File.h>
#include <Platform/PlatformMath.h>
#include <TestSupport/Test.h>
#include <World/Camera/CinematicCameraComponent.h>
#include <World/Camera/Lens/CinematicCameraSettings.generated.h>
#include <World/Camera/Lens/CinematicCameraSettings.h>
#include <World/Camera/Lens/CinematicLens.h>
#include <World/World.h>

// 시네마틱 렌즈 시험이다(Docs/Design/EngineRuntime 37.11.6절 — CR29c): 기본값, 시야각·크롭·
// squeeze, 역함수, 투영 오프셋·종횡비, 검사·렌즈 한계, 초점 거리(수동·추적), view 렌즈 값과 보간,
// Engine.json5 프리셋 설정.
using namespace rocks;
namespace world_cinematic_lens_tests_file {

using rocks::test::config::ConfigFixture;

namespace {

constexpr double Tolerance = 1.0e-9;
constexpr const char* EngineConfigPath = "Engine/Config/Engine.json5";
constexpr double DigitalFilmWidth = 23.76;
constexpr double DigitalFilmHeight = 13.365;

bool Near(double a, double b, double tolerance = Tolerance) noexcept {
    return math::Abs(a - b) <= tolerance;
}

double FovOf(double size, double focalLength) noexcept {
    return math::RadiansToDegrees(2.0 * math::Atan(size / (2.0 * focalLength)));
}

// 16:9 Digital Film·35 mm setup이다.
CinematicLensSetup DigitalFilm() noexcept {
    CinematicLensSetup setup;
    setup.filmback.sensorWidth = DigitalFilmWidth;
    setup.filmback.sensorHeight = DigitalFilmHeight;
    setup.lens.minFocalLength = 4.0;
    setup.lens.maxFocalLength = 1000.0;
    setup.lens.minFStop = 1.2;
    setup.lens.maxFStop = 22.0;
    return setup;
}

bool ReadFile(const char* path, Array<uint8>& out) noexcept {
    platform::File file;
    if (!file.Open(path, platform::FileOpenMode::ReadExisting)) {
        return false;
    }

    uint64 size = 0;
    bool ok = static_cast<bool>(file.Size(size)) &&
              static_cast<bool>(out.TryResize(static_cast<usize>(size)));
    if (ok && size != 0) {
        ok = static_cast<bool>(file.ReadExact(out.Data(), static_cast<usize>(size)).status);
    }

    const bool closed = static_cast<bool>(file.Close());
    return ok && closed;
}

// Engine.json5의 "CinematicCamera" 섹션만 떼어 `{ "CinematicCamera": … }` 문서로 쓴다.
bool ExtractSection(Allocator& allocator, StringBuilderBase& out) noexcept {
    Array<uint8> bytes(allocator);
    if (!ReadFile(EngineConfigPath, bytes)) {
        return false;
    }

    JsonDocument document(allocator);
    JsonReadOptions options;
    options.allowLineComments = true;
    const StringView text(reinterpret_cast<const char*>(bytes.Data()), bytes.Size());
    if (!document.Parse(text, options).Succeeded()) {
        return false;
    }

    const JsonValue section = document.Root().Find("CinematicCamera");
    if (!section.IsObject()) {
        return false;
    }

    JsonWriter writer(out);
    return writer.BeginObject().IsOk() && writer.Key("CinematicCamera").IsOk() &&
           writer.Value(section).IsOk() && writer.EndObject().IsOk() && writer.Finish().IsOk();
}

} // namespace

// 37.11.1·37.11.3절: 기본값이 UE 생성자 값과 같다.
TEST(CinematicLens_Defaults) {
    const CinematicLensSetup setup;
    CHECK(setup.filmback.sensorWidth == 24.89 && setup.filmback.sensorHeight == 18.67);
    CHECK(setup.filmback.sensorHorizontalOffset == 0.0 &&
          setup.filmback.sensorVerticalOffset == 0.0);
    CHECK(setup.lens.minFocalLength == 50.0 && setup.lens.maxFocalLength == 50.0);
    CHECK(setup.lens.minFStop == 2.0 && setup.lens.maxFStop == 2.0);
    CHECK(setup.lens.minimumFocusDistance == 15.0 && setup.lens.squeezeFactor == 1.0);
    CHECK(setup.lens.diaphragmBladeCount == 5);
    CHECK(setup.crop.aspectRatio == 0.0);
    CHECK(setup.focus.focusMethod == CameraFocusMethod::Manual);
    CHECK(setup.focus.manualFocusDistance == 100000.0);
    CHECK(!setup.focus.smoothFocusChanges && setup.focus.focusSmoothingInterpSpeed == 8.0);
    CHECK(setup.focus.focusOffset == 0.0);
    CHECK(setup.exposureMethod == CameraExposureMethod::Enabled);
    CHECK(setup.focalLength == 35.0 && setup.aperture == 2.8);
    const CinematicFocusState state;
    CHECK(state.resetInterpolation && state.lastFocusDistance == 0.0);
    SystemAllocator allocator;
    const CinematicCameraSettings settings(allocator);
    CHECK(settings.filmbackPresets.IsEmpty() && settings.defaultFilmbackPreset.IsEmpty());
    CHECK(settings.defaultLensFocalLength == 35.0 && settings.defaultLensFStop == 2.8);
    CHECK(Near(setup.filmback.SensorAspectRatio(), 24.89 / 18.67));
    CameraFilmbackSettings flat;
    flat.sensorHeight = 0.0;
    CHECK(flat.SensorAspectRatio() == 0.0);
}

// 37.11.3절: 시야각(수평·수직), 초점 거리 0, squeeze, 크롭 두 방향, 역함수.
TEST(CinematicLens_FieldOfView) {
    CinematicLensSetup setup = DigitalFilm();
    CHECK(Near(CinematicLens::HorizontalFieldOfView(setup), FovOf(DigitalFilmWidth, 35.0)));
    CHECK(Near(CinematicLens::VerticalFieldOfView(setup), FovOf(DigitalFilmHeight, 35.0)));

    CinematicLensSetup zero = setup;
    zero.focalLength = 0.0;
    CHECK(CinematicLens::HorizontalFieldOfView(zero) == 0.0);
    CHECK(CinematicLens::VerticalFieldOfView(zero) == 0.0);

    CinematicLensSetup squeezed = setup;
    squeezed.lens.squeezeFactor = 2.0;
    CHECK(Near(CinematicLens::CroppedSensorWidth(squeezed), 2.0 * DigitalFilmWidth));
    CHECK(
        Near(CinematicLens::HorizontalFieldOfView(squeezed), FovOf(2.0 * DigitalFilmWidth, 35.0)));

    // 2.39는 펼친 1.78보다 넓다 → 높이가 잘린다.
    const double desqueeze = DigitalFilmWidth / DigitalFilmHeight;
    CinematicLensSetup wide = setup;
    wide.crop.aspectRatio = 2.39;
    CHECK(Near(CinematicLens::CroppedSensorWidth(wide), DigitalFilmWidth));
    CHECK(Near(CinematicLens::CroppedSensorHeight(wide), DigitalFilmHeight * desqueeze / 2.39));
    // 1.33은 좁다 → 폭이 잘린다.
    CinematicLensSetup narrow = setup;
    narrow.crop.aspectRatio = 1.33;
    CHECK(Near(CinematicLens::CroppedSensorWidth(narrow), DigitalFilmWidth * 1.33 / desqueeze));
    CHECK(Near(CinematicLens::CroppedSensorHeight(narrow), DigitalFilmHeight));

    auto focal = CinematicLens::FocalLengthForFieldOfView(setup, FovOf(DigitalFilmWidth, 35.0));
    REQUIRE(focal);
    CHECK(Near(focal.Value(), 35.0, 1.0e-9));
    auto croppedFocal = CinematicLens::FocalLengthForFieldOfView(narrow, 40.0);
    REQUIRE(croppedFocal);
    narrow.focalLength = croppedFocal.Value();
    CHECK(Near(CinematicLens::HorizontalFieldOfView(narrow), 40.0, 1.0e-9));
    CHECK(!CinematicLens::FocalLengthForFieldOfView(setup, 0.0));
    CHECK(!CinematicLens::FocalLengthForFieldOfView(setup, 180.0));
    CHECK(!CinematicLens::FocalLengthForFieldOfView(setup,
                                                    platform::PlatformMath::QuietNaN<double>()));
}

// 37.11.3절: 투영 오프셋과 종횡비.
TEST(CinematicLens_ProjectionAndAspect) {
    CinematicLensSetup setup = DigitalFilm();
    setup.filmback.sensorHorizontalOffset = 2.376;
    setup.filmback.sensorVerticalOffset = -1.3365;
    CHECK(Near(CinematicLens::HorizontalProjectionOffset(setup), 0.2));
    CHECK(Near(CinematicLens::VerticalProjectionOffset(setup), -0.2));
    CHECK(Near(CinematicLens::AspectRatio(setup), DigitalFilmWidth / DigitalFilmHeight));
    setup.lens.squeezeFactor = 2.0;
    CHECK(Near(CinematicLens::AspectRatio(setup), 2.0 * DigitalFilmWidth / DigitalFilmHeight));
    setup.crop.aspectRatio = 2.39;
    CHECK(CinematicLens::AspectRatio(setup) == 2.39);
}

// 37.11.3절: 검사와 렌즈 한계 맞추기.
TEST(CinematicLens_ValidateAndClamp) {
    CHECK(CinematicLens::Validate(CinematicLensSetup{}));
    CHECK(CinematicLens::Validate(DigitalFilm()));
    const double nan = platform::PlatformMath::QuietNaN<double>();
    CinematicLensSetup bad = DigitalFilm();
    bad.filmback.sensorHeight = 0.0;
    CHECK(!CinematicLens::Validate(bad));
    bad = DigitalFilm();
    bad.focalLength = nan;
    CHECK(!CinematicLens::Validate(bad));
    bad = DigitalFilm();
    bad.lens.squeezeFactor = 3.0;
    CHECK(!CinematicLens::Validate(bad));
    bad = DigitalFilm();
    bad.lens.diaphragmBladeCount = 3;
    CHECK(!CinematicLens::Validate(bad));
    bad = DigitalFilm();
    bad.crop.aspectRatio = -1.0;
    CHECK(!CinematicLens::Validate(bad));

    CinematicLensSetup setup;
    setup.lens.minFocalLength = 24.0;
    setup.lens.maxFocalLength = 10.0;
    setup.focalLength = 100.0;
    setup.lens.minFStop = 2.8;
    setup.lens.maxFStop = 22.0;
    setup.aperture = 1.0;
    setup.focus.manualFocusDistance = 1.0;
    CinematicLens::ClampToLens(setup);
    CHECK(setup.lens.maxFocalLength == 24.0);
    CHECK(setup.focalLength == 24.0);
    CHECK(setup.aperture == 2.8);
    CHECK(Near(setup.focus.manualFocusDistance, 1.5));
    CHECK(Near(CinematicLens::MinimumFocusDistance(setup.lens), 1.5));
    // UE Clamp 식: 최소 > 최대면 값 < 최소일 때 최소, 아니면 최대다.
    setup.lens.minFStop = 8.0;
    setup.lens.maxFStop = 4.0;
    setup.aperture = 1.0;
    CinematicLens::ClampToLens(setup);
    CHECK(setup.aperture == 8.0);
    setup.aperture = 6.0;
    CinematicLens::ClampToLens(setup);
    CHECK(setup.aperture == 8.0);
    setup.aperture = 10.0;
    CinematicLens::ClampToLens(setup);
    CHECK(setup.aperture == 4.0);
}

// 37.11.3절: 바라는 초점 거리 — 수동, 추적(대상 Transform·앞 성분만), 뒤, 대상 없음, 끔.
TEST(CinematicLens_DesiredFocusDistance) {
    const Vec3d location(100.0, 0.0, 0.0);
    const Vec3d forward(1.0, 0.0, 0.0);
    CinematicLensSetup setup;
    setup.focus.manualFocusDistance = 500.0;
    setup.focus.focusOffset = 10.0;
    CHECK(Near(CinematicLens::DesiredFocusDistance(setup, location, forward, nullptr), 510.0));

    setup.focus.focusMethod = CameraFocusMethod::Tracking;
    setup.focus.trackingFocusSettings.relativeOffset = Vec3d(50.0, 30.0, 0.0);
    const Transform actor(Quatd::Identity(), Vec3d(300.0, 40.0, 0.0), Vec3d::One());
    // 점 (350, 70, 0): 앞 성분 250 + 오프셋 10.
    CHECK(Near(CinematicLens::DesiredFocusDistance(setup, location, forward, &actor), 260.0));
    // 대상 없음: 월드 점 (50, 30, 0)은 뒤 → 0 + 10.
    CHECK(Near(CinematicLens::DesiredFocusDistance(setup, location, forward, nullptr), 10.0));
    setup.focus.trackingFocusSettings.relativeOffset = Vec3d(400.0, -80.0, 20.0);
    CHECK(Near(CinematicLens::DesiredFocusDistance(setup, location, forward, nullptr), 310.0));

    setup.focus.focusMethod = CameraFocusMethod::Disable;
    CHECK(Near(CinematicLens::DesiredFocusDistance(setup, location, forward, nullptr), 10.0));
    setup.focus.focusMethod = CameraFocusMethod::DoNotOverride;
    CHECK(Near(CinematicLens::DesiredFocusDistance(setup, location, forward, nullptr), 10.0));
}

// 37.11.3절: view 렌즈 값 — 덮기 분기, 최소 초점 하한, 보간과 재설정.
TEST(CinematicLens_UpdateLensView) {
    const Vec3d location;
    const Vec3d forward(1.0, 0.0, 0.0);
    CinematicLensSetup setup = DigitalFilm();
    setup.lens.diaphragmBladeCount = 7;
    setup.lens.squeezeFactor = 1.5;
    setup.aperture = 4.0;

    CinematicFocusState state;
    PostProcessSettings view;
    setup.exposureMethod = CameraExposureMethod::DoNotOverride;
    setup.focus.focusMethod = CameraFocusMethod::DoNotOverride;
    CinematicLens::UpdateLensView(setup, state, 0.1, location, forward, nullptr, view);
    CHECK(!view.overrideDepthOfFieldFstop && !view.overrideDepthOfFieldMinFstop &&
          !view.overrideDepthOfFieldBladeCount);
    CHECK(!view.overrideDepthOfFieldFocalDistance && !view.overrideDepthOfFieldSensorWidth &&
          !view.overrideDepthOfFieldSqueezeFactor);

    setup.exposureMethod = CameraExposureMethod::Enabled;
    view = {};
    CinematicLens::UpdateLensView(setup, state, 0.1, location, forward, nullptr, view);
    CHECK(view.overrideDepthOfFieldFstop && view.depthOfFieldFstop == 4.0);
    CHECK(!view.overrideDepthOfFieldFocalDistance && !view.overrideDepthOfFieldMinFstop);

    setup.focus.focusMethod = CameraFocusMethod::Disable;
    view = {};
    CinematicLens::UpdateLensView(setup, state, 0.1, location, forward, nullptr, view);
    CHECK(view.overrideDepthOfFieldFstop && view.overrideDepthOfFieldFocalDistance &&
          view.depthOfFieldFocalDistance == 0.0);
    CHECK(!view.overrideDepthOfFieldMinFstop && !view.overrideDepthOfFieldSensorWidth);

    setup.focus.focusMethod = CameraFocusMethod::Manual;
    setup.focus.manualFocusDistance = 300.0;
    view = {};
    CinematicLens::UpdateLensView(setup, state, 0.1, location, forward, nullptr, view);
    CHECK(view.overrideDepthOfFieldFstop && view.depthOfFieldFstop == 4.0);
    CHECK(view.overrideDepthOfFieldMinFstop && view.depthOfFieldMinFstop == 1.2f);
    CHECK(view.overrideDepthOfFieldBladeCount && view.depthOfFieldBladeCount == 7);
    CHECK(view.overrideDepthOfFieldFocalDistance && view.depthOfFieldFocalDistance == 300.0);
    CHECK(view.overrideDepthOfFieldSensorWidth &&
          view.depthOfFieldSensorWidth == static_cast<float>(DigitalFilmWidth));
    CHECK(view.overrideDepthOfFieldSqueezeFactor && view.depthOfFieldSqueezeFactor == 1.5);
    CHECK(view.overrideDepthOfFieldAspectRatioScalar && view.depthOfFieldAspectRatioScalar == 1.0);
    CHECK(state.currentFocusDistance == 300.0 && state.lastFocusDistance == 300.0);

    // 최소 초점 하한(15 mm = 1.5 cm).
    setup.focus.manualFocusDistance = 0.5;
    CinematicLens::UpdateLensView(setup, state, 0.1, location, forward, nullptr, view);
    CHECK(view.depthOfFieldFocalDistance == 1.5f);

    // 보간: 재설정이 서 있으면 바로, 내리면 FInterpTo.
    setup.focus.smoothFocusChanges = true;
    setup.focus.manualFocusDistance = 1000.0;
    CinematicLens::UpdateLensView(setup, state, 0.1, location, forward, nullptr, view);
    CHECK(view.depthOfFieldFocalDistance == 1000.0);
    state.resetInterpolation = false;
    setup.focus.manualFocusDistance = 2000.0;
    CinematicLens::UpdateLensView(setup, state, 0.1, location, forward, nullptr, view);
    const double expected = math::FInterpTo(1000.0, 2000.0, 0.1, 8.0);
    CHECK(view.depthOfFieldFocalDistance == static_cast<float>(expected));
    CHECK(Near(state.lastFocusDistance, expected));
    CHECK(!state.resetInterpolation);
}

// 37.11.2절: Engine.json5 프리셋 — 수·기본 이름·값, 이름으로 찾기·값으로 이름 찾기.
TEST(CinematicLens_EnginePresets) {
    SystemAllocator allocator;
    StringBuilder<> section(allocator);
    REQUIRE(ExtractSection(allocator, section));
    ConfigFixture fixture;
    REQUIRE(RegisterWorldTypes(fixture.registration));
    REQUIRE(fixture.Context().RegisterSettings<CinematicCameraSettings>());
    REQUIRE(fixture.Context()
                .AddLayerText(config::ConfigLayer::Engine, "Engine.json5", "Engine", "<engine>",
                              section.View())
                .IsOk());
    REQUIRE(fixture.Context().Sync());
    const CinematicCameraSettings& settings = fixture.Context().Get<CinematicCameraSettings>();
    CHECK(settings.filmbackPresets.Size() == 13);
    CHECK(settings.lensPresets.Size() == 9);
    CHECK(settings.cropPresets.Size() == 4);
    CHECK(settings.defaultFilmbackPreset.View() == "16:9 Digital Film");
    CHECK(settings.defaultLensPresetName.View() == "Universal Zoom");
    CHECK(settings.defaultCropPresetName.View() == "No Crop");
    CHECK(settings.defaultLensFocalLength == 35.0 && settings.defaultLensFStop == 2.8);

    const CameraFilmbackSettings* film =
        FindFilmbackPreset(settings, settings.defaultFilmbackPreset.View());
    REQUIRE(film != nullptr);
    CHECK(film->sensorWidth == DigitalFilmWidth && film->sensorHeight == DigitalFilmHeight);
    CHECK(film->sensorHorizontalOffset == 0.0);
    const CameraLensSettings* zoom = FindLensPreset(settings, "Universal Zoom");
    REQUIRE(zoom != nullptr);
    CHECK(zoom->minFocalLength == 4.0 && zoom->maxFocalLength == 1000.0);
    CHECK(zoom->minFStop == 1.2 && zoom->maxFStop == 22.0 && zoom->diaphragmBladeCount == 7);
    CHECK(zoom->minimumFocusDistance == 15.0 && zoom->squeezeFactor == 1.0);
    const PlateCropSettings* crop = FindCropPreset(settings, "2.39");
    REQUIRE(crop != nullptr);
    CHECK(crop->aspectRatio == 2.39);
    CHECK(FindLensPreset(settings, "Missing") == nullptr);
    CHECK(FindFilmbackPreset(settings, "") == nullptr);

    CHECK(FilmbackPresetNameOf(settings, *film) == "16:9 Digital Film");
    CHECK(LensPresetNameOf(settings, *zoom) == "Universal Zoom");
    CHECK(CropPresetNameOf(settings, *crop) == "2.39");
    // 시네마틱 카메라 코드 기본값이 기본 프리셋과 같다(37.7절 31항 — 두 곳이 어긋나지 않게).
    using Camera = CinematicCameraComponent;
    CHECK(film->sensorWidth == Camera::DefaultSensorWidth);
    CHECK(film->sensorHeight == Camera::DefaultSensorHeight);
    const CameraLensSettings* defaultLens =
        FindLensPreset(settings, settings.defaultLensPresetName.View());
    REQUIRE(defaultLens != nullptr);
    CHECK(defaultLens->minFocalLength == Camera::DefaultMinFocalLength);
    CHECK(defaultLens->maxFocalLength == Camera::DefaultMaxFocalLength);
    CHECK(defaultLens->minFStop == Camera::DefaultMinFStop);
    CHECK(defaultLens->maxFStop == Camera::DefaultMaxFStop);
    CHECK(defaultLens->diaphragmBladeCount == Camera::DefaultDiaphragmBladeCount);
    CHECK(defaultLens->minimumFocusDistance == CameraLensSettings::DefaultMinimumFocusDistance);
    const PlateCropSettings* defaultCrop =
        FindCropPreset(settings, settings.defaultCropPresetName.View());
    REQUIRE(defaultCrop != nullptr);
    CHECK(defaultCrop->aspectRatio == 0.0);
    CHECK(settings.defaultLensFocalLength == CinematicLensSetup::DefaultFocalLength);
    CHECK(settings.defaultLensFStop == CinematicLensSetup::DefaultAperture);
    CHECK(FilmbackPresetNameOf(settings, CameraFilmbackSettings{}).IsEmpty());
    CameraLensSettings custom = *zoom;
    custom.squeezeFactor = 2.0;
    CHECK(LensPresetNameOf(settings, custom).IsEmpty());

    // 각 프리셋이 검사를 통과한다.
    for (const NamedLensPreset& preset : settings.lensPresets) {
        CinematicLensSetup setup;
        setup.lens = preset.lensSettings;
        CHECK(CinematicLens::Validate(setup));
    }

    for (const NamedFilmbackPreset& preset : settings.filmbackPresets) {
        CinematicLensSetup setup;
        setup.filmback = preset.filmbackSettings;
        CHECK(CinematicLens::Validate(setup));
    }
}

} // namespace world_cinematic_lens_tests_file

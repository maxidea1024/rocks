// camera shake 단위 시험이다(Docs/Design/EngineRuntime 37.8절, CR29b): 상태 기계(blend·길이·정지·
// 재시작 세 경우·길이 덮어쓰기·Scrub), Wave·Perlin 진동자, 결과 적용(재생 공간·배율·pitch 제한·
// 표지), Composite. Director 연결은 CameraDirectorTests.cpp다.
#include <Core/Math/PerlinNoise.h>
#include <Core/Memory/SystemAllocator.h>
#include <Gameplay/Camera/CameraDirector.h>
#include <Gameplay/Camera/Shakes/CameraShake.h>
#include <Gameplay/Camera/Shakes/CameraShakeState.h>
#include <Gameplay/Camera/Shakes/CompositeCameraShakePattern.h>
#include <Gameplay/Camera/Shakes/OscillatorCameraShakePattern.h>
#include <Platform/PlatformMath.h>
#include <TestSupport/Test.h>

using namespace rocks;
namespace gameplay_camera_shake_tests_file {

namespace {

constexpr double Tolerance = 1.0e-9;
// 회전 왕복(Rotator → Quat → Rotator)이 남기는 오차의 허용치(도·cm)다.
constexpr double RoundTripTolerance = 1.0e-6;
constexpr double TwoPi = 6.283185307179586;
constexpr double DegreesToRadians = 3.141592653589793 / 180.0;
constexpr uint64 TestSeed = 1234;

bool Near(double a, double b, double tolerance = Tolerance) noexcept {
    return math::Abs(a - b) <= tolerance;
}

bool NearVector(const Vec3d& a, const Vec3d& b, double tolerance = RoundTripTolerance) noexcept {
    return Near(a.x, b.x, tolerance) && Near(a.y, b.y, tolerance) && Near(a.z, b.z, tolerance);
}

// 감은 각이 같은지다(도).
bool NearAngle(double a, double b, double tolerance = RoundTripTolerance) noexcept {
    return Near(Rotator<double>::NormalizeAxis(a - b), 0.0, tolerance);
}

CameraShakeInfo MakeInfo(CameraShakeDurationType type, double duration, double blendIn,
                         double blendOut) noexcept {
    CameraShakeInfo info;
    info.durationType = type;
    info.duration = duration;
    info.blendIn = blendIn;
    info.blendOut = blendOut;
    return info;
}

// x만 흔드는 끝없는 Wave(위상 0에서 시작, blend 없음)다.
CameraShakePatternSettings WaveX(double amplitude, double frequency) noexcept {
    CameraShakePatternSettings settings;
    settings.kind = CameraShakePatternKind::WaveOscillator;
    settings.duration = 0.0;
    settings.blendInTime = 0.0;
    settings.blendOutTime = 0.0;
    settings.x = CameraShakeOscillator{amplitude, frequency, WaveOscillatorOffset::Zero};
    settings.y.amplitude = 0.0;
    settings.z.amplitude = 0.0;
    return settings;
}

CameraShakePatternUpdateResult UpdatePattern(CameraShakePattern& pattern, double deltaSeconds,
                                             const CameraView& view = {}) noexcept {
    CameraShakePatternUpdateParams params(view);
    params.deltaSeconds = deltaSeconds;
    CameraShakePatternUpdateResult result;
    pattern.Update(params, result);
    return result;
}

void StartPattern(CameraShakePattern& pattern, RandomStream& random, bool overrideDuration = false,
                  double duration = 0.0) noexcept {
    CameraShakePatternStartParams params(random);
    params.overrideDuration = overrideDuration;
    params.duration = duration;
    pattern.Start(params);
}

} // namespace

// 37.8.2절: blend in 0.2·out 0.2·길이 1 — 0.1초 0.5, 가운데 1, 0.9초 0.5(out 시작값 = BlendOut −
// 남은 시간), 1초에 끝. Scrub(t)는 처음부터 t.
TEST(CameraShake_StateFixedBlend) {
    CameraShakeState state;
    state.Start(MakeInfo(CameraShakeDurationType::Fixed, 1.0, 0.2, 0.2));
    CHECK(state.IsPlaying());
    CHECK(Near(state.Update(0.1), 0.5));
    CHECK(Near(state.Update(0.4), 1.0));
    CHECK(Near(state.Update(0.4), 0.5));
    CHECK(state.Update(0.1) == 0.0);
    CHECK(!state.IsPlaying());
    CHECK(Near(state.Scrub(0.1), 0.5));
    CHECK(state.IsPlaying());
}

// 37.8.2절: 무한 길이는 끝나지 않고 Stop(false)면 blend out 뒤 끝난다. blend out 중 Stop(false)는
// 다시 시작하지 않는다. Stop(true)는 바로 끝. 길이 덮어쓰기는 Fixed다.
TEST(CameraShake_StateStopAndOverride) {
    CameraShakeState state;
    const CameraShakeInfo infinite = MakeInfo(CameraShakeDurationType::Infinite, 0.0, 0.2, 0.2);
    state.Start(infinite);
    CHECK(Near(state.Update(100.0), 1.0));
    state.Stop(false);
    CHECK(Near(state.Update(0.1), 0.5));
    state.Stop(false);
    CHECK(Near(state.Update(0.05), 0.25));
    CHECK(state.Update(0.05) == 0.0);
    CHECK(!state.IsPlaying());

    state.Start(infinite);
    state.Stop(true);
    CHECK(!state.IsPlaying());

    state.Start(infinite, true, 0.5);
    CHECK(state.Info().durationType == CameraShakeDurationType::Fixed);
    CHECK(state.Update(0.6) == 0.0);
    CHECK(!state.IsPlaying());
}

// 37.8.2절: 재시작 세 경우 — blend out 중이면 빠진 만큼 blend in을 앞당기고, 앞에 blend out이
// 없었으면 바로 1, blend out 전(전체 가중치)이면 0부터 다시.
TEST(CameraShake_StateRestart) {
    const CameraShakeInfo both = MakeInfo(CameraShakeDurationType::Infinite, 0.0, 0.2, 0.2);
    CameraShakeState state;
    state.Start(both);
    (void)state.Update(1.0);
    state.Stop(false);
    CHECK(Near(state.Update(0.1), 0.5));
    state.Start(both);
    CHECK(Near(state.Update(0.0), 0.5));

    const CameraShakeInfo noOut = MakeInfo(CameraShakeDurationType::Infinite, 0.0, 0.2, 0.0);
    state.Start(noOut);
    (void)state.Update(1.0);
    state.Start(noOut);
    CHECK(Near(state.Update(0.01), 1.0));

    state.Start(both);
    CHECK(Near(state.Update(1.0), 1.0));
    state.Start(both);
    CHECK(Near(state.Update(0.1), 0.5));
}

// 37.8.2절: Wave — 위상 0·주파수 1·진폭 2면 0.25초에 x = 2. 위치 배율·주파수 배율, 회전 배율 기본
// 0이면 회전 0, 진폭 0 진동자는 0.
TEST(CameraShake_WaveOscillator) {
    RandomStream random(TestSeed);
    CameraShakePatternSettings settings = WaveX(2.0, 1.0);
    settings.pitch = CameraShakeOscillator{5.0, 1.0, WaveOscillatorOffset::Zero};
    OscillatorCameraShakePattern wave(settings);
    StartPattern(wave, random);
    CHECK(wave.Info().durationType == CameraShakeDurationType::Infinite);
    CameraShakePatternUpdateResult result = UpdatePattern(wave, 0.25);
    CHECK(Near(result.location.x, 2.0));
    CHECK(result.location.y == 0.0 && result.location.z == 0.0);
    CHECK(result.rotation.pitch == 0.0 && result.fov == 0.0);

    settings.locationAmplitudeMultiplier = 3.0;
    settings.locationFrequencyMultiplier = 2.0;
    settings.rotationAmplitudeMultiplier = 1.0;
    OscillatorCameraShakePattern scaled(settings);
    StartPattern(scaled, random);
    result = UpdatePattern(scaled, 0.125);
    CHECK(Near(result.location.x, 6.0));
    CHECK(Near(result.rotation.pitch, 5.0 * platform::PlatformMath::Sin(TwoPi * 0.125)));
    // Scrub은 처음 위상으로 돌아가 절대 시간만큼 간다.
    CameraShakePatternUpdateParams params(CameraView{});
    params.deltaSeconds = 0.125;
    scaled.Scrub(params, result);
    CHECK(Near(result.location.x, 6.0));
}

// 37.8.2절: Wave Random 위상은 seed로 재현된다. Perlin은 정수 처음 offset([0, 254] — 같은 seed의
// 첫 난수) + t·주파수의 PerlinNoise1D다.
TEST(CameraShake_RandomOffsets) {
    CameraShakePatternSettings settings = WaveX(1.0, 0.0);
    settings.x.initialOffset = WaveOscillatorOffset::Random;
    settings.x.frequency = 1.0;
    double values[2] = {};
    for (double& value : values) {
        RandomStream random(TestSeed);
        OscillatorCameraShakePattern wave(settings);
        StartPattern(wave, random);
        value = UpdatePattern(wave, 0.1).location.x;
    }

    CHECK(values[0] == values[1]);

    CameraShakePatternSettings perlin;
    perlin.blendInTime = 0.0;
    perlin.blendOutTime = 0.0;
    perlin.y.amplitude = 0.0;
    RandomStream random(TestSeed);
    OscillatorCameraShakePattern noise(perlin);
    StartPattern(noise, random);
    RandomStream replay(TestSeed);
    const double offset = static_cast<double>(replay.NextUInt32Below(255));
    const CameraShakePatternUpdateResult result = UpdatePattern(noise, 0.25);
    CHECK(Near(result.location.x,
               static_cast<double>(math::PerlinNoise1D(static_cast<float>(offset + 0.25)))));
    CHECK(result.location.y == 0.0);
}

// 37.8.3절: 재생 공간 — CameraLocal(yaw 90 카메라의 x 10 → 월드 +Y, 회전 오프셋은 카메라 로컬),
// World(그대로), UserDefined(yaw 90 공간). 배율 scale × alpha, fov 오프셋.
TEST(CameraShake_ApplyPlaySpace) {
    CameraView base;
    base.rotation = Rotator<double>(0.0, 90.0, 0.0);
    CameraShakePatternUpdateResult result;
    result.location = Vec3d(10.0, 0.0, 0.0);
    result.rotation = Rotator<double>(0.0, 10.0, 0.0);
    result.fov = 5.0;

    CameraView view = base;
    CameraShake::ApplyResult(1.0, CameraShakePlaySpace::CameraLocal, {}, result, view);
    CHECK(NearVector(view.location, Vec3d(0.0, 10.0, 0.0)));
    CHECK(NearAngle(view.rotation.yaw, 100.0));
    CHECK(Near(view.fov, 95.0));

    view = base;
    CameraShake::ApplyResult(0.5, CameraShakePlaySpace::World, {}, result, view);
    CHECK(NearVector(view.location, Vec3d(5.0, 0.0, 0.0)));
    CHECK(NearAngle(view.rotation.yaw, 95.0));
    CHECK(Near(view.fov, 92.5));

    view = base;
    CameraShake::ApplyResult(1.0, CameraShakePlaySpace::UserDefined,
                             Rotator<double>(0.0, 90.0, 0.0), result, view);
    CHECK(NearVector(view.location, Vec3d(0.0, 10.0, 0.0)));

    // 다른 축 회전은 곱 순서를 가른다: pitch 30 카메라에 yaw 10 오프셋. CameraLocal은 오프셋이
    // 카메라 축에서 먼저(앞 = c10·(c30, 0, s30) + s10·Y), World는 카메라 뒤에 월드 Z로 돈다.
    const double c10 = platform::PlatformMath::Cos(10.0 * DegreesToRadians);
    const double s10 = platform::PlatformMath::Sin(10.0 * DegreesToRadians);
    const double c30 = platform::PlatformMath::Cos(30.0 * DegreesToRadians);
    const double s30 = platform::PlatformMath::Sin(30.0 * DegreesToRadians);
    CameraView pitched;
    pitched.rotation = Rotator<double>(30.0, 0.0, 0.0);
    CameraShakePatternUpdateResult turn;
    turn.rotation = Rotator<double>(0.0, 10.0, 0.0);
    const auto forwardOf = [](const CameraView& shaken) noexcept {
        return shaken.rotation.ToQuaternion().RotateVector(Vec3d(1.0, 0.0, 0.0));
    };
    view = pitched;
    CameraShake::ApplyResult(1.0, CameraShakePlaySpace::CameraLocal, {}, turn, view);
    CHECK(NearVector(forwardOf(view), Vec3d(c10 * c30, s10, c10 * s30)));
    view = pitched;
    CameraShake::ApplyResult(1.0, CameraShakePlaySpace::World, {}, turn, view);
    CHECK(NearVector(forwardOf(view), Vec3d(c30 * c10, c30 * s10, s30)));

    // UserDefined는 공간 축에서 돈다: yaw 90 공간의 pitch 10은 월드 Y축 둘레가 아니라 X축 둘레다
    // (+Y가 (0, c10, s10)으로).
    CameraShakePatternUpdateResult tilt;
    tilt.rotation = Rotator<double>(10.0, 0.0, 0.0);
    view = CameraView{};
    CameraShake::ApplyResult(1.0, CameraShakePlaySpace::UserDefined,
                             Rotator<double>(0.0, 90.0, 0.0), tilt, view);
    CHECK(NearVector(view.rotation.ToQuaternion().RotateVector(Vec3d(0.0, 1.0, 0.0)),
                     Vec3d(0.0, c10, s10)));

    // CameraLocal 위치 오프셋은 카메라 축이다: 아래를 본 카메라(pitch −90)의 x는 월드 −Z다.
    CameraView down;
    down.rotation = Rotator<double>(-90.0 + 1.0e-3, 0.0, 0.0);
    CameraShakePatternUpdateResult forward;
    forward.location = Vec3d(10.0, 0.0, 0.0);
    CameraShake::ApplyResult(1.0, CameraShakePlaySpace::CameraLocal, {}, forward, down);
    CHECK(NearVector(down.location, Vec3d(0.0, 0.0, -10.0), 1.0e-3));
}

// 37.8.3절: pitch 제한(view 89 + 오프셋 5 → 89.9)과 표지(절대·SkipAutoScale·SkipAutoPlaySpace).
TEST(CameraShake_ApplyLimitsAndFlags) {
    CameraView view;
    view.rotation = Rotator<double>(89.0, 0.0, 0.0);
    CameraShakePatternUpdateResult result;
    result.rotation = Rotator<double>(5.0, 0.0, 0.0);
    CameraShake::ApplyResult(1.0, CameraShakePlaySpace::CameraLocal, {}, result, view);
    CHECK(NearAngle(view.rotation.pitch, 89.9));

    CameraView absolute;
    CameraShakePatternUpdateResult fixed;
    fixed.location = Vec3d(1.0, 2.0, 3.0);
    fixed.rotation = Rotator<double>(0.0, 45.0, 0.0);
    fixed.fov = 50.0;
    fixed.flags = CameraShakeResultFlags::ApplyAsAbsolute;
    CameraShake::ApplyResult(0.5, CameraShakePlaySpace::World, {}, fixed, absolute);
    CHECK(absolute.location == Vec3d(1.0, 2.0, 3.0));
    CHECK(absolute.rotation.yaw == 45.0 && absolute.fov == 50.0);

    CameraView unscaled;
    CameraShakePatternUpdateResult offset;
    offset.location = Vec3d(10.0, 0.0, 0.0);
    offset.flags = CameraShakeResultFlags::SkipAutoScale;
    CameraShake::ApplyResult(0.5, CameraShakePlaySpace::World, {}, offset, unscaled);
    CHECK(NearVector(unscaled.location, Vec3d(10.0, 0.0, 0.0)));

    CameraView local;
    local.rotation = Rotator<double>(0.0, 90.0, 0.0);
    offset.flags = CameraShakeResultFlags::SkipAutoPlaySpace;
    offset.rotation = Rotator<double>(0.0, 10.0, 0.0);
    CameraShake::ApplyResult(1.0, CameraShakePlaySpace::CameraLocal, {}, offset, local);
    CHECK(NearVector(local.location, Vec3d(10.0, 0.0, 0.0)));
    CHECK(Near(local.rotation.yaw, 100.0));
}

// 37.8.2절: Composite — 자식 결과를 순서대로 작업 view에 적용(합), 길이는 긴 쪽·무한 하나면 무한,
// 짧은 자식이 끝나도 긴 자식은 계속, Stop·길이 덮어쓰기는 모든 자식에.
TEST(CameraShake_Composite) {
    SystemAllocator allocator;
    RandomStream random(TestSeed);
    const auto makeChild = [&](CameraShakePatternSettings settings) noexcept {
        auto made = UniquePtr<OscillatorCameraShakePattern>::TryMake(allocator, settings);
        return UniquePtr<CameraShakePattern>(Move(made.Value()));
    };

    CameraShakePatternSettings first = WaveX(2.0, 1.0);
    first.duration = 0.5;
    CameraShakePatternSettings second = WaveX(0.0, 1.0);
    second.y = CameraShakeOscillator{3.0, 1.0, WaveOscillatorOffset::Zero};
    second.duration = 2.0;
    CompositeCameraShakePattern composite(allocator);
    CHECK(composite.AddChild(makeChild(first)));
    CHECK(composite.AddChild(makeChild(second)));
    CHECK(!composite.AddChild(UniquePtr<CameraShakePattern>()));
    CHECK(composite.Info().durationType == CameraShakeDurationType::Fixed);
    CHECK(Near(composite.Info().duration, 2.0));
    StartPattern(composite, random);
    CameraShakePatternUpdateResult result = UpdatePattern(composite, 0.25);
    CHECK((result.flags & CameraShakeResultFlags::ApplyAsAbsolute) != 0);
    CHECK(NearVector(result.location, Vec3d(2.0, 3.0, 0.0)));
    // 0.6초: 앞 자식은 끝났고(0.5초) 뒤 자식만 남는다.
    result = UpdatePattern(composite, 0.35);
    CHECK(Near(result.location.x, 0.0, RoundTripTolerance));
    CHECK(Near(result.location.y, 3.0 * platform::PlatformMath::Sin(TwoPi * 0.6),
               RoundTripTolerance));
    CHECK(!composite.IsFinished());

    // 무한 자식이 있으면 무한이다.
    second.duration = 0.0;
    second.blendOutTime = 0.2;
    first.duration = 0.0;
    first.blendOutTime = 0.2;
    CompositeCameraShakePattern endless(allocator);
    CHECK(endless.AddChild(makeChild(first)));
    CHECK(endless.AddChild(makeChild(second)));
    CHECK(endless.Info().durationType == CameraShakeDurationType::Infinite);
    StartPattern(endless, random);
    endless.Stop(false);
    (void)UpdatePattern(endless, 0.1);
    CHECK(!endless.IsFinished());
    (void)UpdatePattern(endless, 0.2);
    CHECK(endless.IsFinished());

    // 길이 덮어쓰기는 모든 자식에 간다.
    StartPattern(endless, random, true, 0.3);
    (void)UpdatePattern(endless, 0.4);
    CHECK(endless.IsFinished());
}

// 37.8.3절: 인스턴스 Scrub은 처음부터 t까지 간 결과를 적용한다(앞선 갱신과 무관), 배율은 alpha,
// Teardown 뒤 비활성.
TEST(CameraShake_InstanceScrub) {
    SystemAllocator allocator;
    RandomStream random(TestSeed);
    CameraShakePatternSettings settings = WaveX(2.0, 1.0);
    settings.duration = 1.0;
    auto made = UniquePtr<OscillatorCameraShakePattern>::TryMake(allocator, settings);
    REQUIRE(made);
    CameraShakeHandle handle;
    handle.id = 1;
    CameraShake shake(UniquePtr<CameraShakePattern>(Move(made.Value())), nullptr, handle);
    shake.Start({}, random);
    CHECK(shake.IsActive());
    CameraView view;
    shake.UpdateAndApply(0.5, 1.0, view);
    view = CameraView{};
    shake.ScrubAndApply(0.25, 1.0, view);
    CHECK(Near(view.location.x, 2.0, RoundTripTolerance));
    view = CameraView{};
    shake.ScrubAndApply(0.25, 0.5, view);
    CHECK(Near(view.location.x, 1.0, RoundTripTolerance));
    shake.Teardown();
    CHECK(!shake.IsActive());
}

namespace {

// 후처리만 내는 끝없는 패턴이다.
class PostPattern final : public CameraShakePattern {
public:
    CameraShakeInfo Info() const noexcept override {
        CameraShakeInfo info;
        info.durationType = CameraShakeDurationType::Infinite;
        return info;
    }

    void Start(const CameraShakePatternStartParams&) noexcept override {
    }

    void Update(const CameraShakePatternUpdateParams&,
                CameraShakePatternUpdateResult& result) noexcept override {
        result.postProcessSettings.overrideVignetteIntensity = true;
        result.postProcessSettings.vignetteIntensity = 0.7f;
        result.postProcessBlendWeight = 0.8f;
    }

    void Scrub(const CameraShakePatternUpdateParams& params,
               CameraShakePatternUpdateResult& result) noexcept override {
        Update(params, result);
    }

    bool IsFinished() const noexcept override {
        return false;
    }

    void Stop(bool) noexcept override {
    }

    void Teardown() noexcept override {
    }
};

} // namespace

// 37.8.3절: Director가 없으면 후처리는 배율을 한 번 곱해 view에 쓴다. Composite를 거쳐도 같다.
TEST(CameraShake_PostProcessWithoutDirector) {
    SystemAllocator allocator;
    RandomStream random(TestSeed);
    const bool wraps[] = {false, true};
    for (const bool composite : wraps) {
        auto pattern = UniquePtr<PostPattern>::TryMake(allocator);
        REQUIRE(pattern);
        UniquePtr<CameraShakePattern> root(Move(pattern.Value()));
        if (composite) {
            auto made = UniquePtr<CompositeCameraShakePattern>::TryMake(allocator, allocator);
            REQUIRE(made);
            CHECK(made.Value()->AddChild(Move(root)));
            root = UniquePtr<CameraShakePattern>(Move(made.Value()));
        }

        CameraShakeHandle handle;
        handle.id = 1;
        CameraShake shake(Move(root), nullptr, handle);
        CameraShakeStartParams params;
        params.scale = 0.5;
        shake.Start(params, random);
        CameraView view;
        shake.UpdateAndApply(0.1, 1.0, view);
        CHECK(view.postProcessBlendWeight == 0.4f);
        CHECK(view.postProcessSettings.vignetteIntensity == 0.7f);
        view = CameraView{};
        shake.ScrubAndApply(0.1, 0.5, view);
        CHECK(view.postProcessBlendWeight == 0.2f);
        shake.Teardown();
    }
}

} // namespace gameplay_camera_shake_tests_file

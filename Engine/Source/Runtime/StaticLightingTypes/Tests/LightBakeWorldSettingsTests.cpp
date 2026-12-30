// 굽기 설정 시험(Docs/Design/Ignis 4.2·14.8.1절): 기본값이 4.2절 테이블과 같음, 필드마다 범위
// 경계 안·밖과 비유한 값에서 ValidateLightBakeWorldSettings가 그 필드를 돌려줌, atlas 크기의 2의
// 거듭제곱·512–4096 규칙, 첫 위반 필드가 테이블 순서임.
#include <Base/Compiler.h>
#include <Core/Math/MathUtility.h>
#include <Base/NumericLimits.h>
#include <StaticLightingTypes/LightBakeWorldSettings.h>
#include <TestSupport/Test.h>

namespace rocks::test::light_bake_world_settings_tests_file {

namespace {

using Field = LightBakeWorldSettingsField;

// 비유한 시험 값이다.
const float SettingsNaN = platform::PlatformMath::QuietNaN<float>();
const float SettingsInfinity = platform::PlatformMath::Infinity<float>();

// 기본 설정에서 change 하나만 바꾼 결과의 검사 값이다.
template <typename Change>
Field ValidateWith(Change change) noexcept {
    LightBakeWorldSettings settings;
    change(settings);
    return ValidateLightBakeWorldSettings(settings);
}

} // namespace

TEST(LightBakeWorldSettings_Defaults) {
    const LightBakeWorldSettings settings;
    CHECK(settings.backend == LightBakeBackend::Auto);
    CHECK(settings.quality == LightBakeQuality::Medium);
    CHECK(settings.giSamples == 0);
    CHECK(settings.stationaryLightShadowSamples == 0);
    CHECK(settings.volumeLightmapQualityMultiplier == 0.0f);
    CHECK(settings.maxBounces == 32);
    CHECK(settings.environmentColor == LinearColor::Black());
    CHECK(settings.environmentIntensity == 1.0f);
    CHECK(settings.volumeLightmapDetailCellSize == 200.0f);
    CHECK(settings.volumeLightmapMaximumBrickMemoryMiB == 30.0f);
    CHECK(settings.packedLightAndShadowMapTextureSize == 1024);
    CHECK(settings.compressLightmaps);
    CHECK(settings.denoise == LightBakeDenoiseMode::OnCompletion);
    CHECK(settings.denoiser == LightBakeDenoiser::Oidn);
    CHECK(settings.seed == 0);
    CHECK(settings.maxRayDistance == 0.0f);
    CHECK(settings.showProgressBars);
    CHECK(settings.realtimeWorkloadFactor == 1);
    CHECK(settings.nonRealtimeWorkloadFactor == 8);
    CHECK(settings.cpuMemoryBudgetMiB == 0);
    CHECK(settings.gpuMemoryBudgetMiB == 0);
    CHECK(settings.gpuDispatchBudgetMs == 50.0f);
    CHECK(ValidateLightBakeWorldSettings(settings) == Field::None);
}

TEST(LightBakeWorldSettings_EnumRanges) {
    CHECK(ValidateWith([](LightBakeWorldSettings& s) { s.backend = LightBakeBackend::Gpu; }) ==
          Field::None);
    CHECK(ValidateWith([](LightBakeWorldSettings& s) {
              s.backend = static_cast<LightBakeBackend>(3);
          }) == Field::Backend);
    CHECK(ValidateWith([](LightBakeWorldSettings& s) {
              s.quality = LightBakeQuality::Production;
          }) == Field::None);
    CHECK(ValidateWith([](LightBakeWorldSettings& s) {
              s.quality = static_cast<LightBakeQuality>(4);
          }) == Field::Quality);
    CHECK(ValidateWith([](LightBakeWorldSettings& s) {
              s.denoise = LightBakeDenoiseMode::DuringInteractivePreview;
          }) == Field::None);
    CHECK(ValidateWith([](LightBakeWorldSettings& s) {
              s.denoise = static_cast<LightBakeDenoiseMode>(3);
          }) == Field::Denoise);
    CHECK(ValidateWith([](LightBakeWorldSettings& s) {
              s.denoiser = LightBakeDenoiser::FireflyRemover;
          }) == Field::None);
    CHECK(ValidateWith([](LightBakeWorldSettings& s) {
              s.denoiser = static_cast<LightBakeDenoiser>(2);
          }) == Field::Denoiser);
}

TEST(LightBakeWorldSettings_IntegerRanges) {
    CHECK(ValidateWith([](LightBakeWorldSettings& s) { s.giSamples = 0; }) == Field::None);
    CHECK(ValidateWith([](LightBakeWorldSettings& s) { s.giSamples = -1; }) == Field::GiSamples);
    CHECK(ValidateWith([](LightBakeWorldSettings& s) { s.stationaryLightShadowSamples = -1; }) ==
          Field::StationaryLightShadowSamples);
    CHECK(ValidateWith([](LightBakeWorldSettings& s) { s.maxBounces = 1; }) == Field::None);
    CHECK(ValidateWith([](LightBakeWorldSettings& s) { s.maxBounces = 0; }) == Field::MaxBounces);
    CHECK(ValidateWith([](LightBakeWorldSettings& s) { s.maxBounces = 33; }) == Field::MaxBounces);
    CHECK(ValidateWith([](LightBakeWorldSettings& s) { s.realtimeWorkloadFactor = 0; }) ==
          Field::RealtimeWorkloadFactor);
    CHECK(ValidateWith([](LightBakeWorldSettings& s) { s.nonRealtimeWorkloadFactor = 0; }) ==
          Field::NonRealtimeWorkloadFactor);
    CHECK(ValidateWith([](LightBakeWorldSettings& s) { s.nonRealtimeWorkloadFactor = 1; }) ==
          Field::None);
    CHECK(ValidateWith([](LightBakeWorldSettings& s) { s.cpuMemoryBudgetMiB = -1; }) ==
          Field::CpuMemoryBudgetMiB);
    CHECK(ValidateWith([](LightBakeWorldSettings& s) { s.gpuMemoryBudgetMiB = -1; }) ==
          Field::GpuMemoryBudgetMiB);
    CHECK(ValidateWith([](LightBakeWorldSettings& s) { s.seed = NumericLimits<uint64>::Max(); }) ==
          Field::None);
}

TEST(LightBakeWorldSettings_FloatRanges) {
    // 0 이상 필드: 0은 받고 음수·NaN·무한은 거부한다.
    CHECK(ValidateWith([](LightBakeWorldSettings& s) {
              s.volumeLightmapQualityMultiplier = -0.5f;
          }) == Field::VolumeLightmapQualityMultiplier);
    CHECK(ValidateWith([](LightBakeWorldSettings& s) {
              s.volumeLightmapQualityMultiplier = SettingsNaN;
          }) == Field::VolumeLightmapQualityMultiplier);
    CHECK(ValidateWith([](LightBakeWorldSettings& s) { s.environmentIntensity = 0.0f; }) ==
          Field::None);
    CHECK(ValidateWith([](LightBakeWorldSettings& s) { s.environmentIntensity = -1.0f; }) ==
          Field::EnvironmentIntensity);
    CHECK(ValidateWith([](LightBakeWorldSettings& s) {
              s.environmentIntensity = SettingsInfinity;
          }) == Field::EnvironmentIntensity);
    CHECK(ValidateWith([](LightBakeWorldSettings& s) { s.maxRayDistance = -1.0f; }) ==
          Field::MaxRayDistance);
    CHECK(ValidateWith([](LightBakeWorldSettings& s) { s.maxRayDistance = 1000.0f; }) ==
          Field::None);
    // 색은 성분마다 본다.
    CHECK(ValidateWith([](LightBakeWorldSettings& s) {
              s.environmentColor = LinearColor{0.5f, 0.25f, 2.0f, 1.0f};
          }) == Field::None);
    CHECK(ValidateWith([](LightBakeWorldSettings& s) {
              s.environmentColor = LinearColor{0.5f, -0.25f, 2.0f, 1.0f};
          }) == Field::EnvironmentColor);
    CHECK(ValidateWith([](LightBakeWorldSettings& s) {
              s.environmentColor = LinearColor{0.5f, 0.25f, SettingsNaN, 1.0f};
          }) == Field::EnvironmentColor);
    // 0 초과 필드: 0을 거부한다.
    CHECK(ValidateWith([](LightBakeWorldSettings& s) { s.volumeLightmapDetailCellSize = 0.0f; }) ==
          Field::VolumeLightmapDetailCellSize);
    CHECK(ValidateWith([](LightBakeWorldSettings& s) { s.volumeLightmapDetailCellSize = 0.5f; }) ==
          Field::None);
    CHECK(ValidateWith([](LightBakeWorldSettings& s) {
              s.volumeLightmapMaximumBrickMemoryMiB = 0.0f;
          }) == Field::VolumeLightmapMaximumBrickMemoryMiB);
    CHECK(ValidateWith([](LightBakeWorldSettings& s) {
              s.volumeLightmapMaximumBrickMemoryMiB = SettingsInfinity;
          }) == Field::VolumeLightmapMaximumBrickMemoryMiB);
    CHECK(ValidateWith([](LightBakeWorldSettings& s) { s.gpuDispatchBudgetMs = 0.0f; }) ==
          Field::GpuDispatchBudgetMs);
    CHECK(ValidateWith([](LightBakeWorldSettings& s) { s.gpuDispatchBudgetMs = SettingsNaN; }) ==
          Field::GpuDispatchBudgetMs);
}

TEST(LightBakeWorldSettings_PackedTextureSize) {
    const int32 accepted[] = {512, 1024, 2048, 4096};
    for (const int32 size : accepted) {
        CHECK(ValidateWith([size](LightBakeWorldSettings& s) {
                  s.packedLightAndShadowMapTextureSize = size;
              }) == Field::None);
    }

    const int32 rejected[] = {0, -1024, 256, 1000, 8192, 3072};
    for (const int32 size : rejected) {
        CHECK(ValidateWith([size](LightBakeWorldSettings& s) {
                  s.packedLightAndShadowMapTextureSize = size;
              }) == Field::PackedLightAndShadowMapTextureSize);
    }
}

TEST(LightBakeWorldSettings_FirstViolationInTableOrder) {
    LightBakeWorldSettings settings;
    settings.gpuDispatchBudgetMs = 0.0f;
    settings.maxBounces = 0;
    settings.giSamples = -1;
    CHECK(ValidateLightBakeWorldSettings(settings) == Field::GiSamples);
    settings.giSamples = 0;
    CHECK(ValidateLightBakeWorldSettings(settings) == Field::MaxBounces);
    settings.maxBounces = 4;
    CHECK(ValidateLightBakeWorldSettings(settings) == Field::GpuDispatchBudgetMs);
    settings.gpuDispatchBudgetMs = 16.0f;
    CHECK(ValidateLightBakeWorldSettings(settings) == Field::None);
}

} // namespace rocks::test::light_bake_world_settings_tests_file

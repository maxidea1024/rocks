#include <UiRender/BackdropBlurPlan.h>
#include <Core/Math/MathUtility.h>
#include <Platform/PlatformMath.h>

// 배경 흐림 Dual Kawase 사슬 계획이다(Docs/Design/UiToolkit 18.9절 BQ1). 식과 계수는 UE 5.8
// SlatePostProcessor.cpp·SBackgroundBlur.cpp 그대로다(UE가 최적화한 표본점에 맞춘 근사식이다).
namespace rocks::ui {

namespace {

using platform::PlatformMath;

// GetSlateKawaseBlurInternalConfiguration 구간 경계다.
constexpr float NoBlurSigma = 0.27f;
constexpr float SinglePassSigma = 0.8f;
constexpr float TwoPassSigma = 4.0f / 3.0f;
// σ에 이 값을 곱할 때마다 줄이기·키우기 단계가 하나 는다(UE SIGMA_TO_LEVELS_LOG_BASE).
constexpr float SigmaToLevelsLogBase = 2.043f;
// 단계 수 식의 기준 σ다(UE Loge(3.5f)).
constexpr float LevelBaseSigma = 3.5f;
// 줄이는 pass의 표본 간격이다(UE 7/9 — 남은 모든 구간에서 최적에 가깝다).
constexpr float KawaseDownsampleOffset = 7.0f / 9.0f;
// 단계 σ 보정이다(UE StageSigma 식의 0.16, X 보정의 1.16).
constexpr float StageSigmaBias = 0.16f;
constexpr float StageSigmaStretch = 1.16f;
// 가장 작은 단계 σ가 이 값을 넘으면 같은 크기 pass를 더한다(위쪽 pass σ는 이 값이다).
constexpr float MaxUpsampleSigma = 2.0f;

// GetSlateKawaseBlurUpsampleParameters 구간이다(σ < 1은 위쪽 pass가 없다).
constexpr float MinUpsampleSigma = 1.0f;
constexpr float UpsampleWideSigma = 1.543f;
constexpr float UpsampleNearOffsetSigma = 1.25f;
constexpr float MinUpsampleOffset = 0.25f;
constexpr float MaxUpsampleFarOffset = -0.75f;

// GetSlateKawaseTwoFullResolutionPassesOffsets 구간이다.
constexpr float TwoPassMiddleMin = 0.9125f;
constexpr float TwoPassMiddleMax = 1.18f;
constexpr float TwoPassLowMax = 1.0f;
constexpr float TwoPassLowerMax = 0.8f;
constexpr float TwoPassFirstMin = 0.25f;
constexpr float TwoPassSecondMin = 0.2f;
constexpr float TwoPassLogFloor = 0.000001f;

// ComputeEffectiveKernelSize·OnPaint다.
constexpr float StrengthToKernelSize = 3.0f;
constexpr int32 Downsample2Threshold = 9;
constexpr int32 Downsample3Threshold = 64;
constexpr int32 Downsample4Threshold = 96;
constexpr float MinStrength = 0.5f;

// 명시 다운샘플 3·4배의 표본 간격이다(UE AddSlatePostProcessDownsamplePass OffsetFactor). 2배는 한
// 표본(간격 0)이다.
constexpr float Downsample3Offset = 2.0f / 3.0f;
constexpr float Downsample4Offset = 1.0f;

// 줄이기 pass 배율과 위쪽 pass 배율이다.
constexpr float HalfScale = 2.0f;
constexpr float UpScale = 0.5f;

uint32 DivideRoundUp(uint32 value, uint32 divisor) noexcept {
    const uint32 divided = (value + divisor - 1) / divisor;
    return divided > 1 ? divided : 1;
}

} // namespace

KawaseUpsampleParameters MakeKawaseUpsampleParameters(float sigma) noexcept {
    if (!(sigma >= MinUpsampleSigma)) {
        return {};
    }

    const float x = sigma;
    const float x2 = x * x;
    KawaseUpsampleParameters parameters;
    if (sigma >= UpsampleWideSigma) {
        parameters.nearWeight =
            0.258865f + 0.804972f * PlatformMath::Exp(-0.035687f * x2 - 0.949113f * x + 0.065214f);
        parameters.farWeight =
            0.234567f - 5.067121f * PlatformMath::Exp(-0.194387f * x2 - 0.205952f * x - 2.948161f);
        parameters.nearOffset =
            0.908440f + 4.887250f / (-3.585551f * x2 + 3.686305f * x - 6.595607f);
        parameters.sideOffsets.x =
            0.901689f + 1.158662f / (-1.046629f * x2 + 1.466162f * x - 2.044516f);
    } else {
        parameters.nearWeight =
            0.975216f - 0.713882f * PlatformMath::Sqrt(-0.250094f * x2 + 1.061462f * x - 0.483218f);
        parameters.farWeight = -0.049043f * x2 + 0.222989f * x - 0.114601f;
        parameters.nearOffset =
            x > UpsampleNearOffsetSigma
                ? math::Max(0.171405f + 0.268551f * PlatformMath::Sqrt(3.329612f * x2 -
                                                                       7.222064f * x + 3.883447f),
                            MinUpsampleOffset)
                : MinUpsampleOffset;
        parameters.sideOffsets.x =
            math::Max(0.957531f - 2.539860f / (2.309942f * x2 - 2.981188f * x + 3.588718f),
                      MinUpsampleOffset);
    }

    parameters.sideOffsets.y =
        math::Min(-1.420319f - 1.375146f / (-0.831627f * x2 + 1.249141f * x - 1.997956f),
                  MaxUpsampleFarOffset);
    parameters.farOffset =
        math::Min(-1.408462f - 1.766000f / (-1.348784f * x2 + 2.441929f * x - 3.247581f),
                  MaxUpsampleFarOffset);
    return parameters;
}

Vec2 KawaseTwoFullResolutionOffsets(float sigma) noexcept {
    const float x = sigma;
    const float x2 = x * x;
    const float x3 = x * x2;
    const float sqrtX = PlatformMath::Sqrt(math::Max(x, 0.0f));
    Vec2 offsets{};
    if (x >= TwoPassMiddleMin && x <= TwoPassMiddleMax) {
        const float both =
            0.611335f -
            1.199396f * PlatformMath::Exp(1.0f / (2.318341f * x3 - 5.224627f * x2 + 2.320031f * x +
                                                  4.521828f * sqrtX - 4.418420f));
        offsets = {both, both};
    } else if (x < TwoPassLowMax) {
        if (x < TwoPassLowerMax) {
            if (x >= TwoPassFirstMin) {
                offsets.x = 2.581554f * PlatformMath::Exp(1.0f / (-0.581899f * x2 - 0.030902f * x));
            }

            if (x >= TwoPassSecondMin) {
                offsets.y =
                    math::Max(-0.005631f + 0.527485f * PlatformMath::Exp(
                                                           1.0f / (-8.671486f * x3 -
                                                                   6.569889f * x2 + 9.311589f * x -
                                                                   4.983829f * sqrtX + 0.479089f)),
                              1.0f);
            }
        } else {
            offsets.x = 68.634628f * x3 - 162.504166f * x2 + 103.115616f * x + 47.546867f * sqrtX -
                        55.950523f;
            offsets.y = 0.433818f - 7.626031f * PlatformMath::Exp(
                                                    1.0f - 1.0f / (6.921899f * x3 - 0.834526f * x2 -
                                                                   15.626254f * x +
                                                                   3.757118f * sqrtX + 6.258511f));
        }
    } else {
        offsets.x = math::Min(
            0.535894f - 0.009497f * PlatformMath::Log(math::Max(-3.618996f * x3 + 6.220135f * x2 +
                                                                    3.839638f * x - 7.252954f,
                                                                TwoPassLogFloor)),
            0.594476f);
        offsets.y = 1.263563f + 0.098106f * PlatformMath::Log(1.174112f * x3 - 4.153324f * x2 +
                                                              4.932609f * x - 1.965301f);
    }

    return offsets;
}

KawaseBlurConfiguration MakeKawaseBlurConfiguration(float sigma) noexcept {
    KawaseBlurConfiguration configuration;
    if (!(sigma > NoBlurSigma)) {
        return configuration;
    }

    if (sigma <= SinglePassSigma) {
        const float x = sigma;
        configuration.lowestLevelSteps = 1;
        configuration.downsampleOffset =
            0.255305f * PlatformMath::Exp(1.0f - 1.0f / (2.392349f * x * x * x + 3.736583f * x * x -
                                                         1.020735f * x + 0.123777f));
        configuration.resampleOffset = configuration.downsampleOffset;
        return configuration;
    }

    if (sigma < TwoPassSigma) {
        const Vec2 offsets = KawaseTwoFullResolutionOffsets(sigma);
        configuration.lowestLevelSteps = 2;
        configuration.downsampleOffset = offsets.x;
        configuration.resampleOffset = offsets.y;
        return configuration;
    }

    const float levels = (PlatformMath::Log(sigma) - PlatformMath::Log(LevelBaseSigma)) /
                             PlatformMath::Log(SigmaToLevelsLogBase) +
                         2.0f;
    // UE int32 변환(0 쪽 자르기) 뒤 최소 1이다. 상한은 MaxKawaseDownsampleLevels다.
    configuration.downsampleLevels =
        levels >= static_cast<float>(MaxKawaseDownsampleLevels)
            ? MaxKawaseDownsampleLevels
            : (static_cast<int32>(levels) > 1 ? static_cast<uint32>(static_cast<int32>(levels))
                                              : 1u);
    configuration.downsampleOffset = KawaseDownsampleOffset;

    const float stageSigma =
        configuration.downsampleLevels <= 1
            ? sigma
            : sigma * PlatformMath::Pow(SigmaToLevelsLogBase,
                                        1.0f - static_cast<float>(configuration.downsampleLevels)) -
                  StageSigmaBias;
    float upsampleSigma = stageSigma;
    if (stageSigma > MaxUpsampleSigma) {
        upsampleSigma = MaxUpsampleSigma;
        configuration.lowestLevelSteps = 1;
        float x = stageSigma;
        if (configuration.downsampleLevels > 1) {
            x = StageSigmaStretch * (x - SigmaToLevelsLogBase) + SigmaToLevelsLogBase;
        }

        configuration.resampleOffset =
            1.664566f - PlatformMath::Exp(-0.082114f * x * x - 0.387889f * x + 1.595579f);
        if (configuration.resampleOffset > configuration.downsampleOffset) {
            configuration.lowestLevelSteps = 2;
            configuration.resampleOffset = configuration.downsampleLevels <= 1
                                               ? 0.625f * (stageSigma - SigmaToLevelsLogBase)
                                               : 2.0f / 3.0f * (stageSigma - MaxUpsampleSigma);
        }
    }

    configuration.upsample = MakeKawaseUpsampleParameters(upsampleSigma);
    return configuration;
}

Result<BackdropBlurStrength> MakeBackdropBlurStrength(float strength, int32 kernel) noexcept {
    if (!math::IsFinite(strength) || strength < 0.0f) {
        return Result<BackdropBlurStrength>::Failure(ErrorCode::InvalidArgument);
    }

    // 커널은 다운샘플 배율만 정한다(Kawase 사슬은 σ만 쓴다). 아주 큰 세기는 정수로 바꾸지 않고
    // 경계와 비교한다.
    const float kernelSize =
        kernel >= 0 ? static_cast<float>(kernel) : math::Round(strength * StrengthToKernelSize);
    BackdropBlurStrength result;
    if (kernelSize > static_cast<float>(Downsample2Threshold)) {
        result.downsample = kernelSize >= static_cast<float>(Downsample4Threshold)   ? 4
                            : kernelSize >= static_cast<float>(Downsample3Threshold) ? 3
                                                                                     : 2;
    }

    result.sigma = math::Max(MinStrength, strength) / static_cast<float>(result.downsample);
    return Result<BackdropBlurStrength>::Success(result);
}

Result<BackdropBlurPlan> PlanBackdropBlur(uint32 width, uint32 height, float strength,
                                          int32 kernel) noexcept {
    if (width == 0 || height == 0) {
        return Result<BackdropBlurPlan>::Failure(ErrorCode::InvalidArgument);
    }

    auto made = MakeBackdropBlurStrength(strength, kernel);
    if (!made) {
        return Result<BackdropBlurPlan>::Failure(made.Error());
    }

    BackdropBlurPlan plan;
    plan.strength = made.Value();
    plan.configuration = MakeKawaseBlurConfiguration(plan.strength.sigma);
    const auto add = [&plan](BackdropBlurPassKind kind, uint32 w, uint32 h, float scale,
                             float offset) noexcept {
        plan.passes[plan.passCount++] = {kind, w, h, scale, offset};
    };

    uint32 currentWidth = width;
    uint32 currentHeight = height;
    const uint32 downsample = plan.strength.downsample;
    if (downsample > 1) {
        currentWidth = DivideRoundUp(width, downsample);
        currentHeight = DivideRoundUp(height, downsample);
        const float offset = downsample == 2   ? 0.0f
                             : downsample == 3 ? Downsample3Offset
                                               : Downsample4Offset;
        add(BackdropBlurPassKind::Resample, currentWidth, currentHeight,
            static_cast<float>(downsample), offset);
    }

    const KawaseBlurConfiguration& config = plan.configuration;
    uint32 stageWidths[MaxKawaseDownsampleLevels];
    uint32 stageHeights[MaxKawaseDownsampleLevels];
    for (uint32 level = 0; level < config.downsampleLevels; ++level) {
        stageWidths[level] = currentWidth;
        stageHeights[level] = currentHeight;
        currentWidth = DivideRoundUp(currentWidth, 2);
        currentHeight = DivideRoundUp(currentHeight, 2);
        add(BackdropBlurPassKind::Resample, currentWidth, currentHeight, HalfScale,
            config.downsampleOffset);
    }

    for (uint32 step = 0; step < config.lowestLevelSteps; ++step) {
        const float offset = config.downsampleLevels == 0 && step == 0 ? config.downsampleOffset
                                                                       : config.resampleOffset;
        add(BackdropBlurPassKind::Resample, currentWidth, currentHeight, 1.0f, offset);
    }

    for (uint32 level = config.downsampleLevels; level-- > 0;) {
        currentWidth = stageWidths[level];
        currentHeight = stageHeights[level];
        add(BackdropBlurPassKind::Upsample, currentWidth, currentHeight, UpScale, 0.0f);
    }

    // σ ≥ 0.5라 구성이 비지 않는다. 비면 계약 위반이다(흐림 없이 원본을 합성하지 않는다).
    if (plan.passCount == 0) {
        return Result<BackdropBlurPlan>::Failure(ErrorCode::InvalidArgument);
    }

    plan.resultWidth = currentWidth;
    plan.resultHeight = currentHeight;
    return Result<BackdropBlurPlan>::Success(plan);
}

} // namespace rocks::ui

#include <Renderer/SubsurfaceProfileAtlas.h>

#include <Core/Math/MathUtility.h>
#include <MaterialSchema/SubsurfaceProfileMath.h>
#include <MaterialSchema/SubsurfaceProfileSettings.h>
#include <Platform/PlatformMath.h>
#include <Shared/SubsurfaceProfileLayout.h>

// UE 식의 계산 순서와 정밀도를 그대로 둔다(헤더 주석). 식 안의 계수는 UE 원문 그대로다.
namespace rocks::render {

static_assert(SubsurfaceAtlasRowValues == static_cast<usize>(SubsurfaceAtlasWidth) * 4,
              "public row size must match the shared atlas layout");
static_assert(SubsurfaceAtlasMinRowCount == SubsurfaceAtlasMinRows,
              "public minimum row count must match the shared atlas layout");

namespace {

// 색 칸의 아래 한계다(UE Bias — 0으로 나누기와 값 튀기를 막는다, SubsurfaceProfile.cpp:509).
constexpr float ColorClampBias = 0.009f;
constexpr float CentimetersToMillimeters = 10.0f;
constexpr float MillimetersToCentimeters = 0.1f;
// 커널 반지름(cm)의 아래 한계다(UE ScatterRadius = max(최대 DMFP × 0.1, 0.1)).
constexpr float MinScatterRadius = 0.1f;
// 커널 표본 위치의 지수와 범위(표본 수가 문턱보다 많으면 넓은 범위)다(UE
// ComputeMirroredBSSSKernel).
constexpr float KernelExponent = 2.0f;
constexpr float KernelWideRange = 3.0f;
constexpr float KernelNarrowRange = 2.0f;
constexpr int32 KernelWideSampleThreshold = 20;
// 반지름을 눈으로 맞추는 위치 배율이다(UE StepScale — 셰이더 GetSubsurfaceProfileKernel과 짝).
constexpr float KernelStepScale = 2.0f;
// 거울 커널 표본 수의 상한이다(UE kernel[64]).
constexpr int32 MaxKernelSamples = 64;
// 투과 profile 반지름 offset(cm)이다(UE ProfileRadiusOffset — 표본 간격에서 추정).
constexpr float TransmissionRadiusOffset = 0.06f;
// 투과 profile 거리 단위(cm)다(UE SubsurfaceScatteringUnitInCm).
constexpr float SubsurfaceScatteringUnit = 0.1f;
// 양자화 배율: 65536보다 바로 작은 float(UE GetNextSmallerPositiveFloat(0x10000)) — 1.0이 65535가
// 되고 0..1이 고르게 나뉜다.
constexpr float QuantizeScale = 65535.99609375f;
// Float16 갈래의 uint16 → [0, 1] 배율이다(UE PlatformFloatScale = 1 / (0x10000 − 1)).
constexpr float Float16FromUnormScale = 1.0f / (65536.0f - 1.0f);

struct AtlasTexel {
    float r = 0.0f;
    float g = 0.0f;
    float b = 0.0f;
    float a = 0.0f;

    float Channel(uint32 index) const noexcept {
        return index == 0 ? r : (index == 1 ? g : b);
    }
};

AtlasTexel Clamped(const LinearColor& color, float low, float high) noexcept {
    return AtlasTexel{math::Clamp(color.r, low, high), math::Clamp(color.g, low, high),
                      math::Clamp(color.b, low, high), math::Clamp(color.a, low, high)};
}

AtlasTexel Clamped(const AtlasTexel& texel, float low, float high) noexcept {
    return AtlasTexel{math::Clamp(texel.r, low, high), math::Clamp(texel.g, low, high),
                      math::Clamp(texel.b, low, high), math::Clamp(texel.a, low, high)};
}

LinearColor ToColor(const AtlasTexel& texel) noexcept {
    return LinearColor(texel.r, texel.g, texel.b, texel.a);
}

float Max3(float a, float b, float c) noexcept {
    return math::Max(math::Max(a, b), c);
}

// UE ComputeMirroredBSSSKernel(BurleyNormalizedSSS.cpp:57–169): 중심 + 양의 절반 표본.
void MirroredKernel(AtlasTexel* target, uint32 size, const AtlasTexel& albedo,
                    const AtlasTexel& dmfp, float scatterRadius) noexcept {
    const int32 total = static_cast<int32>(size) * 2 - 1;
    const float scaling[3] = {material::BurleySearchLightScalingFactor(albedo.r),
                              material::BurleySearchLightScalingFactor(albedo.g),
                              material::BurleySearchLightScalingFactor(albedo.b)};
    AtlasTexel kernel[MaxKernelSamples];
    const float range = total > KernelWideSampleThreshold ? KernelWideRange : KernelNarrowRange;
    const float step = 2.0f * range / static_cast<float>(total - 1);
    for (int32 i = 0; i < total; ++i) {
        const float o = -range + static_cast<float>(i) * step;
        const float sign = o < 0.0f ? -1.0f : 1.0f;
        kernel[i].a = range * sign * math::Abs(platform::PlatformMath::Pow(o, KernelExponent)) /
                      platform::PlatformMath::Pow(range, KernelExponent);
    }

    // 중심은 반올림 오차와 무관하게 0이다.
    kernel[total / 2].a = 0.0f;
    const float spaceScale = scatterRadius * CentimetersToMillimeters;
    for (int32 i = 0; i < total; ++i) {
        const float w0 = i > 0 ? math::Abs(kernel[i].a - kernel[i - 1].a) : 0.0f;
        const float w1 = i < total - 1 ? math::Abs(kernel[i].a - kernel[i + 1].a) : 0.0f;
        const float area = (w0 + w1) / 2.0f;
        const float radius = math::Abs(kernel[i].a) * spaceScale;
        // UE: float × FVector — 곱은 double, 성분 대입에서 float.
        const auto weight = [&](float a, float s, float l) noexcept {
            return static_cast<float>(
                static_cast<double>(area) *
                static_cast<double>(material::BurleyDiffusionProfile(radius, a, s, l)));
        };
        kernel[i].r = weight(albedo.r, scaling[0], dmfp.r);
        kernel[i].g = weight(albedo.g, scaling[1], dmfp.g);
        kernel[i].b = weight(albedo.b, scaling[2], dmfp.b);
    }

    for (int32 i = 0; i < total; ++i) {
        kernel[i].a *= KernelStepScale;
    }

    // 위치 0이 먼저 온다.
    const AtlasTexel center = kernel[total / 2];
    for (int32 i = total / 2; i > 0; --i) {
        kernel[i] = kernel[i - 1];
    }

    kernel[0] = center;
    // RGB 합 1로 정규화한다(UE: 합은 FVector — double, 나눗셈은 double에서 float로).
    double sumR = 0.0;
    double sumG = 0.0;
    double sumB = 0.0;
    for (int32 i = 0; i < total; ++i) {
        sumR += static_cast<double>(kernel[i].r);
        sumG += static_cast<double>(kernel[i].g);
        sumB += static_cast<double>(kernel[i].b);
    }

    for (int32 i = 0; i < total; ++i) {
        kernel[i].r = static_cast<float>(static_cast<double>(kernel[i].r) / sumR);
        kernel[i].g = static_cast<float>(static_cast<double>(kernel[i].g) / sumG);
        kernel[i].b = static_cast<float>(static_cast<double>(kernel[i].b) / sumB);
    }

    target[0] = kernel[0];
    for (uint32 i = 0; i + 1 < size; ++i) {
        target[i + 1] = kernel[size + i];
    }
}

// UE ComputeTransmissionProfileBurley(BurleyNormalizedSSS.cpp:171–218).
void TransmissionProfile(AtlasTexel* target, uint32 size, float extinctionScale,
                         const AtlasTexel& albedo, const AtlasTexel& dmfp, float worldUnitScale,
                         const AtlasTexel& tint) noexcept {
    const float unitScale = worldUnitScale / SubsurfaceScatteringUnit;
    // UE: float InvUnitScale = 1.0 / UnitScale — double 나눗셈.
    const float invUnitScale = static_cast<float>(1.0 / static_cast<double>(unitScale));
    const float scaling[3] = {material::BurleySearchLightScalingFactor(albedo.r),
                              material::BurleySearchLightScalingFactor(albedo.g),
                              material::BurleySearchLightScalingFactor(albedo.b)};
    const float invSize = 1.0f / static_cast<float>(size);
    for (uint32 i = 0; i < size; ++i) {
        const float distance =
            static_cast<float>(i) * invSize *
            (SubsurfaceMaxTransmissionProfileDistance * CentimetersToMillimeters) * invUnitScale;
        const float offset = (TransmissionRadiusOffset * CentimetersToMillimeters) * invUnitScale;
        // profile에는 표면 albedo가 없다(재합성이 저장 base color를 곱한다 — albedo 1).
        target[i].r =
            material::BurleyTransmissionProfile(distance + offset, 1.0f, scaling[0], dmfp.r) *
            tint.r;
        target[i].g =
            material::BurleyTransmissionProfile(distance + offset, 1.0f, scaling[1], dmfp.g) *
            tint.g;
        target[i].b =
            material::BurleyTransmissionProfile(distance + offset, 1.0f, scaling[2], dmfp.b) *
            tint.b;
        target[i].a = platform::PlatformMath::Exp(-distance * extinctionScale);
    }

    // 최대 거리에서도 산란이 남으므로 마지막 칸은 0이다(그보다 두꺼우면 투과 없음).
    target[size - 1] = AtlasTexel{};
}

} // namespace

graphics::PixelFormat
SubsurfaceProfileAtlasFormat(graphics::PixelFormatCaps rgba16UnormCaps) noexcept {
    constexpr graphics::PixelFormatCaps Needed =
        graphics::PixelFormatCaps::Sampled | graphics::PixelFormatCaps::Filterable;
    return graphics::HasPixelFormatCaps(rgba16UnormCaps, Needed)
               ? graphics::PixelFormat::RGBA16Unorm
               : graphics::PixelFormat::RGBA16Float;
}

SubsurfaceAtlasEncoding SubsurfaceAtlasEncodingFor(graphics::PixelFormat format) noexcept {
    return format == graphics::PixelFormat::RGBA16Unorm ? SubsurfaceAtlasEncoding::Unorm16
                                                        : SubsurfaceAtlasEncoding::Float16;
}

Result<uint32> BuildSubsurfaceProfileRow(const material::SubsurfaceProfileSettings& settings,
                                         SubsurfaceSamplingChannel channel,
                                         SubsurfaceAtlasEncoding encoding,
                                         Span<uint16> out) noexcept {
    if (out.Size() != SubsurfaceAtlasRowValues) {
        return Result<uint32>::Failure(ErrorCode::InvalidArgument);
    }

    AtlasTexel row[SubsurfaceAtlasWidth];
    const AtlasTexel tint = Clamped(settings.tint, 0.0f, 1.0f);
    const AtlasTexel meanFreePathColor = Clamped(settings.meanFreePathColor, ColorClampBias, 1.0f);
    const AtlasTexel transmissionTint =
        Clamped(settings.transmissionTintColor, ColorClampBias, 1.0f);
    AtlasTexel albedo = Clamped(settings.surfaceAlbedo, ColorClampBias, 1.0f);

    row[SubsurfaceTintScaleColumn] = tint;
    row[SubsurfaceTintScaleColumn].a = settings.worldUnitScale * SubsurfaceWorldUnitScaleEncode;

    // DMFP(mm) = DMFP(MFP색 × MFP거리) × 10.
    const float distance = settings.meanFreePathDistance;
    const LinearColor meanFreePath(meanFreePathColor.r * distance, meanFreePathColor.g * distance,
                                   meanFreePathColor.b * distance, meanFreePathColor.a * distance);
    const LinearColor dmfpCm =
        material::BurleyDiffuseFromMeanFreePath(ToColor(albedo), meanFreePath);
    AtlasTexel dmfp{dmfpCm.r * CentimetersToMillimeters, dmfpCm.g * CentimetersToMillimeters,
                    dmfpCm.b * CentimetersToMillimeters, dmfpCm.a * CentimetersToMillimeters};

    // 표본 채널 값을 a에 넣는다(UE SetupSurfaceAlbedoAndDiffuseMeanFreePath — 최댓값 채널 찾기를
    // CPU로 옮긴 것). 그 뒤 DMFP를 인코딩 범위로 자른다.
    AtlasTexel selection = dmfp;
    if (channel == SubsurfaceSamplingChannel::MaxMeanFreePath) {
        const LinearColor mfp =
            material::BurleyMeanFreePathFromDiffuse(ToColor(albedo), ToColor(dmfp));
        selection = AtlasTexel{mfp.r, mfp.g, mfp.b, mfp.a};
    }

    const float maximum = Max3(selection.r, selection.g, selection.b);
    const uint32 maximumChannel = selection.r == maximum ? 0 : (selection.g == maximum ? 1 : 2);
    albedo.a = albedo.Channel(maximumChannel);
    dmfp.a = dmfp.Channel(maximumChannel);
    dmfp = Clamped(dmfp, 0.0f, 1.0f / SubsurfaceDiffuseMeanFreePathEncode);

    row[SubsurfaceSurfaceAlbedoColumn] = albedo;
    row[SubsurfaceDiffuseMeanFreePathColumn] = AtlasTexel{
        dmfp.r * SubsurfaceDiffuseMeanFreePathEncode, dmfp.g * SubsurfaceDiffuseMeanFreePathEncode,
        dmfp.b * SubsurfaceDiffuseMeanFreePathEncode, dmfp.a * SubsurfaceDiffuseMeanFreePathEncode};
    row[SubsurfaceBoundaryColorBleedColumn] = AtlasTexel{
        settings.boundaryColorBleed.r, settings.boundaryColorBleed.g, settings.boundaryColorBleed.b,
        settings.implementation == material::SubsurfaceImplementation::Burley
            ? static_cast<float>(SubsurfaceTypeBurley)
            : static_cast<float>(SubsurfaceTypeSeparable)};

    const float averageRoughness =
        settings.roughness0 * (1.0f - settings.lobeMix) + settings.roughness1 * settings.lobeMix;
    row[SubsurfaceDualSpecularColumn] = AtlasTexel{
        math::Clamp(settings.roughness0 / SubsurfaceMaxDualSpecularRoughness, 0.0f, 1.0f),
        math::Clamp(settings.roughness1 / SubsurfaceMaxDualSpecularRoughness, 0.0f, 1.0f),
        settings.lobeMix,
        math::Clamp(averageRoughness / SubsurfaceMaxDualSpecularRoughness, 0.0f, 1.0f)};
    row[SubsurfaceTransmissionColumn] =
        AtlasTexel{settings.extinctionScale * SubsurfaceExtinctionScaleEncode, settings.normalScale,
                   (settings.scatteringDistribution + 1.0f) * 0.5f, 1.0f / settings.ior};

    // 커널 반지름(cm)은 가장 큰 DMFP에서 정한다. 커널 a 열의 배율은 그 뒤 world 단위를 곱한 값이다.
    float scatterRadius = math::Max(
        math::Max(math::Max(math::Max(dmfp.r, dmfp.g), dmfp.b), dmfp.a) * MillimetersToCentimeters,
        MinScatterRadius);
    MirroredKernel(&row[SubsurfaceKernel0Column], SubsurfaceKernel0Size, albedo, dmfp,
                   scatterRadius);
    MirroredKernel(&row[SubsurfaceKernel1Column], SubsurfaceKernel1Size, albedo, dmfp,
                   scatterRadius);
    MirroredKernel(&row[SubsurfaceKernel2Column], SubsurfaceKernel2Size, albedo, dmfp,
                   scatterRadius);
    scatterRadius *= settings.worldUnitScale * CentimetersToMillimeters;
    TransmissionProfile(&row[SubsurfaceTransmissionProfileColumn],
                        SubsurfaceTransmissionProfileSize, settings.extinctionScale, albedo, dmfp,
                        settings.worldUnitScale * settings.distanceScale, transmissionTint);

    const float kernelAlphaScale = 1.0f / SubsurfaceKernelTableMaxA;
    const float kernelRadiusScale = scatterRadius / SubsurfaceRadiusScale;
    uint32 clampedCount = 0;
    for (uint32 position = 0; position < SubsurfaceAtlasWidth; ++position) {
        AtlasTexel texel = row[position];
        if (position >= SubsurfaceKernel0Column &&
            position < SubsurfaceKernel0Column + SubsurfaceKernelTotalSize) {
            texel.a *= kernelAlphaScale;
            texel.a *= kernelRadiusScale;
        }

        const float values[4] = {texel.r, texel.g, texel.b, texel.a};
        for (uint32 component = 0; component < 4; ++component) {
            // NaN은 0이다(비교가 거짓 — 정의되지 않는 변환을 막는다).
            const float value = values[component];
            float clamped = value;
            if (!(value >= 0.0f)) {
                clamped = 0.0f;
                ++clampedCount;
            } else if (value > 1.0f) {
                clamped = 1.0f;
                ++clampedCount;
            }

            const auto quantized = static_cast<uint16>(clamped * QuantizeScale);
            out[position * 4 + component] =
                encoding == SubsurfaceAtlasEncoding::Unorm16
                    ? quantized
                    : platform::PlatformMath::FloatToHalf(static_cast<float>(quantized) *
                                                          Float16FromUnormScale);
        }
    }

    return Result<uint32>::Success(clampedCount);
}

} // namespace rocks::render

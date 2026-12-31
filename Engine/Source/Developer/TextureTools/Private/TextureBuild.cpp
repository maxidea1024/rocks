#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Base/NumericLimits.h>
#include <Core/Math/Float16.h>
#include <DeterministicMath/DeterministicMath.h>
#include <Platform/FloatingPointEnvironment.h>
#include <Platform/Memory.h>
#include <RasterCodec/RasterDistanceField.h>
#include "TextureBuildSteps.h"
#include "TextureUeMath.h"
#include "TextureImportInternal.h"

#include <TextureTools/TextureBlockEncode.h>
#include <TextureTools/TextureBuild.h>
#include <TextureTools/TextureFormatSelect.h>
#include <TextureTools/TextureImport.h>
#include <Texture/TextureSettingsCheck.h>

#include <math.h>

// 텍스처 빌드 구현이다(Docs/Design/AssetSystem 12.13절 — 규칙 12.5절·12.2절 1–5번, 출력 형식은
// 12.17.5절, UE 5.8 TextureCompressorModule.cpp와 같은 순서). 작업 픽셀은 float32 RGBA다. mip
// 평균·테두리는 UE와 같은 float 식, 재표본은 double 누적 후 float 저장이다. 곱과 합은 따로 써서
// FMA로 합쳐지지 않게 한다. 초월 함수는 DeterministicMath만 쓴다.
namespace rocks {

using graphics::PixelFormat;
namespace {

using texture_build_detail::Alpha;
using texture_build_detail::Blue;
using texture_build_detail::Channels;
using texture_build_detail::EncodeOptions;
using texture_build_detail::Green;
using texture_build_detail::Level;
using texture_build_detail::Red;
using texture_build_detail::build_adjust::AdjustLevel;
using texture_build_detail::build_adjust::AdjustParams;
using texture_build_detail::build_adjust::AdjustParamsFor;
using texture_build_detail::build_adjust::AlphaTransparent;
using texture_build_detail::build_adjust::ComputeBokehAlpha;
using texture_build_detail::build_adjust::SourceAlphaRange;
using texture_build_detail::build_encode::Clamp01NansTo0;
using texture_build_detail::build_encode::Encode;
using texture_build_detail::build_encode::EncodeLinear;
using texture_build_detail::build_encode::Replicate;
using texture_build_detail::build_mips::GenerateMipChain;
using texture_build_detail::build_mips::Half;
using texture_build_detail::build_mips::MipChainParams;
using texture_build_detail::build_mips::MipChainParamsFor;
using texture_build_detail::build_mips::NormalizeNormals;
using texture_build_detail::build_resize::DecodeSource;
using texture_build_detail::build_resize::Pad;
using texture_build_detail::build_resize::Resample;
using texture_build_detail::build_resize::RoundUpPowerOfTwo32;
// 최대 크기 상한이다(12.5절 4번 — UE GetMaximumDimensionOfNonVT).
constexpr uint32 MaxDimension2D = 16384;
// 숨김 CompressionSettings다(UE TC_LQ·TC_EncodedReflectionCapture — 12.4.1절).
constexpr uint8 HiddenCompressionLq = 13;
constexpr uint8 HiddenCompressionReflection = 14;

Result<void> Fail(TextureBuildFailure& out, AssetDiagnosticCode code, ErrorCode error,
                  uint64 detail) noexcept {
    out.code = code;
    out.error = error;
    out.detail = detail;
    return Result<void>::Failure(error);
}

Result<void> Fail(TextureBuildResult& out, AssetDiagnosticCode code, ErrorCode error,
                  uint64 detail) noexcept {
    return Fail(out.failure, code, error, detail);
}

Result<void> Warn(TextureBuildResult& out, const TextureBuildWarning& added) noexcept {
    for (const TextureBuildWarning& warning : out.warnings) {
        if (warning.code == added.code) {
            return Result<void>::Success();
        }
    }

    if (auto pushed = out.warnings.TryPushBack(added); !pushed) {
        return Fail(out, AssetDiagnosticCode::None, pushed.Error(), 0);
    }

    return Result<void>::Success();
}

// ---- 7. 쿠킹 편향(12.5절 7번 — UE CalculateLODBias) ----

uint32 FloorLog2(uint32 value) noexcept {
    uint32 log = 0;
    while (value > 1) {
        value >>= 1;
        ++log;
    }

    return log;
}

// UE FMath::CeilLogTwo다(0과 1은 0).
int32 CeilLog2(int32 value) noexcept {
    if (value <= 1) {
        return 0;
    }

    int32 log = 0;
    int64 power = 1;
    while (power < value) {
        power <<= 1;
        ++log;
    }

    return log;
}

// UE FMath::Clamp(x < 최소면 최소, 아니면 min(x, 최대))다.
int32 UeClamp(int32 value, int32 minimum, int32 maximum) noexcept {
    return value < minimum ? minimum : (value < maximum ? value : maximum);
}

// 버릴 상위 mip 수다(W·H = 사슬 mip 0의 X·Y, chain = 사슬 길이).
uint32 CookDroppedMips(const TextureBuildSettings& settings, uint32 width, uint32 height,
                       uint32 chain) noexcept {
    if (settings.mipGenSettings == TextureMipGenSettings::NoMipmaps) {
        return 0;
    }

    const int32 textureMaxLod = static_cast<int32>(FloorLog2(width > height ? width : height));
    // textureMaxLod − bias를 int64로 구해 int32 범위로 자른다(넘침 없이).
    const int64 lowered = int64{textureMaxLod} - settings.lodBias;
    const int32 target = lowered > NumericLimits<int32>::Max()   ? NumericLimits<int32>::Max()
                         : lowered < NumericLimits<int32>::Min() ? NumericLimits<int32>::Min()
                                                                 : static_cast<int32>(lowered);
    int32 wanted = UeClamp(target, CeilLog2(settings.minLodSize), CeilLog2(settings.maxLodSize));
    wanted = UeClamp(wanted, 0, textureMaxLod);
    const uint32 dropped = static_cast<uint32>(textureMaxLod - wanted);
    return dropped < chain - 1 ? dropped : chain - 1;
}

// 빌드가 처리하는 mip 생성 설정인지다(해석 뒤 값 — 12.18 TP1: Sharpen·Blur 포함, TP5a:
// LeaveExistingMips, TP6: Angular는 TextureCube만 — 그 밖은 해석이 SimpleAverage로 바꾼다).
bool BuildableMipGen(TextureMipGenSettings mipGen, TextureDimension dimension) noexcept {
    return mipGen != TextureMipGenSettings::FromTextureGroup &&
           (mipGen != TextureMipGenSettings::Angular || dimension == TextureDimension::TextureCube);
}

// Angular 사슬인지다(UE TCM 4617–4631 — 만들 mip이 있을 때만, 복사 mip은 1개).
bool AngularChain(const TextureBuildSettings& settings, uint32 chain) noexcept {
    return settings.mipGenSettings == TextureMipGenSettings::Angular &&
           settings.dimension == TextureDimension::TextureCube && chain > 1;
}

// 원본 mip m의 한 축 크기다(max(1, n >> m) — 32비트 이상 밀면 1).
constexpr uint32 SizeBits = 32;

uint32 SourceMipSize(uint32 size, uint32 mip) noexcept {
    const uint32 shifted = mip < SizeBits ? size >> mip : 0;
    return shifted == 0 ? 1 : shifted;
}

// 쓸 원본 mip 범위다(12.18 TP5a — UE BuildTextureMips StartMip·CopyCount, TCM 4304–4440).
struct SourceMipUse {
    // 쓸 원본 mip 수(LeaveExistingMips면 전부, 아니면 1 — PowerOfTwoMode가 크기를 바꾸면 1).
    uint32 used = 1;
    // 최대 크기 안에 드는 첫 mip(모두 넘으면 used − 1 — 그 mip을 줄인다).
    uint32 start = 0;
    // 원본 mip이 여럿인데 모두 최대 크기를 넘는지(넘으면 마지막 mip을 줄여 1개만 복사 — 원본 mip
    // 하나는 호출자가 판정한다).
    bool shrink = false;
};

// 최대 크기 축소가 mip 단계 경로인지다(UE TCM 4359–4360 — 새 경로이고 Volume·alpha coverage·
// PreserveBorder가 모두 아닐 때만 한 번 재표본한다).
bool MaxSizeStepPath(const TextureBuildSettings& settings) noexcept {
    return !settings.useNewMipFilter || settings.dimension == TextureDimension::Volume ||
           settings.alphaCoverage || settings.preserveBorder;
}

bool IsHidden(TextureCompressionSettings compression) noexcept {
    const uint8 value = static_cast<uint8>(compression);
    return value == HiddenCompressionLq || value == HiddenCompressionReflection;
}

// 크기 계획이다(BuildTexture와 TextureBuildTopMipSize가 같은 식을 쓴다): PowerOfTwoMode 대상, 최대
// 크기를 맞춘 mip 0, 사슬 길이, 버릴 상위 mip, 쿠킹 상위 mip.
struct SizePlan {
    uint32 targetX = 0;
    uint32 targetY = 0;
    uint32 targetZ = 1;
    bool pad = false;
    uint32 fitX = 0;
    uint32 fitY = 0;
    uint32 fitZ = 1;
    uint32 chain = 1;
    uint32 dropped = 0;
    uint32 topX = 0;
    uint32 topY = 0;
};

// 출력 한 변 상한이다(MaxDimension2D와 텍스처 maxTextureSize 가운데 작은 값).
uint64 OutputMaximumDimension(const TextureBuildSettings& settings) noexcept {
    uint64 maximum = MaxDimension2D;
    if (settings.maxTextureSize > 0 && static_cast<uint64>(settings.maxTextureSize) < maximum) {
        maximum = static_cast<uint64>(settings.maxTextureSize);
    }

    return maximum;
}

// 거리장 둘레 여백 둘의 texel 수다(거리장이 아니거나 spread가 상한을 넘으면 0 — 빌드가 거부한다).
uint64 DistanceFieldMargin(const TextureBuildSettings& settings) noexcept {
    return settings.distanceFieldSpread <= TextureDistanceFieldMaxSpread
               ? uint64{settings.distanceFieldSpread} * 2
               : 0;
}

// 최대 크기 축소가 맞출 처리 크기 상한이다. 거리장은 여백을 더한 출력이 출력 상한 안이도록
// 여백만큼 줄인다(12.18 TP8 — 상한이 여백 이하인 설정은 빌드가 InvalidSetting으로 거부하고,
// 여기서는 반복이 끝나도록 1로 둔다).
uint64 MaximumDimension(const TextureBuildSettings& settings) noexcept {
    const uint64 maximum = OutputMaximumDimension(settings);
    const uint64 margin = DistanceFieldMargin(settings);
    return maximum > margin ? maximum - margin : 1;
}

// 위도·경도 원본을 바꾼 6면 Cube의 빌드 설정이다(Renderer 28.10절 RS5h1 — 형식 RGBA32F, 한 변 UE
// ComputeLongLatCubemapExtents(가로, 최대 크기), 원본 mip 1, 나머지 칸 그대로). 바뀐 Cube는 한 변이
// 최대 크기 이하라 최대 크기 단계가 다시 줄이지 않는다(UE — longlat은 이 계산이 최대 크기를
// 대신한다). 위도·경도가 아니면 그대로다.
TextureBuildSettings EffectiveBuildSettings(const TextureBuildSettings& settings) noexcept {
    if (!settings.longLatCubemap) {
        return settings;
    }

    TextureBuildSettings cube = settings;
    const uint32 extent = texture_build_detail::build_angular::LongLatCubeExtent(
        settings.sizeX, MaximumDimension(settings));
    cube.format = TextureSourceFormat::RGBA32F;
    cube.sizeX = extent;
    cube.sizeY = extent;
    cube.numSlices = TextureCubeFaces;
    cube.sourceMips = 1;
    cube.longLatCubemap = false;
    return cube;
}

SourceMipUse SourceMipsFor(const TextureBuildSettings& settings, bool resized) noexcept {
    SourceMipUse use;
    const bool leave = settings.mipGenSettings == TextureMipGenSettings::LeaveExistingMips;
    use.used = leave && !resized && settings.sourceMips > 1 ? settings.sourceMips : 1;
    if (use.used == 1) {
        // 원본 mip 하나(PowerOfTwoMode 뒤 크기)는 호출자가 지금의 최대 크기 규칙으로 줄인다.
        return use;
    }

    const uint64 maximum = MaximumDimension(settings);
    while (use.start < use.used && (SourceMipSize(settings.sizeX, use.start) > maximum ||
                                    SourceMipSize(settings.sizeY, use.start) > maximum)) {
        ++use.start;
    }

    if (use.start == use.used) {
        use.start = use.used - 1;
        use.shrink = true;
    }

    return use;
}

SizePlan PlanSizes(const TextureBuildSettings& settings) noexcept {
    SizePlan plan;
    const bool volume = settings.dimension == TextureDimension::Volume;
    const TexturePowerOfTwoSetting mode = settings.powerOfTwoMode;
    const uint32 depth = volume ? settings.numSlices : 1;
    plan.targetX = settings.sizeX;
    plan.targetY = settings.sizeY;
    plan.targetZ = depth;
    plan.pad = mode == TexturePowerOfTwoSetting::PadToPowerOfTwo ||
               mode == TexturePowerOfTwoSetting::PadToSquarePowerOfTwo;
    const bool square = mode == TexturePowerOfTwoSetting::PadToSquarePowerOfTwo ||
                        mode == TexturePowerOfTwoSetting::StretchToSquarePowerOfTwo;
    if (plan.pad || mode == TexturePowerOfTwoSetting::StretchToPowerOfTwo ||
        mode == TexturePowerOfTwoSetting::StretchToSquarePowerOfTwo) {
        plan.targetX = RoundUpPowerOfTwo32(settings.sizeX);
        plan.targetY = RoundUpPowerOfTwo32(settings.sizeY);
        plan.targetZ = volume ? RoundUpPowerOfTwo32(depth) : depth;
        if (square) {
            uint32 larger = plan.targetX > plan.targetY ? plan.targetX : plan.targetY;
            larger = volume && plan.targetZ > larger ? plan.targetZ : larger;
            plan.targetX = larger;
            plan.targetY = larger;
            plan.targetZ = volume ? larger : depth;
        }

        // Stretch·Resize는 Volume Z를 바꾸지 않는다(12.5절 3번 — UE와 다름).
        if (!plan.pad) {
            plan.targetZ = depth;
        }
    } else if (mode == TexturePowerOfTwoSetting::ResizeToSpecificResolution) {
        plan.targetX = settings.resizeX != 0 ? settings.resizeX : settings.sizeX;
        plan.targetY = settings.resizeY != 0 ? settings.resizeY : settings.sizeY;
    }

    // 4. 최대 크기(UE MaxTextureResolution — X·Y만 본다, 2×2 단계 경로는 Volume Z도 반으로).
    // LeaveExistingMips는 최대 크기 안의 첫 원본 mip에서 시작한다(12.18 TP5a).
    const uint64 maximum = MaximumDimension(settings);
    const bool resized =
        plan.targetX != settings.sizeX || plan.targetY != settings.sizeY || plan.targetZ != depth;
    const SourceMipUse use = SourceMipsFor(settings, resized);
    plan.fitX = use.start == 0 ? plan.targetX : SourceMipSize(settings.sizeX, use.start);
    plan.fitY = use.start == 0 ? plan.targetY : SourceMipSize(settings.sizeY, use.start);
    plan.fitZ = use.start == 0 ? plan.targetZ : (volume ? SourceMipSize(depth, use.start) : depth);
    const bool stepPath = MaxSizeStepPath(settings);
    while (plan.fitX > maximum || plan.fitY > maximum) {
        plan.fitX = Half(plan.fitX);
        plan.fitY = Half(plan.fitY);
        plan.fitZ = stepPath && volume ? Half(plan.fitZ) : plan.fitZ;
    }

    // Downscale(12.18 TP3 — UE GetOutputMipInfo TCM 3735–3748, NoMipmaps인 Texture2D만 온다).
    if (settings.downscale > 1.0f) {
        texture_build_detail::build_downscale::DownscaleSizeFor(
            plan.fitX, plan.fitY, settings.downscale, settings.useNewMipFilter, plan.fitX,
            plan.fitY);
    }

    // 거리장은 상위 mip 둘레에 spread texel 여백을 둔다(12.18 TP8): fit는 거리장 단계 뒤 크기(처리
    // 크기 W·H + 2·spread)라 빌드의 사슬 대조(level 크기)와 형식 요청의 상위 mip 크기가 같은 값을
    // 본다. 처리 크기는 위에서 MaximumDimension(출력 상한 − 여백)에 맞췄다.
    const uint64 margin = DistanceFieldMargin(settings);
    plan.fitX += static_cast<uint32>(margin);
    plan.fitY += static_cast<uint32>(margin);

    uint32 longest = plan.fitX > plan.fitY ? plan.fitX : plan.fitY;
    longest = volume && plan.fitZ > longest ? plan.fitZ : longest;
    plan.chain =
        settings.mipGenSettings == TextureMipGenSettings::NoMipmaps ? 1 : FloorLog2(longest) + 1;
    // LeaveExistingMips인데 원본 mip이 1개면 출력도 1개다(UE — NoMipmaps처럼 쓰는 경우).
    if (settings.mipGenSettings == TextureMipGenSettings::LeaveExistingMips &&
        settings.sourceMips == 1) {
        plan.chain = 1;
    }

    // Angular 사슬은 2의 거듭제곱으로 내린 크기 1 << (사슬 − 1)부터다(12.18 TP6 — UE
    // GetOutputMipInfo는 반영하지 않는다, UE와 다른 점).
    if (AngularChain(settings, plan.chain)) {
        plan.fitX = 1u << (plan.chain - 1);
        plan.fitY = plan.fitX;
    }

    plan.dropped = CookDroppedMips(settings, plan.fitX, plan.fitY, plan.chain);
    plan.topX = plan.fitX;
    plan.topY = plan.fitY;
    for (uint32 mip = 0; mip < plan.dropped; ++mip) {
        plan.topX = Half(plan.topX);
        plan.topY = Half(plan.topY);
    }

    return plan;
}

// settings에서 형식 선택 입력을 만든다(12.17.5 3).
TextureFormatRequest FormatRequest(const TextureBuildSettings& settings,
                                   const SizePlan& plan) noexcept {
    TextureFormatRequest request;
    request.compression = settings.compression;
    request.srgb = settings.srgb;
    request.sourceFormat = settings.format;
    request.dimension = settings.dimension;
    request.lodGroup = settings.lodGroup;
    request.compressionNone = settings.compressionNone;
    request.compressionNoAlpha = settings.compressionNoAlpha;
    request.compressionForceAlpha = settings.compressionForceAlpha;
    request.pointFilter = settings.samplerPointFilter;
    request.topSizeX = plan.topX;
    request.topSizeY = plan.topY;
    request.compressionQuality = settings.compressionQuality;
    return request;
}

TextureFormatTarget FormatTarget(const TextureBuildSettings& settings) noexcept {
    TextureFormatTarget target;
    target.platform = static_cast<graphics::GraphicsPlatform>(settings.cookPlatform);
    target.backends = settings.cookBackends;
    target.norm16Supported = settings.norm16Supported;
    return target;
}

bool ValidSize(const TextureBuildSettings& settings) noexcept {
    return settings.format != TextureSourceFormat::Invalid && settings.sizeX != 0 &&
           settings.sizeY != 0 && settings.numSlices != 0;
}

Result<void> ChooseFormat(const TextureBuildSettings& settings, bool alphaTransparent,
                          TextureFormatChoice& choice) noexcept {
    if (!ValidSize(settings) || IsHidden(settings.compression)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 크기 계획은 빌드가 실제로 도는 설정(위도·경도면 6면 Cube)으로, 형식 요청의 원본 형식은 원래
    // 원본으로 한다(UE 기본 형식 선택 HasHDRSource — 28.10절).
    const SizePlan plan = PlanSizes(EffectiveBuildSettings(settings));
    return SelectTextureFormat(FormatRequest(settings, plan), FormatTarget(settings),
                               alphaTransparent, choice);
}

EncodeOptions EncodeOptionsFor(const TextureBuildSettings& settings,
                               const TextureFormatChoice& choice) noexcept {
    EncodeOptions options;
    (void)settings;
    options.alphaProfile = choice.alphaProfile;
    options.astcMode = choice.astcMode;
    options.clampUnit = choice.norm16Remapped;
    return options;
}

// 작업 픽셀 byte 수가 상한 안인지다(넘침 검사 포함).
bool WithinWorkingBytes(uint64 x, uint64 y, uint64 z, uint64 layers) noexcept {
    const uint64 limit = TextureBuildMaxWorkingBytes / (Channels * sizeof(float));
    if (x == 0 || y == 0 || z == 0 || layers == 0) {
        return true;
    }

    if (x > limit || y > limit / x) {
        return false;
    }

    const uint64 plane = x * y;
    if (z > limit / plane) {
        return false;
    }

    const uint64 volume = plane * z;
    return layers <= limit / volume;
}

} // namespace

bool TextureCompressionIgnoresSrgb(TextureCompressionSettings compression) noexcept {
    // UE bPreventSRGB(Texture.cpp 772–777): Alpha·Normalmap·Masks와 HDR류(UE IsHDR)다.
    switch (compression) {
    case TextureCompressionSettings::Normalmap:
    case TextureCompressionSettings::Masks:
    case TextureCompressionSettings::Alpha:
    case TextureCompressionSettings::HDR:
    case TextureCompressionSettings::HDR_Compressed:
    case TextureCompressionSettings::HalfFloat:
    case TextureCompressionSettings::SingleFloat:
    case TextureCompressionSettings::HDR_F32:
        return true;
    default:
        return false;
    }
}

usize TextureBuildWarnings(const TextureBuildSettings& settings, bool alphaTransparent,
                           TextureBuildWarning (&out)[TextureBuildMaxWarnings]) noexcept {
    usize count = 0;
    TextureFormatChoice choice;
    const bool chosen = static_cast<bool>(ChooseFormat(settings, alphaTransparent, choice));
    if (chosen && choice.srgbIgnored) {
        out[count++] = TextureBuildWarning{AssetDiagnosticCode::SrgbIgnored, 0};
    }

    // PreserveBorder Wrap(쓰는 축 — Volume은 Z도, mip이 없으면 테두리를 다시 쓰지 않는다).
    const bool volume = settings.dimension == TextureDimension::Volume;
    if (settings.preserveBorder && settings.mipGenSettings != TextureMipGenSettings::NoMipmaps &&
        (settings.addressX == TextureAddress::Wrap || settings.addressY == TextureAddress::Wrap ||
         (volume && settings.addressZ == TextureAddress::Wrap))) {
        out[count++] = TextureBuildWarning{AssetDiagnosticCode::PreserveBorderWithWrap, 0};
    }

    // 버린 Downscale(12.18 TP3 — UE TDD 1404–1410 경고, detail = 이유).
    if (settings.ignoredDownscale != 0.0f) {
        constexpr uint64 DownscaleIgnoredMips = 1;
        constexpr uint64 DownscaleIgnoredDimension = 2;
        out[count++] =
            TextureBuildWarning{AssetDiagnosticCode::DownscaleIgnored,
                                settings.mipGenSettings != TextureMipGenSettings::NoMipmaps
                                    ? DownscaleIgnoredMips
                                    : DownscaleIgnoredDimension};
    }

    for (usize index = 0; chosen && index < choice.warningCount; ++index) {
        out[count++] =
            TextureBuildWarning{choice.warnings[index].code, choice.warnings[index].detail};
    }

    return count;
}

TextureBuildOutputInfo TextureBuildOutput(const TextureBuildSettings& settings,
                                          bool alphaTransparent) noexcept {
    TextureBuildOutputInfo info;
    TextureFormatChoice choice;
    if (!ChooseFormat(settings, alphaTransparent, choice)) {
        return info;
    }

    info.pixelFormat = choice.pixelFormat;
    info.srgb = choice.srgb;
    info.encoding = choice.encoding;
    for (usize index = 0; index < 4; ++index) {
        info.swizzle[index] = choice.swizzle[index];
    }

    return info;
}

Result<void> TextureBuildTopMipSize(const TextureBuildSettings& settings, uint32& sizeX,
                                    uint32& sizeY) noexcept {
    if (!ValidSize(settings)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const SizePlan plan = PlanSizes(EffectiveBuildSettings(settings));
    sizeX = plan.topX;
    sizeY = plan.topY;
    return Result<void>::Success();
}

uint32 TextureBuildOutputSlices(const TextureBuildSettings& settings) noexcept {
    if (settings.dimension == TextureDimension::Volume) {
        return 1;
    }

    return settings.longLatCubemap ? TextureCubeFaces : settings.numSlices;
}

Result<void> ResolveTextureBuildSettings(const Texture& texture, TextureDimension dimension,
                                         const TextureLodGroupValues& group,
                                         TextureBuildSettings& out,
                                         TextureBuildResult& result) noexcept {
    result.failure = TextureBuildFailure{};
    const TextureSource& source = texture.source;
    if (source.format == TextureSourceFormat::Invalid || source.sizeX == 0 || source.sizeY == 0) {
        return Fail(result, AssetDiagnosticCode::InvalidSource, ErrorCode::InvalidArgument, 0);
    }

    const uint32 slices = source.numSlices;
    bool slicesOk = slices >= 1;
    switch (dimension) {
    case TextureDimension::Texture2D:
        slicesOk = slices == 1;
        break;
    case TextureDimension::TextureCube:
        // slice 1은 위도·경도 원본이다(UE IsLongLatCubemap — Renderer 28.10절 RS5h1).
        slicesOk = slices == TextureCubeFaces || slices == 1;
        break;
    case TextureDimension::TextureCubeArray:
        // CubeArray 위도·경도(slice가 6의 배수가 아님)는 후속이다(28.10절 — UE는 받는다).
        slicesOk = slices >= TextureCubeFaces && slices % TextureCubeFaces == 0;
        break;
    default:
        break;
    }

    if (!slicesOk) {
        return Fail(result, AssetDiagnosticCode::InvalidSource, ErrorCode::InvalidArgument, slices);
    }

    if (IsHidden(texture.compressionSettings)) {
        return Fail(result, AssetDiagnosticCode::InvalidSetting, ErrorCode::InvalidArgument,
                    static_cast<uint64>(texture.compressionSettings));
    }

    if (texture.powerOfTwoMode == TexturePowerOfTwoSetting::ResizeToSpecificResolution &&
        dimension != TextureDimension::Texture2D) {
        return Fail(result, AssetDiagnosticCode::InvalidSetting, ErrorCode::InvalidArgument,
                    static_cast<uint64>(texture.powerOfTwoMode));
    }

    TextureMipGenSettings mipGen = texture.mipGenSettings;
    if (mipGen == TextureMipGenSettings::FromTextureGroup) {
        mipGen = group.mipGenSettings;
    }

    // Angular는 Cube에만 뜻이 있다(UE GetMipGenSettings TextureLODSettings.cpp 417 — CubeArray도
    // SimpleAverage). Cube Angular는 Angular 필터다(12.18 TP6).
    if (mipGen == TextureMipGenSettings::Angular && dimension != TextureDimension::TextureCube) {
        mipGen = TextureMipGenSettings::SimpleAverage;
    }

    if (!BuildableMipGen(mipGen, dimension)) {
        return Fail(result, AssetDiagnosticCode::UnsupportedSetting, ErrorCode::Unsupported,
                    static_cast<uint64>(mipGen));
    }

    // 거리장(12.18 TP8 — Rocks 확장): Texture2D만이다. mip은 없다(거리는 상위 mip texel 단위).
    // 잘못된 spread·채널은 InvalidSetting이다(직접 고친 값 — 편집기는 Min·Max로 막는다).
    const Texture2D* plane2D = dimension == TextureDimension::Texture2D
                                   ? static_cast<const Texture2D*>(&texture)
                                   : nullptr;
    const bool distanceField = plane2D != nullptr && plane2D->distanceField;
    if (distanceField) {
        if (plane2D->distanceFieldSpread == 0 ||
            plane2D->distanceFieldSpread > TextureDistanceFieldMaxSpread ||
            plane2D->distanceFieldChannel > TextureDistanceFieldChannel::Blue) {
            return Fail(result, AssetDiagnosticCode::InvalidSetting, ErrorCode::InvalidArgument,
                        plane2D->distanceFieldSpread);
        }

        mipGen = TextureMipGenSettings::NoMipmaps;
    }

    // alpha coverage(UE GetTextureBuildSettings TDD 1159–1170 — 두 칸이 모두 켜져야 한다). 잘못된
    // 임계값은 UE가 check로 멈추는 값이다(12.18 TP1).
    const bool alphaCoverage =
        texture.doScaleMipsForAlphaCoverage != 0 &&
        (texture.alphaCoverageThresholds.x != 0.0 || texture.alphaCoverageThresholds.y != 0.0 ||
         texture.alphaCoverageThresholds.z != 0.0 || texture.alphaCoverageThresholds.w != 0.0);
    if (texture.doScaleMipsForAlphaCoverage != 0 &&
        !TextureAlphaCoverageThresholdsValid(texture.alphaCoverageThresholds)) {
        return Fail(result, AssetDiagnosticCode::InvalidSetting, ErrorCode::InvalidArgument, 0);
    }

    // CPU에서 읽는 Texture2D는 mip이 없다(UE GetTextureBuildSettings).
    const bool cpuAvailable = dimension == TextureDimension::Texture2D &&
                              texture.availability == TextureAvailability::CPU;
    if (cpuAvailable) {
        mipGen = TextureMipGenSettings::NoMipmaps;
    }

    out = TextureBuildSettings{};
    out.dimension = dimension;
    out.format = source.format;
    out.sizeX = source.sizeX;
    out.sizeY = source.sizeY;
    out.numSlices = slices;
    out.sourceMips = source.numMips;
    out.longLatCubemap = dimension == TextureDimension::TextureCube && slices == 1;
    // 거리장은 R16F(HalfFloat — 값을 자르지 않는다)이고 덮임은 데이터라 선형으로 읽는다.
    out.compression =
        distanceField ? TextureCompressionSettings::HalfFloat : texture.compressionSettings;
    out.srgb = !distanceField && texture.srgb != 0;
    out.useLegacyGamma = texture.useLegacyGamma != 0;
    // 거리장 덮임은 저장 값 그대로다(sRGB 부호화 덮어쓰기도 쓰지 않는다 — 12.18 TP8).
    out.encodingOverride =
        distanceField ? TextureSourceEncoding::None : texture.sourceColorSettings.encodingOverride;
    out.flipGreenChannel = texture.flipGreenChannel != 0;
    out.powerOfTwoMode = texture.powerOfTwoMode;
    out.paddingColor = texture.paddingColor;
    out.padWithBorderColor = texture.padWithBorderColor;
    out.resizeX =
        texture.resizeDuringBuildX > 0 ? static_cast<uint32>(texture.resizeDuringBuildX) : 0;
    out.resizeY =
        texture.resizeDuringBuildY > 0 ? static_cast<uint32>(texture.resizeDuringBuildY) : 0;
    out.mipGenSettings = mipGen;
    out.preserveBorder = texture.preserveBorder != 0;
    out.useNewMipFilter = texture.useNewMipFilter;
    // 거리장은 mip이 없어 alpha coverage가 효과가 없다 — 키를 정규화하려고 끈다.
    out.alphaCoverage = alphaCoverage && !distanceField;
    if (out.alphaCoverage) {
        out.alphaCoverageThresholds = Vec4{static_cast<float>(texture.alphaCoverageThresholds.x),
                                           static_cast<float>(texture.alphaCoverageThresholds.y),
                                           static_cast<float>(texture.alphaCoverageThresholds.z),
                                           static_cast<float>(texture.alphaCoverageThresholds.w)};
    }
    // 색 보정·chroma key(UE TDD 1148–1155·1349–1351 — 그대로).
    out.adjustBrightness = texture.adjustBrightness;
    out.adjustBrightnessCurve = texture.adjustBrightnessCurve;
    out.adjustVibrance = texture.adjustVibrance;
    out.adjustSaturation = texture.adjustSaturation;
    out.adjustRGBCurve = texture.adjustRGBCurve;
    out.adjustHue = texture.adjustHue;
    out.adjustMinAlpha = texture.adjustMinAlpha;
    out.adjustMaxAlpha = texture.adjustMaxAlpha;
    out.chromaKey = texture.chromaKeyTexture;
    out.chromaKeyThreshold = texture.chromaKeyThreshold;
    out.chromaKeyColor = texture.chromaKeyColor;
    out.normalizeNormals = !distanceField && texture.normalizeNormals != 0 &&
                           texture.compressionSettings == TextureCompressionSettings::Normalmap;
    // 합은 int32 범위로 자른다(넘침 없이 — 편향은 사슬 길이로 다시 잘린다).
    const int64 bias = int64{texture.lodBias} + group.lodBias;
    out.lodBias = bias > NumericLimits<int32>::Max()   ? NumericLimits<int32>::Max()
                  : bias < NumericLimits<int32>::Min() ? NumericLimits<int32>::Min()
                                                       : static_cast<int32>(bias);
    out.maxTextureSize = texture.maxTextureSize;
    out.minLodSize = group.minLodSize;
    out.maxLodSize = group.maxLodSize;
    // CPU에서 읽는 텍스처는 압축하지 않는다(12.17.5 2 — UE는 GPU 자리표시를 BC1로 쿠킹하고 CPU
    // 사본을 따로 두지만 Rocks는 플랫폼 데이터가 CPU 사본이라 읽을 수 있어야 한다).
    out.compressionNone = texture.compressionNone != 0 || cpuAvailable;
    out.compressionNoAlpha = texture.compressionNoAlpha != 0;
    out.compressionForceAlpha = texture.compressionForceAlpha != 0;
    out.compressionQuality = texture.compressionQuality;
    // YCoCg 블록 스케일은 층 0 형식 설정 — 텍스처 자신의 칸이다(UE TDD 874·GetLayerFormatSettings,
    // 12.18 TP7).
    out.applyYCoCgBlockScale = !distanceField && texture.compressionYCoCg != 0;
    if (distanceField) {
        out.distanceFieldSpread = plane2D->distanceFieldSpread;
        out.distanceFieldChannel = plane2D->distanceFieldChannel;
    }

    out.lodGroup = texture.lodGroup;
    // 합성(12.18 TP4 — UE TDD 1332–1337·TextureDerivedDataTask 1374–1378): 참조 텍스처가 있고
    // 모드가 켜졌으면 텍스처 값이다. CPU에서 읽는 텍스처는 합성 데이터를 만들지 않는다. 참조 원본이
    // 없으면 처리기가 Disabled로 바꾸고 원본 기술을 채운다.
    // 거리장은 합성하지 않는다(합성은 채널을 바꿔 거리 값을 망친다 — 12.18 TP8).
    if (!texture.compositeTexture.Handle().IsNull() &&
        texture.compositeTextureMode != TextureCompositeMode::Disabled && !cpuAvailable &&
        !distanceField) {
        out.compositeMode = texture.compositeTextureMode;
        out.compositePower = texture.compositePower;
    }

    // Downscale(12.18 TP3 — UE GetDownscaleOptions·TDD 1389–1407): 그룹 값은 [1, 8], 그룹 옵션
    // Default는 옛 경로면 SimpleAverage, 텍스처 값이 1 미만이면 그룹 값, 텍스처 옵션 Default는 그룹
    // 옵션이다. NoMipmaps인 Texture2D만 쓰고 그 밖은 1이 아닌 값을 경고 입력으로 남긴다.
    {
        const float groupDownscale = texture_build_detail::UeClampFloat(
            group.downscale, 1.0f, texture_build_detail::build_downscale::MaxDownscaleRatio);
        TextureDownscaleOptions groupOptions = group.downscaleOptions;
        if (groupOptions == TextureDownscaleOptions::Default && !texture.useNewMipFilter) {
            groupOptions = TextureDownscaleOptions::SimpleAverage;
        }

        float downscale = texture.downscale.Resolve(group.profile);
        if (downscale < 1.0f) {
            downscale = groupDownscale;
        }

        TextureDownscaleOptions options = texture.downscaleOptions;
        if (options == TextureDownscaleOptions::Default) {
            options = groupOptions;
        }

        if (mipGen == TextureMipGenSettings::NoMipmaps &&
            dimension == TextureDimension::Texture2D) {
            out.downscale = downscale;
            out.downscaleOptions = options;
        } else if (downscale != 1.0f) {
            out.ignoredDownscale = downscale;
        }
    }

    // 주소(12.4.2절): texture는 dimension의 클래스다(호출자 계약 — 쿠킹이 타입으로 정한다).
    switch (dimension) {
    case TextureDimension::Texture2D: {
        const auto& plane = static_cast<const Texture2D&>(texture);
        out.addressX = plane.addressX;
        out.addressY = plane.addressY;
        out.addressZ = TextureAddress::Clamp;
        break;
    }
    case TextureDimension::Texture2DArray: {
        const auto& array = static_cast<const Texture2DArray&>(texture);
        out.addressX = array.addressX;
        out.addressY = array.addressY;
        out.addressZ = array.addressZ;
        break;
    }
    case TextureDimension::Volume: {
        const auto& volume = static_cast<const VolumeTexture&>(texture);
        out.addressX = volume.addressMode;
        out.addressY = volume.addressMode;
        out.addressZ = volume.addressMode;
        break;
    }
    default:
        out.addressX = TextureAddress::Clamp;
        out.addressY = TextureAddress::Clamp;
        out.addressZ = TextureAddress::Clamp;
        break;
    }

    return Result<void>::Success();
}

namespace {

// 빌드 검사의 byte 수다. 크기만 묻는 DescribeTextureLinear은 byte를 갖지 않으므로 대조하지 않는다.
struct SourceByteCounts {
    bool checkSource = false;
    uint64 source = 0;
    bool checkComposite = false;
    uint64 composite = 0;
};

// 검사가 정한 크기 계획과 형식이다(형식은 원본 알파 판정 전 — 불투명).
struct CheckedBuild {
    SizePlan plan;
    TextureFormatRequest request;
    TextureFormatTarget target;
    TextureFormatChoice choice;
};

// 위도·경도 원본 모양(Cube, slice 1, mip 수)과 두 크기의 작업 byte를 본다(Renderer 28.10절).
// 오류는 BuildTexture와 같다.
Result<void> CheckLongLat(const TextureBuildSettings& settings, const TextureBuildSettings& cube,
                          const SourceByteCounts& bytes, TextureBuildFailure& out) noexcept {
    const uint32 longest = settings.sizeX > settings.sizeY ? settings.sizeX : settings.sizeY;
    const bool shaped = settings.dimension == TextureDimension::TextureCube &&
                        settings.numSlices == 1 &&
                        settings.format != TextureSourceFormat::Invalid && settings.sizeX != 0 &&
                        settings.sizeY != 0 && settings.sourceMips != 0 &&
                        settings.sourceMips <= FloorLog2(longest) + 1;
    if (!shaped ||
        (bytes.checkSource && TextureSourceBytes(settings.format, settings.sizeX, settings.sizeY, 1,
                                                 settings.sourceMips, false) != bytes.source)) {
        return Fail(out, AssetDiagnosticCode::InvalidSource, ErrorCode::InvalidArgument,
                    bytes.source);
    }

    if (!WithinWorkingBytes(settings.sizeX, settings.sizeY, 1, 1) ||
        !WithinWorkingBytes(cube.sizeX, cube.sizeY, 1, TextureCubeFaces)) {
        return Fail(out, AssetDiagnosticCode::InvalidSource, ErrorCode::CapacityExceeded,
                    bytes.source);
    }

    return Result<void>::Success();
}

// 픽셀을 읽지 않고 판정하는 빌드 검사 전부다. 크기 계획과 형식을 checked에 둔다. 빌드 본문과
// DescribeTextureLinear이 함께 불러 같은 설정에 같은 오류를 낸다. settings는 유효 설정(위도·경도면
// 6면 Cube), formatSettings는 형식 선택의 설정(위도·경도면 원래 설정)이다.
Result<void> CheckBuildSettings(const TextureBuildSettings& settings,
                                const TextureBuildSettings& formatSettings,
                                const SourceByteCounts& bytes, CheckedBuild& checked,
                                TextureBuildFailure& out) noexcept {
    const bool volume = settings.dimension == TextureDimension::Volume;
    const bool cube = settings.dimension == TextureDimension::TextureCube ||
                      settings.dimension == TextureDimension::TextureCubeArray;
    if (IsHidden(settings.compression)) {
        return Fail(out, AssetDiagnosticCode::InvalidSetting, ErrorCode::InvalidArgument,
                    static_cast<uint64>(settings.compression));
    }

    // 원본 검사(byte 수는 넘침 없이 — 각 인자가 32비트라 64비트 곱이 넘치지 않는다).
    const uint64 texelBytes = TextureSourceTexelBytes(settings.format);
    const uint64 plane = uint64{settings.sizeX} * settings.sizeY;
    const bool sized = settings.format != TextureSourceFormat::Invalid && settings.sizeX != 0 &&
                       settings.sizeY != 0 && settings.numSlices != 0 &&
                       plane <= NumericLimits<uint64>::Max() / settings.numSlices / texelBytes;
    // 원본 mip 수는 1 이상 전체 사슬 길이 이하이고 byte는 mip 사슬 합이다(12.18 TP5a).
    uint32 sourceLongest = settings.sizeX > settings.sizeY ? settings.sizeX : settings.sizeY;
    sourceLongest =
        volume && settings.numSlices > sourceLongest ? settings.numSlices : sourceLongest;
    const bool mipsOk =
        settings.sourceMips != 0 && sized && settings.sourceMips <= FloorLog2(sourceLongest) + 1;
    if (!sized || !mipsOk ||
        (bytes.checkSource &&
         TextureSourceBytes(settings.format, settings.sizeX, settings.sizeY, settings.numSlices,
                            settings.sourceMips, volume) != bytes.source)) {
        return Fail(out, AssetDiagnosticCode::InvalidSource, ErrorCode::InvalidArgument,
                    bytes.source);
    }

    if (cube && settings.sizeX != settings.sizeY) {
        return Fail(out, AssetDiagnosticCode::InvalidSource, ErrorCode::InvalidArgument,
                    settings.sizeX);
    }

    // 직접 채운 설정도 Resolve와 같은 규칙을 지킨다(slice 수·mipGen 셋).
    const uint32 slices = settings.numSlices;
    const bool slicesOk =
        settings.dimension == TextureDimension::Texture2D          ? slices == 1
        : settings.dimension == TextureDimension::TextureCube      ? slices == TextureCubeFaces
        : settings.dimension == TextureDimension::TextureCubeArray ? slices % TextureCubeFaces == 0
                                                                   : true;
    if (!slicesOk) {
        return Fail(out, AssetDiagnosticCode::InvalidSource, ErrorCode::InvalidArgument, slices);
    }

    if (!BuildableMipGen(settings.mipGenSettings, settings.dimension)) {
        return Fail(out, AssetDiagnosticCode::UnsupportedSetting, ErrorCode::Unsupported,
                    static_cast<uint64>(settings.mipGenSettings));
    }

    // 합성 원본은 설정의 원본 기술과 byte 수가 맞아야 한다(12.18 TP4).
    const bool compositing = settings.compositeMode != TextureCompositeMode::Disabled;
    if (compositing) {
        const uint64 texelBytes = TextureSourceTexelBytes(settings.compositeFormat);
        const uint64 expected = texelBytes * settings.compositeSizeX * settings.compositeSizeY *
                                settings.compositeSlices;
        if (expected == 0 || (bytes.checkComposite && bytes.composite != expected)) {
            return Fail(out, AssetDiagnosticCode::InvalidSource, ErrorCode::InvalidArgument,
                        bytes.composite);
        }

        if (!WithinWorkingBytes(settings.compositeSizeX, settings.compositeSizeY, 1,
                                settings.compositeSlices)) {
            return Fail(out, AssetDiagnosticCode::InvalidSource, ErrorCode::CapacityExceeded,
                        bytes.composite);
        }
    }

    // Downscale은 NoMipmaps인 Texture2D만이고 옛 경로 옵션 Default는 해석이 바꾼 뒤라 오지
    // 않는다(12.18 TP3 — UE check·GetOutputMipInfo 오류).
    if (settings.downscale > 1.0f &&
        (settings.mipGenSettings != TextureMipGenSettings::NoMipmaps ||
         settings.dimension != TextureDimension::Texture2D ||
         (!settings.useNewMipFilter &&
          settings.downscaleOptions == TextureDownscaleOptions::Default))) {
        return Fail(out, AssetDiagnosticCode::InvalidSetting, ErrorCode::InvalidArgument,
                    static_cast<uint64>(settings.downscaleOptions));
    }

    // 거리장(12.18 TP8)은 Texture2D·HalfFloat·NoMipmaps·선형(덮임은 데이터)이고 채널을 바꾸는
    // 단계(합성·법선 정규화·YCoCg)와 함께 쓰지 않는다. 직접 채운 설정도 해석과 같은 규칙이다.
    const bool distanceField = settings.distanceFieldSpread != 0;
    if (distanceField &&
        (settings.dimension != TextureDimension::Texture2D ||
         settings.compression != TextureCompressionSettings::HalfFloat ||
         settings.mipGenSettings != TextureMipGenSettings::NoMipmaps || settings.srgb ||
         settings.encodingOverride == TextureSourceEncoding::sRGB ||
         settings.distanceFieldSpread > TextureDistanceFieldMaxSpread ||
         settings.distanceFieldChannel > TextureDistanceFieldChannel::Blue || compositing ||
         settings.normalizeNormals || settings.applyYCoCgBlockScale ||
         OutputMaximumDimension(settings) <= DistanceFieldMargin(settings))) {
        return Fail(out, AssetDiagnosticCode::InvalidSetting, ErrorCode::InvalidArgument,
                    settings.distanceFieldSpread);
    }

    // PowerOfTwoMode 대상 크기(UE GetPowerOfTwoTargetTextureSize — 작업 byte를 먼저 판정한다).
    const uint32 depth = volume ? settings.numSlices : 1;
    const uint32 layers = volume ? 1 : settings.numSlices;
    checked.plan = PlanSizes(settings);
    const SizePlan& plan = checked.plan;
    const uint32 targetX = plan.targetX;
    const uint32 targetY = plan.targetY;
    const uint32 targetZ = plan.targetZ;
    if (cube && targetX != targetY) {
        return Fail(out, AssetDiagnosticCode::InvalidSetting, ErrorCode::InvalidArgument,
                    static_cast<uint64>(settings.powerOfTwoMode));
    }

    const uint32 widestX = targetX > settings.sizeX ? targetX : settings.sizeX;
    const uint32 widestY = targetY > settings.sizeY ? targetY : settings.sizeY;
    const uint32 deepest = targetZ > depth ? targetZ : depth;
    if (!WithinWorkingBytes(widestX, widestY, deepest, layers)) {
        return Fail(out, AssetDiagnosticCode::InvalidSource, ErrorCode::CapacityExceeded,
                    bytes.source);
    }

    // 거리장의 넓힌 격자(계획의 상위 mip)는 거리장 한 변 상한(출력 상한이 맞춰 두지만 계약으로 다시
    // 본다)과 작업 byte 상한 안이어야 한다. 거리장 단계는 결과 Level에 덮임·거리 격자와 RasterCodec
    // 작업 버퍼(화소당 16 byte)를 더 쓴다. 원래 처리 Level(16)·덮임과 거리(8)·RasterCodec(16)·결과
    // Level(16)이 함께 사는 정점이 넓힌 격자 기준 화소당 56 byte 이하라 Level 넷 몫으로 판정한다.
    constexpr uint32 DistanceFieldWorkingLevels = 4;
    if (distanceField &&
        (plan.fitX > raster::MaxDistanceFieldDimension ||
         plan.fitY > raster::MaxDistanceFieldDimension ||
         !WithinWorkingBytes(plan.fitX, plan.fitY, 1, DistanceFieldWorkingLevels))) {
        return Fail(out, AssetDiagnosticCode::InvalidSource, ErrorCode::CapacityExceeded,
                    uint64{plan.fitX} * plan.fitY);
    }

    // 형식 선택 입력이 맞는지 먼저 본다(대상 backend의 보장 대체가 없으면 InvalidSetting — TD12).
    checked.request = FormatRequest(formatSettings, plan);
    checked.target = FormatTarget(formatSettings);
    if (!SelectTextureFormat(checked.request, checked.target, false, checked.choice)) {
        return Fail(out, AssetDiagnosticCode::InvalidSetting, ErrorCode::InvalidArgument,
                    settings.cookBackends);
    }

    // 거리장은 R16F만이다(12.18 TP8 6 — 로드 검증이 요구한다). 형식 대체가 다른 형식을 고르면
    // 조용히 다른 형식으로 쿠킹하지 않고 실패한다.
    if (distanceField && checked.choice.pixelFormat != PixelFormat::R16Float) {
        return Fail(out, AssetDiagnosticCode::InvalidSetting, ErrorCode::InvalidArgument,
                    static_cast<uint64>(checked.choice.pixelFormat));
    }

    // LeaveExistingMips면 PowerOfTwoMode가 크기를 바꾸지 못한다(UE TCM 4181–4194, 바꾸면 mip 0만
    // 쓴다).
    if (settings.mipGenSettings == TextureMipGenSettings::LeaveExistingMips &&
        (targetX != settings.sizeX || targetY != settings.sizeY || targetZ != depth)) {
        return Fail(out, AssetDiagnosticCode::InvalidSetting, ErrorCode::InvalidArgument,
                    static_cast<uint64>(settings.powerOfTwoMode));
    }

    return Result<void>::Success();
}

} // namespace

// 빌드 본문이다(결정적 부동소수 환경 안에서 불린다 — BuildTexture·BuildTextureLinear).
// formatSettings는 형식 선택·경고의 설정이다(보통 settings, 위도·경도면 원래 설정 — 28.10절).
// converted가 있으면 원본 mip 0은 sourcePixels 대신 이미 푼 면(settings 크기·slice)이다. linear면
// 쿠킹 편향을 하지 않고 mip 전부를 RGBA32F 선형으로 낸다(12.13.1절). channels는 그때의 채널이다.
static Result<void> BuildTextureBody(Allocator& allocator, const TextureBuildSettings& settings,
                                     Span<const uint8> sourcePixels, TextureBuildResult& out,
                                     const TextureBuildExecution& execution,
                                     const TextureCompositeSource* composite,
                                     const TextureBuildSettings& formatSettings, Level* converted,
                                     bool linear, TextureLinearChannels channels) noexcept {
    out.mips.Clear();
    out.warnings.Clear();
    out.failure = TextureBuildFailure{};
    out.pixelFormat = graphics::PixelFormat::Unknown;
    // 병렬에는 helper 작업을 할당할 scratch가 필요하다(일을 하기 전에 거부한다 — 12.17.9 3).
    if (execution.scheduler != nullptr && execution.scratch == nullptr) {
        return Fail(out, AssetDiagnosticCode::None, ErrorCode::InvalidArgument, 0);
    }
    out.srgb = false;
    CheckedBuild checked;
    const SourceByteCounts counts{converted == nullptr, sourcePixels.Size(), true,
                                  composite == nullptr ? 0 : composite->pixels.Size()};
    if (auto valid = CheckBuildSettings(settings, formatSettings, counts, checked, out.failure);
        !valid) {
        return valid;
    }

    const bool volume = settings.dimension == TextureDimension::Volume;
    const bool compositing = settings.compositeMode != TextureCompositeMode::Disabled;
    const bool distanceField = settings.distanceFieldSpread != 0;
    const SizePlan& plan = checked.plan;
    const uint32 targetX = plan.targetX;
    const uint32 targetY = plan.targetY;
    const uint32 targetZ = plan.targetZ;
    const bool pad = plan.pad;
    const TextureFormatRequest& request = checked.request;
    const TextureFormatTarget& target = checked.target;
    TextureFormatChoice choice = checked.choice;

    // 1. 선형화(원본 byte는 mip 사슬 전체 — 12.18 TP5a, mip 0부터 차례로).
    const uint32 sourceDepth = settings.numSlices;
    // 원본 mip m을 푼다(크기 max(1, n >> m), Volume은 깊이도).
    const auto decodeMip = [&](uint32 mip, Level& into) noexcept {
        TextureBuildSettings mipSettings = settings;
        mipSettings.sizeX = SourceMipSize(settings.sizeX, mip);
        mipSettings.sizeY = SourceMipSize(settings.sizeY, mip);
        mipSettings.numSlices =
            volume ? SourceMipSize(settings.numSlices, mip) : settings.numSlices;
        const uint64 offset = TextureSourceBytes(settings.format, settings.sizeX, settings.sizeY,
                                                 sourceDepth, mip, volume);
        const uint64 bytes =
            TextureSourceBytes(settings.format, mipSettings.sizeX, mipSettings.sizeY,
                               mipSettings.numSlices, 1, volume);
        return DecodeSource(
            mipSettings, sourcePixels.Slice(static_cast<usize>(offset), static_cast<usize>(bytes)),
            into);
    };

    Level level(allocator);
    if (converted != nullptr) {
        level = rocks::Move(*converted);
    } else if (auto decoded = decodeMip(0, level); !decoded) {
        return Fail(out, AssetDiagnosticCode::None, decoded.Error(), 0);
    }

    // 알파 판정(AutoDXT·BC7일 때만 — TextureFormatNeedsAlpha): 원본 mip 0의 모든
    // slice(PowerOfTwoMode·크기 조정 전)의 알파 min·max다 — UE 주 경로의 원본 층
    // ColorMin·ColorMax(TextureDerivedData.cpp 886–894 → DetermineAlphaChannelTransparency, 층 값은
    // mip 0만 — Texture.cpp 4921)와 같은 대상이고, chroma key·Bokeh·보정의 알파 Lerp를 반영한다
    // (12.17.5 3, 12.18 TP2b — 처리 뒤 그림은 다시 보지 않는다).
    const AdjustParams adjust = AdjustParamsFor(settings);
    const bool bokeh = settings.lodGroup == TextureGroup::Bokeh;
    const bool alphaTransparent = TextureFormatNeedsAlpha(request, target) &&
                                  AlphaTransparent(adjust, bokeh, SourceAlphaRange(level));

    // 3. PowerOfTwoMode(LeaveExistingMips인데 크기가 바뀌는 설정은 검사가 거부했다).
    const bool leaveExisting = settings.mipGenSettings == TextureMipGenSettings::LeaveExistingMips;
    const bool resized =
        targetX != level.width || targetY != level.height || targetZ != level.depth;
    if (resized) {
        Result<void> changed = Result<void>::Success();
        if (pad) {
            // 채움 색은 8비트 sRGB로 디코딩한다(UE FLinearColor(FColor) — 원본 형식과 무관, UE 표·
            // 역수 곱 — 12.18 TP2a).
            const Color color = settings.paddingColor;
            const float fill[Channels] = {texture_build_detail::UeSrgbToLinearTable[color.r],
                                          texture_build_detail::UeSrgbToLinearTable[color.g],
                                          texture_build_detail::UeSrgbToLinearTable[color.b],
                                          texture_build_detail::UeUnorm8ToFloat(color.a)};
            changed =
                Pad(allocator, level, targetX, targetY, targetZ, settings.padWithBorderColor, fill);
        } else {
            changed = Resample(allocator, level, targetX, targetY);
        }

        if (!changed) {
            return Fail(out, AssetDiagnosticCode::None, changed.Error(), 0);
        }
    }

    const MipChainParams mipParams = MipChainParamsFor(settings);
    // 4. 최대 크기(UE MaxTextureResolution — X·Y만 본다). LeaveExistingMips는 최대 크기 안의 첫
    // 원본 mip에서 시작하고, 모두 넘으면 마지막 원본 mip을 줄인다(12.18 TP5a — TCM 4304–4440).
    const uint64 maximum = MaximumDimension(settings);
    const SourceMipUse use = SourceMipsFor(settings, resized);
    if (use.start != 0) {
        if (auto decoded = decodeMip(use.start, level); !decoded) {
            return Fail(out, AssetDiagnosticCode::None, decoded.Error(), 0);
        }
    }

    const bool shrink =
        use.used == 1 ? level.width > maximum || level.height > maximum : use.shrink;
    if (shrink) {
        uint32 fitX = level.width;
        uint32 fitY = level.height;
        while (fitX > maximum || fitY > maximum) {
            fitX = Half(fitX);
            fitY = Half(fitY);
        }

        if (!MaxSizeStepPath(settings)) {
            if (auto resampled = Resample(allocator, level, fitX, fitY); !resampled) {
                return Fail(out, AssetDiagnosticCode::None, resampled.Error(), 0);
            }
        } else {
            // 단계 경로(UE TCM 4404–4426): GenerateMipChain(…, 1)을 한 단계씩 — 단계마다 텍스처의
            // mip 필터·주소 방식·alpha coverage(목표는 그 단계 입력에서)·테두리 다시 쓰기를 쓴다.
            while (level.width > maximum || level.height > maximum) {
                Array<Level> next(allocator);
                if (auto reserved = next.TryReserve(1); !reserved) {
                    return Fail(out, AssetDiagnosticCode::None, reserved.Error(), 0);
                }

                if (auto made = GenerateMipChain(allocator, mipParams, level, 1, next, execution);
                    !made) {
                    return Fail(out, AssetDiagnosticCode::None, made.Error(), 0);
                }

                level = rocks::Move(next[0]);
            }
        }
    }

    // 복사한 원본 mip마다(UE TCM 4504–4607): Downscale(최대 크기를 거친 원본 mip — 12.18 TP3) →
    // 색 보정 → Bokeh 알파 → FlipGreen(TP-D2).
    const auto processMip = [&](Level& mip) noexcept -> Result<void> {
        if (auto downscaled = texture_build_detail::build_downscale::Downscale(
                allocator, mip, settings.downscale, settings.downscaleOptions,
                settings.useNewMipFilter, execution);
            !downscaled) {
            return downscaled;
        }

        if (auto adjusted = AdjustLevel(adjust, mip, execution); !adjusted) {
            return adjusted;
        }

        if (bokeh) {
            if (auto computed = ComputeBokehAlpha(allocator, mip, execution); !computed) {
                return computed;
            }
        }

        // flipGreen(UE — Pad·Stretch·최대 크기를 거친 mip에서 G = 1 − Clamp(G, 0, 1)).
        if (settings.flipGreenChannel) {
            for (usize index = 0; index < mip.texels.Size(); index += Channels) {
                mip.texels[index + Green] = 1.0f - Clamp01NansTo0(mip.texels[index + Green]);
            }
        }

        return Result<void>::Success();
    };

    if (auto processed = processMip(level); !processed) {
        return Fail(out, AssetDiagnosticCode::None, processed.Error(), 0);
    }

    // 5a. 거리장(12.18 TP8 — 처리한 상위 mip을 넓힌 거리장 한 장으로 바꾼다, 사슬은 1). 경계가 없는
    // 덮임(InvalidArgument)은 원본 내용의 문제라 InvalidSource다.
    if (distanceField) {
        if (auto built = texture_build_detail::build_distance_field::BuildDistanceFieldLevel(
                allocator, level, settings.distanceFieldSpread, settings.distanceFieldChannel);
            !built) {
            return Fail(out,
                        built.Error() == ErrorCode::InvalidArgument
                            ? AssetDiagnosticCode::InvalidSource
                            : AssetDiagnosticCode::None,
                        built.Error(), settings.distanceFieldSpread);
        }
    }

    const bool noMips = settings.mipGenSettings == TextureMipGenSettings::NoMipmaps;

    // 5. mip 사슬(Volume은 Z 포함 — NoMipmaps는 mip 0만, LeaveExistingMips 1 mip 원본도 1).
    uint32 longest = level.width > level.height ? level.width : level.height;
    longest = volume && level.depth > longest ? level.depth : longest;
    uint32 chain = noMips ? 1 : FloorLog2(longest) + 1;
    if (leaveExisting && settings.sourceMips == 1) {
        chain = 1;
    }

    const uint32 copies = noMips || !leaveExisting || shrink ? 1 : use.used - use.start;
    // Angular 사슬의 mip 0 크기는 1 << (사슬 − 1)이다(12.18 TP6).
    const bool angular = AngularChain(settings, chain);
    const uint32 topX = angular ? 1u << (chain - 1) : level.width;
    const uint32 topY = angular ? topX : level.height;
    const uint32 topZ = volume ? level.depth : 1;
    const uint32 dropped = CookDroppedMips(settings, topX, topY, chain);
    // 크기 계획과 실제 사슬이 같아야 한다(상위 mip 크기 규칙이 이 값으로 형식을 골랐다).
    if (chain != plan.chain || dropped != plan.dropped || topX != plan.fitX || topY != plan.fitY ||
        topZ != plan.fitZ || copies > chain) {
        return Fail(out, AssetDiagnosticCode::None, ErrorCode::InvalidArgument, 0);
    }
    // 선형 출력은 쿠킹 편향 없이 mip 전부다(UE 에디터 자원 — 편향은 쿠킹 저장 때만).
    const uint32 firstOutput = linear ? 0u : dropped;
    if (auto reserved = out.mips.TryReserve(chain - firstOutput); !reserved) {
        return Fail(out, AssetDiagnosticCode::None, reserved.Error(), 0);
    }

    Array<Level> mips(allocator);
    if (auto reserved = mips.TryReserve(chain); !reserved) {
        return Fail(out, AssetDiagnosticCode::None, reserved.Error(), 0);
    }

    (void)mips.TryPushBack(rocks::Move(level));
    // 나머지 복사 mip(LeaveExistingMips — 원본 mip start + k, 같은 처리).
    for (uint32 copy = 1; copy < copies; ++copy) {
        Level mip(allocator);
        if (auto decoded = decodeMip(use.start + copy, mip); !decoded) {
            return Fail(out, AssetDiagnosticCode::None, decoded.Error(), 0);
        }

        if (auto processed = processMip(mip); !processed) {
            return Fail(out, AssetDiagnosticCode::None, processed.Error(), 0);
        }

        (void)mips.TryPushBack(rocks::Move(mip));
    }

    // 모자란 사슬은 마지막 복사 mip에서 만든다(UE TCM 4636–4643 — 자리는 위에서 chain개 예약했다).
    // Angular는 사슬 전체를 Angular 필터로 다시 만든다(UE TCM 4617–4631 — 12.18 TP6).
    if (angular) {
        if (auto made = texture_build_detail::build_angular::GenerateAngularMips(allocator, mips,
                                                                                 chain, execution);
            !made) {
            return Fail(out, AssetDiagnosticCode::None, made.Error(), 0);
        }
    } else if (auto made = GenerateMipChain(allocator, mipParams, mips[copies - 1], chain - copies,
                                            mips, execution);
               !made) {
        return Fail(out, AssetDiagnosticCode::None, made.Error(), 0);
    }

    if (mips.Size() != chain) {
        return Fail(out, AssetDiagnosticCode::None, ErrorCode::InvalidArgument, 0);
    }

    // 6. NormalizeNormals(사슬을 다 만든 뒤 mip 0 포함 — UE NormalizeMip).
    if (settings.normalizeNormals) {
        for (Level& mip : mips) {
            if (auto normalized = NormalizeNormals(mip, execution); !normalized) {
                return Fail(out, AssetDiagnosticCode::None, normalized.Error(), 0);
            }
        }
    }

    // 6b. 채널 복제(UE — NormalizeNormals 뒤 모든 mip, 12.17절 TD6).
    for (Level& mip : mips) {
        Replicate(mip, choice.replicate);
    }

    // 6b2. YCoCg 블록 스케일(12.18 TP7 — UE BuildTextureMips 끝 4710, 합성 앞, 모든 mip).
    if (settings.applyYCoCgBlockScale) {
        for (Level& mip : mips) {
            texture_build_detail::build_adjust::ApplyYCoCgBlockScale(mip);
        }
    }

    // 6d. 합성(12.18 TP4 — UE BuildTexture 3930–3962: 참조 원본으로 법선 사슬을 만들고 본 사슬
    // 전체에 Toksvig roughness를 쓴다. 알파 판정은 원본에서 이미 끝났다).
    if (compositing) {
        Level normal(allocator);
        const texture_build_detail::TexelGamma gamma =
            !settings.compositeSrgb         ? texture_build_detail::TexelGamma::Linear
            : settings.compositeLegacyGamma ? texture_build_detail::TexelGamma::Pow22
                                            : texture_build_detail::TexelGamma::Srgb;
        if (auto decoded = texture_build_detail::DecodeTexels(
                settings.compositeFormat, gamma, settings.compositeSizeX, settings.compositeSizeY,
                1, settings.compositeSlices, composite->pixels, normal);
            !decoded) {
            return Fail(out, AssetDiagnosticCode::None, decoded.Error(), 0);
        }

        Array<Level> normals(allocator);
        if (auto chained = texture_build_detail::build_composite::BuildNormalChain(
                allocator, normal, settings.useNewMipFilter, normals, execution);
            !chained) {
            return Fail(out, AssetDiagnosticCode::None, chained.Error(), 0);
        }

        if (auto applied = texture_build_detail::build_composite::ApplyComposite(
                allocator, mips, normals, settings.compositeMode, settings.compositePower);
            !applied) {
            return Fail(out,
                        applied.Error() == ErrorCode::Unsupported
                            ? AssetDiagnosticCode::InvalidSetting
                            : AssetDiagnosticCode::None,
                        applied.Error(), 0);
        }
    }

    // 6c. 원본 알파 판정 결과로 형식을 다시 고른다(AutoDXT 형식·BC7 프로필).
    if (alphaTransparent) {
        if (!SelectTextureFormat(request, target, alphaTransparent, choice)) {
            return Fail(out, AssetDiagnosticCode::InvalidSetting, ErrorCode::InvalidArgument,
                        settings.cookBackends);
        }
    }

    TextureBuildWarning warnings[TextureBuildMaxWarnings];
    const usize warningCount = TextureBuildWarnings(formatSettings, alphaTransparent, warnings);
    for (usize index = 0; index < warningCount; ++index) {
        if (auto warned = Warn(out, warnings[index]); !warned) {
            return warned;
        }
    }

    // 7·8. 쿠킹 편향과 출력.
    EncodeOptions options = EncodeOptionsFor(settings, choice);
    options.execution = execution;
    // Stored면 view swizzle을 적용하지 않고 결과의 swizzle로 알린다(12.13.1절).
    const bool stored = linear && channels == TextureLinearChannels::Stored;
    TextureFormatChoice linearChoice = choice;
    for (usize index = 0; stored && index < Channels; ++index) {
        linearChoice.swizzle[index] = static_cast<TextureSwizzle>(index);
    }

    for (uint32 mip = firstOutput; mip < chain; ++mip) {
        const Level& current = mips[mip];
        TextureBuiltMip built(allocator);
        built.sizeX = current.width;
        built.sizeY = current.height;
        built.sizeZ = volume ? current.depth : 1;
        auto encoded = linear ? EncodeLinear(current, linearChoice, options, built.bytes)
                              : Encode(allocator, current, choice, options, built.bytes);
        if (!encoded) {
            return Fail(out, AssetDiagnosticCode::None, encoded.Error(), 0);
        }

        (void)out.mips.TryPushBack(rocks::Move(built));
    }

    // 선형 출력은 RGBA32F·선형이다(형식 표본 규칙은 EncodeLinear가 적용했다). swizzle은 값에 이미
    // 들어갔으면 항등, Stored면 적용하지 않은 형식 swizzle이다.
    out.pixelFormat = linear ? graphics::PixelFormat::RGBA32Float : choice.pixelFormat;
    out.srgb = linear ? false : choice.srgb;
    for (usize index = 0; index < 4; ++index) {
        out.swizzle[index] =
            linear && !stored ? static_cast<TextureSwizzle>(index) : choice.swizzle[index];
    }

    out.alphaTransparent = alphaTransparent;
    out.numSlices = volume ? 1 : settings.numSlices;
    return Result<void>::Success();
}

namespace {

// 유니티 빌드에서 같은 묶음의 이름과 부딪히지 않게 이름 있는 namespace에 둔다.
namespace build_environment {

struct Job {
    Allocator* allocator;
    const TextureBuildSettings* settings;
    Span<const uint8> pixels;
    TextureBuildResult* out;
    const TextureBuildExecution* execution;
    const TextureCompositeSource* composite;
    Result<void> result;
    bool linear;
    TextureLinearChannels channels;
};

// 위도·경도 원본 빌드다(Renderer 28.10절 RS5h1 — UE GenerateBaseCubeMipFromLongitudeLatitude2D가
// 빌드 첫 단계): 원본 mip 0을 선형으로 풀어 6면으로 바꾼 뒤 그 Cube 설정으로 본문을 돈다(형식
// 선택·경고는 원래 설정). 원본 mip 1 이상은 쓰지 않는다(UE와 같다).
Result<void> BuildLongLat(const Job& job) noexcept {
    const TextureBuildSettings& settings = *job.settings;
    TextureBuildResult& out = *job.out;
    out.mips.Clear();
    out.warnings.Clear();
    out.failure = TextureBuildFailure{};
    out.pixelFormat = graphics::PixelFormat::Unknown;
    if (job.execution->scheduler != nullptr && job.execution->scratch == nullptr) {
        return Fail(out, AssetDiagnosticCode::None, ErrorCode::InvalidArgument, 0);
    }

    const TextureBuildSettings cube = EffectiveBuildSettings(settings);
    if (auto valid =
            CheckLongLat(settings, cube, SourceByteCounts{true, job.pixels.Size()}, out.failure);
        !valid) {
        return valid;
    }

    Level faces(*job.allocator);
    {
        // 원본 mip 0 한 평면(선형화 — 8비트 sRGB는 UE 표, float는 그대로)이다.
        TextureBuildSettings plane = settings;
        plane.dimension = TextureDimension::Texture2D;
        plane.sourceMips = 1;
        const uint64 bytes =
            TextureSourceBytes(settings.format, settings.sizeX, settings.sizeY, 1, 1, false);
        Level longLat(*job.allocator);
        if (auto decoded =
                DecodeSource(plane, job.pixels.Slice(0, static_cast<usize>(bytes)), longLat);
            !decoded) {
            return Fail(out, AssetDiagnosticCode::None, decoded.Error(), 0);
        }

        if (auto made = texture_build_detail::build_angular::LongLatToCube(
                *job.allocator, longLat, cube.sizeX, faces, *job.execution);
            !made) {
            return Fail(out, AssetDiagnosticCode::None, made.Error(), 0);
        }
    }

    return BuildTextureBody(*job.allocator, cube, {}, out, *job.execution, job.composite, settings,
                            &faces, job.linear, job.channels);
}

void Run(void* opaque) noexcept {
    Job& job = *static_cast<Job*>(opaque);
    job.result =
        job.settings->longLatCubemap
            ? BuildLongLat(job)
            : BuildTextureBody(*job.allocator, *job.settings, job.pixels, *job.out, *job.execution,
                               job.composite, *job.settings, nullptr, job.linear, job.channels);
}

} // namespace build_environment

} // namespace

// 원본 decode·재표본·mip 생성·변환의 float·double 연산도 결정적 부동소수 환경 안에서 한다(12.17.9 6
// — 호출자의 FTZ·DAZ·반올림 설정이 결과를 바꾸지 않게. 인코더 batch는 따로 같은 환경을 건다).
Result<void> BuildTexture(Allocator& allocator, const TextureBuildSettings& settings,
                          Span<const uint8> sourcePixels, TextureBuildResult& out,
                          const TextureBuildExecution& execution,
                          const TextureCompositeSource* composite) noexcept {
    build_environment::Job job{&allocator,
                               &settings,
                               sourcePixels,
                               &out,
                               &execution,
                               composite,
                               Result<void>::Success(),
                               false,
                               TextureLinearChannels::Swizzled};
    platform::RunWithDeterministicFloatingPoint(&build_environment::Run, &job);
    return rocks::Move(job.result);
}

Result<void> BuildTextureLinear(Allocator& allocator, const TextureBuildSettings& settings,
                                Span<const uint8> sourcePixels, TextureBuildResult& out,
                                const TextureBuildExecution& execution,
                                const TextureCompositeSource* composite,
                                TextureLinearChannels channels) noexcept {
    build_environment::Job job{
        &allocator, &settings, sourcePixels, &out, &execution, composite, Result<void>::Success(),
        true,       channels};
    platform::RunWithDeterministicFloatingPoint(&build_environment::Run, &job);
    return rocks::Move(job.result);
}

Result<void> DescribeTextureLinear(const TextureBuildSettings& settings, TextureLinearInfo& out,
                                   TextureBuildFailure& failure) noexcept {
    out = TextureLinearInfo{};
    failure = TextureBuildFailure{};
    const TextureBuildSettings effective = EffectiveBuildSettings(settings);
    if (settings.longLatCubemap) {
        if (auto valid = CheckLongLat(settings, effective, SourceByteCounts{}, failure); !valid) {
            return valid;
        }
    }

    CheckedBuild checked;
    if (auto valid = CheckBuildSettings(effective, settings, SourceByteCounts{}, checked, failure);
        !valid) {
        return valid;
    }

    const SizePlan& plan = checked.plan;
    out.sizeX = plan.fitX;
    out.sizeY = plan.fitY;
    out.sizeZ = plan.fitZ;
    out.numSlices = TextureBuildOutputSlices(settings);
    out.numMips = plan.chain;
    out.cookedSizeX = plan.topX;
    out.cookedSizeY = plan.topY;
    out.cookedMips = plan.chain - plan.dropped;
    return Result<void>::Success();
}

namespace texture_build_detail {

bool WithinTextureWorkingBytes(uint64 x, uint64 y, uint64 z, uint64 layers) noexcept {
    return WithinWorkingBytes(x, y, z, layers);
}

} // namespace texture_build_detail

} // namespace rocks

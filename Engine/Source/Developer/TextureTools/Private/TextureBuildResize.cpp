#include "TextureBuildSteps.h"

#include <Base/NumericLimits.h>
#include <Core/Math/Float16.h>
#include <DeterministicMath/DeterministicMath.h>
#include <Platform/FloatingPointEnvironment.h>
#include <Platform/Memory.h>
#include "TextureImportInternal.h"

#include <TextureTools/TextureBlockEncode.h>
#include <TextureTools/TextureBuild.h>
#include <TextureTools/TextureFormatSelect.h>
#include <TextureTools/TextureImport.h>

#include <math.h>

// 텍스처 빌드의 선형화·재표본·패딩이다(Docs/Design/AssetSystem 12.5절 1·3번, 12.2절 1번 — 12.18
// TP-D6로 TextureBuild.cpp에서 나눔).
namespace rocks::texture_build_detail {

namespace build_resize {

// 16비트 정수·16F 상한이다.
constexpr double Unorm16Max = 65535.0;

// 원본 종류다(12.4.3절 열).
enum class SourceClass : uint8 {
    Unorm8,
    Unorm16,
    Float,
};

SourceClass ClassOf(TextureSourceFormat format) noexcept {
    switch (format) {
    case TextureSourceFormat::G16:
    case TextureSourceFormat::GA16:
    case TextureSourceFormat::RGBA16:
        return SourceClass::Unorm16;
    case TextureSourceFormat::RGBA16F:
    case TextureSourceFormat::RGBA32F:
    case TextureSourceFormat::R16F:
    case TextureSourceFormat::R32F:
        return SourceClass::Float;
    default:
        return SourceClass::Unorm8;
    }
}

uint32 ChannelsOf(TextureSourceFormat format) noexcept {
    switch (format) {
    case TextureSourceFormat::G8:
    case TextureSourceFormat::G16:
    case TextureSourceFormat::R16F:
    case TextureSourceFormat::R32F:
        return 1;
    case TextureSourceFormat::GA8:
    case TextureSourceFormat::GA16:
        return 2;
    default:
        return 4;
    }
}
uint16 LoadLe16(const uint8* data) noexcept {
    return static_cast<uint16>(data[0] | (data[1] << 8));
}

uint32 LoadLe32(const uint8* data) noexcept {
    return static_cast<uint32>(data[0]) | (static_cast<uint32>(data[1]) << 8) |
           (static_cast<uint32>(data[2]) << 16) | (static_cast<uint32>(data[3]) << 24);
}

// ---- 1. 선형화(12.2절 1번) ----

// 색 채널 정수 값 하나를 선형으로 읽는 방식이다.
enum class Decode : uint8 {
    Linear,
    Srgb,
    Gamma22,
};

Decode DecodeFor(const TextureBuildSettings& settings, SourceClass source) noexcept {
    if (source == SourceClass::Float) {
        return Decode::Linear;
    }

    if (settings.encodingOverride == TextureSourceEncoding::Linear) {
        return Decode::Linear;
    }

    if (settings.encodingOverride == TextureSourceEncoding::sRGB) {
        return Decode::Srgb;
    }

    if (source == SourceClass::Unorm16 || !settings.srgb) {
        return Decode::Linear;
    }

    return settings.useLegacyGamma ? Decode::Gamma22 : Decode::Srgb;
}

float DecodeChannel(uint32 value, double maximum, Decode decode) noexcept {
    const double encoded = static_cast<double>(value) / maximum;
    switch (decode) {
    case Decode::Srgb:
        return static_cast<float>(deterministic::SrgbToLinear(encoded));
    case Decode::Gamma22:
        return static_cast<float>(deterministic::Gamma22ToLinear(encoded));
    case Decode::Linear:
        break;
    }

    return static_cast<float>(encoded);
}

// format 원본 byte를 decode 방식으로 푼다(UE CopyImage 원본 → RGBA32F — 12.14절 A5j2b 2번). out은
// width × height × depth × layers다.
Result<void> DecodeFormat(TextureSourceFormat format, Decode decode, uint32 width, uint32 height,
                          uint32 depth, uint32 layers, Span<const uint8> pixels,
                          Level& out) noexcept {
    if (auto made = out.Allocate(width, height, depth, layers); !made) {
        return made;
    }

    const SourceClass source = ClassOf(format);
    const uint32 channels = ChannelsOf(format);
    const usize texels = out.texels.Size() / Channels;
    const usize texelBytes = TextureSourceTexelBytes(format);
    // 8비트 색 표(UE CopyImage·FLinearColor(FColor)와 같은 값 — sRGB는 UE 리터럴 표, 레거시 감마는
    // Pow22OneOver255Table, 선형은 v × (1/255), 12.18 TP2a).
    float table[256];
    if (source == SourceClass::Unorm8) {
        for (uint32 value = 0; value < 256; ++value) {
            table[value] = decode == Decode::Srgb      ? UeSrgbToLinearTable[value]
                           : decode == Decode::Gamma22 ? UePow22OneOver255Table[value]
                                                       : UeUnorm8ToFloat(value);
        }
    }

    for (usize index = 0; index < texels; ++index) {
        const uint8* texel = pixels.Data() + index * texelBytes;
        float color[Channels] = {0.0f, 0.0f, 0.0f, 1.0f};
        switch (source) {
        case SourceClass::Unorm8:
            for (uint32 channel = 0; channel < channels; ++channel) {
                const bool alpha = (channels == 2 && channel == 1) || channel == 3;
                color[alpha ? Alpha : channel] =
                    alpha ? UeUnorm8ToFloat(texel[channel]) : table[texel[channel]];
            }

            break;
        case SourceClass::Unorm16:
            for (uint32 channel = 0; channel < channels; ++channel) {
                const bool alpha = (channels == 2 && channel == 1) || channel == 3;
                const uint32 value = LoadLe16(texel + channel * 2);
                // 16비트 선형·알파는 UE v × (1/65535)다. sRGB 인코딩 강제는 색 관리 범위라 아직
                // 정확 계산이다(12.18 범위 밖).
                color[alpha ? Alpha : channel] = alpha || decode == Decode::Linear
                                                     ? UeUnorm16ToFloat(value)
                                                     : DecodeChannel(value, Unorm16Max, decode);
            }

            break;
        case SourceClass::Float: {
            const bool half =
                format == TextureSourceFormat::R16F || format == TextureSourceFormat::RGBA16F;
            for (uint32 channel = 0; channel < channels; ++channel) {
                color[channel] = half ? Float16::FromBits(LoadLe16(texel + channel * 2)).ToFloat()
                                      : platform::BitCast<float>(LoadLe32(texel + channel * 4));
            }

            break;
        }
        }

        // 회색(G8·GA8·G16·GA16)은 r = g = b다. R16F·R32F는 (v, 0, 0, 1)이다(UE CopyImage — 12.14절
        // A5j2b에서 고쳤다).
        if (channels <= 2 && source != SourceClass::Float) {
            color[Green] = color[Red];
            color[Blue] = color[Red];
        }

        float* target = out.texels.Data() + index * Channels;
        for (usize channel = 0; channel < Channels; ++channel) {
            target[channel] = color[channel];
        }
    }

    return Result<void>::Success();
}

Result<void> DecodeSource(const TextureBuildSettings& settings, Span<const uint8> pixels,
                          Level& out) noexcept {
    const bool volume = settings.dimension == TextureDimension::Volume;
    const Decode decode = DecodeFor(settings, ClassOf(settings.format));
    return DecodeFormat(settings.format, decode, settings.sizeX, settings.sizeY,
                        volume ? settings.numSlices : 1, volume ? 1 : settings.numSlices, pixels,
                        out);
}

// ---- 3. PowerOfTwoMode·재표본(12.5절 3번·크기 조정 필터) ----

uint32 RoundUpPowerOfTwo32(uint32 value) noexcept {
    uint32 power = 1;
    while (power < value) {
        power <<= 1;
    }

    return power;
}

// Mitchell–Netravali 커널이다(B·C — Catmull-Rom 0·½, Mitchell ⅓·⅓, 지지 반경 2).
struct CubicKernel {
    double b = 0.0;
    double c = 0.0;
};

constexpr CubicKernel CatmullRom{0.0, 0.5};
constexpr CubicKernel Mitchell{1.0 / 3.0, 1.0 / 3.0};
constexpr double CubicSupport = 2.0;
// point·triangle 지지 반경이다(출력 공간 — stbir support 0.5·1).
constexpr double PointSupport = 0.5;
constexpr double TriangleSupport = 1.0;

// UE pulse_cubic_mitchell_B의 B와 C = (1 − B)/2다(ImageCore.cpp 1958–1975 — 12.18 TP3).
constexpr CubicKernel MitchellFromB(double b) noexcept {
    return CubicKernel{b, (1.0 - b) * 0.5};
}

// 필터 하나의 축 계산 방법이다.
enum class KernelShape : uint8 {
    Point,
    Triangle,
    Cubic,
};

struct AxisKernel {
    KernelShape shape = KernelShape::Cubic;
    CubicKernel cubic{};
    double support = CubicSupport;
};

// 같은 길이 축을 복사로 두는 필터인지다(UE FilterIsNopWhenSameSize — cubic 계열은 같은 길이에서도
// 필터한다).
bool NopWhenSameSize(ResampleFilter filter) noexcept {
    return filter == ResampleFilter::AdaptiveSharp || filter == ResampleFilter::PointSample ||
           filter == ResampleFilter::Triangle;
}

AxisKernel KernelFor(ResampleFilter filter, uint32 source, uint32 target) noexcept {
    switch (filter) {
    case ResampleFilter::PointSample:
        return {KernelShape::Point, {}, PointSupport};
    case ResampleFilter::Triangle:
        return {KernelShape::Triangle, {}, TriangleSupport};
    case ResampleFilter::CubicBSpline:
        return {KernelShape::Cubic, CubicKernel{1.0, 0.0}, CubicSupport};
    case ResampleFilter::Mitchell:
        return {KernelShape::Cubic, Mitchell, CubicSupport};
    case ResampleFilter::CatmullRom:
        return {KernelShape::Cubic, CatmullRom, CubicSupport};
    case ResampleFilter::MitchellQuarter:
        return {KernelShape::Cubic, MitchellFromB(0.25), CubicSupport};
    case ResampleFilter::MitchellSixth:
        return {KernelShape::Cubic, MitchellFromB(1.0 / 6.0), CubicSupport};
    case ResampleFilter::MitchellNegativeSixth:
        return {KernelShape::Cubic, MitchellFromB(-1.0 / 6.0), CubicSupport};
    case ResampleFilter::MitchellNegativeThird:
        return {KernelShape::Cubic, MitchellFromB(-1.0 / 3.0), CubicSupport};
    case ResampleFilter::AdaptiveSharp:
        break;
    }

    // AdaptiveSharp: 확대면 Catmull-Rom, 축소면 Mitchell.
    return {KernelShape::Cubic, source < target ? CatmullRom : Mitchell, CubicSupport};
}

double CubicWeight(const CubicKernel& kernel, double x) noexcept {
    const double ax = x < 0.0 ? -x : x;
    const double ax2 = ax * ax;
    const double ax3 = ax2 * ax;
    const double b = kernel.b;
    const double c = kernel.c;
    if (ax < 1.0) {
        const double t3 = (12.0 - 9.0 * b - 6.0 * c) * ax3;
        const double t2 = (-18.0 + 12.0 * b + 6.0 * c) * ax2;
        const double t0 = 6.0 - 2.0 * b;
        return (t3 + t2 + t0) / 6.0;
    }

    if (ax < CubicSupport) {
        const double t3 = (-b - 6.0 * c) * ax3;
        const double t2 = (6.0 * b + 30.0 * c) * ax2;
        const double t1 = (-12.0 * b - 48.0 * c) * ax;
        const double t0 = 8.0 * b + 24.0 * c;
        return (t3 + t2 + t1 + t0) / 6.0;
    }

    return 0.0;
}

// stbir__double_to_rational(stb_image_resize2.h 7571–7645)이다: scale을 2^25 고정소수로 잘라
// 연분수로 근사하고, 오차가 2^−24 미만이면 유리수다. limitDenominator가 거짓이면 분자를 limit로
// 제한한다.
bool StbirDoubleToRational(double value, uint32 limit, uint32& numerator, uint32& denominator,
                           bool limitDenominator) noexcept {
    constexpr uint64 FixedOne = uint64{1} << 25;
    constexpr double FloatBit = 1.0 / static_cast<double>(1 << 24);
    uint64 top = static_cast<uint64>(value * static_cast<double>(FixedOne));
    uint64 bottom = FixedOne;
    uint64 numeratorLast = 0;
    uint64 denominatorLast = 1;
    uint64 numeratorEstimate = 1;
    uint64 denominatorEstimate = 0;
    for (;;) {
        if ((limitDenominator ? denominatorEstimate : numeratorEstimate) >= limit) {
            break;
        }

        if (denominatorEstimate != 0) {
            double error =
                static_cast<double>(numeratorEstimate) / static_cast<double>(denominatorEstimate) -
                value;
            error = error < 0.0 ? -error : error;
            if (error < FloatBit) {
                numerator = static_cast<uint32>(numeratorEstimate);
                denominator = static_cast<uint32>(denominatorEstimate);
                return true;
            }
        }

        if (bottom == 0) {
            break;
        }

        const uint64 estimate = top / bottom;
        const uint64 rest = top % bottom;
        top = bottom;
        bottom = rest;
        uint64 next = estimate * denominatorEstimate + denominatorLast;
        denominatorLast = denominatorEstimate;
        denominatorEstimate = next;
        next = estimate * numeratorEstimate + numeratorLast;
        numeratorLast = numeratorEstimate;
        numeratorEstimate = next;
    }

    if (limitDenominator) {
        numeratorEstimate = static_cast<uint64>(value * static_cast<double>(limit) + 0.5);
        denominatorEstimate = limit;
    } else {
        numeratorEstimate = limit;
        denominatorEstimate = static_cast<uint64>(static_cast<double>(limit) / value + 0.5);
    }

    numerator = static_cast<uint32>(numeratorEstimate);
    denominator = static_cast<uint32>(denominatorEstimate);
    double error = denominatorEstimate != 0
                       ? static_cast<double>(static_cast<uint32>(numeratorEstimate)) /
                                 static_cast<double>(static_cast<uint32>(denominatorEstimate)) -
                             value
                       : 1.0;
    error = error < 0.0 ? -error : error;
    return error < FloatBit;
}

// 한 축 재표본 가중치 표다(대상 위치마다 시작 원본 위치와 정규화 가중치 — stride칸).
struct AxisFilter {
    explicit AxisFilter(Allocator& allocator) noexcept
        : starts(allocator), counts(allocator), weights(allocator) {
    }

    Array<int64> starts;
    Array<uint32> counts;
    Array<double> weights;
    usize stride = 0;
};

// stbir point 축소 표다(stbir__calculate_coefficients_for_gather_downsample·
// stbir__cleanup_gathered_coefficients를 float 식 그대로 — 12.18 TP3): 입력 화소마다 출력 범위
// [floor(하한 + ½), floor(상한 − ½)]를 구해 그 출력들의 기여 화소로 더한다. scale이 유리수
// 근사(분자 p < 출력 길이)면 첫 p개 출력만 구하고 나머지는 앞 출력의 범위를 분모 q만큼 옮겨
// 쓴다(polyphase). 원본 밖 화소는 가장자리로 접힌다(clamp — 표본 시 index를 자른다). 가중치는 같은
// 값이다.
Result<void> MakePointDownsampleFilter(uint32 source, uint32 target, AxisFilter& out) noexcept {
    const double ratio = static_cast<double>(target) / static_cast<double>(source);
    const float scale = static_cast<float>(ratio);
    const float inverse = static_cast<float>(1.0 / ratio);
    const float radius = static_cast<float>(PointSupport) * inverse;
    uint32 numerator = 0;
    uint32 denominator = 0;
    const bool rational = StbirDoubleToRational(ratio, target, numerator, denominator, false);
    const bool polyphase = rational && numerator < target;
    const int64 computed = polyphase ? numerator : target;
    // 출력마다 [첫, 끝] 입력이다(아직 없음 = 끝 < 첫).
    Result<void> step = out.starts.TryResize(target);
    if (step) {
        step = out.counts.TryResize(target);
    }

    if (!step) {
        return step;
    }

    for (uint32 i = 0; i < target; ++i) {
        out.starts[i] = 0;
        out.counts[i] = 0;
    }

    const int64 margin = static_cast<int64>(ceilf(radius)) + 2;
    for (int64 j = -margin; j < static_cast<int64>(source) + margin; ++j) {
        const float center = static_cast<float>(j) + 0.5f;
        const float lower = (center - radius) * scale;
        const float upper = (center + radius) * scale;
        int64 first = static_cast<int64>(floorf(lower + 0.5f));
        int64 last = static_cast<int64>(floorf(upper - 0.5f));
        first = first < 0 ? 0 : first;
        last = last >= static_cast<int64>(target) ? static_cast<int64>(target) - 1 : last;
        if (first > last) {
            continue;
        }

        if (polyphase) {
            if (first == computed) {
                break;
            }

            last = last >= computed ? computed - 1 : last;
        }

        for (int64 o = first; o <= last; ++o) {
            if (out.counts[o] == 0) {
                out.starts[o] = j;
            }

            out.counts[o] = static_cast<uint32>(j - out.starts[o] + 1);
        }
    }

    for (int64 o = computed; o < static_cast<int64>(target); ++o) {
        out.starts[o] = out.starts[o - computed] + denominator;
        out.counts[o] = out.counts[o - computed];
    }

    uint32 widest = 1;
    for (uint32 i = 0; i < target; ++i) {
        widest = out.counts[i] > widest ? out.counts[i] : widest;
    }

    out.stride = widest;
    if (auto sized = out.weights.TryResize(usize{target} * out.stride); !sized) {
        return sized;
    }

    for (uint32 i = 0; i < target; ++i) {
        // 기여가 없으면(UE도 모두 0이면 0) 가중치 없이 둔다.
        const uint32 count = out.counts[i];
        for (uint32 tap = 0; tap < count; ++tap) {
            out.weights[usize{i} * out.stride + tap] = 1.0 / static_cast<double>(count);
        }
    }

    return Result<void>::Success();
}

// 한 축 가중치 표를 만든다(12.5절 재표본, 12.18 TP3 필터 종류): 같은 길이 축은 복사 필터면
// 복사(UE MapFilterToStb의 FilterIsNopWhenSameSize), point 축소는 stbir 포함 판정의 같은 가중치,
// triangle·cubic은 출력 공간 거리의 커널 값을 정규화한다.
Result<void> MakeAxisFilter(uint32 source, uint32 target, ResampleFilter filter,
                            AxisFilter& out) noexcept {
    if (source == target && NopWhenSameSize(filter)) {
        out.stride = 1;
        Result<void> step = out.starts.TryResize(target);
        if (step) {
            step = out.counts.TryResize(target);
        }

        if (step) {
            step = out.weights.TryResize(target);
        }

        if (!step) {
            return step;
        }

        for (uint32 i = 0; i < target; ++i) {
            out.starts[i] = i;
            out.counts[i] = 1;
            out.weights[i] = 1.0;
        }

        return Result<void>::Success();
    }

    if (filter == ResampleFilter::PointSample && target < source) {
        return MakePointDownsampleFilter(source, target, out);
    }

    const AxisKernel kernel = KernelFor(filter, source, target);
    const double ratio = static_cast<double>(source) / static_cast<double>(target);
    const double scale = target < source ? static_cast<double>(target) / source : 1.0;
    const double support = kernel.support / scale;
    out.stride = static_cast<usize>(floor(2.0 * support)) + 2;
    Result<void> step = out.starts.TryResize(target);
    if (step) {
        step = out.counts.TryResize(target);
    }

    if (step) {
        step = out.weights.TryResize(usize{target} * out.stride);
    }

    if (!step) {
        return step;
    }

    for (uint32 i = 0; i < target; ++i) {
        const double scaled = (static_cast<double>(i) + 0.5) * ratio;
        const double center = scaled - 0.5;
        int64 first = static_cast<int64>(ceil(center - support));
        const int64 last = static_cast<int64>(floor(center + support));
        double* weights = out.weights.Data() + usize{i} * out.stride;
        double total = 0.0;
        uint32 count = 0;
        int64 firstUsed = first;
        for (int64 j = first; j <= last && count < out.stride; ++j) {
            const double distance = (static_cast<double>(j) - center) * scale;
            double weight = 0.0;
            if (kernel.shape == KernelShape::Cubic) {
                weight = CubicWeight(kernel.cubic, distance);
            } else if (kernel.shape == KernelShape::Triangle) {
                const double magnitude = distance < 0.0 ? -distance : distance;
                weight = magnitude <= 1.0 ? 1.0 - magnitude : 0.0;
            } else {
                // point 확대: 가장 가까운 화소(중심 거리 ½ 미만, 같으면 앞 화소 — stbir 범위 규칙).
                const double offset = static_cast<double>(j) - center;
                weight = offset > -0.5 && offset <= 0.5 ? 1.0 : 0.0;
                if (weight == 0.0 && count == 0) {
                    ++firstUsed;
                    continue;
                }
            }

            weights[count++] = weight;
            total += weight;
        }

        first = firstUsed;

        for (uint32 tap = 0; tap < count; ++tap) {
            weights[tap] = total != 0.0 ? weights[tap] / total : 0.0;
        }

        out.starts[i] = first;
        out.counts[i] = count;
    }

    return Result<void>::Success();
}

int64 ClampIndex(int64 index, int64 n) noexcept {
    return index < 0 ? 0 : (index >= n ? n - 1 : index);
}

// level의 각 평면(layer·깊이 slice)을 (targetX, targetY)로 재표본한다(X 먼저, 그다음 Y, 가장자리
// clamp). 결과를 자르지 않는다(UE float 재표본 — 자르기는 출력 양자화 한 번뿐).
Result<void> Resample(Allocator& allocator, Level& level, uint32 targetX, uint32 targetY) noexcept {
    return ResampleWith(allocator, level, targetX, targetY, ResampleFilter::AdaptiveSharp);
}

Result<void> ResampleWith(Allocator& allocator, Level& level, uint32 targetX, uint32 targetY,
                          ResampleFilter filter) noexcept {
    if (targetX == level.width && targetY == level.height && NopWhenSameSize(filter)) {
        return Result<void>::Success();
    }

    AxisFilter filterX(allocator);
    AxisFilter filterY(allocator);
    if (auto made = MakeAxisFilter(level.width, targetX, filter, filterX); !made) {
        return made;
    }

    if (auto made = MakeAxisFilter(level.height, targetY, filter, filterY); !made) {
        return made;
    }

    Level wide(allocator);
    if (auto made = wide.Allocate(targetX, level.height, level.depth, level.layers); !made) {
        return made;
    }

    for (uint32 layer = 0; layer < level.layers; ++layer) {
        for (uint32 z = 0; z < level.depth; ++z) {
            for (uint32 y = 0; y < level.height; ++y) {
                for (uint32 x = 0; x < targetX; ++x) {
                    const double* weights = filterX.weights.Data() + usize{x} * filterX.stride;
                    double sum[Channels] = {};
                    for (uint32 tap = 0; tap < filterX.counts[x]; ++tap) {
                        const int64 index = ClampIndex(filterX.starts[x] + tap, level.width);
                        const float* texel = level.At(layer, z, y, static_cast<uint32>(index));
                        for (usize channel = 0; channel < Channels; ++channel) {
                            const double term = weights[tap] * static_cast<double>(texel[channel]);
                            sum[channel] += term;
                        }
                    }

                    float* target = wide.At(layer, z, y, x);
                    for (usize channel = 0; channel < Channels; ++channel) {
                        target[channel] = static_cast<float>(sum[channel]);
                    }
                }
            }
        }
    }

    // X 단계가 끝났으니 원본을 놓는다(작업 메모리가 상한의 두 배를 넘지 않게).
    level.texels = Array<float>(allocator);
    Level tall(allocator);
    if (auto made = tall.Allocate(targetX, targetY, level.depth, level.layers); !made) {
        return made;
    }

    for (uint32 layer = 0; layer < level.layers; ++layer) {
        for (uint32 z = 0; z < level.depth; ++z) {
            for (uint32 y = 0; y < targetY; ++y) {
                const double* weights = filterY.weights.Data() + usize{y} * filterY.stride;
                for (uint32 x = 0; x < targetX; ++x) {
                    double sum[Channels] = {};
                    for (uint32 tap = 0; tap < filterY.counts[y]; ++tap) {
                        const int64 index = ClampIndex(filterY.starts[y] + tap, level.height);
                        const float* texel = wide.At(layer, z, static_cast<uint32>(index), x);
                        for (usize channel = 0; channel < Channels; ++channel) {
                            const double term = weights[tap] * static_cast<double>(texel[channel]);
                            sum[channel] += term;
                        }
                    }

                    float* target = tall.At(layer, z, y, x);
                    for (usize channel = 0; channel < Channels; ++channel) {
                        target[channel] = static_cast<float>(sum[channel]);
                    }
                }
            }
        }
    }

    level.width = tall.width;
    level.height = tall.height;
    level.texels = rocks::Move(tall.texels);
    return Result<void>::Success();
}

// 각 평면을 (targetX, targetY)로, Volume이면 깊이를 targetZ로 늘린다(UE Pad — 테두리면 행의 마지막
// texel·위 행·앞 slice, 아니면 채움 색).
Result<void> Pad(Allocator& allocator, Level& level, uint32 targetX, uint32 targetY, uint32 targetZ,
                 bool borderColor, const float* fill) noexcept {
    Level padded(allocator);
    if (auto made = padded.Allocate(targetX, targetY, targetZ, level.layers); !made) {
        return made;
    }

    for (uint32 layer = 0; layer < level.layers; ++layer) {
        for (uint32 z = 0; z < targetZ; ++z) {
            for (uint32 y = 0; y < targetY; ++y) {
                for (uint32 x = 0; x < targetX; ++x) {
                    const bool inside = x < level.width && y < level.height && z < level.depth;
                    const float* source = fill;
                    if (inside || borderColor) {
                        const uint32 sx = x < level.width ? x : level.width - 1;
                        const uint32 sy = y < level.height ? y : level.height - 1;
                        const uint32 sz = z < level.depth ? z : level.depth - 1;
                        source = level.At(layer, sz, sy, sx);
                    }

                    float* target = padded.At(layer, z, y, x);
                    for (usize channel = 0; channel < Channels; ++channel) {
                        target[channel] = source[channel];
                    }
                }
            }
        }
    }

    level.width = targetX;
    level.height = targetY;
    level.depth = targetZ;
    level.texels = rocks::Move(padded.texels);
    return Result<void>::Success();
}

} // namespace build_resize

Result<void> DecodeTexels(TextureSourceFormat format, TexelGamma gamma, uint32 width, uint32 height,
                          uint32 depth, uint32 layers, Span<const uint8> pixels,
                          Level& out) noexcept {
    using namespace build_resize;
    const uint64 texelBytes = TextureSourceTexelBytes(format);
    const uint64 texels = uint64{width} * height * depth * layers;
    if (texelBytes == 0 || pixels.Size() != texels * texelBytes) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 감마는 8비트 정수 원본에만 뜻이 있다(16비트·float는 선형 — DecodeFormat이 본다).
    const Decode decode = gamma == TexelGamma::Srgb    ? Decode::Srgb
                          : gamma == TexelGamma::Pow22 ? Decode::Gamma22
                                                       : Decode::Linear;
    return DecodeFormat(format, ClassOf(format) == SourceClass::Unorm8 ? decode : Decode::Linear,
                        width, height, depth, layers, pixels, out);
}

Result<void> ResampleLevel(Allocator& allocator, Level& level, uint32 targetX,
                           uint32 targetY) noexcept {
    using namespace build_resize;
    return Resample(allocator, level, targetX, targetY);
}

} // namespace rocks::texture_build_detail

// 지형의 값과 render target의 픽셀(Docs/Design/Terrain 17.4절).
#include "TerrainTargetPixels.h"

#include "TerrainTargetImage.h"

#include <Core/Containers/Span.h>
#include <Core/Error.h>
#include <Core/Math/Color.h>
#include <Core/Math/Float16.h>
#include <Core/Math/MathUtility.h>
#include <Platform/Memory.h>
#include <Terrain/TerrainAllocator.h>
#include <WorldIntegration/Textures/RenderTargetPixels.h>

namespace rocks {

namespace {

inline constexpr int32 MaxByte = 255;
inline constexpr int32 MaxHeight = 65535;
inline constexpr float ByteScale = 255.0f;
inline constexpr uint32 HighByteShift = 8;
inline constexpr usize MaxTexelChannels = 4;

uint8 ToUnorm8(float value) noexcept {
    return static_cast<uint8>(math::FloorToInt32(value * ByteScale + 0.5f));
}

uint16 ToHalf(float value) noexcept {
    // 65504보다 큰 높이는 무한대가 되지 않고 담을 수 있는 가장 큰 값이 된다.
    return Float16::FromFloatClamped(value).bits;
}

float ToFloat(float value) noexcept {
    return value;
}

// 텍셀 하나를 쓴다. red와 green 밖의 채널은 B가 0, 알파가 1이다.
using TexelWriter = void (*)(float red, float green, uint8* out) noexcept;

template <class Channel, Channel (*Convert)(float) noexcept, usize Channels>
void WriteTexel(float red, float green, uint8* out) noexcept {
    const float values[MaxTexelChannels] = {red, green, 0.0f, 1.0f};
    Channel texel[Channels];
    for (usize index = 0; index < Channels; ++index) {
        texel[index] = Convert(values[index]);
    }

    platform::MemoryCopy(out, texel, sizeof(texel));
}

// 내보낼 수 있는 형식이 아니면 null이다.
TexelWriter TexelWriterOf(graphics::PixelFormat format) noexcept {
    using graphics::PixelFormat;
    switch (format) {
    case PixelFormat::R8Unorm:
        return &WriteTexel<uint8, &ToUnorm8, 1>;
    case PixelFormat::RGBA8Unorm:
        return &WriteTexel<uint8, &ToUnorm8, 4>;
    case PixelFormat::R16Float:
        return &WriteTexel<uint16, &ToHalf, 1>;
    case PixelFormat::RGBA16Float:
        return &WriteTexel<uint16, &ToHalf, 4>;
    case PixelFormat::R32Float:
        return &WriteTexel<float, &ToFloat, 1>;
    case PixelFormat::RGBA32Float:
        return &WriteTexel<float, &ToFloat, 4>;
    default:
        return nullptr;
    }
}

// image를 format의 픽셀로 바꾼다. write(value, texel)이 값 하나를 쓴다.
template <class TSample, class Write>
Result<void> EncodeSamples(const TerrainSampleImage<TSample>& image, graphics::PixelFormat format,
                           Array<uint8>& out, const Write& write) noexcept {
    out.Clear();
    if (!image.IsValid()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const usize texelBytes = graphics::GetPixelFormatInfo(format).blockBytes;
    auto made = out.TryAppendUninitialized(image.values.Size() * texelBytes);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    uint8* texel = made.Value().Data();
    for (const TSample value : image.values) {
        write(value, texel);
        texel += texelBytes;
    }

    return Result<void>::Success();
}

// 채널 하나를 정수로 푼 값이다.
struct ChannelReading {
    int32 value = 0;
    bool isClamped = false;
};

// value에 scale을 곱해 0에서 limit까지의 가장 가까운 정수로 바꾼다. value는 유한하다.
ChannelReading ReadChannel(float value, float scale, int32 limit) noexcept {
    constexpr float Half = 0.5f;
    const float scaled = value * scale;
    if (scaled < -Half) {
        return {.value = 0, .isClamped = true};
    }

    if (scaled >= static_cast<float>(limit) + Half) {
        return {.value = limit, .isClamped = true};
    }

    return {.value = math::Clamp(math::FloorToInt32(scaled + Half), 0, limit), .isClamped = false};
}

// 텍셀 하나를 푼 값이다. 수가 아니면 비어 있다.
using TexelReading = Optional<ChannelReading>;

TexelReading ReadSplitHeight(const LinearColor& color) noexcept {
    if (!math::IsFinite(color.r) || !math::IsFinite(color.g)) {
        return {};
    }

    const ChannelReading high = ReadChannel(color.r, ByteScale, MaxByte);
    const ChannelReading low = ReadChannel(color.g, ByteScale, MaxByte);
    return ChannelReading{.value = (high.value << HighByteShift) | low.value,
                          .isClamped = high.isClamped || low.isClamped};
}

TexelReading ReadWholeHeight(const LinearColor& color) noexcept {
    return math::IsFinite(color.r) ? TexelReading(ReadChannel(color.r, 1.0f, MaxHeight))
                                   : TexelReading();
}

TexelReading ReadWeight(const LinearColor& color) noexcept {
    return math::IsFinite(color.r) ? TexelReading(ReadChannel(color.r, ByteScale, MaxByte))
                                   : TexelReading();
}

// size가 source 안에 있고 byte의 수가 맞는지다.
bool CoversTarget(const TerrainTargetImage& source, const TerrainFileSize& size,
                  usize texelBytes) noexcept {
    return size.IsValid() && source.size.IsValid() && size.width <= source.size.width &&
           size.height <= source.size.height &&
           source.bytes.Size() == source.size.Count() * texelBytes;
}

template <class TSample>
Result<TerrainTargetReading> DecodeSamples(const TerrainTargetImage& source,
                                           const TerrainFileSize& size,
                                           TexelReading (*read)(const LinearColor&) noexcept,
                                           TerrainSampleImage<TSample>& image) noexcept {
    using Read = Result<TerrainTargetReading>;
    const auto fail = [&image](ErrorCode code) noexcept {
        image.Clear();
        return Read::Failure(code);
    };
    const usize texelBytes = graphics::GetPixelFormatInfo(source.format).blockBytes;
    if (!CoversTarget(source, size, texelBytes)) {
        return fail(ErrorCode::InvalidArgument);
    }

    const usize width = static_cast<usize>(size.width);
    const usize rowBytes = static_cast<usize>(source.size.width) * texelBytes;
    Array<LinearColor> colors(TerrainAllocator());
    auto made = colors.TryResize(width);
    if (made) {
        made = image.values.TryResize(size.Count());
    }

    if (!made) {
        return fail(made.Error());
    }

    image.size = size;
    TerrainTargetReading reading;
    TSample* out = image.values.Data();
    for (int32 y = 0; y < size.height; ++y) {
        const Span<const uint8> row =
            source.bytes.Slice(static_cast<usize>(y) * rowBytes, width * texelBytes);
        if (auto linear = RenderTargetToLinear(source.format, row,
                                               Span<LinearColor>(colors.Data(), colors.Size()));
            !linear) {
            return fail(linear.Error());
        }

        for (int32 x = 0; x < size.width; ++x) {
            const TexelReading texel = read(colors[static_cast<usize>(x)]);
            if (!texel) {
                image.Clear();
                reading.invalid = IntVec2(x, y);
                return Read::Success(reading);
            }

            reading.clamped += texel->isClamped ? 1u : 0u;
            *out++ = static_cast<TSample>(texel->value);
        }
    }

    return Read::Success(reading);
}

// 높이를 R 하나로 담는지다.
bool UsesRedOnly(graphics::PixelFormat format, TerrainHeightChannels channels) noexcept {
    return channels == TerrainHeightChannels::Red || format == graphics::PixelFormat::R32Float;
}

} // namespace

bool CanHoldTerrainHeights(graphics::PixelFormat format, TerrainHeightChannels channels) noexcept {
    using graphics::PixelFormat;
    switch (format) {
    case PixelFormat::RGBA8Unorm:
        return channels == TerrainHeightChannels::RedGreen;
    case PixelFormat::RGBA16Float:
    case PixelFormat::RGBA32Float:
    case PixelFormat::R32Float:
        return true;
    default:
        return false;
    }
}

bool CanExportTerrainWeights(graphics::PixelFormat format) noexcept {
    return TexelWriterOf(format) != nullptr;
}

bool CanImportTerrainWeights(graphics::PixelFormat format) noexcept {
    // 텍셀이 없어도 형식은 본다.
    return RenderTargetToLinear(format, {}, {}).IsOk();
}

bool RoundsTerrainHeights(graphics::PixelFormat format, TerrainHeightChannels channels) noexcept {
    return format == graphics::PixelFormat::RGBA16Float && channels == TerrainHeightChannels::Red;
}

Result<void> EncodeTerrainHeights(const TerrainHeightImage& image, graphics::PixelFormat format,
                                  TerrainHeightChannels channels, Array<uint8>& out) noexcept {
    if (!CanHoldTerrainHeights(format, channels)) {
        out.Clear();
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    const TexelWriter write = TexelWriterOf(format);
    if (UsesRedOnly(format, channels)) {
        return EncodeSamples(image, format, out, [write](uint16 height, uint8* texel) noexcept {
            write(static_cast<float>(height), 0.0f, texel);
        });
    }

    return EncodeSamples(image, format, out, [write](uint16 height, uint8* texel) noexcept {
        write(static_cast<float>(height >> HighByteShift) / ByteScale,
              static_cast<float>(height & MaxByte) / ByteScale, texel);
    });
}

Result<void> EncodeTerrainWeights(const TerrainWeightImage& image, graphics::PixelFormat format,
                                  Array<uint8>& out) noexcept {
    const TexelWriter write = TexelWriterOf(format);
    if (write == nullptr) {
        out.Clear();
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    return EncodeSamples(image, format, out, [write](uint8 weight, uint8* texel) noexcept {
        write(static_cast<float>(weight) / ByteScale, 0.0f, texel);
    });
}

Result<TerrainTargetReading> DecodeTerrainHeights(const TerrainTargetImage& source,
                                                  const TerrainFileSize& size,
                                                  TerrainHeightChannels channels,
                                                  TerrainHeightImage& image) noexcept {
    if (!CanHoldTerrainHeights(source.format, channels)) {
        image.Clear();
        return Result<TerrainTargetReading>::Failure(ErrorCode::Unsupported);
    }

    return DecodeSamples(source, size,
                         UsesRedOnly(source.format, channels) ? &ReadWholeHeight : &ReadSplitHeight,
                         image);
}

Result<TerrainTargetReading> DecodeTerrainWeights(const TerrainTargetImage& source,
                                                  const TerrainFileSize& size,
                                                  TerrainWeightImage& image) noexcept {
    if (!CanImportTerrainWeights(source.format)) {
        image.Clear();
        return Result<TerrainTargetReading>::Failure(ErrorCode::Unsupported);
    }

    return DecodeSamples(source, size, &ReadWeight, image);
}

} // namespace rocks

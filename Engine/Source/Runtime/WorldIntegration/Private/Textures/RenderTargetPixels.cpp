#include <Core/Math/Float16.h>
#include <Platform/Memory.h>
#include <WorldIntegration/Textures/RenderTargetPixels.h>

namespace rocks {

namespace {

inline constexpr float UnormScale8 = 255.0f;
inline constexpr float UnormScale10 = 1023.0f;
inline constexpr float UnormScale2 = 3.0f;

float ReadUnorm8(const uint8* bytes) noexcept {
    return static_cast<float>(*bytes) / UnormScale8;
}

float ReadHalfChannel(const uint8* bytes) noexcept {
    uint16 bits = 0;
    platform::MemoryCopy(&bits, bytes, sizeof(bits));
    return Float16::FromBits(bits).ToFloat();
}

float ReadFloat(const uint8* bytes) noexcept {
    float value = 0.0f;
    platform::MemoryCopy(&value, bytes, sizeof(value));
    return value;
}

// 채널마다 channelBytes byte인 형식의 픽셀 하나를 푼다.
template <float (*Read)(const uint8*) noexcept, usize ChannelBytes, usize Channels>
LinearColor ReadChannels(const uint8* bytes) noexcept {
    float values[4] = {0.0f, 0.0f, 0.0f, 1.0f};
    for (usize channel = 0; channel < Channels; ++channel) {
        values[channel] = Read(bytes + channel * ChannelBytes);
    }

    return LinearColor(values[0], values[1], values[2], values[3]);
}

LinearColor ReadSrgb8(const uint8* bytes) noexcept {
    return LinearColor::FromSRGB(Color(bytes[0], bytes[1], bytes[2], bytes[3]));
}

// 아래 bit부터 R 10, G 10, B 10, A 2다.
LinearColor ReadRgb10A2(const uint8* bytes) noexcept {
    constexpr uint32 Mask10 = 0x3ffu;
    constexpr uint32 GreenShift = 10;
    constexpr uint32 BlueShift = 20;
    constexpr uint32 AlphaShift = 30;
    uint32 bits = 0;
    platform::MemoryCopy(&bits, bytes, sizeof(bits));
    return LinearColor(static_cast<float>(bits & Mask10) / UnormScale10,
                       static_cast<float>((bits >> GreenShift) & Mask10) / UnormScale10,
                       static_cast<float>((bits >> BlueShift) & Mask10) / UnormScale10,
                       static_cast<float>(bits >> AlphaShift) / UnormScale2);
}

using PixelReader = LinearColor (*)(const uint8* bytes) noexcept;

PixelReader PixelReaderOf(graphics::PixelFormat format) noexcept {
    using graphics::PixelFormat;
    constexpr usize HalfBytes = sizeof(uint16);
    constexpr usize FloatBytes = sizeof(float);
    switch (format) {
    case PixelFormat::R8Unorm:
        return &ReadChannels<&ReadUnorm8, 1, 1>;
    case PixelFormat::RG8Unorm:
        return &ReadChannels<&ReadUnorm8, 1, 2>;
    case PixelFormat::RGBA8Unorm:
        return &ReadChannels<&ReadUnorm8, 1, 4>;
    case PixelFormat::RGBA8UnormSrgb:
        return &ReadSrgb8;
    case PixelFormat::RGB10A2Unorm:
        return &ReadRgb10A2;
    case PixelFormat::R16Float:
        return &ReadChannels<&ReadHalfChannel, HalfBytes, 1>;
    case PixelFormat::RG16Float:
        return &ReadChannels<&ReadHalfChannel, HalfBytes, 2>;
    case PixelFormat::RGBA16Float:
        return &ReadChannels<&ReadHalfChannel, HalfBytes, 4>;
    case PixelFormat::R32Float:
        return &ReadChannels<&ReadFloat, FloatBytes, 1>;
    case PixelFormat::RG32Float:
        return &ReadChannels<&ReadFloat, FloatBytes, 2>;
    case PixelFormat::RGBA32Float:
        return &ReadChannels<&ReadFloat, FloatBytes, 4>;
    default:
        return nullptr;
    }
}

} // namespace

Result<void> RenderTargetToLinear(graphics::PixelFormat format, Span<const uint8> bytes,
                                  Span<LinearColor> out) noexcept {
    const PixelReader read = PixelReaderOf(format);
    if (read == nullptr) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    const usize pixelBytes = graphics::GetPixelFormatInfo(format).blockBytes;
    if (bytes.Size() % pixelBytes != 0 || bytes.Size() / pixelBytes != out.Size()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    for (usize index = 0; index < out.Size(); ++index) {
        out[index] = read(bytes.Data() + index * pixelBytes);
    }

    return Result<void>::Success();
}

} // namespace rocks

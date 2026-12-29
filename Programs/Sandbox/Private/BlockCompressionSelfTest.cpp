#include "BlockCompressionSelfTest.h"
#include "SandboxShaders.h"

#include <Core/Containers/Array.h>
#include <Core/Math/MathUtility.h>
#include <Graphics/DeviceCaps.h>
#include <Platform/Memory.h>
#include <Texture/TextureBlockDecode.h>
#include <stdio.h>

namespace sandbox {

namespace {

using namespace rocks;
using namespace rocks::graphics;

constexpr uint32 BlocksPerSide = 16;
constexpr uint32 ImageExtent = BlocksPerSide * TextureBlockSize;
constexpr uint32 ImageBytes = ImageExtent * ImageExtent * TextureBlockTexelBytes;
constexpr uint32 SmallBlockBytes = 8;
constexpr uint32 LargeBlockBytes = 16;
constexpr uint32 GroupSide = 8;

// 그림은 가로 띠 넷이고 띠마다 무늬가 다르다.
constexpr uint32 PatternCount = 4;
constexpr uint32 BlocksPerPattern = BlocksPerSide * BlocksPerSide / PatternCount;
constexpr const char* PatternNames[PatternCount] = {"one color", "two colors", "slopes", "mixed"};

uint32 failures = 0;
const char* backendName = "";

void Check(bool condition, const char* what) noexcept {
    if (!condition) {
        ++failures;
        printf("  [FAIL] %s block compression: %s\n", backendName, what);
    }
}

void PrintLastError(Device& device) noexcept {
    printf("    %.*s\n", static_cast<int>(device.LastError().ByteCount()),
           device.LastError().Data());
}

enum class BlockDecoder : uint8 {
    // Texture 모듈의 디코더로 푼다.
    Bc,
    Etc2Rgb,
    Etc2Rgba,
    EacR11,
    EacRg11
};

// 압축 종류 하나다. 오차 상한은 8 bit 눈금의 평균 제곱이고, 같은 그림을 D3D11 참조 장치(WARP)에서
// 잰 값에 여유 25%를 더했다. BC 색의 한 색 무늬는 셰이더의 식을 CPU로 계산한 0.797에 더했다.
struct Compression {
    const char* name;
    const shaders::ShaderTypeDesc& shader;
    PixelFormat format;
    BlockDecoder decoder;
    TextureBlockFormat blockFormat;
    uint32 blockBytes;
    // 앞에서부터 원본과 견주는 채널 수다. 알파는 따로 견준다.
    uint32 channels;
    bool alpha;
    bool yCoCg;
    float limits[PatternCount];
    float alphaLimits[PatternCount];
};

const Compression Compressions[] = {
    {"BC1",
     shaders::BlockCompressionBc1CS,
     PixelFormat::BC1Unorm,
     BlockDecoder::Bc,
     TextureBlockFormat::Bc1,
     SmallBlockBytes,
     3,
     false,
     false,
     {1.0f, 87.0f, 15.0f, 6.5f},
     {}},
    {"BC3",
     shaders::BlockCompressionBc3CS,
     PixelFormat::BC3Unorm,
     BlockDecoder::Bc,
     TextureBlockFormat::Bc3,
     LargeBlockBytes,
     3,
     true,
     false,
     {1.0f, 87.0f, 15.0f, 6.5f},
     {0.0f, 25.0f, 1.0f, 1.2f}},
    {"BC3 YCoCg",
     shaders::BlockCompressionBc3YCoCgCS,
     PixelFormat::BC3Unorm,
     BlockDecoder::Bc,
     TextureBlockFormat::Bc3,
     LargeBlockBytes,
     3,
     false,
     true,
     {1.0f, 73.0f, 6.7f, 5.3f},
     {}},
    {"BC4",
     shaders::BlockCompressionBc4CS,
     PixelFormat::BC4Unorm,
     BlockDecoder::Bc,
     TextureBlockFormat::Bc4,
     SmallBlockBytes,
     1,
     false,
     false,
     {0.0f, 27.0f, 1.2f, 1.3f},
     {}},
    {"BC5",
     shaders::BlockCompressionBc5CS,
     PixelFormat::BC5Unorm,
     BlockDecoder::Bc,
     TextureBlockFormat::Bc5,
     LargeBlockBytes,
     2,
     false,
     false,
     {0.0f, 29.0f, 1.2f, 1.2f},
     {}},
    {"ETC2 RGB",
     shaders::BlockCompressionEtc2RgbCS,
     PixelFormat::ETC2RGB8Unorm,
     BlockDecoder::Etc2Rgb,
     TextureBlockFormat::Bc1,
     SmallBlockBytes,
     3,
     false,
     false,
     {1.4f, 1.7f, 1.3f, 38.0f},
     {}},
    {"ETC2 RGBA",
     shaders::BlockCompressionEtc2RgbaCS,
     PixelFormat::ETC2RGBA8Unorm,
     BlockDecoder::Etc2Rgba,
     TextureBlockFormat::Bc1,
     LargeBlockBytes,
     3,
     true,
     false,
     {1.4f, 1.7f, 1.3f, 38.0f},
     {0.0f, 16.0f, 1.2f, 1.2f}},
    {"ETC2 YCoCg",
     shaders::BlockCompressionEtc2YCoCgCS,
     PixelFormat::ETC2RGBA8Unorm,
     BlockDecoder::Etc2Rgba,
     TextureBlockFormat::Bc1,
     LargeBlockBytes,
     3,
     false,
     true,
     {1.2f, 9.0f, 1.1f, 36.0f},
     {}},
    {"EAC R11",
     shaders::BlockCompressionEacR11CS,
     PixelFormat::EACR11Unorm,
     BlockDecoder::EacR11,
     TextureBlockFormat::EacR11,
     SmallBlockBytes,
     1,
     false,
     false,
     {0.0f, 16.0f, 1.4f, 1.2f},
     {}},
    {"EAC RG11",
     shaders::BlockCompressionEacRg11CS,
     PixelFormat::EACRG11Unorm,
     BlockDecoder::EacRg11,
     TextureBlockFormat::EacR11,
     LargeBlockBytes,
     2,
     false,
     false,
     {0.0f, 17.5f, 1.2f, 1.2f},
     {}},
};

// 띠마다 무늬가 다른 결정적 그림이다: 블록마다 한 색, 두 색을 대각선으로 잇는 것, 채널마다 다른
// 기울기, 두 색 사이에서 고르게 흩어진 값.
void FillImage(Span<uint8> pixels) noexcept {
    uint32 state = 2026;
    const auto next = [&state]() noexcept {
        state = state * 1664525u + 1013904223u;
        return state >> 16;
    };
    for (uint32 block = 0; block < BlocksPerSide * BlocksPerSide; ++block) {
        float first[4] = {};
        float second[4] = {};
        float slopeX[4] = {};
        float slopeY[4] = {};
        for (uint32 channel = 0; channel < 4; ++channel) {
            first[channel] = static_cast<float>(next() & 255u);
            second[channel] = static_cast<float>(next() & 255u);
            slopeX[channel] = static_cast<float>(next() % 13u) - 6.0f;
            slopeY[channel] = static_cast<float>(next() % 13u) - 6.0f;
        }

        const uint32 row = block / BlocksPerSide * TextureBlockSize;
        const uint32 column = block % BlocksPerSide * TextureBlockSize;
        for (uint32 texel = 0; texel < TextureBlockTexels; ++texel) {
            const uint32 x = texel % TextureBlockSize;
            const uint32 y = texel / TextureBlockSize;
            const float random = static_cast<float>(next() & 255u) / 255.0f;
            uint8* pixel =
                pixels.Data() + ((row + y) * ImageExtent + column + x) * TextureBlockTexelBytes;
            for (uint32 channel = 0; channel < 4; ++channel) {
                const float difference = second[channel] - first[channel];
                float value = first[channel];
                switch (block / BlocksPerPattern) {
                case 1:
                    value += difference * static_cast<float>(x + y) / 6.0f;
                    break;
                case 2:
                    value = 64.0f + value * 0.5f +
                            slopeX[channel] * (static_cast<float>(x) - 1.5f) +
                            slopeY[channel] * (static_cast<float>(y) - 1.5f);
                    break;
                case 3:
                    value += difference * random * 0.25f;
                    break;
                default:
                    break;
                }

                pixel[channel] = static_cast<uint8>(math::Clamp(value, 0.0f, 255.0f) + 0.5f);
            }
        }
    }
}

uint64 ReadBigEndian(const uint8* bytes) noexcept {
    uint64 value = 0;
    for (uint32 index = 0; index < SmallBlockBytes; ++index) {
        value = (value << 8) | bytes[index];
    }

    return value;
}

// ETC 블록의 bit 자리 [low, low + count)의 값이다(가장 앞 byte의 윗 bit가 63).
int32 EtcBits(uint64 block, uint32 low, uint32 count) noexcept {
    return static_cast<int32>((block >> low) & ((uint64{1} << count) - 1));
}

// ETC2 RGB 블록을 푼다(Khronos Data Format Specification의 ETC2 RGB). T·H 방식은 압축 셰이더가
// 만들지 않으므로 거짓이다.
bool DecodeEtc2Color(const uint8* bytes, uint8 (&texels)[TextureBlockRgbaBytes]) noexcept {
    constexpr int32 Modifiers[8][2] = {{2, 8},   {5, 17},  {9, 29},   {13, 42},
                                       {18, 60}, {24, 80}, {33, 106}, {47, 183}};
    const uint64 block = ReadBigEndian(bytes);
    int32 bases[2][3] = {};
    if (EtcBits(block, 33, 1) == 0) {
        for (uint32 channel = 0; channel < 3; ++channel) {
            bases[0][channel] = EtcBits(block, 60 - channel * 8, 4) * 17;
            bases[1][channel] = EtcBits(block, 56 - channel * 8, 4) * 17;
        }
    } else {
        for (uint32 channel = 0; channel < 3; ++channel) {
            const int32 first = EtcBits(block, 59 - channel * 8, 5);
            const int32 raw = EtcBits(block, 56 - channel * 8, 3);
            const int32 second = first + (raw > 3 ? raw - 8 : raw);
            if (second < 0 || second > 31) {
                if (channel != 2) {
                    return false;
                }

                // planar다: 원점, 가로 끝, 세로 끝의 색(6·7·6 bit)이다.
                const int32 levels[3][3] = {
                    {EtcBits(block, 57, 6), (EtcBits(block, 56, 1) << 6) | EtcBits(block, 49, 6),
                     (EtcBits(block, 48, 1) << 5) | (EtcBits(block, 43, 2) << 3) |
                         EtcBits(block, 39, 3)},
                    {(EtcBits(block, 34, 5) << 1) | EtcBits(block, 32, 1), EtcBits(block, 25, 7),
                     EtcBits(block, 19, 6)},
                    {EtcBits(block, 13, 6), EtcBits(block, 6, 7), EtcBits(block, 0, 6)}};
                for (uint32 texel = 0; texel < TextureBlockTexels; ++texel) {
                    const auto x = static_cast<int32>(texel % TextureBlockSize);
                    const auto y = static_cast<int32>(texel / TextureBlockSize);
                    for (uint32 plane = 0; plane < 3; ++plane) {
                        const auto expand = [plane](int32 level) noexcept {
                            return plane == 1 ? (level << 1) | (level >> 6)
                                              : (level << 2) | (level >> 4);
                        };
                        const int32 origin = expand(levels[0][plane]);
                        const int32 value =
                            (x * (expand(levels[1][plane]) - origin) +
                             y * (expand(levels[2][plane]) - origin) + 4 * origin + 2) >>
                            2;
                        texels[texel * 4 + plane] = static_cast<uint8>(math::Clamp(value, 0, 255));
                    }

                    texels[texel * 4 + 3] = 255;
                }

                return true;
            }

            bases[0][channel] = (first << 3) | (first >> 2);
            bases[1][channel] = (second << 3) | (second >> 2);
        }
    }

    const bool flipped = EtcBits(block, 32, 1) != 0;
    const int32 tables[2] = {EtcBits(block, 37, 3), EtcBits(block, 34, 3)};
    for (uint32 texel = 0; texel < TextureBlockTexels; ++texel) {
        const uint32 x = texel % TextureBlockSize;
        const uint32 y = texel / TextureBlockSize;
        const uint32 position = x * TextureBlockSize + y;
        const uint32 side = (flipped ? y : x) / 2;
        const int32 size = Modifiers[tables[side]][EtcBits(block, position, 1)];
        const int32 modifier = EtcBits(block, position + 16, 1) != 0 ? -size : size;
        for (uint32 channel = 0; channel < 3; ++channel) {
            texels[texel * 4 + channel] =
                static_cast<uint8>(math::Clamp(bases[side][channel] + modifier, 0, 255));
        }

        texels[texel * 4 + 3] = 255;
    }

    return true;
}

void DecodeEtc2Alpha(const uint8* bytes, uint8 (&texels)[TextureBlockRgbaBytes]) noexcept {
    const uint64 block = ReadBigEndian(bytes);
    const int32 base = EtcBits(block, 56, 8);
    const int32 multiplier = EtcBits(block, 52, 4);
    const auto& modifiers = TextureEacModifiers[EtcBits(block, 48, 4)];
    for (uint32 texel = 0; texel < TextureBlockTexels; ++texel) {
        const uint32 position =
            texel % TextureBlockSize * TextureBlockSize + texel / TextureBlockSize;
        const int32 modifier = modifiers[EtcBits(block, 45 - position * 3, 3)];
        texels[texel * 4 + 3] =
            static_cast<uint8>(math::Clamp(base + modifier * multiplier, 0, 255));
    }
}

void DecodeR11Channel(const uint8* bytes, uint32 channel,
                      uint8 (&texels)[TextureBlockRgbaBytes]) noexcept {
    uint16 values[TextureBlockTexels] = {};
    DecodeEacR11Block(bytes, values);
    for (uint32 texel = 0; texel < TextureBlockTexels; ++texel) {
        texels[texel * 4 + channel] = static_cast<uint8>(
            static_cast<float>(values[texel]) * 255.0f / static_cast<float>(TextureEacR11Max) +
            0.5f);
    }
}

bool DecodeBlock(const Compression& compression, const uint8* bytes,
                 uint8 (&texels)[TextureBlockRgbaBytes]) noexcept {
    switch (compression.decoder) {
    case BlockDecoder::Bc:
        DecodeTextureBlock(compression.blockFormat, bytes, texels);
        return true;
    case BlockDecoder::Etc2Rgb:
        return DecodeEtc2Color(bytes, texels);
    case BlockDecoder::Etc2Rgba:
        if (!DecodeEtc2Color(bytes + SmallBlockBytes, texels)) {
            return false;
        }

        DecodeEtc2Alpha(bytes, texels);
        return true;
    case BlockDecoder::EacR11:
        DecodeR11Channel(bytes, 0, texels);
        return true;
    case BlockDecoder::EacRg11:
        DecodeR11Channel(bytes, 0, texels);
        DecodeR11Channel(bytes + SmallBlockBytes, 1, texels);
        return true;
    }

    return false;
}

// YCoCg로 저장한 texel(Co, Cg, 배율, Y)의 색이다(Color/ScaledYCoCg.rsh의 DecodeScaledYCoCg).
void DecodeYCoCg(const uint8* stored, float (&color)[4]) noexcept {
    const float scale = static_cast<float>(stored[2]) / 8.0f + 1.0f;
    const float orange = (static_cast<float>(stored[0]) - 128.0f) / scale;
    const float green = (static_cast<float>(stored[1]) - 128.0f) / scale;
    const auto luma = static_cast<float>(stored[3]);
    color[0] = math::Clamp(luma + orange - green, 0.0f, 255.0f);
    color[1] = math::Clamp(luma + green, 0.0f, 255.0f);
    color[2] = math::Clamp(luma - orange - green, 0.0f, 255.0f);
}

// 압축 텍스처를 그려 읽는 대상과 파이프라인이다(TextureCopyRegion.rsf의 LevelPS).
struct Canvas {
    Device& device;
    TextureHandle target;
    PipelineHandle pipeline;
    uint32 slot = MaxResourceSlots;

    explicit Canvas(Device& owner) noexcept : device(owner) {
    }

    bool Initialize() noexcept {
        TextureDesc desc;
        desc.width = ImageExtent;
        desc.height = ImageExtent;
        desc.format = PixelFormat::RGBA8Unorm;
        desc.usage = TextureUsage::RenderTarget;
        auto created = device.CreateTexture(desc, {});
        PipelineDesc pipelineDesc;
        pipelineDesc.colorFormats[0] = PixelFormat::RGBA8Unorm;
        pipelineDesc.drawConstantBytes = sizeof(float) * 4;
        slot = shaders::TextureSlot(shaders::TextureCopyRegionLevelPS, "Source");
        auto made = shaders::CreateGraphicsPipeline(
            device, shaders::FullScreenVS, shaders::TextureCopyRegionLevelPS, pipelineDesc);
        if (created) {
            target = created.Value();
        }

        if (made) {
            pipeline = made.Value();
        }

        if (!created || !made) {
            PrintLastError(device);
        }

        return created && made;
    }

    bool Draw(TextureHandle texture, Span<uint8> pixels) noexcept {
        const float level[4] = {0.0f, static_cast<float>(ImageExtent - 1),
                                static_cast<float>(ImageExtent - 1), 0.0f};
        auto frame = device.BeginOffscreen(target, {});
        if (!frame) {
            return false;
        }

        CommandContext& commands = *frame.Value();
        commands.SetPipeline(pipeline);
        commands.SetTexture(ShaderStage::Pixel, slot, texture);
        const bool set = commands.SetDrawConstants(DrawConstantBytes(level)).IsOk();
        commands.Draw(3);
        return device.EndFrame().IsOk() && set && device.ReadPixels(target, pixels).IsOk();
    }

    void Release() noexcept {
        if (!pipeline.IsNull()) {
            device.Retire(pipeline);
        }

        if (!target.IsNull()) {
            device.Retire(target);
        }
    }
};

// 블록을 모두 풀어 decoded에 적고, 무늬마다 원본과의 오차를 상한과 견준다.
bool WithinLimits(const Compression& compression, Span<const uint8> blocks, Span<const uint8> image,
                  Span<uint8> decoded) noexcept {
    double errors[PatternCount] = {};
    double alphaErrors[PatternCount] = {};
    for (uint32 block = 0; block < BlocksPerSide * BlocksPerSide; ++block) {
        uint8 texels[TextureBlockRgbaBytes] = {};
        if (!DecodeBlock(compression, blocks.Data() + block * compression.blockBytes, texels)) {
            printf("    block %u uses an unexpected mode\n", block);
            return false;
        }

        const uint32 row = block / BlocksPerSide * TextureBlockSize;
        const uint32 column = block % BlocksPerSide * TextureBlockSize;
        const uint32 pattern = block / BlocksPerPattern;
        for (uint32 texel = 0; texel < TextureBlockTexels; ++texel) {
            const uint32 offset = ((row + texel / TextureBlockSize) * ImageExtent + column +
                                   texel % TextureBlockSize) *
                                  TextureBlockTexelBytes;
            const uint8* stored = texels + texel * TextureBlockTexelBytes;
            platform::MemoryCopy(decoded.Data() + offset, stored, TextureBlockTexelBytes);
            float color[4] = {};
            for (uint32 channel = 0; channel < 4; ++channel) {
                color[channel] = static_cast<float>(stored[channel]);
            }

            if (compression.yCoCg) {
                DecodeYCoCg(stored, color);
            }

            const auto squared = [&](uint32 channel) noexcept {
                const double difference =
                    static_cast<double>(color[channel]) - image[offset + channel];
                return difference * difference;
            };
            for (uint32 channel = 0; channel < compression.channels; ++channel) {
                errors[pattern] += squared(channel);
            }

            alphaErrors[pattern] += compression.alpha ? squared(3) : 0.0;
        }
    }

    constexpr double Texels = BlocksPerPattern * TextureBlockTexels;
    bool within = true;
    for (uint32 pattern = 0; pattern < PatternCount; ++pattern) {
        const double error = errors[pattern] / (Texels * compression.channels);
        const double alphaError = alphaErrors[pattern] / Texels;
        if (error > static_cast<double>(compression.limits[pattern]) ||
            alphaError > static_cast<double>(compression.alphaLimits[pattern])) {
            printf("    %s: mean squared error %.3f (limit %.3f), alpha %.3f (limit %.3f)\n",
                   PatternNames[pattern], error, static_cast<double>(compression.limits[pattern]),
                   alphaError, static_cast<double>(compression.alphaLimits[pattern]));
            within = false;
        }
    }

    return within;
}

// 장치가 푼 값과 CPU 디코더의 값이 8 bit 눈금에서 다를 수 있는 폭이다. BC1–BC5는 장치마다 섞는 식이
// 달라, 두 끝점이 멀수록 오차가 커도 된다(Direct3D 11.3 Functional Specification 19.5.2절).
float DecodeTolerance(const Compression& compression, const uint8* block, uint32 channel) noexcept {
    if (compression.decoder != BlockDecoder::Bc) {
        return 1.0f;
    }

    constexpr float EndpointFactor = 0.03f;
    // CPU 디코더가 버리는 소수와, 장치가 대상에 적을 때의 반올림이다.
    constexpr float Rounding = 1.5f;
    const TextureBlockFormat format = compression.blockFormat;
    const bool wide = format == TextureBlockFormat::Bc3;
    if (format == TextureBlockFormat::Bc1 || (wide && channel < 3)) {
        constexpr uint32 Shifts[3] = {11, 5, 0};
        constexpr uint32 Levels[3] = {31, 63, 31};
        const uint8* const color = block + (wide ? SmallBlockBytes : 0);
        const auto level = [&](uint32 endpoint) noexcept {
            const uint32 packed = color[endpoint * 2] | (uint32{color[endpoint * 2 + 1]} << 8);
            return static_cast<float>((packed >> Shifts[channel]) & Levels[channel]);
        };
        const float distance =
            math::Abs(level(0) - level(1)) * 255.0f / static_cast<float>(Levels[channel]);
        return Rounding + 1.0f + distance * EndpointFactor;
    }

    const uint8* const single =
        block + (format == TextureBlockFormat::Bc5 ? channel * SmallBlockBytes : 0);
    const float distance = math::Abs(static_cast<float>(single[0]) - static_cast<float>(single[1]));
    return Rounding + (wide ? 1.0f : 0.0f) + distance * EndpointFactor;
}

// 장치가 푼 값이 CPU 디코더와 같은지다.
bool DeviceDecodesTheSame(const Compression& compression, Span<const uint8> blocks,
                          Span<const uint8> drawn, Span<const uint8> decoded) noexcept {
    for (uint32 index = 0; index < ImageBytes; ++index) {
        const uint32 channel = index % TextureBlockTexelBytes;
        const bool stored = channel < compression.channels ||
                            (channel == 3 && (compression.alpha || compression.yCoCg));
        if (!stored) {
            continue;
        }

        const uint32 x = index / TextureBlockTexelBytes % ImageExtent;
        const uint32 y = index / TextureBlockTexelBytes / ImageExtent;
        const uint32 block = y / TextureBlockSize * BlocksPerSide + x / TextureBlockSize;
        const float tolerance =
            DecodeTolerance(compression, blocks.Data() + block * compression.blockBytes, channel);
        const float difference =
            static_cast<float>(drawn[index]) - static_cast<float>(decoded[index]);
        if (math::Abs(difference) > tolerance) {
            printf(
                "    texel (%u, %u) channel %u = %u, the CPU decoder gives %u (tolerance %.2f)\n",
                x, y, channel, drawn[index], decoded[index], static_cast<double>(tolerance));
            return false;
        }
    }

    return true;
}

// 종류 하나를 압축하고, 풀어서 원본과 견주고, 되면 압축 텍스처로 옮겨 그린다. 그려 보았으면 참이다.
bool RunCompression(Canvas& canvas, const Compression& compression, TextureHandle source,
                    Span<const uint8> image, Allocator& allocator) noexcept {
    Device& device = canvas.device;
    const bool small = compression.blockBytes == SmallBlockBytes;
    char what[128];
    TextureDesc blockDesc;
    blockDesc.width = BlocksPerSide;
    blockDesc.height = BlocksPerSide;
    blockDesc.format = small ? PixelFormat::RGBA16Uint : PixelFormat::RGBA32Uint;
    blockDesc.usage = TextureUsage::Storage;
    blockDesc.sampler.filter = Filter::Point;
    auto blocks = device.CreateTexture(blockDesc, {});
    ComputePipelineDesc pipelineDesc;
    pipelineDesc.bindings.writableTextures[0] = small ? "SmallBlocks" : "LargeBlocks";
    auto pipeline = shaders::CreateComputePipeline(device, compression.shader, pipelineDesc);
    TextureViewDesc writeDesc;
    writeDesc.access = ViewAccess::ReadWrite;
    auto write = blocks ? device.CreateTextureView(blocks.Value(), writeDesc)
                        : Result<TextureHandle>::Failure(ErrorCode::InvalidArgument);
    snprintf(what, sizeof(what), "%s block texture and pipeline are created", compression.name);
    Check(blocks && pipeline && write, what);
    if (!blocks || !pipeline || !write) {
        PrintLastError(device);
    }

    const bool sampled = HasPixelFormatCaps(device.GetPixelFormatCaps(compression.format),
                                            PixelFormatCaps::Sampled) &&
                         device.Caps().features.textureRegionCopyReinterpret;
    TextureHandle compressed;
    if (sampled) {
        TextureDesc desc;
        desc.width = ImageExtent;
        desc.height = ImageExtent;
        desc.format = compression.format;
        desc.sampler.filter = Filter::Point;
        Array<uint8> zeros(allocator);
        const bool sized = zeros.TryResize(static_cast<usize>(TextureDataBytes(desc))).IsOk();
        auto created = sized ? device.CreateTexture(desc, zeros.View())
                             : Result<TextureHandle>::Failure(ErrorCode::OutOfMemory);
        snprintf(what, sizeof(what), "%s texture is created", compression.name);
        Check(created.IsOk(), what);
        if (created) {
            compressed = created.Value();
        }
    }

    bool copiedBlocks = false;
    if (blocks && pipeline && write) {
        auto frame = device.BeginPass(PassDesc{});
        if (frame) {
            CommandContext& commands = *frame.Value();
            commands.SetPipeline(pipeline.Value());
            commands.SetTexture(ShaderStage::Compute,
                                shaders::TextureSlot(compression.shader, "Source"), source);
            commands.SetWritableTexture(0, write.Value());
            commands.Dispatch(BlocksPerSide / GroupSide, BlocksPerSide / GroupSide);
            if (!compressed.IsNull()) {
                TextureCopyRegion region;
                region.size = IntVec2(BlocksPerSide, BlocksPerSide);
                const Result<void> copied =
                    commands.CopyTextureRegion(compressed, blocks.Value(), region);
                // 데스크톱 OpenGL은 ETC2로 옮기지 못하는 장치가 있다(TextureCopyRegionSelfTest).
                const bool unsupported = !copied && copied.Error() == ErrorCode::Unsupported &&
                                         device.Info().backend == Backend::OpenGL;
                snprintf(what, sizeof(what), "%s blocks are copied in the pass that made them",
                         compression.name);
                Check(copied || unsupported, what);
                copiedBlocks = copied.IsOk();
            }
        }

        Array<uint8> words(allocator);
        Array<uint8> decoded(allocator);
        Array<uint8> drawn(allocator);
        const usize blockBytes =
            static_cast<usize>(BlocksPerSide) * BlocksPerSide * compression.blockBytes;
        const bool read = frame && device.EndFrame() && words.TryResize(blockBytes) &&
                          decoded.TryResize(ImageBytes) && drawn.TryResize(ImageBytes) &&
                          device.ReadTexture(blocks.Value(), 0, 0, words.View());
        snprintf(what, sizeof(what), "%s blocks are read back", compression.name);
        Check(read, what);
        if (!read) {
            PrintLastError(device);
        }

        if (read) {
            snprintf(what, sizeof(what), "%s keeps the error of every pattern in its limit",
                     compression.name);
            Check(WithinLimits(compression, words.View(), image, decoded.View()), what);
            if (copiedBlocks) {
                snprintf(what, sizeof(what), "the device decodes %s blocks like the CPU decoder",
                         compression.name);
                Check(canvas.Draw(compressed, drawn.View()) &&
                          DeviceDecodesTheSame(compression, words.View(), drawn.View(),
                                               decoded.View()),
                      what);
            }
        }
    }

    if (!compressed.IsNull()) {
        device.Retire(compressed);
    }

    if (write) {
        device.Retire(write.Value());
    }

    if (pipeline) {
        device.Retire(pipeline.Value());
    }

    if (blocks) {
        device.Retire(blocks.Value());
    }

    return copiedBlocks;
}

} // namespace

uint32 RunBlockCompressionChecks(const char* name, Device& device, Allocator& allocator) noexcept {
    failures = 0;
    backendName = name;
    if (!device.Caps().features.computeShaders) {
        printf("  %s block compression: skipped, no compute shaders\n", name);
        return failures;
    }

    const uint64 validationBefore = device.ValidationErrorCount();
    Array<uint8> image(allocator);
    TextureDesc desc;
    desc.width = ImageExtent;
    desc.height = ImageExtent;
    desc.format = PixelFormat::RGBA8Unorm;
    desc.sampler.filter = Filter::Point;
    const bool sized = image.TryResize(ImageBytes).IsOk();
    if (sized) {
        FillImage(image.View());
    }

    auto source = sized ? device.CreateTexture(desc, image.View())
                        : Result<TextureHandle>::Failure(ErrorCode::OutOfMemory);
    Canvas canvas(device);
    const bool ready = canvas.Initialize() && source;
    Check(ready, "the source image and the drawing target are created");
    uint32 drawn = 0;
    if (ready) {
        for (const Compression& compression : Compressions) {
            drawn += RunCompression(canvas, compression, source.Value(), image.View(), allocator)
                         ? 1u
                         : 0u;
        }
    }

    if (source) {
        device.Retire(source.Value());
    }

    canvas.Release();
    Check(device.WaitIdle().IsOk(), "wait idle");
    Check(device.ValidationErrorCount() == validationBefore, "no validation errors");
    printf("  %s block compression: %u failures, %u of %zu formats decoded by the device\n", name,
           failures, drawn, sizeof(Compressions) / sizeof(Compressions[0]));
    return failures;
}

} // namespace sandbox

#include "NvidiaColorBlock.h"

namespace sandbox {

namespace {

// BC3 블록에서 색 블록이 시작하는 자리다(앞 8 byte는 알파다).
constexpr uint32 Bc3ColorOffset = 8;
constexpr uint32 ColorIndexOffset = 4;
constexpr uint32 PaletteSize = 4;

// 565 끝점 하나다. 빨강과 파랑은 5 bit 그대로 섞고, 초록만 8 bit로 넓힌 뒤 섞는다.
struct Endpoint {
    explicit Endpoint(uint32 packed) noexcept
        : red(static_cast<int32>(packed >> 11)), blue(static_cast<int32>(packed & 31u)) {
        const int32 stored = static_cast<int32>((packed >> 5) & 63u);
        green = (stored << 2) | (stored >> 4);
    }

    int32 red;
    int32 green = 0;
    int32 blue;
};

// 5 bit 값 셋(4색)이나 둘(3색)의 합을 8 bit로 넓힌다: 합 × 255 / (31 × 개수)의 근사다.
int32 WidenThird(int32 sum) noexcept {
    return sum * 22 / 8;
}

int32 WidenHalf(int32 sum) noexcept {
    return sum * 33 / 8;
}

// from에서 difference의 weight / 256만큼 간 초록이다.
int32 MixGreen(int32 from, int32 difference, int32 weight) noexcept {
    return (256 * from + difference / 4 + 128 + difference * weight) / 256;
}

} // namespace

void DecodeTextureBlockNvidia(TextureBlockFormat format, const uint8* block,
                              uint8 (&texels)[TextureBlockRgbaBytes]) noexcept {
    DecodeTextureBlock(format, block, texels);
    const bool isBc3 = format == TextureBlockFormat::Bc3;
    if (!isBc3 && format != TextureBlockFormat::Bc1) {
        return;
    }

    constexpr int32 ThirdWeight = 80;
    constexpr int32 HalfWeight = 128;
    const uint8* const color = block + (isBc3 ? Bc3ColorOffset : 0u);
    const uint32 packed0 = uint32{color[0]} | (uint32{color[1]} << 8);
    const uint32 packed1 = uint32{color[2]} | (uint32{color[3]} << 8);
    const Endpoint a(packed0);
    const Endpoint b(packed1);
    const int32 difference = b.green - a.green;
    int32 palette[PaletteSize][3] = {
        {WidenThird(3 * a.red), a.green, WidenThird(3 * a.blue)},
        {WidenThird(3 * b.red), b.green, WidenThird(3 * b.blue)},
    };
    if (isBc3 || packed0 > packed1) {
        palette[2][0] = WidenThird(2 * a.red + b.red);
        palette[2][1] = MixGreen(a.green, difference, ThirdWeight);
        palette[2][2] = WidenThird(2 * a.blue + b.blue);
        palette[3][0] = WidenThird(2 * b.red + a.red);
        palette[3][1] = MixGreen(b.green, -difference, ThirdWeight);
        palette[3][2] = WidenThird(2 * b.blue + a.blue);
    } else {
        // 셋째 색은 가운데 색이고 넷째는 투명한 검정이다.
        palette[2][0] = WidenHalf(a.red + b.red);
        palette[2][1] = MixGreen(a.green, difference, HalfWeight);
        palette[2][2] = WidenHalf(a.blue + b.blue);
    }

    for (uint32 texel = 0; texel < TextureBlockTexels; ++texel) {
        const uint32 row = color[ColorIndexOffset + texel / TextureBlockSize];
        const uint32 index = (row >> (2 * (texel % TextureBlockSize))) & 3u;
        for (uint32 channel = 0; channel < 3; ++channel) {
            texels[texel * TextureBlockTexelBytes + channel] =
                static_cast<uint8>(palette[index][channel]);
        }
    }
}

} // namespace sandbox

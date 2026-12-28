// 텍스처 선형 풀기 시험이다(Docs/Design/AssetSystem 12.17.7절 "선형 풀기", Ignis 14.8.7절 IG3d3):
// 원본 감마 규칙, 원본 mip 0 풀기(sRGB 8비트·float·cube slice 여섯·짧은 bulk), 쿠킹 mip 풀기(비압축
// 형식마다 알려진 texel, sRGB 짝, BGRA 순서, 단일 채널 (R, 0, 0, 1), 스위즐, 블록 형식은 블록
// 디코더와 같은 값·가장자리 블록, ASTC는 DecodeAstcBlocks와 같은 값), 오류(mip 범위·크기
// 0·형식·byte 수).
#include <Base/InitializerList.h>
#include <Core/Math/Float16.h>
#include <Core/Memory/SystemAllocator.h>
#include <DeterministicMath/DeterministicMath.h>
#include <GraphicsTypes/PixelFormat.h>
#include <Meta/GeneratedType.h>
#include <Object/ModuleRegistration.h>
#include <Object/ObjectRegistry.h>
#include <TestSupport/Test.h>
#include <Texture/Texture.generated.h>
#include <Texture/Texture.h>
#include <Texture/TextureBlockDecode.h>
#include <Texture/TextureSource.h>
#include <TextureTools/TextureBlockEncode.h>
#include <TextureTools/TextureLinearDecode.h>

using namespace rocks;

namespace texture_linear_decode_tests_file {

namespace {

using graphics::PixelFormat;

constexpr float Unorm8 = 255.0f;
constexpr float Tolerance = 1.0e-6f;

bool Near(float value, float expected, float tolerance = Tolerance) noexcept {
    return value >= expected - tolerance && value <= expected + tolerance;
}

bool NearColor(const LinearColor& value, float r, float g, float b, float a) noexcept {
    return Near(value.r, r) && Near(value.g, g) && Near(value.b, b) && Near(value.a, a);
}

float Srgb(uint8 encoded) noexcept {
    return static_cast<float>(deterministic::SrgbToLinear(encoded / 255.0));
}

// mip 하나(sizeX × sizeY, slices)의 쿠킹 데이터다.
TexturePlatformData PlatformData(Allocator& allocator, PixelFormat format, uint32 sizeX,
                                 uint32 sizeY, uint32 slices = 1) noexcept {
    TexturePlatformData data(allocator);
    data.pixelFormat = static_cast<uint8>(graphics::PixelFormatNumber(format));
    data.sizeX = sizeX;
    data.sizeY = sizeY;
    data.numSlices = slices;
    data.numMips = 1;
    data.dimension = slices == 6 ? TextureDimension::TextureCube : TextureDimension::Texture2D;
    TextureMipData mip;
    mip.sizeX = sizeX;
    mip.sizeY = sizeY;
    mip.sizeZ = 1;
    CHECK(data.mips.TryPushBack(mip).IsOk());
    return data;
}

template <class T>
Span<const uint8> BytesOf(const T& values) noexcept {
    return Span<const uint8>(reinterpret_cast<const uint8*>(&values), sizeof(values));
}

uint16 HalfBits(float value) noexcept {
    return Float16::FromFloat(value).bits;
}

// registry에 type 텍스처를 만들고 fn(Texture&)을 부른다.
template <class Fn>
void WithTexture(TypeRegistry& types, Allocator& allocator, TypeId type, Fn&& fn) noexcept {
    ObjectRegistry registry(allocator, types, ContextId{0x544c4445ull, 1});
    auto created = registry.NewObject<Texture>(registry.OwnerAccess(), type);
    REQUIRE(created);
    auto borrowed =
        registry.ResolveForWrite<Texture>(registry.OwnerAccess(), created.Value().Handle());
    REQUIRE(borrowed);
    auto value = borrowed.Value().Get();
    REQUIRE(value);
    fn(*value.Value());
}

} // namespace

// UE GetGammaSpace(0): 8비트 정수 원본·sRGB면 sRGB, legacy면 Pow22, 그 밖은 선형이다.
TEST(TextureLinearDecode_SourceGamma) {
    SystemAllocator allocator;
    TypeRegistry types(allocator);
    ModuleRegistration registration(types, allocator);
    REQUIRE(RegisterTextureTypes(registration));
    WithTexture(types, allocator, TypeIdOf<Texture2D>(), [](Texture& texture) noexcept {
        texture.source.format = TextureSourceFormat::RGBA8;
        texture.srgb = 1;
        CHECK(TextureSourceGammaOf(texture) == TextureSourceGamma::Srgb);
        texture.useLegacyGamma = 1;
        CHECK(TextureSourceGammaOf(texture) == TextureSourceGamma::Pow22);
        texture.srgb = 0;
        CHECK(TextureSourceGammaOf(texture) == TextureSourceGamma::Linear);
        texture.srgb = 1;
        texture.source.format = TextureSourceFormat::RGBA16F;
        CHECK(TextureSourceGammaOf(texture) == TextureSourceGamma::Linear);
        texture.source.format = TextureSourceFormat::G16;
        CHECK(TextureSourceGammaOf(texture) == TextureSourceGamma::Linear);
    });
    CHECK(registration.Unregister().IsOk());
}

// 원본 mip 0: sRGB G8은 선형으로, RGBA16F는 그대로, cube는 slice 여섯이다. bulk 뒤 mip은 읽지 않고,
// 짧은 bulk는 CorruptData, 원본 없음은 InvalidArgument다.
TEST(TextureLinearDecode_Source) {
    SystemAllocator allocator;
    TypeRegistry types(allocator);
    ModuleRegistration registration(types, allocator);
    REQUIRE(RegisterTextureTypes(registration));
    WithTexture(types, allocator, TypeIdOf<Texture2D>(), [&](Texture& texture) noexcept {
        // 2 × 1 G8 sRGB, 뒤에 mip 1 byte 하나.
        const uint8 bulk[3] = {64, 200, 99};
        texture.source.format = TextureSourceFormat::G8;
        texture.source.sizeX = 2;
        texture.source.sizeY = 1;
        texture.source.numSlices = 1;
        texture.source.numMips = 2;
        texture.srgb = 1;
        Array<LinearColor> out(allocator);
        REQUIRE(DecodeTextureSourceLinear(allocator, texture.source, TextureSourceGammaOf(texture),
                                          Span<const uint8>(bulk, 3), out)
                    .IsOk());
        REQUIRE(out.Size() == 2);
        CHECK(NearColor(out[0], Srgb(64), Srgb(64), Srgb(64), 1.0f));
        CHECK(NearColor(out[1], Srgb(200), Srgb(200), Srgb(200), 1.0f));

        texture.srgb = 0;
        REQUIRE(DecodeTextureSourceLinear(allocator, texture.source, TextureSourceGammaOf(texture),
                                          Span<const uint8>(bulk, 3), out)
                    .IsOk());
        CHECK(NearColor(out[0], 64 / Unorm8, 64 / Unorm8, 64 / Unorm8, 1.0f));

        auto shortBulk =
            DecodeTextureSourceLinear(allocator, texture.source, TextureSourceGammaOf(texture),
                                      Span<const uint8>(bulk, 1), out);
        CHECK(!shortBulk && shortBulk.Error() == ErrorCode::CorruptData);

        texture.source.format = TextureSourceFormat::Invalid;
        auto missing =
            DecodeTextureSourceLinear(allocator, texture.source, TextureSourceGammaOf(texture),
                                      Span<const uint8>(bulk, 3), out);
        CHECK(!missing && missing.Error() == ErrorCode::InvalidArgument);
    });

    WithTexture(types, allocator, TypeIdOf<TextureCube>(), [&](Texture& texture) noexcept {
        // 1 × 1 cube RGBA16F — 면 f의 값은 (f, 0.5, −1, 1)이다.
        uint16 halfs[6 * 4] = {};
        for (uint32 face = 0; face < 6; ++face) {
            halfs[face * 4 + 0] = HalfBits(static_cast<float>(face));
            halfs[face * 4 + 1] = HalfBits(0.5f);
            halfs[face * 4 + 2] = HalfBits(-1.0f);
            halfs[face * 4 + 3] = HalfBits(1.0f);
        }

        texture.source.format = TextureSourceFormat::RGBA16F;
        texture.source.sizeX = 1;
        texture.source.sizeY = 1;
        texture.source.numSlices = 6;
        Array<LinearColor> out(allocator);
        REQUIRE(DecodeTextureSourceLinear(allocator, texture.source, TextureSourceGammaOf(texture),
                                          BytesOf(halfs), out)
                    .IsOk());
        REQUIRE(out.Size() == 6);
        for (uint32 face = 0; face < 6; ++face) {
            CHECK(NearColor(out[face], static_cast<float>(face), 0.5f, -1.0f, 1.0f));
        }
    });
    CHECK(registration.Unregister().IsOk());
}

// 첫 채널만 풀기: 형식마다 G나 R을 읽고 감마를 풀지 않는다. mip 0만 읽는다.
TEST(TextureLinearDecode_SourceChannel) {
    SystemAllocator allocator;
    TextureSource source;
    source.sizeX = 2;
    source.sizeY = 1;
    source.numSlices = 1;
    const uint8 g8[] = {51, 255};
    const uint8 ga8[] = {51, 1, 255, 2};
    const uint8 rgba8[] = {51, 1, 2, 3, 255, 4, 5, 6};
    const uint16 g16[] = {13107, 65535};
    const uint16 ga16[] = {13107, 1, 65535, 2};
    const uint16 rgba16[] = {13107, 1, 2, 3, 65535, 4, 5, 6};
    const uint16 r16f[] = {HalfBits(0.25f), HalfBits(-3.0f)};
    const uint16 rgba16f[] = {HalfBits(0.25f), 1, 2, 3, HalfBits(-3.0f), 4, 5, 6};
    const float r32f[] = {0.25f, -3.0f};
    const float rgba32f[] = {0.25f, 1.0f, 2.0f, 3.0f, -3.0f, 4.0f, 5.0f, 6.0f};
    const struct {
        TextureSourceFormat format;
        Span<const uint8> bytes;
        float first;
        float second;
    } cases[] = {
        {TextureSourceFormat::G8, BytesOf(g8), 0.2f, 1.0f},
        {TextureSourceFormat::GA8, BytesOf(ga8), 0.2f, 1.0f},
        {TextureSourceFormat::RGBA8, BytesOf(rgba8), 0.2f, 1.0f},
        {TextureSourceFormat::G16, BytesOf(g16), 0.2f, 1.0f},
        {TextureSourceFormat::GA16, BytesOf(ga16), 0.2f, 1.0f},
        {TextureSourceFormat::RGBA16, BytesOf(rgba16), 0.2f, 1.0f},
        {TextureSourceFormat::R16F, BytesOf(r16f), 0.25f, -3.0f},
        {TextureSourceFormat::RGBA16F, BytesOf(rgba16f), 0.25f, -3.0f},
        {TextureSourceFormat::R32F, BytesOf(r32f), 0.25f, -3.0f},
        {TextureSourceFormat::RGBA32F, BytesOf(rgba32f), 0.25f, -3.0f},
    };
    Array<float> values(allocator);
    for (const auto& item : cases) {
        source.format = item.format;
        REQUIRE(DecodeTextureSourceChannel(source, item.bytes, values));
        REQUIRE(values.Size() == 2);
        CHECK(Near(values[0], item.first) && Near(values[1], item.second));
        CHECK(DecodeTextureSourceChannel(source, item.bytes.LeftChop(1), values).Error() ==
              ErrorCode::CorruptData);
    }

    // 뒤 mip이 이어진 bulk에서도 mip 0만 읽는다.
    const uint8 chain[] = {51, 255, 7};
    source.format = TextureSourceFormat::G8;
    source.numMips = 2;
    REQUIRE(DecodeTextureSourceChannel(source, BytesOf(chain), values));
    CHECK(values.Size() == 2);
    source.format = TextureSourceFormat::Invalid;
    CHECK(DecodeTextureSourceChannel(source, BytesOf(chain), values).Error() ==
          ErrorCode::InvalidArgument);
    source.format = TextureSourceFormat::G8;
    source.sizeX = 0;
    CHECK(DecodeTextureSourceChannel(source, BytesOf(chain), values).Error() ==
          ErrorCode::InvalidArgument);
}

// 비압축 쿠킹 형식마다 알려진 texel이다: RGBA8(sRGB 짝), BGRA8 순서, R8·R16·R16F·R32F는 (R, 0,
// 0, 1), RGBA16F·RGBA32F는 그대로, data.srgb도 선형으로 바꾼다. sRGB 변환은 스위즐 앞이다.
TEST(TextureLinearDecode_PlainFormats) {
    SystemAllocator allocator;
    Array<LinearColor> out(allocator);
    const uint8 rgba8[4] = {10, 128, 250, 64};

    TexturePlatformData plain = PlatformData(allocator, PixelFormat::RGBA8Unorm, 1, 1);
    REQUIRE(DecodeTexturePlatformMip(allocator, plain, 0, BytesOf(rgba8), out).IsOk());
    CHECK(NearColor(out[0], 10 / Unorm8, 128 / Unorm8, 250 / Unorm8, 64 / Unorm8));

    TexturePlatformData srgb = PlatformData(allocator, PixelFormat::RGBA8UnormSrgb, 1, 1);
    REQUIRE(DecodeTexturePlatformMip(allocator, srgb, 0, BytesOf(rgba8), out).IsOk());
    CHECK(NearColor(out[0], Srgb(10), Srgb(128), Srgb(250), 64 / Unorm8));
    plain.srgb = true;
    REQUIRE(DecodeTexturePlatformMip(allocator, plain, 0, BytesOf(rgba8), out).IsOk());
    CHECK(NearColor(out[0], Srgb(10), Srgb(128), Srgb(250), 64 / Unorm8));

    TexturePlatformData bgra = PlatformData(allocator, PixelFormat::BGRA8Unorm, 1, 1);
    REQUIRE(DecodeTexturePlatformMip(allocator, bgra, 0, BytesOf(rgba8), out).IsOk());
    CHECK(NearColor(out[0], 250 / Unorm8, 128 / Unorm8, 10 / Unorm8, 64 / Unorm8));

    const uint8 r8[2] = {0, 255};
    TexturePlatformData single = PlatformData(allocator, PixelFormat::R8Unorm, 2, 1);
    REQUIRE(DecodeTexturePlatformMip(allocator, single, 0, BytesOf(r8), out).IsOk());
    REQUIRE(out.Size() == 2);
    CHECK(NearColor(out[0], 0.0f, 0.0f, 0.0f, 1.0f));
    CHECK(NearColor(out[1], 1.0f, 0.0f, 0.0f, 1.0f));

    const uint16 r16 = 32768;
    TexturePlatformData wide = PlatformData(allocator, PixelFormat::R16Unorm, 1, 1);
    REQUIRE(DecodeTexturePlatformMip(allocator, wide, 0, BytesOf(r16), out).IsOk());
    CHECK(NearColor(out[0], 32768.0f / 65535.0f, 0.0f, 0.0f, 1.0f));

    const uint16 r16f = HalfBits(2.5f);
    TexturePlatformData half = PlatformData(allocator, PixelFormat::R16Float, 1, 1);
    REQUIRE(DecodeTexturePlatformMip(allocator, half, 0, BytesOf(r16f), out).IsOk());
    CHECK(NearColor(out[0], 2.5f, 0.0f, 0.0f, 1.0f));

    const float r32f = -3.25f;
    TexturePlatformData single32 = PlatformData(allocator, PixelFormat::R32Float, 1, 1);
    REQUIRE(DecodeTexturePlatformMip(allocator, single32, 0, BytesOf(r32f), out).IsOk());
    CHECK(NearColor(out[0], -3.25f, 0.0f, 0.0f, 1.0f));

    const uint16 rgba16f[4] = {HalfBits(0.25f), HalfBits(8.0f), HalfBits(-1.0f), HalfBits(0.5f)};
    TexturePlatformData halfs = PlatformData(allocator, PixelFormat::RGBA16Float, 1, 1);
    REQUIRE(DecodeTexturePlatformMip(allocator, halfs, 0, BytesOf(rgba16f), out).IsOk());
    CHECK(NearColor(out[0], 0.25f, 8.0f, -1.0f, 0.5f));

    const float rgba32f[4] = {1.5f, 1000.0f, 0.0f, 1.0f};
    TexturePlatformData floats = PlatformData(allocator, PixelFormat::RGBA32Float, 1, 1);
    REQUIRE(DecodeTexturePlatformMip(allocator, floats, 0, BytesOf(rgba32f), out).IsOk());
    CHECK(NearColor(out[0], 1.5f, 1000.0f, 0.0f, 1.0f));

    // 스위즐: (A, R, One, Zero).
    floats.swizzleR = TextureSwizzle::A;
    floats.swizzleG = TextureSwizzle::R;
    floats.swizzleB = TextureSwizzle::One;
    floats.swizzleA = TextureSwizzle::Zero;
    REQUIRE(DecodeTexturePlatformMip(allocator, floats, 0, BytesOf(rgba32f), out).IsOk());
    CHECK(NearColor(out[0], 1.0f, 1.5f, 1.0f, 0.0f));

    // sRGB는 저장 채널에 먼저 걸리고 스위즐은 그 뒤다: 선형 A가 R로 가고(sRGB 변환 없음), sRGB로
    // 푼 R이 A로 간다.
    srgb.swizzleR = TextureSwizzle::A;
    srgb.swizzleA = TextureSwizzle::R;
    REQUIRE(DecodeTexturePlatformMip(allocator, srgb, 0, BytesOf(rgba8), out).IsOk());
    CHECK(NearColor(out[0], 64 / Unorm8, Srgb(128), Srgb(250), Srgb(10)));
}

// 블록 형식은 블록 디코더와 같은 값이다(가장자리 블록은 그림 안 texel만). BC1 단색, BC6H·EAC R11
// 임의 블록, BC7 sRGB 짝은 선형으로.
TEST(TextureLinearDecode_BlockFormats) {
    SystemAllocator allocator;
    Array<LinearColor> out(allocator);

    // BC1 5 × 3(블록 2 × 1): 첫 블록 빨강(0xF800), 둘째 초록(0x07E0), index 0.
    const uint8 bc1[16] = {0x00, 0xF8, 0x00, 0xF8, 0, 0, 0, 0, 0xE0, 0x07, 0xE0, 0x07, 0, 0, 0, 0};
    TexturePlatformData blocks = PlatformData(allocator, PixelFormat::BC1Unorm, 5, 3);
    REQUIRE(DecodeTexturePlatformMip(allocator, blocks, 0, BytesOf(bc1), out).IsOk());
    REQUIRE(out.Size() == 15);
    CHECK(NearColor(out[0], 1.0f, 0.0f, 0.0f, 1.0f));
    CHECK(NearColor(out[3], 1.0f, 0.0f, 0.0f, 1.0f));
    CHECK(NearColor(out[4], 0.0f, 1.0f, 0.0f, 1.0f));
    CHECK(NearColor(out[14], 0.0f, 1.0f, 0.0f, 1.0f));

    // BC6H: DecodeTextureBlockHalf와 같은 값이다.
    uint8 bc6h[16] = {};
    for (uint32 index = 0; index < 16; ++index) {
        bc6h[index] = static_cast<uint8>(index * 37 + 3);
    }

    TexturePlatformData hdr = PlatformData(allocator, PixelFormat::BC6HUfloat, 4, 4);
    REQUIRE(DecodeTexturePlatformMip(allocator, hdr, 0, BytesOf(bc6h), out).IsOk());
    uint16 halfs[TextureBlockTexels * 4] = {};
    DecodeTextureBlockHalf(bc6h, halfs);
    for (uint32 texel = 0; texel < TextureBlockTexels; ++texel) {
        CHECK(out[texel].r == Float16::FromBits(halfs[texel * 4]).ToFloat());
        CHECK(out[texel].g == Float16::FromBits(halfs[texel * 4 + 1]).ToFloat());
        CHECK(out[texel].b == Float16::FromBits(halfs[texel * 4 + 2]).ToFloat());
    }

    // EAC R11: value / 2047, (R, 0, 0, 1).
    const uint8 eac[8] = {103, 0x2d, 0x12, 0x34, 0x56, 0x78, 0x9a, 0xbc};
    TexturePlatformData r11 = PlatformData(allocator, PixelFormat::EACR11Unorm, 4, 4);
    REQUIRE(DecodeTexturePlatformMip(allocator, r11, 0, BytesOf(eac), out).IsOk());
    uint16 values[TextureBlockTexels] = {};
    DecodeEacR11Block(eac, values);
    for (uint32 texel = 0; texel < TextureBlockTexels; ++texel) {
        CHECK(NearColor(out[texel], values[texel] / 2047.0f, 0.0f, 0.0f, 1.0f));
    }

    // BC7 sRGB 짝: RGBA8 디코드를 선형으로 바꾼다.
    uint8 bc7[16] = {};
    for (uint32 index = 0; index < 16; ++index) {
        bc7[index] = static_cast<uint8>(0xA5 ^ (index * 29));
    }

    bc7[0] = 0x40; // 모드 6.
    TexturePlatformData srgb = PlatformData(allocator, PixelFormat::BC7UnormSrgb, 4, 4);
    REQUIRE(DecodeTexturePlatformMip(allocator, srgb, 0, BytesOf(bc7), out).IsOk());
    uint8 rgba[TextureBlockRgbaBytes] = {};
    DecodeTextureBlock(TextureBlockFormat::Bc7, bc7, rgba);
    for (uint32 texel = 0; texel < TextureBlockTexels; ++texel) {
        const uint8* c = rgba + texel * 4;
        CHECK(NearColor(out[texel], Srgb(c[0]), Srgb(c[1]), Srgb(c[2]), c[3] / Unorm8));
    }
}

// ASTC는 DecodeAstcBlocks와 같은 값이다(6 × 6 블록 하나, 5 × 5 그림).
TEST(TextureLinearDecode_Astc) {
    SystemAllocator allocator;
    // void-extent 블록(단색 — 0x1FC 머리, 범위 없음, RGBA16 색)이면 어떤 astcenc에서도 유효하다.
    const uint8 block[16] = {0xFC, 0xFD, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF,
                             0x00, 0x80, 0x00, 0x40, 0x00, 0x20, 0xFF, 0xFF};
    TexturePlatformData data = PlatformData(allocator, PixelFormat::ASTC6x6Unorm, 5, 5);
    Array<LinearColor> out(allocator);
    REQUIRE(DecodeTexturePlatformMip(allocator, data, 0, BytesOf(block), out).IsOk());
    REQUIRE(out.Size() == 25);
    uint8 rgba[25 * 4] = {};
    REQUIRE(DecodeAstcBlocks(TextureBlockFormat::Astc6x6, BytesOf(block), 5, 5, 1, false,
                             Span<uint8>(rgba, sizeof(rgba)))
                .IsOk());
    for (uint32 texel = 0; texel < 25; ++texel) {
        const uint8* c = rgba + texel * 4;
        CHECK(NearColor(out[texel], c[0] / Unorm8, c[1] / Unorm8, c[2] / Unorm8, c[3] / Unorm8));
    }
}

// 오류: mip 범위 밖·크기 0 InvalidArgument, 표 밖 형식 Unsupported, byte 수 불일치 CorruptData.
TEST(TextureLinearDecode_PlatformErrors) {
    SystemAllocator allocator;
    Array<LinearColor> out(allocator);
    const uint8 bytes[16] = {};
    TexturePlatformData data = PlatformData(allocator, PixelFormat::RGBA8Unorm, 2, 2);
    auto range = DecodeTexturePlatformMip(allocator, data, 1, BytesOf(bytes), out);
    CHECK(!range && range.Error() == ErrorCode::InvalidArgument);

    auto shortBytes =
        DecodeTexturePlatformMip(allocator, data, 0, Span<const uint8>(bytes, 15), out);
    CHECK(!shortBytes && shortBytes.Error() == ErrorCode::CorruptData);

    TexturePlatformData empty = PlatformData(allocator, PixelFormat::RGBA8Unorm, 0, 2);
    auto zero = DecodeTexturePlatformMip(allocator, empty, 0, BytesOf(bytes), out);
    CHECK(!zero && zero.Error() == ErrorCode::InvalidArgument);

    for (const PixelFormat format : {PixelFormat::BC2Unorm, PixelFormat::ETC2RGB8Unorm,
                                     PixelFormat::ASTC4x4Hdr, PixelFormat::Unknown}) {
        TexturePlatformData other = PlatformData(allocator, format, 4, 4);
        auto unsupported = DecodeTexturePlatformMip(allocator, other, 0, BytesOf(bytes), out);
        CHECK(!unsupported && unsupported.Error() == ErrorCode::Unsupported);
    }
}

} // namespace texture_linear_decode_tests_file

#include "ExchangeTestSupport.h"

#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Base/InitializerList.h>

#include <Core/Memory/SystemAllocator.h>
#include <Platform/Memory.h>
#include <TestSupport/Test.h>
#include <UnrealExchange/ExchangeTextureSource.h>
#include <ContentHashing/ContentHasher.h>

// 교환 텍스처 원본 변환 시험이다(Docs/Design/UnrealExchange 4.6절 2번, 4.2절): 형식 9종(그대로
// 옮기기, BGRA 교환, BGRE 해제의 UE FromRGBE 식과 지수 0), 감마 이름, 다층·UDIM·위도경도 거부,
// 클래스 slice 규칙, 크기 상한, 형식·블록·mip·blob 배치 위반, 원본 mip 사슬(개정 33 — mip별 크기·
// 볼륨 깊이·사슬 길이·blob 배치, mip 0부터 잇는 결과), 실패하면 빈 결과.
using namespace rocks;
using namespace rocks::exchange_test;
namespace exchange_texture_source_tests_file {

namespace {

// 원본 JSON의 바꿀 칸이다(기본은 4×2 Texture2D G8 한 층·한 블록·한 mip).
struct SourceSpec {
    StringView className = "Texture2D";
    StringView format = "G8";
    StringView layerFormat = {};
    StringView gamma = "sRGB";
    StringView layout = "u8";
    uint32 components = 1;
    uint32 sizeX = 4;
    uint32 sizeY = 2;
    uint32 slices = 1;
    uint32 mipX = 0;
    uint32 numMips = 1;
    uint32 layers = 1;
    uint32 blocks = 1;
    uint32 blockX = 0;
    bool longLat = false;
    // longLat 값의 JSON 원문이다(비면 longLat에서, "omit"이면 키를 뺀다).
    StringView longLatText = {};
    // 0이면 sizeX × sizeY × slices.
    uint64 count = 0;
    // layers·blocks·mips·pixels 배열에 실제로 쓰는 원소 수다(mipEntries 0은 numMips).
    uint32 layerEntries = 1;
    uint32 blockEntries = 1;
    uint32 mipEntries = 0;
    uint32 pixelEntries = 1;
    // 첫 mip의 sizeY·numSlices다(0은 블록 값).
    uint32 mipY = 0;
    uint32 mipSlices = 0;
    // mip 1의 sizeX·sizeY·numSlices·count다(0은 원본 mip 규칙 값).
    uint32 mip1X = 0;
    uint32 mip1Y = 0;
    uint32 mip1Slices = 0;
    uint64 mip1Count = 0;
};

// mip index의 한 축 크기다(max(1, n >> index)).
uint64 MipExtent(uint64 extent, uint32 index) noexcept {
    const uint64 shifted = extent >> index;
    return shifted > 0 ? shifted : 1;
}

// spec과 pixels로 에셋 JSON을 만들어 읽고 변환한다.
struct Converted {
    explicit Converted(Allocator& allocator) noexcept
        : asset(allocator), diagnostics(allocator), source(allocator) {
    }

    ExchangeAsset asset;
    ExchangeDiagnostics diagnostics;
    ExchangeTextureSource source;
    ExchangeTextureFailure failure;
    Result<void> result = Result<void>::Success();
};

// 배치 이름의 원소 byte 수다(시험이 쓰는 고정 배치만).
uint64 ElementBytes(StringView layout) noexcept {
    return layout == "u8" ? 1 : (layout == "f32" ? 4 : 2);
}

// 문서의 blob 참조는 리더 규칙(bytes = count × components × 원소 크기)을 지키고, pixels는 그와
// 달라도 된다(변환의 byte 수 검사를 시험한다). mipPixels[m]은 mip m의 blob이다(목록보다 뒤 mip은
// 마지막 원소를 가리킨다 — 서로 다른 byte여야 한다).
void Convert(Allocator& allocator, const SourceSpec& spec, Span<const Span<const uint8>> mipPixels,
             Converted& out) noexcept {
    const bool volume = spec.className == "VolumeTexture";
    StringBuilder<8192> text(allocator);
    const StringView layerFormat = spec.layerFormat.IsEmpty() ? spec.format : spec.layerFormat;
    const StringView longLat = spec.longLatText.IsEmpty()
                                   ? (spec.longLat ? StringView("true") : StringView("false"))
                                   : spec.longLatText;
    REQUIRE(text.TryAppendFormat(
        "{{\"objectPath\": \"/Game/T/A.A\", \"class\": \"{}\", \"ueClass\": \"/Script/Engine.{}\", "
        "\"dependencies\": [], \"diagnostics\": [], \"settings\": {{}}, \"data\": {{\"source\": "
        "{{\"format\": \"{}\", \"compression\": \"None\", \"lossyOrigin\": null, ",
        spec.className, spec.className, spec.format));
    if (longLat != "omit") {
        REQUIRE(text.TryAppendFormat("\"longLat\": {}, ", longLat));
    }

    REQUIRE(text.TryAppendFormat("\"numLayers\": {}, \"numBlocks\": {}, \"layers\": [", spec.layers,
                                 spec.blocks));
    for (uint32 layer = 0; layer < spec.layerEntries; ++layer) {
        REQUIRE(text.TryAppendFormat("{}{{\"format\": \"{}\", \"gammaSpace\": \"{}\"}}",
                                     layer == 0 ? "" : ", ", layerFormat, spec.gamma));
    }

    REQUIRE(text.TryAppend("], \"blocks\": ["));
    const uint32 mipEntries = spec.mipEntries != 0 ? spec.mipEntries : spec.numMips;
    for (uint32 block = 0; block < spec.blockEntries; ++block) {
        REQUIRE(text.TryAppendFormat(
            "{}{{\"blockX\": {}, \"blockY\": 0, \"sizeX\": {}, \"sizeY\": {}, \"numSlices\": {}, "
            "\"numMips\": {}, \"mips\": [",
            block == 0 ? "" : ", ", spec.blockX, spec.sizeX, spec.sizeY, spec.slices,
            spec.numMips));
        for (uint32 mip = 0; mip < mipEntries; ++mip) {
            uint64 mipX = MipExtent(spec.sizeX, mip);
            uint64 mipY = MipExtent(spec.sizeY, mip);
            uint64 mipSlices = volume ? MipExtent(spec.slices, mip) : spec.slices;
            const uint64 texels = mipX * mipY * mipSlices;
            uint64 count = texels;
            if (mip == 0) {
                mipX = spec.mipX != 0 ? spec.mipX : mipX;
                mipY = spec.mipY != 0 ? spec.mipY : mipY;
                mipSlices = spec.mipSlices != 0 ? spec.mipSlices : mipSlices;
                count = spec.count != 0 ? spec.count : count;
            } else if (mip == 1) {
                mipX = spec.mip1X != 0 ? spec.mip1X : mipX;
                mipY = spec.mip1Y != 0 ? spec.mip1Y : mipY;
                mipSlices = spec.mip1Slices != 0 ? spec.mip1Slices : mipSlices;
                count = spec.mip1Count != 0 ? spec.mip1Count : count;
            }

            const usize last = mipPixels.Size() - 1;
            const ContentHash digest = ContentHasher::Hash(mipPixels[mip < last ? mip : last]);
            char hex[ContentHash::HexBytes + 1];
            digest.ToHex(hex);
            const uint64 referenced = count * spec.components * ElementBytes(spec.layout);
            REQUIRE(text.TryAppendFormat(
                "{}{{\"sizeX\": {}, \"sizeY\": {}, \"numSlices\": {}, \"pixels\": [",
                mip == 0 ? "" : ", ", mipX, mipY, mipSlices));
            for (uint32 pixel = 0; pixel < spec.pixelEntries; ++pixel) {
                REQUIRE(text.TryAppendFormat(
                    "{}{{\"blob\": \"{}\", \"bytes\": {}, \"layout\": \"{}\", \"components\": {}, "
                    "\"count\": {}}}",
                    pixel == 0 ? "" : ", ", StringView(hex, ContentHash::HexBytes), referenced,
                    spec.layout, spec.components, count));
            }

            REQUIRE(text.TryAppend("]}"));
        }

        REQUIRE(text.TryAppend("]}"));
    }

    REQUIRE(text.TryAppend("]}}}"));
    const Span<const uint8> bytes(reinterpret_cast<const uint8*>(text.View().Data()),
                                  text.View().ByteCount());
    REQUIRE(ReadExchangeAssetDocument(bytes, allocator, out.asset, out.diagnostics));
    // blob byte는 asset.blobs 순서로 넘긴다(digest로 mipPixels에서 찾는다).
    Array<Span<const uint8>> blobs(allocator);
    for (const ExchangeBlobRef& blob : out.asset.blobs) {
        for (const Span<const uint8>& pixels : mipPixels) {
            if (ContentHasher::Hash(pixels) == blob.digest) {
                REQUIRE(blobs.TryPushBack(pixels));
                break;
            }
        }
    }

    REQUIRE(blobs.Size() == out.asset.blobs.Size());
    out.result = ConvertExchangeTextureSource(out.asset, blobs.View(), out.source, out.failure);
}

void Convert(Allocator& allocator, const SourceSpec& spec, Span<const uint8> pixels,
             Converted& out) noexcept {
    const Span<const uint8> mips[] = {pixels};
    Convert(allocator, spec, Span<const Span<const uint8>>(mips), out);
}

bool Rejected(const Converted& converted, AssetDiagnosticCode code, ErrorCode error) noexcept {
    return !converted.result && converted.result.Error() == error &&
           converted.failure.code == code && converted.failure.error == error &&
           converted.source.format == TextureSourceFormat::Invalid &&
           converted.source.pixels.IsEmpty() && converted.source.sizeX == 0 &&
           converted.source.gamma == ExchangeGammaSpace::Linear;
}

float ReadFloat(const Array<uint8>& bytes, usize index) noexcept {
    float value = 0.0f;
    platform::MemoryCopy(&value, bytes.Data() + index * sizeof(float), sizeof(float));
    return value;
}

} // namespace

// 감마 번호는 UE EGammaSpace와 같다(GammaMismatch detail).
static_assert(static_cast<uint8>(ExchangeGammaSpace::Linear) == 0 &&
                  static_cast<uint8>(ExchangeGammaSpace::Pow22) == 1 &&
                  static_cast<uint8>(ExchangeGammaSpace::Srgb) == 2,
              "ExchangeGammaSpace must match UE EGammaSpace");

// 그대로 옮기는 형식 7종: byte가 같고 형식·크기·감마가 맞다.
TEST(UnrealExchange_TextureSourceCopyFormats) {
    SystemAllocator allocator;
    {
        struct Case {
            StringView format;
            StringView layout;
            uint32 components;
            uint32 elementBytes;
            TextureSourceFormat expected;
        };
        const Case cases[] = {
            {"G8", "u8", 1, 1, TextureSourceFormat::G8},
            {"RGBA16", "u16", 4, 2, TextureSourceFormat::RGBA16},
            {"RGBA16F", "f16", 4, 2, TextureSourceFormat::RGBA16F},
            {"G16", "u16", 1, 2, TextureSourceFormat::G16},
            {"RGBA32F", "f32", 4, 4, TextureSourceFormat::RGBA32F},
            {"R16F", "f16", 1, 2, TextureSourceFormat::R16F},
            {"R32F", "f32", 1, 4, TextureSourceFormat::R32F},
        };
        for (const Case& item : cases) {
            SourceSpec spec;
            spec.format = item.format;
            spec.layout = item.layout;
            spec.components = item.components;
            spec.gamma = "Linear";
            Array<uint8> pixels(allocator);
            const usize size = 4 * 2 * item.components * item.elementBytes;
            for (usize index = 0; index < size; ++index) {
                REQUIRE(pixels.TryPushBack(static_cast<uint8>(index * 7 + 1)));
            }

            Converted converted(allocator);
            Convert(allocator, spec, pixels.View(), converted);
            REQUIRE(converted.result);
            CHECK(converted.source.format == item.expected && converted.source.sizeX == 4 &&
                  converted.source.sizeY == 2 && converted.source.numSlices == 1 &&
                  converted.source.gamma == ExchangeGammaSpace::Linear);
            CHECK(converted.source.pixels.Size() == size &&
                  platform::MemoryCompare(converted.source.pixels.Data(), pixels.Data(), size) ==
                      0);
        }
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

// BGRA8 → RGBA8(B·R 교환), BGRE8 → RGBA32F(UE FromRGBE: (값 + 0.5) · 2^(e − 136), 지수 0은
// 검정·알파 1), 감마 이름 셋.
TEST(UnrealExchange_TextureSourceConversions) {
    SystemAllocator allocator;
    {
        SourceSpec spec;
        spec.format = "BGRA8";
        spec.components = 4;
        spec.sizeX = 2;
        spec.sizeY = 1;
        const uint8 bgra[] = {10, 20, 30, 40, 50, 60, 70, 80};
        Converted swapped(allocator);
        Convert(allocator, spec, Span<const uint8>(bgra), swapped);
        REQUIRE(swapped.result);
        const uint8 rgba[] = {30, 20, 10, 40, 70, 60, 50, 80};
        CHECK(swapped.source.format == TextureSourceFormat::RGBA8 &&
              swapped.source.pixels.Size() == sizeof(rgba) &&
              platform::MemoryCompare(swapped.source.pixels.Data(), rgba, sizeof(rgba)) == 0 &&
              swapped.source.gamma == ExchangeGammaSpace::Srgb);

        spec.format = "BGRE8";
        spec.gamma = "Pow22";
        // texel 0: B 255, G 0, R 128, e 136 → 배율 1. texel 1: e 0 → (0, 0, 0, 1).
        const uint8 bgre[] = {255, 0, 128, 136, 9, 9, 9, 0};
        Converted decoded(allocator);
        Convert(allocator, spec, Span<const uint8>(bgre), decoded);
        REQUIRE(decoded.result);
        CHECK(decoded.source.format == TextureSourceFormat::RGBA32F &&
              decoded.source.pixels.Size() == 2 * 16 &&
              decoded.source.gamma == ExchangeGammaSpace::Pow22);
        CHECK(ReadFloat(decoded.source.pixels, 0) == 128.5f &&
              ReadFloat(decoded.source.pixels, 1) == 0.5f &&
              ReadFloat(decoded.source.pixels, 2) == 255.5f &&
              ReadFloat(decoded.source.pixels, 3) == 1.0f);
        CHECK(ReadFloat(decoded.source.pixels, 4) == 0.0f &&
              ReadFloat(decoded.source.pixels, 5) == 0.0f &&
              ReadFloat(decoded.source.pixels, 6) == 0.0f &&
              ReadFloat(decoded.source.pixels, 7) == 1.0f);

        // 작은 지수(e 1 → 2^-135, float 비정상 범위)와 큰 지수(e 255 → 2^119).
        const uint8 extremes[] = {0, 0, 1, 1, 0, 0, 1, 255};
        Converted edge(allocator);
        Convert(allocator, spec, Span<const uint8>(extremes), edge);
        REQUIRE(edge.result);
        const float tiny = 1.5f * 0x1p-135f;
        const float huge = 1.5f * 0x1p119f;
        CHECK(ReadFloat(edge.source.pixels, 0) == tiny &&
              ReadFloat(edge.source.pixels, 2) == 0.5f * 0x1p-135f);
        CHECK(ReadFloat(edge.source.pixels, 4) == huge);
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

// 클래스 slice 규칙(두 mip — 둘째 mip은 볼륨이면 깊이가 반): Cube 6, CubeArray 6의 배수,
// 2DArray·Volume 1 이상, 2D 1.
TEST(UnrealExchange_TextureSourceSlices) {
    SystemAllocator allocator;
    {
        struct Case {
            StringView className;
            uint32 slices;
            bool accepted;
        };
        const Case cases[] = {
            {"Texture2D", 1, true},         {"Texture2D", 2, false},
            {"TextureCube", 6, true},       {"TextureCube", 5, false},
            {"TextureCubeArray", 12, true}, {"TextureCubeArray", 9, false},
            {"Texture2DArray", 3, true},    {"VolumeTexture", 4, true},
        };
        for (const Case& item : cases) {
            SourceSpec spec;
            spec.className = item.className;
            spec.slices = item.slices;
            spec.sizeX = 2;
            spec.sizeY = 2;
            spec.numMips = 2;
            const bool volume = item.className == "VolumeTexture";
            const uint32 mip1Slices = volume ? item.slices / 2 : item.slices;
            Array<uint8> mip0(allocator);
            Array<uint8> mip1(allocator);
            REQUIRE(mip0.TryResize(4 * item.slices));
            REQUIRE(mip1.TryResize(mip1Slices));
            const Span<const uint8> mips[] = {mip0.View(), mip1.View()};
            Converted converted(allocator);
            Convert(allocator, spec, Span<const Span<const uint8>>(mips), converted);
            if (item.accepted) {
                CHECK(converted.result && converted.source.numSlices == item.slices &&
                      converted.source.numMips == 2 &&
                      converted.source.pixels.Size() == 4 * item.slices + mip1Slices);
            } else {
                CHECK(Rejected(converted, AssetDiagnosticCode::InvalidSource,
                               ErrorCode::CorruptData));
            }
        }
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

// 원본 mip 사슬(개정 33): mip마다 형식 대응을 하고 mip 0부터 잇는다. 볼륨은 깊이도 줄고 배열은
// slice가 그대로다. mip별 크기·slice·count·byte 수와 사슬 길이 위반은 CorruptBundle이다.
TEST(UnrealExchange_TextureSourceMips) {
    SystemAllocator allocator;
    {
        // mip m의 byte를 서로 다르게 채운다(값 = 10 × m + 순번).
        auto fill = [](Array<uint8>& bytes, usize size, uint8 mip) noexcept {
            REQUIRE(bytes.TryResize(size));
            for (usize index = 0; index < size; ++index) {
                bytes[index] = static_cast<uint8>(10 * mip + index);
            }
        };

        // BGRA8 4×2 Texture2D 세 mip(4×2, 2×1, 1×1): mip마다 B·R 교환, 결과는 차례로 잇는다.
        SourceSpec rgba;
        rgba.format = "BGRA8";
        rgba.components = 4;
        rgba.numMips = 3;
        Array<uint8> bgra0(allocator);
        Array<uint8> bgra1(allocator);
        Array<uint8> bgra2(allocator);
        fill(bgra0, 8 * 4, 0);
        fill(bgra1, 2 * 4, 1);
        fill(bgra2, 1 * 4, 2);
        const Span<const uint8> bgraMips[] = {bgra0.View(), bgra1.View(), bgra2.View()};
        Converted converted(allocator);
        Convert(allocator, rgba, Span<const Span<const uint8>>(bgraMips), converted);
        REQUIRE(converted.result);
        CHECK(converted.source.numMips == 3 && converted.source.sizeX == 4 &&
              converted.source.sizeY == 2 && converted.source.numSlices == 1 &&
              converted.source.format == TextureSourceFormat::RGBA8);
        REQUIRE(converted.source.pixels.Size() == (8 + 2 + 1) * 4);
        usize offset = 0;
        for (const Span<const uint8>& mip : bgraMips) {
            for (usize texel = 0; texel < mip.Size() / 4; ++texel) {
                const uint8* in = mip.Data() + texel * 4;
                const uint8* to = converted.source.pixels.Data() + offset + texel * 4;
                CHECK(to[0] == in[2] && to[1] == in[1] && to[2] == in[0] && to[3] == in[3]);
            }

            offset += mip.Size();
        }

        // BGRE8 2×2 두 mip: blob은 texel당 4 byte, 출력은 16 byte(RGBA32F)라 mip 1은 4 × 16 byte
        // 뒤에서 시작한다. 값은 UE FromRGBE(지수 136이면 성분 + 0.5, 지수 0이면 (0, 0, 0, 1)).
        SourceSpec rgbe;
        rgbe.format = "BGRE8";
        rgbe.components = 4;
        rgbe.sizeX = 2;
        rgbe.sizeY = 2;
        rgbe.numMips = 2;
        const uint8 rgbe0[] = {1, 2, 3, 136, 4, 5, 6, 136, 7, 8, 9, 136, 9, 9, 9, 0};
        const uint8 rgbe1[] = {20, 30, 40, 136};
        const Span<const uint8> rgbeMips[] = {Span<const uint8>(rgbe0), Span<const uint8>(rgbe1)};
        Converted decoded(allocator);
        Convert(allocator, rgbe, Span<const Span<const uint8>>(rgbeMips), decoded);
        REQUIRE(decoded.result);
        REQUIRE(decoded.source.pixels.Size() == (4 + 1) * 16);
        CHECK(decoded.source.format == TextureSourceFormat::RGBA32F && decoded.source.numMips == 2);
        // mip 0 texel 0 = (3.5, 2.5, 1.5, 1), texel 3은 지수 0, mip 1 texel 0 = (40.5, 30.5, 20.5,
        // 1).
        CHECK(ReadFloat(decoded.source.pixels, 0) == 3.5f &&
              ReadFloat(decoded.source.pixels, 1) == 2.5f &&
              ReadFloat(decoded.source.pixels, 2) == 1.5f &&
              ReadFloat(decoded.source.pixels, 3) == 1.0f);
        CHECK(ReadFloat(decoded.source.pixels, 12) == 0.0f &&
              ReadFloat(decoded.source.pixels, 15) == 1.0f);
        CHECK(ReadFloat(decoded.source.pixels, 16) == 40.5f &&
              ReadFloat(decoded.source.pixels, 17) == 30.5f &&
              ReadFloat(decoded.source.pixels, 18) == 20.5f &&
              ReadFloat(decoded.source.pixels, 19) == 1.0f);

        // 볼륨 4×4×4 세 mip(깊이 4, 2, 1)과 2D 배열 2×2×3 두 mip(slice 3 그대로): byte를 차례로
        // 잇는다.
        struct Chain {
            StringView className;
            uint32 size;
            uint32 slices;
            uint32 mips;
            usize bytes[3];
        };
        const Chain chains[] = {
            {"VolumeTexture", 4, 4, 3, {64, 8, 1}},
            {"Texture2DArray", 2, 3, 2, {12, 3, 0}},
            // 볼륨 사슬 길이는 깊이도 본다(1×1×4 → 세 mip).
            {"VolumeTexture", 1, 4, 3, {4, 2, 1}},
        };
        for (const Chain& chain : chains) {
            SourceSpec spec;
            spec.className = chain.className;
            spec.sizeX = chain.size;
            spec.sizeY = chain.size;
            spec.slices = chain.slices;
            spec.numMips = chain.mips;
            Array<uint8> mip0(allocator);
            Array<uint8> mip1(allocator);
            Array<uint8> mip2(allocator);
            fill(mip0, chain.bytes[0], 0);
            fill(mip1, chain.bytes[1], 1);
            fill(mip2, chain.bytes[2] != 0 ? chain.bytes[2] : 1, 2);
            const Span<const uint8> mips[] = {mip0.View(), mip1.View(), mip2.View()};
            Converted result(allocator);
            Convert(allocator, spec, Span<const Span<const uint8>>(mips, chain.mips), result);
            REQUIRE(result.result);
            CHECK(result.source.numMips == chain.mips && result.source.numSlices == chain.slices);
            usize total = 0;
            for (uint32 mip = 0; mip < chain.mips; ++mip) {
                CHECK(platform::MemoryCompare(result.source.pixels.Data() + total, mips[mip].Data(),
                                              mips[mip].Size()) == 0);
                total += mips[mip].Size();
            }

            CHECK(result.source.pixels.Size() == total);
        }

        // 위반: 사슬 길이 초과(4×2는 세 mip까지), mip 1의 너비·slice·count·byte 수.
        auto rejects = [&](const SourceSpec& spec, Span<const Span<const uint8>> mips) noexcept {
            Converted result(allocator);
            Convert(allocator, spec, mips, result);
            return Rejected(result, AssetDiagnosticCode::CorruptBundle, ErrorCode::CorruptData);
        };

        Array<uint8> g0(allocator);
        Array<uint8> g1(allocator);
        Array<uint8> g2(allocator);
        Array<uint8> g3(allocator);
        Array<uint8> short1(allocator);
        fill(g0, 8, 0);
        fill(g1, 2, 1);
        fill(g2, 1, 2);
        fill(g3, 1, 3);
        fill(short1, 1, 4);
        const Span<const uint8> four[] = {g0.View(), g1.View(), g2.View(), g3.View()};
        const Span<const uint8> two[] = {g0.View(), g1.View()};
        const Span<const uint8> shortTwo[] = {g0.View(), short1.View()};
        SourceSpec tooLong;
        tooLong.numMips = 4;
        CHECK(rejects(tooLong, Span<const Span<const uint8>>(four)));
        SourceSpec mip1Width;
        mip1Width.numMips = 2;
        mip1Width.mip1X = 1;
        CHECK(rejects(mip1Width, Span<const Span<const uint8>>(two)));
        SourceSpec mip1Height;
        mip1Height.numMips = 2;
        mip1Height.mip1Y = 2;
        CHECK(rejects(mip1Height, Span<const Span<const uint8>>(two)));
        SourceSpec mip1Count;
        mip1Count.numMips = 2;
        mip1Count.mip1Count = 1;
        CHECK(rejects(mip1Count, Span<const Span<const uint8>>(two)));
        SourceSpec mip1Bytes;
        mip1Bytes.numMips = 2;
        CHECK(rejects(mip1Bytes, Span<const Span<const uint8>>(shortTwo)));

        // 배열 mip은 slice가 그대로, 볼륨 mip은 깊이가 준다(반대면 위반).
        Array<uint8> a0(allocator);
        Array<uint8> a1(allocator);
        fill(a0, 12, 0);
        fill(a1, 3, 1);
        const Span<const uint8> arrayMips[] = {a0.View(), a1.View()};
        SourceSpec arrayShrunk;
        arrayShrunk.className = "Texture2DArray";
        arrayShrunk.sizeX = 2;
        arrayShrunk.sizeY = 2;
        arrayShrunk.slices = 3;
        arrayShrunk.numMips = 2;
        arrayShrunk.mip1Slices = 1;
        CHECK(rejects(arrayShrunk, Span<const Span<const uint8>>(arrayMips)));
        Array<uint8> v0(allocator);
        Array<uint8> v1(allocator);
        fill(v0, 16, 0);
        fill(v1, 4, 1);
        const Span<const uint8> volumeMips[] = {v0.View(), v1.View()};
        SourceSpec volumeKept;
        volumeKept.className = "VolumeTexture";
        volumeKept.sizeX = 2;
        volumeKept.sizeY = 2;
        volumeKept.slices = 4;
        volumeKept.numMips = 2;
        volumeKept.mip1Slices = 4;
        CHECK(rejects(volumeKept, Span<const Span<const uint8>>(volumeMips)));

        // 사슬 길이: 배열은 slice를 넣지 않고(2×2×8 → 두 mip까지), 볼륨은 깊이를 넣는다(1×1×4 →
        // 세 mip까지).
        Array<uint8> l0(allocator);
        Array<uint8> l1(allocator);
        Array<uint8> l2(allocator);
        Array<uint8> l3(allocator);
        fill(l0, 32, 0);
        fill(l1, 8, 1);
        fill(l2, 7, 2);
        fill(l3, 6, 3);
        const Span<const uint8> arrayLong[] = {l0.View(), l1.View(), l2.View()};
        SourceSpec arrayTooLong;
        arrayTooLong.className = "Texture2DArray";
        arrayTooLong.sizeX = 2;
        arrayTooLong.sizeY = 2;
        arrayTooLong.slices = 8;
        arrayTooLong.numMips = 3;
        CHECK(rejects(arrayTooLong, Span<const Span<const uint8>>(arrayLong)));
        Array<uint8> d0(allocator);
        Array<uint8> d1(allocator);
        Array<uint8> d2(allocator);
        Array<uint8> d3(allocator);
        fill(d0, 4, 0);
        fill(d1, 2, 1);
        fill(d2, 1, 2);
        fill(d3, 1, 3);
        const Span<const uint8> volumeLong[] = {d0.View(), d1.View(), d2.View(), d3.View()};
        SourceSpec volumeTooLong;
        volumeTooLong.className = "VolumeTexture";
        volumeTooLong.sizeX = 1;
        volumeTooLong.sizeY = 1;
        volumeTooLong.slices = 4;
        volumeTooLong.numMips = 4;
        CHECK(rejects(volumeTooLong, Span<const Span<const uint8>>(volumeLong)));
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

// 다층·UDIM·위도경도는 UnsupportedSourceLayout, 그 밖의 형식 위반은 CorruptBundle, 크기 상한은
// InvalidSource / CapacityExceeded.
TEST(UnrealExchange_TextureSourceRejects) {
    SystemAllocator allocator;
    {
        const uint8 pixels[8] = {};
        const Span<const uint8> eight(pixels);
        auto rejects = [&](const SourceSpec& spec, Span<const uint8> bytes,
                           AssetDiagnosticCode code, ErrorCode error) noexcept {
            Converted converted(allocator);
            Convert(allocator, spec, bytes, converted);
            return Rejected(converted, code, error);
        };

        SourceSpec layered;
        layered.layers = 2;
        CHECK(rejects(layered, eight, AssetDiagnosticCode::UnsupportedSourceLayout,
                      ErrorCode::Unsupported));
        SourceSpec udim;
        udim.blocks = 2;
        CHECK(rejects(udim, eight, AssetDiagnosticCode::UnsupportedSourceLayout,
                      ErrorCode::Unsupported));
        SourceSpec longLat;
        longLat.longLat = true;
        CHECK(rejects(longLat, eight, AssetDiagnosticCode::UnsupportedSourceLayout,
                      ErrorCode::Unsupported));

        SourceSpec unknownFormat;
        unknownFormat.format = "BC1";
        SourceSpec layerDiffers;
        layerDiffers.layerFormat = "G16";
        SourceSpec badGamma;
        badGamma.gamma = "Gamma24";
        SourceSpec blockOffset;
        blockOffset.blockX = 1;
        SourceSpec mipDiffers;
        mipDiffers.mipX = 3;
        SourceSpec wrongLayout;
        wrongLayout.layout = "u16";
        SourceSpec wrongComponents;
        wrongComponents.components = 4;
        SourceSpec wrongCount;
        wrongCount.count = 7;
        SourceSpec noMips;
        noMips.numMips = 0;
        SourceSpec fewerMips;
        fewerMips.numMips = 2;
        fewerMips.mipEntries = 1;
        SourceSpec extraLayer;
        extraLayer.layerEntries = 2;
        SourceSpec extraBlock;
        extraBlock.blockEntries = 2;
        SourceSpec extraPixels;
        extraPixels.pixelEntries = 2;
        SourceSpec mipHeight;
        mipHeight.mipY = 3;
        SourceSpec mipSlices;
        mipSlices.mipSlices = 2;
        SourceSpec noLongLat;
        noLongLat.longLatText = "omit";
        SourceSpec textLongLat;
        textLongLat.longLatText = "\"no\"";
        SourceSpec zeroWidth;
        zeroWidth.sizeX = 0;
        zeroWidth.count = 1;
        for (const SourceSpec* spec :
             {&unknownFormat, &layerDiffers, &badGamma, &blockOffset, &mipDiffers, &wrongLayout,
              &wrongComponents, &wrongCount, &noMips, &fewerMips, &extraLayer, &extraBlock,
              &extraPixels, &mipHeight, &mipSlices, &noLongLat, &textLongLat, &zeroWidth}) {
            CHECK(
                rejects(*spec, eight, AssetDiagnosticCode::CorruptBundle, ErrorCode::CorruptData));
        }

        // 크기 상한(ImageDecodeLimits 기본 — 변환 전 판정이라 큰 픽셀을 만들지 않는다).
        SourceSpec wide;
        wide.sizeX = 16385;
        wide.sizeY = 1;
        CHECK(
            rejects(wide, eight, AssetDiagnosticCode::InvalidSource, ErrorCode::CapacityExceeded));
        SourceSpec deep;
        deep.className = "VolumeTexture";
        deep.sizeX = 1;
        deep.sizeY = 1;
        deep.slices = 2049;
        CHECK(
            rejects(deep, eight, AssetDiagnosticCode::InvalidSource, ErrorCode::CapacityExceeded));
        // BGRE8 입력 2 GiB(blob 상한 안)가 RGBA32F 8 GiB로 커진다.
        SourceSpec heavy;
        heavy.format = "BGRE8";
        heavy.layout = "u8";
        heavy.components = 4;
        heavy.sizeX = 16384;
        heavy.sizeY = 16384;
        heavy.className = "Texture2DArray";
        heavy.slices = 2;
        CHECK(
            rejects(heavy, eight, AssetDiagnosticCode::InvalidSource, ErrorCode::CapacityExceeded));

        // 텍스처가 아닌 클래스는 호출 계약 위반이다.
        SourceSpec mesh;
        mesh.className = "StaticMesh";
        CHECK(rejects(mesh, eight, AssetDiagnosticCode::InvalidSource, ErrorCode::InvalidArgument));

        // blob byte 수가 형식과 다름(참조 검사를 마친 byte라고 믿지 않는다).
        Converted shortBlob(allocator);
        Convert(allocator, SourceSpec{}, Span<const uint8>(pixels, 7), shortBlob);
        CHECK(Rejected(shortBlob, AssetDiagnosticCode::CorruptBundle, ErrorCode::CorruptData));

        // source가 없거나 data가 객체가 아니다.
        ExchangeAsset empty(allocator);
        empty.exchangeClass = ExchangeClass::Texture2D;
        ExchangeTextureSource out(allocator);
        ExchangeTextureFailure failure;
        CHECK(ConvertExchangeTextureSource(empty, {}, out, failure).Error() ==
                  ErrorCode::CorruptData &&
              failure.code == AssetDiagnosticCode::CorruptBundle);

        // blob 목록이 비었다(asset.blobs와 수가 다름 — 호출 계약 위반).
        Converted converted(allocator);
        Convert(allocator, SourceSpec{}, eight, converted);
        REQUIRE(converted.result);
        CHECK(ConvertExchangeTextureSource(converted.asset, {}, out, failure).Error() ==
                  ErrorCode::InvalidArgument &&
              failure.code == AssetDiagnosticCode::InvalidSource && out.pixels.IsEmpty());
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

} // namespace exchange_texture_source_tests_file
